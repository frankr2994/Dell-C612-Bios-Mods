# Dell C612 BIOS Mods (Precision T5810 A34)

Research, static firmware analysis, and offline UEFI probe tooling for the **Dell Precision T5810** workstation (Intel C612 / Grantley / BIOS **A34**).

## Status

| Phase | State | Notes |
|---|---|---|
| **Phase 0** — Static & SPI assessment | Complete | A34 PFS extraction verified, FV/module/IFR indices built, historical 16 MiB SPI dump audited read-only. |
| **Phase 1 (Offline)** — Read-only UEFI probe | Built & tested | EDK2 `T5810Probe.efi` compiled (production + 3 synthetic mock profiles) and verified in Q35/TCG QEMU with OVMF. |
| **Hardware probing** | Not started | No physical T5810 run, live variable backup, cold boot log, or S3 resume log exists yet. |
| **Phase 2+** — Modifications / ROM building | Not authorized | No modified ROM or flash image has been produced or flashed. |

See [handoff.md](handoff.md) for the latest project checkpoint and resume gate.

## Repository Structure

```text
.
├── handoff.md                          # Current checkpoint, verified facts & resume gate
├── build/
│   ├── phase1-static-notes.md          # Five A34 static analysis investigations
│   ├── phase0-A34-v01/
│   │   ├── Phase0.md                   # Phase 0 read-only A34 layout & setup report
│   │   ├── IFR-questions.csv           # 5,379 static IFR question records (Platform + SetupPrep)
│   │   ├── modules.csv                 # FFS module index by parent FV and offset
│   │   ├── PEI-observations.txt        # Selected PEI disassembly observations
│   │   ├── verification.txt            # PFS/FV/FIT/microcode hash and checksum checks
│   │   └── T5810-A34-System-BIOS.bin.{guids.csv,report.txt}
│   └── p1v1/
│       ├── README.md                   # Build, QEMU test & hardware safety notes
│       ├── Phase0B.md                  # Historical 16 MiB SPI region & NVAR assessment
│       ├── spi-evidence.txt            # Region hashes, IFD masks & NVAR chain checks
│       ├── nvar-index.csv              # NVAR metadata index (no secret/tag values)
│       ├── audit.py                    # Read-only SPI/NVAR audit script
│       ├── compile.py / build.cmd      # EDK2 build scripts for T5810Probe.efi
│       ├── fields.py                   # Generates ProbePkg/Fields.h from IFR-questions.csv
│       ├── run.py                      # Private Q35/TCG QEMU + OVMF test runner
│       ├── scripts/Report.java         # Ghidra headless decompiler export script
│       ├── ProbePkg/                   # EDK2 UEFI application source (ProbeMain.c, etc.)
│       ├── T5810Probe.efi              # Compiled production read-only probe binary
│       └── bin/real/EFI/BOOT/BOOTX64.EFI
```

## Key Technical Findings (A34)

- **BIOS / SPI layout**: On the historical 16 MiB dump, BIOS starts at `0x800000` (`0x800000` bytes). From `0x8B0000` through end-of-flash it matches the A34 PFS System BIOS exactly (build date 2020-10-19).
- **Intel ME 9.1.45.3000**: Five manifest headers match the A34 PFS ME update slices. Do **not** replace the `8,302,592`-byte descriptor ME region with the larger `9,248,768`-byte PFS update payload.
- **IFD & protections**: Descriptor master masks are permissive, but runtime `BIOS_CNTL`, protected ranges, SMM restrictions, and fused Boot Guard state cannot be determined from an offline dump.
- **Variable stores**: `IntelSetup` (`0x165E` bytes) and `Setup` (`0x3F1` bytes) share GUID `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. Keep store IDs scoped to the source form package. Raw NVAR flags are distinct from runtime `GetVariable` attributes.
- **OC lock (`MSR 0x194` bit 20)**: `PpmInitialize` sets bit 20 under policy control copied from `IntelSetup +0x1271`. IFR question `C75` uses **0 = lock enabled, 1 = lock disabled** (inverse to the MSR bit).
- **Above 4G Decoding**: `Setup +0x70` is dynamically populated by `SetupPrep` and gates `Setup +0x2A`. `IntelSetup +0x54` is a separate 64-bit PCI resource allocation field. `PCI0._CRS` uses a `FIX8` QWord template populated by `AcpiPlatform`.
- **FV free space** (never sum these budgets): Physical parent FV `1,360,632` aligned bytes; decompressed Dell DXE `1,775,000` bytes; main DXE `984` bytes.

## Building & Offline Testing

Prerequisites (local toolchain excluded from Git):
- Visual Studio 2022 Community (VC tools)
- EDK2 `edk2-stable202611` under `toolchain/edk2`
- NASM, Python 3 (with `pyfatfs` under `toolchain/python`), and QEMU/OVMF

From the repo root in PowerShell (see [build/p1v1/README.md](build/p1v1/README.md) for full details):

```powershell
.\build\p1v1\build.cmd tools        # Only needed to rebuild EDK2 BaseTools
python build/p1v1/compile.py v4 v3 unlocked real
python build/p1v1/run.py real
python build/p1v1/run.py v4
python build/p1v1/run.py v3
python build/p1v1/run.py unlocked
```

Production `T5810Probe.efi` (`bin/real/EFI/BOOT/BOOTX64.EFI`) SHA-256:
```text
15ca1a26b000aec48ff51d4a6e4d0a66f6bb9e6e13e7d933f4c744dc40ec25f6
```

## Safety & Privacy Policy

- **No OEM firmware or machine-specific data is committed.** Full SPI dumps, extracted BIOS/FFS/ACPI binaries, decompiled OEM modules, QEMU test images, Service Tags, Asset Tags, MAC addresses, DVAR/OA3 licensing data, proprietary tools, and NDA documents are excluded via `.gitignore`.
- **Read-only production probe.** Only `build/p1v1/bin/real/` is intended for eventual hardware use. Mock builds (`smoke`, `v3`, `v4`, `unlocked`) are ignored by Git and strictly for isolated TCG/OVMF testing—never run them on real hardware.
- Before any future firmware write or flash work, require fresh matched programmer reads, separate live backups, cold and S3 resume logs, preserved Dell BDS/AMITSE recovery paths, and re-verification of padding, FIT, ACPI, and region diffs.
