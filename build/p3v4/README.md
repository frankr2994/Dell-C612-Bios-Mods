# T5810Gui — Slot-Mapped PCIe & NVMe UI (`build/p3v4/`)

**Offline write-locked build / pending physical T5810 bench testing. Do not flash.**
Compact native GOP UEFI Setup application linked against `build/p2v2/ConfigLib` (schema `0x0202`), adding a six-slot Precision T5810 physical PCIe topology map, separated requested-vs-detected bifurcation display, a read-only PCIe/NVMe owner inspector (`4` -> `V`), and the global UEFI-only `EDK2 NVMe Driver` opt-in toggle. Preserves `build/p3v1/`–`build/p3v3/` untouched.

## Build, Automated OVMF & Interactive Usage

```powershell
# Compile write-locked real + OVMF mock archetypes (enforces < 300 KiB LZMA gate)
python build/p3v4/compile.py real v4 v3 unlocked

# Run automated visual & functional QEMU/OVMF suite
python build/p3v4/run.py

# Launch live interactive QEMU/OVMF window (USB keyboard + mouse; add --fresh to reset NVRAM)
python build/p3v4/run.py --interactive unlocked --fresh
```

Inside the interactive GUI, press `4` to open **PCIe & Storage**, then press `V` to cycle between the 6-slot physical map and the paged **Devices & NVMe owners** endpoint inspector.

## Footprint & Safety Gates

- **Local write-locked PE (gitignored):** `build/p3v4/T5810Gui.efi` — `141,312` bytes raw / `43,576` bytes EDK2 LZMA (`< 300 KiB` gate; `141,368` B projected uncompressed FFS footprint), SHA-256 `742347ca93af818be42cc6b29108934a98791c171a468cd43c8f394ad149b84f`.
- **FFS Application GUID:** `5810D303-C612-4A34-8B2E-202612190003` (`EFI_FV_FILETYPE_APPLICATION`, matches `T5810_GUI_FFS_FILE_GUID` in `build/p4v5/`).
- **Compile-time gates:** `T5810_ALLOW_REAL_NVRAM_WRITE == 0`, `ACTIVE == 0`, `MOCK_PROFILE == 0` on `real` (zero `WRMSR` opcodes, hard FIVR clamps, 2-failure Safe Mode clear, and `T5810_FFLAG_PRE_DXE_MRC_RISK` lock preserved).

## Changes vs. Frozen `build/p3v3/`

1. **Six-slot T5810 physical map (`GuiPkg/SlotMap.c`, `SlotMap.h`, `SlotFixtures.h`):**
   - Maps CPU root ports (`00:01.0–1` -> Slot 1, `00:02.0–3` -> Slot 2, `00:03.0–3` -> Slot 4) and PCH root ports (`00:1C.2` -> Slot 3, `00:1C.4` -> Slot 5, `00:1C.1` PCI bridge -> Slot 6), cross-checking SMBIOS Type 9 and PCI device paths for conflicts.
   - Displays **Saved IFR** requested bifurcation (`IntelSetup +0x534`/`+0x52C`/`+0x530`) strictly separate from **Detected links** (live function / link width / Gen), with an explicit warning that Dell `BifurcationData` can supersede saved splits (no override patch is made).
2. **NVMe & endpoint inspector (`4` -> `V`):**
   - Pages through detected PCIe endpoints showing physical slot, BDF, link width/Gen, live `BY_DRIVER` NVMe owner (`EDK2 T5810`, `Stock AMI`, `EDK2`, `Unbound`, `Conflict`, `Unknown`), `VID:DID`, and `ReBAR`/`SR-IOV` capability tags.
3. **Gated NVMe toggle & read-only port references:**
   - Exposes global `EDK2 NVMe Driver (UEFI only)` (`T5810ModConfig.Edk2NvmeEnable`, default `0` = Off) on Tab 4.
   - Displays all 49 per-port Speed/ASPM/HotPlug/ACPI references strictly read-only (`T5810_FFLAG_READONLY_UI_GATE`).
   - Preserves `p3v3`'s locked-v3 `TbuV3Enabled` toggle, live `MSR 0x8B` readout, and C3/C6 stability warnings under schema `0x0202`.

## OVMF Verification

`python build/p3v4/run.py` passed **49/49 checks across 6 QEMU/OVMF boots with 0 OVMF ASSERTs and 24 private PNGs** (saved under gitignored `build/p3v4/runs/`):

- `real`: 1280x720 GOP render, `canWrite=0` on Q35, `F10` commit write-protected.
- Synthetic slot topology & bridge fixtures: **14/14 checks PASS**, verifying split siblings, bridge conflict detection, and Slot 6 PCI bridge traversal.
- Live Q35 PCI walk: traced NVMe `01:00.0` through `00:03.0` to the Slot 4 fixture and identified the built-in `EDK2` `BY_DRIVER` owner.
- Policy & persistence: verified read-only port write denial (`fid=101`), `Edk2NvmeEnable` `0 -> 1` persistence across reboot, v0202 CRC32 round-trip through `build/p4v5/tbu_profile.py`, locked-v3 `TbuV3Enabled` toggle + `MSR 0x8B` status, and 2-failure Safe Mode banner/clear.

No physical Dell Precision T5810 POST or hardware NVRAM write has been executed.
