# V4TurboTest 1.5

Standalone x64 UEFI application for the Gigabyte GA-X99-UD4P F23c and Xeon E5-2697A v4 (406F1). It samples MSR 0x1AC after a single request to set bit 63. It does not program ratio bytes, voltage, BCLK, microcode, NVRAM or flash. The original V4TurboProbe stays separate.

## Three supported profiles

Use the BIOS active-core-count settings to select one complete profile per cold boot. All rows must be explicit. The app checks every row against the live ratio registers. The profile name describes the requested 16-core ratio. Keep CPU Clock Ratio and Turbo Per Core Limit Control on Auto, Turbo Boost enabled, BCLK at 100 MHz, and normal protections in place.

| Profile | 1–2 cores | 3 | 4 | 5 | 6–15 | 16 | Purpose |
|---|---:|---:|---:|---:|---:|---:|---|
| 32× | 36 | 34 | 33 | 32 | 32 | 32 | Above-factory request |
| 31× | 36 | 34 | 33 | 32 | 31 | 31 | Factory control |
| 30× | 36 | 34 | 33 | 32 | 31 | 30 | Downward control |

Start with the current 30× profile. For 31×, raise only row 16. For the 31× to 32× change, raise rows 6 through 16 in ascending order to keep the table non-increasing. A difference in clearing time alone cannot identify which hardware or firmware component changed the bit.

## Bench procedure

1. Leave the 30× settings from Test 5C unchanged for the first run. Run only one profile per boot.
2. On a writable removable FAT32 USB drive, save the existing `EFI\BOOT\BOOTX64.EFI` somewhere safe first. Copy the new [BOOTX64.EFI](bin/ud4p/EFI/BOOT/BOOTX64.EFI) to that same path. A separate USB drive also works. Leave other files alone.
3. Cold boot the USB drive as usual. Check for **V4TurboTest 1.5**, the reported microcode revision (`0B00002E` stock or `00000000` Step 4 rev 0), and the expected 16-core profile. It automatically inspects the hardware and saves the baseline before prompting. If blocked or the profile differs from what you set, keep the log and stop.
4. At **READY**, press Enter or wait 30 seconds for inspection only. To run the active trial instead, type uppercase **TEST** within 30 seconds. The fourth letter starts the trial immediately. Any other key cancels. Each boot needs fresh confirmation.
5. Both phases share one new `V4T-###.TXT` log at the root of the USB drive. The app uses the first free number from 000 through 999. Keep the file private. An active trial should have `RESTORATION verified=1` and a complete `END V4TURBOTEST` line. A complete log can still report a failed experiment.
6. After an active trial, the direct-boot app closes the log and pauses for 30 seconds before returning to firmware. Power down fully when the trial finishes. If the program hangs, warns about recovery, or the log ends at CONFIRMED, treat the selector state as unknown. Restore the original read-only probe on the USB drive and use it after a cold boot to compare against the starting configuration. The selected BIOS settings persist until changed in Setup.

For optional shell use, [V4TurboTest.efi](bin/ud4p/V4TurboTest.efi) is byte-identical. A shell providing the Shell Parameters protocol defaults to inspection and accepts `--test-selector` to request the confirmation prompt. Without that protocol the app uses the direct USB flow.

The active mode is experimental. A processor fault, firmware reset, or lockup could prevent restoration. The application has no persistent boot entry or automatic retry. It never boots an OS itself. Keep an ordinary cold-boot recovery path available.

## What the log means

- The hardware gate checks the processor signature, brand, invariant TSC and counter capability, native execution, SMBIOS board and BIOS, and a 16-core, 32-thread single package. Only the bootstrap processor runs the experiment.
- The saved Gigabyte Setup size, turbo configuration, BCLK setup field and all 16 active-count ratios must match the captured configuration. These settings do not independently measure BCLK.
- The original selector must be zero and 0x1AF must match the captured 0x1F1F1F1F1F1F1F1F. The gate checks the reported microcode latch (accepts stock `0B00002E` or Step 4 rev-0 `00000000`, read passively and potentially stale), core count, programmable ratios, base 26, Flex Ratio, EIST, turbo, selected live power and thermal indicators, and counters.
- After confirmation the program flushes the log, rechecks the live state, and attempts a single guarded write of bit 63. TIMING brackets the write with fenced TSC timestamps. A full one-second run has 4,007 TRACE records. The first targets are 0, 1, 5, 10, 25, 50 and 100 microseconds. The next 4,000 targets occur every 250 microseconds from 250 through 1,000,000 microseconds inclusive. Data stays in memory until cleanup. A hang can lose those samples.
- CADENCE reports the longest gap between consecutive selector read starts, the largest delay relative to a target, and the count of reads that started at least 250 microseconds late. Divide tick values by 2,600 to get approximate microseconds. A late read can be followed by a shorter gap because the schedule stays anchored to the original write.
- Divide each TRACE begin_ticks and end_ticks by 2600 for approximate microseconds from write_end, assuming the recorded 2.60 GHz TSC. Interrupts can delay a read. Use the actual times. TRANSITION gives zero-based indices and conservative bounds for the first observed set-to-clear change, including uncertainty in the write time. A change and reversal between reads can go undetected. Discard timing on faults or timer errors.
- `held` means bit 63 was set at the sampled points. `clear_immediately` cannot distinguish an ignored write from a selector that cleared before readback. `selector_changed` means the bit changed during observation. After an early clear the app continues sampling through the one-second deadline to check for reassertion. A reassertion, required MSR fault or unexpected state ends sampling and triggers cleanup.
- Cleanup rechecks the selector, attempts a guarded clear if needed or unreadable, then checks the selector and all three original ratio registers. A separate post-test window checks again. An unchanged selector needs no restore write. A changed ratio table triggers a warning. This app deliberately has no means of rewriting the table.
- `busy_ratio_x1000` is 26000 times the APERF delta divided by the MPERF delta, rounded. Only use windows with `window_valid=1`. WINDOW1 starts just before the write. Fifty 20 ms windows cover the trial, including the time after an observed clear. A brief change may be invisible in the average. A value of 32000 means 32× on the busy bootstrap processor. A sustained all-core result requires a separate controlled workload.

## Reading the SMI counter

Intel documents [MSR 0x34 as a thread-scoped 32-bit SMI counter](https://cdrdv2-public.intel.com/835765/335592-sdm-vol-4.pdf#page=229) in a [table supported on Xeon E5 v4](https://cdrdv2-public.intel.com/835765/335592-sdm-vol-4.pdf#page=356). The app only observes the bootstrap thread. The first SMI reading precedes the selector write. Later points read the counter before and after the timed selector read. If a counter read faults, the remaining counter readings are disabled and the selector experiment continues. Ignore numeric SMI fields whenever their validity flag is zero.

- `SMI_TRACE` counts observed increments from just before the write through the last captured point. Deltas handle a 32-bit wrap.
- `SMI_TRANSITION` appears when the trace shows a set-to-clear change. The outer delta spans from before the last set reading to after the first clear reading. The inner delta counts only increments between those two reads. A positive outer delta with zero inner delta leaves the event order uncertain.
- An increment in that interval gives a timing correlation. It cannot identify the writer. A zero delta leaves other threads and unobserved changes unresolved.

## Offline build and tests

From the repository root with the existing VS2022, EDK2, NASM, Python dependencies and QEMU installation, run

```powershell
python -B build/c612-p1v5/compile.py
python -B build/c612-p1v5/run.py
```

The build checks the x64 EFI subsystem, the compiled register write sequence and instruction counts. The Q35 test reuses the read-only probe's guest FAT and OVMF helpers. It verifies that the production application refuses the guest and preserves an existing log. A separate fixture uses synthetic register values and contains no WRMSR instruction. It exercises the exception paths with an unsupported x2APIC read and a noncanonical memory reference at the simulated write site. It also checks simulated acceptance, rejection, resets, faults, gating and cleanup. These tests cannot establish physical CPU behavior or guarantee recovery on a real machine. Never deploy the fixture.
