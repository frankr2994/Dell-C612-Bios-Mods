# Broadwell-EP v4 (`0x406F1`) — UD4P F23c Empirical Findings

Testbed: **Gigabyte GA-X99-UD4P (F23c)**, **Intel Xeon E5-2697A v4** (`CPUID 0x406F1`, 16C/32T, 2.60 GHz base), BCLK 100 MHz.
Capture dates span **December 24–26, 2026** on branch `experiment/broadwell-v4-tbu`. The [master research journal](broadwell-v4-tbu-research-journal.md) includes the original `V4P-000` capture, the rejected 128 ms hypothesis and the rationale for each test.

Raw capture files (`V4P-000.TXT`, `V4P-005..010.TXT`, `V4T-000..006.TXT`, and `build/c612-p1v5/runs/windows-*/*.csv`) are kept untracked per [`.gitignore`](../../.gitignore). See the [read-only probe](../../build/c612-p1v2/README.md) and [active selector test](../../build/c612-p1v5/README.md).

## 1. Baseline Hardware & Firmware State (`V4TurboProbe`: `V4P-005`..`V4P-007`)

Across all three BIOS active-core-count profiles (`31×` factory, `30×` downward control, `32×` above-factory request), stock F23c boots with:

| Register / Field | Observed Value | Notes |
|---|---|---|
| Reported microcode | `0x0B00002E00000000` (UEFI latch) / `0x0B000038` (Windows registry) | The passive UEFI latch matches the F23c FIT entry. The captures do not identify the loader or exact update time. |
| `MSR 0x0CE` (`MSR_PLATFORM_INFO`) | `0x20080C3BF2811A00` | Base ratio `0x1A` (26×), bit 28 (`PROGRAMMABLE_RATIO_LIMITS_FOR_TURBO_MODE`) = `1`. |
| `MSR 0x194` (`MSR_FLEX_RATIO`) | `0x0000000000000000` | OC lock bit 20 clear, zero advertised OC bins. This does not establish upward ratio permission. |
| `MSR 0x150` (`OC_MAILBOX`) | `0x000002000000021C` | Snapshot unchanged across profiles. |
| `MSR 0x1AC` (`TURBO_RATIO_LIMIT3`) | `0x0000000000000000` | Clear when the probe sampled it. Earlier firmware writes are possible. |
| `MSR 0x1AF` (`TURBO_RATIO_LIMIT2`) | `0x1F1F1F1F1F1F1F1F` | Untouched (31× across all 8 bytes) on all profiles. |

BIOS Setup active-core-count settings (`Setup[0x0055..0x0073]`) map directly into `MSR 0x1AD` (1–8 cores) and `MSR 0x1AE` (9–16 cores):

| Profile | Probe Log | `MSR 0x1AD` (1–8C) | `MSR 0x1AE` (9–16C) | UEFI Live Ratio (`0x198` / `APERF:MPERF`) |
|---|---|---|---|---|
| **31×** (factory) | `V4P-005` | `1F1F1F2021222424` | `1F1F1F1F1F1F1F1F` | **31.000×** (3100 MHz) |
| **30×** (downward) | `V4P-006` | `1F1F1F2021222424` | `1E1F1F1F1F1F1F1F` | **30.000×** (3000 MHz) |
| **32×** (above-factory) | `V4P-007` | `2020202021222424` | `2020202020202020` | **31.000×** (3100 MHz) |

**Key observation:** The downward `30×` limit in `MSR 0x1AE` takes effect immediately in UEFI (`status_ratio=30`, `busy_ratio_x1000=30000`) with `MSR 0x1AC[63] == 0`, whereas the above-factory `32×` table in `0x1AD`/`0x1AE` is clamped to the factory 16-core ceiling (`31×`).

## 2. Active `MSR 0x1AC[63]` Selector Trials (`V4TurboTest`: `V4T-000`..`V4T-006`)

`V4TurboTest` writes a single `WRMSR(0x1AC, 1ULL << 63)` on the BSP without modifying `0x1AD..0x1AF`, samples `0x1AC`, `IA32_PERF_STATUS` (`0x198`), `APERF`/`MPERF`, and (in v1.4) the BSP SMI counter (`MSR 0x34`), then verifies full restoration (`RESTORATION verified=1`).

### Summary of All UEFI Runs

| Log | Version | Profile | Trace Duration | Outcome | `0x1AC[63]` Clear Timing (approx. from write) | BSP SMI Delta (`1s` / transition) | Live Ratio (`0x198` & `busy_ratio_x1000`) |
|---|---|---|---|---|---|---|---|
| `V4T-000` | 1.1 | 32× | Immediate + 20 ms window | `selector_changed` | Set immediately, cleared by end of 20 ms `WINDOW1` | n/a | `31` / `31000` |
| `V4T-001` | 1.2 | 32× | 20 ms (12 pts) + windows | `selector_changed` | Still set at 20 ms (`WINDOW1`), cleared by `WINDOW2` | n/a | `31` / `31000` |
| `V4T-002` | 1.2 | 31× | 20 ms (12 pts) + windows | `selector_changed` | Still set at 20 ms (`WINDOW1`), cleared by `WINDOW2` | n/a | `31` / `31000` |
| `V4T-003` | 1.2 | 30× | 20 ms (12 pts) + windows | `held` (restored by app) | Still set through `WINDOW3`; cleared by cleanup write | n/a | `30` / `30000` |
| `V4T-004` | 1.4 | 30× | 1.0 s @ 250 µs (4,007 pts) | `selector_changed` | Sample `361→362`: **88.75–89.00 ms** (`230,750,404..231,402,496` ticks) | `66` / `outer=0, inner=0` | `30` / `30000` |
| `V4T-005` | 1.4 | 31× | 1.0 s @ 250 µs (4,007 pts) | `selector_changed` | Sample `200→201`: **48.50–48.75 ms** (`126,100,383..126,752,511` ticks) | `65` / `outer=0, inner=0` | `31` / `31000` |
| `V4T-006` | 1.4 | 32× | 1.0 s @ 250 µs (4,007 pts) | `selector_changed` | Sample `10→11`: **1.00–1.25 ms** (`2,600,383..3,252,479` ticks) | `65` / `outer=0, inner=0` | `31` / `31000` |

### Key Findings from `V4TurboTest`

1. **`WRMSR 0x1AC[63]=1` is accepted without `#GP` and latches briefly:** On all 7 runs (`write_ok=1`), `MSR 0x1AC` read back `0x8000000000000000` after the write.
2. **The selector bit self-clears asynchronously across all three profiles:** In the 1-second v1.4 traces, bit 63 cleared back to `0` on `30×` (~88.9 ms), `31×` (~48.6 ms), and `32×` (~1.1 ms) and never reasserted. Comparing `V4T-001` (`32×`, still set at 20 ms) with `V4T-006` (`32×`, cleared at ~1.1 ms) shows the clearing delay varies across runs rather than being a fixed per-profile constant.
3. **No BSP SMI coincides with the clear:** All three v1.4 runs logged `SMI_TRANSITION valid=1 outer_delta=0 inner_delta=0` (with 65–66 SMIs across the full 1-second trace and `late_by_250us_or_more=0`), ruling out a synchronous BSP SMI handler clearing the bit at the transition boundary. (Other threads or PCU firmware remain possible clearing agents.)
4. **No frequency uplift on `32×`:** Across every window (including while `0x1AC[63] == 1`), `IA32_PERF_STATUS` remained `0x1F00` (`31×`) and `busy_ratio_x1000` remained `31000`. `MSR 0x1AD`, `0x1AE`, and `0x1AF` were unchanged throughout.

## 3. Windows Sustained-Load Cross-Check (`Measure-Ud4p.ps1`)

To verify whether the `32×` BIOS profile (6–16 cores requested at 32×) ever produces 32× under OS load, [`Measure-Ud4p.ps1`](../../build/c612-p1v5/Measure-Ud4p.ps1) ran pinned scalar integer workloads on physical cores under Windows (OS microcode `0x0B000038`, 10× 1 s samples per run):

| Capture | Profile | Active Workers | Estimated MHz (min / avg / max) | `LimitPct` min | `LimitFlags` max | `C3Pct` max |
|---|---|---|---|---|---|---|
| `windows-20261225-204134/run-1.csv` | 32× | 16 | 3098.3 / **3099.9** / 3100.0 | 100% | n/a | n/a |
| `windows-20261225-204134/run-2.csv` | 32× | 16 | 3098.4 / **3099.9** / 3100.0 | 100% | n/a | n/a |
| `windows-20261225-204555/cores-5-run-1.csv` | 32× | 5 | 3099.9 / **3100.0** / 3100.2 | 100% | 0 | 0% |
| `windows-20261225-204555/cores-6-run-1.csv` | 32× | 6 | 3100.0 / **3100.0** / 3100.0 | 100% | 0 | 0% |
| `windows-20261225-204555/cores-16-run-1.csv` | 32× | 16 | 3098.2 / **3099.9** / 3100.1 | 100% | 0 | 0% |

- The three detailed runs reported 100% worker busy time, `LimitPct = 100%` and zero Windows limit flags. The OS Actual Frequency counter averaged 3,101.06 MHz with 16 workers. The 32× label identifies the preceding BIOS configuration. The Windows script did not read the live MSRs.
- All 32 logical processors reported a single ACPI idle state in Windows event 55. Zero measured C3 time and background work leave the exact active-core count uncertain in the five-worker trial. See the [F23c idle-state trace and control](ud4p-f23c-ratio-and-idle-trace.md#v4p-009).

## 4. Conclusions & Next Step

- **Steps 1–3 on stock F23c (`0x0B00002E` / `0x0B000038`) are complete:**
  - The 30× BIOS setting took effect before the app wrote the selector and persisted after the bit cleared. Earlier activation by firmware remains possible.
  - BIOS stored the 32× request in `0x1AD` and `0x1AE`. The selector accepted a write without `#GP`. The observed ceiling remained 31×. Its enforcement mechanism and the identity of the component clearing the selector remain unresolved.
- **Stock control before Step 4** — [V4P-008 and V4P-009](ud4p-f23c-ratio-and-idle-trace.md#v4p-009) show the saved C6/C7 choice changing from Auto to Enabled. Both memory counts remained 8, C6 reporting stayed off and Windows still saw one idle state per processor. All three BSP samples stayed at 31× in each capture.
- **Mailbox review and `V4P-010`** — The [stock code](ud4p-f23c-ratio-and-idle-trace.md#oc-mailbox-after-the-selector) selects the one-core value (36×) for command `11` and models 36× for `1D` when indexed overrides are zero. `V4P-010` (`V4TurboProbe 1.2`, 07:31:24) confirmed `flags=1A`, `branch=01`, `marker=01`, `nonzero_working=0` across all 24 slots and identical HOB/DXE copies (`SLOTS_COMPARE` all diffs `0`), ruling out a hidden 31× indexed override. Because capability init (`189C3–189D7`) pre-fills `5F8C` slots `0–15` with `0x24` (36×), `response_raw=00000024` cannot distinguish `1C` acceptance from an early `0x80000002` exit.
- **Next step** — Return C6/C7 to Auto, optionally capture a stock read-only `MSR 0x150` (`0x01`/`0x10`/`0x1C`) completion-status baseline, and proceed to **Step 4** (FIT-compacted rev-0 microcode on `M_BIOS` with stock F23c locked on `B_BIOS`; see [Next test](broadwell-v4-tbu-research-journal.md#next-test) and [Experiment plan](broadwell-v4-tbu-experiment-plan.md#ordered-test-matrix)).
