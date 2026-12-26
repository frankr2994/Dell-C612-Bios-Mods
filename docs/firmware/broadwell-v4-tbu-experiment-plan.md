# Broadwell-EP v4 (`0x406F1`) Turbo Boost Unlock — Experiment Plan

Working branch: **`experiment/broadwell-v4-tbu`** (branched from `research/haswell-broadwell-cpu`).

The [master research journal](broadwell-v4-tbu-research-journal.md) records the completed experiments, discarded timing model, [C6/C7 control](broadwell-v4-tbu-research-journal.md#v4p-009) and [V4P-010 mailbox-slot capture](broadwell-v4-tbu-research-journal.md#v4p-010).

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
| **4. Rev-0 Microcode Test** | `M_BIOS` only (`B_BIOS` locked on stock F23c) | Reset Uncore and C6/C7 to Auto; capture stock read-only `MSR 0x150` (`V4MailboxProbe 1.0`) baseline (`V4M-000.TXT`). Flash offline-verified rev-0 image (`build/c612-p1v7/runs/X99UD4P-F23c-Rev0.bin`, surgical FIT-compacted `0x406F1` removal preserving Startup AP data at `0xFFD000`) to `M_BIOS` only, boot strictly to UEFI (avoid OS boot at rev 0 due to **BDX90**), run `V4TurboProbe 1.2`, `V4MailboxProbe 1.0`, and `V4TurboTest 1.5` on the `32×` profile, and if rev 0 changes behavior, test late-loading stock `0x406F1` (`0x0B000038`+) via `MSR 0x79`. | Tests whether Broadwell-EP microcode blocks `0x150`/`0x1AC`/`0x1AD..0x1AF` or if the 31× limit is hard-fused in PCU ROM. | **Next** |

Full empirical results for Steps 1–3 are documented in [`docs/firmware/broadwell-v4-tbu-ud4p-findings.md`](broadwell-v4-tbu-ud4p-findings.md).

The [V4P-008 and V4P-009 comparison](ud4p-f23c-ratio-and-idle-trace.md#v4p-009) supports the registered DIMM explanation for disabled idle-state reporting. Even with C6/C7 explicitly enabled, Windows saw one idle state. The five-worker run could not establish the internal active-core count.

The [stock mailbox review and V4P-010 capture](ud4p-f23c-ratio-and-idle-trace.md#v4p-010) confirmed `flags=1A`, `branch=01`, `marker=01`, and zero nonzero indexed working overrides across all 24 slots in both the retained HOB and DXE provider (`SLOTS_COMPARE` all diffs `0`), ruling out a hidden 31× override in F23c's post-selector path. Because capability initialization (`189C3–189D7`) pre-fills `5F8C` slots `0–15` with `0x24` (36×), passive `response_raw=00000024` cannot distinguish `1C` acceptance from an early `0x80000002` exit; establishing live PCU mailbox status requires an active read-opcode query (`V4MailboxProbe 1.0`, opcodes `0x01`/`0x10`/`0x1C`).

The [`BIOS_RESET_CPL` ordering trace](ud4p-f23c-ratio-and-idle-trace.md#microcode-and-bios_reset_cpl-ordering) confirmed that stock F23c already invokes `GenericComponentPeiEntry 0x19BA2` (via `UncoreInitPeim 0x2DD1B → 0x1B752` synchronous `NotifyPpi` on `gPchResetPpiGuid`) **before `RST_CPL1` (bit 1), `RST_CPL2` (bit 2), or DXE `RST_CPL3`/`RST_CPL4` (bits 3–4)** are ever set, ruling out late `BIOS_RESET_CPL` timing as the blocker.

## Step 4 Gate & Decision Criteria

Before flashing `M_BIOS` for Step 4:
1. Return BIOS Setup C6/C7 from `Enabled` (`c6_AC=2`) to `Auto` (`0`).
2. Confirm `B_BIOS` holds verified stock F23c and preserve a current backup of `M_BIOS`.
3. Verify the offline rev-0 image changes only the `0x406F1` microcode and compacted FIT entries (valid `C_V=1` checksum, Startup AP data at `0xFFD000` intact).
4. Optional pre-flash stock baseline: run a guarded read-opcode `MSR 0x150` query (`0x01` domains 0/2, `0x10`, `0x1C`; no write opcodes) under `0x0B00002E` for a direct rev-0 comparison.

Expected Step 4 outcomes (UEFI-only, `32×` profile, `MSR 0x08B == 0`):
- **Microcode-gated signal:** `MSR 0x1AC[63]` holds without self-clearing, `MSR 0x198`/`APERF:MPERF` reaches `32×`, or `MSR 0x150` acceptance changes at rev 0 -> proceed to late microcode load (`MSR 0x79`) testing.
- **Silicon/PCU-ROM ceiling:** `31×` clamp, `0x1AC[63]` self-clear, and `0x150` behavior persist unchanged at rev 0 -> rules out microcode as the blocker and pivots to BCLK / 5:4 DMI-PEG strap (Wellsburg ME ICC) or pre-`BIOS_RESET_CPL` PEIM investigation.

## Safety Rules

- Keep `B_BIOS` on verified stock **F23c** before any `M_BIOS` flash.
- All experimental UEFI apps must `#GP`-guard every `RDMSR`/`WRMSR` and default to read-only inspection unless explicitly invoked.
- Keep raw captures (`V4P-*.TXT`, `CLOCK-*.TXT`, SPI dumps) untracked per [`.gitignore`](../../.gitignore).
