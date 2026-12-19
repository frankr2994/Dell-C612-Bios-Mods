# Dell Precision T5810 firmware project handoff

**Updated on 2026-12-19. Phase 0 approved. Offline Phase 1 v2 closed out and verified. Phase 2 is NOT authorized.** No T5810 is currently running. No physical probe log, real runtime variable backups, cold boot measurements or S3 measurements exist. No modified ROM or flash image was produced. `build/p1v1/` and all original ROM/SPI files remain untouched.

## Start here

- **Latest Offline Phase 1 (v2):**
  - [Phase 1 static analysis addendum](build/p1v2/phase1-static-addendum.md) (closes DXE dispatch order, F2 POST routing, SCH5545 architecture, and 64-bit MMIO/ReBAR)
  - [v2 build & test instructions](build/p1v2/README.md), [hardened probe source](build/p1v2/ProbePkg/ProbeMain.c), [`#GP` RDMSR assembly helper](build/p1v2/ProbePkg/X64/MsrSafe.nasm), [runner](build/p1v2/run.py), [SHA-256 manifest](build/p1v2/SHA256SUMS.txt)
  - [Production v2 EFI](build/p1v2/T5810Probe.efi) and [removable-media layout](build/p1v2/bin/real/). SHA-256 `2c7ebcde3cb4bfb4699ed8add5e1a08febe5c70157ddc9126108901b05d4f185` (28,672 bytes).
- **Prior Phase 0 / Phase 1 (v1) artifacts (preserved read-only):**
  - [Historical SPI report](build/p1v1/Phase0B.md), [verification](build/p1v1/spi-evidence.txt), [NVAR inventory](build/p1v1/nvar-index.csv)
  - [Five initial static notes](build/phase1-static-notes.md), local Ghidra output (`build/p1v1/decomp/`, gitignored), local DSDT (`build/p1v1/DSDT.dsl`, gitignored)
  - [Phase 0 report](build/phase0-A34-v01/Phase0.md), [A34 IFR question index](build/phase0-A34-v01/IFR-questions.csv), [FFS index](build/phase0-A34-v01/modules.csv)
  - Local QEMU logs and private test images (`build/p1v1/runs/` and `build/p1v2/runs/`, gitignored). The folder named `real` means the production binary running under OVMF; it contains no physical Dell measurements.

## Verified checkpoint

- **SPI & stock A34 identity:** `Dell/freshbios.bin` is the original 16 MiB SPI dump (SHA-256 `f2bb0ebf1419eb87e32f9c2b4a804ba25b721a74439c78d0ef4e349244ae8539`, gitignored). BIOS starts at `800000h`; from `8B0000h` to end it matches A34. ME manifests report `9.1.45.3000`. Never replace the ME region with the larger PFS update. Descriptor master masks are permissive; runtime write protections and Boot Guard enforcement remain unknown until live hardware run. Preserve MAC, Service Tag, asset, licensing/OA3, DVAR and both NVAR banks. Do not publish dumps, raw exports or extracted machine data.
- **Variable stores:** A34 `IntelSetup` (`165Eh` bytes) and `Setup` (`3F1h` bytes) share `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. Keep store IDs scoped to the source form package. Raw NVAR flags are not runtime attributes.
- **OC lock & policy:** `PpmInitialize` writes MSR `194h` bit 20 on `D088A413-0A70-4217-BA55-9A3CB65C41B3` (installed in `Bds` step 21 `SignalExitPmAuthProtocolEvent`). `IntelSetup +1271h` (QID `C75`) uses **0 for enabled lock, 1 for disabled lock** (inverse to MSR bit 20). `OcInit` reads `IntelSetup` and accesses MSR `150h` in PEI.
- **FV free-space budgets (never sum):** Physical parent FV `1,360,632` aligned bytes; decompressed Dell DXE FV (`BDB6C5ED`) `1,775,000` bytes (1.69 MiB); main DXE FV (`5C60F367`) `984` bytes. No deletions needed or approved.

## Resolved Offline Phase 1 Static Analysis (`build/p1v2/phase1-static-addendum.md`)

1. **Total DXE dispatch order:** `DxeCore` dispatches all DXE drivers across both Dell DXE FV (`BDB6C5ED`) and Main DXE FV (`5C60F367`) — with `PcdDxe` (APRIORI entry 0) publishing `13A3F0F6-264A-3EF0-F2E0-DEC512342F34` — **before** calling `EFI_BDS_ARCH_PROTOCOL.Entry` (`Bds` `0x1F10`). `PciBus` (`#187`) is a Driver Binding driver with no DEPEX whose `Start()` only runs at `BdsControlFlow` step 2 (`ConnectRootBridgeHandlesBeforeEndOfDxe`, `0x1340` -> `0x12C4`); `SignalExitPmAuthProtocolEvent` (`0x87B8`) runs at step 21. Therefore, **any DXE driver placed in Dell DXE FV (`BDB6C5ED`, 1.69 MiB free) is guaranteed to dispatch before both `PciBus` enumeration/BAR allocation and `EndOfDxe`/`ExitPmAuth`**.
2. **Exact `F2` POST routing:** `DellHotKeyHandlerDxe` does not route POST `F2`. `Bds` step 53 (`HandoffToTse`, `0x1ED8`) locates `AMI_POST_MANAGER_PROTOCOL` (`8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF`, installed by `AMITSE` `B1DA0ADF`) and calls `vtable[0]` (`0x02C50`). `AMITSE` `FUN_0002CAAC` polls `EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL` on `gST->ConsoleInHandle`: plain `F2` (`0x0C`) sets `DAT_0004E3E8 = 1` (`EnterSetup`), plain `F12` (`0x16`) sets `BootFlow = 0x1001` (Boot Menu). **Cleanest hook point (zero binary patch to `Bds`/`AMITSE`):** wrap `8A91B1E1-56C7-4ADC-ABEB-1C2CA1729EFF` `vtable[0]` and/or `SimpleTextInputEx->ReadKeyStrokeEx` from a Dell DXE FV driver, keeping a dedicated stock Setup fallback key (e.g., `Shift+F2` or `F10` translated to plain `0x0C`) and bypassing the hook under two-failure safe mode.
3. **`SCH5545` Super I/O & EC channels:** PEI `ECE5048PeiInit` enables PCH LPC decode for `0x2E`/`0x2F` (`0x55`/`0xAA`) and `0x0A00` (len `0x40`). `SCH5545`/`ECE5048` has **no legacy bank-switched SIO HWM ADC**; thermal/fan/voltage supervision is owned by the SCH5545 8051 EC firmware. LDN `0x0C` `CR 0x67:0x66` (EMI base, `DxeSioEmi` `3B63BCF5-...`) and `CR 0x73:0x72` (`SmscSch5545`) serve DASH/MCTP management. `DxeHwm` and `PwsEcDxe` talk to the EC over `DellEcIo` (`A48E3FDC-...`), backed by ports `0x910`/`0x911` (index `0x00` cmd/busy, `0x10..0x2F` 32-byte mailbox, also in DSDT `ECRT`). CPU/package thermals are directly readable via architectural MSRs `0x1A2`/`0x19C`/`0x1B1`; live fan RPM / board thermistor EC query opcodes remain gated on live hardware capture.
4. **Large BAR / 64-bit MMIO & ReBAR:** `UncoreInitPeim` maps `IntelSetup +0xF75` (`MMIO High Size`, default `0` = `256 GiB`, up to `1024 GiB`) and `+0xF71` (`MMIOHBase`, 4 GiB units, default `0` = `0x300` = `3 TiB`). `IntelSetup +0x54` defaults to `1` (Enabled). `PciRootBridge` reads `Setup +0x2A` (default `0`): when `0`, it strips `EFI_PCI_HOST_BRIDGE_MEM64_DECODE`; when `1`, it performs uncapped 64-bit top-down GCD allocation (`0xFFFFFFFFFFFFFFFF`). `AcpiPlatform` automatically populates `PCI0._CRS` `FIX8` QWordMemory from IIO UDS `mmiohBase`/`mmiohLimit` — **no DSDT or `PciRootBridge` patch is expected**. Stock `PciBus` handles SR-IOV (`0x0010`) but has **no ReBAR (`0x0015`) support**, so ReBAR requires `Setup +0x2A = 1` plus a pre-`PciBus` DXE driver in Dell DXE FV.

## Offline acceptance (`build/p1v2/`)

- **Toolchain:** VS2022 Community, EDK2 `edk2-stable202611`, NASM 3.02, Python 3.13.12, QEMU 11.2.0 / OVMF (`edk2-stable202608-prebuilt.qemu.org`).
- **Hardening in `T5810Probe.efi` v2:**
  - `#GP` exception recovery handler (`EFI_CPU_ARCH_PROTOCOL` `EXCEPT_X64_GP_FAULT` + `X64/MsrSafe.nasm` exact RIP labels) guards every MSR read (`0x3A`, `0xCE`, `0x13A`, `0x150`, `0x194`, `0x1A2`, `0x19C`, `0x1B1`, `0x1AD`, `0x1AE`, `0x1AF`, `0x606`, `0x610`, `0x611`, `0x620`), logging `GP_FAULT` cleanly instead of hanging POST.
  - Added CPUID.06H DTS/PTM gating and decoding for TjMax/core/package temps, RAPL PL1/PL2 watts, uncore ratios, PCH LPC `00:1F.0` decode + `SCH5545` SIO `0x2E`/`0x2F` enumeration + passive EMI/`0x910` status, 64-bit `ExtendedRegister` IMC `0x200..0x23C` (`TCDBP`/`TCRFP`) & `DIMMMTR`/`MCMTR` decode, and DDR4 SPD EE1004 `SPA0`/`SPA1` (`0x36`/`0x37`) Page 0+1 read with guaranteed `SPA0` restore. Still 100% read-only on hardware (no NVRAM/MSR/EC/voltage writes).
- **OVMF verification (all 5 passed with zero `ASSERT` in `debug.txt`):**
  - `real` (production): `PASS`, SHA-256 `2c7ebcde3cb4bfb4699ed8add5e1a08febe5c70157ddc9126108901b05d4f185` (`GP handler installed=Success`, `END T5810 status=OK`, no Dell stores fabricated).
  - `gp` (`#GP` recovery proof): `PASS`, SHA-256 `d305572b231d3395b8b164c8226efd7a1dd6c51bb06be8dccb1bf20b38f87d78` — logged `GP_TEST valid MSR 0xc0000080 (IA32_EFER) ok=1 val=0x0000000000000D00` and `GP_TEST invalid MSR 0x802 ok=0 fault=GP_FAULT catches=1`, continuing cleanly to `END T5810 status=OK`.
  - `v4` (locked v4 mock): `PASS`, SHA-256 `207bb7f68a6a927323f9402746b08f2da69670bae433a67bb91729b21f5b5971`.
  - `v3` (locked v3 mock): `PASS`, SHA-256 `491bb5f84ccdcf6b9099c67b121e3f4ab384bf5cf28e109aa5df7a984c1d69cb`.
  - `unlocked` (unlocked v3 mock): `PASS`, SHA-256 `067d08fd287c28937bd7e453f68d59471e7927ee79adbc10b5eef06cae84dd79`.

## GitHub repo hygiene

- Remote: `https://github.com/frankr2994/Dell-C612-Bios-Mods.git` (`main`).
- Audited `.gitignore` strictly excludes all SPI/BIOS dumps (`Dell/`, `*.bin`, `*.rom`, `*.fd`, `*.img`, `*.exe`), machine-specific exports, `decomp/`, `pe/`, `project/`, `DSDT.*`, raw `*.ifr.txt`, `runs/`, `toolchain/`, mock/test probe builds (`bin/{smoke,v3,v4,unlocked,gp}/`), NDA PDFs, and unrelated Gigabyte X99 / `BIOSData` files. Zero sensitive files are tracked.

## Resume gate

Wait for explicit user direction. Offline Phase 1 is complete; next steps are either (a) physical T5810 read-only capture using `build/p1v2/bin/real/` (cold + S3 resume logs + live `IntelSetup.bin`/`Setup.bin` backups kept private), or (b) user-approved offline Phase 2 work starting from the A34 IFR index and synthetic fixtures. Keep all real write paths disabled until live identity, stores, attributes, policy effects and recovery have been validated. Preserve original images, use versioned build directories and SHA-256 manifests, retain Dell BDS/AMITSE and fallback entry, require two-failure safe mode and a recovery mechanism for pre-DXE training failures before OC work, and recheck all stock padding, FIT, ACPI and region differences before any Phase 5 image. Stop at each requested review gate.
