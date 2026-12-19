# Dell C612 BIOS Mods (Precision T5810 A34)

Research, static firmware analysis, and offline UEFI probe tooling for the **Dell Precision T5810** workstation (Intel C612 / Grantley / BIOS **A34**).

## Status

| Phase | State | Notes |
|---|---|---|
| **Phase 0** — Static & SPI assessment | Complete | A34 PFS extraction verified, FV/module/IFR indices built, historical 16 MiB SPI dump audited read-only. |
| **Phase 1 (Offline v2)** — Hardened UEFI probe & static completion | Complete | Closed all 4 open static analysis items; hardened `T5810Probe.efi` v2 (`#GP` handler, audited MSRs, SCH5545 SIO discovery, IMC `0x200..0x23C`, DDR4 SPD SPA0/SPA1) verified across all 5 Q35/TCG OVMF runs. |
| **Phase 2 (Offline v1)** — Config backend, OC watchdog & EC telemetry spec | Complete | Deterministic 100-control `T5810BoardProfile.h`, reusable `T5810ConfigLib` (safety-gated NVRAM session, inverted `C75` polarity, 6-state evaluator, CRC32 `T5810ModConfig`, 3 OC profiles, hard voltage clamps, 2-failure Safe Mode watchdog), `DellEcIo`/`PwsEc` 9-temp/5-fan telemetry spec; 219/219 OVMF checks PASS. |
| **Hardware probing** | Not started | No physical T5810 run, live variable backup, cold boot log, or S3 resume log exists yet. |
| **Phase 3+** — GOP GUI / DXE Init / ROM building | Not authorized | STOP gate for review before Phase 3 (`T5810Gui.efi`). Real-hardware NVRAM writes remain disabled (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`). |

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
│   └── p2v1/                           # Offline Phase 2 v1 (latest)
│       ├── README.md / SHA256SUMS.txt
│       ├── ec-telemetry-notes.md       # DellEcIo (A48E3FDC), PwsEc (94FBA9BC) & T5810 9-temp/5-fan spec
│       ├── gen_profile.py              # Deterministic IFR-questions.csv -> T5810BoardProfile.h generator
│       ├── compile.py / build.cmd / run.py
│       ├── ConfigLib/                  # Reusable EDK2 package (T5810ConfigLib + T5810ConfigTest)
│       ├── T5810ConfigTest.efi         # Production write-blocked config test binary (33,280 B)
│       └── bin/real/EFI/BOOT/BOOTX64.EFI
```

## Key Technical Findings (A34)

- **BIOS / SPI layout**: On the historical 16 MiB dump, BIOS starts at `0x800000` (`0x800000` bytes). From `0x8B0000` through end-of-flash it matches A34 exactly. Do **not** replace the `8,302,592`-byte descriptor ME 9.1.45.3000 region with the larger `9,248,768`-byte PFS update payload.
- **Total DXE dispatch order**: `DxeCore` dispatches all DXE drivers in both Dell DXE FV (`BDB6C5ED`, **1.69 MiB free**) and Main DXE FV (`5C60F367`, `984` B free) before `Bds` runs `ConnectRootBridgeHandlesBeforeEndOfDxe` (`PciBus::Start()`) and `SignalExitPmAuthProtocolEvent` (`EndOfDxe`). Drivers placed in Dell DXE FV are guaranteed to run before `PciBus` BAR sizing and `EndOfDxe`.
- **Exact `F2` POST routing**: `Bds` (`HandoffToTse`) calls `AMITSE`'s `AMI_POST_MANAGER_PROTOCOL` (`8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF`) `vtable[0]`, which polls `EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL` (`F2` = `0x0C` -> Setup, `F12` = `0x16` -> Boot Menu). Wrapping this protocol / `ReadKeyStrokeEx` from a Dell DXE FV driver needs zero binary patches to `Bds` or `AMITSE` and preserves a stock Setup fallback key.
- **OC lock (`MSR 0x194` bit 20)**: `PpmInitialize` sets bit 20 on `ExitPmAuth` using `IntelSetup +0x1271` (QID `C75`, **0 = lock enabled, 1 = lock disabled**, inverse to MSR bit 20).
- **`SCH5545` Super I/O & EC**: Has no legacy bank-switched SIO HWM ADC; thermal/fan control is owned by the SCH5545 8051 EC firmware via `DellEcIo` (`A48E3FDC-...`, I/O `0x910`/`0x911`), while LDN `0x0C` `CR 0x67:0x66` EMI serves DASH/MCTP. CPU/package thermals are directly readable via MSRs `0x1A2`/`0x19C`/`0x1B1`.
- **Large BAR / ReBAR**: `UncoreInitPeim` already configures a 256 GiB (up to 1 TiB) 64-bit MMIOH window (`+0xF75`, `+0xF71`), `PciRootBridge` does uncapped 64-bit top-down GCD allocation when `Setup +0x2A = 1`, and `AcpiPlatform` patches `PCI0._CRS` `FIX8` automatically. Stock `PciBus` lacks ExtCap `0x0015` (ReBAR), so ReBAR needs `Setup +0x2A = 1` plus a pre-`PciBus` DXE driver in Dell DXE FV (no DSDT or `PciRootBridge` patch expected).

## Building & Offline Testing (`build/p1v2/`)

Prerequisites (local toolchain excluded from Git): Visual Studio 2022 Community, EDK2 `edk2-stable202611` under `toolchain/edk2`, NASM 3.02, Python 3 (`pyfatfs` under `toolchain/python`), and QEMU/OVMF.

```powershell
python build/p1v2/compile.py v4 v3 unlocked gp real
python build/p1v2/run.py real
python build/p1v2/run.py gp
python build/p1v2/run.py v4
python build/p1v2/run.py v3
python build/p1v2/run.py unlocked
```

Production `build/p1v2/T5810Probe.efi` (`bin/real/EFI/BOOT/BOOTX64.EFI`) SHA-256:
```text
2c7ebcde3cb4bfb4699ed8add5e1a08febe5c70157ddc9126108901b05d4f185
```

## Safety & Privacy Policy

- **No OEM firmware or machine-specific data is committed.** Full SPI dumps, extracted BIOS/FFS/ACPI binaries, decompiled OEM modules, QEMU test images, Service Tags, Asset Tags, MAC addresses, DVAR/OA3 licensing data, proprietary tools, NDA documents, and unrelated motherboard files are excluded via `.gitignore`.
- **Read-only production probe.** Only `build/p1v2/bin/real/` is intended for eventual hardware use. Test/mock builds (`v4`, `v3`, `unlocked`, `gp`) are gitignored and strictly for isolated TCG/OVMF testing.
