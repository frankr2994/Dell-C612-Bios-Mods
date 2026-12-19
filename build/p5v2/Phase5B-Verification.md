# Stage 5B offline verification

**PASS for the pinned offline build only. Hardware release remains blocked.**
A76 enumerates 10 physical and
2 nested FFSv2 volumes on each side. An independent signature and header
checksum scan agrees. All 12 pass the 16-bit header checksum,
block-map size and bounds checks. CRC32 below is recomputed over the whole
volume and matched against A76. It is not an embedded signature or a boot test.

- Private output `out/T5810-A34-Mod-Stage5B-GuiReadOnly.bin` (16,777,216 bytes)
- SHA-256 `a05ef5e109fb822dedbb1467240e689f05f67c9fd1a5184211a6e1b3031d0bea`
- Stock SHA-256 `f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539`
- Real NVRAM write, hardware apply, mock and test profile all zero. Dedicated F2 gate enabled.
- No physical Boot Guard reading, cold/S3 validation or flash authorization.

## Read-only payloads

The pinned production DXE is 21,504 bytes (2,835 bytes EDK2 LZMA).
Stage5B.inf omits the OC, hardware, ReBAR, S3 and MSR assembly modules.
Neither pinned PE contains a WRMSR byte sequence. The verifier checks the
AMI POST GUID and the GUI file GUID inside the driver. See the
[OVMF tests](../p4v2/README.md) for execution evidence and limitations.
All three corruption regression tests passed on this output.

Two separate assemblies reproduced the pinned image SHA-256.
The recorded offline suite passed 174/174 checks in 17 OVMF boots with
zero ASSERTs. Stage 5B accounted for 43/43 checks across normal and Safe Mode
boots. The production GUI launched from a simulated FV2 provider through
the real LoadImage and StartImage services. A simulated AMITSE received
Shift+F2, F1 and all three failure fallbacks. No SetVariable or root-bridge
PCI write attempts, S3 records or hardware apply writes were observed.
These are separate OVMF payload tests. No assembled SPI image was booted.

## Parser and preservation evidence

UEFIExtract NE A76 and the UEFITool 0.28.0 engine via UEFIReplace
(absent GUID, exit 41, no output) each returned byte-identical diagnostics
for stock and candidate. No GUI session was used. Zero new warnings or
truncated volumes. Both retain two free-space notices. A76 still reports
startup ACM without KeyManifest. Legacy still warns about rebuilding a
nonempty pad. All eight pad files compare byte for byte, including the
Main DXE pad at FV +0x8A3B68. A76 added exactly seven file/section nodes.
The other nodes match after accounting for the documented offsets, sizes and CRCs.

| SPI start or nested FV | Hex bytes | Stock CRC32 | Stage 5B CRC32 |
|---|---:|---:|---:|
| 00800000 | 00040000 | D8C28898 | D8C28898 |
| 00840000 | 00040000 | C74A78BB | C74A78BB |
| 00880000 | 00010000 | 9A3E93A0 | 9A3E93A0 |
| 008B0000 | 00040000 | 9D83859D | 9D83859D |
| 008F0000 | 00060000 | 0F870097 | 0F870097 |
| 00950000 | 0045E000 | 688D8AC9 | BF94A7A2 |
| Dell DXE | 0045E000 | 119DB0F6 | 9A83D5EE |
| Main DXE | 00996000 | 1A331A48 | 1A331A48 |
| 00DAE000 | 00010000 | 8B50B303 | 8B50B303 |
| 00DBE000 | 00021000 | C5CB0385 | C5CB0385 |
| 00DDF000 | 00021000 | 9353A177 | 9353A177 |
| 00E00000 | 00200000 | C92C721A | C92C721A |

Direct equality covers SPI 0x000000..0x97909F and 0xDAE000..0xFFFFFF.
That includes descriptor, PDR, GbE/MAC, ME 9.1.45.3000, both NVAR banks,
DVAR, all five microcodes from 0x950090, FIT at 0xDAE100, ACM at 0xDE0000 and
all PEI/boot bytes from 0xE00000. Board identity, Service Tag, asset and
OA3/MSDM preservation follows from those comparisons and equality of every
stock byte in both decoded volumes. No identifiers were exported.

## Main DXE relocation

The Dell container starts at BIOS +0x1790A0. Its LZMA-alone header matches
stock (0x5D, 16 MiB dictionary, 0x45E010 decoded bytes). The local encoder
round-trips stock losslessly but produces a different compressed stream.
Main moved from BIOS +0x2445F0 to +0x24D0E0 (SPI 0x00A4D0E0,
delta +0x8AF0, 35,568 bytes). The entire aligned Main file and its
decoded sections match stock. Main FV SHA-256 `e1a65836fd55061690819904749a25203ed2c5662b5feb2f809da61c5c856d9e`.

No little-endian literal at any byte alignment for BIOS 0x2445F0, SPI 0xA445F0,
mapped 0xFFA445F0 or parent-relative 0xF45F0 occurs in either complete
image, either decoded Dell FV, Main FV, the 26-entry FIT or 3,429
hash-checked A76 parent FV binary extracts. The separate parent export
avoids duplicate DVAR filenames and includes all 425 nested PE32 sections
matched by CRC32 to the complete stock report. A76 reports a missing
Volume Top File on this isolated slice, which excludes the top of flash. The scan covers the low 32 bits of 64-bit
pointers. All 74 PEI-region executable sections map directly into the
scanned SPI bytes and match A76 CRCs. All five compression wrappers there
use type zero. Computed or encoded addresses remain untested. Actual discovery and dispatch order still need hardware evidence.

## Recovered files in BDB6C5ED

Exact FFS state, header checksum, GUID, type, section order, UTF-16LE UI
and PE32 content checked against the production inputs.

| UI | GUID | Type and sections | PE32 SHA-256 |
|---|---|---|---|
| T5810ModInitDxe | 5810D4E0-C612-4A34-B401-202612190001 | 07 DEPEX, PE32, UI | `b05436198ec2e5b9bf06be79dc9cf9a80e9d36d81c4ff8295ce46744b6e675f3` |
| T5810Gui | 5810D303-C612-4A34-8B2E-202612190003 | 09 PE32, UI | `ac08079c953a51ef307f573b901fde4a7368e5557757103c8ccee1f0961950b5` |

Driver DEPEX (36 bytes) `02 e2 68 56 1e 81 84 d4 11 bc f1 00 80 c7 3c 88 81 02 18 f8 41 64 62 63 44 4e b5 70 7d ba 31 dd 24 53 03 08`. GUI has no DEPEX.
Dell free space fell from 1,775,000 to **1,638,648 bytes**.
Physical parent free space fell from 1,360,632 to **1,325,064 bytes**.

## Exact binary differences

Inclusive hexadecimal SPI ranges below partition the edited span.
The local [byte-range table](out/byte-ranges.csv) lists all 12,121 changed
runs split at region boundaries, with SPI and BIOS offsets and no byte values.
Regenerate it with `python build/p5v2/verify.py`. CSV SHA-256 `6986c77733d6e989480c47ed25a60a2c2126eaaf2b3d6314cc6fd98fdef447cb`.

| Span | First | Last | Runs | Changed bytes |
|---|---:|---:|---:|---:|
| Dell headers | 009790A0 | 009790CF | 3 | 7 |
| Dell payload / alignment | 009790D0 | 00A445EF | 3,195 | 829,377 |
| Dell growth | 00A445F0 | 00A4D0DF | 141 | 35,427 |
| Relocated Main | 00A4D0E0 | 00C61D07 | 8,632 | 2,173,525 |
| Former parent free space | 00C61D08 | 00C6A7F7 | 150 | 35,415 |
