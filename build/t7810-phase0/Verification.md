# T7810 Phase 0 verification

## Inputs and method

- Started on `main` at `f13756c`, matching the local `origin/main` ref. Updated the repository ignore rules before opening T7810 inputs. An allowlist covers the eight reviewed audit files and excludes raw data, text reports and decompilations in the Phase 0 directory. The existing `/Dell/` rule covers the source dump, update and its extracted files.
- Copied the two inputs into the ignored `work/` directory and ran UEFIExtract NE A76 on each copy in `all` mode. Both runs returned zero. Each reported the same two non-UEFI-data-in-free-space messages and the same FIT and ACM locations. A direct byte comparison verified the copies again against their source files. The factory System BIOS matched the local PFS extraction.
- Independently decoded IFD regions and master masks, compared the entire 8 MiB pair by 64 KiB block, walked NVAR links to their data-only terminals, verified the physical parent tail contains only `0xFF`, and parsed the FIT pointer and table. All five microcode payloads had zero 32-bit word sums and matched T5810, along with the FIT and ACM bytes.
- Ran IFR Extractor 1.6.1 in verbose mode against the extracted `Platform` and `SetupPrep` PE bodies. Resolved VarStores per module, rejoined multi-line help fields, and retained stored OneOf, Numeric and CheckBox questions. Compared the row multisets after removing the module-specific addresses. The comparison covered opcode, prompt, QID, VarStore ID/name/GUID/length, offset, width, and numeric bounds and step. The automated comparison used the actual `CURATED_FIELDS` from the frozen generator, including its generated port references. Checked the locked/disabled polarity separately against the option records.
- Compared PE sections at matched FFS identities and used MSVC dumpbin to inspect the changed paths and shared code. `S3Save`, `S3Resume` and the three `BootScriptHide` binaries have identical executable and data sections across the two models. Verified the resolved IA32 switch targets for opcodes 8 and 9 directly. Examined the matching PPM code using the frozen T5810 decompilation and confirmed the per-processor record and per-socket CSR paths. Compared both raw DSDT sections and disassembled the T7810 table with ACPICA iASL. Checked SMBIOS string indices, Type 9 records and EC sensor counts, strides and indices in OEM data sections.

## Reviewed outputs

| File | Data rows | Evidence |
|---|---:|---|
| [firmware-volumes.csv](firmware-volumes.csv) | 59 | FVs, erased tails and pads. Physical bases are relative to the named input. Nested entries show `N/A`. |
| [modules.csv](modules.csv) | 548 | Factory FFS records with container and physical base where available. Padding files are indexed with the volumes. |
| [IFR-questions.csv](IFR-questions.csv) | 5,379 | OEM question metadata. Addresses are PE-body-relative. |
| [control-delta.csv](control-delta.csv) | 707 | All 150 curated controls plus 557 supplemental comparisons. |
| [pcie-slots.csv](pcie-slots.csv) | 6 | Connector identity through the stock Type 9 population path and DSDT. |
| [ec-telemetry.csv](ec-telemetry.csv) | 16 | Ten temperature and six fan channels from the stock inventory. |

CSV row widths were checked. Published data are metadata and findings from the stock modules. The user-owned data was used only for structural comparison, and no owner values or raw artifacts are in the review files.

## Evidence still required

| Area | Remaining verification |
|---|---|
| Flash and identity | Live Type 1/2 strings, variable attributes, chipset runtime protections, matched private recovery reads and bench recovery. Exact live GbE firmware revision remains unresolved. |
| OC and ReBAR | Per-CPU `0x194[20]` and per-package `0x610[63]` before/after stock policy callbacks. Verify socket-resolved PCU and IIO allocation, exact dispatch ordering, and whether an alternate lock writer exists. |
| PCIe | Live B:D.F, per-root bus ranges, secondary buses, `BifurcationData` outcome and Type 9 on one- and two-CPU boots. The CSV expresses the stock six-slot routing, with bus 00 as the PCI0 base. |
| S3 | Captured S3 script and AP restore order with both sockets populated, selected MMIO addresses, stock microcode revisions after wake and a tested execution point for custom per-package replay. |
| EC and NVMe | Sensor presence/scaling, Setup handoff, actual storage binding, boot path continuity and ePSA. |

The phase is ready for review. Porting, firmware assembly and hardware execution require a new authorized phase.
