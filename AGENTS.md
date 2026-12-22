# AGENTS.md — Dell Precision C612 (BIOS A34) Firmware Project

Operational guide and technical index for Codex and future AI sessions. Keep this file concise; treat [`handoff.md`](handoff.md) as the live checkpoint for phase status, binary SHA-256 hashes, and active stop/resume gates.

---

## 1. Project Scope & Source of Truth

- **Target Hardware:** Dell Precision T5810 workstation — Intel C612 (Wellsburg) PCH, LGA2011-3 Haswell-EP (`0x306F2`) / Broadwell-EP (`0x406F1`), stock BIOS **A34**, 16 MiB SPI flash (8 MiB BIOS region at SPI `0x800000..0xFFFFFF`, matching A34 PFS payload from `0x8B0000` through end of flash).
- **Shared C612 branch:** Dell Precision T5810 and T7810 A34, one or two populated packages as supported by each board. Build with mandatory `--board t5810|t7810`. Use [T7810 Phase 0](build/t7810-phase0/Phase0-T7810.md) for board-level evidence. The Turn 3 Stage 5A images are offline NoTBU builds with stock early microcode and hard-disabled native write, apply and F2 gates. Review `handoff.md` before any physical execution or gate changes.
- **Read First Every Session:** Open [`handoff.md`](handoff.md) before making any plan or edit. It holds the current authorized phase, exact production SHA-256 hashes, FFS/DEPEX integration specs, and stop gates.
- **Offline exception:** Stage 5A, 5B, and the explicitly authorized Stage 5C-NoTBU and Stage 5C-WithTBU targets may be built and tested offline without physical captures. The 5C exception covers local active EFI, region and private merge builds plus OVMF only. Built images are **offline-verified / pending physical T5810 bench testing**. No flashing, physical execution, or release upload. Require verified T5810 captures, private backups, recovery testing and explicit authorization before hardware use.

---

## 2. Canonical Directory Map (Active vs. Archived)

| Path | Status | Purpose / Key Artifacts |
| --- | --- | --- |
| `handoff.md` | **Live Index** | Active phase checkpoint, Phase 5 Codex intake specs, SHA-256 hashes, stop gates. |
| `build/t7810-phase0/` | **Approved Static Audit** | T7810 A34 evidence, IFR/control deltas, physical slots and EC inventory. |
| `build/c612-p1v1/` | **Shared Read-Only Probe** | [Probe builds and OVMF](build/c612-p1v1/README.md), per-logical-CPU MP sampling, PCIe and EC reporting. |
| `build/c612-p2v1/` | **Shared Write-Locked ConfigLib** | [Board profiles and OVMF](build/c612-p2v1/README.md), isolated identities and package-aware policy. |
| `build/c612-p3v1/` | **Shared Write-Locked GUI** | [Board builds and OVMF](build/c612-p3v1/README.md), package telemetry, EC maps, PCIe and NVMe inspector. |
| `build/c612-p4v1/` | **Shared Write-Locked DXE/NVMe** | [Board builds and OVMF](build/c612-p4v1/README.md), package preflight, S3 recording, watchdog, hotkey and NVMe arbitration. |
| `build/c612-p2v2/` | **Shared Diagnostics ConfigLib** | [Board-scoped flight log and NextBoot wire formats](build/c612-p2v2/README.md). |
| `build/c612-p3v2/` | **Shared Diagnostics GUI** | [F7 viewer, F8 removable FAT32 capture, F10 reboot menu](build/c612-p3v2/README.md). Keep captures private. |
| `build/c612-p4v2/` | **Shared Diagnostics DXE/NVMe** | [Flight recorder and diskless Setup OVMF checks](build/c612-p4v2/README.md). |
| `build/c612-p5v1/` | **Shared Offline Stage 5A NoTBU** | [Packer](build/c612-p5v1/README.md), [verification](build/c612-p5v1/T7810-NoTBU-Verification.md), and [bench gates](build/c612-p5v1/HARDWARE-BRINGUP.md). Keep `out/` and `work/` private. |
| `build/phase0-A34-v01/` | **Read-Only Baseline** | Static A34 baseline: `Phase0.md`, `IFR-questions.csv` (5,379 rows), `modules.csv` (FFS map). |
| `build/p1v1/` | **Archived / Superseded** | Do **not** edit code here. Reference only for `Phase0B.md`, `spi-evidence.txt`, `nvar-index.csv`. |
| `build/p1v2/` | **Active (Phase 1)** | Hardened read-only probe (`ProbePkg/`, `T5810Probe.efi`) and `phase1-static-addendum.md`. |
| `build/p2v1/` | **Active (Phase 2)** | Shared `ConfigLib/` for `p3v1`–`p3v3` and `p4v1`–`p4v4`, `gen_profile.py` -> `T5810BoardProfile.h` (100 controls), `ec-telemetry-notes.md`. |
| `build/p3v1/` | **Active (Phase 3)** | Standalone GOP Graphical Setup (`GuiPkg/`, `T5810Gui.efi`, `gen_font.py`; 35.4 KiB LZMA). |
| `build/p4v1/` | **Preserved (5A driver)** | Early DXE driver (`DxePkg/`, `T5810ModInitDxe.efi`, `Harness/`, `phase4-static-notes.md`; 6.2 KiB LZMA). |
| `build/p4v2/` | **Active (5B driver)** | [Production read-only F2 target and OVMF tests](build/p4v2/README.md). Gate defaults off. Stage5B.inf omits the hardware engines. |
| `build/p5v2/` | **Active (5B offline only)** | [Verification](build/p5v2/Phase5B-Verification.md) and [bring-up](build/p5v2/HARDWARE-BRINGUP.md). No flashing. Keep work/ and out/ private. |
| `build/p5v1/` | **Preserved (5A)** | [Verification](build/p5v1/Phase5-Verification.md) and [bring-up gates](build/p5v1/HARDWARE-BRINGUP.md). Keep `work/` and `out/` private. Preserve prior phases. |
| `build/p3v2/` | **Offline 5C (Frozen)** | [Active GUI](build/p3v2/README.md) and RuntimeChecks.h shared by p4v3 & p4v4. |
| `build/p4v3/` | **Offline 5C-NoTBU (Frozen)** | [NoTBU driver and OVMF](build/p4v3/README.md). |
| `build/p5v3/` | **Offline 5C-NoTBU (Frozen)** | [Factory regions, owner merge](build/p5v3/README.md) and [verification](build/p5v3/Phase5-NoTBU-Verification.md). |
| `build/p4v4/` | **Offline 5C-WithTBU (Frozen)** | [WithTBU driver, OVMF, offline config editor](build/p4v4/README.md) and [static audit](build/p4v4/tbu-static-notes.md). |
| `build/p5v4/` | **Offline 5C-WithTBU (Frozen)** | [Initial WithTBU 8M/16M builder](build/p5v4/README.md), [verification](build/p5v4/Phase5-WithTBU-Verification.md), and [bring-up](build/p5v4/HARDWARE-BRINGUP.md). |
| `build/p3v3/` | **Offline 5C-WithTBU (Active GUI)** | [Interactive-TBU Active GUI](build/p3v3/README.md) (`49/49` OVMF checks; resolves `p3v2` TBU flag clearing). |
| `build/p5v5/` | **Offline 5C-WithTBU (Latest ROM)** | [Repacked WithTBU 8M/16M builder (`p3v3`+`p4v4`)](build/p5v5/README.md), [verification](build/p5v5/Phase5-WithTBU-GuiFix-Verification.md), and [bring-up](build/p5v5/HARDWARE-BRINGUP.md). |
| `docs/pcie-nvme-audit.md` | **Approved Audit** | Static A34 PCIe slot map, Dell `BifurcationData` policy, and NVMe driver coexistence audit. |
| `build/p2v2/` | **Offline Write-Locked (ConfigLib v2)** | [Schema `0x0202` `ConfigLib/`](build/p2v2/README.md) for `p3v4` & `p4v5`, `Edk2NvmeEnable` (default `0`), `gen_profile.py` -> 150 controls (49 RO port refs + ACS), NVMe headers (`390/390` OVMF). |
| `build/p3v4/` | **Offline Write-Locked (GUI v4)** | [Slot-mapped PCIe & NVMe UI](build/p3v4/README.md) (`4`->`V` NVMe owner inspector, requested vs. detected splits; `49/49` OVMF; `43,576 B` LZMA). |
| `build/p4v5/` | **Offline Write-Locked (DXE + NVMe)** | [Boot-latched NVMe policy + gated `T5810NvmExpressDxe`](build/p4v5/README.md) (`496/496` OVMF / 44 boots; `measure.py`; ready for `p5v6` pending approval). |
| `docs/hardware-runs/` | **Reserved** | Future sanitized live T5810 probe logs (cold + S3) and hardware bring-up notes. |

### Shared vs. Duplicated Code Watchlist
- **C612 ConfigLib.** The two generated board profiles in `build/c612-p2v1/` are frozen Turn 1 outputs. The probe, GUI and DXE/NVMe packages consume the selected identity, schema and topology through `PACKAGES_PATH`. Future shared schema changes belong in a new version. Rebuild and verify each consumer on both boards when moving to it.
- **Shared ConfigLib.** `p3v1`–`p3v3` and `p4v1`–`p4v4` link `build/p2v1/ConfigLib/` (schema `0x0201`, 100 controls) via `PACKAGES_PATH`; `p3v4` and `p4v5` link `build/p2v2/ConfigLib/` (schema `0x0202`, 150 controls). After a library change, rebuild the library and all consumers on that branch and rerun their OVMF suites. Preserve frozen artifacts.
- **Generated board profile.** Make all changes to `T5810BoardProfile.h` through [p2v1/gen_profile.py](build/p2v1/gen_profile.py) or [p2v2/gen_profile.py](build/p2v2/gen_profile.py). Never hand-edit the generated header.
- **Duplicated across versioned packages (keep in sync if fixing bugs):**
  - `MsrSafe.nasm` (`#GP`-safe MSR assembly): `build/p1v2/ProbePkg/X64/MsrSafe.nasm` (RDMSR), `build/p3v1/GuiPkg/X64/MsrSafe.nasm` (RDMSR), and `build/p4v1/DxePkg/X64/MsrSafe.nasm` (RDMSR + WRMSR).
  - `#GP` exception handler & OVMF empty 4 MiB `vars.fd` template header/FTW bytes exist independently in `p1v2`, `p2v1`, `p3v1`, and `p4v1`.

---

## 3. Verified T5810 Technical Invariants (Do Not Break / Do Not Re-Discover)

1. **NVRAM Stores (`EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`):**
   - `IntelSetup` = `0x165E` (`5,726 B`, `Platform`, VarStoreId `0x1`).
   - `Setup` = `0x03F1` (`1,009 B`, `SetupPrep`, VarStoreId `0x2`).
   - Always validate exact variable byte length before reading or staging any offset.
   - Custom config `T5810ModConfig` uses dedicated project GUID `5810C612-A340-4B2E-9158-10D311C61201` (CRC32-checked).
2. **Inverted `C75` Polarity & Cold-Boot OC Lock (Zero PEI Patch Needed):**
   - `IntelSetup +0x1271` (IFR QID `0xC75`, Overclocking Lock) is **inverted**: `0` = lock enabled, `1` = lock disabled.
   - `PlatformCpuPolicy` copies `+0x1271` to CPU policy byte `+5`; `PpmInitialize` only sets `MSR 0x194` bit 20 at `ExitPmAuth` (`Bds` step 21) when `policy[5] == 0`. Neither `UncoreInitPeim` nor `OcInit` sets bit 20.
   - Keeping `IntelSetup +0x1271 = 1` and `IntelSetup +0x14B3 = 0` leaves PEI `OcInit` idle so Early DXE (`T5810ModInitDxe`) owns OC/FIVR/Power/Ring cleanly behind the DXE Safe Mode watchdog.
3. **Above 4G Decode & Resizable BAR:**
   - `Setup +0x2A` (QID `0x29C`) controls Above 4G; `Setup +0x70` (QID `0x2AD`, written by `SetupPrep`) only controls Setup UI gray-out and is **not** a user setting or fuse.
   - Stock A34 `UncoreInitPeim` (`+0xF75`/`+0xF71`), `PciRootBridge` (uncapped 64-bit GCD when `+0x2A = 1`), and `AcpiPlatform` (`PCI0._CRS` `FIX8` QWordMemory) already support large 64-bit BARs. Only `Setup +0x2A = 1` + a pre-`PciBus` ExtCap `0x0015` DXE hook (`ReBarHook.c`) is required — no DSDT or `PciRootBridge` patch expected.
4. **EC Telemetry ABI (`SCH5545` 8051 EC — No Legacy SIO HWM ADC):**
   - `DELL_PWS_EC_PROTOCOL` (`94FBA9BC-16A5-45CA-AF89-7F32FD30B65E`) read-only methods (`+0x98`, `+0xA0`, `+0xA8`, `+0xD0`) use a **no-`This` ABI**: `(UINT8 Cat, UINT8 EcIndex, OUT *Val)` (`Cat=2` Temp -> wire `0x03`, `Cat=3` Fan -> wire `0x04`). Passing `This` will crash on hardware.
   - T5810 SKU exposes **9 thermal probes** (`0..8`), **5 non-contiguous fan tachometers** (`0, 2, 3, 4, 6`), and **0 EC voltage probes** (never invent fake EC voltage rails).
5. **A34 S3 Boot Script Constraint (`S3Save` + `S3Resume` + `BootScriptHide*`):**
   - `S3Resume.efi` executes the entire S3 boot script in **32-bit IA32 protected mode** and routes `DISPATCH_2` (`0x09`) to `DISPATCH` (`0x08`), **ignoring `Context`** and making a 32-bit call.
   - **Never emit X64 `DISPATCH_2` (`0x09`).** Use native opcodes (`INFORMATION` `0x0A`, `MEM_WRITE` `0x02`, `PCI_CONFIG_WRITE` `0x04`) plus a `< 4 GiB` `EfiACPIMemoryNVS` 32-bit IA32 thunk (`pushad`/`popad`/`ret`) registered via `DISPATCH` (`0x08`) with a bounded `MSR 0x150` `RUN_BUSY` (`EDX` bit 31) poll loop between consecutive OC Mailbox writes.
6. **FV Placement & Zero-Patch `F2` Hook:**
   - Insert custom FFS modules **only** into **Dell DXE FV** (`BDB6C5ED-6BF3-4909-837C-353F6DCBB6A2`, `1,775,000 B` free in stock A34). Combined GUI + DXE LZMA sizes are `42,563 B` for Stage 5A, `53,972 B` for `p5v5` (`p3v3` + `p4v4`, excluding the relocated `0x306F2` microcode FFS), and `65,784 B` (`204,800 B` raw PE) for the write-locked `p3v4` + `p4v5` 3-module set (`T5810Gui` + `T5810ModInitDxe` + `T5810NvmExpressDxe`), projecting `1,569,888 B` free (NoTBU) or `1,535,040 B` free (WithTBU).
   - **A34 dispatch audit.** The [p4v4 DEPEX](build/p4v4/DxePkg/T5810ModInitDxe.inf) / [p4v5 DEPEX](build/p4v5/DxePkg/T5810ModInitDxe.inf) (90 B) requires five protocols. The [A34 module map](build/phase0-A34-v01/modules.csv) and extracted Main DXE entry paths show Variable and VariableWrite installation in `NVRAMDxe` (#338, APRIORI index 4), MP Services in `CpuMpDxe` (#11), CPU Arch in `CpuArchDxe` (#12), and SMBIOS in `Smbios` (#89). No provider appears to require BDS for installation. In `p4v5`, `T5810NvmExpressDxe` (`5810D505-C612-4A34-A501-202612200001`, 18 B DEPEX) depends solely on `gT5810NvmePolicyProtocolGuid` (`5810D505-C612-4A34-A501-202612200002`), published once by `T5810ModInitDxe` immediately after the watchdog decision, and checks `NvmePermitted()` before any `OpenProtocol` call (`DriverBinding.Version == 0x10` in production).
   - Expect `T5810ModInitDxe` to dispatch before `PciBus::Start()` (BDS step 2) and `EndOfDxe`/`ExitPmAuth` (step 21). `PpmInitialize` (#14) also depends on MP Services, so its relative order is unresolved. [Verify all three timing relationships on a physical T5810](build/p5v5/HARDWARE-BRINGUP.md).
   - **Never** touch Main DXE FV (`5C60F367`, `984 B` free) or delete/patch `AMITSE` or `Bds`.
   - Keep `T5810_GUI_FFS_FILE_GUID` synced to **`5810D303-C612-4A34-8B2E-202612190003`** (`T5810Gui.inf`). Always preserve `Shift+F2`/`F1` fallback to stock `AMITSE` and automatic stock fallback on Safe Mode or FV/LoadImage error.
7. **Recovery Boundaries:**
   - Preserve the **2-consecutive-failure** DXE Safe Mode watchdog (`BootAttemptCount >= 2` -> `SafeModeActive = 1` on boot 3 skips OC, FIVR, ReBAR, S3, and `F2` hook).
   - Never unlock `T5810_FFLAG_PRE_DXE_MRC_RISK` memory-training overrides without a verified pre-DXE recovery path (CMOS/NVRAM reset or PEI guard).

---

## 4. Strict Safety Gates & Git / Privacy Rules

- **Unlocked Haswell-EP v3 (`0x306F2`). Use Stage 5C-NoTBU (`build/p5v3/`) only.** WithTBU removes early microcode for both locked and unlocked v3 CPUs. The `p4v4` driver skips late-load on unlocked v3 even with TBU disabled.
- **Default compile-time gates outside the named 5C offline targets**
  - `T5810_ALLOW_REAL_NVRAM_WRITE == 0` (`build/p2v1/ConfigLib/Include/T5810BuildFlags.h`)
  - `T5810_ALLOW_REAL_HW_APPLY == 0` (`build/p4v1/DxePkg/Include/T5810DxeInternal.h`)
  - `T5810_OVMF_MOCK_BUILD == 0` for any binary deployed to physical hardware.
  - Keep active EFI and all new binary outputs local. Do not use real writes/apply on hardware until live T5810 probe logs confirm `MSR 0x13A` Boot Guard status, live variable attributes, cold + S3 register state, and private `IntelSetup.bin`/`Setup.bin` backups.
- **SPI & Board-Data Preservation Rules:**
  - Never modify original ROM/SPI dumps (`Dell/freshbios.bin`).
  - Never replace the `8,302,592`-byte descriptor ME `9.1.45.3000` region with the larger `9,248,768`-byte PFS ME payload.
  - Preserve MAC, Service Tag, asset/OA3/MSDM licensing, DVAR, both NVAR banks, the FIT pointer, startup ACM (BIOS `+0x5E0000` / SPI `0xDE0000`), and all 8 stock padding files.
  - **NoTBU (`p5v3`), 5A and 5B.** Preserve the entire stock FIT (BIOS `+0x5AE100` / SPI `0xDAE100`) and all five early microcodes byte for byte.
  - **WithTBU (`p5v4`, `p5v5` and successors).** Remove the `0x306F2` Type 1 entry and relocate its payload to Dell DXE. Compact the four surviving records, update their addresses in slots 1–4 and erase slot 5 to `0xFF`. Keep all four payloads (including `0x406F1`) and slots 6–25 byte-identical. Set Type 0 header `C_V=1` and recompute the checksum over all 26 entries (`0xC1` for `p5v4`/`p5v5`, sum zero). See the [FIT audit](build/p4v4/tbu-static-notes.md).
- **Git & Privacy Hygiene (Enforced via `.gitignore`):**
  - **Never commit or push:** `.bin`, `.rom`, `.fd`, `.img`, `.exe`, `.sys`, `.dll`, `.ffs`, `.ffsbody`, `.fv`, `decomp/`, `pe/`, `project/`, `DSDT.dsl`/`.aml`, raw `*.ifr.txt`, `runs/`, `screenshots/`, `*.png`/`*.ppm`, `toolchain/`, `Dell/`, mock/harness binaries (`bin/{smoke,v3,v4,unlocked,gp,mock,harness}/`), build logs (`compile-*.txt`, `*.log`), NDA PDFs, or any machine-specific identifiers (Service Tag, Asset Tag, MAC, OA3/MSDM keys).

---

## 5. Exact Build & Verification Commands (Windows PowerShell 5.1)

**Untracked local prerequisites:** Visual Studio 2022 Community, EDK2 `edk2-stable202611` under `toolchain/edk2` (with `LzmaCompress.exe`), NASM 3.02 (`%LOCALAPPDATA%\bin\NASM\`), Python 3 (`pyfatfs` in `toolchain/python` + `Pillow`), QEMU/OVMF (`C:\Program Files\qemu`), and local `Dell/freshbios.bin` (read-only).

```powershell
# Phase 1 v2 — Hardened read-only probe (compile all 5 targets + run OVMF suite)
python build/p1v2/compile.py real v4 v3 unlocked gp
foreach ($m in 'real','v4','v3','unlocked','gp') { python build/p1v2/run.py $m }

# Phase 2 v1 — Regenerate deterministic 100-control header, compile ConfigLib & run 219-check OVMF suite
python build/p2v1/gen_profile.py
python build/p2v1/compile.py real v4 v3 unlocked
python build/p2v1/run.py real v4 v3 unlocked

# Phase 3 v1 — Regenerate 8x16 font, compile GOP GUI (<300 KiB LZMA gate) & run 22-check visual OVMF suite
python build/p3v1/gen_font.py
python build/p3v1/compile.py real v4 v3 unlocked
python build/p3v1/run.py real v4 v3 unlocked
python build/p3v1/run.py --interactive unlocked   # Live interactive QEMU window (keyboard + mouse)

# Phase 4 v1 — Compile T5810ModInitDxe + harness & run 15-boot / 131-check OVMF suite
python build/p4v1/compile.py real v4 v3 unlocked
python build/p4v1/run.py

# Stage 5A only - EDK2 BaseTools, UEFIExtract NE A76 and UEFIReplace 0.28.0
# Stop on any nonzero exit. No flashing or hardware gate changes.
python build/p5v1/assemble.py
python build/p5v1/verify.py
python build/p5v1/test_verify.py
```

---

### Stage 5B offline only

Preserve all earlier packages. The v2 driver shares p2v1 ConfigLib. Rerun
both v2 suites if the shared library changes in future. Real write gates
are compile-time locked at zero. Only the stage5b-real target enables
`T5810_ALLOW_REAL_F2_HOOK=1`. The persistent watchdog is inactive.
Use the pinned production EFI and keep all harness, mock and SPI files private.
Stop on any nonzero exit.

```powershell
python build/p4v2/compile.py real v4 v3 unlocked stage5b-real
python build/p4v2/run.py
python build/p4v2/run.py stage5b-real
python build/p5v2/assemble.py
python build/p5v2/verify.py
python build/p5v2/test_verify.py
```

### Stage 5C-NoTBU offline exception

Preserve p1v1 through p4v2 and p5v1 through p5v2. Build in the order
below. Only `active` and `stage5c-notbu` override the shared default
write flags. Both use unchanged p2v1 ConfigLib. The native snapshot
check does not establish lab readiness. Stop on error. Retain all five
microcodes and FIT. Keep generated binaries out of Git.

```powershell
python build/p3v2/compile.py active real v4 v3 unlocked
python build/p3v2/run.py
python build/p4v3/compile.py real v4 v3 unlocked stage5b-real stage5c-notbu
python build/p4v3/run.py
python build/p4v3/run.py stage5c-notbu
python build/p5v3/assemble.py --regions-only
python build/p5v3/verify.py --regions-only
python build/p5v3/assemble.py
python build/p5v3/verify.py
```

The full verifier includes `test_verify.py` and `privacy.py`. See
[merge usage](build/p5v3/README.md). The 8 MiB factory template and the
16 MiB private dump have different FV counts. Never publish an owner merge.

### Stage 5C-WithTBU offline exception

Preserve `p1v1` through `p4v3` and `p5v1` through `p5v3`. Uses unchanged
`build/p2v1/ConfigLib`, `build/p3v2/RuntimeChecks.h`, and frozen
`build/p3v2/T5810Gui-Active.efi`. Compacts the 4 surviving early
microcodes (preserving Broadwell-EP `0x406F1` and Startup ACM in FIT) and
relocates stock `0x306F2` into Dell DXE FV (`BDB6C5ED`) under
`5810C306-C612-4A34-B404-202612190004` for BSP+AP `MSR 0x79` late-load.
Stop on error. Keep generated binaries out of Git. Images are
*offline-verified / pending physical T5810 bench testing* — no flashing or
GitHub Release upload.

```powershell
python build/p4v4/compile.py
python build/p4v4/run.py
python build/p5v4/assemble.py --regions-only
python build/p5v4/verify.py --regions-only
python build/p5v4/assemble.py
python build/p5v4/verify.py
```

For offline TBU flag toggling on raw v0201 `T5810ModConfig` payloads
(legacy workaround for frozen `p3v2` GUI):
`python build/p4v4/tbu_profile.py on|off <in.bin> <out.bin>`. See
[build/p5v4/README.md](build/p5v4/README.md) and
[build/p5v4/HARDWARE-BRINGUP.md](build/p5v4/HARDWARE-BRINGUP.md).

### Stage 5C-WithTBU (GUI Fix — `p3v3` + `p5v5`) offline exception

Preserve `p1v1` through `p4v4` and `p5v1` through `p5v4`. Pairs updated
`build/p3v3/T5810Gui-Active.efi` (interactive locked-v3 `TbuV3Enabled`
control, `MSR 0x8B` readout, and C3/C6 stability warnings) with frozen
`build/p4v4/T5810ModInitDxe-WithTBU.efi` and relocated stock `0x306F2`
microcode. Stop on error. Keep generated binaries out of Git. Images are
*offline-verified / pending physical T5810 bench testing* — no flashing or
GitHub Release upload.

```powershell
python build/p3v3/compile.py active real v4 v3 unlocked
python build/p3v3/run.py
python build/p5v5/assemble.py --regions-only
python build/p5v5/verify.py --regions-only
python build/p5v5/assemble.py
python build/p5v5/verify.py
```

See [build/p3v3/README.md](build/p3v3/README.md),
[build/p5v5/README.md](build/p5v5/README.md), and
[build/p5v5/HARDWARE-BRINGUP.md](build/p5v5/HARDWARE-BRINGUP.md).

### Offline PCIe Slots & Gated NVMe (`p2v2` + `p3v4` + `p4v5`, Ready for `p5v6` Pending Authorization)

Preserve `p1v1` through `p5v5` untouched (`p5v5` remains the latest assembled ROM). All native write/apply gates remain compiled at `0` in these packages (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`, `T5810_ALLOW_REAL_HW_APPLY == 0`, `T5810_ALLOW_REAL_F2_HOOK == 0`). `prepare_nvme.py` materializes pinned `edk2-stable202611` `NvmExpressDxe` into ignored `build/p4v5/NvmeUpstream/` (`DriverBinding.Version == 0x10` in production, `0x11` in harness only). Stop on error. Keep generated `.efi`, `bin/`, `runs/`, and `NvmeUpstream/` local. **Do not start `p5v6` ROM assembly without separate authorization.**

```powershell
# ConfigLib v2 (schema 0x0202, 150 controls, 390/390 OVMF checks)
python build/p2v2/gen_profile.py
python build/p2v2/compile.py real v4 v3 unlocked
python build/p2v2/run.py real v4 v3 unlocked

# Slot-mapped PCIe & NVMe GUI (49/49 OVMF checks; 4 -> V inspector)
python build/p3v4/compile.py real v4 v3 unlocked
python build/p3v4/run.py
python build/p3v4/run.py --interactive unlocked --fresh

# ModInitDxe + Gated T5810NvmExpressDxe (496/496 OVMF checks / 44 boots + footprint audit)
python build/p4v5/compile.py
python build/p4v5/run.py
python -B build/p4v5/measure.py
```

See [build/p2v2/README.md](build/p2v2/README.md),
[build/p3v4/README.md](build/p3v4/README.md),
[build/p4v5/README.md](build/p4v5/README.md), and
[docs/pcie-nvme-audit.md](docs/pcie-nvme-audit.md).

## 6. Post-Hardware-Testing Correction Workflow

Once physical Dell Precision T5810 probe runs (`build/p1v2/bin/real/EFI/BOOT/BOOTX64.EFI`) exist:
1. **Archive Sanitized Logs:** Strip any Service Tag, Asset Tag, MAC, or serials and commit sanitized cold-boot + S3-resume logs under `docs/hardware-runs/` (keep raw `IntelSetup.bin`/`Setup.bin` and full SPI dumps strictly local/untracked).
2. **Hardware Ground Truth Wins.** Live T5810 observations (`MSR 0x13A`, `MSR 0x194[20]`, `MSR 0x610[63]`, PCU MMCFG bus, `PCI0._CRS`, `PwsEc` `0xC9` unit scaling, S3 resume state) supersede offline assumptions. Update the driver logic accordingly. For `RequiresHardwareValidation` changes, edit `build/p2v1/gen_profile.py` and run `python build/p2v1/gen_profile.py` to regenerate `T5810BoardProfile.h`.
3. **Verify in OVMF First:** Reproduce any bug or hardware calibration update in the mock fixtures and pass the full QEMU/OVMF suite (`0` ASSERTs) before building a new physical test binary.
4. **Checkpoint & Manifest.** Use a fresh versioned directory for each milestone. The next available ROM directory is `build/p5v6/`. Regenerate `SHA256SUMS.txt`, update `handoff.md`, audit `git status`, and commit cleanly.
