# Offline A34 Stage 5C-WithTBU (GUI Fix) BIOS Region & Private SPI Builder

**Offline-verified / pending physical T5810 bench testing. No flashing or
GitHub Release publication is authorized.**
Repacks Stage 5C-WithTBU pairing the updated interactive-TBU GUI
[`build/p3v3/T5810Gui-Active.efi`](../p3v3/README.md) with frozen
[`build/p4v4/T5810ModInitDxe-WithTBU.efi`](../p4v4/README.md) and relocated
stock `0x306F2` microcode (`5810C306-C612-4A34-B404-202612190004`).
See [Phase5-WithTBU-GuiFix-Verification.md](Phase5-WithTBU-GuiFix-Verification.md)
and [HARDWARE-BRINGUP.md](HARDWARE-BRINGUP.md). Keep `out/` and `work/`
private.

## Reproduce

Build [`build/p3v3/`](../p3v3/README.md) and ensure frozen
[`build/p4v4/T5810ModInitDxe-WithTBU.efi`](../p4v4/README.md) is present,
then run from the repository root (stop on any nonzero exit):

```powershell
python build/p5v5/assemble.py --regions-only
python build/p5v5/verify.py --regions-only
python build/p5v5/assemble.py
python build/p5v5/verify.py
```

- `build/p5v5/out/T5810-A34-Mod-Stage5C-WithTBU-8M-BiosRegion.bin` (`8,388,608` B):
  SHA-256 `214a64e3dc29bd9b7b60bb4a27a1d174c553044de391a17f58a1539a877455a8`
- `build/p5v5/out/T5810-A34-Mod-Stage5C-WithTBU-16M.bin` (`16,777,216` B):
  SHA-256 `dc6d1a578e6e8ee4fd0c7239d2e41c7a702cacdc3df3bd363fea18d5befce3d6`

## Local owner merge

With a verified stock A34 16 MiB SPI backup (`owner-backup.bin`):

```powershell
python build/p5v5/assemble.py --stage 5c --merge-dump .\owner-backup.bin --region .\T5810-A34-Mod-Stage5C-WithTBU-8M-BiosRegion.bin
```

Bytes `0x000000..0x8AFFFF` (descriptor, ME `9.1.45.3000`, GbE/MAC, Service
Tag, OA3/MSDM, DVAR, both NVAR banks) always come from the owner backup.

## Caveat status

- **GUI TBU flag behavior — RESOLVED:** `build/p3v3/T5810Gui-Active.efi`
  now natively toggles and preserves `TbuV3Enabled` on locked Haswell-EP v3
  across `F9` profile edits/saves/loads and `F10` commits, with live
  `MSR 0x8B` readout and C3/C6 stability warnings. The offline
  `tbu_profile.py` workaround is no longer needed.
- **Unlocked Haswell-EP v3 (`0x306F2`) CPUs (retained):** Early `0x306F2`
  removal affects all `0x306F2` CPUs while the DXE driver skips unlocked v3
  SKUs. Recommend **Stage 5C-NoTBU** (`build/p5v3/`) for unlocked v3 CPUs
  (future follow-up: late-load `0x306F2` on unlocked v3).

## Stop

Physical flashing remains blocked until all checks in
[HARDWARE-BRINGUP.md](HARDWARE-BRINGUP.md) are completed and explicitly
authorized.
