# Dell Precision T7810 Research Branch (`research/dell-t7810`)

Device-specific firmware research and shared C612 tooling scoped to the **Dell Precision T7810** dual-socket workstation (Intel C612 / Grantley / BIOS **A34**).

## Scope

- [`build/t7810-phase0/`](build/t7810-phase0/Phase0-T7810.md) — T7810 A34 static firmware audit, IFR/control deltas, firmware volumes, module map, physical PCIe slots, and dual-socket EC telemetry inventory.
- [`build/c612-p1v1/`](build/c612-p1v1/README.md) — Shared read-only C612 probe (`--board t7810`).
- [`build/c612-p2v1/`](build/c612-p2v1/README.md) & [`build/c612-p2v2/`](build/c612-p2v2/README.md) — Shared write-locked ConfigLib and board-scoped diagnostics (`--board t7810`).
- [`build/c612-p3v1/`](build/c612-p3v1/README.md) & [`build/c612-p3v2/`](build/c612-p3v2/README.md) — Shared write-locked GOP GUI and diagnostics (`--board t7810`).
- [`build/c612-p4v1/`](build/c612-p4v1/README.md) & [`build/c612-p4v2/`](build/c612-p4v2/README.md) — Shared write-locked DXE/NVMe driver and flight recorder (`--board t7810`).
- [`build/c612-p5v1/`](build/c612-p5v1/T7810-NoTBU-Verification.md) — Shared offline Stage 5A NoTBU packer and verification (`--board t7810`).

See [`handoff.md`](handoff.md) and [`AGENTS.md`](AGENTS.md) for current checkpoints, safety gates, and hardware bring-up prerequisites.

## Related Branches

- `main` — Full repository baseline.
- `research/dell-t5810` — Dell Precision T5810 A34 research & packages.
- `research/gigabyte-x99-ud4p` — Gigabyte GA-X99-UD4P F23c/F23f research.
- `research/haswell-broadwell-cpu` — Non-device-specific Haswell-EP v3 & Broadwell-EP v4 CPU research (turbo unlock, TBU/microcode, BCLK straps, MSRs).
- `research/x99-c612-firmware-components` — Cross-board Option ROM & EFI driver update review.
