# GA-X99-UD4P F23f Full-Boat Lab & Control Image Suite (`build/c612-p1v10`)

Builds and offline-verifies two 16 MiB SPI images based on [X99UD4PMod.F23f](../../BiosFiles/X99UD4P_Complete%20(1)/X99UD4PMod.F23f) (which already includes `ReBarDxe`, `NvStrapsReBar`, Intel ME `9.1.40.1000`, RST `14.8.2.2397`, Intel LAN `6.6.04`, and `0x406F1` microcode `0x0B000041` dated `2024-02-16`):

1. **`runs/X99UD4P-F23f-PeiProbe.bin` (Control Image):**
   - Base `X99UD4PMod.F23f` (keeps `0x406F1` rev `0x0B000041` in FIT/PEI) + `V4PeiProbe` XIP PEIM in `FV_BB` `APRIORI` slot #12 (`0xFFD43EE4`). Zero DXE, Setup, or policy changes.
2. **`runs/X99UD4P-F23f-FullLab.bin` (Full-Boat 6-Pillar Lab Image):**
   - **Pillar 1 — FIT/PEI `0x406F1` Relocation + Toggleable DXE Late-Load (`0x0B000041`):**
     - Removes `0x406F1` (`0x0B000041`, `0x8C00` B at `0x00D335C0`) from the PEI microcode FFS `17088572-377F-44EF-8F4E-B09FFF46A070`, compacts `0x406F0` (`0x7C00` B) down to `0x00D335C0`, `0xFF`-fills `0x00D3B1C0..0x00D43DBF`, preserves `MPDT` at `0x00D43DC0`, updates FIT slot `[3]` → `0xFFD335C0`, retires FIT slot `[4]` to `Type 0x7F` (`16 × 0xFF`), sets `C_V=1` (`0x80`) and checksum `0xD9` (`sum == 0x00`).
     - Places the exact `0x8C00`-byte `0x0B000041` microcode (`CRC32 0xAF0F71BD`) in a dedicated DXE `FREEFORM` RAW FFS (`5A4F6F10-F23F-4B41-9A01-202612260041`, `Ud4pUcode406F1` @ `0x008906A0`), invisible to FIT, PEI, `CpuMpDxe`, and `MicrocodeUpdate` SMM.
     - **Default = Microcode ON:** `UD4PModDxe` captures a read-only DXE Rev-0 snapshot, runs any enabled rev-0 experiments, then validates and late-loads `0x0B000041` onto all enabled logical processors via `MSR 0x79` (`BSP` + serialized `AP`s) and captures a post-load snapshot before OS boot.
   - **Pillar 2 — `V4PeiProbe` Pre-DRAM / Pre-`RST_CPL1` XIP PEIM (`FV_BB` `APRIORI` #12):**
     - Rebased with EDK2 `GenFw` to `0xFFD43EE4` (0 static writes to XIP flash). Captures `#GP`-guarded `RDMSR 0x61E`, 26 MSRs, `BIOS_RESET_CPL`, `CAPID0..6`, `VCU 1F.0`, `UBOX`, `MEI/LPC`, 15 read-only `0x150` OC mailbox queries, and Grantley B2P `0x05`/`0x87` both **Pre-DRAM / Pre-`RST_CPL1`** and **Post-DRAM** into checksummed HOB `7A4E9C21-3F8B-4D62-91E4-5C2B8A17D063`.
   - **Pillar 3 — `PlatformCpuPolicy` RDIMM C-State Fix (`76A7B4FC-...` @ `0x0086C1B8`):**
     - Patches `RVA 0x081B..0x08A8` (same PE size, PE checksum verified, Capstone verified) so that when RDIMMs are detected (`RecordA[0x19D] != 0`), `Auto (0)` still safely converts to `Disabled (1)` (matching F23c/F23f's XMP branch), while explicit `Enabled (2)` for `C3` (`Setup[0xAB]`) or `C6/C7` (`Setup[0xAC]`) is **respected** (allowing `MONITOR/MWAIT` at `IntelSetup[0x7D]` to enable when explicitly chosen).
   - **Pillar 4 — Length-Preserving Setup & Platform IFR Visibility Unlocks:**
     - `Setup` (`899407D7-...` @ `0x00820538`): unhides M.I.T. **Host/PCIe Clock Frequency** (`Q 0x000E`), **Processor Base Clock (Gear Ratio)** (`Q 0x000F`), and **Spread Spectrum Control** (`Q 0x0010`) by patching `EQ_ID_VAL(0x0354 == 0)` → `EQ_ID_VAL(0x0354 == 0xFFFF)` while keeping `GRAY_OUT_IF` manual-mode rules, defaults, and callbacks intact.
     - `Platform` (`ABBCE13D-...` @ `0x0086D170`): unhides **Form `0x0385` (`CPU HWPM State Control` / `Enable CPU Autonomous Cstate` `IntelSetup[0x177F]`)** and its `REF` by patching `NOT(EQ_ID_VAL(0x136D == 2))` → `TO_BOOLEAN(EQ_ID_VAL(0x136D == 0xFFFF))` (`EFI_IFR_TO_BOOLEAN_OP = 0x4A`, always `FALSE`).
   - **Pillar 5 — `UD4PModDxe` Interactive `F9` Lab Menu & Safety Engine (`6D4F23F0-...` @ `0x008992E0`):**
     - Press **`F9`** during the 2-second `[UD4P F23f FullLab]` ReadyToBoot banner (never interferes with `Del` Setup, `F12` Boot Menu, or `End` Q-Flash).
     - **Controls & Keys:**
       - `[1]` Toggle Microcode Late-Load: `ON (0x0B000041 Safe Default)` ↔ `OFF (Rev-0 UEFI Diagnostic Only)`
       - `[2]` Toggle Rev-0 `MSR 0x1AC[63]` Selector Test (`OFF` / `ON`, reversible)
       - `[3]` Cycle Rev-0 Uncore (`MSR 0x620`) Max Target (`0=OFF` / `28` / `30` / `32` / `36`)
       - `[4]` Cycle `MSR 0xE2[16]` Autonomous C-State (`KEEP` / `OFF` / `ON`, applied across all LPs if unlocked)
       - `[5]` Cycle `MSR 0xE2[2:0]` Package C-State Limit (`KEEP` / `C0/C1 [0, BDF8-safe]` / `C2 [1]` / `C6 [3]`)
       - `[6]` Cycle POST Banner Wait (`2s` / `5s` / `0s`)
       - `[7]` Toggle Auto-Export USB Report on Boot (`OFF` / `ON`)
       - `[L]` Load `0x0B000041` microcode **live right now** across all threads (and refresh Post-uCode diff)
       - `[T]` Run live interactive tests (`0x150` OC mailbox, `0x1AC[63]` pulse, `0x620` ceiling probe, `APERF/MPERF`)
       - `[E]` Export full 3-stage report (`UD4PLAB-###.TXT`) to a removable writable FAT32 USB drive
       - `[S]` Save settings to CRC32-verified NVRAM (`Ud4pLabConfig`) · `[D]` Safe Defaults · `[R]` Warm Reboot · `[Enter/Esc]` Continue Boot
     - **Built-in Safeguards:**
       - **2-Failure Safe Mode Watchdog:** Armed in NVRAM only when non-default experiments/rev-0 mode are enabled, disarmed on healthy `ReadyToBoot`. Two consecutive failed boots latch Safe Mode, skip all experimental writes, and force `0x0B000041` late-load ON.
       - **Red Rev-0 Safety Gate:** If continuing boot while `0x406F1` is at `MSR 0x8B == 0`, blocks with an explicit red warning offering `[L]` Load `0x0B000041` immediately, `[C]` Continue to UEFI USB probe at Rev 0, or `[M]` Return to Lab Menu.
   - **Pillar 6 — Native Gigabyte BIOS Setup Menu (`Peripherals` → `PCIe Slot Bifurcation & Status`) + `PCIE_3 = x4x4` Default:**
     - Publishes a standard UEFI HII FormSet (`6D4F23F0-B1F0-4A10-9B01-202612260002`, `ClassGuid = EFI_HII_PLATFORM_SETUP_FORMSET_GUID`) automatically picked up by Gigabyte's `AMITSE` `DynamicPageCount` engine and placed inside the normal **`Peripherals`** tab (both HD GUI and `F2` Classic Setup).
     - Live hardware scanner (`BifurcHii.c`, 0 `OUT` instructions) inspects every CPU0 PCIe root port (`PCIE_1`/`PCIE_4` `00:03.0..3`, `PCIE_2` `00:02.0..3`, `PCIE_3` `00:01.0..1`) plus PCH `00:1C.x` slots, showing negotiated link width/gen, unsplit vs empty status, exact NVMe model strings via read-only Admin Identify Controller (`CNS=1`), `ComponentName2` controller names, and PCI `VID:DID`.
     - Provides native BIOS dropdowns (`OneOf`) directly under each slot for **`PCIE_1 / PCIE_4` (`IOU1`, `IntelSetup[0x0535]`)**, **`PCIE_2` (`IOU0`, `IntelSetup[0x0531]`)**, and **`PCIE_3` (`IOU2`, `IntelSetup[0x0539]`)**, backed by `EFI_HII_CONFIG_ACCESS_PROTOCOL` (`ExtractConfig`/`RouteConfig` with strict `0x17CD`-byte `IntelSetup` read-modify-write & full readback verification on `F10` Save & Exit).
     - Bakes `PCIE_3` (`IOU2`, `IntelSetup[0x0539]`) default to **`0x00` (`x4x4`)** in both `NVAR StdDefaults` (`0x200BF7`) and `Platform` IFR (`Q 0x0219`) so `Load Optimized Defaults` and CMOS clears keep dual U.2 NVMe drives enumerated automatically.

## Verified Build & Image Hashes

| Artifact | Size | SHA-256 |
|---|---:|---|
| Input base `X99UD4PMod.F23f` | `16,777,216 B` | `4793c4cfab3a757895f38cb20affbe5a6cf77f12ed00a8297fb7b0fbbd4e085b` |
| `bin/UD4PModDxe.efi` (production, Capstone audited: 1 `RDMSR`, 1 OCMB-read `WRMSR`, 1 allowlisted-lab `WRMSR`, 0 `OUT`) | `56,832 B` | `39c77e5690a1159bccd1f7ea323b472ea5c67cca1e4405213b9d7024350edb46` |
| `runs/UD4PModDxe-Fixture.efi` (QEMU/OVMF fixture, 0 `WRMSR`, 0 `OUT`) | `55,296 B` | `87e1409e35088dec9aee35a983ad57ccd4b1022c4145cedafdbb2e3e95df4300` |
| `runs/X99UD4P-F23f-PeiProbe.bin` (Control image) | `16,777,216 B` | `40342869e9e7786cecf85620ceb25f06f3e7d9faac1b433187f9f08d508b43dc` |
| `runs/X99UD4P-F23f-FullLab.bin` (Full-Boat 6-pillar image) | `16,777,216 B` | `477bd0db5c09b2ee94c3a99602138c893f42c90b450ee6ca780b7ab6311ce7ca` |

## Offline & Live QEMU/OVMF Verification Results

1. **Capstone binary audit:** Production `UD4PModDxe.efi` has 0 port `OUT`, 1 `RDMSR`, 1 assembly-allowlisted `0x150` read-only `WRMSR`, and 1 assembly-allowlisted lab `WRMSR` (`0x079`/`0x08B(0)`/`0x0E2`/`0x199`/`0x1AC`/`0x1AD`/`0x1AE`/`0x620`).
2. **`UEFIExtract NE A76` full extraction & re-verification:** 0 new warnings vs. base `X99UD4PMod.F23f` on both images; `0x406F1` microcode verified strictly isolated in `5A4F6F10` (`Ud4pUcode406F1`); re-extracted `PlatformCpuPolicy`, `Setup`, and `Platform` pass PE checksum, Capstone disassembly, and full balanced IFR walk; Descriptor/ME/NVRAM (`0x0..0x280000`), `MPDT`, `Startup AP (0xFFD000)`, and `VTF (0xFFDBB8)` are byte-identical.
3. **Live QEMU Q35 Read-Only PFLASH XIP PEI (`verify_qemu.py`):** Both `X99UD4P-F23f-PeiProbe.bin` and `X99UD4P-F23f-FullLab.bin` executed `V4PeiProbe` XIP at `0xFFD43EE4` (`EP=0xFFD441E7`) through Stage 0 (Pre-DRAM CAR) → HOB migration → Stage 1 (Post-DRAM RAM) with Ring-0 `#GP` recovery verified on `0x83F` & `0x61E`.
4. **Live x64 OVMF DXE (`verify_qemu.py`):** Verified Fixture Boot 1 (default `0x0B000041` late-load, `F9` menu, Live Test, toggle Microcode OFF, NVRAM save, USB `UD4PLAB-000.TXT` export), Fixture Boot 2 (NVRAM Microcode=OFF persistence + Red Rev-0 Safety Gate `[L]` live load), and Production Boot (`#GP` guard OK, non-`0x406F1` safely skipped, `F9` menu & USB export).

## Pre-Flash & First-Boot Bench Procedure

1. **DualBIOS protection first:** Verify **`B_BIOS`** holds clean stock **F23c** (test booting from `B_BIOS` via `BIOS_SW` if not recently verified) and keep a full backup of your current `M_BIOS`.
2. **Flash `M_BIOS` ONLY** (never overwrite `B_BIOS`):
   - *Recommended sequence:* Test `runs/X99UD4P-F23f-PeiProbe.bin` first if you want a stock-microcode F23f control, or flash `runs/X99UD4P-F23f-FullLab.bin` directly to `M_BIOS`.
3. **First boot on `FullLab` (default safe settings: Microcode ON, all experiments OFF, `PCIE_3 = x4x4`):**
   - Enter BIOS Setup (`Del`), run `Load Optimized Defaults` if needed, and **under `BIOS Features` set `Storage Boot Option Control = UEFI Only`** (critical for dual Intel DC P4510 U.2 NVMe drives — factory default `Legacy Only` causes a splash-screen hang when the U.2 Option ROMs load).
   - Verify **`Peripherals` → `PCIe Slot Bifurcation & Status`** shows your detected slots and **`PCIE_3 = x4x4`**, set **Uncore Ratio = Auto** (recovers `28×`), and verify M.I.T. **Processor Base Clock (Gear Ratio)** is visible.
   - Plug in a FAT32 USB stick, press **`F9`** at the `[UD4P F23f FullLab]` POST banner, inspect the live **PEI Pre-`RST_CPL1` `0x61E`**, **DXE Rev-0**, and **DXE Post-`0x0B000041`** diff right on screen, and press **`E`** to export `UD4PLAB-000.TXT` to your USB stick.
   - Press `Enter` to continue cleanly into Windows at microcode **`0x0B000041`** across all 32 logical processors (verified live on GA-X99-UD4P: `SMBIOSBIOSVersion = F23f`, `Previous Update Revision = 0x0B000041`, all 3 NVMe drives online).
4. **Testing Rev-0 / C-States / Uncore / Selector afterward (one variable at a time):**
   - **Autonomous C-State / RDIMM C6 test (Windows-safe at `0x0B000041`):** In `F9` menu set `[5] Pkg C-Limit = C0/C1 (0, BDF8-safe)` and `[4] AutoCstate = ON` (or enable C6/C7 in BIOS Setup with `Pkg C-Limit = C0/C1`), save (`S`), reboot, and verify hardware `C6% > 0` and `Pkg C6% = 0` in ThrottleStop!
   - **Pure Rev-0 UEFI Diagnostic test:** In `F9` menu set `[1] Microcode Late-Load = OFF`, save (`S`), reboot to your `V4DeepSweep` / `V4TurboTest` UEFI USB (never boot Windows while at rev 0 — press `C` at the red gate for UEFI USB, or `L` to load `0x0B000041` on the spot).

## Rebuild & Re-Verify Offline

```powershell
python -B build/c612-p1v10/compile.py
python -B build/c612-p1v10/patch_f23f.py
python -B build/c612-p1v10/verify_qemu.py
```
