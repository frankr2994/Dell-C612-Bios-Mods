# Dell Precision T5810 firmware project handoff

**Updated on 2026-12-19. Phase 0 approved. Offline Phase 1 (`build/p1v2/`) approved. Offline Phase 2 (`build/p2v1/`) complete and verified. Phase 3 (`T5810Gui.efi`) is NOT yet authorized — STOP GATE FOR REVIEW.** No physical T5810 hardware capture, real runtime variable backups, cold boot measurements, or S3 measurements exist yet. No modified ROM or flash image was produced. Real-hardware NVRAM writes remain strictly disabled (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`). `build/p1v1/`, `build/p1v2/`, and all original ROM/SPI files remain untouched.

## Start here

- **Latest Offline Phase 2 (`build/p2v1/`):**
  - [Phase 2 README](build/p2v1/README.md) and [SHA-256 manifest](build/p2v1/SHA256SUMS.txt)
  - [Deterministic board profile generator](build/p2v1/gen_profile.py) -> [generated `T5810BoardProfile.h`](build/p2v1/ConfigLib/Include/T5810BoardProfile.h) (100 curated controls parsed strictly from `IFR-questions.csv`)
  - Reusable EDK2 library package [ConfigLib](build/p2v1/ConfigLib/): [`T5810ConfigLib.h`](build/p2v1/ConfigLib/Include/Library/T5810ConfigLib.h), [`T5810HwCaps.h`](build/p2v1/ConfigLib/Include/T5810HwCaps.h), [`T5810ModConfig.h`](build/p2v1/ConfigLib/Include/T5810ModConfig.h), [`NvramStore.c`](build/p2v1/ConfigLib/Lib/NvramStore.c), [`PolicyEval.c`](build/p2v1/ConfigLib/Lib/PolicyEval.c), [`ModConfig.c`](build/p2v1/ConfigLib/Lib/ModConfig.c)
  - [EC Telemetry Spec (`DellEcIo` / `PwsEc` / `0x910`-`0x911`)](build/p2v1/ec-telemetry-notes.md)
  - Automated OVMF test harness [`T5810ConfigTest.c`](build/p2v1/ConfigLib/Test/T5810ConfigTest.c), [`compile.py`](build/p2v1/compile.py), [`run.py`](build/p2v1/run.py), and production write-blocked [`T5810ConfigTest.efi`](build/p2v1/T5810ConfigTest.efi) (`bin/real/`, 33,280 B, SHA-256 `b08fb4076da9d1240b1ff4931f1e3dd8bfb62876fd26a2c9360fea3232e1da1f`)
- **Offline Phase 1 (`build/p1v2/`, preserved read-only):**
  - [Phase 1 static analysis addendum](build/p1v2/phase1-static-addendum.md), [v2 README](build/p1v2/README.md), [hardened probe source](build/p1v2/ProbePkg/ProbeMain.c), [`#GP` RDMSR assembly helper](build/p1v2/ProbePkg/X64/MsrSafe.nasm), [SHA-256 manifest](build/p1v2/SHA256SUMS.txt)
  - [Production v2 EFI](build/p1v2/T5810Probe.efi) and [removable-media layout](build/p1v2/bin/real/). SHA-256 `2c7ebcde3cb4bfb4699ed8add5e1a08febe5c70157ddc9126108901b05d4f185` (28,672 bytes).
- **Prior Phase 0 / Phase 1 (`build/phase0-A34-v01/`, `build/p1v1/`, preserved read-only):**
  - [Historical SPI report](build/p1v1/Phase0B.md), [verification](build/p1v1/spi-evidence.txt), [NVAR inventory](build/p1v1/nvar-index.csv), [initial static notes](build/phase1-static-notes.md), [Phase 0 report](build/phase0-A34-v01/Phase0.md), [A34 IFR question index](build/phase0-A34-v01/IFR-questions.csv), [FFS index](build/phase0-A34-v01/modules.csv).

## Verified checkpoint

- **SPI & stock A34 identity:** `Dell/freshbios.bin` is the original 16 MiB SPI dump (SHA-256 `f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539`, gitignored). BIOS starts at `800000h`; `8B0000h..end` matches A34. ME manifests report `9.1.45.3000`. Never replace the ME region with the larger PFS update. Preserve MAC, Service Tag, asset, licensing/OA3, DVAR and both NVAR banks.
- **Variable stores:** A34 `IntelSetup` (`165Eh` = 5,726 B, VarStoreId `0x1`) and `Setup` (`3F1h` = 1,009 B, VarStoreId `0x2`) share `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. Custom `T5810ModConfig` uses dedicated project GUID `5810C612-A340-4B2E-9158-10D311C61201`.
- **OC lock & policy:** `PpmInitialize` writes MSR `194h` bit 20 on `D088A413-0A70-4217-BA55-9A3CB65C41B3` (`Bds` step 21). `IntelSetup +1271h` (QID `C75`) uses **inverted polarity** (`0` = lock enabled, `1` = lock disabled). `OcInit` reads `IntelSetup +14B3h` and accesses MSR `150h` in PEI.
- **FV free-space budgets (never sum):** Physical parent FV `1,360,632` aligned bytes; decompressed Dell DXE FV (`BDB6C5ED`) `1,775,000` bytes (1.69 MiB); main DXE FV (`5C60F367`) `984` bytes. Drivers placed in Dell DXE FV dispatch before both `PciBus` (`Bds` step 2) and `EndOfDxe`/`ExitPmAuth` (`Bds` step 21).
- **F2 POST routing:** `Bds` step 53 (`HandoffToTse`) calls `AMI_POST_MANAGER_PROTOCOL` (`8A91B1E1-...`) `vtable[0]`; `AMITSE` reads `SimpleTextInputEx` (`0x0C` = F2 -> Setup, `0x16` = F12 -> Boot Menu). Cleanest hook wraps `8A91B1E1-...` / `SimpleTextInputEx` with a stock Setup fallback key (`Shift+F2` / `F10` / `F8`) and Safe Mode bypass.
- **Large BAR / ReBAR:** `PciRootBridge` reads `Setup +0x2A` (0 strips `MEM64_DECODE`, 1 allows uncapped 64-bit GCD allocation); `AcpiPlatform` populates `PCI0._CRS` `FIX8` automatically. Stock `PciBus` has no ReBAR (`0x0015`) code -> ReBAR needs `Setup +0x2A = 1` + a pre-`PciBus` DXE driver in Dell DXE FV.

## Offline Phase 2 Deliverables & Proofs (`build/p2v1/`)

1. **Privacy Double-Check (`build/p1v1/`):** Audited tracked `nvar-index.csv`, `spi-evidence.txt`, and `Phase0B.md` — **PASS** (zero MAC addresses, Service Tags, Asset Tags, or OA3/MSDM key values present). Updated `.gitignore` for `build/p2v*/` run artifacts, logs, and mock images.
2. **Deterministic Board Profile (`gen_profile.py` -> `T5810BoardProfile.h`):** Parses `build/phase0-A34-v01/IFR-questions.csv` (SHA-256 `d9a47f168297eb5a...`) with zero hardcoded guesses into 100 strongly-typed controls spanning CPU/OC (including all 24 16-bit `XE Ratio Limit` fields `+155Ah..+1588h` and inverted `C75` `+1271h`), Power & Current (`PL1`/`PL2`/Config TDP/`CB0`..`CB2` with `1/8 A` step & Xeon-vs-HEDT `0x0800` gating), FIVR Voltages (all marked `T5810_FFLAG_UNVERIFIED_ENCODING` + hard safety clamps), Memory & ECC (all locked behind `T5810_FFLAG_PRE_DXE_MRC_RISK`), and PCIe/64-bit MMIO/ReBAR (`Setup +0x2A`/`+0x70`/`+0x2B`/`+0x2B9`, `IntelSetup +0x54`/`+0xF71`/`+0xF75`/`+0xF69`/`+0xF6D`/Port 1–3 bifurcation). Every control carries `RequiresHardwareValidation = TRUE`.
3. **Reusable `T5810ConfigLib` (`build/p2v1/ConfigLib/`):**
   - `NvramStore.c`: Dual compile-time (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`) + runtime QEMU TCG safety gate, exact-length load (`0x165E` & `0x03F1`), pre-change backup snapshot, staging with diff tracking, `SetVariable` commit + immediate byte-for-byte readback verify, rollback, explicit inverted-polarity `C75` helpers, read-only protection for `Setup +0x70`, and pre-DXE MRC recovery lock.
   - `PolicyEval.c`: Hardware-first gating across `locked-v4`, `locked-v3`, and `unlocked-v3` archetypes + 6-state evaluator (`Verified`, `Pending`, `Locked`, `Mismatch`, `Unsupported`, `Unknown`).
   - `ModConfig.c`: Versioned IEEE CRC32-checked `T5810ModConfig` struct, 3 named OC profiles (Save/Load/Reset-to-Safe), hard voltage/power/Xeon-current clamps (`±150 mV` FIVR offsets, `<=1350 mV` Core / `<=1300 mV` CLR override, `PL1<=250W`, `PL2<=300W`, Xeon `CB2<=0x07F8`), and persistent **2-consecutive-failure Safe Mode watchdog** (increments before OC/hook apply, triggers `SafeModeActive = 1` on 3rd boot after 2 failures, keeps Safe Mode latched until explicit clear, clears attempt counter on `ReadyToBoot`/Setup).
4. **EC Telemetry Spec (`build/p2v1/ec-telemetry-notes.md`):** Read-only analysis of `DellEcIoDxeDt`, `PwsEcDxe`, `DellAdvSysMgmtDxeDxe`, `DellAdvSysMgmtConfigDxe`, `DxeHwm`, and `DellThermInfoConfigDxe` mapped the complete 4-layer stack:
   - `DELL_EC_IO_PROTOCOL` (`A48E3FDC-...`, 10 methods at RVA `0x4B0`; method `+0x20` `SendCommand` drives `0x910`/`0x911` slots `0x10..0x2F` or proxies via SMM after lock).
   - `DELL_PWS_EC_PROTOCOL` (`94FBA9BC-...`, 30 methods using EC cmd `0xC9`, `Tx={EcCategory, SensorIndex, SubCmd}`): `cat=3` Temperature, `cat=4` Fan/Cooling, `cat=1`/`2` Voltage/Current (PMBus LINEAR11).
   - `DellAdvSysMgmtConfigDxe` (`B773A3E7-...`) defines the exact Precision T5810 inventory: **9 temperature probes** (`CPU 1 - PECI`, `True Ambient`, `Memory Sensor 1/2`, `Hard Drive 1/2/3`, `PCIe 2/4 Graphics`, indices `0..8`) and **5 fan tachometers** (`CPU Fan 1`=EC `0x00`, `Memory Fan Right`=`0x02`, `Memory Fan Left`=`0x03`, `PCI Fan`=`0x04`, `Hard Drive Fan`=`0x06`; PSU/voltage/current EC probe count is `0` on the T5810 SKU).
5. **Automated OVMF Verification (`build/p2v1/run.py`, zero `ASSERT` in `debug.txt`, 219/219 checks PASS):**
   - `real` (production write-blocked, 33,280 B): **18/18 PASS**, SHA-256 `b08fb4076da9d1240b1ff4931f1e3dd8bfb62876fd26a2c9360fea3232e1da1f` (`EFI_WRITE_PROTECTED` confirmed on both `StoreCommit` and `ModConfigSave`; zero NVRAM variables written).
   - `v4` (`locked-v4` mock, 101,888 B): **67/67 PASS**, SHA-256 `3c9707cbf70c8a51581abfc2f2dff29315c153cbe05b45fc5695f85c717ba413`.
   - `v3` (`locked-v3` mock, 101,888 B): **68/68 PASS**, SHA-256 `06aeebebce18c00a0e365e8f07dac7618ddf903715da2f54e61fe2e3aecc6ffa`.
   - `unlocked` (`unlocked-v3` mock, 101,888 B): **66/66 PASS**, SHA-256 `1153472f5df6c399b19db205980b14d022db98647b3a6f6d94484b36ff5d3430`.

## GitHub repo hygiene

- Remote: `https://github.com/frankr2994/Dell-C612-Bios-Mods.git` (`main`).
- Audited `.gitignore` strictly excludes all SPI/BIOS dumps (`Dell/`, `*.bin`, `*.rom`, `*.fd`, `*.img`, `*.exe`), machine-specific exports, `decomp/`, `pe/`, `project/`, `DSDT.*`, raw `*.ifr.txt`, `runs/`, `toolchain/`, mock/test builds (`build/p1v*/bin/{smoke,v3,v4,unlocked,gp}/`, `build/p2v*/bin/{v3,v4,unlocked,mock}/`), build logs, NDA PDFs, and unrelated Gigabyte X99 / `BIOSData` files. Zero sensitive files are tracked.

## Resume gate

**STOP FOR USER REVIEW.** Offline Phase 2 (`build/p2v1/`) is complete and verified. Next authorized milestone is either:
- **Physical T5810 read-only capture** using `build/p1v2/bin/real/` (cold + S3 resume logs + private `IntelSetup.bin`/`Setup.bin` backups + live EC `0xC9` unit/scaling calibration), or
- **Offline Phase 3 (`T5810Gui.efi`)** GOP graphical configuration & telemetry dashboard linking directly against `build/p2v1/ConfigLib/` (awaiting explicit user approval).
