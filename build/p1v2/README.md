# T5810 Phase 1 Offline Lab (v2)

Hardened read-only UEFI probe (`build/p1v2/`) closing out Offline Phase 1 gaps from `handoff.md`. Only the [production application](T5810Probe.efi) or [real USB tree](bin/real/) belongs on physical hardware. Mock/test builds (`v4`, `v3`, `unlocked`, `gp`) are isolated TCG/OVMF tests and are excluded from Git. No ROM was modified.

## Upgrades in v2 over `build/p1v1/`

1. **`#GP` Exception Recovery Handler (`EFI_CPU_ARCH_PROTOCOL` + `X64/MsrSafe.nasm`):**
   - Registers a `#GP` handler (`EXCEPT_X64_GP_FAULT`) guarding an exact `rdmsr` instruction label (`gSafeRdmsrRip` -> `gSafeRdmsrResumeRip`).
   - Any unsupported/fused-off MSR logs `GP_FAULT` cleanly and continues instead of hanging POST.
   - Unregisters cleanly before exiting.
2. **Audited Haswell-EP (`0x306F2`) / Broadwell-EP (`0x406F1`) MSR Table:**
   - Probes `0x3A`, `0xCE`, `0x13A` (optional Boot Guard `SACM_INFO`), `0x150` (optional OC mailbox snapshot), `0x194`, `0x1A2` (`TjMax`), `0x19C` (CPUID.06H DTS-gated core temp), `0x1B1` (CPUID.06H PTM-gated pkg temp), `0x1AD`, `0x1AE`, `0x1AF` (optional >16C turbo limits), `0x606` (RAPL units), `0x610` (PL1/PL2 watts & lock), `0x611`, `0x620` (uncore ratio limits).
3. **`SCH5545` Super I/O & EC Discovery (Read-Only):**
   - Checks `DxeSioEmi` (`3B63BCF5-...`), `DellEcIo` (`A48E3FDC-...`), and `DellThermInfoConfig` (`4093DA92-...`) protocol presence.
   - On native Dell 5810 A34 only (skipped in QEMU/OVMF): inspects PCH LPC `00:1F.0` I/O decode registers (`0x80..0x93`), enumerates `SCH5545`/`ECE5048` SIO config space (`0x2E`/`0x2F`: `0x55` enter, `CR 0x20`/`0x21` chip ID/rev, active LDNs `0x00..0x0F`, LDN `0x0C` EMI base `CR 0x67:0x66` & host base `CR 0x73:0x72`, `0xAA` exit), and reads passive EMI (`emiBase+8`) and `0x910`/`0x911` index-0 status without issuing EC write commands.
4. **Extended IMC Timing & DIMM Readout:**
   - Uses 64-bit UEFI `ExtendedRegister` Root Bridge PCI reads to capture IMC channel extended space `0x200..0x23C` (`TCDBP`, `TCRAP`, `TCRFP`) plus `DIMMMTR` (`0x80..0x88`) and `MCMTR` (`0x7C`), alongside raw `0x40..0xFC` dwords and PCU `MC_BIOS_REQ`/`MC_BIOS_DATA`.
5. **DDR4 SPD SPA0/SPA1 Page Switching:**
   - Reads full 256-byte Page 0 and safely switches via JEDEC EE1004 `SPA1` (`0x37`) to read Page 1 (manufacturer ID, part number, XMP 2.0 header at offset `0x80`), always restoring `SPA0` (`0x36`) afterwards.

## Reproduce

Run from the workspace root in PowerShell:

```powershell
python build/p1v2/compile.py v4 v3 unlocked gp real
python build/p1v2/run.py real
python build/p1v2/run.py gp
python build/p1v2/run.py v4
python build/p1v2/run.py v3
python build/p1v2/run.py unlocked
```

See [phase1-static-addendum.md](phase1-static-addendum.md) for the resolved DXE dispatch, `F2` routing, `SCH5545`, and 64-bit MMIO/ReBAR findings, and [SHA256SUMS.txt](SHA256SUMS.txt) for verified v2 hashes.
