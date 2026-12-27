# Broadwell-EP v4 (`0x406F1`) Turbo Boost Unlock — Experiment Plan

Working branch: **`experiment/broadwell-v4-tbu`** (branched from `research/haswell-broadwell-cpu`).

> **December 26 — Step 4 completed & RDIMM C6/C7 verified:** Pure rev-0 microcode testing (`UD4PLAB-000.TXT` & `UD4PLAB-001.TXT`, `MSR 0x08B = 0x00000000` from reset through `PpmInitialize` and `ReadyToBoot`) definitively ruled out a Haswell-style rev-0 all-core turbo unlock on E5-2697A v4 (`31.00×` hard clamp persists with `0x1AD/0x1AE = 36×` and `0x1AC[63]` pulse). Separately, patching `PlatformCpuPolicy`'s RDIMM check + enabling `MSR 0xE2` `Pkg C-Limit = C0/C1` (BDF8-safe) and `AutoCstate = ON` unlocked `92.8–94.0%` hardware C2/C6 residency and up to `35.53×` (`1.1681 V`) light-load turbo on 8× RDIMMs alongside `28×` uncore.

The [master research journal](broadwell-v4-tbu-research-journal.md) records the completed experiments, discarded timing model, [C6/C7 control](broadwell-v4-tbu-research-journal.md#v4p-009) and [V4P-010 mailbox-slot capture](broadwell-v4-tbu-research-journal.md#v4p-010).

## Goal

Determine empirically on a locked **Intel Xeon E5-2600 v4 (`0x406F1`)** (initial testbed: **E5-2697A v4** on **GA-X99-UD4P F23c** with DualBIOS `B_BIOS` recovery) whether:
1. Broadwell-EP's package override selector **`MSR 0x1AC[63]`** accepts any upward (or downward) `MSR 0x1AD`/`0x1AE`/`0x1AF` override when `MSR 0xCE[28] == 1` and `MSR 0x194[20] == 0`.
2. Stripping early `0x406F1` microcode (if the effective revision can be verified) changes `MSR 0x1AC[63]`, `MSR 0x1AD..0x1AF`, or `MSR 0x150` OC Mailbox acceptance.
3. If silicon enforces factory ratio ceilings at all microcode revisions, whether the **125 MHz / 5:4 DMI-PEG strap** path (`GenericComponentPei` / `IccPlatform`) provides an alternate frequency path.

## Ordered Test Matrix

| Step | Mode | Test | What It Proves | Status |
|---|---|---|---|---|
| **1. Baseline Read-Only** | Stock F23c + `V4TurboProbe` (built with `--board ud4p`) | Capture live `MSR 0x1AC`, `0x1AD..0x1AF`, `0x194`, `0xCE`, `0x8B`, a passive snapshot of `0x150` and F23c clock HOB rows. The probe issues no mailbox command. | Records the selector at probe time and the upper bounds retained in the HOB. | **Done** (`V4P-005..007`) with `0x1AC=0`, `0xCE[28]=1`, `0x194=0`, `0x1AD`/`0x1AE` matching BIOS Setup and `0x1AF=0x1F..1F`. |
| **2. Safe Downward Test** | Stock F23c + `V4TurboTest` (`30×` / `31×` profiles) | Program 16-core ratio below stock (`31× -> 30×`) via BIOS Setup (`0x1AE`), set `0x1AC[63] = 1`, sample 1 s @ 250 µs + BSP SMI counter (`0x34`). | Confirms downward `0x1AE` enforcement and characterizes `0x1AC[63]` behavior on `0x406F1`. | **Done** (`V4T-002..005`): `30×` applies immediately even with `0x1AC[63]=0`; `0x1AC[63]` accepts `1` then self-clears (~49–89 ms) with `SMI_TRANSITION=0`. |
| **3. Partial Upward Test** | Stock F23c + `V4TurboTest` (`32×` profile) + `Measure-Ud4p.ps1` | Request 6–16 core ratios above factory (`31× -> 32×`) in `0x1AD`/`0x1AE`, set `0x1AC[63] = 1`, measure live `0x198` & `APERF`/`MPERF` in UEFI and sustained load in Windows. | Distinguishes MSR write acceptance from actual PCU enforcement. | **Done** (`V4T-000..001`, `V4T-006`, Windows `5/6/16`-core runs): `0x1AC[63]` self-clears (~1.1 ms in `V4T-006`, `SMI_TRANSITION=0`); live ratio stays capped at **31× (3100 MHz)** in both UEFI and Windows. |
| **4. Rev-0 Microcode Test** | `M_BIOS` (`X99UD4P-F23f-FullLab.bin`, `B_BIOS` stock F23c) | Boot `0x406F1` with `0x0B000041` relocated out of FIT/PEI into DXE (`ucode_mode=0` through `PpmInitialize` and `ReadyToBoot`), pulse `0x1AC[63]`, query `0x150` OC Mailbox and `0x61E`, measure `0x198`/`APERF:MPERF`, then restore `0x0B000041` via `[L]` before OS boot. | Tests whether removing Broadwell-EP microcode alters `31×` clamping, `0x1AC[63]` clearing, `0x61E`, or `0x150` OC caps. | **Done (Negative)** (`UD4PLAB-000.TXT`, `UD4PLAB-001.TXT`): `MSR 0x08B=0` still clamps `0x1AD/0x1AE=36×` at **`31.000×`** (`0x1AC[63]` clears <50 ms, `0x61E` `#GP`, `0x150` caps unchanged `0x224`/`0x21C`). |
| **5. RDIMM C6/C7 + AutoCstate** | `M_BIOS` (`X99UD4P-F23f-FullLab.bin`, `0x0B000041`) | Enable Setup C3 + C6/C7 (preserved on 8× RDIMMs by `PlatformCpuPolicy` patch) + `F9` `Pkg C-Limit = C0/C1` (BDF8-safe) + `AutoCstate = ON`; run `Measure-Ud4p.ps1` `1,2,3,4,5,6,16` cores + ThrottleStop logging. | Verifies whether deep core C6 on 8× RDIMMs recovers factory `32×–36×` light-load bins safely. | **Done (PASS)** (`windows-20261226-200811`): `% C2 Time` jumped `0% -> 93.5%`, bursts hit **`35.53× @ 1.1681 V`** (`1C` avg `3,273` / peak `3,368.5 MHz`), `28×` uncore active. |
| **6. Pre-DRAM PEI `0x61E` Capture** | `M_BIOS`/`B_BIOS` (`F23FPEI.BIN`, `PeiCore` `0x40->0x50`) | Run read-only `V4PeiProbe` at `APRIORI #12` (Pre-DRAM, Pre-`RST_CPL1`, Rev `0`) + Stage 1 Post-DRAM; also test 1:1 BCLK (`102.50 MHz`) and M.I.T. `Manual` (`Shift + M`). | Determines whether `MSR 0x61E` and `0x194` are fused off before `RST_CPL1` so any `5:4` PEI ramp avoids `#GP` faults. | **Done** (`UD4PLAB-002.TXT`): `PEI_HOB found=1 valid=1`, `BIOS_RESET_CPL=0`, **`MSR 0x61E = #GP` & `0x194 = 0` even pre-`RST_CPL1` at Rev `0`**; `102.50 MHz` 1:1 BCLK verified clean (`2,665 MHz` `~MHz`, 0 WHEA/NVMe errors). |
| **7. One-Shot Safe PCH `5:4` Strap** | `M_BIOS`/`B_BIOS` (`F23FSTRP.BIN`, F9 `[K]` one-shot CMOS `0x64..0x6F`, `Setup[0x42]=Auto`, no-`0x61E`) | Trigger `SetBootClockSettings(125 MHz, 5:4)` once from `F9` Lab Menu (`[K]`→`[Y]`) with lower-bank CMOS `0x6A/0x6B` disarmed *before* `H_GS = 0x60000001` (skipping `#GP` `0x61E`), `WdtPpi->AllowKnownReset()` on Boot #1, and `PM1_TMR` Stage 0/1 BCLK capture + 45 s `WdtPpi->ReloadAndStart(45)` safety net on Boot #2. | Empirically tests whether X99 PCH `5:4` (`125 MHz` BCLK / `100 MHz` PCH-DMI) trains on E5-2697A v4 without CPU `MSR 0x61E`, with zero reset-loop/brick risk. | **Built & QEMU-Verified (6/6 PASS)** (`F23FSTRP.BIN`, SHA-256 `4c12fca3...`); ready for physical run (`UD4PLAB-003.TXT`). |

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
- **Changed result** — Record selector timing, delivered ratio and mailbox acceptance separately. If any differs, first repeat the comparison on the original firmware under the same conditions. A change in timing or acceptance alone does not establish a clock gain.
- **Unchanged result** — If the 31× ceiling, selector clearing and mailbox behavior persist, removing the patch did not produce an uplift under the tested conditions. This comparison cannot identify PCU ROM, fuses, firmware policy or another common cause.

## Safety Rules

- Keep `B_BIOS` on verified stock **F23c** before any `M_BIOS` flash.
- All experimental UEFI apps must `#GP`-guard every `RDMSR`/`WRMSR` and default to read-only inspection unless explicitly invoked.
- Keep raw captures (`V4P-*.TXT`, `CLOCK-*.TXT`, SPI dumps) untracked per [`.gitignore`](../../.gitignore).
