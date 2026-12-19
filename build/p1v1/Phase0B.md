# Historical T5810 SPI assessment

The SHA-256 of Dell/freshbios.bin and its read-only analysis copy is f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539. [Region hashes and chain checks](spi-evidence.txt) and [NVAR metadata](nvar-index.csv) were produced by audit.py. All offsets in this report are physical file offsets except where noted.

| IFD entry | Inclusive range | Length |
|---|---|---|
| Descriptor | 000000–000FFF | 001000 |
| Platform data | 001000–010FFF | 010000 |
| GbE | 011000–014FFF | 004000 |
| ME | 015000–7FFFFF | 7EB000 |
| BIOS | 800000–FFFFFF | 800000 |

IFD signature at 10h, region table at 40h and master table at 60h. The three master dwords are FFFF0000, FFFF0000 and FFFF0118. The read and write masks each include all five listed regions for host, ME and GbE. The descriptor shows permissive access. BIOS_CNTL, protected ranges, descriptor lock-down, board straps and runtime SMM restrictions cannot be determined from a saved image.

**BIOS A34** by exact match with the A34 PFS System BIOS from 8B0000 through FFFFFF, including all executable volumes and FIT. Build date 2020-10-19. Nine earlier 64 KiB blocks differ. Two NVAR banks contain standard Setup and IntelSetup records under EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9. The named headers carry raw flags 83h and terminal data-only records 88h. These are AMI record flags, distinct from the runtime GetVariable attributes. Both Setup terminals are 3F1 bytes and IntelSetup terminals 165E bytes. The banks disagree on contents. Do not merge, infer the selected bank from chain length or derive offsets from these values. The probe uses the A34 IFR index.

**Intel ME 9.1.45.3000** in five matching manifest headers. Each first 640-byte slice matches its counterpart in the A34 PFS ME update. The historical pairing with A34 is strong compatibility evidence. The 9,248,768-byte update has additional data and is larger than the 8,302,592-byte descriptor region. It is not a raw replacement. Preserve the original ME configuration.

FIT at DAE100, startup ACM at DE0000 with date 2017-02-06 and SVN 0. UEFIExtract reports no KeyManifest. Neither __KEYM__ nor __ACBP__ was identified in the executable BIOS or ME. This does not determine fused policy or Verified Boot state. The probe logs raw SACM_INFO on gated hardware.

Preserve the descriptor, platform, ME, entire GbE including candidate MAC starting at 011000, both variable banks, Dell DVAR at 890000–89DFFF, and all other machine-specific data. ServiceTag records at 804549 and 844549 use 01368881-C4AD-4B1D-B631-D57A8EC8DB6B. AssetTag is present. DVAR 48D at 891E7F contains an OA3-style data header with a 29-byte product-key pattern. A running ACPI MSDM table was not observed. No key, MAC or tag values are included here. Treat the raw dump and extracted files as private. A historical dump cannot establish the current board state or substitute for matched fresh programmer reads at final assembly.
