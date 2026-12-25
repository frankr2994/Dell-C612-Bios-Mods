# Gigabyte GA-X99-UD4P Research Branch (`research/gigabyte-x99-ud4p`)

Device-specific firmware research and UEFI tooling scoped to the **Gigabyte GA-X99-UD4P** (rev. 1.0, Intel X99 / Wellsburg / BIOS **F23c** & **F23f**).

## Scope

- [`docs/f23c/board-baseline.md`](docs/f23c/board-baseline.md) — Hardware & firmware baseline (F23c vs. F23f deltas, `Setup` `0x4EC` / `ProcMitAttrib` stores, verified clock behavior, and DualBIOS recovery notes).
- [`docs/f23c/F23c-Firmware-Research.md`](docs/f23c/F23c-Firmware-Research.md) — GA-X99-UD4P F23c firmware research (M.I.T. clock controls, ICC DMI/PEG divider, `IccPlatform`, `GenericComponentPei`, and boot staging traces).
- [`docs/f23c/`](docs/f23c/) — F23c AMIBCP setup report, PLDM readable export, AMISCE visibility dump, and PCIe bifurcation snippet (`PCIE_3-x4x4.txt`).
- [`probes/`](probes/) — Source for GA-X99-UD4P diagnostic probes (`BclkProbe.c`, `ClockProbe.c`, `GearProbe.c`, `StrapTest.c`, `IccForm.c`, `IccHandoff.h`, `PcieBifurcate.c`, `BuildClockCatalog.mjs`, `Read-SMBIOS.py`).
- [`build/c612-p1v2/`](build/c612-p1v2/README.md) — Read-only `V4TurboProbe` UEFI collector (`--board ud4p`) covering F23c Setup/HOB handoff, active-core turbo ratios, and BCLK/strap observations.
- Keep all local BIOS dumps (`BiosFiles/`), private `V4P-*.TXT` / raw captures, and compiled `.efi`/`.lib` outputs untracked per [`.gitignore`](.gitignore).

## Related Branches

- `main` — Full repository baseline.
- `research/haswell-broadwell-cpu` — Non-device-specific Haswell-EP v3 & Broadwell-EP v4 CPU research (turbo ratios, TBU/microcode, BCLK straps, DMI/PEG ratio lock, Intel datasheets).
- `research/x99-c612-firmware-components` — Cross-board Option ROM & EFI driver update review (including F23c vs. F23f mod component diff).
- `research/dell-t5810` — Dell Precision T5810 A34 research & packages.
- `research/dell-t7810` — Dell Precision T7810 A34 research & packages.
