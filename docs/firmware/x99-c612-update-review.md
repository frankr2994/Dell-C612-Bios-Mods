# X99 and C612 BIOS update review

23 December 2026 · GA-X99-UD4P rev. 1.0, Precision T5810 and T7810 · Static review only

**Start with the [58-entry update list](x99-c612-update-list.csv).** It separates newer versions for the modded UD4P and Dell systems from releases on other branches. The [54-row evidence table](x99-c612-version-evidence.csv) contains exact payload digests, size measurements, and microcode history. The [file inventory](x99-c612-ffs.csv) has one row per firmware file per build, including one stock-only pad. Filter by `Group` to see the files behind a finding. Filter `Stock_delta` to see what each mod changed.

**Dell has two concrete candidates beyond its current builds.** Intel RSTe 4.7.0.1017 has a verified SATA EFI and legacy pair. Intel Gigabit 0.2.09 explicitly lists I217-LM and is smaller than Dell’s current EFI. Both remain untested on Dell hardware. Neither would improve an AHCI-only, local-disk boot path. For the modded UD4P, the clearest remaining update is the Microsoft revocation catalog. The embedded list lacks 15 x64 image hashes from v1.7.2.

## Which images were compared

| Baseline | Mod examined | Firmware files in mod | Result |
|---|---|---:|---|
| [Gigabyte F23c](https://www.gigabyte.com/Motherboard/GA-X99-UD4P-rev-10/support), 358 files | Local `X99UD4PMod.F23f`, 16 MiB | 359 | 326 unchanged by report, 31 changed, 2 added, 1 pad removed |
| [Dell T5810 A34](https://www.dell.com/support/home/en-us/drivers/driversdetails?driverid=y0g8j), 556 files | [Shared Stage 5A](../../build/c612-p5v1/README.md), BIOS 8 MiB | 560 | Three project files added, Dell DXE container recompressed, owner NVAR layout differs |
| [Dell T7810 A34](https://www.dell.com/support/home/en-us/drivers/driversdetails?driverid=8h1nw), 556 files | [Shared Stage 5A](../../build/c612-p5v1/T7810-NoTBU-Verification.md), BIOS 8 MiB | 560 | Same classes of change, board-specific binaries |
| T5810 A34, 556 files | [Separate p5v5 WithTBU](../../build/p5v5/Phase5-WithTBU-GuiFix-Verification.md), factory BIOS 8 MiB | 559 | Two project executables and the relocated 306F2 added, early store and Dell DXE container changed |

The Gigabyte firmware ID records read F23c and F23f. Gigabyte's public list stops at F23c in this review. Treat F23f as a local modification. The Dell shared 5A images retain the stock drivers and add `C612Gui`, `C612ModInitDxe` and `C612NvmExpressDxe`. The private capture layout accounts for the extra NVAR file. Only non-identifying metadata is in the inventory.

### What the newer Dell code actually updates

| Board | Packed GUI → local v2, bytes | Packed ModInit → local v2, bytes | Gated NVMe in both |
|---|---:|---:|---|
| T5810 | 144,896 → 198,144 | 34,816 → 67,072 | 34,304 bytes, identical |
| T7810 | 144,384 → 197,632 | 34,816 → 67,072 | 34,304 bytes, identical |

The [v2 GUI](../../build/c612-p3v2/README.md) and [v2 DXE](../../build/c612-p4v2/README.md) add diagnostics and one-shot Setup. They have not been packed. The NVMe binary comparison is within each board. Both use the local `edk2-stable202611` base with board-specific arbitration. Production binding `0x10` and harness `0x11` are driver-selection values. Keep the AMI DXE, Int13 and SMM paths for fallback. The [NVMe audit](../pcie-nvme-audit.md) describes ownership. The three AMI NVMe PE bodies in F23c and the F23f mod match by SHA-256. No Gigabyte NVMe upgrade was found.

## What changed in the actual F23f mod

I compared the local image with both UD4P downloads from [the F23f release post](https://winraid.level1techs.com/t/request-ga-x99-ud4p-bios-with-above-4g-decoding/104550/17). The published mod and local mod are identical byte for byte. The separate F23f base is a community-hosted support image, with SHA-256 `a47877d2a1c82497f0304c2b165adfed5d9498089f5a4bd9333b5dec0af752f5`. Its OEM provenance has not been independently authenticated. The public support page lists F23c.

Across **F23f base → F23f mod**, 347 files matched by report, 10 changed, two drivers were added and one pad disappeared. The original F23f already included all four Secure Boot default objects found in the mod, byte for byte. The mod changes storage, networking, microcode, ME and PCI resource handling. Its PciBus PE differs by two bytes. The separate Gaming 5 Killer LAN updates in the same release post do not belong to UD4P.

| Component | Support F23f | Local F23f mod | Both Dell A34 and 5A |
|---|---|---|---|
| SATA EFI | RST 14.8.0.2377 | RST 14.8.2.2397 | RSTe 4.6.0.1018 |
| Legacy SATA | 14.8.0.2377 and 13.1.0.2126 | 14.8.2.2397 twice | 4.6.0.1018 |
| Intel PRO/1000 EFI | 6.0.24 | 6.6.04 | 6.1.17 |
| Boot Agent GE | 1.5.43 | 1.5.62 | 1.5.50 twice |
| 306F2 / 406F1 | 43 / 0B000036 | 49 / 0B000041 | 43 / 0B000038 |
| ME | 9.1.37.1002 | 9.1.40.1000 | 9.1.45.3000 |

## Which newer drivers actually match

### Dell enterprise RAID

**4.7.0.1017 is the strongest same-family Dell RAID candidate.** I verified separate x64 SATA drivers and matching legacy images from the [4.7.0.1014](https://winraid.level1techs.com/t/intel-rst-efi-raid-vmd-bios-modules/23689?page=28) and [4.7.0.1017](https://winraid.level1techs.com/t/intel-rst-efi-raid-vmd-bios-modules/23689?page=30) archives. I also verified the [5.5.5.1005 EFI](https://winraid.level1techs.com/t/intel-rst-efi-raid-vmd-bios-modules/23689?page=36) and [legacy images](https://winraid.level1techs.com/t/ahci-raid-option-rom-modules/17526?page=67). The earlier review missed the primary SATA editions when it found the similarly named sSATA drivers. The archives distinguish **8086:2826 SATA** from **8086:2827 sSATA**. Each listed primary ROM passed its PCI ID, declared length, version banner and additive checksum checks. The corresponding EFI files identify as x64 boot-service drivers and name the same SATA release.

| RSTe version | SATA EFI bytes | Estimated aligned EFI file | Delta vs Dell | Legacy 2826 ROM | Static result |
|---|---:|---:|---:|---:|---|
| 4.6.0.1018 | 191,296 | 76,168 | 0 | 96,256 | Dell baseline, PFS and embedded ROM match |
| 4.7.0.1014 | 191,520 | 76,312 | +144 | 96,256 | Same family, both images verified |
| **4.7.0.1017** | **191,904** | **76,504** | **+336** | **96,256** | Newest matched v4 pair found |
| 5.4.0.1039 | 359,200 | 98,352 | +22,184 | Catalog only | Larger v5 branch |
| 5.5.0.1028 | 372,704 | 103,920 | +27,752 | Catalog only | Larger v5 branch |
| 5.5.5.1005 | 373,056 | 104,072 | +27,904 | 112,128 | Larger v5 pair, legacy adds 15,872 bytes |

**How the space check works.** Dell FFS `91B4D9C1…` uses EFI 1.1 compression. EDK2 TianoCompress in UEFI mode reproduced both stock compressed bodies byte for byte. I compressed each candidate PE section as data and used the original 57 bytes of surrounding file, dependency, alignment and compression headers, rounding up to eight bytes. The two v4.7 deltas fall below Main DXE’s 984 free bytes in isolation. That arithmetic does not establish placement, dispatch, RAID metadata compatibility or board support. Main DXE is protected, and the existing Dell PFS also carries the original RAID ROM. **No candidate qualifies for installation under the current rules.** RAID ROM changes have no benefit for AHCI-only operation.

**Gigabyte RST.** Both legacy slots in F23f mod hold identical 14.8.2.2397 payloads for **8086:2822**. Keep 14.8.2.2397 as the X99 consumer baseline. [Reported 15.x behavior](https://winraid.level1techs.com/t/intel-rst-efi-raid-vmd-bios-modules/23689?page=21) varies on X99, and [the release catalog](https://winraid.level1techs.com/t/ahci-raid-option-rom-modules/17526) covers several generations. Higher versions for later chipsets are listed separately. A shared RAID EFI GUID does not establish compatibility.

### Intel network boot

| Release | Evidence | Size vs Dell’s 304,672-byte EFI | Result |
|---|---|---:|---|
| PRO/1000 6.6.04 | F23f mod, binding `0x06060400`, I217-LM name | +28,968 | Same original branch. Exceeds free space under the Dell storage method. |
| **Gigabit 0.2.09** | [Published list and x64 driver](https://winraid.level1techs.com/t/efi-lan-bios-intel-gopdriver-modules/33948?page=12), binding `0x00020900`, explicitly lists 153A and 153B | **−171,808** | Strongest compact PCH candidate. Different branch and lower binding value, no assurance it would win ownership. |
| PRO/1000 9.9.25 | [E9925X3.EFI](https://winraid.level1techs.com/t/efi-lan-bios-intel-gopdriver-modules/33948?page=13), binding `0x09092500`, no I217-LM name | +89,888 | No affirmative I217 support evidence. Excluded. |

Both Dells have the same EFI payload in `4953F720…`. Its outer compression section specifies no compression. The deltas above compare raw PE lengths, assuming the same wrapper. I also checked Gigabit [0.2.02, 0.2.03 and 0.2.04](https://winraid.level1techs.com/t/efi-lan-bios-intel-gopdriver-modules/33948?page=11) and 0.2.07 and 0.2.08. All six Gigabit drivers name I217-LM. Version 0.2.09 is the latest I verified with an explicit device list. The name and PCI ID are evidence for the controller family. They cannot establish Dell-specific HII, network policy, runtime binding or successful PXE.

**Legacy PXE has two Dell copies.** The 64,512-byte GE 1.5.50 ROM in `A0327FE0…` / subtype `3E3306A1…` also occurs verbatim at byte 95,774 of the extracted `365C62BA…` CSM16 raw section on both boards. F23f’s `15DAA290…` GE 1.5.62 is 69,632 bytes and has the same `8086:153A` header and a valid checksum. It exceeds each copy by 5,120 bytes. [GE 1.5.89 and CL 0.1.16](https://winraid.level1techs.com/t/updated-latest-rom-modules-not-ahci-raid-related/33911) belong to split product lines. [CL 0.1.16 is listed for I217](https://winraid.level1techs.com/t/asus-h370-pro-gaming-latest-bios-modding-firmwares/97891). [GE 1.5.90 was reported on another X99 board](https://winraid.level1techs.com/t/offer-gigabyte-x99-designare-ex-bios-mods-with-rebar-support/115899). No exact 153A replacement was verified for these later releases. Keep the existing legacy path.

### EDK2 and independent implementations

I matched the firmware versions to [edk2-stable202611](https://github.com/tianocore/edk2/releases/tag/edk2-stable202611) at the individual INF level. Of 15 protocol drivers, 14 have NetworkPkg matches. The separate Setup screen and Ip4ConfigDxe lack an exact hit. The 14 drivers and FAT, PartitionDxe and DiskIoDxe all declare 1.0 upstream. The only single-match file version increases found in this comparison were **Dell PcdDxe and PcdPeim 1.0 → 4.0**. These depend on the build-generated configuration database. A standalone swap is inappropriate. File labels like 1.0 can span many builds. They establish neither equivalence nor patch status.

The external [UEFI Shell 2.2 release 26H2](https://github.com/pbatard/UEFI-Shell/releases/tag/26H2) uses stable202608. [UEFI:NTFS 2.9](https://github.com/pbatard/uefi-ntfs/releases/tag/v2.9), [ntfs-3g EFI 1.10](https://github.com/pbatard/ntfs-3g/releases/tag/1.10) and [EfiFs 1.13](https://github.com/pbatard/EfiFs/releases/tag/v1.13) are independent projects. No OEM Shell_Full or NTFS successor was established. The standalone [NvmExpressDxe_5](https://winraid.level1techs.com/t/howto-get-full-nvme-support-for-all-systems-with-an-ami-uefi-bios/30901?page=346) uses stable202108, older than the project’s NVMe base.

## Firmware and trust data

### Processor microcode

| CPUID / mask | F23c | F23f | Both Dell A34 and shared 5A | Finding |
|---|---|---|---|---|
| 306F2 / 6F | 3D | 49 | 43 | Verified 49, 38,912 B vs Dell 34,816 B. Intel also lists 4A. A corresponding public 6F file was not verified. |
| 406F1 / EF | 0B00002E | 0B000041 | 0B000038 | Verified 0B000041, 35,840 B vs Dell 30,720 B. |
| 306F1 / EF | 80000013 | 14 | 14 | F23f and Dell match the public catalog. |
| 406F0 / EF | 10 | 14 | 14 | F23f and Dell match the public catalog. |
| 306F0 / EF | Absent | Absent | FFFF0017 | Both Dell payloads match the last dated EF record in MCE. |

All revisions and masks are hexadecimal. The early FIT entries agree with the validated payload headers and additive checksums. All four F23f payloads match [public catalog](https://github.com/platomav/CPUMicrocodes/tree/master/Intel) Git blob IDs. The 306F2/6F image also matches [Intel's 06-3f-02 file](https://github.com/intel/Intel-Linux-Processor-Microcode-Data-Files/blob/main/intel-ucode/06-3f-02). [Intel's processor table](https://github.com/intel/Intel-affected-processor-list/blob/main/Intel_affected_processor_list.csv) and [public release history](https://github.com/intel/Intel-Linux-Processor-Microcode-Data-Files/blob/main/releasenote.md) provide different kinds of evidence. The catalog's mask 80 variant is inapplicable here.

Together the two newer verified payloads require **9,216 additional raw bytes** before container and alignment considerations. Dell DXE free space does not measure space in the early microcode store. The [MCExtractor database](https://github.com/platomav/MCExtractor/blob/master/MCE.db) revision 352 supplied the history in the evidence CSV. It includes intermediate Dell successors 44, 46 and 48 for 306F2 and 0B00003A, 0B00003C, 0B00003E and 0B000040 for 406F1. Catalog-only hashes identify records, without confirming public availability. Preserve all five early updates and FIT in shared 5A. Frozen p5v5 has four early entries and the original 306F2 revision 43 as a late payload. Keep T7810 and unlocked v3 on their designated NoTBU paths.

### Secure Boot defaults

| Factory object | F23c | F23f | Both A34 |
|---|---|---|---|
| PK | AMI test label | GIGABYTE label | AMI test label |
| KEK | Microsoft 2011 | Microsoft 2011 and 2023, Gigabyte | Microsoft 2011 |
| db | Two Microsoft 2011 certificates | Seven certificates, including Windows, UEFI and option ROM 2023 | Two Microsoft 2011 certificates |
| dbx | 1 SHA-256 entry | 430 SHA-256 entries | 13 SHA-256 entries |
| Missing from the embedded list versus 445 distinct Microsoft x64 image hashes | 445 | 15 | 434 |

I parsed the signature lists after the authentication headers in the four raw FFS objects. The comparison uses only `images.x64` SHA-256 entries from [Microsoft secureboot_objects v1.7.2](https://github.com/microsoft/secureboot_objects/blob/v1.7.2/PreSignedObjects/DBX/dbx_info_msft_latest.json). Two Dell entries and the one F23c entry are outside this set. These counts exclude certificate revocations, other architectures and version policies. They do not measure live protection.

The AMI test label in `CC0F8A3F…` merits an ownership check. OEM provisioning, current authenticated variables and OS updates can produce different active keys. Follow [Dell's distinction between active and default certificates](https://www.dell.com/support/kbdoc/en-us/000385747/how-to-check-secure-boot-certificates) and [Microsoft key guidance](https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/windows-secure-boot-key-creation-and-management-guidance?view=windows-11). Establish the active chain, OEM support and boot/recovery-media compatibility before any future trust changes. Never transplant Gigabyte keys into Dell firmware.

### Other components worth tracking

- **ME and flash regions.** F23c 9.1.37.1002 → F23f 9.1.40.1000. Both Dell boards have 9.1.45.3000 in the [T5810](../../build/p1v1/Phase0B.md) and [T7810](../../build/t7810-phase0/Phase0-T7810.md) SPI audits. The [ME catalog](https://github.com/platomav/MEAnalyzer/blob/master/MEA.dat) distinguishes 1.5 MB and 5 MB classes. No later matching 9.1 production entry was verified for either target. Three Gigabyte descriptor bytes differ and the GbE region matches exactly. Preserve original Dell regions. The 9,248,768-byte PFS ME update cannot substitute for the 8,302,592-byte SPI region.
- **Dell PFS components.** Both A34 packages label EC A.13 and GbE 0.D.4. The board-specific EC and GbE payloads differ between packages. The package labels do not prove the live versions. Model Properties and Section Info are package metadata. Keep the Dell SCH5545 and Gigabyte ITE implementations separate.
- **TPM.** Dell lists [Nuvoton 1.2 firmware 5.81.2.1](https://www.dell.com/support/home/en-gd/drivers/driversdetails?driverid=yjvfw) and [2.0 firmware 1.3.2.8](https://www.dell.com/support/home/en-my/Drivers/DriversDetails?driverId=0DJC8) for supported configurations. Treat these as separate device checks. The ROM's TCG/TPM drivers cannot establish the fitted module, mode or installed firmware.
- **ReBAR.** The F23f FFS bodies after the 24-byte headers match [ReBarDxe 0.3](https://github.com/xCuri0/ReBarUEFI/releases/tag/0.3) and [NvStrapsReBar v0.4-rc1](https://github.com/terminatorul/NvStrapsReBar/releases/tag/v0.4) by SHA-256. The latter is a prerelease with an upstream configuration caveat. Keep Dell's own gated path and avoid competing PCI resource hooks.
- **Embedded library.** Dell GSet15 includes an inflate 1.2.5 string. [Upstream zlib 1.4](https://www.zlib.net/) is newer. This library is compiled into a proprietary component and has no separately replaceable firmware file.
- **Platform-specific files.** F23f changes Setup, AMITSE, ACPI, flash services and several PEI modules. PciBus differs by two PE bytes. These observations use F23c as baseline. The F23f base comparison isolates which changes were already present. Binary differences can include rebasing, configuration or rebuild effects. No general OEM revision follows from those differences. A76 could not parse the startup ACM entry in either Gigabyte image. Both Dell A34 images report a 2017-02-06 startup ACM. Preserve the original ACM and FIT.
- **Unresolved and external devices.** Dell FFS `58CDC779…` contains a ROM-like header with PCIR `11AB:4620`. Its declared 4,096-byte span fails the ordinary 8-bit ROM sum inside a 4,401-byte section. No standalone device or update is established. No independently versioned onboard GPU GOP, add-in GPU firmware, discrete Thunderbolt NVM or [UD4P Renesas hub](https://www.gigabyte.com/Motherboard/GA-X99-UD4P-rev-10/sp) image was identified. Check actual cards separately.

## Evidence and limits

- UEFIExtract NE A76 supplied eight file reports including the separate F23f base. Each row is keyed by build, FV GUID, file GUID and occurrence. The inventory includes pads, nested volumes and unlabelled files. File sizes include FFS packaging. `Same` compares type, label, length and CRC32, ignoring address changes. It is a screening result. `Changed` does not prove an upgrade. Some labels are inferred from contents. Functional groups aid filtering.
- A76 flat unpack hit duplicate DVAR filenames on the two owner images. Independent report-only runs exited successfully and produced identical reports. Direct LZMA extraction verified identical Main DXE content and unchanged existing Dell DXE bytes before the insertions. All nine added payloads matched the [shared pins](../../build/c612-p5v1/spec.py) or [p5v5 checkpoint](../../handoff.md) by SHA-256.
- I extracted 300 file version labels from F23f mod and 388 from each Dell A34. The Dell labels are carried only to matching retained files. Each file was checked against the corresponding stock report and a local index of 1,493 distinct EDK2 INF GUIDs at `edk2-stable202611`, commit `556dcfb466e9f05affeaff881d738807f8156d3c`. **49 distinct GUIDs overlap** across the targets, including shared structural IDs. A match locates source for comparison. It does not prove the OEM code's ancestry, age or binary compatibility.
- Public update checks used board releases for OEM-only services and component catalogs where independent versions could be identified. Unlabelled data, proprietary drivers and images lacking version metadata remain unresolved where indicated. This is a snapshot of these specific builds. It does not establish that every private OEM module is current.
- Public archives were examined statically without running any downloaded program. No ROMs assembled or edited, no gate changes, no hardware execution and no upload. Main DXE, AMITSE and Bds remain protected. The [project handoff](../../handoff.md) governs any future packing or hardware work.
