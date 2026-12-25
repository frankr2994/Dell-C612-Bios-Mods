# Sanitized Hardware Run Logs (Dell Precision T5810 A34)

Archive for **sanitized** cold-boot and S3-resume hardware evidence captured with [`build/c612-p1v4/`](../../build/c612-p1v4/README.md) (`T5810Probe v4`).

## Mandatory Privacy Scrubbing Before Committing

Never commit raw `T5810-xxx/` folders, `.bin` variable dumps (`Setup.bin`, `IntelSetup.bin`, `BifurcationData.bin`, `ModConfig.bin`), or SPI dumps. Before committing any `.md` run summary here, confirm **zero** occurrences of:

- Dell Service Tag / Express Service Code / Asset Tag
- System UUID, motherboard/chassis/DIMM/NVMe serial numbers
- Ethernet MAC addresses
- Windows OA3 / MSDM product keys
- Local workstation usernames or absolute local file paths

## Required Evidence Fields (Cold Boot + S3 Resume)

Each sanitized run summary (`YYYY-MM-DD-t5810-<cpu>-<cold|s3>.md`) should record:

1. **Identity & Capture Gate:** BIOS version (`A34`), CPUID signature (`0x306F2` or `0x406F1`), microcode rev (`MSR 0x8B`), logical CPU count, `fixture=0`, `GATE native=1 layout=1`, `guard == sampled == enabled`.
2. **Security & Lock State:** `MSR 0x13A` (`BOOT_GUARD_SACM_INFO`), `MSR 0x194` (`[20]` OC Lock, `[19:17]` OC Bins), `MSR 0x610[63]` (RAPL Lock), `MSR 0xCE[28]`.
3. **PCU / ACPI / PCIe:** ACPI `MCFG` base/bus range, `FACP` PM timer block, `CpuCsrAccess` PCU RAPL MMIO resolution (`0x0A0040E8`/`0x0A0040EC`), live `PCI0._CRS` 64-bit MMIOH window, detected PCIe slot links & NVMe driver ownership.
4. **EC Telemetry:** `PwsEc` (`94FBA9BC-...`) thermal (9 probes) and fan (5 probes) health/units, plus direct `DellEcIo` post-`ReadyToBoot` status.
5. **Variable Store Attributes:** Exact byte lengths and UEFI variable attributes for `Setup` (`1,009 B`) and `IntelSetup` (`5,726 B`) — values only for non-identifying settings (`+0x1271`, `+0x14B3`, `+0x2A`, `+0x6A`/`+0x6B`, `+0xDB`/`+0x54`/`+0x25C`).
