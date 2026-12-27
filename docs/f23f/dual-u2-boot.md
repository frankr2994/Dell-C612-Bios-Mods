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

## Physical DXE telemetry & v4 hardware verification (`UD4PLAB-000` / `001`)

Follow-up captures exported directly from `UD4PModDxe` (`F9` → `[E]`, kept local per `.gitignore`) verified the physical GA-X99-UD4P F23f FullLab boot path end to end:

- **PCIe Slot Bifurcation & Status scanner confirmed on physical hardware (`UD4PLAB-000`/`001`):**
  - `IntelSetup OK | PCIE_1/4=Auto PCIE_2=Auto PCIE_3=x4x4`
  - `PCIE_1/4_3A (00:03.0)`: `x16 Gen1 | NVIDIA GPU (10DE:1E04)` (`3B–3D` merged)
  - `PCIE_2_2A (00:02.0)`: `x4 Gen3 | NVMe Mass Storage Controller (14A4:23A0)` (`2B–2D` merged)
  - `PCIE_3_1A (00:01.0)` & `1B (00:01.1)`: `x4 Gen3 | Intel NVMe (8086:0A54)` ×2
  - `PCH_OTHER`: no active PCH PCIe/M.2 endpoints.
- **DXE Rev-0 → `0x0B000041` late-load confirmed (`UD4PLAB-000`):** `UD4PModDxeEntry` executed in early DXE prior to `PpmInitialize` (`0x198 = 12×`, `0x610 = 145W/174W`, `0x1AD/0x1AE = 36×`, `0x1AC = 0x80000000_00000000`), verified `Ud4pUcode406F1`, and late-loaded `0x0B000041` across all 32/32 logical processors (`MSR 0x0CE` `00080C3B_F2811A00` → `A0080C3B_F2811A00`). Windows reported `0x0B000041` as both current and previous revision.
- **Resolved PEI item (`PeiCore` 64-PEIM cap → `UD4PLAB-002` `PEI_HOB found=1 valid=1`):** Stock F23f `PeiCore` (`0xC016A8`) compiled `PcdPeiCoreMaxPeimPerFv = 0x40` (64), while stock `FV_BB` already contains 69 PEIMs (`#1–#64` `WdtPei`..`SoftStrapsPeim`, `#65–#68` recovery-only PEIMs gated by `BootInRecoveryModePpi`, `#69` `CapsuleX64` `DEPEX=FALSE`), dropping `V4PeiProbe` (PEIM #70). Bumping all 15 audited `PeiCore` in-place immediate sites (`0x40` → `0x50` / 80 PEIMs, +1 KiB CAR out of 256+ KiB, zero shifted bytes, zero relocations touched) together with the synchronized `UEFI Only` + `PCIE_3 = x4x4` `StdDefaults` (`F23FPEI.BIN`, SHA-256 `15214a962480929e3f3dc7b885dfda625631e210b45ddafb6873a3e35f22178e`) booted cleanly on physical hardware (note: Q-Flash `Quick` also synced `B_BIOS` to this verified image) and delivered **`PEI_HOB found=1 valid=1`** (`size=2216`, `cksum=00009F38`):
  - **Stage 0 (`PEI_STAGE0_PRE_CPL1`, `BIOS_RESET_CPL = 0x00000000`, `MEI HFS = 0x00000195`, `HGS = 0x00000000`, `SHDW1 = 0x00000200`, `MSR 0x08B = 0` pure Rev `0`):** **`PEI_MSR 61E valid=0` (`#GP`)** and `PEI_MSR 194 = 0x00000000` even before `RST_CPL1` at Rev `0` (also `#GP` in Stage 1 `BIOS_RESET_CPL = 0x00000606`), confirming `MSR 0x61E` (`CR_PCIE_PLL_RATIO`) is silicon-fused off on E5-2697A v4. `CAPID 0..6` = `00188904 08000083 56100000 0000000C 24038EA1 C62FBECB 602FBECB`; `B2P_05` = `0x00000000` → `0x00400000`; `PEI_OCMB` matched DXE (`0x224` Core / `0x21C` Ring, `cmd=02` `0x21222424`, `cmd=18/1A/1C` `st=0x1F`).
- **M.I.T. `CPU Base Clock` / `Gear Ratio` & `102.50 MHz` 1:1 BCLK findings:**
  - `Setup` IFR `Form 0x285D` greys out `Host/PCIe Clock Frequency`, `Processor Base Clock(Gear Ratio)`, and `Spread Spectrum Control` whenever `CPU Base Clock` (`Q 0xD`, `Setup[0x3A]`) is `0` (`Auto`) or `> 1` (direct frequency entry); only `1` (`Manual`) un-greys them. `AMITSE` key table `0x2790[15]` intercepts unshifted lowercase `'m'` (`0x006D`) as action `0x14` (turning typed `manual` into `anual`), whereas **`Shift + M`** (`0x004D`) passes through to `GenericComponentDxe` (`0x11471`), setting `Manual` and un-greying `1.00x / 1.25x / 1.67x / 2.50x`.
  - Direct `102.50 MHz` 1:1 BCLK booted cleanly into Windows (`CentralProcessor\0\~MHz = 2,665 MHz`, `3,177.5 MHz` all-core, `3,690.0 MHz` 1–2C, `2,870.0 MHz` uncore, `96.7–98.7%` C2, all 3 NVMe drives healthy, zero WHEA / `stornvme` / `PCI` warnings).
  - Saving `Gear Ratio = 1.25x` in stock-PEI Setup failed to POST because `IccPlatform` (`0x219D–0x22BA`) staged `125 MHz / 5:4` (`GS_SHDW1 = 0x201`) and cold-reset while stock `GenericComponentPei` (`0xFFC29462`, `+0x6393 == 0`) skipped `H_GS = 0x60000001`, looping on `Current (5:5) != Requested (5:4)`. Follow-up disassembly of F23f `GenericComponentDxe` (`0x682BC8`) confirmed all three DXE `MSR 0x61E` sites (`0x22B47`, `0x245FC/0x24684`, `0x24B32`) are already bypassed on Xeon via `[rcx+0x7F1D] == 1` (`0x7F2B`/`0x7F2C` cleared at `0x22BD1..0x22BF3`), and `IccPlatform` automatically calls `ResetClockToDefault` + cold-resets back to `100 MHz / 5:5` whenever `Setup` stays `Auto`. Keep `Gear Ratio = 1.00x` (`Auto`) in Setup; the gated one-shot `125 MHz (5:4)` test (`F23FSTRP.BIN`, `F9 -> [K] -> [Y]`) lives on `experiment/broadwell-v4-tbu`.
- **F23f Early-PEI CMOS & Watchdog Architecture (audited for board-safe PEI work):**
  - **`CmosPei` (`0xD15788`) & `PlatformEarlyInit` (`0xC3C908`):** `CmosPei` manages and checksums strictly lower-bank `0x40..0x52` (`0xFFD15B04`), `GenericComponentPei` uses upper-bank `0xC0..0xC9`, and `PlatformEarlyInit` (`0xFFC40634..0xFFC40640`) sets `RCBA + 0x3400 |= 0x04` (`RC.UE` = upper-bank CMOS `0x72`/`0x73` enable) *after* `FV_BB APRIORI`. Early `APRIORI` PEIMs after a cold reset must therefore use unmanaged lower-bank CMOS (e.g., `0x64..0x6F` via NMI-masked `0x70`/`0x71`), not upper-bank `0x72`/`0x73`.
  - **`WdtPei` (`0xC00148`, `APRIORI #6`) `WDT_PPI` (`F38D1338-AF7A-4FB6-91DB-1A9C2183570D`):** If `WDT_ICCSURV` (bit 22 of `PMBASE + 0x54`) is set on entry after a reset (`0x0365..0x037E`), `WdtPei` immediately executes `ReloadAndStart(1)` and spins to force an OC-recovery WDT reset. Any intentional PEI cold reset (`0xCF9 = 0x0E`) must call `WdtPpi->AllowKnownReset()` first, and hardware WDT recovery timers (`ReloadAndStart`) should be armed on the post-reset boot *after* `WdtPei` completes.
- **Pure Rev-0 & `MSR 0x150` OC Mailbox (`UD4PLAB-001`):** Holding `ucode_mode=0` (`MSR 0x08B = 0`) through `PpmInitialize` and `ReadyToBoot` still clamped all-core turbo at `31.000×` (`0x1AC[63]` cleared within 50 ms), still raised `#GP` on `MSR 0x61E`, and returned identical open `MSR 0x150` readbacks (`st=00`: IA Core `0x224` = `36×` + `bit 9` Voltage Override, Ring `0x21C` = `28×` + `bit 9` Voltage Override, `Ratio OC = 0`).
- **RDIMM C6/C7 + `MSR 0xE2` Autonomous C-State verified live on 8× RDIMMs:** Setting BIOS Setup `CPU C3 = Enabled` and `CPU C6/C7 = Enabled` (preserved by the `PlatformCpuPolicy` RDIMM patch) alongside `F9` `Pkg C-Limit = C0/C1` (BDF8-safe) and `AutoCstate = FORCE ON` raised Windows `\Processor Information(_Total)\% C2 Time` from `0.00%` → `92.8–94.0%`, unlocked light-load turbo up to **`35.53×` @ `1.1681 V`** (`1C` pinned `3,273` avg / `3,368.5 MHz` peak; `2C` `3,275` / `3,289 MHz`; `3C` `3,186` / `3,207 MHz`; `4C` `3,126` / `3,137 MHz`), and kept Uncore at **`28×`** (`0x1C1C`, up from `20×` on F23c). Keep turbo and idle-state experiments separate from confirming the U2r2 storage defaults.
