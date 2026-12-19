# Offline A34 Stage 5C-WithTBU BIOS Region & Private SPI Builder

**Offline-verified / pending physical T5810 bench testing. No flashing or
GitHub Release publication is authorized.**
See [Phase5-WithTBU-Verification.md](Phase5-WithTBU-Verification.md) for
the full ROM verification report and [HARDWARE-BRINGUP.md](HARDWARE-BRINGUP.md)
for the physical bench-test prerequisites. Keep `out/` and `work/` private.
A 16 MiB file contains owner board data; an 8 MiB file includes the
factory variable template and must never overwrite SPI `0x000000..0x8AFFFF`.

## Reproduce

Build the frozen [active GUI](../p3v2/README.md) and the
[WithTBU driver](../p4v4/README.md) first, using the BaseTools and
UEFITool versions listed in [AGENTS.md](../../AGENTS.md). Stop on any
nonzero exit.

```powershell
python build/p5v4/assemble.py --regions-only
python build/p5v4/verify.py --regions-only
python build/p5v4/assemble.py
python build/p5v4/verify.py
```

- `--regions-only` uses only the clean factory A34 payload and the two
  pinned EFI inputs (`T5810ModInitDxe-WithTBU.efi` and `T5810Gui-Active.efi`)
  with zero access to any private SPI dump.
- The full assembly compares two fresh builds before publishing to
  gitignored `out/`. The full verifier runs `test_verify.py` (3 corruption
  regression groups) and `privacy.py` (clean-room factory reproduction and
  synthetic owner-merge protection), then regenerates
  [Phase5-WithTBU-Verification.md](Phase5-WithTBU-Verification.md).

## What changes vs. stock A34

1. **Microcode FV (`0x150090` BIOS) & 26-entry FIT (`0x5AE100` BIOS):**
   Removes Haswell-EP `0x306F2` (`0x8800` bytes) from the early Microcode
   FV, compacts the 4 surviving microcodes contiguously (`306F1`, `306F0`,
   Broadwell-EP `406F1`, `406F0`) so SEC and `CpuMpDxe` scanning do not
   stop early, erases the trailing `0x8800`-byte gap to `0xFF`, preserves
   the MPDT trailer and Startup ACM (`FFDE0000`), updates FIT slots 1..4,
   erases slot 5, sets header `C_V` (`0x80`), and writes FIT checksum `0xC1`.
2. **Dell DXE FV (`BDB6C5ED`):** Appends `T5810ModInitDxe` (type `0x07`,
   90-byte DEPEX), `T5810Gui` (type `0x09`), and relocated stock `0x306F2`
   freeform FFS `5810C306-C612-4A34-B404-202612190004` (type `0x02`, single
   `RAW` section, `34,816` bytes, SHA-256
   `aa6edbc04fd826073796e7430ccf460203f07652c003068ea381f97b7df4eece`).
   Main DXE FV (`5C60F367`) bytes and all 8 stock padding files are
   unchanged (Main container shifts by `+0x136F0`).

## Local owner merge

With a verified stock A34 16 MiB SPI backup (`owner-backup.bin`), only
Python, `assemble.py`, `spec.py`, the backup, and the 8 MiB region are
required:

```powershell
python build/p5v4/assemble.py --stage 5c --merge-dump .\owner-backup.bin --region .\T5810-A34-Mod-Stage5C-WithTBU-8M-BiosRegion.bin
```

Bytes `0x000000..0x8AFFFF` (descriptor, ME `9.1.45.3000`, GbE/MAC, Service
Tag, OA3/MSDM, DVAR, both NVAR banks) always come from the owner backup.
Output is written exclusively (`xb`) to `out/private-owner-5c-16M.bin`
with readback verification.

## Verified caveats

- **Unlocked Haswell-EP v3 (`0x306F2`) CPUs:** Early `0x306F2` removal
  affects all `0x306F2` CPUs, while `T5810ModInitDxe-WithTBU.efi` skips
  unlocked v3 SKUs. Recommend **Stage 5C-NoTBU** (`build/p5v3/`) for
  unlocked v3 CPUs (future follow-up: late-load `0x306F2` on unlocked v3).
- **GUI TBU flag behavior:** Frozen `build/p3v2/T5810Gui-Active.efi`
  clears `TbuV3Enabled` during profile edits. Use
  `build/p4v4/tbu_profile.py` to toggle the flag on offline v0201
  `T5810ModConfig` payloads until a future `build/p3v3/` GUI update.

## Stop

Physical flashing remains blocked until all checks in
[HARDWARE-BRINGUP.md](HARDWARE-BRINGUP.md) are completed and explicitly
authorized.
