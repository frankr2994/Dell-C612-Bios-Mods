# T5810ModInitDxe & Gated T5810NvmExpressDxe (`build/p4v5/`)

**Offline write-locked builds / pending physical T5810 bench testing. Do not flash or assemble ROMs without separate `p5v6` authorization.**
The early DXE driver and gated EDK2 NVMe driver in this worktree build against the same [generated ConfigLib](../p3v5/board_fields.py) as the classic GUI. The 240-byte schema remains `0x0202`. The base p2v2 package is unchanged. The local EDK2 output directory is `Build/T5810DxeSetup35`.

The DXE profile validates whole millivolts against the signed offset and unsigned target representations. Hardware acceptance and electrical limits remain unverified. The mock test checks a 1,450 mV core request, ring override, signed offsets and rejected overflows. The engine checks the returned voltage mode and values before queuing S3 replay.

## Build, Measure & OVMF Verification

```powershell
# Materialize pinned edk2-stable202611 NvmExpressDxe in ignored NvmeUpstream/ and compile all targets
python build/p4v5/compile.py

# Run full 44-boot QEMU/OVMF verification suite, including 20 NVMe boots
python build/p4v5/run.py

# Verify binding versions (0x10 prod vs 0x11 test), GUIDs, DEPEX, and projected Dell DXE footprint
python -B build/p4v5/measure.py
```

For offline TBU flag toggling on raw 240-byte v0202 `T5810ModConfig` payloads:
`python build/p4v5/tbu_profile.py on|off <in.bin> <out.bin>`

## Architecture & Safety Gates

- **Compile-time write locks:** Production `real` builds compile with `T5810_ALLOW_REAL_NVRAM_WRITE == 0`, `T5810_ALLOW_REAL_HW_APPLY == 0`, `T5810_ALLOW_REAL_F2_HOOK == 0`, `ACTIVE == 0`, `TBU == 0`, and `MOCK_PROFILE == 0`. Only QEMU/OVMF mock builds permit positive NVMe arbitration in these artifacts.
- **Boot-latched NVMe policy (`DxePkg/ModInitMain.c`, `ConfigLib/Include/T5810NvmePolicy.h`):**
  - `T5810ModInitDxe` publishes `T5810_NVME_POLICY_PROTOCOL` (`5810D505-C612-4A34-A501-202612200002`) exactly once per boot, immediately after the 2-failure Safe Mode watchdog decision (or on early fail-closed exit).
  - `NvmeAllowed` requires: valid v0202 `T5810ModConfig`, successful watchdog persistence, `SafeModeActive == 0`, `Edk2NvmeEnable == 1`, validated platform gate, and strict UEFI-only boot mode (`Setup +0xDB == 1`, `Setup +0x54 == 0`, `Setup +0x25C == 0`). Any legacy/CSM/OpROM, corrupt-config, or Safe Mode state fails closed.
- **Gated `T5810NvmExpressDxe` (`prepare_nvme.py`, `DxePkg/Include/NvmeGate.h`):**
  - Materializes the pinned `edk2-stable202611` `MdeModulePkg/Bus/Pci/NvmExpressDxe` sources into gitignored `NvmeUpstream/` with line-pinned adaptations (local toolchain Brotli submodule initialized as required by EDK2 BaseTools).
  - Compiles as `DXE_DRIVER` under unique project FFS File GUID **`5810D505-C612-4A34-A501-202612200001`** (distinct from upstream `5BE3BDF4-53CF-46A3-A6A9-73C34A6E5EE3`) with 18-byte DEPEX `gT5810NvmePolicyProtocolGuid`.
  - Production build sets `T5810_NVME_TEST=0` -> `DriverBinding.Version == 0x10` (and omits the test fault GUID); OVMF harness build (`bin/harness/T5810NvmExpressDxe.efi`) sets `T5810_NVME_TEST=1` -> `0x11` to arbitrate cleanly against OVMF's built-in `0x10` NVMe driver.
  - Both `NvmExpressDriverBindingSupported()` and `NvmExpressDriverBindingStart()` check `NvmePermitted()` **before** any `OpenProtocol` call, latching denial and returning `EFI_UNSUPPORTED` on missing, invalid, disabled, CSM, or Safe Mode policy state.
  - Skips zero-capacity namespace holes (`NN=256` empty IDs) and unwinds controller/child handles cleanly on post-publication Start failure.
- **GUI FFS GUID linkage:** `T5810_GUI_FFS_FILE_GUID` in `DxePkg/Include/T5810DxeInternal.h` matches `build/p3v4/GuiPkg/T5810Gui.inf` (`5810D303-C612-4A34-8B2E-202612190003`).

## Current Setup 3.5 results

The January 1 voltage build passed 499 checks across 44 QEMU boots with no OVMF ASSERTs. With the ratio ordering GUI update, the three modules measure 1,263,616 bytes of PE data and 246,834 bytes compressed individually. The projected free space in Dell DXE is 511,072 bytes using the original early microcode. The [handoff](../../handoff.md) records the current SHA-256 values. Continue to use the stock early microcode path for the unlocked E5-1650 v3.

## Historical write-locked measurements with Setup 3.4

No FFS files or ROM images were assembled. Verified by `python -B build/p4v5/measure.py`:

| Local binary (gitignored) | FFS File GUID | DEPEX | PE bytes | LZMA bytes | Projected FFS | SHA-256 |
|---|---|---:|---:|---:|---:|---|
| `build/p3v4/T5810Gui.efi` | `5810D303-C612-4A34-8B2E-202612190003` | 0 B | 141,312 | 43,576 | 141,368 | `742347ca93af818be42cc6b29108934a98791c171a468cd43c8f394ad149b84f` |
| `build/p4v5/T5810ModInitDxe.efi` | `5810D4E0-C612-4A34-B401-202612190001` | 90 B | 29,184 | 6,710 | 29,344 | `34878eb44ef5ac9399e96f268eb618bc30d798e749ec0c60981bc65a34cb1d73` |
| `build/p4v5/T5810NvmExpressDxe.efi` | `5810D505-C612-4A34-A501-202612200001` | 18 B | 34,304 | 15,498 | 34,400 | `81fcdcded2a988bd87f73b418e51e3fffdde303386330aae95ad26bf6bb88c89` |
| **Combined (3 modules)** | — | — | **204,800** | **65,784** | **205,112** | `3.706%` LZMA / `11.556%` raw of `1,775,000` B Dell DXE free |

- **Projected Dell DXE FV (`BDB6C5ED`) remaining free space:** **`1,569,888` B** (NoTBU) or **`1,535,040` B** (WithTBU, adding the `34,848`-byte aligned relocated `0x306F2` microcode FFS `5810C306-C612-4A34-B404-202612190004`, `239,960` B total = `13.519%`). Whole-FV LZMA compression and future active builds may differ slightly.

## Historical OVMF verification before voltage entry changes

`python build/p4v5/run.py` passed **496/496 checks across 44 QEMU/OVMF boots with 0 OVMF ASSERTs**, including **291 checks across 20 NVMe boots** plus all 24 TBU/NoTBU/ReBAR/F2/Safe Mode regression boots:

- **NVMe suite (20 boots / 291 checks):** `0x11` arbitration against OVMF `0x10`, production `0x10` refusal without policy, missing/invalid policy denial, config CRC corruption, watchdog persistence failure, 3-boot Safe Mode recovery (`nvme-boot1`..`nvme-boot3`), CSM/legacy/OpROM denial, missing `EFI_RESET_NOTIFICATION_PROTOCOL`, post-publication `Start()` rollback unwind, multiple NVMe controllers, `BY_DRIVER` identity, single-child namespace registration (skipping zero-capacity `NN=256` holes), Identify, GPT read, and execution of an ESP payload after reconnect.
- **Unverified on physical T5810:** Actual stock AMI `NvmExpressDxe` fallback coexistence, Dell Setup/ePSA behavior, DXE dispatch relative to BDS/`PpmInitialize`, physical slot wiring, and S3 resume.
