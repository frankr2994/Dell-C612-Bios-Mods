# Broadwell-EP v4 (`0x406F1`) Turbo Boost Unlock — Experiment Plan

Working branch: **`experiment/broadwell-v4-tbu`** (branched from `research/haswell-broadwell-cpu`).

## Goal

Determine empirically on a locked **Intel Xeon E5-2600 v4 (`0x406F1`)** (initial testbed: **E5-2697A v4** on **GA-X99-UD4P F23c** with DualBIOS `B_BIOS` recovery) whether:
1. Broadwell-EP's package override selector **`MSR 0x1AC[63]`** accepts any upward (or downward) `MSR 0x1AD`/`0x1AE`/`0x1AF` override when `MSR 0xCE[28] == 1` and `MSR 0x194[20] == 0`.
2. Stripping early `0x406F1` microcode (testing at microcode rev `0`, accounting for the **BDX90** LLC erratum caveat) changes `MSR 0x1AC[63]`, `MSR 0x1AD..0x1AF`, or `MSR 0x150` OC Mailbox acceptance.
3. If silicon enforces factory ratio ceilings at all microcode revisions, whether the **125 MHz / 5:4 DMI-PEG strap** path (`GenericComponentPei` / `IccPlatform`) provides an alternate frequency path.

## Ordered Test Matrix

| Step | Mode | Test | What It Proves |
|---|---|---|---|
| **1. Baseline Read-Only** | Stock F23c + `V4TurboProbe` (`--board ud4p`) | Capture live `MSR 0x1AC`, `0x1AD..0x1AF`, `0x194`, `0xCE`, `0x8B`, `0x150` cmd `0x01`, and F23c clock HOB (`0xABC4`). | Establishes whether stock F23c already sets `0x1AC[63]` and what upper bound PEI records. |
| **2. Safe Downward Test** | Stock F23c + guarded UEFI test app | Write one active-core ratio *below* stock (e.g., 3-core `34x -> 30x`) into `0x1AD` + set `0x1AC[63] = 1`, read back and test under load. | Confirms the `0x1AC[63]` write/activation path works on `0x406F1` (unlike RC9's buggy `0x1AF[63]`). |
| **3. Partial Upward Test** | Stock F23c + guarded UEFI test app | Request one active-core ratio *above* stock but `<=` 1-core max (e.g., 3-core `34x -> 35x`), read back `0x1AD` + `0x1AC[63]`, and measure live `IA32_PERF_STATUS` (`0x198`) under 3-core load. | Distinguishes MSR write acceptance from actual PCU enforcement. |
| **4. Rev-0 Microcode Test** | `M_BIOS` only (`B_BIOS` locked on stock F23c) | Remove `0x406F1` early microcode (compacted FIT), boot to UEFI shell, repeat Steps 1–3, then late-load stock `0x406F1` (`0x0B000038`+) via `MSR 0x79`. | Tests whether Broadwell-EP microcode blocks `0x150`/`0x1AC`/`0x1AD..0x1AF` or if the limit is hard-fused in PCU ROM. Watch for **BDX90** stability issues at rev 0. |

## Safety Rules

- Keep `B_BIOS` on verified stock **F23c** before any `M_BIOS` flash.
- All experimental UEFI apps must `#GP`-guard every `RDMSR`/`WRMSR` and default to read-only inspection unless explicitly invoked.
- Keep raw captures (`V4P-*.TXT`, `CLOCK-*.TXT`, SPI dumps) untracked per [`.gitignore`](../../.gitignore).
