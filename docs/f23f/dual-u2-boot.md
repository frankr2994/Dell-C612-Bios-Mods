# F23f POST hang with two U.2 drives on PCIE_3

Set **BIOS Features → Storage Boot Option Control** and **Other PCI Device ROM Priority** to **UEFI Only**. Keep **PCIE_3 (IIO 0, IOU2)** at **x4x4**. The working system still has CSM enabled.

The [FullLab-U2r2 builder](../../build/c612-p1v10/README.md) sets these defaults for this carrier. The original FullLab image already split the slot correctly but defaulted storage to **Legacy Only**. The first U2 revision missed a second compressed defaults record. U2r2 has passed offline checks. Its first physical boot is pending.

## What happened on 2026-12-26

- The board owner flashed the original F23f FullLab image to `M_BIOS` via Q-Flash and loaded optimized defaults. With both Intel DC P4510 U.2 drives connected, POST stopped at the Gigabyte splash screen.
- Disconnecting the U.2 drives allowed Setup and Windows to start. The slot was already split into two x4 links. The bench log identified **Legacy Only** under storage and recorded recovery after switching storage to **UEFI Only**. The owner also reported selecting UEFI for the available ROM controls.
- With both drives reconnected, Windows 11 booted in UEFI mode. The LITEON EPX-KW960 on PCIE_2 was the GPT boot and system disk. Both Intel SSDPE2KX020T8 devices and the LITEON were online and healthy.
- A live Windows read of `Setup` and `IntelSetup` after this boot matched the working December 11 F23c export for storage, other PCI, CSM, display, boot mode and the three slot splits. The comparison below uses the original FullLab file's embedded defaults. There is no dump from the stalled boot.

The evidence points to the legacy storage option ROM path. The test did not isolate an individual driver such as `NvmeInt13`. No separate change to video, global boot mode, CSM or the lane split was needed to match the successful capture.

## Current settings and image defaults

All offsets are hexadecimal, relative to the named variable. Byte values are hexadecimal. Both variables use GUID `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9` and returned attributes `0x07`. Sizes were `0x04EC` for `Setup` and `0x17CD` for `IntelSetup`.

| Field | Store + offset | Base F23f mod | Original FullLab | Live after recovery | FullLab-U2r2 default |
|---|---|---|---|---|---|
| **Storage Boot Option Control** | `Setup + 047F` | `02` | `02` | **`01` UEFI Only** | **`01`** |
| Other PCI Device ROM Priority | `Setup + 0481` | `01` | `01` | `01` UEFI Only | `01` |
| **PCIE_3 / IOU2** | `IntelSetup + 0539` | `FF` | `00` | **`00` x4x4** | **`00`** |
| PCIE_2 / IOU0 | `IntelSetup + 0531` | `FF` | `FF` | `FF` Auto | `FF` |
| PCIE_1/4 / IOU1 | `IntelSetup + 0535` | `FF` | `FF` | `FF` Auto | `FF` |
| LAN PXE Boot Option ROM | `Setup + 047E` | `01` | `01` | `00` Disabled | `01` |
| Display Boot Option Control | `Setup + 0480` | `02` | `02` | `02` Legacy Only | `02` |
| Boot Mode Selection | `Setup + 047D` | `00` | `00` | `00` UEFI and Legacy | `00` |
| CSM Support | `Setup + 0479` | `01` | `01` | `01` Enabled | `01` |
| Windows 8/10 Features | `Setup + 0482` | `00` | `00` | `00` Other OS | `00` |
| Fast Boot | `Setup + 0001` | `00` | `00` | `00` Disabled | `00` |
| Above 4G Decoding | `Setup + 0496` | `00` | `00` | `00` Disabled | `00` |

**Interpreting the table**

- F23f uses `01` for UEFI Only in the storage and other PCI ROM controls. The separate Boot Mode Selection field uses `02` for UEFI Only. Its mixed setting coexisted with an actual UEFI Windows boot.
- Some fields are hidden. The BIOS form suppresses CSM Support when Windows 8/10 Features is Other OS, and suppresses the storage and other PCI controls when CSM is disabled. The table reports stored values regardless of visibility.
- The PXE field has a raw standard default of `01`. Its menu offers only Disabled (`00`) and Enabled (`02`). Both successful captures read Disabled. No controlled test tied PXE to the hang, so the build preserves its original default.
- The original FullLab defaults differed from the live stores at 30 Setup bytes and 32 IntelSetup bytes. These include firmware-maintained values, fan settings, memory and CPU policy. Copying entire stores would carry unrelated state into the next build.

## What the next mod must retain

1. Use the [F23f profile](../../build/c612-p1v10/boot_defaults.py) only with the [pinned community image](../../build/c612-p1v10/README.md#build-record). Re-identify the forms, variable sizes and offsets for any other base. F23c and F23f have different question IDs even where the byte offsets agree.
2. Set `StdDefaults → Setup[0x047F]` at SPI file offset `0x200507` to `01`. Set **both** F23f Setup standard defaults, Q`01DE` and Q`0254`, to the same value. The value bytes are at `0x1B856` and `0x1CD15` inside the decompressed Setup PE. Keep Q`01E0` and Q`0255` for other PCI at `01`.
3. Keep `StdDefaults → IntelSetup[0x0539]` at SPI file offset `0x200BF7` set to `00`. Keep the standard and manufacturing default flags on x4x4 in Platform Q`0219`. This split is specific to the dual-drive carrier.
4. Match the entire nested `StdDefaults` record in the compressed NVRAM external defaults file at `0x742FF0` to the primary record at `0x200060`. Use the enclosing FFS GUID and record headers to identify both copies. The original FullLab and first U2 revision left the external copy at Legacy Only and Auto.
5. Re-extract the finished image. Check both copies of each Setup question, Platform Q`0219`, the module checksums and all bytes before `0x280000`. Only `0x200507` and `0x200BF7` may differ there from the base. The corrected image changes just `0x200507` there relative to the original FullLab.

## Next bench check and recovery

Keep the [stock backup and recovery plan](../f23c/board-baseline.md#4-recovery--flashing-safety-dualbios) available. Retained NVRAM can mask a bad image default.

- [ ] On the next planned board test, check the settings after loading optimized defaults, before manually correcting them. Record whether storage and other PCI both read UEFI Only and PCIE_3 reads x4x4.
- [ ] With both U.2 drives attached, verify cold POST, access to Setup and a warm reboot into the existing Windows Boot Manager. Check all three NVMe disks and run the [read-only comparison](../../build/c612-p1v10/README.md#check-a-live-boot).
- [ ] If the splash hang recurs, power off before disconnecting the two U.2 drives. Enter Setup with the boot disk still attached, confirm the working combination at the top of this page, save, and power off before reconnecting the pair. Record which values actually changed.

## v4 experiment context

The same boot reported `X99-UD4P-CF`, BIOS `F23f` and an E5-2697A v4 with 16 cores and 32 logical processors. Windows reported microcode `0x0B000041` on all 32. Processor 0 also reported that revision as its previous value. These readings establish the OS-visible revision. A physical PEI and DXE trace is still needed to establish the earlier loading sequence.

Uncore Ratio was Auto (`Setup + 0x8D`, 16-bit `0000`). C3 and C6/C7 were Auto (`Setup + 0xAB` and `+ 0xAC`, both `00`). Monitor/Mwait, CPU C6 report and autonomous C-state were disabled (`IntelSetup` offsets `0x7D`, `0x6E` and `0x177F`, all `00`). Keep turbo and idle-state experiments separate from confirming the storage fix.
