# Dell Precision T5810 A34 — Offline ConfigLib v2 (`build/p2v2/`)

Extended configuration backend (`T5810ConfigLib`), schema `0x0202` CRC32 `T5810ModConfig` with global opt-in `Edk2NvmeEnable`, deterministic 150-control A34 board profile (adding Global ACS, slot-labeled requested bifurcation splits, and 49 read-only PCIe port references), and shared NVMe policy/ownership headers for `build/p3v4/` and `build/p4v5/`.

**Safety boundary:** Real-hardware NVRAM writes remain **disabled at compile time and runtime** (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`, `T5810_OVMF_MOCK_BUILD == 0`, `T5810_TEST_PROFILE == 0`). Only isolated QEMU/OVMF TCG mock builds permit guest pflash writes. Preserves `build/p2v1/` (used by `p3v1`–`p3v3` and `p4v1`–`p4v4`) and all earlier packages untouched.

## What Changed vs. `build/p2v1/`

- **Schema `0x0202` (`ConfigLib/Include/T5810ModConfig.h`, `Lib/ModConfig.c`):**
  - 240-byte `#pragma pack(1)` CRC32-checked payload under project GUID `5810C612-A340-4B2E-9158-10D311C61201`.
  - Adds global `Edk2NvmeEnable` at byte offset `0x0F` (default `0` = Off; values `> 1` rejected by `T5810ModConfigValidate()` and `T5810ModConfigSave()`).
  - Invalid, corrupt, or older (`0x0201`) payloads recover cleanly to safe defaults (`Edk2NvmeEnable == 0`, `SafeModeActive == 0`).
- **150-control board profile (`gen_profile.py` -> `ConfigLib/Include/T5810BoardProfile.h`):**
  - Deterministically generated from `build/phase0-A34-v01/IFR-questions.csv` (SHA-256 `d9a47f168297eb5a...`, zero hand-edits).
  - Adds Global ACS (`IntelSetup +0x161F`, QID `0x2AB`), clarifies slot-labeled requested IIO bifurcation splits (`+0x0534` Slot 1 / IOU2, `+0x052C` Slot 2 / IOU0, `+0x0530` Slot 4 / IOU1), and adds 49 read-only per-port reference controls (40 CPU IIO ports `1A`–`3D` Speed/ASPM/HotPlug/ACPI + 9 PCH `RP02`/`RP03`/`RP05` Speed/ASPM/HotPlug).
  - All 49 per-port references carry `T5810_FFLAG_READONLY_UI_GATE`, enforced as non-editable (`EFI_ACCESS_DENIED`) by `PolicyEval.c` and `NvramStore.c`.
- **Shared NVMe arbitration & ownership headers:**
  - `ConfigLib/Include/T5810NvmePolicy.h`: Boot-services policy protocol (`T5810_NVME_POLICY_GUID = 5810D505-C612-4A34-A501-202612200002`), candidate driver FFS GUID (`T5810_NVME_FILE_GUID = 5810D505-C612-4A34-A501-202612200001`), and test-only fault-injection GUID (`5810D505-C612-4A34-A501-202612200003`).
  - `ConfigLib/Include/NvmeOwner.h`: Read-only `PCI_IO` `BY_DRIVER` agent resolver distinguishing `EDK2 T5810`, `Stock AMI` (`634E8DB5-C432-43BE-A653-9CA2922CC458`), upstream `EDK2` (`5BE3BDF4-53CF-46A3-A6A9-73C34A6E5EE3`), `Unbound`, `Conflict`, and `Unknown`.

## Build & OVMF Verification

```powershell
python build/p2v2/gen_profile.py
python build/p2v2/compile.py real v4 v3 unlocked
python build/p2v2/run.py real v4 v3 unlocked
```

- **Local write-locked test binary (gitignored):** `build/p2v2/T5810ConfigTest.efi` (`33,792` B, SHA-256 `9a233b5cde5ebff3e77a4e85713f045a51932c5a315702e77624baae738135dd`).
- **OVMF suite (`python build/p2v2/run.py`):** **390/390 checks PASS across 4 boots** (`real`, `v4`, `v3`, `unlocked`), **0 OVMF ASSERTs**, covering all 49 read-only port write denials, slot/ACS byte round-trips, inverted `C75` polarity, schema `0x0202` `Edk2NvmeEnable` defaults/validation, hard clamps, and 2-failure Safe Mode watchdog recovery.
- All `T5810_CAT_MEMORY_ECC` controls remain locked behind `T5810_FFLAG_PRE_DXE_MRC_RISK`.
