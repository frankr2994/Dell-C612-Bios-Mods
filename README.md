# Dell C612 BIOS Mods (Precision T5810 A34)

Research, static firmware analysis, and offline UEFI tooling for the **Dell Precision T5810** workstation (Intel C612 / Grantley / BIOS **A34**), along with dedicated per-device and silicon research branches.

## Research Branches

| Branch | Focus |
|---|---|
| `main` | Full repository baseline and integration history. |
| `research/dell-t5810` | Dell Precision T5810 A34 phases (`p1v1`–`p5v5`), shared C612 packages, `T5810Probe` v3/v4, PCIe/NVMe & EC fan-control audits. |
| `research/dell-t7810` | Dell Precision T7810 A34 dual-socket Phase 0 audit and shared C612 packages. |
| `research/gigabyte-x99-ud4p` | Gigabyte GA-X99-UD4P F23c/F23f firmware research, setup exports, board baseline, and diagnostic probes. |
| `research/haswell-broadwell-cpu` | Non-device-specific Haswell-EP v3 (`0x306F2`) & Broadwell-EP v4 (`0x406F1`) CPU research, TBU reference & code, MSR/FIT guides, and official public Intel datasheets. |
| `research/x99-c612-firmware-components` | Cross-board Option ROM, EFI driver, microcode/ME, and Secure Boot `dbx` update review and audit playbook. |

## Status

| Phase | State | Notes |
|---|---|---|
| **Phase 0** — Static & SPI assessment | Complete | A34 PFS extraction verified, FV/module/IFR indices built, historical 16 MiB SPI dump audited read-only. |
| **Phase 1 (Offline v2)** — Hardened UEFI probe & static completion | Complete | Closed all 4 open static analysis items; hardened `T5810Probe.efi` v2 (`#GP` handler, audited MSRs, SCH5545 SIO discovery, IMC `0x200..0x23C`, DDR4 SPD SPA0/SPA1) verified across all 5 Q35/TCG OVMF runs. |
| **Phase 2 (Offline v1)** — Config backend, OC watchdog & EC telemetry spec | Complete | Deterministic 100-control `T5810BoardProfile.h`, reusable `T5810ConfigLib` (safety-gated NVRAM session, inverted `C75` polarity, 6-state evaluator, CRC32 `T5810ModConfig`, 3 OC profiles, hard voltage clamps, 2-failure Safe Mode watchdog), `DellEcIo`/`PwsEc` 9-temp/5-fan telemetry spec; 219/219 OVMF checks PASS. |
| **Phase 3 (Offline v1)** — Compact Native GOP Graphical Setup (`T5810Gui.efi`) | Complete | Standalone double-buffered GOP UI (`1280x720`, 8×16 bitmap font, keyboard + mouse, 6 tabs, Inspector, `F10` Diff & `F9` OC Profiles/Watchdog modals, live HII & `PwsEc` telemetry). Production `real` build is **112.0 KiB raw / 35.4 KiB LZMA** (< 300 KiB budget) and strictly read-only; 22/22 OVMF visual & functional checks PASS (16 PNGs verified). |
| **Phase 4 (Offline v1)** — Early DXE Driver (`T5810ModInitDxe.efi`) | Complete | Early `DXE_DRIVER` for Dell DXE FV (`BDB6C5ED`): 2-failure Safe Mode watchdog, pre-lock MSR `0x610`/`0x620`/`0x150` + Haswell-EP v3 TBU scaffold, A34-verified S3 Boot Script replay (`INFO` + `MEM_WRITE` + `PCI_CONFIG_WRITE` + 61-byte `<4 GiB` IA32 NVS thunk with `MSR 0x150` `RUN_BUSY` poll; zero broken `DISPATCH_2`), pre-`PciBus` ExtCap `0x0015` ReBAR gated on `Setup +0x2A`, and zero-patch `AMI_POST_MANAGER_PROTOCOL` `F2` hook (`5810D303-...`) with `Shift+F2`/`F1` + fail-safe stock fallback. Production `real` build is **27.5 KiB raw / 6.2 KiB LZMA** (combined GUI+DXE **41.6 KiB LZMA = 2.40%** of Dell DXE FV free space); **15 boots / 131/131 OVMF checks PASS**, 0 ASSERTs. |
| **Stage 5A–5C-WithTBU (Offline ROMs `p5v1`–`p5v5`)** | Offline-verified | Reproducible offline 8 MiB factory & 16 MiB private merge pipelines (`p5v5` is the latest assembled ROM: interactive v3 TBU GUI `p3v3` + WithTBU DXE `p4v4` + compacted FIT / relocated `0x306F2` microcode). Pending physical T5810 bench testing — no flashing or release. |
| **Offline PCIe Slots & Gated NVMe (`p2v2` + `p3v4` + `p4v5`)** | Complete (write-locked) | Schema `0x0202` `ConfigLib` (150 controls, default-off `Edk2NvmeEnable`, 390/390 OVMF), 6-slot PCIe & NVMe owner GUI (`p3v4`, 49/49 OVMF), and boot-latched gated `T5810NvmExpressDxe` (`p4v5`, 496/496 OVMF / 44 boots). Combined 3-module footprint: **204,800 B raw / 65,784 B LZMA** (`1,569,888 B` NoTBU / `1,535,040 B` WithTBU projected Dell DXE free). Ready for `p5v6` pending authorization. |
| **Hardware probing & `p5v6` assembly** | Pending authorization | No physical T5810 run, live variable backup, cold/S3 log, or flash exists yet. STOP gate before `p5v6` ROM assembly or any hardware execution. |

See [handoff.md](handoff.md) for the latest project checkpoint and resume gate.

## Repository Structure

```text
.
├── handoff.md                          # Current checkpoint, verified facts & resume gate
├── build/
│   ├── phase1-static-notes.md          # Initial five A34 static analysis investigations
│   ├── phase0-A34-v01/                 # Phase 0 report, 5,379-record IFR CSV, FFS index, verification
│   ├── p1v1/                           # Phase 0B SPI assessment & Phase 1 v1 baseline (preserved read-only)
│   ├── p1v2/                           # Hardened Phase 1 v2 (preserved read-only)
│   │   ├── phase1-static-addendum.md   # Resolved DXE dispatch, F2 routing, SCH5545 & ReBAR/MMIOH analysis
│   │   ├── README.md / SHA256SUMS.txt
│   │   ├── compile.py / build.cmd / fields.py / run.py
│   │   ├── ProbePkg/                   # EDK2 UEFI application source (ProbeMain.c + X64/MsrSafe.nasm)
│   │   ├── T5810Probe.efi              # Compiled production v2 read-only probe binary (28,672 B)
│   │   └── bin/real/EFI/BOOT/BOOTX64.EFI
│   ├── p2v1/                           # Offline Phase 2 v1 (preserved read-only)
│   │   ├── README.md / SHA256SUMS.txt
│   │   ├── ec-telemetry-notes.md       # DellEcIo (A48E3FDC), PwsEc (94FBA9BC) & T5810 9-temp/5-fan spec
│   │   ├── gen_profile.py              # Deterministic IFR-questions.csv -> T5810BoardProfile.h generator
│   │   ├── compile.py / build.cmd / run.py
│   │   ├── ConfigLib/                  # Reusable EDK2 package (T5810ConfigLib + T5810ConfigTest)
│   │   ├── T5810ConfigTest.efi         # Production write-blocked config test binary (33,280 B)
│   │   └── bin/real/EFI/BOOT/BOOTX64.EFI
│   ├── p3v1/                           # Offline Phase 3 v1 (preserved read-only)
│   │   ├── README.md / SHA256SUMS.txt
│   │   ├── gen_font.py / compile.py / build.cmd / run.py
│   │   ├── GuiPkg/                     # Double-buffered GOP UI (GopDraw.c, Telemetry.c, GuiApp.c, Font8x16.h)
│   │   ├── T5810Gui.efi                # Production read-only GOP GUI (114,688 B raw / 36,260 B LZMA)
│   │   └── bin/real/EFI/BOOT/BOOTX64.EFI
│   ├── p4v1/                           # Offline Phase 4 v1 (Stage 5A baseline, preserved)
│   ├── p4v2/ .. p5v5/                  # Offline Stage 5B, 5C-NoTBU & 5C-WithTBU (p5v5 = latest assembled ROM)
│   ├── p2v2/                           # Offline ConfigLib v2 (schema 0x0202, 150 controls, NVMe headers)
│   ├── p3v4/                           # Offline GOP GUI v4 (6-slot map, 4->V NVMe inspector, write-locked)
│   └── p4v5/                           # Offline DXE + gated T5810NvmExpressDxe (write-locked, ready for p5v6)
└── docs/
    └── pcie-nvme-audit.md              # Static A34 PCIe slot map, Dell bifurcation & NVMe coexistence audit
```

## Key Technical Findings (A34)

- **BIOS / SPI layout**: On the historical 16 MiB dump, BIOS starts at `0x800000` (`0x800000` bytes). From `0x8B0000` through end-of-flash it matches A34 exactly. Do **not** replace the `8,302,592`-byte descriptor ME 9.1.45.3000 region with the larger `9,248,768`-byte PFS update payload.
- **Total DXE dispatch order**: `DxeCore` dispatches all DXE drivers in both Dell DXE FV (`BDB6C5ED`, **1.69 MiB free**) and Main DXE FV (`5C60F367`, `984` B free) before `Bds` runs `ConnectRootBridgeHandlesBeforeEndOfDxe` (`PciBus::Start()`) and `SignalExitPmAuthProtocolEvent` (`EndOfDxe`). Drivers placed in Dell DXE FV are guaranteed to run before `PciBus` BAR sizing and `EndOfDxe`.
- **Exact `F2` POST routing**: `Bds` (`HandoffToTse`) calls `AMITSE`'s `AMI_POST_MANAGER_PROTOCOL` (`8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF`) `vtable[0]`, which polls `EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL` (`F2` = `0x0C` -> Setup, `F12` = `0x16` -> Boot Menu). Wrapping this protocol / `ReadKeyStrokeEx` from a Dell DXE FV driver needs zero binary patches to `Bds` or `AMITSE` and preserves a stock Setup fallback key.
- **OC lock (`MSR 0x194` bit 20)**: `PpmInitialize` sets bit 20 on `ExitPmAuth` using `IntelSetup +0x1271` (QID `C75`, **0 = lock enabled, 1 = lock disabled**, inverse to MSR bit 20). Setting `IntelSetup +0x1271 = 1` prevents locking on cold boot with **zero PEI binary patches required**.
- **A34 S3 Boot Script**: `S3Save` + `BootScriptHide*` + `S3Resume` execute the S3 boot script in **32-bit IA32 protected mode** (`DISPATCH_2` `0x09` ignores `Context` and calls a 32-bit pointer). `T5810ModInitDxe` avoids X64 `DISPATCH_2` completely and uses `INFORMATION` (`0x0A`), `MEM_WRITE` (`0x02`), `PCI_CONFIG_WRITE` (`0x04`), and a NASM-verified 61-byte `< 4 GiB` IA32 NVS `wrmsr` thunk (with bounded `MSR 0x150` `RUN_BUSY` polling) via `DISPATCH` (`0x08`).
- **`SCH5545` Super I/O & EC**: Has no legacy bank-switched SIO HWM ADC; thermal/fan control is owned by the SCH5545 8051 EC firmware via `DellEcIo` (`A48E3FDC-...`, I/O `0x910`/`0x911`) and `PwsEc` (`94FBA9BC-...`, EC cmd `0xC9`: 9 temps `0..8`, 5 non-contiguous fans `0,2,3,4,6`, 0 EC voltage probes). CPU/package thermals and VID are read via `#GP`-guarded MSRs (`0x198`/`0x1A2`/`0x19C`/`0x1B1`).
- **Large BAR / ReBAR**: `UncoreInitPeim` already configures a 256 GiB (up to 1 TiB) 64-bit MMIOH window (`+0xF75`, `+0xF71`), `PciRootBridge` does uncapped 64-bit top-down GCD allocation when `Setup +0x2A = 1`, and `AcpiPlatform` patches `PCI0._CRS` `FIX8` automatically. Stock `PciBus` lacks ExtCap `0x0015` (ReBAR), so ReBAR needs `Setup +0x2A = 1` plus a pre-`PciBus` DXE driver in Dell DXE FV (no DSDT or `PciRootBridge` patch expected).

## Building & Offline Testing (`build/p4v1/`)

Prerequisites (local toolchain excluded from Git): Visual Studio 2022 Community, EDK2 `edk2-stable202611` under `toolchain/edk2`, NASM 3.02, Python 3 (`pyfatfs` + `Pillow`), and QEMU/OVMF.

```powershell
# Build all 4 DXE targets + OVMF harness & verify combined Dell DXE FV LZMA budget
python build/p4v1/compile.py real v4 v3 unlocked

# Run automated 15-boot QEMU/OVMF suite (131 checks: real, v4, v3, unlocked, rebar, f2-hook, 3-boot safemode)
python build/p4v1/run.py
```

Production `build/p4v1/T5810ModInitDxe.efi` (`bin/real/T5810ModInitDxe.efi`) SHA-256:
```text
1764c7e445ea6477a97d1b636806e2308c70c4f569240771d86dfde4576cf8d2
```

## Safety & Privacy Policy

- **No OEM firmware or machine-specific data is committed.** Full SPI dumps, extracted BIOS/FFS/ACPI binaries, decompiled OEM modules, QEMU test images, screenshots, Service Tags, Asset Tags, MAC addresses, DVAR/OA3 licensing data, proprietary tools, NDA documents, and unrelated motherboard files are excluded via `.gitignore`.
- **Read-only production binaries.** Real-hardware NVRAM writes remain hard-disabled (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`). Mock/test builds (`v4`, `v3`, `unlocked`, `gp`) are gitignored and strictly for isolated TCG/OVMF testing.
