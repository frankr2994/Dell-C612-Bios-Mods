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

## 4. Step 4: Pure Rev-0 Microcode Test & Live `MSR 0x150` OC Mailbox (`UD4PLAB-000` & `UD4PLAB-001`)

Using [`X99UD4P-F23f-FullLab.bin`](../../build/c612-p1v10/README.md) (which relocates `0x406F1` rev `0x0B000041` out of FIT/PEI into a dedicated DXE RAW FFS and adds `UD4PModDxe` with an NVRAM-persistent Microcode ON/OFF toggle and `F9` Lab Menu), two live silicon captures were recorded on December 26:

1. **Early DXE Rev-0 vs. Post-`0x0B000041` (`UD4PLAB-000.TXT`, `ucode_mode=1`):**
   - `UD4PModDxeEntry` executed in early DXE prior to `PpmInitialize` (`0x198 = 0x0C00` `12×` LFM, `0x610 = 145W/174W` factory, `0x1AD = 0x1AE = 0x24242424_24242424` `36×` all 16 cores, `0x1AC = 0x80000000_00000000`).
   - Late-loading `0x0B000041` across all 32/32 LPs changed `MSR 0x0CE` from `00080C3B_F2811A00` → **`A0080C3B_F2811A00`** (bits 63 & 61 set vs. bit 61 only under `0x0B00002E`) and `MSR 0x690` from `00000000` → `A000A000`.
   - **Live `MSR 0x150` OC Mailbox readback (identical at Rev `0` and `0x0B000041`, open `st=00` in DXE):**
     - `cmd=01` (`READ_OC_CAPS`) IA Core (`p1=00`): `st=00`, `data=0x00000224` (`MaxRatio = 36×`, `bit 8` Ratio OC = `0`, `bit 9` Voltage Override = `1`).
     - `cmd=01` Ring/Uncore (`p1=02`): `st=00`, `data=0x0000021C` (`MaxRatio = 28×`, `bit 9` Voltage Override = `1`).
     - `cmd=01` GT (`p1=01`): `st=05`; SA (`p1=03`): `st=00`, `cmd=10` `data=0x13200000`; SVID (`cmd=12`): `st=00`; FIVR (`cmd=14`): `st=00`, `data=0x00000003`; Per-Core (`cmd=1C`): `st=0x1F` (unsupported).

2. **Pure Rev-0 Post-`PpmInitialize` Test (`UD4PLAB-001.TXT`, `ucode_mode=0`, `MSR 0x08B = 0x00000000`):**
   - Entire cold/warm boot (`PEI` → `PpmInitialize` → `DXE` → `ReadyToBoot`) ran at **pure Rev `0`** (`MSR 0x08B = 0x00000000`), then ran `[T]` Live Tests and `[E]` export before restoring `0x0B000041` via `[L]` prior to Windows handoff.
   - Even at pure Rev `0` with `MSR 0x1AD = MSR 0x1AE = 0x24242424_24242424` (`36×` all 16 cores) and `MSR 0x610 = 3408W / 4090W`:
     - `EXP_SELECTOR` pulsed `MSR 0x1AC[63] = 1` with `MSR 0x199 = 36×` → latched at 0 ms (`a0 = 0x80000000_00000000`), cleared by PCU within 50 ms (`a50 = 0`), and delivered **`31.000×`** (`MSR 0x198 = 0x1F00`, `busy = 31000`, `MSR 0x690 = 0xC100C100`).
     - `MSR 0x61E` still raised `#GP` at pure Rev `0`.
     - `MSR 0x150` OC Mailbox readbacks were identical (`0x224` Core / `0x21C` Ring).
     - `MSR 0x620` (`UNCORE_RATIO_LIMIT`) defaulted to **`0x1C1C` (`28×/28×`)** on F23f (vs. `20×` on F23c); `EXP_UNCORE` confirmed `0x620` accepts `32` (`0x1C20`) in the request MSR while OCMB/silicon enforces the fused `28×` ceiling.

## 5. RDIMM C6/C7 + Autonomous C-State Verification (`36×` Light-Load Bins Unlocked)

With `PlatformCpuPolicy` patched to preserve explicit `Enabled` for `C3` (`Setup[0xAB]`) and `C6/C7` (`Setup[0xAC]`) on RDIMMs, combined with `F9` menu `MSR 0xE2` `Pkg C-Limit = C0/C1` (BDF8-safe) and `AutoCstate = FORCE ON`, Windows (`windows-20261226-200811`, High performance, `0x0B000041`) + ThrottleStop 9.7.3 recorded:

- **Hardware idle C-state residency:** `\Processor Information(_Total)\% C2 Time` increased from **`0.00%`** (stock F23c) to **`92.8%–94.0%`** while keeping package C-states capped at `C0/C1`.
- **Light-load turbo bins unlocked:** Low-jitter bursts reached **`35.53×` (`3.55 GHz`)** and peak VID rose from `1.0488 V` (`31×`) to **`1.1681 V`** (`36×` V/F point).
- **Pinned staircase (`Measure-Ud4p.ps1` `1,2,3,4,5,6,16` cores, `windows-20261226-200811`):**
  - `1C`: `3,273 MHz` avg / `3,368.5 MHz` peak (TS peak **`34.85× @ 1.1681 V`**)
  - `2C`: `3,275 MHz` avg / `3,289.2 MHz` peak (TS peak **`33.19× @ 1.1279 V`**)
  - `3C`: `3,186 MHz` avg / `3,207.4 MHz` peak (TS peak **`32.59× @ 1.1014 V`**)
  - `4C`: `3,126 MHz` avg / `3,137.5 MHz` peak (TS peak **`32.06× @ 1.0750 V`**)
  - `5C / 6C / 16C`: `3,100.0 MHz` (`31.00× @ 1.0486 V`, ≥6 active cores once OS/TS background wakes are included).

## 6. Pre-DRAM / Pre-`RST_CPL1` PEI Capture (`UD4PLAB-002`) & BCLK / Gear Ratio Findings

1. **`PeiCore` 64-PEIM limit fix & live Pre-DRAM capture (`UD4PLAB-002.TXT`):**
   - Stock F23f `PeiCore` (`0xC016A8`) capped `PcdPeiCoreMaxPeimPerFv` at `0x40` (64), dropping `V4PeiProbe` (PEIM #70). Bumping all 15 audited `PeiCore` sites in-place from `0x40` → `0x50` (80) delivered `PEI_HOB found=1 valid=1` (`size=2216`, `cksum=00009F38`) on the first boot.
   - **Stage 0 (`PEI_STAGE0_PRE_CPL1`, `BIOS_RESET_CPL = 0x00000000`, `MEI HFS = 0x00000195`, `HGS = 0x00000000`, `MSR 0x08B = 0` pure Rev 0):**
     - **`MSR 0x61E` raised `#GP(0)` (`valid=0`) even before `RST_CPL1` and at microcode Rev `0`** (and remained `#GP` in Stage 1 `BIOS_RESET_CPL = 0x00000606`), definitively proving `MSR 0x61E` (`CR_PCIE_PLL_RATIO`) is hardware-fused off in E5-2697A v4 silicon.
     - **`MSR 0x194 = 0x00000000`** from cold reset; `CAPID 0..6 = 00188904 08000083 56100000 0000000C 24038EA1 C62FBECB 602FBECB`; `B2P_05` = `0x00000000` (Stage 0) → `0x00400000` (Stage 1); `PEI_OCMB` matched DXE (`0x224` Core / `0x21C` Ring, `cmd=02` `0x21222424`, `cmd=18/1A/1C` `st=0x1F`).
2. **M.I.T. BCLK & Gear Ratio results:**
   - **1:1 BCLK (`102.50 MHz`):** Verified live in Windows (`CentralProcessor\0\~MHz = 2,665 MHz`, exact `102.50 MHz`; `3,177.5 MHz` all-core, `3,690.0 MHz` 1–2C, `2,870.0 MHz` uncore, `96.7–98.7%` C2, zero WHEA / `stornvme` / `PCI` warnings across all 3 NVMe drives).
   - **M.I.T. `Manual` UI & `1.25x` stock-PEI loop:** `AMITSE` `0x2790[15]` swallows unshifted lowercase `'m'`; **`Shift + M`** sets `CPU Base Clock = Manual` (`1`) and un-greys `Gear Ratio` (`1.25x` → `125.00MHz`). Saving `1.25x` with stock PEI causes a no-POST reset loop because `IccPlatform` (`0x219D–0x22BA`) stages `125 MHz / 5:4` and cold-resets while stock `GenericComponentPei` (`0xFFC29462`, `+0x6393 == 0`) skips `H_GS = 0x60000001`, leaving `Current (5:5) != Requested (5:4)`.

## 7. Conclusions

- **Broadwell-EP v4 microcode-removal TBU is definitively ruled out on E5-2697A v4 (`0x406F1`):** Pure Rev `0` (`MSR 0x08B == 0`) from cold reset through `PEI` (`BIOS_RESET_CPL = 0`), `PpmInitialize`, and `ReadyToBoot` enforces the exact same `31.000×` all-core turbo ceiling, clears `0x1AC[63]`, faults `#GP` on `0x61E`, keeps `MSR 0x194 = 0`, and exposes the same `MSR 0x150` OC caps (`Ratio OC = 0`).
- **Real verified gains on this hardware:** Restoring `28×` uncore (+40% over F23c's `20×`), unlocking deep core C6 safely on 8× RDIMMs (+450–500 MHz light-load turbo up to `35.53× @ 1.1681 V`, `93.5%` C2/C6 residency), and 1:1 BCLK scaling (`102.50 MHz` verified clean → `3,177.5 MHz` all-core / `3,690 MHz` 1–2C / `2,870 MHz` uncore) are all verified live on physical hardware.
- **Next & final frequency test (built & QEMU-verified):** `F23FSTRP.BIN` (SHA-256 `4c12fca3...`) implements the strictly one-shot, lower-bank CMOS (`0x64..0x6F`, disarmed before touching ME), no-`0x61E` pre-DRAM `H_GS = 0x60000001` ramp triggered from `F9 -> [K] -> [Y]` with `Setup[0x42]` left `Auto`, `WdtPpi->AllowKnownReset()` on Boot #1, `PM1_TMR` Stage 0/1 BCLK capture + 45 s `WdtPpi->ReloadAndStart(45)` safety net on Boot #2, and confirmed Xeon-safe `GenericComponentDxe` (`[rcx+0x7F1D]==1` already skips all 3 `0x61E` sites). Passed 6/6 live QEMU XIP/OVMF tests (including `55 -> A1 -> A2 -> A3` Q35 `PM1_TMR` capture) and is staged for physical run (`UD4PLAB-003.TXT`).
