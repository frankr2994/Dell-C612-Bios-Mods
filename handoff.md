# Dell Precision T5810 firmware project handoff

**Updated on 2026-12-19. Phase 0 approved. Offline Phase 1 (`build/p1v2/`) approved. Offline Phase 2 (`build/p2v1/`) approved. Offline Phase 3 (`build/p3v1/`, `T5810Gui.efi`) complete and verified. Phase 4 (`T5810ModInitDxe`) is NOT yet authorized — STOP GATE FOR VISUAL REVIEW.** No physical T5810 hardware capture, real runtime variable backups, cold boot measurements, or S3 measurements exist yet. No modified ROM or flash image was produced. Real-hardware NVRAM writes remain strictly disabled (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`). `build/p1v1/`, `build/p1v2/`, `build/p2v1/`, and all original ROM/SPI files remain untouched.

## Start here

- **Latest Offline Phase 3 (`build/p3v1/`):**
  - [Phase 3 README](build/p3v1/README.md) and [SHA-256 manifest](build/p3v1/SHA256SUMS.txt)
  - Standalone GOP GUI package [GuiPkg](build/p3v1/GuiPkg/): [`GuiPkg.dsc`](build/p3v1/GuiPkg/GuiPkg.dsc), [`T5810Gui.inf`](build/p3v1/GuiPkg/T5810Gui.inf), [`GuiInternal.h`](build/p3v1/GuiPkg/GuiInternal.h), [`Font8x16.h`](build/p3v1/GuiPkg/Font8x16.h), [`GopDraw.c`](build/p3v1/GuiPkg/GopDraw.c), [`Telemetry.c`](build/p3v1/GuiPkg/Telemetry.c), [`GuiApp.c`](build/p3v1/GuiPkg/GuiApp.c), [`X64/MsrSafe.nasm`](build/p3v1/GuiPkg/X64/MsrSafe.nasm)
  - Build, font generator, and QEMU/OVMF visual+functional harness: [`gen_font.py`](build/p3v1/gen_font.py), [`build.cmd`](build/p3v1/build.cmd), [`compile.py`](build/p3v1/compile.py), [`run.py`](build/p3v1/run.py)
  - Production read-only [`T5810Gui.efi`](build/p3v1/T5810Gui.efi) (`bin/real/EFI/BOOT/BOOTX64.EFI`): **114,688 B (112.0 KiB)** uncompressed, **36,260 B (35.4 KiB)** EDK2 `LzmaCompress` (< 300 KiB gate), SHA-256 `ac08079c953a51ef307f573b901fde4a7368e5557757103c8ccee1f0961950b5`
- **Offline Phase 2 (`build/p2v1/`, preserved read-only, linked directly by Phase 3):**
  - [Phase 2 README](build/p2v1/README.md), [SHA-256 manifest](build/p2v1/SHA256SUMS.txt), [EC Telemetry Spec](build/p2v1/ec-telemetry-notes.md), [board profile generator](build/p2v1/gen_profile.py), [ConfigLib](build/p2v1/ConfigLib/), and [`T5810ConfigTest.efi`](build/p2v1/T5810ConfigTest.efi) (`b08fb4076da9d1240b1ff4931f1e3dd8bfb62876fd26a2c9360fea3232e1da1f`)
- **Offline Phase 1 (`build/p1v2/`, preserved read-only):**
  - [Phase 1 static analysis addendum](build/p1v2/phase1-static-addendum.md), [v2 README](build/p1v2/README.md), [hardened probe source](build/p1v2/ProbePkg/ProbeMain.c), [`#GP` RDMSR assembly helper](build/p1v2/ProbePkg/X64/MsrSafe.nasm), [SHA-256 manifest](build/p1v2/SHA256SUMS.txt)
  - [Production v2 EFI](build/p1v2/T5810Probe.efi) (`bin/real/`, 28,672 B, SHA-256 `2c7ebcde3cb4bfb4699ed8add5e1a08febe5c70157ddc9126108901b05d4f185`).
- **Prior Phase 0 / Phase 1 (`build/phase0-A34-v01/`, `build/p1v1/`, preserved read-only):**
  - [Historical SPI report](build/p1v1/Phase0B.md), [verification](build/p1v1/spi-evidence.txt), [NVAR inventory](build/p1v1/nvar-index.csv), [initial static notes](build/phase1-static-notes.md), [Phase 0 report](build/phase0-A34-v01/Phase0.md), [A34 IFR question index](build/phase0-A34-v01/IFR-questions.csv), [FFS index](build/phase0-A34-v01/modules.csv).

## Verified checkpoint

- **SPI & stock A34 identity:** `Dell/freshbios.bin` is the original 16 MiB SPI dump (SHA-256 `f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539`, gitignored). BIOS starts at `800000h`; `8B0000h..end` matches A34. ME manifests report `9.1.45.3000`. Never replace the ME region with the larger PFS update. Preserve MAC, Service Tag, asset, licensing/OA3, DVAR and both NVAR banks.
- **Variable stores:** A34 `IntelSetup` (`165Eh` = 5,726 B, VarStoreId `0x1`) and `Setup` (`3F1h` = 1,009 B, VarStoreId `0x2`) share `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. Custom `T5810ModConfig` uses dedicated project GUID `5810C612-A340-4B2E-9158-10D311C61201`.
- **OC lock & policy:** `PpmInitialize` writes MSR `194h` bit 20 on `D088A413-0A70-4217-BA55-9A3CB65C41B3` (`Bds` step 21). `IntelSetup +1271h` (QID `C75`) uses **inverted polarity** (`0` = lock enabled, `1` = lock disabled). `OcInit` reads `IntelSetup +14B3h` and accesses MSR `150h` in PEI.
- **FV free-space budgets (never sum):** Physical parent FV `1,360,632` aligned bytes; decompressed Dell DXE FV (`BDB6C5ED`) `1,775,000` bytes (1.69 MiB); main DXE FV (`5C60F367`) `984` bytes. Drivers placed in Dell DXE FV dispatch before both `PciBus` (`Bds` step 2) and `EndOfDxe`/`ExitPmAuth` (`Bds` step 21).
- **F2 POST routing:** `Bds` step 53 (`HandoffToTse`) calls `AMI_POST_MANAGER_PROTOCOL` (`8A91B1E1-...`) `vtable[0]`; `AMITSE` reads `SimpleTextInputEx` (`0x0C` = F2 -> Setup, `0x16` = F12 -> Boot Menu). Cleanest hook wraps `8A91B1E1-...` / `SimpleTextInputEx` with a stock Setup fallback key (`Shift+F2` / `F1` / `F10` / `F8`) and Safe Mode bypass.
- **Large BAR / ReBAR:** `PciRootBridge` reads `Setup +0x2A` (0 strips `MEM64_DECODE`, 1 allows uncapped 64-bit GCD allocation); `AcpiPlatform` populates `PCI0._CRS` `FIX8` automatically. Stock `PciBus` has no ReBAR (`0x0015`) code -> ReBAR needs `Setup +0x2A = 1` + a pre-`PciBus` DXE driver in Dell DXE FV.
- **EC Telemetry (`PwsEcDxe` ABI verified):** `DELL_PWS_EC_PROTOCOL` (`94FBA9BC-...`) read-only methods (`+0x98`, `+0xA0`, `+0xA8`, `+0xD0`) take `(UINT8 Cat, UINT8 SensorIndex, OUT *Val)` with **no `This` pointer** (`Cat=2` Temp -> wire `0x03`, `Cat=3` Fan -> wire `0x04`). Precision T5810 exposes 9 temp probes (`0..8`), 5 non-contiguous fans (`0, 2, 3, 4, 6`), and 0 EC voltage probes.

## Offline Phase 3 Deliverables & Proofs (`build/p3v1/`)

1. **Size Gate (`< 300 KiB` LZMA-Compressed) — PASS:**
   - `real` (production write-blocked): **114,688 B (112.0 KiB)** raw / **36,260 B (35.4 KiB)** EDK2 `LzmaCompress` (`36,262 B` Python `lzma`), SHA-256 `ac08079c953a51ef307f573b901fde4a7368e5557757103c8ccee1f0961950b5`.
   - `v4` mock: **125,952 B** raw / **38,598 B (37.7 KiB)** EDK2 `LzmaCompress`, SHA-256 `1558b0263672080c1e850a7be9d2f348e8d0e4969d09104f00fa2b488cf13deb`.
   - `v3` mock: **125,952 B** raw / **38,618 B (37.7 KiB)** EDK2 `LzmaCompress`, SHA-256 `9c56f0bb6e9f5b717d6fcec5096fa455f1e9f09a21f93cb38cf04b02a0e4166d`.
   - `unlocked` mock: **125,952 B** raw / **38,607 B (37.7 KiB)** EDK2 `LzmaCompress`, SHA-256 `89c4140de6710b0e265c6453926bf066db7b8b54579351267c49f5bc119ff6f7`.
2. **Zero-Duplication `ConfigLib` Linking:** `GuiPkg.dsc` links `build/p2v1/ConfigLib/Lib/T5810ConfigLib.inf` directly via `PACKAGES_PATH`; mock profile overrides are supplied cleanly at build time (`-D MOCK_PROFILE=1..3`) with zero edits to `build/p2v1/`.
3. **Full GOP UI, Dual Input, Telemetry & Modals:** Double-buffered `1280x720` renderer (`GopDraw.c`) + 8×16 bitmap font (`Font8x16.h`), `SimpleTextInputEx` + optional `SimplePointer` cursor, `#GP`-guarded MSR + `PwsEc` (`94FBA9BC-...`) + SMBIOS + PCIe + live HII Database enumerator (`Telemetry.c`), 6 tabs (`Dashboard`, `OC & Power`, `Memory & ECC`, `PCIe & Storage`, `Hardware & Fans`, `Raw HII / Fallback`), Right-Hand Control Inspector, `F10` Diff & Commit modal, `F9` OC Profiles & 2-Failure Safe Mode Watchdog modal, and `F1`/`Shift+F2` Stock Setup Fallback preview modal.
4. **Automated QEMU/OVMF Visual & Functional Suite (`build/p3v1/run.py`, zero `ASSERT` in `debug.txt`, 22/22 checks PASS, 16 PNGs visually inspected):**
   - `real`: **4/4 PASS** (3 PNGs) — `1280x720` Dashboard, `F10` Commit hard-blocked (`EFI_WRITE_PROTECTED`), 13 live OVMF HII package lists enumerated.
   - `v4`: **5/5 PASS** (4 PNGs) — `locked-v4` hides 50 unlocked/v3-TBU controls (`20 visible / 50 gated`), `PL1 120W`/`PL2 144W` `Verified`, XMP hidden, `PRE_DXE_MRC_RISK` locked, 9-temp/5-fan Hardware tab verified.
   - `v3`: **3/3 PASS** (2 PNGs) — `locked-v3` exposes 33 conditional v3 TBU + FIVR offset controls (`53 visible / 17 gated`), `C75` inverted polarity verified, `Setup +0x2A` displays `UI GRAYED` (`Setup +0x70=0`) and ReBAR `Unsupported`.
   - `unlocked` (2-boot persistence + Safe Mode cycle): **10/10 PASS** (7 PNGs) — all 70 OC/Power/FIVR controls active, ReBAR 16G GPU detected, `C75` inverted toggle + `T5810ModConfig` ReBAR edit committed & verified in OVMF pflash, Boot 2 simulated 2-failure Safe Mode triggers crimson banner (`apply1=1, apply2=1, apply3=0, safemode=1`), `F9` `[W]` clears Safe Mode & persists cleanly.
   - Interactive local testing command: `python build/p3v1/run.py --interactive unlocked` (also supports `v4`, `v3`, `real`).

## GitHub repo hygiene

- Remote: `https://github.com/frankr2994/Dell-C612-Bios-Mods.git` (`main`).
- Audited `.gitignore` strictly excludes all SPI/BIOS dumps (`Dell/`, `*.bin`, `*.rom`, `*.fd`, `*.img`, `*.exe`), machine-specific exports, `decomp/`, `pe/`, `project/`, `DSDT.*`, raw `*.ifr.txt`, `runs/`, `screenshots/`, `toolchain/`, mock/test builds (`build/p1v*/bin/{smoke,v3,v4,unlocked,gp}/`, `build/p2v*/bin/{v3,v4,unlocked,mock}/`, `build/p3v*/bin/{v3,v4,unlocked,mock}/`), build logs, `*.png`/`*.ppm`, NDA PDFs, and unrelated Gigabyte X99 / `BIOSData` files. Zero sensitive files are tracked.

## Resume gate

**STOP FOR USER VISUAL REVIEW.** Offline Phase 3 (`build/p3v1/`) is complete and verified. Next authorized milestone (only after user approval) is either:
- **Physical T5810 read-only capture** using `build/p1v2/bin/real/` (cold + S3 resume logs + private `IntelSetup.bin`/`Setup.bin` backups + live EC `0xC9` unit/scaling calibration) and optional read-only GUI inspection using `build/p3v1/bin/real/`, or
- **Offline Phase 4 (`T5810ModInitDxe`)** pre-`PciBus` ReBAR + `AMI_POST_MANAGER_PROTOCOL` `F2` hook with fallback key & 2-failure Safe Mode bypass (awaiting explicit user approval).
