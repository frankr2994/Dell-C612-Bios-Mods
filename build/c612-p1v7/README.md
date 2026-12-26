# Step 4 — UD4P F23c Rev-0 Microcode Image Builder (`build/c612-p1v7`)

Builds and verifies a surgical, FIT-compacted copy of stock Gigabyte GA-X99-UD4P **F23c** (`X99UD4P.23c`, SHA-256 `27abdc6ac0e50d6d6ca0e937c0a7ab1efe8d2c53c46532b68f0cb1a5fb955517`) with only the **`0x406F1`** microcode (`0x0B00002E`, `0x7000` bytes at `0x00D321E0`) removed.

The built BIOS binary lives under the gitignored `runs/` directory (`runs/X99UD4P-F23c-Rev0.bin`).

## What Changes (and What Does Not)

Only two tightly fenced regions change in the 16 MiB (`0x1000000`) SPI image:

1. **PEI microcode FFS body (`0x00D321E0..0x00D3F9DF`)** inside `17088572-377F-44EF-8F4E-B09FFF46A070` (`0x00D215C8`, size `0x1E428`, `FFS_ATTRIB_CHECKSUM == 0`):
   - `0x306F2` (`0x00D215E0`, `0x8400`) and `0x306F1` (`0x00D299E0`, `0x8800`) stay untouched.
   - `0x406F1` (`0x00D321E0`, `0x7000`) is removed.
   - `0x406F0` (`0x00D391E0`, `0x6800`) shifts down to `0x00D321E0..0x00D389DF`.
   - Freed tail `0x00D389E0..0x00D3F9DF` (`0x7000` bytes) is filled with `0xFF`.
   - Trailing `MPDT` metadata (`0x00D3F9E0..0x00D3F9EF`) stays intact at its original offset.
2. **FIT header and slot 4 (`0x00BF000E..0x00BF000F`, `0x00BF0040..0x00BF004F`)**:
   - FIT slot `[3]` (`0xFFD321E0`) now points directly to the shifted `0x406F0` microcode header.
   - FIT slot `[4]` (old `0xFFD391E0`) is retired to `16 × 0xFF` (Type `0x7F`, matching slots `[5..20]`).
   - FIT header sets `C_V = 1` (`0x80`) and updates the checksum byte so `sum(FIT) & 0xFF == 0x00`.

Every other byte — Flash Descriptor, ME, GbE, DXE FV, FFS headers, Startup AP data padding (`0x00D3F9F0`), **Startup AP data (`0x00FFD000`)**, Volume Top File (`0x00FFDBB8`), and FIT Startup ACM / Policy entries (`[21..25]`) — remains byte-identical to stock F23c.

## Pre-Flash Safety Checklist

1. Return BIOS Setup C6/C7 from `Enabled` (`c6_AC=2`) to `Auto` (`0`).
2. Confirm **`B_BIOS`** holds verified stock F23c and back up current `M_BIOS` before flashing.
3. Flash **`M_BIOS` only** (`runs/X99UD4P-F23c-Rev0.bin`).
4. **Boot strictly to UEFI** (do **not** boot Windows at rev 0 due to **BDX90** LLC erratum risk and OS microcode loading).
5. Run [V4TurboProbe 1.2](../c612-p1v2/README.md), [V4MailboxProbe 1.0](../c612-p1v6/README.md), and [V4TurboTest 1.4](../c612-p1v5/README.md) on the `32×` profile and verify `MSR 0x08B == 0` in the logs.

## Build & Verify Offline

```powershell
python -B build/c612-p1v7/build_rev0_f23c.py
```
