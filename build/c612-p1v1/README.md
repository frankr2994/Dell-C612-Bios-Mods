# C612 Probe v1

Read-only UEFI application for Dell Precision Tower 5810 and Tower 7810 A34. The build requires one board. Each target produces its own `bin/<board>/C612Probe.efi` and removable-media path `bin/<board>/EFI/BOOT/BOOTX64.EFI`.

```powershell
python build/c612-p1v1/compile.py --board t5810
python build/c612-p1v1/run.py --board t5810
python build/c612-p1v1/compile.py --board t7810
python build/c612-p1v1/run.py --board t7810
```

The probe always reports to the console. It also creates `C612Probe.log` on its own boot medium when the loaded image resolves to a writable removable USB FAT32 volume and the log does not exist. Repeated captures need a fresh destination or the previous log moved off the boot medium. The application never writes a firmware variable, MSR, SPI register or PCI configuration register. It logs SMBIOS Type 1/2 model data without serial numbers, service tags or system UUIDs, and Type 9 buses with the unmodified downstream fields. The Setup variables are read for metadata, with no payload backups emitted.

- CPU sampling uses blocking EFI MP Services dispatch on each enabled AP and a local call on the BSP. The guarded `RDMSR` helper temporarily replaces only that processor's IDT pointer, chains unexpected #GP faults to its original handler, and restores the IDT and interrupt state before the callback returns. Missing, invalid or unsupported readings are reported explicitly. The microcode revision is the existing `MSR 0x8B` readback after CPUID. The probe never clears the revision latch with a write. [UEFI PI MP Services](https://uefi.org/specs/PI/1.8A/V2_DXE_Boot_Services_Protocols.html)
- PCI I/O enumeration covers the firmware's active roots, bridges and endpoints. The log includes bridge bus ranges, negotiated link speed and width, ReBAR/SR-IOV capability offsets, and the NVMe owner from PCI I/O `BY_DRIVER` records. PCI Root Bridge I/O supplies bus and memory windows.
- Native checks require the selected A34 SMBIOS identity, exact Setup store lengths under the stock GUID, and a non-virtual environment. SPI/uncore also require a supported Grantley signature. The SPI reader validates LPC device identity and RCBA decode before reading BIOS_CNTL, HSFS and PR0–PR4. The uncore scan lists discovered PCU buses and resolves candidate RAPL ECAM addresses through MCFG. A candidate bus is not assigned a package number from its numeric value. Correlate it with the live per-package results. [Intel C610 PCH datasheet](https://www.intel.cn/content/dam/www/public/us/en/documents/datasheets/x99-chipset-pch-datasheet.pdf#page=769)
- EC polling uses the read-only no-`This` PwsEc health and data methods with the selected board's sparse channel map. Record missing or failed channels separately and retain raw values for physical scaling checks.

Both Q35/TCG boots passed with zero OVMF ASSERTs. The T5810 fixture sampled two logical CPUs on one virtual socket. The T7810 fixture sampled four logical CPUs across two virtual sockets. Each sample recovered the deliberately faulting x2APIC MSR read. The runner verified FAT32 USB logging, four seeded variable sizes and attribute masks, a fixture Type 9 downstream bus, bridge discovery and the OVMF NVMe driver GUID. Native SPI/uncore and EC checks declined in both guests.

The bench evidence still includes physical cold and resumed register captures, firmware S3 script/AP restore ordering, EC scaling, real socket-to-PCU correlation, variable backups and recovery testing. This UEFI application can collect read-only snapshots. It has no stock S3 script capture, recovery, ePSA, firmware flashing or post-OS resume mechanism. Keep private logs in ignored storage and review before sharing.

The [manifest](SHA256SUMS.txt) includes the tracked package files and local verified EFI outputs. Local EFI bytes can differ after rebuilding with a different toolchain.
