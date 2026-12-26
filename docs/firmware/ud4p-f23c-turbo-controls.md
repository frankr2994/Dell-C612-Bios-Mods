# E5-2697A v4 on F23c — test the missing light-load bins first

**December 26, 2026 · GA-X99-UD4P · 16 cores / 32 threads · eight DDR4-2133 RDIMMs**

One pinned worker ran at **3.10 GHz** in three trials. Sixteen pinned workers averaged **3.10 GHz** too. The best lead for recovering light-load turbo is how F23c handles idle cores. The separate goal of 3.60 GHz on 16 busy cores would require a 16.1% gain. No such gain has been measured.

## Measurements

The first run used [Measure-Ud4p.ps1](../../build/c612-p1v5/Measure-Ud4p.ps1) with the worker-count restriction expanded. Each run pinned one scalar integer thread per selected physical core, warmed up for two seconds and sampled ten times at one-second intervals. The machine stayed on High performance with Windows microcode `0x0B000038`. The script did not change settings. The preceding `V4P-010` boot captured the 32× request at 100 MHz. Windows did not read the live ratio table, so the CSV profile is `unknown`.

| Pinned workers | Factory MHz if exactly that many physical cores count as active | Worker mean MHz | Windows Actual Frequency mean MHz |
|---:|---:|---:|---:|
| 1 | 3600 | 3099.99 | 3101.19 |
| 2 | 3600 | 3100.00 | 3101.19 |
| 3 | 3400 | 3100.00 | 3101.19 |
| 4 | 3300 | 3100.00 | 3101.19 |
| 5 | 3200 | 3100.00 | 3101.19 |
| 6 | 3100 | 3100.00 | 3101.19 |
| 16 | 3100 | 3099.83 | 3101.02 |

The factory column uses the source rows in `V4P-005` and `V4P-010`. Worker MHz is Windows Processor Performance scaled by the 2600 MHz nominal clock. All worker samples showed 100% busy time and zero Windows limit flags. The two frequency columns use Windows counters and should be treated as one line of evidence. These short scalar runs establish neither AVX performance nor long-term stability.

Raw data is local under `build/c612-p1v5/runs/`. The sweep is `windows-20261226-115014`. Two repeats in `windows-20261226-115836` added idle counters and CPUID. The worker on LP 0 stayed between 3099.98 and 3100.01 MHz. The other 31 LPs averaged 95.04% and 95.82% C1 with zero C2/C3. Background activity was present in both. Windows event 55 on the 07:31 boot reported one ACPI idle state. OS idle counters cannot establish hardware C6 residency or the instantaneous active-core count.

## What the firmware does

**The ordinary C-state settings also control MONITOR/MWAIT.** The [registered-memory trace](ud4p-f23c-ratio-and-idle-trace.md#source-of-the-byte) found the condition that can override the C3 and C6/C7 menu choices. In the F23c `PlatformCpuPolicy` PE body, RVA `798` clears policy bit 28. The C3 and C6 enabled paths set it at `960` and `995`. At `A0B–A27` the result also controls `IntelSetup[7D]`, the Monitor/Mwait field. This explains why changing only the saved Monitor/Mwait choice could fail to stick.

All seven UEFI captures (`V4P-000` and `005–010`, 224 logical-processor samples) have `IA32_MISC_ENABLE = 0x810089` with bit 18 clear, `MSR 0xE2 = 3`, and zero core C3/C6 residency snapshots. Windows CPUID leaf 1 returned ECX `0x7FFEFBF7`, bit 3 clear. The OS therefore lacks advertised MONITOR/MWAIT on this boot. Simply trying Linux with `intel_idle.no_acpi=1` does not solve that prerequisite. See [Intel SDM, IA32_MISC_ENABLE](https://cdrdv2-public.intel.com/835765/335592-sdm-vol-4.pdf#page=32) and [Linux intel_idle initialization](https://docs.kernel.org/admin-guide/pm/intel_idle.html).

**A separate F23c path can request autonomous C-states.** This is the most useful new lead for retaining all 16 cores while letting unused ones sleep.

1. The F23c chipset IFR has question `D2D`, “Enable CPU Autonomous Cstate”, at `IntelSetup[177F]`. Its default is zero. Form `385` and its reference are suppressed unless question `136D` (`IntelSetup[160E]`) equals 2. The adjacent HWPM setting at `177E` is separate. Menu access and persistence on this board are unverified.
2. In `PlatformCpuPolicy`, the IntelSetup buffer starts at `rsp+A0` (`D2E–D61`). At `1127–1137`, byte `[rsp+181F]` equal to 1 sets the policy dword at `+9D`. The pointer is published through PCD token `26` (`CE6–D17`, `1B40`). The earlier memory check does not overwrite this byte on the traced path.
3. In `PpmInitialize`, `1A23–1A37` gets that token and stores the pointer at RVA `240C`. Model `4F` reaches `B41–B6F`, which dispatches the routine to APs and calls it on the BSP. At `1D0C–1D6C` the code checks CSR `A034098` bit 26 and conditionally sets or clears `0xE2[16]` from policy `+9D`. These are static paths. Neither callback execution nor the input at that moment was captured.
4. All seven captures have `CAPID5=C62FBECB`, bit 26 set. Intel identifies this as autonomous C-state capability. Intel describes `0xE2[16]` as converting HALT or a C1 request into a C6 request. The observed value `3` leaves conversion off and permits package C6 retention. Whether conversion works here with software MWAIT disabled needs measurement. See [Intel E5 v4 register datasheet §5.4.7](https://cdrdv2-public.intel.com/333810/xeon-e5-v4-datasheet-vol-2.pdf#page=89) and [SDM Vol. 4, Table 2-36](https://cdrdv2-public.intel.com/835765/335592-sdm-vol-4.pdf#page=343).

## Bench order on stock F23c

**Downward control complete.** The 30× trials delivered 3.00 GHz. [V4P-006, V4T-003 and V4T-004](broadwell-v4-tbu-ud4p-findings.md) confirm that lowering row 16 took effect. The 32× request still delivered 3.10 GHz. These observations establish asymmetric behavior without identifying its cause.

**1. Isolate a one-bin increase at three active cores.** If stock Setup allows it, temporarily enable only three physical cores with HT on. Verify 3C/6T and the explicit factory rows with [V4TurboProbe 1.2](../../build/c612-p1v2/README.md). Keep BCLK at 100 MHz. With three pinned workers, establish 34×. If that succeeds, change only row 3 to 35×, then restore 34×. Leave rows 1 and 2 at 36×. Save a separate probe log and record the Windows run directory for each boot. The earlier V4P-000 had a 35× third row but also changed rows 4–16 and left all cores enabled.

```powershell
.\build\c612-p1v5\Measure-Ud4p.ps1 -ExpectedCores 3 -CoreCounts 3 -Runs 2
```

If the factory 34× is missing, resolve that first. A stored 35× with measured 34× is evidence against an uplift through this path. A repeatable 34→35→34 on all three busy cores merits independent APERF/MPERF and throughput checks before extending the test to 16 cores. See the [row-3 register predictions](xeon-v4-turbo-and-cpu-strap-evidence.md#optional-bios-control-experiment). Restore Active Cores Control to Auto and confirm 16C/32T after testing.

**2. Check the factory ceiling with two enabled physical cores.** If stock Setup exposes Active Cores Control, temporarily leave cores 0 and 1 enabled with HT on, retain factory turbo rows and verify 2C/4T in the probe and Windows. Affinity alone leaves every core available. Run `.\build\c612-p1v5\Measure-Ud4p.ps1 -ExpectedCores 2 -CoreCounts 1,2 -Runs 2`. Restore Auto and confirm 16C/32T afterward. The script checks topology and never changes it. The reduced topology has not been tested here.

Reaching 36× here would establish that this CPU and board can deliver the top factory bin. A [different 406F1 system](https://github.com/lamggm/xeon-e5-v4-investgation/blob/main/runs/ucode38-two-cpu-CYK6ii17/REPORT.md) recovered its own 35× maximum with two cores online but failed to exceed it.

**3. Test autonomous conversion only as a separate idle experiment.** Intel flags package C3/C6 exit with DDR4-2133 in [BDF8](https://www.intel.com/content/dam/www/public/us/en/documents/specification-updates/xeon-e5-v4-spec-update.pdf#page=15). F23c workaround coverage is unknown. Keep package sleep limited to C0/C1 and verify `0xE2[2:0]=0` before considering conversion. Use the same package limit for both comparison boots. If the firmware cannot expose and retain those controls, defer this test. Avoid forcing hidden variables or bypassing the memory check.

With all cores enabled and stock microcode, compare conversion off/on/off. Check bit 16 on every core and measure idle core C6 (`0x3FD`) and package C6 (`0x3F9`) deltas during the workload with a trusted hardware monitor. Look for idle cores accumulating C6, package C6 staying flat and the busy core approaching 36×. A Windows C1 label alone cannot settle this. If the top bin remains missing even with verified idle residency, check requests, thermals, power and [BDF67](https://www.intel.com/content/dam/www/public/us/en/documents/specification-updates/xeon-e5-v4-spec-update.pdf#page=27), which describes reduced maximum turbo on some processors with more than ten cores.

## What would count as an all-core gain

At 100 MHz, require sustained 32× on **each** of 16 busy physical cores, verified with simultaneous APERF/MPERF deltas and repeatable useful work per second. Sample `0x690` with valid reads under that same load. Bit 10 is current multi-core turbo clipping, bit 14 is operation below the n-core maximum, and bit 15 is generic request clipping. Across 224 UEFI samples the low word was always `8000`. That does not identify the cause under Windows. [Intel SDM, Table 2-36](https://cdrdv2-public.intel.com/835765/335592-sdm-vol-4.pdf#page=348) makes these distinctions. [Table 2-38, note 1](https://cdrdv2-public.intel.com/835765/335592-sdm-vol-4.pdf#page=363) makes upward permission conditional.

For a smaller frequency gain, a measured 101 MHz at 31× would give 3131 MHz. At 31× the 3.60 GHz target needs 116.13 MHz. The alternative 125 MHz × 29 would give 3625 MHz **if** the CPU, memory and divider actually supported it. All three [125 MHz attempts](xeon-e5-26xx-v4-bclk-log.txt) returned to 100 MHz. Treat these as calculations. Shared DMI/PCIe clocking and attached storage are reasons to avoid large BCLK changes without independently verifying clocks and recovery. A higher BCLK also requires measuring actual elapsed frequency independently of the script's fixed nominal scaling.

## Why defer DeepSweep FULL and the combined image

- The four published hashes match. Each probe image differs from its own base in 6,136 bytes, all in the two claimed regions. The production QEMU log ends in `Unsupported`. The five fixture runs check prompts and 24 self-tests each. The PEI harness substitutes a reset stub, invokes the PEIM directly and requires the Grantley mailbox path to be skipped. This leaves real POST, PEI dispatch and mailbox behavior untested.
- In `c612-p1v8/DeepSweepPkg/Main.c`, lines 316–326, the broad SMBus scan runs before confirmation. `TEST` includes PCI writes to submit commands. In `Platform.c` the VCU check accepts any Intel vendor ID at that location and the writes at 243–244 and 301–302 ignore return status. Open/close changes sequence state. An instruction count cannot establish the effects of firmware protocol calls.
- In `Sweep.c`, M1 changes the BSP request and selector together. Its APERF/MPERF windows happened earlier. M2 skips the saved 32× row 16. Some poll and restore reads ignore failure and the read helper initializes output to zero, which can mimic a cleared selector. M3 accepts either voltage capability bit, replaces the offset field with an absolute value and proceeds to the next domain even after failed verification. Leave voltage out of the ratio test.
- Direct execution returns to firmware after 15 seconds on the active path and sooner on other paths. It cannot enforce a UEFI-only boot. The relevant E5 microcode-load erratum is [BDF89](https://www.intel.com/content/dam/www/public/us/en/documents/specification-updates/xeon-e5-v4-spec-update.pdf#page=32). Its LLC condition is **more than** 2.5 MB/core. The [full 16-core SKU](https://www.intel.com/content/www/us/en/products/sku/91768/intel-xeon-processor-e52697a-v4-40m-cache-2-60-ghz/specifications.html) has exactly 40/16 = 2.5 MB/core. This correction gives no assurance that unpatched operation is safe. Keep stock microcode. Combining an early firmware change with patch removal confounds both boot failures and gains. A null result cannot locate a physical fuse.
