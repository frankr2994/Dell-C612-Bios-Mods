# T5810 A34 Stage 5C NoTBU verification

**Offline only. No physical validation, flashing or release upload.**
The native GUI enables NVRAM. The native driver enables NVRAM, hardware
apply and F2. Both use production profile zero. [OVMF coverage](../p4v3/README.md)
and [GUI behavior](../p3v2/README.md) are separate from ROM verification.

## Reproducible outputs

| File in ignored out/ | Bytes | SHA-256 |
|---|---:|---|
| T5810-A34-Mod-Stage5B-GuiReadOnly-8M-BiosRegion.bin | 8,388,608 | `a5aed45e5ee81d35228d042c134621a4c862e23d332dc66151de34587470c103` |
| T5810-A34-Mod-Stage5C-NoTBU-8M-BiosRegion.bin | 8,388,608 | `a161a7309492b613b746c27eabc6e31d7dcf6d750e0f643b59a5940609d9ca01` |
| T5810-A34-Mod-Stage5C-NoTBU-16M.bin | 16,777,216 | `cfbf29d47d9dbc165dbcca9e4352e660ba9e604fafa4be4ccd50c09256c95232` |

The builder assembles each region twice and requires exact equality before
promotion. Verification checks independent pins for both regions and both
merges. The 5B merge in memory matches the approved SPI hash `a05ef5e109fb822dedbb1467240e689f05f67c9fd1a5184211a6e1b3031d0bea`.
All three corruption regression groups passed. See [usage and limitations](README.md).

## Privacy and preservation

Only the two 8 MiB files are release candidates. Both derive from clean A34
SHA-256 `4e02357c886f2b9d7541d071f99af2eef4ef096d96fe146dec280f884089a814` plus the pinned EFI payloads and BaseTools.
`privacy.py` reproduced both files byte for byte in an empty temporary
tree containing the builder, spec, clean payload and four EFI inputs.
BaseTools ran from the local toolchain. No owner backup was present in
that tree. Both owner CLI tests preserved a synthetic prefix and refused
to overwrite an existing merged file. The entire factory region
outside BIOS +0x1790A0 through +0x5ADFFF is identical, including the complete
factory first 0xB0000 bytes. Within the change window the verifier checks
the decompressed Dell prefix and erased tail, the two recovered FFS files,
the identical Main container and decoded contents, and erased parent tail.
No byte was sourced from the owner's protected prefix. Common firmware
and erased bytes can of course have equal values in unrelated inputs.

Both reference merges copy SPI 0x000000 through 0x8AFFFF unchanged. Direct
comparison through 0x97909F also covers the descriptor, GbE, ME 9.1.45.3000,
identity, licensing, variable stores and stock microcode area. Equality
from 0xDAE000 through the end covers FIT, startup ACM and PEI. No board
identifiers are exported. Never distribute a 16 MiB merge.

## Independent verification

UEFIExtract NE A76 and UEFIReplace 0.28.0 (absent GUID, no replacement)
returned identical diagnostics to each corresponding baseline. The stock
pad warning and startup ACM notice remain. Exactly seven new tree nodes
are allowed. All headers, lengths, block maps and recomputed A76 CRC32s
pass. Factory A34 has an additional FV at BIOS +0x090000. The board dump
has 10 physical and two nested volumes. All eight pad files match.

| Image | FVs | Pads | Microcodes | New warnings | Main shift | Dell free B | Parent free B |
|---|---:|---:|---:|---:|---:|---:|---:|
| Stage 5B factory region | 13/13 | 8/8 | 5/5 | 0 | +0x8AF0 | 1,638,648 | 1,325,064 |
| Stage 5B private merge | 12/12 | 8/8 | 5/5 | 0 | +0x8AF0 | 1,638,648 | 1,325,064 |
| Stage 5C factory region | 13/13 | 8/8 | 5/5 | 0 | +0xA620 | 1,622,776 | 1,318,104 |
| Stage 5C private merge | 12/12 | 8/8 | 5/5 | 0 | +0xA620 | 1,622,776 | 1,318,104 |

Main originally starts at BIOS +0x2445F0. No direct old-start literals
were found in the images, decoded volumes, FIT or 3,429 hash-checked
parent exports. Coverage includes 425 nested PE32 sections and 74
PEI executables. Computed references and real dispatch order remain untested.

## Extracted FFS in BDB6C5ED

| Stage | UI | FFS GUID | PE32 SHA-256 |
|---|---|---|---|
| 5B | T5810ModInitDxe | 5810D4E0-C612-4A34-B401-202612190001 | `b05436198ec2e5b9bf06be79dc9cf9a80e9d36d81c4ff8295ce46744b6e675f3` |
| 5B | T5810Gui | 5810D303-C612-4A34-8B2E-202612190003 | `ac08079c953a51ef307f573b901fde4a7368e5557757103c8ccee1f0961950b5` |
| 5C | T5810ModInitDxe | 5810D4E0-C612-4A34-B401-202612190001 | `1eb00f6e3ee491cd6d5428013fa49002232eb4c255e9c5b727f285afecc821a1` |
| 5C | T5810Gui | 5810D303-C612-4A34-8B2E-202612190003 | `d9d4ae088b7728f5cf68256b2df4e37b79328d1f9a37c4c80faf88a4f636de2a` |

Both driver files have type 07 and exact 36-byte DXE DEPEX
`02 e2 68 56 1e 81 84 d4 11 bc f1 00 80 c7 3c 88 81 02 18 f8 41 64 62 63 44 4e b5 70 7d ba 31 dd 24 53 03 08`, PE32 and UTF-16LE UI. Both applications have type 09,
PE32 and UI only. FFS checksums, erase state and alignment pass.

## Volume CRC32 cross-check

Addresses use SPI coordinates even for the factory region. Lengths are hex.

| Stage | File | FV | Bytes | Stock | Candidate |
|---|---|---|---:|---:|---:|
| 5B | 8 MiB | 00800000 | 00040000 | 71035F92 | 71035F92 |
| 5B | 8 MiB | 00840000 | 00040000 | E57BEEB3 | E57BEEB3 |
| 5B | 8 MiB | 00880000 | 00010000 | 9A3E93A0 | 9A3E93A0 |
| 5B | 8 MiB | 00890000 | 00020000 | 028C7CA4 | 028C7CA4 |
| 5B | 8 MiB | 008B0000 | 00040000 | 9D83859D | 9D83859D |
| 5B | 8 MiB | 008F0000 | 00060000 | 0F870097 | 0F870097 |
| 5B | 8 MiB | 00950000 | 0045E000 | 688D8AC9 | BF94A7A2 |
| 5B | 8 MiB | Dell DXE | 0045E000 | 119DB0F6 | 9A83D5EE |
| 5B | 8 MiB | Main DXE | 00996000 | 1A331A48 | 1A331A48 |
| 5B | 8 MiB | 00DAE000 | 00010000 | 8B50B303 | 8B50B303 |
| 5B | 8 MiB | 00DBE000 | 00021000 | C5CB0385 | C5CB0385 |
| 5B | 8 MiB | 00DDF000 | 00021000 | 9353A177 | 9353A177 |
| 5B | 8 MiB | 00E00000 | 00200000 | C92C721A | C92C721A |
| 5B | 16 MiB | 00800000 | 00040000 | D8C28898 | D8C28898 |
| 5B | 16 MiB | 00840000 | 00040000 | C74A78BB | C74A78BB |
| 5B | 16 MiB | 00880000 | 00010000 | 9A3E93A0 | 9A3E93A0 |
| 5B | 16 MiB | 008B0000 | 00040000 | 9D83859D | 9D83859D |
| 5B | 16 MiB | 008F0000 | 00060000 | 0F870097 | 0F870097 |
| 5B | 16 MiB | 00950000 | 0045E000 | 688D8AC9 | BF94A7A2 |
| 5B | 16 MiB | Dell DXE | 0045E000 | 119DB0F6 | 9A83D5EE |
| 5B | 16 MiB | Main DXE | 00996000 | 1A331A48 | 1A331A48 |
| 5B | 16 MiB | 00DAE000 | 00010000 | 8B50B303 | 8B50B303 |
| 5B | 16 MiB | 00DBE000 | 00021000 | C5CB0385 | C5CB0385 |
| 5B | 16 MiB | 00DDF000 | 00021000 | 9353A177 | 9353A177 |
| 5B | 16 MiB | 00E00000 | 00200000 | C92C721A | C92C721A |
| 5C | 8 MiB | 00800000 | 00040000 | 71035F92 | 71035F92 |
| 5C | 8 MiB | 00840000 | 00040000 | E57BEEB3 | E57BEEB3 |
| 5C | 8 MiB | 00880000 | 00010000 | 9A3E93A0 | 9A3E93A0 |
| 5C | 8 MiB | 00890000 | 00020000 | 028C7CA4 | 028C7CA4 |
| 5C | 8 MiB | 008B0000 | 00040000 | 9D83859D | 9D83859D |
| 5C | 8 MiB | 008F0000 | 00060000 | 0F870097 | 0F870097 |
| 5C | 8 MiB | 00950000 | 0045E000 | 688D8AC9 | C92132E3 |
| 5C | 8 MiB | Dell DXE | 0045E000 | 119DB0F6 | 760A0403 |
| 5C | 8 MiB | Main DXE | 00996000 | 1A331A48 | 1A331A48 |
| 5C | 8 MiB | 00DAE000 | 00010000 | 8B50B303 | 8B50B303 |
| 5C | 8 MiB | 00DBE000 | 00021000 | C5CB0385 | C5CB0385 |
| 5C | 8 MiB | 00DDF000 | 00021000 | 9353A177 | 9353A177 |
| 5C | 8 MiB | 00E00000 | 00200000 | C92C721A | C92C721A |
| 5C | 16 MiB | 00800000 | 00040000 | D8C28898 | D8C28898 |
| 5C | 16 MiB | 00840000 | 00040000 | C74A78BB | C74A78BB |
| 5C | 16 MiB | 00880000 | 00010000 | 9A3E93A0 | 9A3E93A0 |
| 5C | 16 MiB | 008B0000 | 00040000 | 9D83859D | 9D83859D |
| 5C | 16 MiB | 008F0000 | 00060000 | 0F870097 | 0F870097 |
| 5C | 16 MiB | 00950000 | 0045E000 | 688D8AC9 | C92132E3 |
| 5C | 16 MiB | Dell DXE | 0045E000 | 119DB0F6 | 760A0403 |
| 5C | 16 MiB | Main DXE | 00996000 | 1A331A48 | 1A331A48 |
| 5C | 16 MiB | 00DAE000 | 00010000 | 8B50B303 | 8B50B303 |
| 5C | 16 MiB | 00DBE000 | 00021000 | C5CB0385 | C5CB0385 |
| 5C | 16 MiB | 00DDF000 | 00021000 | 9353A177 | 9353A177 |
| 5C | 16 MiB | 00E00000 | 00200000 | C92C721A | C92C721A |
