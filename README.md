# Gigabyte GA-X99-UD4P Research Branch (`research/gigabyte-x99-ud4p`)

Device-specific firmware research and UEFI tooling scoped to the **Gigabyte GA-X99-UD4P** (rev. 1.0, Intel X99 / Wellsburg / BIOS **F23c** & **F23f**).

## Normal BIOS menu expansion

The [native Setup plan](docs/f23f/native-setup.md) extends the owner-confirmed **Peripherals** menu with ReBAR and GPU BAR sizing, MMIO windows, v3 turbo unlock eligibility, v4 settings and recovery. These are planned additions. The [firmware trace](docs/f23f/resource-trace.md) identifies existing controls, missing driver support and test requirements. The [78-question map](docs/f23f/setup-map.csv) compares the form definitions, U2r2 defaults and working FullLab settings.

## F23f and dual U.2 storage

If POST stops at the Gigabyte splash screen with both U.2 drives installed, check **Storage Boot Option Control = UEFI Only**, **Other PCI Device ROM Priority = UEFI Only** and **PCIE_3 = x4x4**. The successful boot retained CSM and the Legacy Only display setting.

- [December 26 recovery and working NVRAM settings](docs/f23f/dual-u2-boot.md) cover the failure, the captured values, the image defaults and the next hardware check.
- [F23f FullLab-U2r2 build and verification](build/c612-p1v10/README.md) applies the storage fix in both Setup questions and both copies of the embedded standard defaults. The original FullLab booted after a manual correction. U2r2 supersedes U2 and has only been tested offline.
- [Read the two setup variables on Windows](probes/Read-Ud4pSetup.py) and [compare the boot settings](build/c612-p1v10/README.md#check-a-live-boot). Keep captures and firmware files private.

## Scope

- [`docs/f23c/board-baseline.md`](docs/f23c/board-baseline.md) — Hardware & firmware baseline (F23c vs. F23f deltas, `Setup` `0x4EC` / `ProcMitAttrib` stores, verified clock behavior, and DualBIOS recovery notes).
- [`docs/f23c/F23c-Firmware-Research.md`](docs/f23c/F23c-Firmware-Research.md) — GA-X99-UD4P F23c firmware research (M.I.T. clock controls, ICC DMI/PEG divider, `IccPlatform`, `GenericComponentPei`, and boot staging traces).
- [`docs/f23c/`](docs/f23c/) — F23c AMIBCP setup report, PLDM readable export, AMISCE visibility dump, and PCIe bifurcation snippet (`PCIE_3-x4x4.txt`).
- [`probes/`](probes/) — Source for GA-X99-UD4P diagnostic probes (`BclkProbe.c`, `ClockProbe.c`, `GearProbe.c`, `StrapTest.c`, `IccForm.c`, `IccHandoff.h`, `PcieBifurcate.c`, `BuildClockCatalog.mjs`, `Read-SMBIOS.py`).
- [`build/c612-p1v2/`](build/c612-p1v2/README.md) — Read-only `V4TurboProbe` UEFI collector (`--board ud4p`) covering F23c Setup/HOB handoff, active-core turbo ratios, and BCLK/strap observations.
- Keep all local BIOS dumps (`BiosFiles/`), private `V4P-*.TXT` / raw captures, and compiled `.efi`/`.lib` outputs untracked per [`.gitignore`](.gitignore).

## Related Branches

- `experiment/broadwell-v4-tbu` — CPU experiments. Use this Gigabyte branch for subsequent F23f dual U.2 builds.
- `main` — Full repository baseline.
- `research/haswell-broadwell-cpu` — Non-device-specific Haswell-EP v3 & Broadwell-EP v4 CPU research (turbo ratios, TBU/microcode, BCLK straps, DMI/PEG ratio lock, Intel datasheets).
- `research/x99-c612-firmware-components` — Cross-board Option ROM & EFI driver update review (including F23c vs. F23f mod component diff).
- `research/dell-t5810` — Dell Precision T5810 A34 research & packages.
- `research/dell-t7810` — Dell Precision T7810 A34 research & packages.
