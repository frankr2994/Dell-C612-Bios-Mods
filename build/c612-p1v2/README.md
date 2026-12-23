# V4TurboProbe v1

Standalone X64 UEFI application for turbo ratio and BCLK strap research. It captures a snapshot on each boot. The primary target is the GA-X99-UD4P on F23c with the E5-2697A v4. The Dell builds use the T5810 and T7810 A34 layouts. This is an offline build. Physical execution requires the project's separate bench approval and recovery prerequisites. [Current handoff](../../handoff.md) · [Research and predicted fields](../../docs/firmware/xeon-v4-turbo-and-cpu-strap-evidence.md#first-reverse-engineering-target-on-stock-f23c)

## Outputs

| Build argument | Required SMBIOS identity | Local EFI |
| --- | --- | --- |
| `--board ud4p` | Board `X99-UD4P-CF`, BIOS `F23c` | [Gigabyte V4TurboProbe.efi](bin/ud4p/V4TurboProbe.efi) |
| `--board t5810` | Dell Inc., Dell Precision Tower 5810, BIOS A34 | [T5810 V4TurboProbe.efi](bin/t5810/V4TurboProbe.efi) |
| `--board t7810` | Dell Inc., Dell Precision Tower 7810, BIOS A34 | [T7810 V4TurboProbe.efi](bin/t7810/V4TurboProbe.efi) |

Each `bin/<board>/` also contains a byte-identical `EFI/BOOT/BOOTX64.EFI`. The named application is the shell entry point. The other path is the removable-media entry point. The probe takes no arguments and returns to the firmware on completion. Keep the EFI files, logs and guest disks local.

The application creates the first unused `V4P-000.TXT` through `V4P-999.TXT` in the root of the writable removable FAT32 USB volume it launched from. It declines other volumes. Each log is ASCII with CRLF line endings. Keep a log private and label its copy with the CPU, boot type and settings associated with that run. A complete file ends with `END V4TURBOPROBE`. Check the console for final flush/close errors. A complete log can contain skipped sections, missing protocols, unreadable MSRs or partial MP coverage.

## Reading the evidence

1. **Check the identity.** For a physical capture expect `fixture=0`, `virtual=0`, `GATE native=1 layout=1`, and enabled, sampled and guarded MP counts that agree. Native reads require Intel `0x406F1` or comparison `0x306F2`, exact board/BIOS identity, and matching Setup and IntelSetup lengths. The UD4P sizes are `0x4EC/0x17CD` and Dell sizes are `0x3F1/0x165E`. Mismatches retain identification and store metadata. Unknown layouts skip vendor offsets and native hardware queries.
2. **Trace the ratio request.** On F23c compare the active-count Setup word, corresponding `HOB_ROW` min, max, source, working value and MSR byte, then the `PACKAGE` selector. Source is the firmware's capability record, working is a retained intermediate value, and MSR is a later sample. An Auto value of `FFFF` can become zero in the working record. The predicted layout needs confirmation on the first physical run. DXE can refresh the handoff after PEI. A missing HOB or `msr_valid=0` means that comparison is unavailable. An observed difference alone cannot identify the first writer. The F23c HOB decoder requires a uniquely matched 0x2400-byte record in a bounded memory map. The separate provider check requires verified image, interface and callback anchors. [Handoff.c](V4ProbePkg/Handoff.c)
3. **Compare processors.** Each enabled CPU is sampled serially with a private IDT for guarded MSR reads. A missing MP protocol falls back to the BSP. The processor line gives package/core/thread/APIC, signature, TSC and guard status. Raw MSRs include the existing revision latch after CPUID, Platform Info, Flex Ratio, turbo limits, power, thermal, current performance, idle residency, OC mailbox snapshot, candidate gear register and `0x690` limit reasons. A `valid=0` fault has no usable value. A valid zero is logged separately. Package summaries use the first sampled CPU and flag differences in signature, revision, selector or table. The core-count hint comes from `0x35`. [Cpu.c](V4ProbePkg/Cpu.c)
4. **Interpret the limits.** For v4 the table selector is `0x1AC[63]`. For v3 it is `0x1AF[63]`. A selected override and programmable limits do not establish permission to exceed a factory bin. On v4 `0x690[10]` is the current multi-core turbo limitation and bit 26 is a historical indication. The probe captures preboot state. A sustained all-core result needs separate time-aligned OS workload measurements. [Intel SDM Vol. 4, tables 2-36 and 2-38](https://cdrdv2-public.intel.com/874253/335592-090-sdm-vol-4.pdf#page=352)
5. **Trace the clock request.** Compare saved MIT/ICC and preboot fields, `IccData[9]`, ME `GS_SHDW1`, retained HOB flags, live provider state, ICC Current/Boot/Default and the PM-timer estimates. Divider codes 0/1/2/3 are 5:5, 5:4, 5:3 and 5:2. A staged Boot value, ME shadow, advertised range or PCIe link speed cannot establish the effective DMI/PEG reference clock. F23c ICC and SMBus getters require matching v4, X99 LPC, MEI and PMBASE. The Dell targets report the ICC protocol's presence and use A34-specific policy fields. [Policy.c](V4ProbePkg/Policy.c) · [Platform.c](V4ProbePkg/Platform.c)
6. **Check timer validity.** Three short BSP samples use a verified PCH timer and wrap-safe ticks. The report includes beginning/end APERF, MPERF, request, status, thermal, energy and clipping data. The busy ratio is scaled by 1000. TSC divided by the nominal ratio is a reference estimate. A fixed-ratio APERF estimate also requires explicit turbo-off, matching endpoint ratios and MPERF close to TSC. Firmware interruptions and invariant TSC behavior can affect interpretation.

The only output operation on the host medium is the numbered log. No MSR writes, mailbox commands, variable writes, PCI configuration writes, clock setters, watchdog changes, resets or firmware updates are implemented. The passive microcode latch may be stale. The application uses firmware ICC getter calls and SMBus command-zero block reads on the traced F23c candidate addresses. These queries involve controller transactions. It never exports full setup stores, memory dumps, UUIDs, MACs, service tags or serial numbers.

## Offline reproduction

All 10 Q35/OVMF boots passed with zero ASSERTs. The suite sampled 56 logical CPUs across those boots, with 48 MSR entries per CPU. The production UD4P case included a 16-core, 32-thread guest. T7810 used two virtual packages. The fixture retained distinct 34× source and 35× working values in row 3, and 125.04 MHz Boot versus 100 MHz Current in ICC. It also checked timer rollover, rejection of a stalled timer, a 20× counter ratio, and malformed, duplicate and truncated HOB rejection. These are virtual test results.

From the repository root in PowerShell with the project EDK2, NASM, Visual Studio, Python toolchain and QEMU/OVMF installed:

```powershell
foreach ($board in 'ud4p','t5810','t7810') {
    python -B build/c612-p1v2/compile.py --board $board
    if ($LASTEXITCODE) { throw "Build failed for $board" }
    python -B build/c612-p1v2/compile.py --board $board --fixture
    if ($LASTEXITCODE) { throw "Fixture failed for $board" }
    python -B build/c612-p1v2/run.py --board $board
    if ($LASTEXITCODE) { throw "OVMF failed for $board" }
}
```

The build disassembles executable sections with Capstone and checks the X64 EFI application type, one guarded RDMSR site and the absence of WRMSR and direct port outputs. `run.py` uses isolated Q35/TCG guests. The production path verifies logging, a preexisting file, MP sampling and deliberate virtual-only fault recovery. The separate `runs/<board>/V4Fixture.efi` runs only under TCG and supplies synthetic MSR and handoff records. A shortened IntelSetup case exercises length rejection. Simulated clocks, ratio tables and ME data test the decoders. Actual Dell and Gigabyte firmware, real MSR behavior and physical strap outcomes remain unverified. [Build](compile.py) · [OVMF checks](run.py) · [SHA-256 manifest](SHA256SUMS.txt)
