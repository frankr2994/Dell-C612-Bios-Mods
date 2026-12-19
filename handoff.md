# Dell Precision T5810 firmware project handoff

**Updated on 2026-12-19. Phase 0 approved. Offline Phase 1 (`build/p1v2/`) approved. Offline Phase 2 (`build/p2v1/`) approved. Offline Phase 3 (`build/p3v1/`) approved. Offline Phase 4 (`build/p4v1/`, `T5810ModInitDxe.efi`) complete and verified. Phase 5 (SPI/BIOS ROM assembly & flashing) is NOT yet authorized — STOP GATE FOR USER REVIEW.** No physical T5810 hardware capture, real runtime variable backups, cold boot measurements, or S3 measurements exist yet. No modified ROM or flash image was produced. Real-hardware writes/apply remain strictly disabled (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`, `T5810_ALLOW_REAL_HW_APPLY == 0`). `build/p1v1/`, `build/p1v2/`, `build/p2v1/`, `build/p3v1/`, and all original ROM/SPI files remain untouched.

## Start here

- **Latest Offline Phase 4 (`build/p4v1/`):**
  - [Phase 4 README](build/p4v1/README.md), [Phase 4 static notes (S3 & OC Lock)](build/p4v1/phase4-static-notes.md), and [SHA-256 manifest](build/p4v1/SHA256SUMS.txt)
  - Early DXE driver package [DxePkg](build/p4v1/DxePkg/): [`DxePkg.dsc`](build/p4v1/DxePkg/DxePkg.dsc), [`T5810ModInitDxe.inf`](build/p4v1/DxePkg/T5810ModInitDxe.inf), [`Include/T5810DxeInternal.h`](build/p4v1/DxePkg/Include/T5810DxeInternal.h), [`ModInitMain.c`](build/p4v1/DxePkg/ModInitMain.c), [`HwOps.c`](build/p4v1/DxePkg/HwOps.c), [`S3Replay.c`](build/p4v1/DxePkg/S3Replay.c), [`OcEngine.c`](build/p4v1/DxePkg/OcEngine.c), [`ReBarHook.c`](build/p4v1/DxePkg/ReBarHook.c), [`HotkeyHook.c`](build/p4v1/DxePkg/HotkeyHook.c), [`X64/MsrSafe.nasm`](build/p4v1/DxePkg/X64/MsrSafe.nasm), and OVMF test harness [`Harness/`](build/p4v1/DxePkg/Harness/)
  - Build and 15-boot QEMU/OVMF suite: [`build.cmd`](build/p4v1/build.cmd), [`compile.py`](build/p4v1/compile.py), [`run.py`](build/p4v1/run.py)
  - Production safety-gated [`T5810ModInitDxe.efi`](build/p4v1/T5810ModInitDxe.efi) (`bin/real/T5810ModInitDxe.efi`): **28,160 B (27.5 KiB)** raw / **6,264 B (6.1 KiB)** EDK2 `LzmaCompress`, SHA-256 `5fd69339b610a17d4ffa333eb700a1107d730cc5007586c49581356dbd021cc4`
  - **Combined Dell DXE FV footprint (`T5810Gui.efi` + `T5810ModInitDxe.efi`):** **142,848 B (139.5 KiB)** raw / **42,524 B (41.5 KiB)** EDK2 `LzmaCompress` (**2.40%** of the 1.69 MiB / `1,775,000 B` Dell DXE FV free space)
- **Offline Phase 3 (`build/p3v1/`, preserved read-only):**
  - [Phase 3 README](build/p3v1/README.md), [SHA-256 manifest](build/p3v1/SHA256SUMS.txt), [GuiPkg](build/p3v1/GuiPkg/), and production [`T5810Gui.efi`](build/p3v1/T5810Gui.efi) (`114,688 B` raw / `36,260 B` LZMA, SHA-256 `ac08079c953a51ef307f573b901fde4a7368e5557757103c8ccee1f0961950b5`)
- **Offline Phase 2 (`build/p2v1/`, preserved read-only, linked directly by Phases 3 & 4):**
  - [Phase 2 README](build/p2v1/README.md), [SHA-256 manifest](build/p2v1/SHA256SUMS.txt), [EC Telemetry Spec](build/p2v1/ec-telemetry-notes.md), [board profile generator](build/p2v1/gen_profile.py), [ConfigLib](build/p2v1/ConfigLib/), and [`T5810ConfigTest.efi`](build/p2v1/T5810ConfigTest.efi) (`b08fb4076da9d1240b1ff4931f1e3dd8bfb62876fd26a2c9360fea3232e1da1f`)
- **Offline Phase 1 (`build/p1v2/`, preserved read-only):**
  - [Phase 1 static analysis addendum](build/p1v2/phase1-static-addendum.md), [v2 README](build/p1v2/README.md), [hardened probe source](build/p1v2/ProbePkg/ProbeMain.c), [`#GP` RDMSR helper](build/p1v2/ProbePkg/X64/MsrSafe.nasm), [SHA-256 manifest](build/p1v2/SHA256SUMS.txt), and production [`T5810Probe.efi`](build/p1v2/T5810Probe.efi) (`28,672 B`, SHA-256 `2c7ebcde3cb4bfb4699ed8add5e1a08febe5c70157ddc9126108901b05d4f185`)
- **Prior Phase 0 / Phase 1 (`build/phase0-A34-v01/`, `build/p1v1/`, preserved read-only):**
  - [Historical SPI report](build/p1v1/Phase0B.md), [verification](build/p1v1/spi-evidence.txt), [NVAR inventory](build/p1v1/nvar-index.csv), [initial static notes](build/phase1-static-notes.md), [Phase 0 report](build/phase0-A34-v01/Phase0.md), [A34 IFR question index](build/phase0-A34-v01/IFR-questions.csv), [FFS index](build/phase0-A34-v01/modules.csv).

## Verified checkpoint

- **SPI & stock A34 identity:** `Dell/freshbios.bin` is the original 16 MiB SPI dump (SHA-256 `f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539`, gitignored). BIOS starts at `800000h`; `8B0000h..end` matches A34. ME manifests report `9.1.45.3000`. Never replace the ME region with the larger PFS update. Preserve MAC, Service Tag, asset, licensing/OA3, DVAR and both NVAR banks.
- **Variable stores:** A34 `IntelSetup` (`165Eh` = 5,726 B, VarStoreId `0x1`) and `Setup` (`3F1h` = 1,009 B, VarStoreId `0x2`) share `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. Custom `T5810ModConfig` uses dedicated project GUID `5810C612-A340-4B2E-9158-10D311C61201`.
- **Cold-boot OC lock & `OcInit` handoff (Phase 4 verified):** `PlatformCpuPolicy` copies `IntelSetup +0x1271` (`C75`, inverted: `0`=Lock On, `1`=Lock Off) to policy byte `+5`; `PpmInitialize` only sets `MSR 0x194[20]` on `ExitPmAuth` (`Bds` step 21) when `policy[5] == 0`. Neither `UncoreInitPeim` nor `OcInit` sets `MSR 0x194[20]`. **No PEI binary patch is required**; keeping `IntelSetup +0x14B3 = 0` and applying OC/FIVR/Power/Ring from Early DXE keeps every override behind the 2-failure Safe Mode watchdog.
- **A34 S3 Boot Script architecture (Phase 4 critical finding):** `S3Save` (`26A2481E-...`) + `BootScriptHide*` (SW SMI `0xD6`/`0xD7`) + `S3Resume` (`EFD652CC-...`, IA32 PEI) support standard `IO`/`MEM`/`PCI`/`PCI2`/`SMBUS`/`STALL`/`INFO`/`POLL` opcodes natively. **Critical constraint:** `S3Resume.efi` executes the entire boot script in **32-bit IA32 protected mode** and its `DISPATCH_2` (`0x09`) handler at `0xFFE190AC` jumps to `DISPATCH` (`0x08`, `0xFFE1909C`), **ignoring `Context`** and calling a 32-bit pointer. Therefore `T5810ModInitDxe` never emits X64 `DISPATCH_2` (`0x09`), instead using `INFORMATION` (`0x0A`), `MEM_WRITE` (`0x02`, PCU RAPL mirror), `PCI_CONFIG_WRITE` (`0x04`, ReBAR), and a verified 37-byte **32-bit IA32 `< 4 GiB` NVS `wrmsr` thunk** registered via `DISPATCH` (`0x08`).
- **FV free-space budgets (never sum):** Physical parent FV `1,360,632` aligned bytes; decompressed Dell DXE FV (`BDB6C5ED`) `1,775,000` bytes (1.69 MiB); main DXE FV (`5C60F367`) `984` bytes. Drivers in Dell DXE FV dispatch before `PciBus::Start()` (`Bds` step 2) and `EndOfDxe`/`ExitPmAuth` (`Bds` step 21).
- **F2 POST routing & EC Telemetry:** `Bds` step 53 calls `AMI_POST_MANAGER_PROTOCOL` (`8A91B1E1-...`) `vtable[0]`; `AMITSE` reads `SimpleTextInputEx` (`0x0C` = F2, `0x16` = F12). `DELL_PWS_EC_PROTOCOL` (`94FBA9BC-...`) read-only methods (`+0x98`, `+0xA0`, `+0xA8`, `+0xD0`) take `(UINT8 Cat, UINT8 SensorIndex, OUT *Val)` with **no `This` pointer** (9 temps `0..8`, 5 non-contiguous fans `0,2,3,4,6`, 0 EC voltages).

## Offline Phase 4 Deliverables & Proofs (`build/p4v1/`)

1. **Static Analysis (`build/p4v1/phase4-static-notes.md`):**
   - Decoded all 20 S3 opcodes in `S3Save.efi` + `S3Resume.efi`; caught IA32-only `S3Resume` execution and broken `DISPATCH_2` (`0x09`) `Context` ignore before writing a line of S3 code.
   - Confirmed `IntelSetup +0x1271 = 1` cleanly prevents `PpmInitialize` from setting `MSR 0x194[20]` with zero PEI patches required.
2. **`T5810ModInitDxe.efi` (`build/p4v1/DxePkg/`) & Size Budget:**
   - `real` (production safety-gated, `T5810_ALLOW_REAL_HW_APPLY == 0`): **28,160 B (27.5 KiB)** raw / **6,264 B (6.1 KiB)** EDK2 `LzmaCompress`, SHA-256 `5fd69339b610a17d4ffa333eb700a1107d730cc5007586c49581356dbd021cc4`.
   - `v4` / `v3` / `unlocked` mocks (gitignored): `33,792 B` raw / `9.0 KiB` LZMA (`9,234 B` / `9,230 B` / `9,238 B`).
   - Combined `T5810Gui.efi` + `T5810ModInitDxe.efi` compressed footprint: **42,524 B (41.5 KiB)** = **2.40%** of Dell DXE FV free space.
3. **Automated QEMU/OVMF Suite (`build/p4v1/run.py`, zero `ASSERT` in `debug.txt`, 15 boots, 130/130 checks PASS):**
   - `real` (`12/12`): Zero HW writes, zero NVRAM/volatile variable writes, zero S3 writes, `AMI_POST_MANAGER_PROTOCOL` untouched.
   - `v4` + `v4-clamp` (`20/20`): PL1/PL2 + Ring verified, v3 TBU gated off, S3 `INFO(1)+MEM(2)+IA32_DISPATCH(1)` (`<4 GiB`, `DISPATCH_2=0`), `ReadyToBoot` clear; invalid FIVR/TBU rejected (`0` HW writes).
   - `v3` (`12/12`): PL1/PL2 + MSR `0x150` Core/Ring/SA offsets readback-verified, Haswell-EP v3 TBU scaffold armed (stock ucode preserved), 4 MSRs queued in IA32 NVS thunk.
   - `unlocked` + `unlocked-clamp` (`19/19`): PL1/PL2 + Ring + 4 FIVR domains + `1225 mV` Core override + ReBAR Auto `16 GiB` + full S3 replay; `-200 mV` rejected by hard `±150 mV` clamp.
   - `rebar` (`22/22`, 3 boots): Blocked (`LOCKED`) when `Setup +0x2A == 0`; capped `256M -> 4G` (`code 12`) when `ReBarTargetSizeCode=12`; `256M -> 16G` (`code 14`) when `Auto (0)` + S3 `PCI_CONFIG_WRITE`.
   - `f2-hook` (`25/25`, 3 boots): Plain `F2` launches `T5810StubGui` via `LoadImage`/`StartImage` & clears watchdog; `Shift+F2` and `F1` enter stock `AMITSE`; missing GUI automatically falls through to stock `AMITSE`.
   - `safemode` (`20/20`, 3 persistent-pflash boots): Boot 1 `att=1`, Boot 2 `att=2`, Boot 3 latches `SafeModeActive=1` and skips OC, FIVR, ReBAR, S3, and `F2` hook (plain `F2` enters stock `AMITSE`).

## GitHub repo hygiene

- Remote: `https://github.com/frankr2994/Dell-C612-Bios-Mods.git` (`main`).
- Audited `.gitignore` strictly excludes all SPI/BIOS dumps (`Dell/`, `*.bin`, `*.rom`, `*.fd`, `*.img`, `*.exe`), machine-specific exports, `decomp/`, `pe/`, `project/`, `DSDT.*`, raw `*.ifr.txt`, `runs/`, `screenshots/`, `toolchain/`, mock/test/harness builds (`build/p1v*`..`build/p4v*`), build logs, `*.png`/`*.ppm`, NDA PDFs, and unrelated Gigabyte X99 / `BIOSData` files. Zero sensitive files are tracked.

## Resume gate

**STOP FOR USER REVIEW BEFORE PHASE 5.** Offline Phases 1–4 are complete and verified. Next authorized step (only after explicit user approval) is:
- **Physical T5810 read-only capture** using `build/p1v2/bin/real/` (`T5810Probe.efi`, cold + S3 resume logs + private `IntelSetup.bin`/`Setup.bin` backups + live EC `0xC9` calibration) and optional read-only GUI inspection using `build/p3v1/bin/real/` (`T5810Gui.efi`), followed by
- **Phase 5 (SPI/BIOS ROM Assembly & Recovery Verification):** Only after matched SPI dumps, physical hardware logs, and explicit user authorization.
