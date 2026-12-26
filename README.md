# Broadwell-EP v4 Turbo Boost Unlock Experiment (`experiment/broadwell-v4-tbu`)

Experimental branch cut from `research/haswell-broadwell-cpu` for investigating **Intel Xeon E5 v4 (Broadwell-EP, `0x406F1`)** turbo ratio overrides (`MSR 0x1AC[63]` / `0x1AD..0x1AF`), rev-0 microcode behavior, and BCLK/strap alternatives.

- **[Master research journal](docs/firmware/broadwell-v4-tbu-research-journal.md)** — chronological record of the UD4P tests, the original 35× discovery, rejected hypotheses, results and [next test](docs/firmware/broadwell-v4-tbu-research-journal.md#next-test).
- **[Experiment plan](docs/firmware/broadwell-v4-tbu-experiment-plan.md)** — research goals, test matrix and proposed follow-up work.
- **UD4P F23c [empirical findings](docs/firmware/broadwell-v4-tbu-ud4p-findings.md)** — UEFI measurements for 30×, 31× and 32×, plus Windows workloads with the 32× profile selected.
- **[F23c ratio writers and idle-state policy](docs/firmware/ud4p-f23c-ratio-and-idle-trace.md)** — PEI, DXE and SMM code paths, Windows frequency counters and the registered DIMM count measured by V4TurboProbe 1.1.
- **[V4TurboProbe 1.2 for UD4P](build/c612-p1v2/README.md)** — read-only USB boot application that compares the indexed ratio fields in the F23c handoff and DXE provider.
- **[V4MailboxProbe 1.0 for UD4P](build/c612-p1v6/README.md)** — `#GP`-guarded read-opcode `MSR 0x150` probe (opcodes `0x01`, `0x10`, `0x1C` only) for stock (`0x0B00002E`) vs. rev-0 baseline comparisons.
- **UD4P selector experiment** — [V4TurboTest 1.5 instructions and source](build/c612-p1v5/README.md) for the E5-2697A v4 on F23c (accepts both stock `0B00002E` and Step 4 rev-0 `00000000` microcode) with the measured 30×, 31× and 32× profiles. Inspection is the default. The optional active mode samples the selector and SMI counter for one second and checks restoration.
- **Step 4 rev-0 image builder** — [UD4P F23c rev-0 builder and verifier](build/c612-p1v7/README.md) for surgical FIT-compacted `0x406F1` microcode removal (`M_BIOS` only, preserving Startup AP data at `0xFFD000` and stock F23c on `B_BIOS`).
- **Deep research article (30 pp.):** [`docs/firmware/Broadwell-EP-Turbo-Unlock-Workarounds.docx`](docs/firmware/Broadwell-EP-Turbo-Unlock-Workarounds.docx) — Broadwell-EP (`06_4F`) turbo and frequency workarounds across 6 control planes (UEFI/NVRAM, pre-`BIOS_RESET_CPL` PEI/B2P & DXE, Wellsburg ME ICC / clockgen BCLK, VRM IMON / PECI, `406F0` ES / OEM silicon, and JTAG/fault-injection surfaces).

## Included Reference & Tooling (from `research/haswell-broadwell-cpu`)

- [`docs/datasheets/`](docs/datasheets/README.md) — Official public Intel datasheets, register manuals, specification updates, and SDM Vol. 4 MSR reference (Haswell-EP E5 v3 `330783`/`330784`, Broadwell-EP E5 v4 `333809`/`333810`/`333811`, C610/X99 PCH `330788`/`330789`, SDM Vol. 4 `335592`).
- [`docs/firmware/haswell-vs-broadwell-msr-cheatsheet.md`](docs/firmware/haswell-vs-broadwell-msr-cheatsheet.md) — Side-by-side Haswell-EP (`06_3F`) vs. Broadwell-EP (`06_4F`) MSR & register quick-reference.
- [`docs/firmware/intel-fit-and-microcode-guide.md`](docs/firmware/intel-fit-and-microcode-guide.md) — Board-agnostic Intel FIT Type 0/1 layout, `C_V=1` checksum math, microcode header validation, and early-FV compaction rules.
- [`docs/firmware/haswell-ep-v3-tbu-reference.md`](docs/firmware/haswell-ep-v3-tbu-reference.md) — Board-agnostic Haswell-EP v3 (`0x306F2`) Turbo Boost Unlock (TBU) technical reference.
- [`reference/tbu-v3/`](reference/tbu-v3/README.md) — Standalone, board-agnostic, compile-time write-locked (`TBU_V3_ALLOW_HW_WRITE == 0`) EDK2 reference implementation for v3 TBU inspection, per-package ratio/undervolt programming, and BSP+AP late microcode loading.
- [`docs/firmware/xeon-v4-turbo-and-cpu-strap-evidence.md`](docs/firmware/xeon-v4-turbo-and-cpu-strap-evidence.md) — Broadwell-EP turbo ratio table (`MSR 0x1AD..0x1AF`, `0x1AC[63]`), `GenericComponentPeiEntry` trace, and 125 MHz+ BCLK / DMI-PEG strap evidence.
- [`docs/firmware/xeon-e5-26xx-v4-bclk-log.txt`](docs/firmware/xeon-e5-26xx-v4-bclk-log.txt) — Compiled Xeon E5-26xx v4 BCLK / DMI / PEG strap test log and summary.
- [`docs/firmware/X99-Xeon-DMI-PEG-Ratio-Lock.pdf`](docs/firmware/X99-Xeon-DMI-PEG-Ratio-Lock.pdf) — Research document on X99 Xeon DMI/PEG ratio lock behavior.
- [`build/p4v4/tbu-static-notes.md`](build/p4v4/tbu-static-notes.md) — Dell A34 Haswell-EP v3 (`0x306F2`) / Broadwell-EP v4 (`0x406F1`) microcode, FIT, and TBU static audit.
- [`build/c612-p1v2/`](build/c612-p1v2/README.md) — Standalone read-only `V4TurboProbe` UEFI collector for multi-board CPU turbo, strap, and MSR sampling (`--board ud4p|t5810|t7810`).

## Related Branches

- `main` — Full repository baseline.
- `research/dell-t5810` — Dell Precision T5810 A34 research & packages.
- `research/dell-t7810` — Dell Precision T7810 A34 research & packages.
- `research/gigabyte-x99-ud4p` — Gigabyte GA-X99-UD4P F23c/F23f research.
- `research/x99-c612-firmware-components` — Cross-board Option ROM & EFI driver update review.
