# Dell Precision T5810 firmware project handoff

## 2027-01-01 · Generic unlocked-CPU overclocking & board reliability fixes

Removed CPU-model and 6-core hardcoding from the Setup 3.5 GUI and implemented generic unlocked Haswell-EP (`0x306F2`) / Broadwell-EP (`0x406F1`) overclocking and A34 hardware safety fixes across `p3v5`, `p4v5`, and `a34-components` while keeping the 240-byte `0x0202` `T5810ModConfig` ABI and write-locked production defaults (`ACTIVE=0`, `F2_HOOK=0`):

- **Generic unlocked OC (`p4v5` + `p3v5`):** `OcEngine.c` now applies `CoreMaxOcRatio` dynamically across detected active cores (`MSR 0x35[31:16]`) via `MSR 0x1AD`/`0x1AE`/`0x1AF` + PCU semaphore (`0x1AF[63]` on Haswell-EP, `0x1AC[63]` on Broadwell-EP), `CurrentLimitRaw` (`MSR 0x601`), and `SvidVccinOverrideMv` (`MSR 0x150` Cmd `0x12/0x13`), all under the 2-failure Safe Mode watchdog and S3 IA32 replay (table bumped to 32 entries). FIVR Cmd `0x11` now preserves/synchronizes bits `[7:0]` (`MaxOcRatio`) on Core (`0`) and Ring (`2`). `BenchRatios.h` and F9 profile controls work generically for any unlocked CPU core count without `E5-1650 v3` string or 6-core checks.
- **A34 hardware fixes:** Replaced hardcoded `0x8FF0F0E8/EC` S3 RAPL MMIO writes with dynamic Grantley `CpuCsrAccess` + ACPI `MCFG`/`MSR 0x300` resolution (`0xDFFF00E8/EC` on T5810 A34) plus live MMIO mirror sync in active builds. Replaced `CpuArch->RegisterInterruptHandler` `#GP` hooks in both `p4v5/HwOps.c` and `p3v5/Telemetry.c` with a private temporary-IDT `#GP` guard (preserving `wrmsr=0, rdmsr=1` in `T5810Gui.efi` `.text`). Added an `EndOfDxe` re-apply callback to beat `PpmInitialize` dispatch order and refresh the IA32 NVS S3 thunk in-place. Decoupled pre-enumeration ReBAR absence from blocking CPU OC, fixed non-monotonic PCIe ExtCap walks + unenumerated root-port ReBAR probing with `EndOfDxe` bus fixup, hooked `ConInEx->ReadKeyStrokeEx` early for A34 POST polling with `ReadyToBoot` cleanup, filtered `raw=0` EC temperature reads, restored GOP mode in `FbFree()`, added F10 `[R]` warm reboot, fixed `RuntimeChecks.h` include path, and wired `ACTIVE`/`F2_HOOK` DSC build flags (default `0`).
- **Verification:** `p4v5` passed all 44 OVMF boots (0 failures, 0 ASSERTs); `p3v5` passed 74/74 checks (`run.py`), 4/4 (`test_1650.py`), and 3/3 (`test_recovery.py`); `ACTIVE=1` and `F2_HOOK=1` targets compiled cleanly; 13-volume audit, `test_components.py` (5/5), and `test_bench.py` (6/6) passed.

| Local write-locked output | SHA-256 |
|---|---|
| Setup 3.5 GUI (`T5810Gui.efi`, 1,205,760 B / 225,817 B LZMA) | `6a6dc135bad0031838c0d8daeac92a28709e22dcb854ac54d2e06b793ded4c7f` |
| ModInit (`T5810ModInitDxe.efi`, 37,888 B / 9,051 B LZMA) | `ecec5aeba49f4e35b00c5d72404e60bd478995c27d13cad16867d038d24ebbec` |
| NVMe (`T5810NvmExpressDxe.efi`, 34,304 B / 15,498 B LZMA) | `81fcdcded2a988bd87f73b418e51e3fffdde303386330aae95ad26bf6bb88c89` |
| Stock-CPU offline region (`A34-Setup35-StockCPU-WriteLocked-OFFLINE.region`) | `8efb67e86cea607d1f856b83be3d565636248384888f2c52835cb85e37807bd0` |

## 2027-01-01 · E5-1650 v3 turbo ratio ordering

The [benchmark editor](build/p3v5/GuiPkg/BenchRatios.h) keeps the selected row and adjusts only conflicting neighbors while editing. Raising 6C to 48× lifts the lower ratios above it. A pre-existing 49× 1C limit survives. Lowering 3C to 47× also lowers any 4C through 6C limits above 47×. Enter stages the draft, Esc discards it and R returns it to Auto. The saved-table validator remains in place for imported data.

The write-locked GUI is `f5e6760e98f0673dbc172b3b4647ea37c4f919ab331b4d05728fa91d94396f2a`. The local stock-CPU offline region is `7caf627d43a813f43318f09173dde951fb7f98e2a3341bb7db97ea8425ddfd70`. Both DXE binaries are unchanged. The 13-volume audit and five component tests passed. The previous local build is in `build/a34-components/out/pre-ratio-order-40f91744`. This remains a VM-only editor.

## 2027-01-01 · Voltage entry and shared DXE validation

The owner requested removal of project-imposed voltage limits. [Setup 3.5](build/p3v5/README.md#voltage-entry) and [ModInit](build/p4v5/README.md) now use the same generated ConfigLib. The original p2v2 package stays frozen. Native voltage fields keep the A34 IFR ranges and dependencies. F9 profile values must be representable in the OC mailbox. No additional voltage ceiling or implicit saturation is applied. The old software limits no longer apply to the active T5810 build. All voltage defaults remain Auto. Physical write, thermal, current, power and recovery policy did not change.

The six E5-1650 v3 virtual boots cover direct millivolt entry and recall of 48× on all six active-core rows with a 1,450 mV core override. The driver passed 499 checks in 44 boots, including mock voltage readback. The 13-volume factory-region audit and five component tests passed. The prior GUI and factory region are preserved in `build/a34-components/out/pre-voltage-aa402aa2`. No owner image was built or flashed. Live ratio application and loaded voltage remain unverified.

| Local write-locked output | SHA-256 |
|---|---|
| Setup 3.5 GUI | `40f917442107eda4e5d1ed1e105361ff08c9fea219fe19ea4220da0bdf15b18e` |
| ModInit | `db9db8f964af6758355585c75032f7193b20372075ca76a2222f0faaf69f2022` |
| Stock-CPU offline region | `ea671c60583d3b9ad341fe271e63d1d80bd00760c84c1096ff62121b4500b15d` |

## 2027-01-01 · Historical E5-1650 v3 benchmark recovered

The owner's March 2022 SCEWIN and XTU run reported 4.8 GHz average turbo and a 92.9% CPU score. The owner confirmed an all-core configuration at a 1.45 V core setting. Actual load voltage, sustained effective clocks and the complete XTU profile remain unknown. The [benchmark record](docs/e5-1650-v3-benchmark.md) separates the historical subtests from the December 2026 saved A34 limits. Preserve runtime XTU control during reproduction. The read-only analyzer distinguishes saved power requests from MSR 0x610 readings.

## 2027-01-01 · E5-1650 v3 short benchmark preview

[Open the six-core VM](build/p3v5/Preview-1650.cmd) and press **B**. The session can stage one synchronized ratio or six limits by active core count. **F10 → T** queues a single virtual session. Both the physical GUI and the offline region remain write-locked. Preserve stock early microcode and the original FIT. Do not flash this build.

The write-locked GUI SHA-256 is `aa402aa23d39291d110f5424e25be6354dde93b8c07106ec6b8dffc30921093d`. The [offline integration](build/a34-components/README.md) with the existing p4v5 pair passed all 13 volumes and five component tests. Its factory region SHA-256 is `1cbf34508da4836c8f220bc1b64295db8d040da7f20edf9f15ab29e28228cd27`. The previous local region and GUI have private backup copies in `build/a34-components/out/pre-1650-623001d7`. All 70 existing GUI checks, the four six-core preview boots, three recovery boots and five synthetic bench tests passed.

The [bench record](docs/e5-1650-v3-benchmark.md) separates the December 24 saved settings from missing live evidence. Next is a complete stock A34 probe v4 capture. The [read-only analyzer](build/a34-components/bench.py) accepts an optional ratio preview. Physical unlocked core programming, loaded clocks, benchmark results, recovery and S3 remain unverified. The existing hardware checkpoint still applies.

## 2026-12-27 · Classic setup preview

Use [Preview-Classic.cmd](build/p3v5/Preview-Classic.cmd) for the interactive local unlocked-v3 fixture. The classic layout uses the owner's 1024×768 Gigabyte frame and proportional type, starts at M.I.T., and opens value lists with Enter. F2 retains the detailed inspector. Other GOP sizes retain the earlier dashboard. See [build requirements](build/p3v5/README.md) for local assets. Never package the private artwork or the resulting binaries for release.

All 62 QEMU checks and 5 component tests passed. The updated production GUI is write-locked. The local offline stock-CPU region has SHA-256 `81d0b1733bd365e83b097207e3aa114bc8739b7410256c529e62568c7a20502e` and passed the 13-volume audit. The physical checkpoint below still applies.

## 2026-12-27 · Setup 3.5 and component experiments

The [Setup GUI](build/p3v5/README.md) and [offline component builds](build/a34-components/README.md) live on `feature/t5810-setup`. The GUI passed 59 QEMU checks across four profiles. F8 exports a PCI report and F12 exports a screenshot to a single removable FAT32 volume. The newly packed 8 MiB factory region uses the write-locked p4v5 pair with the new GUI and original early CPU store. It has no active F2 interception. The last active WithTBU experiment remains p5v5.

The separate CPU-only trials replace either 306F2 or 406F1. Do not combine them. Together they exceed the available space by 1,024 bytes. Five component tests passed, including independent A76 parsing of each standalone CPU trial. No owner merge, flashing, publication or physical apply. The 58-row component inventory remains at `7a3363c705f1e483c3c12e1fff7521dffe01185d:docs/firmware/x99-c612-update-list.csv`, alongside the update review and version evidence.

**Next physical checkpoint** — The December 24 v3 capture ended INCOMPLETE with 12 enumerated CPUs and 0 guarded samples. Its Setup, IntelSetup and BifurcationData backups were individually verified. Use [probe v4](build/c612-p1v4/README.md) on stock A34 for the missing readings. Run `python -B build/a34-components/bench.py <capture-folder>` to validate and preview settings locally. Do not commit capture files. The v4 probe supersedes the older v3 launch instruction below.

The complete seven-tab styling, effective slot splits, GPU resource allocation and resume, physical write paths, recovery trials, fan policy and hardware tuning still need work. Keep the stock fallback and the locked-v3 versus unlocked-v3 distinction.

## 2026-12-24 · T5810Probe v3 single-launch collector, offline

[Instructions](build/c612-p1v3/README.md) · [Source and local EFI manifest](build/c612-p1v3/SHA256SUMS.txt) · [Private capture decoder](build/c612-p1v3/decode.py). For stock T5810 A34, use **v3** in place of the older p1v2, shared C612Probe and V4TurboProbe launch sequence. The frozen p1v2 application could unregister a prior firmware #GP handler. The replacement uses a per-CPU private IDT and verifies restoration. Other boards and prior packages are unchanged.

- Local `build/c612-p1v3/bin/t5810/T5810Probe.efi` and equivalent removable-media copy, 60,416 B, SHA-256 `2c926ee03566f5a1dee588592ea95d3aaec5d0393caced044393b98581c86c8f`. Eleven Q35/OVMF cases passed, including synthetic v3/v4, wrong-board/BIOS and invalid-size refusal, a 32-thread fixture and fixed-USB refusal. No firmware ASSERTs. One guarded RDMSR site, no WRMSR or port OUT.
- Keep the entire numbered `T5810-000` style folder private. Includes a combined log and verified raw Setup and IntelSetup backups, with conditional BifurcationData and ModConfig backups. The offline decoder maps all 5,379 A34 IFR questions and marks missing values unavailable.
- **Stop before physical execution pending bench approval and recovery verification.** One preboot snapshot cannot verify real S3 resume, OS state, external SPI recovery or flash readiness. No BIOS images, write gates or deployment permissions changed.

## 2026-12-22 · V4TurboProbe v1 offline

[Read-only X64 probe, build and tests](build/c612-p1v2/README.md) · [Manifest](build/c612-p1v2/SHA256SUMS.txt) · [Turbo and strap evidence](docs/firmware/xeon-v4-turbo-and-cpu-strap-evidence.md). Standalone targets require `--board ud4p` (Gigabyte GA-X99-UD4P F23c), `--board t5810` or `--board t7810` (Dell A34). Keep EFI, guest images and numbered `V4P-xxx.TXT` captures private. **Stop before physical execution, ROM assembly or deployment pending review and the existing hardware prerequisites.**

- 10 Q35/OVMF boots, 56 logical CPU samples and zero ASSERTs. Includes a 32-thread virtual UD4P test, two-package T7810 topology, isolated synthetic decoders and wrong-size store rejection. Full native readings, F23c HOB interpretation, actual turbo limits and effective strap behavior await physical validation.
- Production `bin/<board>/V4TurboProbe.efi` and matching removable-media copies passed the executable audit. UD4P SHA-256 `689f37f1401adff8c3b0cc8801193d2be0421d5636a35ef9b394974b7afc934e`, T5810 `47a8d8b90872a9196dda518f8e40a792aa3a41ba972ebbf2a3a1454859ecce7a`, T7810 `6fa34e915917fcb2021e8afa6435c22e1118507b8d085b3314bc926b8c7bb206`.


## 2026-12-21 · Shared C612 boot diagnostics and one-shot Setup

**STOP for owner review before `build/c612-p5v2/` ROM packing or any physical deployment.** This milestone adds board-isolated boot diagnostics and next-boot state, the DXE flight recorder, and the GUI’s F7 viewer, F8 removable FAT32 export and F10 reboot menu. It extends the frozen `f035cc8` baseline in new versioned packages. [ConfigLib](build/c612-p2v2/README.md) · [GUI](build/c612-p3v2/README.md) · [DXE and footprint](build/c612-p4v2/README.md).

- Production NVRAM, apply and F2 gates remain at zero. F7/F8 use the live protocol in write-locked production. The volatile mirror and one-shot NextBoot state are exercised in OVMF mocks. F8 exports only to removable writable FAT32 USB media and includes private raw variables when available.
- Persistent guest pflash covers repeated diskless custom Setup entry, stock Setup, normal boot and the Safe Mode override. T7810 retains NoTBU and suppresses the custom IA32 S3 thunk on two populated packages. Physical dispatch, USB/EC behavior and S3 restoration remain bench evidence items.
- OVMF passed 967 ConfigLib checks over eight boots, 264 GUI checks over 17 boots, and 1,259 DXE/NVMe checks over 102 boots. All 127 boots completed with zero ASSERTs. T7810 production totals 299,008 B raw PE and 87,609 B individual EDK2 LZMA. Projected free space is 1,475,688 B in Dell DXE and 1,272,951 B in the physical parent.
- Keep all build EFI files, screenshots, test runs and USB captures private. The release audit checks source and local EFI manifests. Stage 5A remains the latest assembled firmware milestone.

## 2026-12-21 · Shared C612 Turn 3 offline Stage 5A NoTBU

**STOP for owner review before physical execution, flashing, or Stage 5B/5C gate changes.** Both T7810 and T5810 private 16 MiB and exact 8 MiB outputs passed repeat-build, independent A76, FV checksum and payload verification. All five early microcodes, FIT, ACM, PEI, eight pads, Main DXE contents and owner regions are preserved. Native write/apply/F2 gates remain zero.

- [T7810 NoTBU verification and T5810 parity](build/c612-p5v1/T7810-NoTBU-Verification.md). Both boards rejected 15/15 corruption fixtures. The T7810 Dell DXE and physical parent have 1,561,192 B and 1,300,096 B free, respectively. Main DXE moves by `+0xEC30` with byte-identical contents.
- Use the [shared packer](build/c612-p5v1/README.md) with `--board t7810|t5810`. BIOS-only capture mode produces only the 8 MiB artifact unless paired with an exactly matching full capture. Keep `out/`, `work/`, output hashes, and diff-run reports private.
- [Hardware bring-up](build/c612-p5v1/HARDWARE-BRINGUP.md) starts with matched stock programmer reads, verified recovery and stock cold/S3 evidence. It retains the separate gates for F2 bring-up, active tuning and dual-socket resume.

## 2026-12-21 · Shared C612 Turn 2 verified in OVMF

**Approved as the production intake for shared C612 Turn 3.** [C612 GUI v1](build/c612-p3v1/README.md) passed 156 checks across 11 boots with 43 private screenshots. [C612 ModInit and gated NVMe v1](build/c612-p4v1/README.md) passed 1,015 checks across 87 boots. Both boards built with mandatory `--board` selection. Zero OVMF ASSERTs across the final runs. The Turn 1 packages remain frozen.

- Native NVRAM write, hardware apply and F2 gates are hard-disabled. T7810 uses NoTBU. T7810 two-package fixtures covered OC preflight, rollback, both PCU mirrors, IIO 0/IIO 1 ReBAR replay and IA32 thunk suppression. Native socket mapping, S3 timing and tuning require bench evidence. Independent core-ratio programming remains open.
- Both NVMe candidates use the pinned upstream tag and board-specific policy DEPEX. Production DriverBinding is `0x10` and the OVMF challenger is `0x11`. Cross-board denial, persistent watchdog, F2 fallback and namespace boot passed in the harnesses.
- T7810 production measurements are 213,504 B raw PE, 70,507 B individual EDK2 LZMA and 213,808 B projected aligned FFS. That is 12.046% of Dell DXE free space and a 5.182% proxy for the physical parent. See the [GUI manifest](build/c612-p3v1/SHA256SUMS.txt), [DXE manifest](build/c612-p4v1/SHA256SUMS.txt) and measured module table. No ROM images were assembled.

## 2026-12-20 · Shared C612 Turn 1 verified in OVMF

**Approved as the basis for shared C612 Turn 2.** [C612 ConfigLib v1](build/c612-p2v1/README.md) passed **877 checks in eight OVMF boots**, including board/variable/payload isolation, the two-socket policy, the production lockout and T7810 NoTBU enforcement. [C612 Probe v1](build/c612-p1v1/README.md) passed **two OVMF boots** with six total logical CPU samples and guarded fault recoveries, synthetic variable attributes and Type 9 evidence, USB logs and NVMe ownership. Zero OVMF ASSERTs across all ten boots.

- Build and run both packages with mandatory `--board t5810|t7810`. The [ConfigLib manifest](build/c612-p2v1/SHA256SUMS.txt) and [probe manifest](build/c612-p1v1/SHA256SUMS.txt) pin the reviewed source and local EFI artifacts. Only the standalone probe and ConfigLib test app were built. Native write/apply gates are hard-disabled.
- Keep T7810 on stock early microcodes. Physical per-socket cold/S3 lock values, PCU address correlation, stock S3/AP replay order, sensor scaling, private recovery reads and bench recovery remain prerequisites. The existing T5810 `p5v6` approval gate is separate.

## 2026-12-20 · T7810 Phase 0 static audit

**Approved as the basis for shared C612 Turn 1.** [T7810 Phase 0](build/t7810-phase0/Phase0-T7810.md) and [verification](build/t7810-phase0/Verification.md) record the findings from the local programmer dump and A34 factory payload. The dump matches the update from SPI `0x8B0000` onward. All 150 T5810 v2 controls match, and the T7810 stock PCIe slot paths lead through IIO 0 or the PCH. Both firmware builds emit board code 7. T7810 adds CPU 2 EC telemetry and needs package-aware OC, TBU and S3 handling.

## 2026-12-20 · Offline PCIe slots & gated NVMe complete (Ready for `p5v6` — Pending Authorization)

**STOP before any `p5v6` ROM assembly, hardware execution, flashing, or release without separate authorization.** The latest assembled ROM remains the frozen **`p5v5`** (`Stage 5C-WithTBU` GUI Fix) described below. All `p1v1`–`p5v5`, `phase0-A34-v01`, and original SPI/ROM (`Dell/freshbios.bin`) files remain completely untouched. Built binaries remain write-locked (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`, `T5810_ALLOW_REAL_HW_APPLY == 0`, `T5810_ALLOW_REAL_F2_HOOK == 0`) and local/gitignored. Leave the older untracked `docs/firmware/ec-fan-control-audit.md` separate.

- **Docs & Manifests:** [Approved audit](docs/pcie-nvme-audit.md) (`508d74f`), [p2v2 README](build/p2v2/README.md) ([SHA256SUMS](build/p2v2/SHA256SUMS.txt)), [p3v4 README](build/p3v4/README.md) ([SHA256SUMS](build/p3v4/SHA256SUMS.txt)), [p4v5 README](build/p4v5/README.md) ([SHA256SUMS](build/p4v5/SHA256SUMS.txt)).
- **`build/p2v2/` (ConfigLib v2):** Schema `0x0202` (240 bytes, CRC32), global default-off `Edk2NvmeEnable` at byte `0x0F` (invalid/older payloads recover to defaults). `gen_profile.py` deterministically generates **150 controls** (`T5810BoardProfile.h` SHA-256 `eb79c762...`, zero hand-edits), including Global ACS (`+0x161F`), slot-labeled requested bifurcation splits (`+0x0534`/`+0x052C`/`+0x0530`), and 49 read-only port references (`T5810_FFLAG_READONLY_UI_GATE`). Local `T5810ConfigTest.efi` (`33,792` B, SHA-256 `9a233b5cde5ebff3e77a4e85713f045a51932c5a315702e77624baae738135dd`). OVMF passed **390/390 checks** over 4 boots (0 ASSERTs), including all 49 port write denials and slot/ACS byte round-trips.
- **`build/p3v4/` (Slot-Mapped PCIe & NVMe GUI):** Links `p2v2/ConfigLib`. Adds the 6-slot T5810 connector map separating **Saved IFR** requested bifurcation from **Detected links**, read-only per-port references, global `EDK2 NVMe Driver (UEFI only)` toggle, and the `4` -> `V` endpoint/NVMe owner inspector (`SlotMap.c`). Synthetic Type 9 and bridge tests passed 14 checks; Q35 traced `01:00.0` through `00:03.0` to Slot 4 (`EDK2` owner). Automated OVMF passed **49/49 checks** over 6 boots (0 ASSERTs, 24 private screenshots under `build/p3v4/runs/`). Interactive launch: `python build/p3v4/run.py --interactive unlocked --fresh`. Dell `BifurcationData` can still supersede requested splits (no override patch).
- **`build/p4v5/` (Boot-Latched Policy + Gated NVMe):** `T5810ModInitDxe` publishes `T5810_NVME_POLICY_PROTOCOL` (`5810D505-C612-4A34-A501-202612200002`) once immediately after the watchdog decision; UEFI-only requires `Setup+0xDB=1`, `+0x54=0`, `+0x25C=0`. `prepare_nvme.py` materializes pinned `edk2-stable202611` `NvmExpressDxe` into ignored `NvmeUpstream/` (pinned Brotli submodule initialized in local toolchain) under unique project FFS GUID **`5810D505-C612-4A34-A501-202612200001`** (distinct from upstream `5BE3BDF4-53CF-46A3-A6A9-73C34A6E5EE3`). Production build compiles `DriverBinding.Version == 0x10` (harness override `0x11` only in `bin/harness/`); `NvmExpressDriverBindingSupported()` and `Start()` check `NvmePermitted()` **before** any `OpenProtocol` call, failing closed with `EFI_UNSUPPORTED`. `T5810_GUI_FFS_FILE_GUID` matches `p3v4/GuiPkg/T5810Gui.inf` (`5810D303-C612-4A34-8B2E-202612190003`).
- **DXE OVMF evidence:** Passed **496/496 checks in 44 boots** (0 ASSERTs), including **291 checks in 20 NVMe boots**: `0x11` vs OVMF `0x10`, production `0x10` denial, missing/invalid policy, config corruption, watchdog persistence failure, 3-boot recovery, CSM/legacy denial, missing Reset Notification, post-publication `Start()` rollback unwind, multiple controllers, `BY_DRIVER` identity, single child skipping zero-capacity `NN=256` holes, Identify, GPT read, and ESP payload execution after reconnect. Actual AMI fallback, Dell Setup/ePSA behavior, dispatch before BDS, physical wiring, and S3 remain unverified on hardware.

### Ready for `p5v6` (Pending Authorization) — Local Write-Locked Intake Measurements

Verified by `python -B build/p4v5/measure.py` (binding versions, GUIDs, DEPEX, and EDK2 `LzmaCompress`). **No FFS or ROM images were assembled.**

| Local file (gitignored) | FFS File GUID | Type / DEPEX | PE bytes | LZMA bytes | Projected FFS | SHA-256 |
|---|---|---|---:|---:|---:|---|
| `build/p3v4/T5810Gui.efi` | `5810D303-C612-4A34-8B2E-202612190003` | Application (`0x09`) / 0 B | 141,312 | 43,576 | 141,368 | `742347ca93af818be42cc6b29108934a98791c171a468cd43c8f394ad149b84f` |
| `build/p4v5/T5810ModInitDxe.efi` | `5810D4E0-C612-4A34-B401-202612190001` | Driver (`0x07`) / 90 B (5 protocols) | 29,184 | 6,710 | 29,344 | `34878eb44ef5ac9399e96f268eb618bc30d798e749ec0c60981bc65a34cb1d73` |
| `build/p4v5/T5810NvmExpressDxe.efi` | `5810D505-C612-4A34-A501-202612200001` | Driver (`0x07`) / 18 B (`Policy` GUID) | 34,304 | 15,498 | 34,400 | `81fcdcded2a988bd87f73b418e51e3fffdde303386330aae95ad26bf6bb88c89` |

- **Combined 3-module footprint:** `204,800` B raw PE / `65,784` B individual LZMA (`3.706%` of Dell DXE `1,775,000` B stock free).
- **Projected Dell DXE FV (`BDB6C5ED`) occupancy:** `205,112` B (`11.556%`, **`1,569,888` B remaining**) for NoTBU, or `239,960` B (`13.519%`, **`1,535,040` B remaining**) with the relocated `0x306F2` microcode FFS (`5810C306-C612-4A34-B404-202612190004`). Whole-FV compression and future active builds may differ.
- **Next authorized gate:** Explicit owner approval is required before creating active write-enabled `p3v4`/`p4v5` builds or starting any `build/p5v6/` ROM assembly.

---

**2026-12-19. Stage 5C-WithTBU (GUI Fix — `p3v3` + `p5v5`) built and verified offline (offline-verified / pending physical T5810 bench testing). STOP before hardware flashing or GitHub Release upload.** The physical capture prerequisite was waived strictly for offline compilation, OVMF testing, and local 8 MiB / 16 MiB ROM assembly (covering `Stage 5C-NoTBU` and `Stage 5C-WithTBU`). No physical Boot Guard reading, stock cold/S3 evidence, live silicon `MSR 0x79` late-load, or verified variable backups exist. No device was flashed.

## Stage 5C-WithTBU (GUI Fix) offline checkpoint (`p3v3` + `p4v4` + `p5v5`)

- [Interactive TBU GUI & OVMF](build/p3v3/README.md), [frozen WithTBU driver & OVMF](build/p4v4/README.md), [static audit](build/p4v4/tbu-static-notes.md), [repacked ROM builder & owner merge](build/p5v5/README.md), [verification report](build/p5v5/Phase5-WithTBU-GuiFix-Verification.md), [hardware bring-up & v3 TBU checks](build/p5v5/HARDWARE-BRINGUP.md). Manifests: [p3v3](build/p3v3/SHA256SUMS.txt), [p4v4](build/p4v4/SHA256SUMS.txt), and [p5v5](build/p5v5/SHA256SUMS.txt).
- `build/p3v3/T5810Gui-Active.efi`: `123,392` bytes raw / `40,324` bytes EDK2 LZMA (`< 300 KiB` gate), SHA-256 `eadb5127f0c045348ac0e4ed488fd0ef13b0a099c9113f5e9f4fecd1a0b00469`, FFS GUID `5810D303-C612-4A34-8B2E-202612190003` (zero `WRMSR` opcodes, `T5810_ALLOW_REAL_NVRAM_WRITE=1`, hard FIVR clamps, 2-failure Safe Mode clear, and `PRE_DXE_MRC_RISK` lock preserved). Paired with frozen `build/p4v4/T5810ModInitDxe-WithTBU.efi` (`42,496` B raw / `13,648` B LZMA, SHA-256 `d119b42e274df85fa1af80cf8a3741b055b6f050d53fc5e1388fea5d2ad82838`) and relocated stock `0x306F2` microcode FFS `5810C306-C612-4A34-B404-202612190004`.
- **GUI OVMF suite (`python build/p3v3/run.py`):** **49/49 checks PASS across 7 QEMU/OVMF boots, 0 OVMF ASSERTs, 22 PNGs** — verifies locked-v3 `TbuV3Enabled` `0 -> 1 -> 0` interactive toggle (Tab 2 & `F9`), `F9` profile edit/save/load and `F10` commit preservation (byte-for-byte + CRC32 round-trip through `build/p4v4/tbu_profile.py`), C3/C6 stability warning banner, `MSR 0x8B` `Stock Microcode Loaded` (`0x43`) & `Rev 0x0 Active` displays, `v4`/`unlocked` gating off (`0`), Q35 write-protection, and 2-failure Safe Mode clear.
- **Assembled ROMs in gitignored `build/p5v5/out/` (offline-verified / pending physical T5810 bench testing):**
  - `T5810-A34-Mod-Stage5C-WithTBU-8M-BiosRegion.bin` (`8,388,608` B): SHA-256 `214a64e3dc29bd9b7b60bb4a27a1d174c553044de391a17f58a1539a877455a8` — 13/13 FVs, 8/8 pads, 5/5 microcodes (4 early compacted + 1 late FFS), valid 26-entry FIT (`C_V=1`, checksum `0xC1`), 0 new `UEFIExtract` warnings, Main DXE shift `+0x13F78` (contents byte-identical), Dell free `1,574,048` B, Parent free `1,278,848` B, clean-room factory reproduction verified (zero owner board data).
  - `T5810-A34-Mod-Stage5C-WithTBU-16M.bin` (`16,777,216` B): SHA-256 `dc6d1a578e6e8ee4fd0c7239d2e41c7a702cacdc3df3bd363fea18d5befce3d6` — 12/12 FVs, 8/8 pads, 5/5 microcodes, 0 new warnings, SPI `0x000000..0x8AFFFF` byte-identical to `Dell/freshbios.bin`. All 3/3 corruption regression tests pass.
- **Caveat status:**
  1. **GUI TBU flag behavior — RESOLVED (`build/p3v3/`):** `T5810Gui-Active.efi` now natively exposes and preserves `TbuV3Enabled` on locked Haswell-EP v3 with live `MSR 0x8B` readout and C3/C6 stability warnings. The offline `tbu_profile.py` workaround is no longer required.
  2. **Unlocked Haswell-EP v3 (`0x306F2`) (ACTIVE CAVEAT):** Because unlocked v3 CPUs share CPUID `0x306F2`, early microcode removal in `WithTBU` affects them before DXE while the driver skips unlocked v3 CPUs (`CpuArchetype != T5810_CPU_LOCKED_V3`). **Recommend `Stage 5C-NoTBU` (`build/p5v3/`) for unlocked v3 CPUs**; note a future follow-up to late-load `0x306F2` on unlocked v3.

## Stage 5C-WithTBU initial offline checkpoint (`p4v4` + `p5v4`, preserved / frozen)

- [WithTBU driver, OVMF & offline config editor](build/p4v4/README.md), [static audit](build/p4v4/tbu-static-notes.md), [ROM builder & owner merge](build/p5v4/README.md), [verification report](build/p5v4/Phase5-WithTBU-Verification.md), [hardware bring-up & v3 TBU checks](build/p5v4/HARDWARE-BRINGUP.md). Manifests: [p4v4](build/p4v4/SHA256SUMS.txt) and [p5v4](build/p5v4/SHA256SUMS.txt).
- `build/p4v4/T5810ModInitDxe-WithTBU.efi`: `42,496` bytes raw / `13,648` bytes EDK2 LZMA, SHA-256 `d119b42e274df85fa1af80cf8a3741b055b6f050d53fc5e1388fea5d2ad82838`, FFS GUID `5810D4E0-C612-4A34-B401-202612190001` (90-byte DXE DEPEX: Variable, VariableWrite, MP, CPU, SMBIOS). Reuses frozen `build/p3v2/T5810Gui-Active.efi` (`118,272` B / `38,091` LZMA, SHA-256 `d9d4ae088b7728f5cf68256b2df4e37b79328d1f9a37c4c80faf88a4f636de2a`).
- Relocated stock Haswell-EP `0x306F2` microcode (`34,816` B, rev `0x43`, CRC32 `0x72998099`, SHA-256 `aa6edbc04fd826073796e7430ccf460203f07652c003068ea381f97b7df4eece`) stored as Freeform RAW FFS `5810C306-C612-4A34-B404-202612190004` inside Dell DXE FV (`BDB6C5ED`) for BSP+AP `EFI_MP_SERVICES_PROTOCOL` / `MSR 0x79` late-load when `TBU = OFF`, `SafeModeActive == 1`, or C6/precondition checks fail.
- Early Microcode FV (`0x150090`) compacted contiguously with the 4 surviving updates (`306F1`, `306F0`, Broadwell-EP `406F1` @ `0x15F490`, `406F0`), gap erased to `0xFF`, MPDT preserved; 26-entry FIT (`0x5AE100`) slots 1..4 updated, slot 5 erased, slots 6..25 & Startup ACM (`FFDE0000`) intact, `C_V = 1`, checksum `0xC1` (sum `0`).
- **OVMF suite (`python build/p4v4/run.py`):** **28 QEMU/OVMF boots, 282/282 checks PASS, 0 OVMF ASSERTs** (9 new WithTBU boots / 85 checks covering native Q35 denial, 4-vCPU SMP turbo-on + 10-MSR guarded IA32 S3 replay table, stock-reload, Safe Mode reload, corrupt-patch rejection, C6-reporting block, nonzero-revision block, and `v4`/`unlocked` exclusion + 19 regression boots / 197 checks). Offline `build/p4v4/tbu_profile.py` editor verified for `on`/`off`, CRC32, and Safe Mode guard.
- **Assembled ROMs in gitignored `build/p5v4/out/` (offline-verified / pending physical T5810 bench testing):**
  - `T5810-A34-Mod-Stage5C-WithTBU-8M-BiosRegion.bin` (`8,388,608` B): SHA-256 `391f428bb3b0600b0ef51a7783aa7f3598760e443ac75cf5fa28644d4b2d8c79` — 13/13 FVs, 8/8 pads, 5/5 microcodes (4 early + 1 late FFS), 0 new `UEFIExtract` warnings, Main DXE shift `+0x136F0` (contents byte-identical), Dell free `1,579,168` B, Parent free `1,281,032` B, clean-room factory reproduction verified (zero owner board data).
  - `T5810-A34-Mod-Stage5C-WithTBU-16M.bin` (`16,777,216` B): SHA-256 `badd3d0204ea075db96d02406fa603cf61d83741aa0c8469cfd8fc367bee6080` — 12/12 FVs, 8/8 pads, 5/5 microcodes, 0 new warnings, SPI `0x000000..0x8AFFFF` byte-identical to `Dell/freshbios.bin`. All 3/3 corruption regression tests pass.
- **Verified caveats:**
  1. **Unlocked Haswell-EP v3 (`0x306F2`):** Because unlocked v3 CPUs share CPUID `0x306F2`, early microcode removal in `WithTBU` affects them before DXE while the driver skips unlocked v3 CPUs (`CpuArchetype != T5810_CPU_LOCKED_V3`). **Recommend `Stage 5C-NoTBU` (`build/p5v3/`) for unlocked v3 CPUs**; note a future follow-up to late-load `0x306F2` on unlocked v3.
  2. **GUI TBU flag behavior:** Frozen `build/p3v2/T5810Gui-Active.efi` clears `TbuV3Enabled` during profile edits. Use Codex's offline config editor `build/p4v4/tbu_profile.py` to toggle the flag on raw v0201 `T5810ModConfig` payloads; note a future `build/p3v3/` GUI update if in-GUI TBU toggling is wanted.

## Stage 5C-NoTBU offline checkpoint (preserved / frozen)

- [GUI and controls](build/p3v2/README.md), [driver and OVMF](build/p4v3/README.md), [assembly and owner merge](build/p5v3/README.md), [verification report](build/p5v3/Phase5-NoTBU-Verification.md). Manifests for [p3v2](build/p3v2/SHA256SUMS.txt), [p4v3](build/p4v3/SHA256SUMS.txt) and [p5v3](build/p5v3/SHA256SUMS.txt) include local deliverable hashes.
- `T5810Gui-Active.efi` is 118,272 bytes / 38,091 LZMA, SHA-256 `d9d4ae088b7728f5cf68256b2df4e37b79328d1f9a37c4c80faf88a4f636de2a`. `T5810ModInitDxe-NoTBU.efi` is 33,792 bytes / 9,304 LZMA, SHA-256 `1eb00f6e3ee491cd6d5428013fa49002232eb4c255e9c5b727f285afecc821a1`.
- NVRAM enabled in both native targets. Hardware apply and F2 enabled in the driver. Both use profile zero without mocks. Runtime identity and store checks permit native writes on a matching machine. Keep offline. The checks cannot confirm captures, backups or recovery.
- GUI 28/28, DXE 197/197 across 19 driver boots including the 142-check NoTBU group. Zero OVMF ASSERTs. Native targets rejected virtual Q35 writes. Successful apply tests used mocks.
- Factory-only 8 MiB SHA-256 values are `a5aed45e5ee81d35228d042c134621a4c862e23d332dc66151de34587470c103` (5B) and `a161a7309492b613b746c27eabc6e31d7dcf6d750e0f643b59a5940609d9ca01` (5C). Private 16 MiB 5C SHA-256 `cfbf29d47d9dbc165dbcca9e4352e660ba9e604fafa4be4ccd50c09256c95232`. Factory regions have 13 volumes, private merges 12. All pass. FIT, five microcodes, eight pads and Main contents preserved. Main shifted by 0xA620 on 5C. No new parser warnings.
- Preserve all earlier packages. The original intake and gate tables below are historical. The [physical prerequisites](build/p5v2/HARDWARE-BRINGUP.md) remain outstanding. No WithTBU work was performed.

## Stage 5B offline checkpoint

- [Driver build and OVMF](build/p4v2/README.md), [verification](build/p5v2/Phase5B-Verification.md), [hardware stop and prerequisites](build/p5v2/HARDWARE-BRINGUP.md), [DXE manifest](build/p4v2/SHA256SUMS.txt), [assembly manifest](build/p5v2/SHA256SUMS.txt).
- `build/p4v2/T5810ModInitDxe-Stage5B.efi` SHA-256 `b05436198ec2e5b9bf06be79dc9cf9a80e9d36d81c4ff8295ce46744b6e675f3`, 21,504 bytes raw / 2,835 EDK2 LZMA. Unchanged Phase 3 GUI. Only `T5810_ALLOW_REAL_F2_HOOK=1` on the production stage5b-real target. Hardware apply, NVRAM, mock and test profile remain zero.
- Private `build/p5v2/out/T5810-A34-Mod-Stage5B-GuiReadOnly.bin` SHA-256 `a05ef5e109fb822dedbb1467240e689f05f67c9fd1a5184211a6e1b3031d0bea`. Main moved to BIOS +0x24D0E0 (+0x8AF0), identical content. All 12 FVs, 8 pads, 5 microcodes and FIT verified. No new parser warnings.
- 17 OVMF boots, 174/174 checks, zero ASSERTs. 43 checks exercise the production driver with simulated AMI/FV2 and the production GUI. No persistent watchdog updates, Safe Mode respected. Neither Dell POST nor the assembled ROM has been tested on hardware.
- No flashing. Require verified stock cold and S3 logs, private backups, recovery testing and new authorization. Active write gates and configurable v3 TBU FIT/microcode and MP late-load work remain deferred.

## Stage 5A offline checkpoint (historical)

- [Verification report](build/p5v1/Phase5-Verification.md) and [hardware runbook](build/p5v1/HARDWARE-BRINGUP.md). Rebuild with `python build/p5v1/assemble.py`, then `python build/p5v1/verify.py` and `python build/p5v1/test_verify.py`. Stop on failure.
- Private 16 MiB `build/p5v1/out/T5810-A34-Mod-Stage5A-ReadOnly.bin` SHA-256 `384dbdacd5c18c3dfb1f3c16230facff8429b84f37da9de43f7aaf01756ac2a0`. Never flash this dry run. Keep out/ and work/ untracked.
- Stock and candidate both contain 12 FVs (10 physical and 2 nested), all checksums valid, 8 pads identical. Main container moved by +0x94E8 to BIOS +0x24DAD8 with identical bytes. No direct old-start pointer found. Computed references and hardware dispatch remain unverified.
- The 5A driver returns before the F2 hook while apply is locked. The separate 5B driver above implements GUI-only behavior. Require verified cold and true S3 evidence, private backups, proven recovery and fresh authorization before proceeding.

## Ready for Phase 5 (Codex Intake) - original 5A inputs

### 1. Production Payloads & Combined Dell DXE FV Footprint

Target volume: **Dell DXE FV (`BDB6C5ED-6BF3-4909-837C-353F6DCBB6A2`, container `D099460A-8CC9-4B05-A5C3-24BCF51BBBCA`)** — **`1,775,000` aligned free bytes (1.69 MiB)**. Do **not** modify or delete anything in the Main DXE FV (`5C60F367-A505-419A-859E-2A4FF6CA6FE5`, `984 B` free).

| Module | Production Path | Dedicated FFS File GUID | FFS File Type | Uncompressed PE32 | EDK2 `LzmaCompress` | SHA-256 (Uncompressed PE32) |
| --- | --- | --- | --- | ---: | ---: | --- |
| `T5810Gui.efi` | `build/p3v1/T5810Gui.efi` (`build/p3v1/bin/real/EFI/BOOT/BOOTX64.EFI`) | **`5810D303-C612-4A34-8B2E-202612190003`** | `EFI_FV_FILETYPE_APPLICATION` (`0x09`) | `114,688 B` (`112.0 KiB`) | `36,260 B` (`35.4 KiB`) | `ac08079c953a51ef307f573b901fde4a7368e5557757103c8ccee1f0961950b5` |
| `T5810ModInitDxe.efi` | `build/p4v1/T5810ModInitDxe.efi` (`build/p4v1/bin/real/T5810ModInitDxe.efi`) | **`5810D4E0-C612-4A34-B401-202612190001`** | `EFI_FV_FILETYPE_DRIVER` (`0x07`) | `28,160 B` (`27.5 KiB`) | `6,303 B` (`6.2 KiB`) | `1764c7e445ea6477a97d1b636806e2308c70c4f569240771d86dfde4576cf8d2` |
| **Combined (`GUI + DXE`)** | — | — | — | **`142,848 B` (`139.5 KiB`)** | **`42,563 B` (`41.6 KiB`)** | **2.40%** of Dell DXE FV free space (`1,775,000 B`) |

- **Verified GUID linkage:** `HotkeyHook.c` inside production `T5810ModInitDxe.efi` embeds `5810D303-C612-4A34-8B2E-202612190003` (verified binary-present; test-only `T5810StubGui.inf` uses separate GUID `5810D4E0-C612-4A34-B401-202612190011`).

### 2. Exact `DEPEX` & FFS Section Layout for `BDB6C5ED`

Insert both FFS files into the decompressed **Dell DXE FV (`BDB6C5ED`)** and re-compress its outer LZMA GUIDed section (`D099460A-...` inside outer physical FV `4F1C52D3-...` at BIOS `+0x150000`, which has `1,360,632` aligned free bytes). **Zero changes to Main DXE FV (`5C60F367`).**

1. **`T5810ModInitDxe` FFS (`5810D4E0-C612-4A34-B401-202612190001`, type `EFI_FV_FILETYPE_DRIVER` `0x07`):**
   - `EFI_SECTION_DXE_DEPEX` (`0x13`): `gEfiVariableArchProtocolGuid AND gEfiVariableWriteArchProtocolGuid`
     - Exact 36-byte compiled DEPEX payload:
       `02 e268561e8184d411bcf10080c73c8881 02 18f841646263444eb5707dba31dd2453 03 08`
     - Satisfied immediately by `NVRAMDxe` (Main DXE APRIORI entry 4), guaranteeing dispatch **before** both `PciBus::Start()` (`Bds` step 2) and `ExitPmAuth`/`EndOfDxe` (`Bds` step 21).
   - `EFI_SECTION_PE32` (`0x10`): `build/p4v1/T5810ModInitDxe.efi` (or wrapped inside `EFI_SECTION_COMPRESSION` / outer FV LZMA).
   - `EFI_SECTION_USER_INTERFACE` (`0x15`): UTF-16LE `L"T5810ModInitDxe\0"`.
2. **`T5810Gui` FFS (`5810D303-C612-4A34-8B2E-202612190003`, type `EFI_FV_FILETYPE_APPLICATION` `0x09`):**
   - **No DEPEX** (application loaded on demand by `HotkeyHook.c` via `Fv2->ReadSection(&gT5810GuiFfsFileGuid, EFI_SECTION_PE32, ...)` -> `LoadImage` -> `StartImage`).
   - `EFI_SECTION_PE32` (`0x10`): `build/p3v1/T5810Gui.efi` (must be exposed as `EFI_SECTION_PE32` when `Fv2->ReadSection` decompresses the encapsulating FV).
   - `EFI_SECTION_USER_INTERFACE` (`0x15`): UTF-16LE `L"T5810Gui\0"`.

### 3. Final Static Verdicts & Hardware Validation Flags

- **Cold-boot OC lock (`MSR 0x194` bit 20) — ZERO PEI patches required:** `PlatformCpuPolicy` copies `IntelSetup +0x1271` (`C75`, inverted: `0`=Lock On, `1`=Lock Off) to policy byte `+5`; `PpmInitialize` only sets `MSR 0x194[20]` at `ExitPmAuth` (`Bds` step 21) when `policy[5] == 0`. Neither `UncoreInitPeim` nor `OcInit` sets bit 20. Keeping `IntelSetup +0x14B3 = 0` leaves PEI `OcInit` idle so Early DXE owns OC/FIVR/Power/Ring cleanly under the 2-failure Safe Mode watchdog.
- **Large BAR / ReBAR — ZERO DSDT or `PciRootBridge` patches expected:** `UncoreInitPeim` already sets a 256 GiB–1 TiB 64-bit MMIOH window (`+0xF75`/`+0xF71`), `PciRootBridge` allocates 64-bit GCD space uncapped when `Setup +0x2A = 1`, and `AcpiPlatform` patches `PCI0._CRS` `FIX8` automatically. Only `Setup +0x2A = 1` + pre-`PciBus` `T5810ModInitDxe` (`ReBarHook.c`) is required.
- **A34 S3 Boot Script (`S3Save` + `S3Resume` + `BootScriptHide*`) — NO X64 `DISPATCH_2` (`0x09`):** `S3Resume.efi` executes the entire boot script in **32-bit IA32 protected mode** and its `DISPATCH_2` (`0x09`) handler ignores `Context`. `S3Replay.c` uses native `INFORMATION` (`0x0A`), `MEM_WRITE` (`0x02`, Grantley PCU RAPL mirror), `PCI_CONFIG_WRITE` (`0x04`, ReBAR control register), and a NASM/`ndisasm`-verified **61-byte 32-bit IA32 `< 4 GiB` `EfiACPIMemoryNVS` `wrmsr` thunk** registered via `DISPATCH` (`0x08`), which preserves all GP registers (`pushad`/`popad`/`ret`) and executes a bounded 1,000-iteration `RUN_BUSY` (`EDX` bit 31) poll loop after every `MSR 0x150` OC Mailbox write.
- **Flagged for first-boot & S3 physical T5810 validation before enabling real apply:**
  1. Confirm on cold + S3 `T5810Probe.efi` capture that `MSR 0x194[20] == 0` and `MSR 0x610[63] == 0` when `IntelSetup +0x1271 = 1` and `Turbo Power Limit Lock = 0`.
  2. Confirm whether `PpmInitialize` (Main DXE FV `#14`, writes `MSR 0x610` in entry before `ExitPmAuth`) dispatches before or after `T5810ModInitDxe` (Dell DXE FV), and verify Grantley PCU MMCFG bus/offset (`0x8FF0F0E8`/`0x8FF0F0EC` vs live Bus `U` from `CPUBUSNO`) on live hardware.
  3. Confirm S3 resume cleanly executes the `< 4 GiB` IA32 NVS `wrmsr` thunk (`MSR 0x610`/`0x620`/`0x150` with `RUN_BUSY` poll) and `PCI_CONFIG_WRITE` ReBAR restore across a real S3 sleep/wake cycle (note: if the GPU/root port resets PCIe ExtCap `0x0015` on S3, verify `PCI_CONFIG_WRITE` hits the live bus/dev/fun after link retrain).
  4. Verify live `DELL_PWS_EC_PROTOCOL` (`94FBA9BC-...`, no-`This` ABI) `0xC9` temperature/fan unit scaling and live `PCI0._CRS` 64-bit MMIOH GCD window.
  5. Preserve SPI descriptor, ME `9.1.45.3000` (`8,302,592 B` — never substitute the `9,248,768 B` PFS ME), MAC, Service Tag, asset, OA3/MSDM, DVAR, and both NVAR banks; verify FIT table and full SPI readback + external programmer recovery plan before flashing.

### 4. Compile-Time Safety Gates (Keep Locked Until Physical Logs Exist)

| Gate Macro | Location | Current Production (`real`) Value | Policy for Phase 5 |
| --- | --- | :---: | --- |
| `T5810_ALLOW_REAL_NVRAM_WRITE` | `build/p2v1/ConfigLib/Include/T5810BuildFlags.h` | **`0`** | Keep `0` in initial Phase 5 ROM/verification builds until physical T5810 probe logs & private `IntelSetup.bin`/`Setup.bin` backups exist. |
| `T5810_ALLOW_REAL_HW_APPLY` | `build/p4v1/DxePkg/Include/T5810DxeInternal.h` | **`0`** | Keep `0` until physical cold + S3 captures validate MSR/PCU/ReBAR assumptions; first integrated flash boots 100% read-only/pass-through. |
| `T5810_OVMF_MOCK_BUILD` | `build/p2v1/ConfigLib/Include/T5810BuildFlags.h` | **`0`** | Always `0` for any binary placed in a real ROM. |
| `T5810_FFLAG_PRE_DXE_MRC_RISK` | `build/p2v1/ConfigLib/Lib/PolicyEval.c` | **Locked** | Keep memory-training overrides locked until a pre-DXE recovery path (CMOS/NVRAM reset or verified PEI guard) is confirmed. |

---

## Start here

- **Latest Offline Phase 4 (`build/p4v1/`):**
  - [Phase 4 README](build/p4v1/README.md), [Phase 4 static notes (S3 & OC Lock)](build/p4v1/phase4-static-notes.md), and [SHA-256 manifest](build/p4v1/SHA256SUMS.txt)
  - Early DXE driver package [DxePkg](build/p4v1/DxePkg/): [`DxePkg.dsc`](build/p4v1/DxePkg/DxePkg.dsc), [`T5810ModInitDxe.inf`](build/p4v1/DxePkg/T5810ModInitDxe.inf), [`Include/T5810DxeInternal.h`](build/p4v1/DxePkg/Include/T5810DxeInternal.h), [`ModInitMain.c`](build/p4v1/DxePkg/ModInitMain.c), [`HwOps.c`](build/p4v1/DxePkg/HwOps.c), [`S3Replay.c`](build/p4v1/DxePkg/S3Replay.c), [`OcEngine.c`](build/p4v1/DxePkg/OcEngine.c), [`ReBarHook.c`](build/p4v1/DxePkg/ReBarHook.c), [`HotkeyHook.c`](build/p4v1/DxePkg/HotkeyHook.c), [`X64/MsrSafe.nasm`](build/p4v1/DxePkg/X64/MsrSafe.nasm), and OVMF test harness [`Harness/`](build/p4v1/DxePkg/Harness/)
  - Build and 15-boot QEMU/OVMF suite: [`build.cmd`](build/p4v1/build.cmd), [`compile.py`](build/p4v1/compile.py), [`run.py`](build/p4v1/run.py)
  - Production safety-gated [`T5810ModInitDxe.efi`](build/p4v1/T5810ModInitDxe.efi) (`bin/real/T5810ModInitDxe.efi`): **28,160 B (27.5 KiB)** raw / **6,303 B (6.2 KiB)** EDK2 `LzmaCompress`, SHA-256 `1764c7e445ea6477a97d1b636806e2308c70c4f569240771d86dfde4576cf8d2`
- **Offline Phase 3 (`build/p3v1/`, preserved read-only):**
  - [Phase 3 README](build/p3v1/README.md), [SHA-256 manifest](build/p3v1/SHA256SUMS.txt), [GuiPkg](build/p3v1/GuiPkg/), and production [`T5810Gui.efi`](build/p3v1/T5810Gui.efi) (`114,688 B` raw / `36,260 B` LZMA, SHA-256 `ac08079c953a51ef307f573b901fde4a7368e5557757103c8ccee1f0961950b5`)
- **Offline Phase 2 (`build/p2v1/`, preserved read-only, linked directly by Phases 3 & 4):**
  - [Phase 2 README](build/p2v1/README.md), [SHA-256 manifest](build/p2v1/SHA256SUMS.txt), [EC Telemetry Spec](build/p2v1/ec-telemetry-notes.md), [board profile generator](build/p2v1/gen_profile.py), [ConfigLib](build/p2v1/ConfigLib/), and [`T5810ConfigTest.efi`](build/p2v1/T5810ConfigTest.efi) (`b08fb4076da9d1240b1ff4931f1e3dd8bfb62876fd26a2c9360fea3232e1da1f`)
- **Offline Phase 1 (`build/p1v2/`, preserved read-only):**
  - [Phase 1 static analysis addendum](build/p1v2/phase1-static-addendum.md), [v2 README](build/p1v2/README.md), [hardened probe source](build/p1v2/ProbePkg/ProbeMain.c), [`#GP` RDMSR helper](build/p1v2/ProbePkg/X64/MsrSafe.nasm), [SHA-256 manifest](build/p1v2/SHA256SUMS.txt), and production [`T5810Probe.efi`](build/p1v2/T5810Probe.efi) (`28,672 B`, SHA-256 `2c7ebcde3cb4bfb4699ed8add5e1a08febe5c70157ddc9126108901b05d4f185`)
- **Prior Phase 0 / Phase 1 (`build/phase0-A34-v01/`, `build/p1v1/`, preserved read-only):**
  - [Historical SPI report](build/p1v1/Phase0B.md), [verification](build/p1v1/spi-evidence.txt), [NVAR inventory](build/p1v1/nvar-index.csv), [initial static notes](build/phase1-static-notes.md), [Phase 0 report](build/phase0-A34-v01/Phase0.md), [A34 IFR question index](build/phase0-A34-v01/IFR-questions.csv), [FFS index](build/phase0-A34-v01/modules.csv).

## Verified checkpoint

- **SPI & stock A34 identity:** `Dell/freshbios.bin` is the original 16 MiB SPI dump (SHA-256 `f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539`, gitignored). BIOS starts at `800000h`; `8B0000h..end` matches A34. ME manifests report `9.1.45.3000`.
- **Variable stores:** A34 `IntelSetup` (`165Eh` = 5,726 B, VarStoreId `0x1`) and `Setup` (`3F1h` = 1,009 B, VarStoreId `0x2`) share `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. Custom `T5810ModConfig` uses dedicated project GUID `5810C612-A340-4B2E-9158-10D311C61201`.
- **F2 POST routing & EC Telemetry:** `Bds` step 53 calls `AMI_POST_MANAGER_PROTOCOL` (`8A91B1E1-...`) `vtable[0]`; `AMITSE` reads `SimpleTextInputEx` (`0x0C` = F2, `0x16` = F12). `DELL_PWS_EC_PROTOCOL` (`94FBA9BC-...`) read-only methods (`+0x98`, `+0xA0`, `+0xA8`, `+0xD0`) take `(UINT8 Cat, UINT8 SensorIndex, OUT *Val)` with **no `This` pointer** (9 temps `0..8`, 5 non-contiguous fans `0,2,3,4,6`, 0 EC voltages).
- **Automated Phase 4 OVMF Verification (`python build/p4v1/run.py`):** **15 QEMU/OVMF boots, 131/131 checks PASS, 0 OVMF ASSERTs** (`real` 12/12, `v4`+`v4-clamp` 20/20, `v3` 13/13 including IA32 thunk `pushad`/`popad`/`ret` + `MSR 0x150` `RUN_BUSY` poll byte verification, `unlocked`+`unlocked-clamp` 19/19, `rebar` 22/22, `f2-hook` 25/25, 3-boot persistent-pflash `safemode` 20/20).

## GitHub repo hygiene

- Remote: `https://github.com/frankr2994/Dell-C612-Bios-Mods.git` (`main`).
- Audited `.gitignore` strictly excludes all SPI/BIOS dumps (`Dell/`, `*.bin`, `*.rom`, `*.fd`, `*.img`, `*.exe`), machine-specific exports, `decomp/`, `pe/`, `project/`, `DSDT.*`, raw `*.ifr.txt`, `runs/`, `screenshots/`, `toolchain/`, mock/test/harness builds (`build/p1v*`..`build/p4v*`), build logs, `*.png`/`*.ppm`, NDA PDFs, and unrelated Gigabyte X99 / `BIOSData` files. Zero sensitive files are tracked.
