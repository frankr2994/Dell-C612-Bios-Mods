# Broadwell-EP v4 (`0x406F1`) Turbo Boost Unlock — Experiment Plan

Working branch: **`experiment/broadwell-v4-tbu`** (branched from `research/haswell-broadwell-cpu`).

The [master research journal](broadwell-v4-tbu-research-journal.md) records the completed experiments, discarded timing model and [C6/C7 control](broadwell-v4-tbu-research-journal.md#v4p-009).

## Goal

Determine empirically on a locked **Intel Xeon E5-2600 v4 (`0x406F1`)** (initial testbed: **E5-2697A v4** on **GA-X99-UD4P F23c** with DualBIOS `B_BIOS` recovery) whether:
1. Broadwell-EP's package override selector **`MSR 0x1AC[63]`** accepts any upward (or downward) `MSR 0x1AD`/`0x1AE`/`0x1AF` override when `MSR 0xCE[28] == 1` and `MSR 0x194[20] == 0`.
2. Stripping early `0x406F1` microcode (testing at microcode rev `0`, accounting for the **BDX90** LLC erratum caveat) changes `MSR 0x1AC[63]`, `MSR 0x1AD..0x1AF`, or `MSR 0x150` OC Mailbox acceptance.
3. If silicon enforces factory ratio ceilings at all microcode revisions, whether the **125 MHz / 5:4 DMI-PEG strap** path (`GenericComponentPei` / `IccPlatform`) provides an alternate frequency path.

## Ordered Test Matrix

| Step | Mode | Test | What It Proves | Status |
|---|---|---|---|---|
| **1. Baseline Read-Only** | Stock F23c + `V4TurboProbe` (built with `--board ud4p`) | Capture live `MSR 0x1AC`, `0x1AD..0x1AF`, `0x194`, `0xCE`, `0x8B`, a passive snapshot of `0x150` and F23c clock HOB rows. The probe issues no mailbox command. | Records the selector at probe time and the upper bounds retained in the HOB. | **Done** (`V4P-005..007`) with `0x1AC=0`, `0xCE[28]=1`, `0x194=0`, `0x1AD`/`0x1AE` matching BIOS Setup and `0x1AF=0x1F..1F`. |
| **2. Safe Downward Test** | Stock F23c + `V4TurboTest` (`30×` / `31×` profiles) | Program 16-core ratio below stock (`31× -> 30×`) via BIOS Setup (`0x1AE`), set `0x1AC[63] = 1`, sample 1 s @ 250 µs + BSP SMI counter (`0x34`). | Confirms downward `0x1AE` enforcement and characterizes `0x1AC[63]` behavior on `0x406F1`. | **Done** (`V4T-002..005`): `30×` applies immediately even with `0x1AC[63]=0`; `0x1AC[63]` accepts `1` then self-clears (~49–89 ms) with `SMI_TRANSITION=0`. |
| **3. Partial Upward Test** | Stock F23c + `V4TurboTest` (`32×` profile) + `Measure-Ud4p.ps1` | Request 6–16 core ratios above factory (`31× -> 32×`) in `0x1AD`/`0x1AE`, set `0x1AC[63] = 1`, measure live `0x198` & `APERF`/`MPERF` in UEFI and sustained load in Windows. | Distinguishes MSR write acceptance from actual PCU enforcement. | **Done** (`V4T-000..001`, `V4T-006`, Windows `5/6/16`-core runs): `0x1AC[63]` self-clears (~1.1 ms in `V4T-006`, `SMI_TRANSITION=0`); live ratio stays capped at **31× (3100 MHz)** in both UEFI and Windows. |
| **4. Rev-0 Microcode Test** | `M_BIOS` only (`B_BIOS` locked on stock F23c) | Remove `0x406F1` early microcode (compacted FIT), boot to UEFI shell, repeat Steps 1–3, then late-load stock `0x406F1` (`0x0B000038`+) via `MSR 0x79`. | Tests whether Broadwell-EP microcode blocks `0x150`/`0x1AC`/`0x1AD..0x1AF` or if the limit is hard-fused in PCU ROM. Watch for **BDX90** stability issues at rev 0. | **Pending** |

Full empirical results for Steps 1–3 are documented in [`docs/firmware/broadwell-v4-tbu-ud4p-findings.md`](broadwell-v4-tbu-ud4p-findings.md).

The [V4P-008 and V4P-009 comparison](ud4p-f23c-ratio-and-idle-trace.md#v4p-009) supports the registered DIMM explanation for disabled idle-state reporting. Even with C6/C7 explicitly enabled, Windows saw one idle state. The five-worker run could not establish the internal active-core count.

The [stock mailbox review](ud4p-f23c-ratio-and-idle-trace.md#oc-mailbox-after-the-selector) found no direct command carrying the 16-core row after the selector. The next proposed control is to inspect the indexed firmware overrides passively before considering mailbox writes.

## Safety Rules

- Keep `B_BIOS` on verified stock **F23c** before any `M_BIOS` flash.
- All experimental UEFI apps must `#GP`-guard every `RDMSR`/`WRMSR` and default to read-only inspection unless explicitly invoked.
- Keep raw captures (`V4P-*.TXT`, `CLOCK-*.TXT`, SPI dumps) untracked per [`.gitignore`](../../.gitignore).
