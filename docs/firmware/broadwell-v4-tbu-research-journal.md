# Xeon E5 v4 turbo unlock research journal

**Last updated December 26, 2026 · Gigabyte GA-X99-UD4P F23c · Xeon E5-2697A v4**

**No all-core unlock demonstrated.** At 100 MHz BCLK, the board stored a 32× request for 6–16 active cores. The preboot measurements and the Windows 16-worker runs stayed near 3.10 GHz. A 30× request for 16 active cores did reduce the measured preboot ratio to 30×.

**Latest result** — [Three one-worker trials](ud4p-f23c-turbo-controls.md) also measured 3.10 GHz. F23c has an independent autonomous C-state control. The CPU advertises the capability and all seven UEFI captures show conversion off. The 30× downward control is complete at 3.00 GHz.

This is the chronological record for branch `experiment/broadwell-v4-tbu`. It covers the earlier clock work, the direct selector tests and the idle-state investigation. Each entry records what changed, what the hardware showed and why the next test followed. The [experiment plan](broadwell-v4-tbu-experiment-plan.md) tracks proposed work. The [measurement tables](broadwell-v4-tbu-ud4p-findings.md) and [F23c code trace](ud4p-f23c-ratio-and-idle-trace.md) contain the supporting detail.

## Testbed and evidence

- **Target** — Production Broadwell-EP, CPUID `0x406F1`, one package, 16 physical cores, 32 logical processors, 2.60 GHz nominal. Eight 8 GiB SK hynix HMA41GR7AFR8N-TF registered DDR4-2133 modules were present for the idle-state investigation.
- **Success criterion** — Repeated sustained 32× with all 16 physical cores busy at 100 MHz BCLK would establish a one-bin gain. A 36× all-core claim would require separate measurements. At five active cores, 32× is already a factory setting.
- **Evidence types** — A Setup request, a retained firmware handoff record (HOB), CPU register readback and a measured clock answer different questions. The UEFI frequency windows sample the bootstrap processor (BSP). Windows supplies the controlled multicore measurements. Firmware disassembly describes possible execution paths. QEMU validates tooling only.
- **Clock and revisions** — The ratio trials used stock F23c. UEFI reported microcode `0x0B00002E` through a passive latch, consistent with the stock image. Windows reported `0x0B000038` in the registry. The runs do not isolate a microcode effect. No modified BIOS or revision-zero boot was tested in this series.
- **Capture names** — Times below are local capture times. IDs refer to the saved workspace filenames with the `.TXT` suffix omitted. Several USB captures have `file=V4P-000.TXT` in their header. Use the RTC, profile and saved filename together. The available probe files are `V4P-000` and `V4P-005` through `V4P-010`. No results are inferred for the missing numbers.

## Through December 17 — Clock and firmware groundwork

The [BCLK log](xeon-e5-26xx-v4-bclk-log.txt) consolidates `CLOCK-000…004`, `GEAR-000`, `STRAP-000…005` and `HANDOFF-000…005`. All three attempts staged 125.04 MHz with the 5:4 divider. All three returned to 100 MHz and 5:5 by the next shell observation. The actual DMI/PEG reference clocks were unmeasured. The guarded `0x61E` read faulted, so the probe skipped the write. A write fault was never established.

**Decision** — Hold BCLK at 100 MHz and test the ratio controls independently. The UD4P exposed all 16 active-count rows. The [earlier review](xeon-v4-turbo-and-cpu-strap-evidence.md) found that the experimental RC9 v4 drivers selected `0x1AF[63]`, while F23c contains a Broadwell-specific path to `0x1AC[63]`. The [Haswell v3 work](haswell-ep-v3-tbu-reference.md) supplied a comparison, not proof of v4 behavior. The Dell-oriented [research article](Broadwell-EP-Turbo-Unlock-Workarounds.docx) supplied hypotheses for further testing.

## December 24 — The original V4P-000 discovery

At 10:45:05, only **Turbo Ratio (3 Cores Active)** was manually set to 35×. The first two rows were Auto despite the firmware help requiring explicit preceding rows. The HOB showed `source=34 working=35 msr_ratio=35` for row 3. The complete readback was unexpected.

| Active physical cores | Factory source | Register readback |
|---|---:|---:|
| 1–2 | 36× | 36× |
| 3 | 34× | 35× |
| 4 | 33× | 36× |
| 5 | 32× | 36× |
| 6–16 | 31× | 36× |

`0x1AD=2424242424232424` and `0x1AE=2424242424242424` disagreed with 14 of 16 source rows. All 32 logical processors agreed on the table and clear selector. The three BSP windows measured 31×. There was no controlled three-core workload.

**Decision** — The increase from 35× at row 3 to 36× at row 4 made this a poor test of one changed bin. Set every row explicitly and vary one factor at a time.

## December 25 — Tests 1–3, stock BIOS settings

The profile names refer to the requested 16-core ratio. All three used 36× for rows 1–2, 34× for row 3, 33× for row 4 and 32× for row 5.

| Time | Test and log | Rows 6–15 | Row 16 | Source differences | Measured BSP ratio |
|---|---|---:|---:|---:|---:|
| 18:45:56 | 1 · `V4P-005` | 31× | 31× | 0 | 31× |
| 18:55:30 | 2 · `V4P-006` | 31× | 30× | 1 | 30× |
| 19:03:21 | 3 · `V4P-007` | 32× | 32× | 11 | 31× |

The explicit factory table removed the 14 discrepancies. Lowering only row 16 reduced the measured speed. Raising rows 6–16 together preserved the non-increasing table, and all eleven requests appeared in the MSRs. The speed returned to 31×. The selector read zero in all three captures. `0xCE[28]` was set, `0x194[20]` was clear and the advertised extra OC bin count was zero.

**Decision** — A clear selector at probe time did not explain why the lower limit worked. Test one direct selector activation without rewriting the ratio table. The probe had no way to establish whether firmware had already activated it earlier.

## December 25 — Tests 4–6, selector timing

The bench booted directly from `EFI/BOOT/BOOTX64.EFI`. [V4TurboProbe](../../build/c612-p1v2/README.md) reads hardware state and produces V4P logs. [V4TurboTest](../../build/c612-p1v5/README.md) produces V4T logs. Its active mode requires typing `TEST`, attempts a single selector activation, then checks restoration. All seven physical trials read back bit 63 set at least once and verified the original selector and ratio table afterward.

| Time | Test and log | App | Profile | Last set and first clear observations | Busy ratio |
|---|---|---|---:|---|---:|
| 19:24:44 | 4 · `V4T-000` | 1.1 | 32× | Set immediately, clear by about 20 ms | 31× |
| 19:37:34 | 5A · `V4T-001` | 1.2 | 32× | Set at 20 ms, clear by 40 ms | 31× |
| 19:44:59 | 5B · `V4T-002` | 1.2 | 31× | Set at 20 ms, clear by 40 ms | 31× |
| 19:54:59 | 5C · `V4T-003` | 1.2 | 30× | Still set at 60 ms. The app cleared it during cleanup. | 30× |
| 20:13:17 | 6A · `V4T-004` | 1.4 | 30× | 88.750–89.001 ms | 30× |
| 20:22:30 | 6B · `V4T-005` | 1.4 | 31× | 48.500–48.751 ms | 31× |
| 20:33:02 | 6C · `V4T-006` | 1.4 | 32× | 1.000–1.251 ms | 31× |

**Why the tools changed**

1. Version 1.0 used the shell for activation. Version 1.1 added the direct USB prompt. The first physical run showed a successful write followed by a clear before cleanup. This ruled out an invariably ignored selector write.
2. Version 1.2 added twelve timed samples. The factory control also cleared, weakening the idea that clearing specifically signaled an excessive request. The downward control reached the end of the observation period. Its natural clearing time remains unknown because cleanup intervened.
3. The proposed 5D repeats were skipped. Version 1.3 extended observation to 200 ms and added the BSP system management interrupt (SMI) counter. It was tested offline and superseded before a physical capture.
4. Version 1.4 extended the run to one second. Each trace contained seven early reads plus 4,000 scheduled at 250 µs intervals and 50 frequency windows. Across 12,021 valid readings and 150 windows, each run showed one sampled set-to-clear transition. No second activation was observed. Only 5C required a restore write.

The BSP recorded 66, 65 and 65 SMIs in 6A, 6B and 6C respectively. Both counter deltas bracketing each transition were zero. This weakens a direct explanation involving a contemporaneous SMI on that thread. It does not identify the writer. In 6C the first frequency window covered 20 ms and the selector had already cleared by 1.251 ms. Test 5A separately showed 31× with the selector still set at the first window endpoint.

### Rejected hypothesis — 128 ms fixed phase

After 6A, a candidate model placed clearing events at TSC times of `64 + 128 × n` milliseconds. Using a nominal 2.60 GHz TSC, the predicted delay in milliseconds was `(64 - write_end / 2,600,000) mod 128`, using a nonnegative remainder. Version 1.1 lacked a write timestamp, so its immediate snapshot served as a proxy.

| Evidence | Predicted delay | Comparison |
|---|---:|---|
| Development set, `V4T-000…002` | 16.113, 28.097, 36.042 ms | Inside the coarse observation intervals |
| Development set, `V4T-003` | 106.504 ms | Beyond the 60 ms cutoff. The prediction was untested. |
| Development set, `V4T-004` | 88.965 ms | Inside the 88.750–89.001 ms interval used to fit the model |
| Fresh test, `V4T-005` | **65.363 ms** | **Failed.** The bit cleared at 48.500–48.751 ms, at least 16.61 ms early. |
| Retrospective check, `V4T-006` | 16.467 ms | Also outside the measured 1.000–1.251 ms interval |

**Decision** — Retire this phase and period without refitting. The observations do not exclude every periodic mechanism. The two 32× runs in 5A and 6C also contradict a fixed clearing delay determined solely by the profile. Further timing measurements alone would not show whether all cores gained speed.

## December 25 — Windows workload and firmware review

Windows booted at 20:33:54 after Test 6C. The [workload script](../../build/c612-p1v5/Measure-Ud4p.ps1) pinned one scalar integer worker per selected physical core. Each run collected ten one-second samples after warm-up. The 32× label identifies the preceding BIOS configuration. Windows did not read back the live table, and the EFI app had already verified restoration.

| Local run directory | Workers | Mean estimated MHz | Mean Windows Actual Frequency in MHz |
|---|---:|---:|---:|
| `windows-20261225-204134`, runs 1 and 2 | 16 | 3,099.86 and 3,099.87 | Not collected |
| `windows-20261225-204555` | 5 | 3,100.00 | 3,101.19 |
| Same | 6 | 3,100.00 | 3,101.19 |
| Same | 16 | 3,099.86 | 3,101.06 |

The detailed runs showed 100% worker busy time and no reported limit flags. Even the five-worker run stayed near 3.10 GHz. Event 55 exposed only one ACPI idle state per logical processor. C3 time was zero and there was background activity. We could not assume exactly five cores counted as active for turbo.

**Decision** — Trace the idle policy before using the five-core bin as a control. The [stock firmware review](ud4p-f23c-ratio-and-idle-trace.md#ratio-writers) found two selector-setting paths each in PEI, DXE and SMM. None of those six paths explained the clear. The code did not establish the timing of the ratio callback relative to reset completion. A separate CPU policy routine could disable deeper idle-state reporting through XMP or a nonzero byte in a memory record.

## December 26 — V4P-008 and registered memory

The read-only probe was extended to v1.1 to capture the missing inputs. It passed the instruction audit and four UD4P virtual boots. At 06:52:15 the physical probe found XMP off, C3 and C6/C7 on Auto, both IntelSetup reports disabled and byte `0x19D` of record A equal to `0x08` in both the HOB and DXE provider. The 32× table and measured 31× remained unchanged. Windows booted at 06:52:21 and again reported one idle state on all 32 logical processors.

The [record producer and consumer](ud4p-f23c-ratio-and-idle-trace.md#source-of-the-byte) explain the significance of eight. F23c counts modules with selected DDR4 SPD type codes, including RDIMMs. Windows inventory confirmed eight matching registered modules. The policy checks for **any nonzero count** and can force both working choices to Disabled. The two snapshots support this explanation. They do not observe the callback at execution time or establish that registered memory limits 16 busy cores.

### V4P-009

**December 26, 07:08:06** — C6/C7 State Support changed from Auto to Enabled. The installed memory, 100 MHz BCLK and 32× profile stayed the same. The following criteria were recorded before the run.

| Observation | Interpretation |
|---|---|
| `c6_AC=2`, both count bytes `08`, `C6_report=0`, one Windows idle state | Supports the prediction that the registered-memory condition overrides an explicit choice |
| `c6_AC=2` and `C6_report=1` | Revisit the policy path and compare actual idle states and residency before repeating the light-load test |
| Setting failed to save, a count is unavailable, or the two copies differ | Resolve the capture discrepancy before attributing the result to the memory check |

**Result** — The first prediction matched. V4TurboProbe 1.1 read back Enabled, both counts were eight and both IntelSetup reports stayed off. All three BSP measurements were 31×. Windows booted at 07:08:13 and reported one idle state for each of 32 logical processors. See the [paired observations](ud4p-f23c-ratio-and-idle-trace.md#v4p-009). The read-only probe completed normally. Returning C6/C7 to Auto remains unverified.

**Decision** — Enabling C6/C7 in Setup alone did not expose deeper idle states to Windows. The result supports the registered-memory explanation for the idle policy. It leaves the 16-core ceiling unexplained.

## December 26 — Mailbox review

**Question** — Does the stock firmware send a separate all-core request that V4TurboTest missed? A common ratio across all profiles would weaken that explanation.

**Result** — The [PEI, DXE and SMM trace](ud4p-f23c-ratio-and-idle-trace.md#oc-mailbox-after-the-selector) found two conditional pairs after the selector. The first selects the one-core value of 36×. The second also predicts 36× if its indexed override is zero. The captured 30×, 31× and 32× profiles differed in their high-core-count rows. Their first row and maximum stayed the same. Actual mailbox completion remains unknown.

In V4P-005 through V4P-009 the bootstrap thread requested 26× and the other 31 logical processors requested 36×. All threads reported 30× under the downward control and 31× under the other profiles. All 201 recorded V4TurboTest BSP requests were 26×. A different BSP request during the selector window remains untested.

**Decision** — Keep V4TurboTest 1.4 unchanged. The voltage/frequency command shares its ratio field with other settings, and F23c can use stale data on a failed read. No EFI, BIOS or system settings changed during this offline review.

### V4TurboProbe 1.2

Built December 26 for the UD4P only. The [probe](../../build/c612-p1v2/README.md) now reports the policy flags, branch input, pre-command marker and 24 indexed response and working dwords from each available copy. The comparison distinguishes absent data from zero values. The USB image and named application are identical, 52,224 bytes, SHA-256 `c1d1a1a66d39251b283e08cdf8e87d0f6775fe818583a10b41b3d240e2bea786`. The prior binary is preserved locally as `V4TurboProbe-1.1.efi`.

The executable audit found one RDMSR site, no WRMSR and no direct port outputs. Four Q35/OVMF boots passed. Synthetic data exercised unequal working slots, the highest index and a short provider mapping.

### V4P-010

**December 26, 07:31:24** — First physical capture with [V4TurboProbe 1.2](../../build/c612-p1v2/README.md) on stock F23c, 32× profile, 100 MHz BCLK and 8× RDIMMs. BIOS settings were unchanged from `V4P-009` (`c6_AC=2` still Enabled). The pre-registered criteria predicted zero working overrides if the modeled 36× path held, or a working override of 31× if an indexed entry was capping the path.

**Result** — The zero-override prediction matched, with zero differences between the retained HOB and live DXE provider (`SLOTS_COMPARE flags_diff=0 branch_diff=0 marker_diff=0 response_diffs=0 working_diffs=0`). Both copies reported `flags=1A` (bit 1 set), `branch=01`, `marker=01`, `nonzero_working=0` across all 24 slots, `response_raw=00000024` (36×) in slots `0–15` and `00000000` in slots `16–23`. Baseline state matched `V4P-009`: `MSR 0x1AD`/`0x1AE` held the 32× table (`11` differences vs. source), `MSR 0x1AC=0`, `MSR 0x1AF=1F1F1F1F1F1F1F1F`, `MSR 0x08B=0B00002E00000000`, `MSR 0x150=000002000000021C`, `MSR 0x199` was 26× on BSP and 36× on the other 31 threads, `MSR 0x198` was 31× on all 32 threads, all three BSP windows measured 31× (`busy_ratio_x1000=31000`), and `record_A_19D=08` with `C3_report=0`/`C6_report=0`. The read-only probe completed normally; no settings or flash state changed.

A follow-up check of `GenericComponentPeiEntry` (`189C3–189D7`) showed that capability initialization already fills `5F8C + 18h × i` with `[ebx + 0x5CE0]` (`0x24`, 36×) for all 16 cores (`i = 0–15`). Because `19A6E` sets `marker=1` before issuing command `1C`, `response_raw=00000024` cannot distinguish a successful `1C` read returning `0x24` from an early exit on mailbox error `0x80000002` at `19AA1`. See the [V4P-010 trace notes](ud4p-f23c-ratio-and-idle-trace.md#v4p-010).

**Decision** — Rule out a hidden 31× indexed override in F23c's post-selector mailbox path. A subsequent offline [`BIOS_RESET_CPL` ordering trace](ud4p-f23c-ratio-and-idle-trace.md#microcode-and-bios_reset_cpl-ordering) also confirmed that stock F23c already invokes `GenericComponentPeiEntry 0x19BA2` (via `UncoreInitPeim 0x2DD1B → 0x1B752` synchronous `NotifyPpi` on `gPchResetPpiGuid`) **before `RST_CPL1` (bit 1), `RST_CPL2` (bit 2), or DXE `RST_CPL3`/`RST_CPL4` (bits 3–4)** are ever set, ruling out late `BIOS_RESET_CPL` timing as the blocker. Proceed to stock `V4MailboxProbe 1.0` (`V4M-000.TXT`) and Step 4 (rev-0 microcode test).

## December 26 — Windows worker sweep and autonomous C-state trace

**11:50 and 11:58 local** — `Measure-Ud4p.ps1` ran 1–6 and 16 workers (`windows-20261226-115014`), then repeated the single-worker run twice with C1/C2 and MONITOR reporting (`windows-20261226-115836`). The exploratory sweep tested whether the higher factory ratios would appear at lighter loads. All means stayed within 0.2 MHz of 3100 MHz. The repeats reproduced the flat result and showed no reported C2/C3 time. All workers exited normally. No firmware, voltage, MSR or power-plan changes were made.

## December 26 — ThrottleStop 9.7.3 live MSR and limit characterization

**14:09–14:22 local** — Used ThrottleStop 9.7.3 (`ThrottleStop.sys`, VBS off, Windows High performance, microcode `0x0B000038`, stock F23c boot from `V4P-010` with the 32× BIOS profile and `uncore=20`) to inspect live hardware MSRs and test runtime ceilings alongside `Measure-Ud4p.ps1` (`windows-20261226-141053`), TS Bench (20 threads) and a 32-thread scalar + 256-bit AVX2 FMA test (`Logs/2026-12-26.txt`, kept local per `.gitignore`).

### Hardware baseline readback

- **FIVR / OC Mailbox (`MSR 0x150`)** — Reported `Not Available` / `Locked` with `Turbo Overclocking: +0` and `Unlock Adjustable Voltage` disabled under `0x0B000038`.
- **Turbo ratio limits (`MSR 0x1AD`)** — `Ratios` read `36, 36, 34, 33, 32, 32, 32, 32` while the hardware `Turbo` ceiling column showed `36, 36, 34, 33, 32, 31, 31, 31`; `Non Turbo Ratio Lock` (`MSR 0x194[20]`) was clear. Writing `36` across rows 1–8 via FIVR `Apply` was accepted in `Ratios` without changing the `Turbo` ceiling or delivered clock (`31.00×`).
- **Power & current limits (`MSR 0x610` / `PP0`)** — `PL1 = 3408 W`, `PL2 = 4090 W`, `Time = 40`, `PP0 Current = 1000 A`, `PP0 Power = 4090 W`, `Lock` (`0x610[63]`) clear, matching `V4P-005` (`0x005FFFD0005EEA82`).
- **Hardware C-state residency** — ThrottleStop's `C States` window showed `0.0%` Core C3/C6/C7 and `0.0%` Package C2/C3/C6/C7 at `2.2%` idle `C0%`, directly confirming with hardware residency counters that all 16 cores remain active for turbo arbitration on stock F23c with eight RDIMMs.
- **Uncore ceiling (`MSR 0x620`)** — Live `Cache Ratio` started at `20×` (`Min/Max = 20/20`, matching `V4P-005`/`V4P-010` `0x1414`). Raising `Max` to `28` immediately lifted live hardware `Cache Ratio` to `28×` (2.80 GHz); requests above `28` reverted to `28` on Apply, establishing `28×` as the fused/enforced uncore ceiling under `0x0B000038`.

### Load and limit-flag measurements

| Workload (`2026-12-26.txt`) | Active LPs / Avg `C0%` | PerfMon Avg MHz | TS Avg FID | TS VID (V) | TS Power Avg / Max (W) | TS Max Temp (°C) | Throttle Log Flags |
|---|---|---:|---:|---:|---:|---:|---|
| Idle (`Uncore 20×`, `14:09:20–14:10:48`) | `2.8%` | — | `28.38` | `1.0488` | `38.2 / 49.1` | `21` | none |
| `Measure-Ud4p` 1C (`14:10:58–14:11:07`) | 1 / `6.1%` | `3100.00` | `31.01` | `1.0486` | `48.1 / 66.3` | `23` | none |
| `Measure-Ud4p` 2C (`14:11:11–14:11:20`) | 2 / `9.1%` | `3100.00` | `31.01` | `1.0486` | `49.7 / 61.2` | `23` | none |
| `Measure-Ud4p` 5C (`14:11:23–14:11:32`) | 5 / `19.0%` | `3100.00` | `31.03` | `1.0486` | `56.1 / 80.1` | `24` | none |
| `Measure-Ud4p` 16C (`14:11:35–14:11:44`) | 16 / `50.7%` | `3099.02` | `31.00` | `1.0486` | `76.5 / 78.8` | `25` | none |
| TS Bench 20T (`14:14:50–14:15:50`) | 20 / `66–95.8%` | — | `31.00` | `1.0486` | `118.4 / 124.5` | `34` | none |
| 32T Scalar Int (`14:21:22–14:21:33`, Uncore `28×`) | 32 / `99.0%` | `3099.1` | `31.00` | `1.0486` | `97.7 / 102.9` | `29` | none |
| 32T AVX2 FMA (`14:21:38–14:21:49`, Uncore `28×`) | 32 / `99.0%` | `2899.8` | `29.00` | `0.9999` | `96.9 / 104.1` | `29` | none |

- **AVX2 bin** — 32-thread 256-bit `vfmadd231pd` immediately stepped frequency and VID from `31.00× @ 1.0486 V` to `29.00× @ 0.9999 V` (`-2` bins) at `97 W` and `29 °C`, confirming Broadwell-EP's hardware AVX2 all-core ratio table independently of power or thermal limits.
- **`Limit Reasons` (`MSR 0x690`) decode** — Across idle and load, thermal, PROCHOT, power budget (`PBM`), PCS, VR thermal, EDP current and `MULTI TURBO` (bit 10/26) stayed dark. Static inspection of `ThrottleStop.exe` (`0x419320–0x419485` and `0x41ACE0–0x41AE65`) verified the four lit `CORE` bars correspond to three `MSR 0x690` bits from SDM Vol. 4 Table 2-36: `MAX TURBO` (`0x061B`, yellow) = bit 14/30 (`Core Max N-Core Turbo Frequency Limiting Log`); `CORE P1` (`0x060B`, yellow) = bit 13/29 (`Core Frequency P1 Log`); the unlabeled yellow bar (`0x06D1`) duplicates bit 14/30 (`TVB`/`EFFICIENCY` control painted unconditionally by `OnCtlColor` without a Broadwell-EP label); and the unlabeled solid red bar (`0x06D5`) = bit 15/31 (`Core Frequency Limiting Status`, active whenever delivered clock is below the OS `36×` P0 request, matching UEFI `MSR 0x690 = 0x80008000`).

**Decision** — Power (`3408 W`), current (`1000 A`), thermals (`<=34 °C` vs. `93 °C` PROCHOT) and Windows FIVR (`Locked` under `0x0B000038`) are ruled out as causes of the `31×` cap. All runtime changes in ThrottleStop were non-persistent (`OK - Do not save voltages`). Return BIOS Uncore Ratio (`20×`) to Auto to recover the `28×` uncore ceiling cleanly, and proceed with the stock-firmware reduced-core controls in [ud4p-f23c-turbo-controls.md](ud4p-f23c-turbo-controls.md).

## December 26 — F23f Full-Boat Lab & Control image build, native PCIe Bifurcation BIOS menu, and live M_BIOS flash

**15:03–16:31 local** — Built and offline-verified [c612-p1v10](../../build/c612-p1v10/README.md) on community base `X99UD4PMod.F23f` (SHA-256 `4793c4cf...`, carrying `ReBarDxe`, `NvStrapsReBar`, ME `9.1.40.1000`, and `0x406F1` rev `0x0B000041`):
- **Control image** (`runs/X99UD4P-F23f-PeiProbe.bin`, SHA-256 `40342869e9e7786cecf85620ceb25f06f3e7d9faac1b433187f9f08d508b43dc`): base `F23f` + `V4PeiProbe` XIP PEIM in `FV_BB` `APRIORI` #12 (`0xFFD43EE4`).
- **Full-Boat Lab image (6 pillars)** (`runs/X99UD4P-F23f-FullLab.bin`, SHA-256 `477bd0db5c09b2ee94c3a99602138c893f42c90b450ee6ca780b7ab6311ce7ca`): combines (1) FIT/PEI `0x406F1` removal & compaction (`C_V=1`, `cksum=0xD9`, `0x0B000041` relocated to DXE RAW FFS `5A4F6F10`), (2) `V4PeiProbe` XIP PEIM (`0xFFD43EE4`), (3) `PlatformCpuPolicy` RDIMM C-state patch (`RVA 0x081B..0x08A8`, preserving explicit `Enabled` while keeping `Auto` disabled for RDIMMs), (4) length-preserving IFR visibility unlocks in `Setup` (M.I.T. Gear Ratio / Host-PCIe Clock / Spread Spectrum) and `Platform` (`Form 0x0385` Autonomous C-State), (5) Capstone-audited `UD4PModDxe` (`F9` ReadyToBoot Lab Menu, NVRAM-persistent Microcode ON/OFF toggle defaulting to ON `0x0B000041` late-load across all LPs, rev-0 `0x1AC[63]` / `0x620` / `0xE2` test hooks, 2-failure Safe Mode watchdog, Red Rev-0 OS-boot safety gate, and FAT32 USB report exporter), and (6) a native UEFI HII Setup submenu (**`Peripherals` → `PCIe Slot Bifurcation & Status`**) discovered via Gigabyte's `AMITSE` `DynamicPageCount` engine (`ClassGuid = EFI_HII_PLATFORM_SETUP_FORMSET_GUID`) with live CPU0 PCIe root-port / NVMe Identify / `ComponentName2` slot scanning, direct `IntelSetup[0x0535/0x0531/0x0539]` bifurcation dropdowns (`PCIE_1/4`, `PCIE_2`, `PCIE_3`), and baked `PCIE_3 = x4x4` (`0x00`) default in `NVAR StdDefaults` (`0x200BF7`) and `Platform` IFR (`Q 0x0219`).
- **Offline & QEMU verification passed:** Capstone audited `UD4PModDxe.efi` (`56,832 B`: 1 `RDMSR`, 1 OCMB-read `WRMSR`, 1 allowlisted-lab `WRMSR`, 0 `OUT`). `UEFIExtract NE A76` confirmed 0 new warnings vs. base `F23f`, `0x406F1` isolated strictly in `5A4F6F10`, balanced IFRs, valid PE checksums, and untouched Descriptor/ME/NVRAM (except `0x200BF7`)/MPDT/`0xFFD000` Startup AP/VTF. Live QEMU Q35 verification passed Read-Only PFLASH XIP PEI on both images and x64 OVMF DXE boots (default `0x0B000041` late-load, live NVMe Admin Identify on simulated `00:03.0`, HII `ExtractConfig` → `RouteConfig` → `0x17CD`-byte `IntelSetup` round-trip with 0 collateral changes across 6,090 other bytes, NVRAM persistence across reboot, Red Rev-0 Safety Gate live `[L]` load, production non-`0x406F1` skip, and USB `UD4PLAB-000.TXT` export).

**17:45–18:06 local — Live `M_BIOS` Q-Flash & Dual U.2 NVMe Bring-Up:**
- Flashed `H:\F23FLAB.BIN` (`X99UD4P-F23f-FullLab.bin`, SHA-256 `477BD0DB...`) to `M_BIOS` via Gigabyte Q-Flash (keeping stock `X99UD4P.23c` staged as `H:\GIGABYTE.bin` for Q-Flash Plus recovery).
- **Operational finding (`Storage Boot Option Control`):** After Q-Flash + `Load Optimized Defaults`, `Storage Boot Option Control` reset to factory default **`Legacy Only`** (whereas the working F23c `BIOSData.txt` baseline had **`UEFI Only`**). With `Legacy Only`, the dual Intel DC P4510 (`SSDPE2KX020T8`) U.2 drives on `PCIE_3` (`x4x4`) caused POST to hang on the Gigabyte splash screen due to Legacy Option ROM / `NvmeInt13` handling; pulling the U.2 drives allowed Setup/OS boot and confirmed `PCIE_3` was already `x4x4`. Switching **`BIOS Features` → `Storage Boot Option Control = UEFI Only`** resolved the splash hang immediately.
- **Live Windows 11 verification on `F23FLAB.BIN`:**
  - `Win32_BIOS`: `SMBIOSBIOSVersion = F23f`, `ReleaseDate = 6/24/2026`.
  - Registry `CentralProcessor\0`: **`Previous Update Revision = 0x0B000041`**, **`Update Revision = 0x0B000041`** — proving FIT/PEI booted the `0x406F1` E5-2697A v4 at rev `0` cleanly and `UD4PModDxe` verified and late-loaded `0x0B000041` prior to OS handoff (superseding Windows' `0x0B000038`).
  - `Get-Disk`: All drives online — `LITEON EPX-KW960` (`C:` boot, `PCIE_2`), both `INTEL SSDPE2KX020T8` (`1863 GiB` each, `PCIE_3` `x4x4`), and `MassStorage` (`5586 GiB` Storage Spaces).
- **Next step:** Capture `H:\UD4PLAB-000.TXT` via the `F9` Lab Menu (`[E]`) to inspect live **Pre-`RST_CPL1` `RDMSR 0x61E`**, **DXE Rev-0**, and **DXE Post-`0x0B000041`** diffs, then proceed with controlled experiments (RDIMM C6/C7 + `Pkg C-Limit = C0/C1`, Uncore `28×`, rev-0 UEFI diagnostics, and M.I.T. Gear Ratio / BCLK testing).

## December 26 — Definitive Pure Rev-0 Microcode Test (`UD4PLAB-000.TXT` & `UD4PLAB-001.TXT`)

**19:06–19:52 local** — Captured two live silicon telemetry logs on `X99UD4P-F23f-FullLab.bin` (E5-2697A v4, `CPUID 0x000406F1`):

1. **`UD4PLAB-000.TXT` (Default Boot: Rev-0 Early DXE → 32/32 LP `0x0B000041` Late-Load):**
   - `UD4PModDxeEntry` executed in early DXE prior to `PpmInitialize` (`MSR 0x198 = 0x0C00` `12×` LFM, `MSR 0x610 = 0x004385AA_00148488` factory 145W/174W, `MSR 0x620 = 0x1818` `24×/24×`, `MSR 0x1AD = MSR 0x1AE = 0x24242424_24242424` `36×` all 16 cores, `MSR 0x1AC = 0x80000000_00000000` semaphore pending).
   - **First live `MSR 0x150` OC Mailbox readback (open `st=00` at both Rev 0 and `0x0B000041`):**
     - IA Core (`cmd=01, p1=00`): `st=00`, `data=0x00000224` (`MaxRatio = 36×`, `bit 8` Ratio OC = `0`, `bit 9` Voltage Override = `1`).
     - Ring/Uncore (`cmd=01, p1=02`): `st=00`, `data=0x0000021C` (`MaxRatio = 28×`, `bit 9` Voltage Override = `1`).
     - GT (`cmd=01, p1=01`): `st=05` (unsupported domain) · SA (`cmd=01, p1=03`): `st=00`, `cmd=10` `data=0x13200000` · SVID (`cmd=12`): `st=00` · FIVR (`cmd=14`): `st=00`, `data=0x00000003` · Per-Core (`cmd=1C`): `st=0x1F` (unsupported).
   - Late-loading **`0x0B000041`** across all `32/32` LPs immediately changed `MSR 0x0CE` (`00080C3B_F2811A00` → `A0080C3B_F2811A00`, setting bits 63 & 61 vs. bit 61 only on F23c `0x0B00002E`) and `MSR 0x690` (`00000000` → `A000A000`). `MSR 0x61E` raised `#GP` at both Rev 0 and `0x0B000041`.
   - Native PCIe Bifurcation scanner verified live hardware: `PCIE_1/4_3A (00:03.0)` `x16 Gen1 | NVIDIA GPU (10DE:1E04)`, `PCIE_2_2A (00:02.0)` `x4 Gen3 | NVMe Mass Storage Controller (14A4:23A0)`, `PCIE_3_1A/1B (00:01.0/1)` `x4 Gen3 | Intel NVMe (8086:0A54)` ×2 (`IntelSetup OK | PCIE_1/4=Auto PCIE_2=Auto PCIE_3=x4x4`).
   - *Note:* `PEI_HOB found=0` (V4PeiProbe HOB was not present in DXE; non-blocking for DXE/Rev-0 testing).

2. **`UD4PLAB-001.TXT` (Step 4 Definitive Pure Rev-0 Post-`PpmInitialize` Test — `ucode_mode=0`, `MSR 0x08B = 0x00000000`):**
   - Entire boot (`PEI` + `PpmInitialize` + `DXE` → `ReadyToBoot`) ran at **pure microcode Rev `0` (`0x00000000`)** before pressing `[T]` (Live Test) and `[E]` (Export), then restoring `0x0B000041` via `[L]` prior to Windows boot.
   - **Post-`PpmInitialize` live state at pure Rev `0` (`[DXE_LIVE]`):**
     - `MSR 0x08B = 0x00000000`, `MSR 0x610 = 0x005FFFD0_005EEA82` (3408W / 4090W), `MSR 0x620 = 0x1C1C` (`28×/28×`, recovering +8 bins over F23c's `20×`!), `MSR 0x1AD = MSR 0x1AE = 0x24242424_24242424` (`36×` across all 16 cores), `MSR 0x1AC = 0x00000000_00000000` (already consumed by PCU), **`MSR 0x198 = 0x00002146_00001F00` (`31×`), `busy_x1000 = 30999` (`31.00×`)**.
     - **`EXP_SELECTOR` at pure Rev `0`:** Writing `MSR 0x1AC[63] = 1` with `MSR 0x199 = 36×` held at 0ms (`a0 = 0x80000000_00000000`), was **consumed/cleared by PCU within 50 ms (`a50 = 0`)**, and delivered **`31.000×`** (`s198 = 0x1F00`, `busy = 31000`, `s690 = 0xC100C100` — Core Freq Limit + Max N-Core Turbo + EDP bit 8/24).
     - **`EXP_UNCORE` at pure Rev `0`:** Writing `0x1C20` (`Min=28, Max=32`) to `MSR 0x620` read back `0x1C20` in `MSR 0x620` (`obs=32`; note `HwCore.c` reads `0x620`, not `0x621` `UNCORE_PERF_STATUS`, while OCMB `cmd=01` domain 2 remained fused at `0x21C` = `28×`).
     - `MSR 0x61E` remained `#GP` at pure Rev `0`; `MSR 0x150` OC Mailbox readbacks were identical (`0x224` Core / `0x21C` Ring).
     - `CPUID.1:ECX` bit 3 (`MONITOR/MWAIT`) transitioned from `1` (`77FEFBFF` pre-`PpmInitialize`) to `0` (`77FEFBF7` post-`PpmInitialize` with BIOS C3/C6 on `Auto`), confirming Pillar 3 preserved stock RDIMM `Auto -> Disabled` safety.

**Decision — Step 4 (Broadwell-EP v4 Microcode-Removal TBU) DEFINITIVELY CLOSED (Negative):**
Unlike Haswell-EP v3 (`0x306F2`), removing `0x406F1` microcode (`MSR 0x08B == 0` from cold reset through `PpmInitialize` and `ReadyToBoot`) does **not** unlock all-core turbo past `31×` (`0x1AD/0x1AE = 36×` + `0x1AC[63]` semaphore pulse still clamps at `31.000×`), does **not** expose `MSR 0x61E`, and does **not** change `MSR 0x150` OC caps (`Ratio OC = 0`, `36×` core / `28×` uncore). The per-core-count turbo limit table is enforced in Broadwell-EP PCU ROM / silicon itself. Keep `Microcode Late-Load = ON` (`0x0B000041`) for daily/OS use, and pivot to the three verified remaining levers on `F23FLAB.BIN`:
1. **Light-load `32×–36×` turbo (1–5 active cores):** Enable BIOS Setup **CPU C3 + C6/C7** (Pillar 3 RDIMM fix) + `F9` menu **`Pkg C-Limit = C0/C1` (BDF8-safe)** + **`AutoCstate = FORCE ON`** and verify hardware `Core C6% > 0%` + `36×` single-core boost in Windows/ThrottleStop.
2. **BCLK & M.I.T. Gear Ratio testing:** Test unlocked M.I.T. Gear Ratio visibility and 103–105 MHz BCLK scaling.
3. **Uncore (`28×` already active) & FIVR Voltage Override (`MSR 0x150` `bit 9 = 1`):** Explore optional DXE voltage undervolting (`OCMB cmd=0x11`) since `0x150` is open (`st=00`) in UEFI DXE.

## December 26 — RDIMM C6/C7 + Autonomous C-State Verification (`36×` Turbo Bins Unlocked!)

**20:03–20:09 local** — Enabled BIOS Setup **CPU C3 = Enabled** and **CPU C6/C7 = Enabled** (preserved on 8× RDIMMs by Pillar 3 `PlatformCpuPolicy` patch) plus `F9` menu **`Pkg C-Limit = C0/C1` (BDF8-safe)** and **`AutoCstate = FORCE ON`**, then ran Windows `Measure-Ud4p.ps1 -CoreCounts 1,2,3,4,5,6,16 -Runs 1` (`windows-20261226-200811`, Windows High performance, microcode `0x0B000041`) alongside ThrottleStop 9.7.3 logging (`Logs/2026-12-26.txt`):
- **Idle C-state residency (`Get-Counter`):** `\Processor Information(_Total)\% C2 Time` jumped from **`0.00%`** (stock F23c with 8 RDIMMs) to **`92.8–94.0%`**, confirming cores now enter deep hardware C6 while `Pkg C-Limit = C0/C1` avoids package C6 (`BDF8`-safe).
- **Light-load turbo bins unlocked (first time above `31.0×` on this board with RDIMMs!):**
  - **Low-jitter bursts (`20:06:40–20:06:59`):** ThrottleStop hardware FID reached **`35.53×`** (`3.55 GHz`) at `47–49 W` and `20–24 °C`; peak `VID` climbed from stock `1.0488 V` (`31×`) up to **`1.1681 V`** (true `36×` V/F point).
  - **Pinned `Measure-Ud4p.ps1` staircase (`20:08:11–20:09:38`, High performance plan with background/TS polling waking 1–2 extra cores):**
    - `1C`: PerfMon **`3,273 MHz` avg / `3,368.5 MHz` peak** · TS peak **`34.85× @ 1.1681 V`** (was `3,100.0 MHz` flat on F23c)
    - `2C`: PerfMon **`3,275 MHz` avg / `3,289.2 MHz` peak** · TS peak **`33.19× @ 1.1279 V`** (was `3,100.0 MHz` flat)
    - `3C`: PerfMon **`3,186 MHz` avg / `3,207.4 MHz` peak** · TS peak **`32.59× @ 1.1014 V`** (was `3,100.0 MHz` flat)
    - `4C`: PerfMon **`3,126 MHz` avg / `3,137.5 MHz` peak** · TS peak **`32.06× @ 1.0750 V`** (was `3,100.0 MHz` flat)
    - `5C / 6C / 16C`: **`3,100.0 MHz`** (≥6 active cores once OS/TS background wakes are included).
- **Result:** **PASS — Pillar 3 (`PlatformCpuPolicy` RDIMM patch) + Pillar 5 (`MSR 0xE2` `C0/C1` + `AutoCstate`) works end-to-end on physical hardware**, recovering both **`28×` Uncore (+40%)** and **up to `35.5–36×` (+450–500 MHz)** light-load turbo on 8× RDIMMs with zero stability issues.

## December 26 — M.I.T. BCLK / Gear Ratio Trace, 102.5 MHz BCLK, `PeiCore` 64-PEIM Fix, and Live Pre-DRAM `0x61E` Capture (`UD4PLAB-002.TXT`)

**20:22–21:20 local** — Investigated M.I.T. `CPU Base Clock` / `Gear Ratio` behavior and resolved `V4PeiProbe` `PEI_HOB found=0` to capture live pre-DRAM / pre-`RST_CPL1` silicon telemetry:

1. **M.I.T. `CPU Base Clock` `Manual` mode & `AMITSE` lowercase `'m'` quirk (verified on hardware):**
   - In F23f `Setup` IFR (`Form 0x285D`), `Host/PCIe Clock Frequency` (`Q 0xE`), `Processor Base Clock(Gear Ratio)` (`Q 0xF`), and `Spread Spectrum Control` (`Q 0x10`) use `GrayOutIf (Q[0xD] == 0) || (Q[0xD] > 1)` — they un-grey **exclusively** when `CPU Base Clock` (`Setup[0x3A]`) is `1` (`Manual`), staying greyed on both `Auto` (`0`) and direct frequency entry (`> 1`, e.g., `100.00` = `0x07D2`).
   - `AMITSE` key table `0x2790` entry `[15]` traps unshifted lowercase `'m'` (`0x006D`) as control action `0x14` before letter input (turning typed `manual` into `anual`), whereas uppercase **`Shift + M`** (`0x004D`) passes through to `GenericComponentDxe` (`0x11471`), which sets `1` (`Manual`) and un-greys `1.00x / 1.25x / 1.67x / 2.50x` Gear Ratios cleanly (`Host Clock Value = 125.00MHz` confirmed on hardware screenshot).
2. **1:1 BCLK scaling verified at `102.50 MHz` (`LastBoot 20:22:24`):**
   - Windows boot-calibrated `CentralProcessor\0\~MHz` = **`2,665 MHz`** (`26 × 102.50 MHz` exact), giving **`3,177.5 MHz`** all-core (`31×`), **`3,690.0 MHz`** 1–2C (`36×`), and **`2,870.0 MHz`** uncore (`28×`, +43.5% over stock F23c), with `96.7–98.7%` C2 residency, all 3 NVMe drives online, and **zero** WHEA / `stornvme` / `PCI` / GPU warnings.
3. **Stock PEI `1.25x` (`125 MHz`) no-POST loop traced in F23f:**
   - Setting `Manual` + `Host/PCIe = 100.00 MHz` + `Gear Ratio = 1.25x` in stock F23f PEI failed to POST even with lowered CPU/uncore/RAM multipliers, requiring recovery. Disassembly of F23f `IccPlatform` (`0x219D–0x22BA`) + `GenericComponentPei` (`0xFFC29462`) + `GenericComponentDxe` (`0x24B00`) proved why: `IccPlatform` staged `SetBootClockSettings(125.00 MHz, 5:4)` (`GS_SHDW1 = 0x201`) and requested cold reset, stock PEI exited `0xFFC29462` (`+0x6393 == 0` due to `MSR 0x194[19:17] == 0`) without sending `H_GS = 0x60000001`, and subsequent boots re-hit the `Current (5:5) != Requested (5:4)` staging loop (plus unguarded DXE `RDMSR 0x61E` at `0x24B3C` when `+0x7F2B == 1`).
4. **Root cause & fix of `V4PeiProbe` `PEI_HOB found=0` (`PeiCore` 64-PEIM limit):**
   - Stock F23f `PeiCore` (`0xC016A8`) was compiled with `PcdPeiCoreMaxPeimPerFv = 0x40` (64), while stock `FV_BB` already contains 69 PEIMs (`#1–#64` `WdtPei..SoftStrapsPeim`, `#65–#68` recovery-only PEIMs gated by `BootInRecoveryModePpi`, `#69` `CapsuleX64` `DEPEX=FALSE`). `V4PeiProbe` at `0xD43EB0` was PEIM #70 and was never scanned into `PeimFileHandles[]`.
   - Patched all 15 audited `PcdPeiCoreMaxPeimPerFv` in-place immediate sites in `PeiCore` from `0x40` (64) → `0x50` (80) (+1 KiB CAR out of 256+ KiB, zero relocations touched, zero shifted bytes) and synced `Storage Boot Option Control = UEFI Only` + `PCIE_3 = x4x4` across both `StdDefaults` records (`0x200060` + external mirror `0x742FF0`) in [patch_f23f.py](../../build/c612-p1v10/patch_f23f.py). Verified offline (`UEFIExtract` 0 new warnings, exact 15-byte `PeiCore` diff, `boot_defaults.py` PASS) and in QEMU PFLASH XIP + OVMF (5/5 PASS), then flashed via Q-Flash Quick (`F23FPEI.BIN`, SHA-256 `15214a962480929e3f3dc7b885dfda625631e210b45ddafb6873a3e35f22178e`; note Q-Flash also synced `B_BIOS` to this verified image).
5. **Live Pre-DRAM / Pre-`RST_CPL1` Capture (`UD4PLAB-002.TXT`):**
   - **`PEI_HOB found=1 valid=1`** (`magic=31503456`, `size=2216`, `cksum=00009F38`) — both Stage 0 (`PEI_STAGE0_PRE_CPL1`) and Stage 1 (`PEI_STAGE1_POST_DRAM`) captured cleanly on physical E5-2697A v4!
   - **Stage 0 (`BIOS_RESET_CPL = 0x00000000`, `MEI HFS = 0x00000195`, `HGS = 0x00000000`, `SHDW1 = 0x00000200`, `MSR 0x08B = 0` pure Rev 0):**
     - **`PEI_MSR 61E valid=0` (`#GP`)** even before `RST_CPL1` and at microcode Rev `0` (also `#GP` in Stage 1 `BIOS_RESET_CPL = 0x00000606`) — definitively proving `MSR 0x61E` (`CR_PCIE_PLL_RATIO`) is hardware-fused off in E5-2697A v4 silicon from cold reset!
     - **`PEI_MSR 194 = 0x00000000`** from cold reset (Flex Ratio OC bins fused `0`).
     - **`CAPID 0..6`:** `00188904 08000083 56100000 0000000C 24038EA1 C62FBECB 602FBECB`.
     - **`B2P_05` (`READ_PCU_MISC_CONFIG`):** `0x00000000` (Stage 0) → `0x00400000` (Stage 1); `B2P_87` = `0x00000000`.
     - **`PEI_OCMB` (Stage 0, Rev 0, pre-CPL1):** `cmd=01` IA Core = `0x00000224` (`36×`, `Ratio OC = 0`, `Voltage Override = 1`), Ring = `0x0000021C` (`28×`, `Voltage Override = 1`), `cmd=02` = `0x21222424` (`36/36/34/33`), `cmd=18/1A/1C` = `st=0x1F` (unsupported even pre-CPL1).
   - **Next experiment (safety-gated):** Because `MSR 0x61E` is fused `#GP` even pre-`RST_CPL1` (and both `M_BIOS` and `B_BIOS` currently hold verified `F23FPEI.BIN`), any PCH-only `5:4` (`125 MHz`) `H_GS = 0x60000001` ramp test MUST: (a) skip `MSR 0x61E` completely, (b) leave `Setup[0x42]` at `Auto` and trigger solely via a one-shot `F9` Lab Menu action + one-shot CMOS arm byte cleared *before* `H_GS = 0x60000001` (zero brick/reset-loop risk even on both chips), and (c) verify DXE `MSR 0x61E` safety.

## December 27 — Step 2B Built & QEMU-Verified: Zero-Brick One-Shot `125 MHz (5:4)` Strap Image (`F23FSTRP.BIN`)

**02:35–02:50 local** — Audited F23f `CmosPei`, `PlatformEarlyInit`, `WdtPei`, `IccPlatform`, and `GenericComponentDxe`, then implemented and QEMU-verified the zero-brick Step 2B strap test image (`X99UD4P-F23f-FullLab.bin` / `F23FSTRP.BIN`, SHA-256 `4c12fca3c7da260c33c037eb5b8ab99d9359cd720641d4c44231a7aa4b901a84`):

- **Critical firmware audits completed before coding:**
  - **`GenericComponentDxe` (`0x682BC8`):** Audited all three `MSR 0x61E` references (`0x22B47`, `0x245FC/0x24684`, `0x24B32`); all three are already bypassed on Xeon via `[rcx+0x7F1D] == 1` (`0x7F2B`/`0x7F2C` are both cleared at `0x22BD1..0x22BF3`), so **zero** additional stock DXE modules required patching.
  - **`PlatformEarlyInit` (`0xC3C908`) & `CmosPei` (`0xD15788`):** `CmosPei` checksums strictly lower-bank `0x40..0x52` (`0xFFD15B04`), while `PlatformEarlyInit` (`0xFFC40634..0xFFC40640`) sets `RCBA + 0x3400 |= 0x04` (`RC.UE` = upper-bank CMOS `0x72`/`0x73` enable) *after* `FV_BB APRIORI`. Live QEMU testing caught this cold-reset hazard before flashing: early `APRIORI #12` PEIMs must use unmanaged lower-bank CMOS **`0x64..0x6F`** (`0x70`/`0x71`, NMI-masked, outside `CmosPei` `0x40..0x52`, `GenericComponentPei` `0xC0..0xC9`, and OVMF `0x5B..0x5F`).
  - **`WdtPei` (`0xC00148`) `WDT_ICCSURV` (bit 22) behavior:** Disassembly of `WdtPei` (`0x0365..0x037E`) confirmed that if `WDT_ICCSURV` (bit 22) is set on entry after a reset, `WdtPei` immediately executes `ReloadAndStart(1); while(1);` to force a 1-second WDT recovery reset. Therefore Boot #1 calls `WdtPpi->AllowKnownReset()` before `0xCF9 = 0x0E`, and Boot #2 Stage 0 (running *after* `WdtPei` at `APRIORI #6`) arms `WdtPpi->ReloadAndStart(45)` before MRC to provide a 45-second hardware OC Watchdog auto-revert safety net (`WDT` is disarmed automatically upon reaching `UD4PModDxe`).
  - **`IccPlatform` (`0x367D20`, `0x219D..0x22BA`):** With `Setup[0x42]` left `Auto`, if Boot #2 latches `125 MHz / 5:4`, `IccPlatform` in DXE automatically calls `ResetClockToDefault` and cold-resets back to `100 MHz / 5:5`. Because `V4PeiProbe` records `PM1_TMR` BCLK in both Stage 0 (`0x68..0x69`) and Stage 1 (`0x6E..0x6F`, transitioning `0x6C` `0xA1 -> 0xA2 -> 0xA3`, immutable once `0xA3`), the `125.0 MHz` proof survives `IccPlatform`'s self-healing reset intact.
- **Implementation & verification (`build/c612-p1v9/` + `build/c612-p1v10/`):**
  - `V4PeiProbe.efi` (`7,648 B`, SHA-256 `022fd479...`): Capstone-audited `0` static XIP writes, `1` `RDMSR`, `1` read-only `0x150` `WRMSR`, `3` PCI CF8/CFC `OUT`, `3` hard-clamped `0x64..0x6F` CMOS `OUT`, `2` `0xCF9` (`0x02 -> 0x0E`) `OUT`. Normal boots perform zero writes.
  - `UD4PModDxe.efi` (`67,584 B`, SHA-256 `e5b6bb4a...`): added [StrapCtrl.c](../../build/c612-p1v10/Ud4pLabPkg/StrapCtrl.c) (`CpuIo2` lower-bank CMOS `0x64..0x6F` & `PM1_TMR` BCLK, `ICC_OVERCLOCKING_PROTOCOL`, `WDT_PROTOCOL`, `F9 -> [K]` one-shot 125 MHz trigger with `[Y]` confirmation & `Setup` ratio readout, `[X]` clear/restore, `STRAP_TELEM` USB export); Capstone-audited **0 `OUT`** instructions.
  - Offline & live QEMU checks: `UEFIExtract NE A76` 0 new warnings, `boot_defaults.py` PASS (`UEFI Only`, `PCIE_3 = x4x4`) on staged `F23FSTRP.BIN`, and [verify_qemu.py](../../build/c612-p1v10/verify_qemu.py) **6/6 PASS** including live Q35 read-only PFLASH armed state-machine run (`55 -> A1 -> A2 -> A3`, `arm=0000`, `postHFS=0x60000195`, `shdw1=01`, `St0=100.1 MHz`, `St1=100.0 MHz`) and OVMF `[K]->[Y]` arm + `[X]` clear + `STRAP_TELEM` report verification. Ready for physical hardware run (`UD4PLAB-003.TXT`).

## Next test

With three physical cores enabled and busy, check whether changing only row 3 produces 34→35→34 at 100 MHz. See the [predictions, firmware offsets, two-core control and review of DeepSweep and PeiProbe](ud4p-f23c-turbo-controls.md). The earlier Step 4 proposal below is preserved for context. The review corrects its erratum reference and explains why unchanged behavior cannot identify a fuse.

## Earlier Step 4 proposal (deferred)

1. **Housekeeping (stock F23c)** — Return Uncore Ratio (`20×` in `V4P-010`) and C6/C7 State Support (`Enabled` in `V4P-009/010`) in BIOS Setup back to Auto so the baseline configuration is clean before modifying `M_BIOS`.
2. **Stock control (no flash) — read-only `MSR 0x150` mailbox baseline** — Boot [V4MailboxProbe 1.0](../../build/c612-p1v6/README.md) (`30,208` bytes, SHA-256 `3b410597524c1c31bc38538ad73e37549c5cae69735e51c45e269ae68d94652e`; Capstone-audited for 1 `RDMSR`, 1 allowlisted `MSR 0x150` `WRMSR`, no `OUT`; 5/5 Q35/OVMF checks passed). Issues only read opcodes `0x01` (domains 0–3), `0x10` (domains 0, 2) and `0x1C` (param 0) under stock `0x0B00002E` to record exact PCU completion status bytes (`0x150[39:32]`) and data words (`V4M-###.TXT`) before comparing against rev 0.
3. **Step 4 — Rev-0 microcode test (`M_BIOS` only, `B_BIOS` locked on stock F23c)**:
   - Verify `B_BIOS` holds clean stock F23c and take/verify a current backup before flashing `M_BIOS`.
   - Built and offline-verified with [build_rev0_f23c.py](../../build/c612-p1v7/README.md): local `build/c612-p1v7/runs/X99UD4P-F23c-Rev0.bin` (`16 MiB`, SHA-256 `36ba57e76157e40ebaf828f519ec5fe32ac51c4293993093a4afb5f49d55234b`). Changes are strictly fenced to FIT header/slot 4 (`C_V=1`, `cksum=0xA1`, `sum=0x00`, slot 4 retired to `Type 0x7F`) and `0xD321E0..0xD3F9DF` (`0x406F0` shifted down over removed `0x406F1`, tail `0xFF`-filled). `MPDT`, Startup AP data (`0xFFD000`) and Volume Top File are byte-identical to stock; `UEFIExtract NE A76` confirmed 3 surviving microcodes, 0 `0x406F1` matches across all extracted sections, and 0 new warnings.
   - Boot strictly to UEFI on the `32×` profile (do not boot Windows at rev 0 due to **BDX90** LLC erratum risk and OS microcode loading). Run `V4TurboProbe 1.2`, `V4MailboxProbe 1.0`, and [V4TurboTest 1.5](../../build/c612-p1v5/README.md) (`204,800` bytes, SHA-256 `6b14502c56803225d82a183588a3626008294cdeed5df70cf1b57d6d90484cdb`, updated to accept both `0B00002E` and rev-0 `00000000`; Capstone-audited, 28/28 fixture tests and 5/5 Q35/OVMF checks passed) at `MSR 0x08B == 0`.
   - **Pre-registered decision criteria:**
     - *If rev 0 holds `0x1AC[63]`, reaches `32×` in `0x198`/`APERF:MPERF`, or changes `0x150` acceptance:* microcode is implicated; next test late-loading stock `0x406F1` microcode (`0x0B000038`+) via `MSR 0x79` to see whether the behavior reverts.
     - *If rev 0 still clamps at `31×`, clears `0x1AC[63]`, and gives identical `0x150` responses:* rules out microcode as the limiter, confirming PCU ROM / fused enforcement, and pivots the branch to BCLK / 5:4 DMI-PEG strap (Wellsburg ME ICC) or pre-`BIOS_RESET_CPL` PEIM investigation.

## Maintaining this journal

Append each run with its date, saved capture ID, tool version, settings changed, prediction, result, recovery status and next decision. Keep failed predictions and distinguish skipped tests from negative results. Record a prediction before inspecting a fresh trace.

The raw V4P and V4T text files live in the workspace root. The Windows CSVs live under `build/c612-p1v5/runs/`. [Repository exclusions](../../.gitignore) keep these captures, built EFI files, guest disks and extracted firmware local. A Git checkout contains the research summaries and source once committed. Keep the original evidence separately when moving the project.
