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
