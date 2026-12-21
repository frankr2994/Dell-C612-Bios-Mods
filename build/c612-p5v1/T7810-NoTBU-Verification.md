# T7810 A34 C612 Stage 5A NoTBU verification

**Offline-verified and pending physical bench review.** The input is the local 16 MiB T7810 stock SPI capture. Its executable region matches the audited Dell A34 payload from SPI `0x8B0000` to the end. A second positive run verified T5810 parity with its own stock dump. Both builds reproduced byte for byte on a second assembly pass. [Dell T7810 A34](https://www.dell.com/support/home/en-ca/drivers/driversdetails?driverid=8h1nw)

## Images and parser results

| Board | Full SPI bytes | BIOS slice bytes | A76 FVs, full / BIOS | FV header checksums, full / BIOS | New diagnostics or truncated FVs |
|---|---:|---:|---:|---:|---:|
| T7810 | 16,777,216 | 8,388,608 | 12 / 12 | 12 of 12 / 12 of 12 | 0 |
| T5810 | 16,777,216 | 8,388,608 | 12 / 12 | 12 of 12 / 12 of 12 | 0 |

Each BIOS file equals `Full16M[0x800000:0x1000000]` byte for byte. UEFIExtract NE A76 parsed both formats for each board. The verifier compared complete report trees apart from the three injected module trees, expected container changes and free-space fields. It also enumerated valid FV headers independently, checked block maps and checksums, and compared all eight aligned stock padding files. Output checksums are in the local per-board `out/<board>/baseline/SHA256SUMS.txt`.

## T7810 protected bytes

| Contents | SPI location and result |
|---|---|
| Flash Descriptor and PDR | `0x000000–0x000FFF` and `0x001000–0x010FFF` preserved byte for byte. The Host master DWORD remains `0x1A1B0000`. |
| GbE and ME | `0x011000–0x014FFF` and `0x015000–0x7FFFFF` preserved byte for byte. Intel ME manifests report `9.1.45.3000`. |
| NVAR and DVAR | Both NVAR banks at `0x800000–0x87FFFF` and Dell DVAR at `0x890000–0x89DFFF` preserved byte for byte. |
| FIT and Startup ACM | All 26 FIT records at `0xDAE100`, the FIT pointer and the ACM at `0xDE0000` preserved. The FIT header `C_V` remains 0. |
| Early microcodes | All five remained at `0x950090`, `0x958890`, `0x961090`, `0x967C90`, and `0x96F490`. Patch headers, FIT mapping and 32-bit checksums passed. |
| Main DXE and PEI | The aligned Main DXE FFS moved from `0xA445F0` to `0xA53220`. Its entire compressed file and decoded FV are byte-identical. PEI at `0xE00000–0xFFFFFF` is byte-identical. |
| Eight stock pads | Includes the nested Main DXE pad, pad at `0xDBE048` and six PEI pads. Exact boundaries come from the board-specific stock inventory. |

The original strategy grows the Dell container into the parent tail and relocates the adjacent aligned Main file with all original bytes. A static literal scan found no old-Main address references in the stock and candidate executable streams and decoded DXE volumes. Physical dispatch and computed addressing remain bench checks.

## Injected T7810 modules

All three files were extracted from the **16 MiB** candidate for independent comparison. The BIOS slice passed exact byte equality and its own A76 tree audit. UI names are the module names shown below.

| Module | FFS file GUID | PE32 bytes | DEPEX bytes | Extracted PE32 SHA-256 |
|---|---|---:|---:|---|
| C612Gui | `7810D303-C612-4A34-8B2E-202612190003` | 144,384 | 0 | `64ca527b8f91f091c3f8243c9d2576395186d80928c9952f6d0c6a518bd061f1` |
| C612ModInitDxe | `7810D4E0-C612-4A34-B401-202612190001` | 34,816 | 90 | `057cd98a3b6b9b40c38f1049c62f710effc7ce043630c37536c64a3ffb02fda4` |
| C612NvmExpressDxe | `7810D505-C612-4A34-A501-202612200001` | 34,304 | 18 | `ed45887935eeb7de7380f98bf2aba161e55b14c268bf7fdf9493be361e82ef9d` |

DEPEX sections match the exact compiled inputs. NVMe's 18-byte expression contains only the T7810 policy GUID `7810D505-C612-4A34-A501-202612200002` and END. Its extracted DriverBinding version is `0x10`. T5810 verified against the corresponding namespace and separate frozen production hashes in [spec.py](spec.py). The approved Turn 2 payloads keep the native NVRAM write, hardware apply and F2 hooks locked at zero.

## Placement and exact differences

| Board | Main relocation | Remaining Dell DXE aligned tail | Remaining physical parent tail | Changed-byte envelope, SPI end exclusive | Changed bytes / exact contiguous runs |
|---|---:|---:|---:|---|---:|
| T7810 | `+0xEC30` | 1,561,192 B | 1,300,096 B | `[0x9790B0, 0xC7097C)` | 3,098,780 / 12,039 |
| T5810 | `+0xED88` | 1,560,680 B | 1,299,824 B | `[0x9790B0, 0xC70A8E)` | 3,099,088 / 12,016 |

T7810 consumes 213,808 B of aligned Dell DXE capacity and 60,464 B of physical parent capacity after recompression. Its physical Dell FFS grows from 832,841 B to 893,305 B. The T5810 physical Dell FFS grows to 893,653 B. The difference envelope includes the physically relocated Main container. Each private `Diff-Ranges.csv` lists every actual changed-byte run with exact start and exclusive end in SPI and BIOS-relative coordinates. The verifier independently regenerates and compares the reported range rows.

## Negative and capture-mode verification

Both boards rejected **15 of 15** faults at their intended checks. These included FIT and early microcode changes, NVAR/DVAR mutations, descriptor and ME mutations, an ACM mutation, a recompressed tampered PE32, both tampered DEPEX sections, the peer-board stock input, three peer-board FFS GUIDs with recomputed FFS header checksums, and a mismatched BIOS slice. The optional T7810 standalone BIOS input and explicitly matched full-plus-BIOS input reproduced the corresponding baseline outputs. A mismatched capture pair was rejected before assembly.

No machine was flashed or booted with these outputs. The [physical bring-up checklist](HARDWARE-BRINGUP.md) defines the evidence needed for the next separate review.
