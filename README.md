# Gigabyte GA-X99-UD4P Research Branch (`research/gigabyte-x99-ud4p`)

Device-specific firmware research and UEFI tooling scoped to the **Gigabyte GA-X99-UD4P** (rev. 1.0, Intel X99 / Wellsburg / BIOS **F23c** & **F23f**).

## Scope

- [`build/c612-p1v2/`](build/c612-p1v2/README.md) — Read-only `V4TurboProbe` UEFI collector (`--board ud4p`) covering F23c Setup/HOB handoff, active-core turbo ratios, and BCLK/strap observations.
- Keep all local BIOS dumps (`BiosFiles/`), private `V4P-*.TXT` captures, and compiled `.efi` outputs untracked per [`.gitignore`](.gitignore).

## Related Branches

- `main` — Full repository baseline.
- `research/haswell-broadwell-cpu` — Non-device-specific Haswell-EP v3 & Broadwell-EP v4 CPU research (including F23c `GenericComponentPeiEntry` Broadwell ratio writer trace and BCLK strap evidence).
- `research/x99-c612-firmware-components` — Cross-board Option ROM & EFI driver update review (including F23c vs. F23f mod component diff).
- `research/dell-t5810` — Dell Precision T5810 A34 research & packages.
- `research/dell-t7810` — Dell Precision T7810 A34 research & packages.
