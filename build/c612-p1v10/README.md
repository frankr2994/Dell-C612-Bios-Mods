# GA-X99-UD4P F23f FullLab with dual U.2 defaults

Build from `research/gigabyte-x99-ud4p` for this board. The [December 26 boot record](../../docs/f23f/dual-u2-boot.md) explains why the storage default matters even when PCIE_3 is split correctly.

The [native Setup plan](../../docs/f23f/native-setup.md) describes future ReBAR, MMIO and CPU menus. Only the PCIe slot page has been confirmed under Peripherals on this hardware.

| Image | Storage ROM | PCIE_3 | Evidence |
|---|---|---|---|
| `X99UD4P-F23f-PeiProbe.bin` | Legacy Only | Auto | Control. Adds the PEI probe to the community base. No storage correction. |
| `X99UD4P-F23f-FullLab.bin` | Legacy Only | x4x4 | Original build at `c6b7c92`. Booted on the board with storage manually set to UEFI Only. |
| `X99UD4P-F23f-FullLab-U2.bin` | Mixed defaults | Mixed defaults | Superseded. Its compressed external defaults retained Legacy Only and Auto. |
| `X99UD4P-F23f-FullLab-U2r2.bin` | **UEFI Only** | **x4x4** | Current FullLab output. Verified offline. Physical POST with these defaults is pending. |

The builder produces the control and **-U2r2** files. Earlier images remain untouched. Other PCI Device ROM Priority stays UEFI Only in each image. These scripts do not flash the board.

Revision 2 synchronizes both AMI `StdDefaults` records. The external copy in FFS `9221315B-30BB-46B5-813E-1B1BF4712BD3` at `0x742FF0` retained the base values in revision 1. Its use during recovery or defaults loading has not been observed on hardware. EDK II with a 4 KiB dictionary fits the revised record in the original aligned slot. The builder checks the FFS header, decompresses it independently and compares all `0x1EAB` record bytes. The next file still begins at `0x7433E8`.

## What FullLab includes

- [V4PeiProbe](../c612-p1v9/PeiProbePkg/PeiProbe.c) collects pre- and post-DRAM snapshots. In `U2r2`, stock F23f `PeiCore` (`0xC016A8`) caps `PcdPeiCoreMaxPeimPerFv` at `0x40` (64) while `FV_BB` already contains 69 PEIMs, so `V4PeiProbe` (PEIM #70) reported `PEI_HOB found=0` on physical hardware until the 15-byte in-place `PeiCore` `0x40` → `0x50` fix on `experiment/broadwell-v4-tbu` (`F23FPEI.BIN`), which delivered `UD4PLAB-002` `PEI_HOB found=1 valid=1` (`Stage 0` `BIOS_RESET_CPL = 0`, `MSR 0x61E = #GP` pre-`RST_CPL1`). Porting that 15-byte `PeiCore` fix to `U2r2` is optional when pre-DRAM telemetry is needed.
- [UD4PModDxe](Ud4pLabPkg/DriverMain.c) provides the F9 lab menu and USB reports. FullLab moves the Broadwell-EP `406F1` update out of the early boot path and stores it in DXE. Physical `UD4PLAB-000`/`001` confirmed clean 32/32 LP late-loading of `0x0B000041` before OS handoff, verified that pure rev-0 (`ucode_mode=0`) post-`PpmInitialize` still clamps all-core turbo at `31.000×` (`0x61E` `#GP`, `0x150` open `st=00` `0x224`/`0x21C`), and confirmed `MSR 0xE2` `Pkg C-Limit = C0/C1` + `AutoCstate = ON` with BIOS C3/C6 Enabled unlocks `92.8–94.0%` C2/C6 residency and `35.53× @ 1.1681 V` light-load turbo on 8× RDIMMs. Leave microcode late-loading enabled for ordinary boots and storage testing. The control keeps the base's early update.
- The [image builder](patch_f23f.py) exposes the M.I.T. clock and CPU HWPM controls, and preserves explicit C3/C6 selections on the RDIMM path. [BifurcHii.c](Ud4pLabPkg/BifurcHii.c) provides the PCIe slot status and bifurcation form. The storage correction requires no new DXE writes.
- [boot_defaults.py](boot_defaults.py) sets the board defaults and validates the working combination. It checks the two storage questions, the two other-PCI questions and the IOU2 default after UEFIExtract reopens the image. It also checks the full pre-DXE region against the base with exactly two allowed byte changes.

## Rebuild offline

Run from the branch root on Windows. Use normal Python with assertions enabled. The existing build scripts expect the following local inputs.

- The matching community base at `BiosFiles/X99UD4P_Complete (1)/X99UD4PMod.F23f`. The builder checks the complete 16 MiB file against the SHA-256 below. Do not transplant the offsets to a different revision.
- EDK II in `toolchain/edk2` with MdePkg, MdeModulePkg, configured BaseTools and the Win32 GenFw and LzmaCompress tools. The build uses VS 2022 Community and NASM in `%LOCALAPPDATA%\bin\NASM`.
- Python with Capstone and pefile, plus pyfatfs for the emulator tests. The scripts include `toolchain/python` on the import path.
- UEFIExtract NE A76 at `uefitool/UEFIExtract_NE_A76_win64/UEFIExtract.exe`. For emulation, use QEMU with `share/edk2-x86_64-code.fd` under `%ProgramFiles%\qemu`.

```powershell
python -B -m unittest discover -s build/c612-p1v10 -p "test_*.py" -v
python -B build/c612-p1v9/compile.py
python -B build/c612-p1v10/compile.py
python -B build/c612-p1v10/patch_f23f.py
python -B build/c612-p1v10/boot_defaults.py build/c612-p1v10/runs/X99UD4P-F23f-FullLab-U2r2.bin
python -B -m unittest discover -s build/c612-p1v10 -p "test_*.py" -v
python -B build/c612-p1v10/verify_qemu.py
```

The tests use synthetic data and the Python standard library. The second run also checks the local image and the [78-question map](../../docs/f23f/setup-map.csv) against both form packages. The map test targets the recorded U2r2 layout. Re-audit PE offsets if module sizes change. Stop if a step fails. The comparison command checks the three settings and agreement between the two records. The full builder checks the base, extracted modules, IFR scopes, PE checksums, FIT and reserved regions, and writes `runs/verification-summary.txt`. A file left by a failed run does not count as a successful build.

## Check a live boot

Run the [collector](../../probes/Read-Ud4pSetup.py) from an elevated Windows console in the branch root. It reads only `Setup` and `IntelSetup` using `GetFirmwareEnvironmentVariableExW` and checks their lengths. The board test returned 1,260 and 6,093 bytes. It saves the two files in a new ignored directory under `BiosFiles`. Use the directory it prints for the second command, which also works without elevation.

```powershell
python -I -S -B probes/Read-Ud4pSetup.py
python -B build/c612-p1v10/boot_defaults.py BiosFiles/UD4P-NVRAM-YYYYMMDD-HHMMSS
```

The comparison requires UEFI Only for storage and other PCI, and x4x4 for PCIE_3. Check the [remaining settings](../../docs/f23f/dual-u2-boot.md#current-settings-and-image-defaults) separately. Keep raw stores, `UD4PLAB-*.TXT`, extracts and SPI files local. Never import a whole capture as a default profile.

## Build record

The following SHA-256 values identify local files from 2026-12-26. They do not represent a live SPI readback.

| File | SHA-256 |
|---|---|
| Community `X99UD4PMod.F23f` | `4793c4cfab3a757895f38cb20affbe5a6cf77f12ed00a8297fb7b0fbbd4e085b` |
| Control | `40342869e9e7786cecf85620ceb25f06f3e7d9faac1b433187f9f08d508b43dc` |
| Original FullLab | `477bd0db5c09b2ee94c3a99602138c893f42c90b450ee6ca780b7ab6311ce7ca` |
| Superseded FullLab-U2 | `0b27d2de831caea2546a43585d2ab4f54048187c756801866c60d07abf593dc1` |
| FullLab-U2r2 | `bde8e528d6b81a1c4fd7a89e1753a2cab05f3f9cfbf9a175257decf003bb13da` |

U2r2 differs from U2 only within `[0x742FF0, 0x7433E8)`. Independent UEFIExtract reads of the two external stores showed only the storage and PCIE_3 bytes changed.

The board branch reproduced the original control and FullLab files byte for byte. The corrected build left the control unchanged. Relative to the original FullLab, the only changed byte before the DXE volume was `0x200507`. In the decompressed Setup PE, only the two storage default values and the PE checksum changed. Compression grew the Setup file by five bytes, moving the next four files by eight bytes for alignment. Their contents matched the original files exactly.

UEFIExtract reported no new warnings. QEMU ran both PEI probes from read-only flash and passed three OVMF scenarios covering the lab driver, HII persistence, simulated NVMe and USB reporting. Those tests exercise components in emulation. They cannot establish whether the physical board now passes POST after loading defaults with both U.2 drives connected. Use the [bench checklist](../../docs/f23f/dual-u2-boot.md#next-bench-check-and-recovery) for that result.
