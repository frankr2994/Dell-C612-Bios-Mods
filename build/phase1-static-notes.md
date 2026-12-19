# Precision 5810 A34 | Offline Phase 1

All PE evidence below comes from the A34 PFS extraction. The historical SPI image is a separate source. Ghidra 12.2 analyzed 27 PE images with JDK 25. See [decompiler output](p1v1/decomp/), [PE images](p1v1/pe/), [analysis log](p1v1/gh.log), [iASL listing](p1v1/DSDT.dsl) and [original IFR index](phase0-A34-v01/IFR-questions.csv). Hexadecimal addresses below are module RVAs for DXE and linked addresses for PEI. Ghidra local names denote stack positions. No firmware changes or live execution of Dell modules.

## 1. OC lock and current policy

**PpmInitialize sets bit 20.** The driver registers callback 082C on protocol D088A413-0A70-4217-BA55-9A3CB65C41B3 and signals the event once. The callback checks protocol presence and calls 0504. That schedules 04CC on other processors and calls it locally. It reaches 180C. For model 3F with an additional nonzero byte at CPU info +2D, or models 4F/56, the code requires policy byte +5 equal to zero and nonzero ratio bits under mask E0000. Disassembly confirms RDMSR at 1941, BTS bit 14h at 1957 and WRMSR at 196C for MSR 194h. A separate ratio path at 019C4 attempts a clear and rewrite. Its presence does not prove that silicon accepts a clear after locking.

PlatformCpuPolicy reads IntelSetup into local_1a98 and copies local_827 (difference 1271) to policy byte +5. It publishes the policy pointer via index 29h and PpmInitialize retrieves index 29h into DAT_35f4. **IFR C75 encodes lock enabled as 0, disabled as 1**. These values are inverse to the hardware bit. CB1 at 14A1 (local_5f7) feeds policy flags +6 bit 5 in one branch. CB2 at 1249 (local_84f) feeds policy +1A, which PpmInitialize consumes. PlatformCpuPolicy also merges several Setup fields and writes IntelSetup back using attributes 7.

OcInit FFE2A6E7 reads the 165E-byte IntelSetup buffer at local_170c, tests local_259 (14B3) and uses MSR 150h. Its second read into local_166c supplies core offset local_193 (14D9) and CLR offset local_158 (1514) to intermediate structures. No comparable direct CB1/CB2 consumption or 194h bit-20 setter was established there. No direct zeroing of those fields was found in DellPolicyPei. UncoreInitPeim FFE780A1 also modifies 194h with a caller mask. The complete cold/resume sequence remains unverified. There is no demonstrated need for a PEI patch.

## 2. Above 4G

SetupPrep IFR 25F26 grays out QID 29C (Setup +2A) when 2AD (Setup +70) is zero. In SetupPrep 08090, protocol E492B063-E846-4810-A968-01BC24339774 enumerates records. 074BC maps a matching record index to DAT_16F30. In 076C0, when 07650 is false and the selector is 1, 06E84 → 06E18 queries operation 3 through protocol method +10 and request GUID C45A22C5-55C4-4ADA-AA0B-478F9908CC8A. Returned bit 0 clear sets +70 and +1B6 to one, set makes both zero. Other branches need not touch +70. A failed query can leave the initialized zero result. The record's exact meaning and persistence of this working copy are unresolved. Do not treat +70 as a user preference or capability fuse.

PciRootBridge reads Setup +2A into output byte 3 and +2B into byte 4. IntelSetup also has a distinct PCI 64-Bit Resource Allocation question at +54 and high MMIO fields +F71/+F75. Their effective interaction requires a live resource map.

## 3. Dispatch and F2

Physical order is Dell FV container 1790A0, then main FV container 2445F0 (BIOS-relative). Main DXE apriori lists PcdDxe, FlashDriver, StatusCodeDxe, StatusCodeSmm, NVRAMDxe, S3NvramSave, CmosDxe, PrecisionDxeDriver and PrecisionSmmDriver. Neither PciBus nor DellHotKeyHandlerDxe is listed. Bds depends on 13A3F0F6-264A-3EF0-F2E0-DEC512342F34. DellHotKeyHandlerDxe requires that plus 973A0673-3AAA-479C-9746-DBD7DEAAA0B4. At 02E0 the latter driver locates the second interface, copies an eight-byte record and status and publishes 0C3593A4-A450-4311-857F-D2D34B03FB2B. DellPolicyDxe and DellHotKeyHandlerSmm also reference the input GUID. No direct consumer of the published GUID was found by literal search in Bds or AMITSE. AMITSE's F2 “Previous Values” strings refer to in-Setup behavior.

**No proven total DXE order or POST F2 callback.** Protocol availability, FV discovery, DEPEX satisfaction and callbacks govern dispatch. The volume layout alone cannot guarantee pre-PciBus execution. OVMF does not execute Dell BDS. Preserve both boot layers, hotkey providers and AMITSE.

## 4. Hardware monitor

A34 includes SmscSch5545 and DxeSioEmi. The latter uses configuration ports 2E/2F, logical device 0C, reads high/low registers 67/66 and combines them into the EMI base. Code uses base +0, +1, +2, +4 and +8. This is strong SCH5545 family evidence. No fixed EMI base, board revision, remote sensor SMBus address or calibrated channel map is established. DxeHwm calls a private transport at method +20 with command-like arguments 16h and 57h. These are not verified SMBus addresses. The probe checks protocol presence and logs SMBIOS nominal sensor data where published. It avoids raw EC commands and does not report live fan RPM or thermistor readings.

## 5. Large BAR readiness

A34 FFS 7E374E25-8E01-4FEE-87F2-390C23C606CD contains a checksum-valid 179489-byte DELL CBX3 DSDT. PCI0._CRS returns P0RS (DSL lines 5803 and 5880). Its raw buffer contains a QWord address-space memory descriptor at AML 5030 with FIX8. Additional descriptors are at 1371C, 19C8E and 20200. AcpiPlatform 2F98 recognizes 38584946h (FIX8) and fills 64-bit minimum, maximum and inclusive length when the range is ordered. The zero template is not the final aperture. PciRootBridge consumes 64-bit padding fields +50/+52 and creates 2Bh-length address descriptors. Review of IioInit, PciDxeInit, PciRootBridge and AcpiPlatform did not establish a universal 32-, 36- or 40-bit ceiling. A mask or descriptor width alone cannot prove allocation size. Capture actual root bridge windows, running ACPI and endpoint BAR capabilities before deciding on fixes.
