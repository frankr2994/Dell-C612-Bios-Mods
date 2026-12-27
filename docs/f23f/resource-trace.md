# F23f firmware evidence for native Setup controls

See the [proposed menu](native-setup.md) for the user-facing design. The [field map](setup-map.csv) records 78 selected Setup and Platform questions. The final column is a read-only sample from the running original FullLab on 2026-12-26. The U2r2 column comes from the rebuilt image. Neither is a readback of the flashed SPI chip.

## Setup integration

The owner saw **Peripherals → PCIe Slot Bifurcation & Status** on the physical board, and `UD4PLAB-000`/`001` confirmed live hardware slot detection (`PCIE_1/4` `00:03.0` RTX 2080 Ti `x16`, `PCIE_2` `00:02.0` LITEON NVMe `x4 Gen3`, `PCIE_3` `00:01.0`/`00:01.1` dual Intel P4510 `x4 Gen3`). Saving, discarding, loading defaults and navigating both Gigabyte interfaces still need separate hardware tests.

| Source | Existing behavior | Proposed change |
|---|---|---|
| [BifurcVfr.vfr](../../build/c612-p1v10/Ud4pLabPkg/BifurcVfr.vfr) and [strings](../../build/c612-p1v10/Ud4pLabPkg/BifurcStrings.uni) | One platform-class HII formset with one form and three reset-required slot selectors. | Keep the registered GUID and entry form. Add normal VFR navigation to child forms. Allocate unique question IDs and use help text, reset-required flags, constraints and greyed-out options. |
| [BifurcData.h](../../build/c612-p1v10/Ud4pLabPkg/BifurcData.h) | Form 1, varstore 0x1000 and questions 0x2001–0x2003. Private four-byte slot record, including one reserved byte. | Preserve this layout. Use separate versioned storage for new choices. Keep status, topology, checksums and boot-attempt counters outside editable browser data. |
| [BifurcHii.c](../../build/c612-p1v10/Ud4pLabPkg/BifurcHii.c) | Loads the real IntelSetup first, then private fallback. Refreshes at PCI enumeration, Setup entry and extraction. | Share the scanner. Add PCI BAR and bridge readback. Validate partial requests against fresh data and refresh status on form open. |
| [DriverMain.c](../../build/c612-p1v10/Ud4pLabPkg/DriverMain.c) | Reads lab configuration and runs CPU policy before publishing the PCIe form. F9 is handled at ReadyToBoot. | Decouple form registration from CPU tests and their guard result. Apply prior settings only in their proper boot phase. Keep Setup usable when a CPU feature is unavailable. |
| [LabUi.c](../../build/c612-p1v10/Ud4pLabPkg/LabUi.c) and [Ud4pLab.h](../../build/c612-p1v10/Ud4pLabPkg/Ud4pLab.h) | CRC32-protected `Ud4pLabConfig` v1 is a packed 28-byte record. | Share its decoder, validation and save code with Setup. Check version, exact length, allowed values, CPU family and CRC. Preserve the existing F9 choices. |
| [TestLoader.c](../../build/c612-p1v10/Ud4pLabPkg/TestLoader.c) and [QEMU runner](../../build/c612-p1v10/verify_qemu.py) | HII routing and persistence tests for the slot form. | Add fixture cases for form discovery, partial saves, unavailable hardware, stale data, rollback and both generations. |

**Fix save handling before adding writable fields.** `Ud4pBifurcSave` currently writes the private cache first. If `ReadIntelSetup` fails, it can return the private write's success. `Ud4pBifurcRouteConfig` ignores `IntelSaved`. A screen can therefore appear to save while leaving the real field untouched. For real hardware, read and validate the authoritative store first, merge only changed fields, read it back with the original attributes and compare every byte. Update a cache only after success. A synthetic fallback belongs in a fixture.

**F10 behavior.** Use `ExtractConfig` for reads, browser callbacks for validation and display, and `RouteConfig` for submitted changes. Revalidate on submission because callbacks can be skipped. Reject invalid ranges and unsupported values. Avoid two editors writing stale copies of the same OEM variable. Keep vendor controls in their existing forms where possible. Exercise a simultaneous OEM edit and a UD4P edit in both save orders. Use the [UEFI HII configuration and browser specification, §35.5](https://uefi.org/specs/UEFI/2.11/35_HII_Configuration_Processing_and_Browser_Protocol.html).

For multi-variable changes, keep a last-known-good snapshot of just the affected fields and a pending record. Keep resize drivers off while prerequisites change. Activate only after a verified save and a fresh dependency check. A failed write, unexpected reset or invalid topology must leave resizing off. Validate recovery before enabling early-boot modifications. The existing watchdog disarms at ReadyToBoot and cannot restore a setting that prevents reaching its DXE entry point.

## What is already in F23f

Both primary stores use `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. Setup is 0x4EC bytes and IntelSetup is 0x17CD. Both form packages use local VarStoreId 1 for different variables. Match module, form, question, store, offset and width together. PE offsets in the CSV refer to decompressed executables. Values are little-endian integers. `unresolved` means no explicit standard default was recovered for the question.

With the [recorded U2r2 image](../../build/c612-p1v10/README.md#build-record) in the private runs folder, run `python -B -m unittest discover -s build/c612-p1v10 -p test_setup_menu.py -v`. The [map test](../../build/c612-p1v10/test_setup_menu.py) independently walks both form packages and checks the recorded IDs, widths, offsets, IFR defaults and image defaults. It skips the image comparison when the local build is missing. The status decoder tests use synthetic data. No live variable access is required.

- **Above 4G Decoding** is already in Setup form `2716` (Peripherals) Q`0263`, backed by `Setup + 0496`. The generic Q`01EB` uses the same byte. Q`0263` is greyed when Q`0308` (SystemAccess) equals 1. Respect the normal access policy. PciRootBridge at PE offset `3503` and PciBus at `DF24` read this byte. Their next field is SR-IOV at `0497`.
- **CSM Support** is Q`0252`, `Setup + 0479`. Other OS hides that question. The ROM priority questions on the BIOS page are suppressed when CSM is off. Expose their status on the new page and retain the [known dual-U.2 settings](dual-u2-boot.md). The working storage configuration alone does not establish UEFI graphics compatibility.
- **PCI 64-Bit Resource Allocation** is a separate Platform question Q`000D`, `IntelSetup + 0056`, under an unconditional suppression. Its live value is 1 while Above 4G is 0. One cannot stand in for the other.
- **Common RefCode Configuration** form `0017` contains the high-window questions. Its MMCFG question is under `SuppressIf True`. The following high-window questions are outside that block. No simple inbound form reference to `0017` was found in the extracted Platform forms. Add explicit UD4P navigation and typed controls. Removing all suppression would also expose unrelated server and multi-socket settings.
- **New controls** are needed for the ReBAR drivers, their size policy and Xeon v3 unlock. No corresponding native questions were found in the extracted Setup and Platform packages. NTB BAR and hot-plug padding questions serve different hardware functions.

## MMIO policy in PEI

F23f `UncoreInitPeim` (FFS `D71C8BA4-4AF2-4D0D-B1BA-F2409F0C20D3`) reads the 0x17CD-byte IntelSetup buffer at PE offsets `9CC63–9CCA0`. The following table traces the selector values through the IA32 code in that module. All PE offsets are hexadecimal.

| Field | Encoding in IntelSetup | Firmware behavior |
|---|---|---|
| Q0190 High base | 32 bits at `10D6`. Codes 0–7 correspond to 56, 40, 24, 16, 12, 4, 2, 1 TiB. | `9CEA4–9CF0B` translates into 4 GiB units at policy offset `647`. Code 0 becomes `3800h`. Ignore the contradictory numeric help string. |
| Q0191 High size | 32 bits at `10DA`. Codes 0, 1, 2, 3 correspond to 256, 128, 512, 1024 GiB. | `9CE70–9CE9D` stores 0x100, 0x80, 0x200 or 0x400 at policy offset `650`. The 1 TiB base branch at `9CEC6–9CED8` clamps this value to at most 0x100. |
| Q018F MMCFG base | 32 bits at `10C6`. Live code 0. | `9CDF5–9CE23` maps 0 to `E0000000h`, 1 to `40000000h`, 2 to `C0000000h`. IFR's “2G” label for 0 disagrees with the code. Preserve this setting. |
| Q115D/Q115E Low base and size | 32 bits each at `10CE` and `10D2`. Both zero. | Both list three `InvalidId` choices. No direct reads of either offset in the inspected UncoreInitPeim. The observed path instead computes a range from MMCFG. Do not invent selector labels. |
| Q01B9/Q01BA Socket 0 MMIO32 request | Alignment exponent byte at `1139`, 64-bit byte length at `113D`. Live 0 and 64 MiB. | `9D170–9D23F` steps over four socket records, bounds the exponent and rounds in 64 MiB units. A socket request cannot be presented as the entire low window. |
| Q01B5 and Q01AB | Socket 0 low resource ratio `1165`, 0–8. Auto-adjust `10F0`, 0/1. Both read 1. | Direct effect on this single-socket board remains unverified. Keep read-only initially. |

**Default mismatch.** Platform Q0191 marks code 0 (256G) as standard and manufacturing default. Both embedded records and the running board contain code 3 (1024G). U2r2 deliberately preserves that evidence. A new editor should show the stored request, define an explicit board reset policy and verify what Load Optimized Defaults does after F10. If using 1024G as the board reset target, reconcile the Platform default flags and the UD4P form defaults with both records. Never map Auto to ordinal zero.

**Low-window follow-up.** At `9CE51–9CE6A`, PEI computes a base of MMCFG base + 256 MiB and length of `0xFC000000` minus that result. The captured code 0 gives `[0xF0000000, 0xFC000000)`, or 192 MiB for this intermediate range. Track later resource overrides and compare the final root-bridge descriptors, ACPI `_CRS` and actual assignments before implementing a global size override. Altering MMCFG, hot-plug padding or a socket ratio to simulate a low-size control would obscure the result.

The high-window values enter a later allocation path at `34327–34348` when that path uses the initial policy. Neither they nor the intermediate low range prove the final OS allocation. Read the active resources with [UEFI PCI root bridge Configuration and PCI I/O GetBarAttributes, chapter 14](https://uefi.org/specs/UEFI/2.11/14_Protocols_PCI_Bus_Support.html). Compare each downstream bridge and the endpoint before claiming a successful resize.

## ReBAR driver ownership

Both FFS payloads were compared byte-for-byte by SHA-256 with the public release assets, excluding their 24-byte FFS headers. Each matched in the local FullLab-U2r2 image. Both drivers can replace the host bridge's `PreprocessController` handler before resource collection. Both may process multiple devices. Installing a second active handler can cause the last request to overwrite the first.

| Module and offset | FFS GUID | SHA-256 after header |
|---|---|---|
| [ReBarDxe 0.3](https://github.com/xCuri0/ReBarUEFI/releases/tag/0.3) at `81BD00` | `A8EE1777-A4F5-4345-9DA4-13742084D31E` | `8225d3c9a07d8e254f876c45dc07fe4e41fcd47fc6b6af264e9645016b5a632b` |
| [NvStrapsReBar v0.4-rc1](https://github.com/terminatorul/NvStrapsReBar/releases/tag/v0.4) at `81C718` | `90D10790-BBFA-404B-873B-5BDB3ADA3C56` | `481fb3500b1ad52141a1e1140f27087ab8f3083acdd51754848bff630a8a0274` |

**Preferred design.** One early DXE owner reads the last committed, versioned UD4P policy before PCI resource collection. It selects Off, native capability handling, or a Turing-specific backend. Disable competing legacy paths, including stale settings created by Windows utilities, before enabling a new owner. Test with both old variables present and reject ambiguous ownership. A ReadyToBoot callback is too late for initial resource sizing.

### Native PCIe capability

[ReBarDxe 0.3 source](https://github.com/xCuri0/ReBarUEFI/blob/0.3/ReBarDxe/ReBar.c) reads one byte named `ReBarState` under `A3C5B77A-C88F-4A93-BF1C-4A92A32C65CE`. Absent, invalid read or zero leaves the driver off. Nonzero specifies a ceiling, with `FF` unlimited by policy. The driver examines eligible BARs across devices and searches downward for a supported size. Its date-based reset check can disable the setting. The stock variable has no slot or BAR index.

Use PCIe extended capability `0015h` and the entry's **BAR index** to build the available list. Decode sizes as powers of two in MiB, following the [PCI resize helpers](https://github.com/torvalds/linux/blob/master/drivers/pci/rebar.c). Preserve fixed BARs, skip the upper half of 64-bit pairs and show the actual assigned length. A true per-device selector requires a new device filter and an exact-size policy or a clearly labeled fallback.

| Aperture | 256 MiB | 512 MiB | 1 GiB | 2 GiB | 4 GiB | 8 GiB | 16 GiB | 32 GiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Native exponent / PCI limit, decimal | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 |
| NvStraps GPU selector, decimal | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 |

This is an encoding table. It does not certify that every size works on the installed GPU.

### NVIDIA Turing

The [tagged device table](https://github.com/terminatorul/NvStrapsReBar/blob/v0.4/ReBarDxe/DeviceRegistry.c) places `10DE:1E04` in the 16 GiB group. The [GPU selector definitions](https://github.com/terminatorul/NvStrapsReBar/blob/v0.4/ReBarDxe/include/DeviceRegistry.h) encode that as 8. The equivalent native exponent is 14. Sending 8 to the generic driver would instead cap it at 256 MiB.

- [NvStrapsReBar](https://github.com/terminatorul/NvStrapsReBar/blob/v0.4/ReBarDxe/ReBar.c) reads `NvStrapsReBar` under `E3EE4A27-E2A2-4435-BBA3-184CCAD935A8`. The [PCI selector](https://github.com/terminatorul/NvStrapsReBar/blob/v0.4/ReBarDxe/include/NvStrapsConfig.h) uses decimal 1–32 for a global ceiling. Mode 64 targets the configured GPU and 65 is straps-only. PCI selector zero can still trigger straps-only mode when GPU configuration exists. Off must disarm **both** paths.
- The [wire format](https://github.com/terminatorul/NvStrapsReBar/blob/v0.4/ReBarDxe/NvStrapsConfig.c) has a one-byte PCI selector, two-byte flags, eight-byte Setup check value, then counted selector, GPU and bridge records. Serialized length is `14 + 10 × selectors + 24 × GPUs + 7 × bridges` bytes. Maximum counts are 8, 8 and 10. Validate the entire layout and use a version-specific codec. Never write a raw in-memory C structure.
- The [GPU setup routine](https://github.com/terminatorul/NvStrapsReBar/blob/v0.4/ReBarDxe/SetupNvStraps.c) requires valid device identity, aligned BAR0 resources below 4 GiB, an enumerated parent bridge and matching secondary bus. BAR0 is used for device control. BAR1 is the intended large aperture. Re-enumerate after changes and reject stale mappings.
- The [Setup change check](https://github.com/terminatorul/NvStrapsReBar/blob/v0.4/ReBarDxe/CheckSetupVar.c) can invalidate the configuration. It prefers a qualifying Setup variable and does not comprehensively cover IntelSetup changes. Invalidate a saved inventory on slot split, MMIO edits, new devices, resume mismatch or CPU changes even if the Setup check passes. Keep the upstream protection active.
- The [release notes](https://github.com/terminatorul/NvStrapsReBar/releases/tag/v0.4) report a configuration read issue. Reproduce read, save, reboot and invalidation using a fixture and validate the exact driver before enabling a writable owner. Never silently restore cached addresses after a reported reset.

The optional [Windows probe](../../probes/Read-Ud4pSetup.py) can print the three driver variables' status without dumping device records. Run `python -I -S -B probes/Read-Ud4pSetup.py --rebar-status` in an elevated console. This separate mode does not save a capture. The [volatile status word](https://github.com/terminatorul/NvStrapsReBar/blob/v0.4/ReBarDxe/StatusVar.c) carries a status code and optional error and site bytes. Treat absence, read failure, saved configuration and actual BAR assignment as different results. No live driver variable values were obtained in this investigation.

## Xeon v3 and v4

| Check | Current finding | Design consequence |
|---|---|---|
| Installed CPU | E5-2697A v4, `406F1`, Windows revision `0B000041`. | Keep v3 Apply inert. Never turn v3 settings into v4 MSR requests. |
| v3 image capability | U2r2's FIT references `306F2` revision `49h` at file offset `D215C0`. The board's [late loader](../../build/c612-p1v10/Ud4pLabPkg/HwCore.c) explicitly checks `Is406F1`. | A normal boot can apply the v3 update before DXE. Expose Inspect and eligibility first. Menu changes cannot undo an already-applied update. |
| CPU dispatch | [DriverMain.c](../../build/c612-p1v10/Ud4pLabPkg/DriverMain.c) and the F9 live-test path use the broad `IsGrantley` check for some experiments. [Guard.nasm](../../build/c612-p1v10/Ud4pLabPkg/Guard.nasm) has a v4-oriented write list. | Split saved and interactive execution by exact signature and verified model. Clear incompatible pending jobs after a CPU swap. A greyed question alone is insufficient. |
| Reference implementation | The [v3 library](https://github.com/frankr2994/Dell-C612-Bios-Mods/tree/d88a96039b0b63375597779a59e5c548036b6bb4/reference/tbu-v3) is write-locked by default. Its [preflight](https://github.com/frankr2994/Dell-C612-Bios-Mods/blob/d88a96039b0b63375597779a59e5c548036b6bb4/reference/tbu-v3/TbuV3Core.c) checks signature, eligibility, revision on every enabled thread, locks, selector state and ratio bounds. | Port inspection first. Active support would require a separately tested v3 firmware path, verified normal updates and recovery for Off, failed apply, resume and OS handoff. Keep the reference write gate intact in the inspection build. |

Haswell-EP's reference selector is `1AFh[63]`. The Broadwell experiment uses `1ACh[63]`. Keep package-level decisions separate from per-thread revision verification. A CPU with a matching signature still has to pass the policy checks. Reject a partial apply and record the result. Verify actual loaded ratios independently of requested ratio table values.

For F9 parity, [LabUi.c](../../build/c612-p1v10/Ud4pLabPkg/LabUi.c) offers uncore Off/28/30/32/36, autonomous C-state Keep/Off/On, package limit Keep/C0-C1/C2/C6, banner 0/2/5 seconds, and toggles for microcode, selector test and USB export (the experimental one-shot `125 MHz (5:4)` `[K]`/`[X]` strap trigger using `CpuIo2` lower-bank CMOS `0x64..0x6F`, `ICC_OVERCLOCKING_PROTOCOL`, and `WDT_PROTOCOL` is maintained on `experiment/broadwell-v4-tbu`). Validate the full set again at load and save. Keep revision-zero diagnostic actions separate from ordinary OS boot. Physical `UD4PLAB-000`–`002` captures on E5-2697A v4 confirmed: (1) `UD4PModDxe` runs early in DXE before `PpmInitialize` and cleanly late-loads `0x0B000041` across all 32/32 LPs, (2) pure rev-0 (`MSR 0x08B = 0`) post-`PpmInitialize` still clamps all-core turbo at `31.000×` and faults `#GP` on `0x61E` while `MSR 0x150` OC Mailbox remains open (`st=00`, `0x224` Core / `0x21C` Ring, `bit 9` Voltage Override = `1`, `Ratio OC = 0`), (3) the `PlatformCpuPolicy` RDIMM patch + `MSR 0xE2` `Pkg C-Limit = C0/C1` + `AutoCstate = ON` works on physical hardware (`92.8–94.0%` C2/C6 residency, bursts up to `35.53× @ 1.1681 V`, `28×` Uncore), and (4) `V4PeiProbe`'s `PEI_HOB found=0` was caused by stock F23f `PeiCore` (`0xC016A8`) capping `PcdPeiCoreMaxPeimPerFv` at `0x40` (64) vs. 69 stock `FV_BB` PEIMs; bumping all 15 audited `PeiCore` sites in-place (`0x40` → `0x50`) delivered `UD4PLAB-002` `PEI_HOB found=1 valid=1` (`Stage 0` `BIOS_RESET_CPL = 0`, `MSR 0x61E = #GP` and `MSR 0x194 = 0` even pre-`RST_CPL1` at Rev `0`). In M.I.T., `AMITSE` `0x2790[15]` swallows unshifted lowercase `'m'` on `CPU Base Clock`; **`Shift + M`** sets `Manual` (`1`) and un-greys `Gear Ratio`, though saving `1.25x` with stock PEI causes an `IccPlatform`/`GenericComponentPei` cold-reset loop (`GenericComponentDxe` itself already bypasses all three DXE `0x61E` sites on Xeon via `[rcx+0x7F1D] == 1`).

## Regression checks for a menu implementation

1. Verify each form, reference, string, width, default and question ID in the rebuilt HII packages. Confirm both views by entering Del on physical hardware. No change to normal access permissions.
2. Compare all bytes and attributes after partial routing. Test discard, unmodified save, failed reads, corrupt records, failed readback and a simultaneous slot and MMIO edit. A private cache must never mask a failed board save.
3. Verify all eight high-base and four high-size selectors in fixtures, including both invalid 1 TiB combinations. Preserve 32-bit widths at unaligned offsets. Verify the three adjacent CPU0 slot bytes at their four-byte strides.
4. Simulate no GPU, no capability, unsupported size, two GPUs, stale BAR0, bridge renumbering, insufficient space, both legacy drivers configured and interrupted saves. Assert a single resize owner and a recoverable Off path.
5. Run the [dual U.2 checklist](dual-u2-boot.md#next-bench-check-and-recovery) after defaults, cold and warm boots. Confirm POST, GOP, Setup access, drive enumeration and Windows BAR1. Test resume before declaring persistence.
6. Use separate v3 and v4 fixtures and hardware tests. A non-target CPU, failed guard or invalid config must leave ordinary boot and Setup navigation available.
