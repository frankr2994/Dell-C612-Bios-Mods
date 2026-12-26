# V4DeepSweep 1.0 (`build/c612-p1v8`)

Standalone x64 UEFI deep-reconnaissance, 3-mailbox, SMBus, and PEI-HOB analysis application for Broadwell-EP / Grantley platforms — primary target Gigabyte GA-X99-UD4P F23c (`0x406F1`, both stock microcode `0x0B00002E` and rev-0 `0x00000000`), and also read-only compatible with Haswell-EP (`0x306F2` positive control E5-1680 v3), Broadwell-EP A0 (`0x406F0`), and Dell Precision T5810/T7810 C612.

## What It Captures

### Phase A — Automatic Read-Only Baseline (Zero Writes, Runs Immediately)
1. **Complete 46-MSR `#GP`-guarded BSP sweep:** `0x017, 0x035, 0x03A, 0x08B, 0x0CE, 0x0E2, 0x13A, 0x150, 0x194, 0x198, 0x199, 0x19A, 0x19C, 0x1A0, 0x1A2, 0x1AA, 0x1AC..0x1AF, 0x1B0, 0x1B1, 0x1FC, 0x300, 0x601, 0x603, 0x606, 0x610, 0x614, 0x615, 0x618, 0x61E, 0x620, 0x636, 0x638, 0x648..0x64C, 0x690, 0x770..0x777`.
2. **Full Uncore PCU / VCU / UBOX / PCH PCI dump** (via `EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL`, zero port `OUT`):
   - `1E.0`, `1E.1` (incl. `0x8C`/`0x90` B2P & `0x94` `BIOS_RESET_CPL`), `1E.2`, `1E.3` (`CAPID0..CAPID6`, `0xA0`, `0xB0`, `0xB4`), `1E.4`, **`1F.0` (`VCU` full `0x00..0x7C` if present)**, `10.7` (`UBOX` scratchpads `0x40..0x7C`, incl. `0x68` SEC `0x61E` bits), PCH `00:1F.0` (`LPC`), and `00:16.0` (`MEI`).
3. **PEI-to-DXE HOB Decoder:**
   - Decodes the custom **`V4PeiProbe` GUID HOB** (`7A4E9C21-3F8B-4D62-91E4-5C2B8A17D063`) when booted on a `c612-p1v9` PEI-probe image, verifying checksum and printing both `PEI_PRE_DRAM` (Stage 0, Pre-`RST_CPL1`) and `PEI_POST_DRAM` (Stage 1) plus a `PEI_VS_DXE` summary diff (`0x61E`, `0x194`, `BIOS_RESET_CPL`).
   - Also decodes F23c's stock clock HOB (`9EBF6CC1-...`), including `HOB[0x0730]` (`+0x63EC` OC domain bitmask) and `HOB[0x222C + 0x19D]` (RDIMM flag).
4. **SMBus Clock IC & VRM Recon** (via `EFI_SMBUS_HC_PROTOCOL`):
   - BlockReads `0x69..0x6F`, full `0x00..0x1F` byte dumps of `0x6A` (`9DB633`) and `0x6D` (`IDT 6V49322NLG` candidate), plus read-only scan of `0x08..0x4F` & `0x58..0x77` with PMBus `0x99`/`0x9A` (`MFR_ID`/`MFR_MODEL`) queries on any VRM responders.
5. **PCH PM-Timer BCLK & APERF/MPERF Clock Window** (3 × 75 ms windows).

### Phase B — Read-Only 3-Mailbox Queries (Confirm with Uppercase `TEST` or `--mailboxes`)
1. **`MSR 0x150` OC Mailbox (35 queries, assembly-allowlisted read opcodes ONLY):**
   - `0x01` domains `0..7`, `0x02`, `0x10` domains `0..5`, `0x12`, `0x14`, `0x18`, `0x1A`, `0x1C` cores `0..15`.
2. **Grantley B2P Mailbox (`1E.1` `0x8C`/`0x90`, read-only commands):** `B2P 0x05` (`READ_PCU_MISC_CONFIG`) and `B2P 0x87`.
3. **VCU Mailbox (`1F.0` `0x40`/`0x44`, only if `1F.0` present):** `OpenSeq(0x50001)` immediately followed by `CloseSeq(0x03)` (zero PLL trim writes).

### Phase C — Reversible Micro-Tests (UD4P F23c `0x406F1` ONLY; Confirm with Uppercase `FULL` or `--active`)
- **M1:** Sets BSP `0x199 = 0x2400` (`36×`) + `0x1AC[63] = 1`, polls `0x1AC`/`0x198`/`0x690` for 500 ms, restores original `0x1AC` & `0x199`.
- **M2:** If `0x1AE` row 16 is `31×` and `0x1AC == 0`, toggles row 16 `31× → 30×` without vs. with `0x1AC[63] = 1`, then restores original `0x1AE` + `0x1AC`.
- **M3:** For Ring (Domain 2) / IA Core (Domain 0), if `Cmd 0x01` reports `VoltOverride` or `VoltOffset` supported, tests `-10/1024 V` (~`-9.77 mV`) via `Cmd 0x11`, checks `Cmd 0x10` readback, and immediately restores original V/F word.

## Safety & Audit Guarantees

- **Assembly-enforced allowlists ([Guard.nasm](DeepSweepPkg/Guard.nasm)):** `MailboxReadCmdSafe` permits only `MSR 0x150` read opcodes `{0x01, 0x02, 0x10, 0x12, 0x14, 0x18, 0x1A, 0x1C}` with `EAX=0`. `MicroTestWriteSafe` permits only `{0x199, 0x1AC, 0x1AE}` or `MSR 0x150` with `Cmd == 0x11` & `BIT63 == 1`.
- **Capstone build audit ([compile.py](compile.py)):** Verifies x64 EFI application, **0 `OUT` instructions**, **1 `RDMSR`**, and **2 exact allowlisted `WRMSR` sites** (`0` in QEMU fixture).
- **Output:** Writes sequential `V4D-000.TXT`..`V4D-999.TXT` on the launching removable writable FAT32 USB drive.

## Bench Procedure

1. Copy [BOOTX64.EFI](bin/ud4p/EFI/BOOT/BOOTX64.EFI) to `\EFI\BOOT\BOOTX64.EFI` on a removable FAT32 USB drive.
2. **Phase 1 (Zero Flash — Stock F23c `0x0B00002E`):** Boot USB, wait for `Read-only baseline captured`, type uppercase `FULL` (or `TEST` for read-only mailboxes only). Save `V4D-###.TXT`.
3. **Phase 2/3 (UEFI-Only on `c612-p1v9` `X99UD4P-F23c-Rev0-PeiProbe.bin` or `c612-p1v7` `X99UD4P-F23c-Rev0.bin`):** Boot strictly to UEFI (never boot Windows/Linux at microcode rev `0` — Erratum **BDX90**), run USB `V4DeepSweep`, type `FULL`, and retain `V4D-###.TXT`.

## Offline Build & QEMU Verification

```powershell
python -B build/c612-p1v8/compile.py
python -B build/c612-p1v8/run.py
```

## Verified Build Hashes

| Artifact | Size | SHA-256 |
|---|---:|---|
| `bin/ud4p/V4DeepSweep.efi` (= `bin/ud4p/EFI/BOOT/BOOTX64.EFI`) | `52,224 B` | `1ae2ad4a3f227d1e45e2f112ecf06be28925c81f39df311369957ae0784c68df` |
| `runs/Fixture.efi` (QEMU no-WRMSR fixture) | `34,816 B` | `23344ad469e9b49b4e02ee83347694310b63cccce846a1da1b8bf799d953589f` |
