# X99 & C612 Firmware Components Research Branch (`research/x99-c612-firmware-components`)

Cross-board Option ROM, EFI driver, microcode, ME, and Secure Boot update review across Intel X99 and C612 platforms (Gigabyte GA-X99-UD4P F23c/F23f, Dell Precision T5810 A34, and Dell Precision T7810 A34).

## Scope

- [`docs/firmware/component-update-playbook.md`](docs/firmware/component-update-playbook.md) — Practical verification checklist for AMI Aptio V Option ROM, UEFI driver, compression/FV budget, and Secure Boot `dbx` updates.
- [`docs/firmware/x99-c612-update-review.md`](docs/firmware/x99-c612-update-review.md) — Static review of Intel RST/RSTe, Intel PRO/1000 & Gigabit EFI/PXE, EDK2 drivers, Secure Boot dbx, and microcode/ME candidates.
- [`docs/firmware/x99-c612-update-list.csv`](docs/firmware/x99-c612-update-list.csv) — 58-entry candidate update list.
- [`docs/firmware/x99-c612-version-evidence.csv`](docs/firmware/x99-c612-version-evidence.csv) — 54-row payload digest, size, and version evidence table.
- [`docs/firmware/x99-c612-ffs.csv`](docs/firmware/x99-c612-ffs.csv) — Per-file FFS inventory across compared images.

## Related Branches

- `main` — Full repository baseline.
- `research/haswell-broadwell-cpu` — Non-device-specific Haswell-EP v3 & Broadwell-EP v4 CPU research.
- `research/dell-t5810` — Dell Precision T5810 A34 research & packages.
- `research/dell-t7810` — Dell Precision T7810 A34 research & packages.
- `research/gigabyte-x99-ud4p` — Gigabyte GA-X99-UD4P F23c/F23f research.
