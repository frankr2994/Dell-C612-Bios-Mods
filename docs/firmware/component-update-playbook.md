# AMI Aptio V Option ROM & EFI Component Update Playbook (X99 / C612)

Practical static verification checklist before considering any Option ROM, UEFI driver, microcode, or Secure Boot `dbx` replacement on Intel X99 and C612 AMI Aptio V firmware images.

---

## 1. Hard Boundaries (Do Not Violate)

- **Protected Firmware Volumes:** Never modify tightly packed Main DXE volumes (e.g., Dell A34 Main DXE `5C60F367`, only 984 B free) or delete stock AMI/Dell modules to force a larger driver to fit.
- **ME Region Size Integrity:** Never overwrite a descriptor-bounded Intel ME region (e.g., Dell 8,302,592 B `9.1.45.3000`) with a larger PFS/update ME payload (e.g., 9,248,768 B).
- **Board Data Preservation:** Preserve MAC, Service Tag, Asset Tag, OA3/MSDM licensing, DVAR, both NVAR banks, FIT pointer, Startup ACM, and stock padding files.

---

## 2. Candidate Component Audit Checklist

### A. Legacy PCI Option ROMs (SATA RAID / PXE / CSM16)
1. **PCI Vendor/Device ID Match:** Verify the PCI Data Structure (`PCIR`) Vendor/Device ID exactly matches the target controller:
   - X99 consumer SATA RAID: `8086:2822` (Intel RST, e.g. `14.8.2.2397`).
   - C612 enterprise SATA RAID: `8086:2826` (Intel RSTe primary SATA — **do not** confuse with `8086:2827` sSATA).
   - PCH Gigabit LAN (I217-LM / I218-V): `8086:153A` / `8086:153B` / `8086:15A1`.
2. **Header, Length & Checksum:** Verify `0x55AA` signature, declared 512-byte block length, version banner, and 8-bit additive checksum `== 0`.
3. **Dual-Copy CSM16 Check:** Many AMI Aptio V images embed a **second verbatim copy** of a legacy Option ROM inside the `CSM16` raw section (e.g., Dell A34 embeds GE 1.5.50 both in `A0327FE0…` and inside `365C62BA…` CSM16). Auditing only the standalone FFS misses the CSM16 copy.

### B. UEFI Boot-Service Drivers (`.efi`)
1. **Architecture & Subsystem:** Confirm PE32+ (`x64`) and `EFI_BOOT_SERVICE_DRIVER` (subsystem `11`).
2. **`DriverBinding.Version` Precedence:** Higher binding versions win `ConnectController()` arbitration over lower versions. A newer branch with a *lower* version number (e.g., Intel Gigabit `0x00020900` vs. PRO/1000 `0x06011700`) is not guaranteed to win ownership if another driver is present.
3. **Device Support Proof:** A shared FFS GUID does **not** prove hardware compatibility. Confirm explicit PCI ID or device-table support for the target PCH/NIC/controller.
4. **Coexistence & Fallback:** For additive UEFI drivers (such as gated `NvmExpressDxe`), assign a unique project FFS GUID, keep stock AMI DXE/Int13/SMM drivers intact for fallback, and verify `DriverBindingSupported()` fails closed before `OpenProtocol()`.

### C. Compression & FV Free-Space Arithmetic
1. Match the exact stock compression wrapper (`EFI 1.1` / `TianoCompress`, `LZMA`, or uncompressed) when estimating FFS size deltas.
2. Round aligned FFS sizes up to 8-byte boundaries and verify both the inner compressed FV and outer physical parent FV retain healthy free space.
3. Re-parse the assembled image with `UEFIExtract NE` and confirm **zero new parser warnings**, valid FV checksums, and byte-identical preservation of all untouched volumes.

### D. Secure Boot `dbx` / Revocation Catalogs
- Verify candidate `dbx` lists against Microsoft's published x64 revocation hash set and ensure no board-signed OEM recovery or ePSA binaries are inadvertently revoked.

---

## 3. AMI Aptio V / X99-C612 PEI & Setup Integration Pitfalls (Empirically Verified)

1. **`PeiCore` `PcdPeiCoreMaxPeimPerFv` 64-PEIM Hard Ceiling (`52C05B14-0B98-496C-BC3B-04B50211D680`):**
   - Stock Aptio V X99/C612 `PeiCore` binaries are commonly compiled with `PcdPeiCoreMaxPeimPerFv = 0x40` (64). If stock `FV_BB` already contains 64+ PEIMs (e.g., 69 on Gigabyte GA-X99-UD4P F23f: `#1–#64` active, `#65–#68` recovery-only, `#69` `CapsuleX64`), an appended custom PEIM (`#70+`) in `FV_BB` and `APRIORI` will be **silently skipped** at boot without parser warnings.
   - Audit every `0x40` / `0x100` / `0x104` / `0x200` / `0x400` / `0x800` array-bound immediate in `PeiCore` (15 sites on F23f `PeiCore`), verify zero overlap with PE base relocations, and bump consistently (e.g., `0x40 → 0x50` = 80 PEIMs, +1 KiB CAR) rather than deleting stock PEIMs.
2. **Dual AMI `StdDefaults` Mirrors (Primary NVAR + Compressed External FFS):**
   - Patching default Setup/IntelSetup values in only the primary NVAR `StdDefaults` store leaves a second compressed copy inside the external defaults FFS (`9221315B-30BB-46B5-813E-1B1BF4712BD3`, LZMA-wrapped) stale. Always synchronize both records byte-for-byte, verify the repacked LZMA section fits within its aligned FFS slot (e.g., 4 KiB dictionary `-d 12`), and reconcile matching HII IFR `Default` / `MfgDefault` flags.
3. **Early `APRIORI` CMOS Bank Availability (`RC.UE` Timing Trap):**
   - AMI `CmosPei` (`654FE61A-...`) manages and checksums a compact lower-bank table (e.g., `0x40..0x52` on F23f), while PCH upper-bank CMOS (`0x72`/`0x73`) is only enabled when `PlatformEarlyInit` sets `RCBA + 0x3400 |= 0x04` (`RC.UE`) — which can execute **after** `FV_BB APRIORI`.
   - After a cold reset (`0xCF9 = 0x0E`), reading `0x72`/`0x73` inside an `APRIORI` PEIM before `PlatformEarlyInit` returns `0xFF`. Early pre-DRAM PEIM state handoffs must use audited, unmanaged lower-bank CMOS indices (`0x70`/`0x71`, NMI-masked via `idx | 0x80`, outside `CmosPei`'s checksummed range and OVMF `0x5B..0x5F`) — e.g., `0x64..0x6F` on F23f.
4. **Intel C612 `WdtPei` (`1D88C542-...`) `WDT_ICCSURV` (Bit 22) Reset Loop:**
   - When `WdtPei` runs at early `APRIORI` and sees `WDT_ICCSURV` (bit 22 of `PMBASE + 0x54`) set on a non-S3/S4 boot, it assumes an unplanned hang, arms a 1-second watchdog (`ReloadAndStart(1)`), and halts in a loop to force an OC-recovery reset.
   - Always call `WdtPpi->AllowKnownReset()` (`WDT_PPI` `F38D1338-AF7A-4FB6-91DB-1A9C2183570D`) prior to any intentional PEI cold reset (`0xCF9 = 0x0E`), and only call `WdtPpi->ReloadAndStart(timeout)` on the *post-reset* boot after `WdtPei` has finished its `WDT_ICCSURV` check.
5. **Native HII Setup Page Injection & `AMITSE` Key Interception:**
   - On Aptio V boards using `AMITSE` dynamic page enumeration, publishing a custom HII FormSet with `ClassGuid = EFI_HII_PLATFORM_SETUP_FORMSET_GUID` (`93039971-8545-4B04-B45E-32EB8326040E`) attaches cleanly as a native Setup submenu (e.g., under `Peripherals`) with zero binary patching of `Setup` or `AMITSE`.
   - Note that `AMITSE` control-key tables can intercept unshifted ASCII letters during Setup text entry (e.g., lowercase `'m'` = `0x006D` trapped as action `0x14` on Gigabyte X99 `AMITSE` `0x2790[15]`, whereas `Shift + M` = `0x004D` passes through to the HII callback).
