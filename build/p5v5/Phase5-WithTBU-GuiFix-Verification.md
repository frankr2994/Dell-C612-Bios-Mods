# T5810 A34 Stage 5C WithTBU (GUI Fix) verification

**Offline-verified / pending physical T5810 bench testing. No physical validation, flashing or release upload.**
The native GUI (`build/p3v3/T5810Gui-Active.efi`) enables NVRAM and exposes
interactive locked-v3 `TbuV3Enabled` control directly in Setup. The frozen
native driver (`build/p4v4/T5810ModInitDxe-WithTBU.efi`) enables NVRAM,
hardware apply, F2, and configurable v3 TBU. Both use production profile zero.
[DXE OVMF coverage](../p4v4/README.md) and [GUI OVMF coverage](../p3v3/README.md)
are separate from ROM verification.

## Reproducible outputs

| File in ignored out/ | Bytes | SHA-256 |
|---|---:|---|
| T5810-A34-Mod-Stage5C-WithTBU-8M-BiosRegion.bin | 8,388,608 | `214a64e3dc29bd9b7b60bb4a27a1d174c553044de391a17f58a1539a877455a8` |
| T5810-A34-Mod-Stage5C-WithTBU-16M.bin | 16,777,216 | `dc6d1a578e6e8ee4fd0c7239d2e41c7a702cacdc3df3bd363fea18d5befce3d6` |

The full verifier passed all three corruption groups. Assembly compares
two fresh builds. An isolated factory-only rebuild with no owner dump
reproduced the 8 MiB file using A34 `4e02357c886f2b9d7541d071f99af2eef4ef096d96fe146dec280f884089a814`, two pinned EFI files
and BaseTools. An independent merge retained SPI 000000..8AFFFF,
including descriptor, ME, GbE, board data and NVRAM. The synthetic owner
test passed and refused overwrite. No private prefix bytes are sourced
for the factory output. Only the private output includes owner data.

## Early load and recovery

The 26-slot FIT has C_V set, checksum byte C1h and sum zero. Slots
1..4 match the contiguous records below. Slot 5 is erased. Slots 6..25,
the pointer, MPDT, startup ACM and PEI are byte-identical. Each update
has a zero dword sum. The 306F2 update is absent from both early paths.
Its complete 34,816 bytes are in the Dell freeform FFS `5810C306-C612-4A34-B404-202612190004`,
one RAW section with SHA-256 `aa6edbc04fd826073796e7430ccf460203f07652c003068ea381f97b7df4eece`. Original and extracted
bytes match. The other four patches match the original bytes exactly.

| CPUID | New BIOS offset | Revision |
|---|---|---|
|306F1|150090|14|
|306F0|158890|FFFF0017|
|406F1|15F490|0B000038|
|406F0|166C90|14|

## Verified caveats

- **Unlocked Haswell-EP v3 (0x306F2):** Unlocked v3 CPUs share CPUID 0x306F2,
  so early microcode removal in WithTBU affects them before DXE while the driver
  skips unlocked v3 SKUs (only locked v3 runs TBU/late-load). Recommend
  **Stage 5C-NoTBU** (`build/p5v3/`) for unlocked v3 CPUs; a future follow-up
  can late-load stock 0x306F2 on unlocked v3 CPUs if needed.
- **GUI TBU flag behavior (RESOLVED in `build/p3v3/`):** `T5810Gui-Active.efi`
  now exposes `TbuV3Enabled` as an editable control on locked Haswell-EP v3
  (hidden/disabled on v4 and unlocked CPUs), preserves it across `F9` profile
  edits/saves/loads and `F10` commits (v0201 240-byte CRC32 layout), displays
  live `MSR 0x8B` / TBU status, and warns when `TbuV3Enabled == 1` while C3/C6
  reporting is enabled. The offline `tbu_profile.py` workaround is no longer required.

OFF and Safe Mode are late recovery paths on eligible locked v3 CPUs.
There is no physical evidence of an unlock, early boot, AP recovery on S3,
or actual frequencies. See the [audit](../p4v4/tbu-static-notes.md) and
[hardware hold](HARDWARE-BRINGUP.md).

## Parser and placement checks

UEFIExtract NE A76 and UEFIReplace 0.28 no-op diagnostics match stock
after separating the changed FIT listing. The existing pad warning
and startup ACM notice remain. The extra factory FV is at BIOS +090000.
The Main DXE compressed file and its full decoded contents match stock.

| Image | FVs | Pads | Microcodes | New warnings | Main shift | Dell free B | Parent free B |
|---|---:|---:|---:|---:|---:|---:|---:|
| Stage 5C factory region | 13/13 | 8/8 | 5/5 | 0 | +0x13F78 | 1,574,048 | 1,278,848 |
| Stage 5C private merge | 12/12 | 8/8 | 5/5 | 0 | +0x13F78 | 1,574,048 | 1,278,848 |

Main originally starts at BIOS +0x2445F0. No direct old-start literals
were found in the images, decoded volumes, FIT or 3,429 hash-checked
parent exports. Coverage includes 425 nested PE32 sections and 74
PEI executables. Computed references and real dispatch order remain untested.

## Extracted FFS in BDB6C5ED

| Stage | UI | FFS GUID | PE32 SHA-256 |
|---|---|---|---|
| 5C | T5810ModInitDxe | 5810D4E0-C612-4A34-B401-202612190001 | `d119b42e274df85fa1af80cf8a3741b055b6f050d53fc5e1388fea5d2ad82838` |
| 5C | T5810Gui | 5810D303-C612-4A34-8B2E-202612190003 | `eadb5127f0c045348ac0e4ed488fd0ef13b0a099c9113f5e9f4fecd1a0b00469` |

The type 07 driver has the extended 90-byte DXE DEPEX for variable, MP, CPU and SMBIOS services
`02 e2 68 56 1e 81 84 d4 11 bc f1 00 80 c7 3c 88 81 02 18 f8 41 64 62 63 44 4e b5 70 7d ba 31 dd 24 53 02 05 a6 dd 3f 6e a7 46 4f ad 29 12 f4 53 1b 3d 08 02 b1 cc ba 26 42 6f d4 11 bc e7 00 80 c7 3c 88 81 02 f6 3f 58 03 36 cb 40 49 94 7e b9 b3 9f 4a fa f7 03 03 03 03 08`, PE32 and UTF-16LE UI. The GUI has type 09,
PE32 and UI only. FFS checksums, erase state and alignment pass.
The driver contains the MP and RAW file GUIDs and the IA32 replay
signature with two mailbox checks and a bounded 1,000-iteration poll.

## Volume CRC32 cross-check

Addresses use SPI coordinates even for the factory region. Lengths are hex.

| Stage | File | FV | Bytes | Stock | Candidate |
|---|---|---|---:|---:|---:|
| 5C | 8 MiB | 00800000 | 00040000 | 71035F92 | 71035F92 |
| 5C | 8 MiB | 00840000 | 00040000 | E57BEEB3 | E57BEEB3 |
| 5C | 8 MiB | 00880000 | 00010000 | 9A3E93A0 | 9A3E93A0 |
| 5C | 8 MiB | 00890000 | 00020000 | 028C7CA4 | 028C7CA4 |
| 5C | 8 MiB | 008B0000 | 00040000 | 9D83859D | 9D83859D |
| 5C | 8 MiB | 008F0000 | 00060000 | 0F870097 | 0F870097 |
| 5C | 8 MiB | 00950000 | 0045E000 | 688D8AC9 | FE80B5F0 |
| 5C | 8 MiB | Dell DXE | 0045E000 | 119DB0F6 | 6787188B |
| 5C | 8 MiB | Main DXE | 00996000 | 1A331A48 | 1A331A48 |
| 5C | 8 MiB | 00DAE000 | 00010000 | 8B50B303 | DA02652E |
| 5C | 8 MiB | 00DBE000 | 00021000 | C5CB0385 | C5CB0385 |
| 5C | 8 MiB | 00DDF000 | 00021000 | 9353A177 | 9353A177 |
| 5C | 8 MiB | 00E00000 | 00200000 | C92C721A | C92C721A |
| 5C | 16 MiB | 00800000 | 00040000 | D8C28898 | D8C28898 |
| 5C | 16 MiB | 00840000 | 00040000 | C74A78BB | C74A78BB |
| 5C | 16 MiB | 00880000 | 00010000 | 9A3E93A0 | 9A3E93A0 |
| 5C | 16 MiB | 008B0000 | 00040000 | 9D83859D | 9D83859D |
| 5C | 16 MiB | 008F0000 | 00060000 | 0F870097 | 0F870097 |
| 5C | 16 MiB | 00950000 | 0045E000 | 688D8AC9 | FE80B5F0 |
| 5C | 16 MiB | Dell DXE | 0045E000 | 119DB0F6 | 6787188B |
| 5C | 16 MiB | Main DXE | 00996000 | 1A331A48 | 1A331A48 |
| 5C | 16 MiB | 00DAE000 | 00010000 | 8B50B303 | DA02652E |
| 5C | 16 MiB | 00DBE000 | 00021000 | C5CB0385 | C5CB0385 |
| 5C | 16 MiB | 00DDF000 | 00021000 | 9353A177 | 9353A177 |
| 5C | 16 MiB | 00E00000 | 00200000 | C92C721A | C92C721A |
