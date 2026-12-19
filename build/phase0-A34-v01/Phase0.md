# Precision T5810 A34 | Phase 0
Read-only inspection. No flash image was built. All addresses below are BIOS-relative unless explicitly marked. Only the updater payload and its matching BIOS file were verified. No machine-specific 16 MiB dump, SPI descriptor, region map, live T5810 SCE export, or hardware test is available. A claimed SPI base of 0x800000 remains unconfirmed. Do not concatenate PFS payloads or deploy the defaults region.

## Evidence
- Dell/T5810-A34 and Dell/pfsextractor_1.0.2_win.exe supply the BIOS, report, updater and extractor. The zlib stream at updater offset 0x7A410 contains a PFS whose first payload starts at decompressed offset 0x58. Byte comparison passed. See verification.txt for payload hashes, FV checks and FIT entries. Hashes establish local identity only.
- inventory.txt lists candidate files with byte counts. BIOSData.txt names X99-UD4P and HII CRC 48120C7B. SMBIOS-000.TXT names Gigabyte. The existing four 16 MiB images are UD4P or UD5W. Existing live variable files, Workbench exports and F23c profiles are excluded from Dell bindings.
- Python 3.13.12, VS 2022 Community VC tools, Ghidra 12.2, AMIBCP, MMTool through 5.02.0025, AMISCE/SCEWIN, IntelSCE, UEFITool 0.28 and NE A76, UEFIExtract/Find A76, UEFIPatch/Replace 0.28 and IFRExtractor RS 1.6.1 are present. EDK2/BaseTools, NASM, IASL, QEMU x64, OVMF, ReBarUEFI and S3TurboTool were not located in the workspace or relevant PATH checks. No installation attempted.
- UEFIExtract all on the copy reproduced the original report. modules.csv lists FFS entries by parent volume and relative offset. IFRExtractor verbose ran against extracted Platform and SetupPrep FFS bodies. IFR-questions.csv records 4,690 and 689 numeric, one-of and checkbox entries. Raw bytes, question ID, store ID, offset and bounds checked. Repeated prompts and shared offsets are intentional. AddressInFfsBody is relative to the extracted body. Consult verbose IFR for conditional visibility, options and callbacks. No runtime write permission inferred.

## Layout and limits
The 0x000000 to 0x14FFFF span contains NVAR defaults, other volumes and external defaults. The outer FV at 0x150000 has length 0x45E000. FIT microcodes start at 0x150090. The LZMA containers start at 0x1790A0 and 0x2445F0. The aligned outer free range is [0x461D08,0x5AE000). Stock FIT starts at 0x5AE100. Preserve the structures through 0x5FFFFF. PEI and boot code occupy the final 0x200000 volume at 0x600000.

| FV role | GUID | Size | Aligned free |
|---|---|---|---|
| Physical parent | 4F1C52D3-D824-4D2A-A2F0-EC40C23C5916 at 0x150000 | 0x45E000 | 0x14C2F8 |
| Dell DXE | BDB6C5ED-6BF3-4909-837C-353F6DCBB6A2 | 0x45E000 | 0x1B1598 |
| Main DXE with PciBus | 5C60F367-A505-419A-859E-2A4FF6CA6FE5 | 0x996000 | 0x3D8 |

These values cannot be summed. Evaluate Dell DXE dispatch and trust policy first. If unsuitable, investigate main FV expansion and decompression constraints. No deletions budgeted. UefiPxeBcDxe occupies 0xE9F3 decompressed and Shell_Full occupies 0xBC44F. Neither is confirmed expendable. No independently removable splash, UNDI or language pack verified. Both principal HII packages have en-US strings. Preserve recovery and network functions.

Stock UEFIExtract flags non-UEFI data at 0x5AE100 and 0x5E0000, plus startup ACM without a detected KeyManifest. This does not establish Boot Guard state. Check all eight stock pad files including the 0xC480 main DXE pad at FV offset 0x8A3B68, non-empty padding, FIT pointers, FV/FFS checksums, decompression and unchanged regions before considering any future build.

## Setup and early policy
AMI NVAR, FFSv2 and UEFI HII with Grantley build paths and Dell-specific boot, hotkey, variable and HII services. AMITSE identified by the embedded X64 Build/AMITSE/DEBUG/AMITSE.pdb path in B1DA0ADF-4F77-4070-A88E-BFFE1C60529A. Exact Aptio release and F2 call chain remain unresolved. Preserve AMITSE, Bds, DellBootLayerDxe, DellHotKeyHandlerDxe/Smm, DellHiiFormsProcessorDxe and SetupPrep.

Both principal stores use EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9. Platform store 1 IntelSetup has 0x165E bytes. SetupPrep store 2 Setup has 0x3F1 bytes. Offsets below are hexadecimal bytes in IntelSetup except where labeled Setup. Widths and QIDs are in the CSV.

- OC feature 14B3, lock 1271, core max 14D5, flex override A1, ratio A0, turbo B1. XE Ratio Limit C73 links to form 381. The 24 separate 16-bit limits span 155A through 1588 at stride 2.
- PL1 override 124E, watts 124C, window 124F, PL2 enable 1252, watts 1253, clamps 1251/1255 and lock 1256. Config TDP 14A4/14A5, UFS 8A, energy efficient turbo 1240, C3/C6 reports 6A/6B.
- CB0 PP0 override 1242, CB1 current config 14A1, CB2 limit 1249. CB1 zero suppresses CB2. HEDT help specifies 2048 as unlimited. Do not generalize to Xeon. These are question IDs. No independent Dell token match.
- Core offset 14D9, CLR offset 1514, VCCU 1644, uncore 1519, VccIo control 1559, CLR max/min 1510/163A. No verified mailbox domain, sign conversion or safe range from these labels alone.
- ECC 109A, profile 10D2, frequency 10E3, voltage 10E4, command timing 10E0. CAS/tRP/tRCD/tRAS/tWR at 10D3 through 10D7, tRFC 10D8 (16 bits), tRRD/tRTP/tWTR/tFAW/tCWL/tRC at 10DA through 10DF. Refresh Rate 10E1 is 16 bits in ns per help. Direct tREFI encoding is unverified.
- Port 1/2/3 bifurcation 534/52C/530. MMIO high base/size F71/F75 are 32-bit fields. Setup above 4GB 2A is grayed when unnamed QID 2AD at Setup 70 is zero. Setup SR-IOV 2B and PCI MMIO space size 2B9. No physical slot mapping or large BAR allocation verified.
- PEI-observations.txt contains selected disassembly. OcInit accesses MSR 150h via read/write helpers. Literal 194h occurrences alone do not identify a lock writer. Check cold vs resume state, PEI policy and UncoreInitPeim before deciding on OC or memory changes. Trace IioInit, PciRootBridge, PciDxeInit, PciBus and ACPI resource windows before deciding on ReBAR. No patch requirement established.

## Gates
1. After approval, prepare EDK2 and QEMU/OVMF, test the standalone probe and collect T5810 cold and resume logs. Report unverified writability as unknown. Distinguish mailbox transactions from passive reads.
2. Match live stores, versions and semantics. Test reversible USB changes with backup, readback and hardware verification. Define profiles and recovery before risky settings.
3. Measure compressed GUI and test GOP input, capability filtering, requested/actual status and profile persistence under OVMF and on USB.
4. Verify dispatch order, policy and resource allocation. Require safe bypass after two failed boots, voltage limits, VRM warnings and resume validation. DXE alone cannot protect against earlier memory training failures. Validate a recovery mechanism before PEI changes.
5. Require matching full SPI reads, descriptor validation and a recovery path. Preserve board data and fallback setup. Check F2 and alternate entry, reparse volumes, compare pads, FIT, checksums and region diffs. Stop for approval and test results at every gate.
