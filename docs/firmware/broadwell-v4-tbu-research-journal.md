# Xeon E5 v4 turbo unlock research journal

**Last updated December 26, 2026 · Gigabyte GA-X99-UD4P F23c · Xeon E5-2697A v4**

**No all-core unlock demonstrated.** At 100 MHz BCLK, the board stored a 32× request for 6–16 active cores. The preboot measurements and the Windows 16-worker runs stayed near 3.10 GHz. A 30× request for 16 active cores did reduce the measured preboot ratio to 30×.

**Latest result** — [V4P-010](#v4p-010) (`V4TurboProbe 1.2`) captured matching HOB and DXE slot tables with `flags=1A`, `branch=01`, `marker=01` and zero nonzero working overrides across all 24 slots, ruling out a hidden 31× indexed override in F23c's post-selector mailbox path. The [next step](#next-test) resets C6/C7 to Auto, optionally baselines read-only `MSR 0x150` mailbox status codes on stock F23c, and prepares Step 4 (rev-0 microcode on `M_BIOS` with stock F23c kept on `B_BIOS`).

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

## Next test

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
