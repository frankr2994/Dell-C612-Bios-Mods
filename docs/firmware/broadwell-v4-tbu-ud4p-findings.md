# Broadwell-EP v4 (`0x406F1`) — UD4P F23c Empirical Findings

Testbed: **Gigabyte GA-X99-UD4P (F23c)**, **Intel Xeon E5-2697A v4** (`CPUID 0x406F1`, 16C/32T, 2.60 GHz base), BCLK 100 MHz.
Date: **2026-12-25** (branch `experiment/broadwell-v4-tbu`).

Raw capture files (`V4P-005..007.TXT`, `V4T-000..006.TXT`, and `build/c612-p1v5/runs/windows-*/*.csv`) are kept untracked per [`.gitignore`](../../.gitignore). Tooling lives in [`build/c612-p1v5/`](../../build/c612-p1v5/README.md).

## 1. Baseline Hardware & Firmware State (`V4TurboProbe`: `V4P-005`..`V4P-007`)

Across all three BIOS active-core-count profiles (`31×` factory, `30×` downward control, `32×` above-factory request), stock F23c boots with:

| Register / Field | Observed Value | Notes |
|---|---|---|
| `MSR 0x08B` (`IA32_BIOS_SIGN_ID`) | `0x0B00002E00000000` (UEFI) / `0x0B000038` (Windows) | Stock F23c microcode in UEFI; Windows late-loads `0x0B000038`. |
| `MSR 0x0CE` (`MSR_PLATFORM_INFO`) | `0x20080C3BF2811A00` | Base ratio `0x1A` (26×), bit 28 (`PROGRAMMABLE_RATIO_LIMITS_FOR_TURBO_MODE`) = `1`. |
| `MSR 0x194` (`MSR_FLEX_RATIO`) | `0x0000000000000000` | Unlocked (`bit 20 == 0`). |
| `MSR 0x150` (`OC_MAILBOX`) | `0x000002000000021C` | Snapshot unchanged across profiles. |
| `MSR 0x1AC` (`TURBO_RATIO_LIMIT3`) | `0x0000000000000000` | Stock F23c leaves `0x1AC[63] == 0`. |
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

- Under 16-core, 6-core, and 5-core loads, the CPU held a flat **3100 MHz (31.0×)** with `LimitPct = 100%` and `LimitFlags = 0` (no power/thermal throttling).
- Because `C3Pct` remained `0%` on all logical processors during the 5-core run, idle cores stayed in C0/C1 (keeping the package in the 16-core active bin rather than dropping to the 5-core `32×` bin). Crucially, the `32×` request written to `MSR 0x1AD`/`0x1AE` for 6–16 cores had no upward effect in Windows either.

## 4. Conclusions & Next Step

- **Steps 1–3 on stock F23c (`0x0B00002E` / `0x0B000038`) are complete:**
  - Downward active-core ratio overrides (`31× → 30×`) work directly via `MSR 0x1AD`/`0x1AE` without needing `MSR 0x1AC[63]`.
  - Above-factory requests (`31× → 32×` for 6–16 cores) are accepted into `MSR 0x1AD`/`0x1AE` by BIOS, and `MSR 0x1AC[63] = 1` is accepted without `#GP`, **but** the PCU still enforces the factory 31× ceiling and `MSR 0x1AC[63]` self-clears within ~1–90 ms without a coinciding BSP SMI.
- **Next step (Step 4):** Test whether stripping early `0x406F1` microcode (rev-0 boot on `M_BIOS` with stock F23c preserved on `B_BIOS`) changes `MSR 0x1AC[63]` persistence, `0x1AD..0x1AF` enforcement, or `MSR 0x150` OC Mailbox behavior, or whether the ceiling is hard-enforced by PCU ROM/fuses regardless of microcode revision.
