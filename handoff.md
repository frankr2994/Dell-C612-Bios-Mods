# Dell Precision T5810 firmware project handoff

**Paused at the user's request on 2026-12-19. Phase 0 approved. Offline Phase 1 built and tested. Phase 2 is not authorized.** No T5810 is currently running. No physical probe log, real runtime variable backups, cold boot measurements or S3 measurements exist. No modified ROM or flash image was produced.

## Start here

- [Historical SPI report](build/p1v1/Phase0B.md), [verification](build/p1v1/spi-evidence.txt), [NVAR inventory](build/p1v1/nvar-index.csv)
- [Five static analysis questions](build/phase1-static-notes.md), [Ghidra output](build/p1v1/decomp/), [disassembled DSDT](build/p1v1/DSDT.dsl)
- [Build and test instructions](build/p1v1/README.md), [probe source](build/p1v1/ProbePkg/ProbeMain.c), [runner](build/p1v1/run.py)
- [Production EFI](build/p1v1/T5810Probe.efi) and [removable-media layout](build/p1v1/bin/real/). SHA-256 15ca1a26b000aec48ff51d4a6e4d0a66f6bb9e6e13e7d933f4c744dc40ec25f6.
- [Phase 0 report](build/phase0-A34-v01/Phase0.md), [A34 IFR question index](build/phase0-A34-v01/IFR-questions.csv), [FFS index](build/phase0-A34-v01/modules.csv)
- [QEMU logs and private test images](build/p1v1/runs/). The folder named real means the production binary running under OVMF. It contains no physical Dell measurements.

## Verified checkpoint

Dell/freshbios.bin is the original 16 MiB SPI dump. SHA-256 f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539. BIOS starts at 800000h. From 8B0000h to the end the image matches A34. ME manifests report 9.1.45.3000. Never replace the ME region with the larger PFS update. Descriptor master masks are permissive. Runtime write protections and Boot Guard enforcement remain unknown. Preserve MAC, Service Tag, asset, licensing, DVAR and both NVAR banks. Do not publish dumps, raw exports or extracted machine data. The existing X99-UD4P/UD5W files and BIOSData exports are unrelated.

A34 IntelSetup (165Eh bytes) and Setup (3F1h bytes) share EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9. Keep store IDs scoped to the source form package. The two historical banks contain different values. Raw NVAR flags are not runtime attributes. The 5,379 IFR records are static evidence only.

PpmInitialize writes MSR 194h bit 20 under policy control. IntelSetup +1271h C75 uses **0 for enabled lock, 1 for disabled lock**, inverse to the register bit. The mock fixtures and tests were corrected and rerun. OcInit reads IntelSetup and accesses the OC mailbox in PEI. CB1 and CB2 are question IDs. Setup +70h is dynamically populated by SetupPrep and gates +2Ah. IntelSetup +54h is a separate 64-bit allocation setting. PCI0._CRS has a QWord template populated by AcpiPlatform.

The physical parent FV has 1,360,632 aligned free bytes. Decompressed Dell DXE has 1,775,000 and main DXE has 984. Never add these budgets. No deletion approved. The total DXE order, POST F2 path, actual sensor channels, large BAR allocation and need for any firmware patches remain unresolved.

## Offline acceptance

VS2022, EDK2 stable202611, NASM and QEMU/OVMF work. See README for the exact local layout. The minimal smoke app passed via serial. Production and three mock builds booted via FAT32 USB emulation and ended with status OK. Production correctly saw no Dell stores. All three mocks checked synthetic variable content in guest pflash and exported 5,726-byte IntelSetup.bin and 1,009-byte Setup.bin. The fixture profiles are locked v4, locked v3 and unlocked v3. Only bin/real is intended for eventual hardware. Mock binaries can seed NVRAM in a fresh TCG VM. Each run recreates its own test media.

The probe uses CPU and board gating without a #GP recovery handler. Review optional MSR availability before hardware use. Mailbox readback is passive. IMC timings are raw, SPD is current-page only, and no live SCH5545 channels are decoded. Firmware protocol presence and nominal sensor metadata are logged. QEMU verifies the software path only.

## Resume gate

Wait for explicit user direction. If Phase 2 is approved for offline work, start with the A34 IFR index and three synthetic fixtures. Keep all real write paths disabled until live identity, stores, attributes, policy effects and recovery have been validated. Do not infer that a matching size makes a setting safe to write. A later hardware test needs cold and resume logs and separate backups. Preserve original images, use versioned build directories and SHA-256 manifests, retain Dell BDS/AMITSE and fallback entry. Require two-failure safe mode and a recovery mechanism for pre-DXE training failures before OC work. Recheck all stock padding, FIT, ACPI and region differences before any Phase 5 image. Stop at each requested review gate.
