# Precision T5810 A34 | Offline Phase 4 (`build/p4v1/`) — `T5810ModInitDxe`

Early `DXE_DRIVER` (`T5810ModInitDxe.efi`) designed to sit inside the **Dell DXE FV (`BDB6C5ED-6BF3-4909-837C-353F6DCBB6A2`, 1.69 MiB free)** and dispatch before both `PciBus::Start()` (`Bds` step 2) and `ExitPmAuth`/`EndOfDxe` (`Bds` step 21). Links directly against `build/p2v1/ConfigLib/` (`T5810ConfigLib`) with zero edits to prior milestones.

> **Hardware Safety Gate:** The production `real` binary (`T5810ModInitDxe.efi` / `bin/real/T5810ModInitDxe.efi`) is compiled with `T5810_ALLOW_REAL_HW_APPLY == 0` and `T5810_ALLOW_REAL_NVRAM_WRITE == 0`. It performs **zero hardware writes and zero NVRAM writes** until physical T5810 cold + S3 probe captures and backups are verified. No SPI/BIOS ROM image has been assembled or modified.

---

## Deliverables

- [phase4-static-notes.md](phase4-static-notes.md) — Read-only static verification of A34 S3 Boot Script opcodes (`S3Save` + `S3Resume` + `BootScriptHide*`) and cold-boot `MSR 0x194` bit 20 / `OcInit` handoff.
- `DxePkg/` — EDK2 `DXE_DRIVER` package (`DxePkg.dec`, `DxePkg.dsc`, `T5810ModInitDxe.inf`, `Include/T5810DxeInternal.h`, `X64/MsrSafe.nasm`, `HwOps.c`, `S3Replay.c`, `OcEngine.c`, `ReBarHook.c`, `HotkeyHook.c`, `ModInitMain.c`) plus OVMF-only verification harness (`Harness/T5810DxeHarness.*`, `Harness/T5810StubGui.*`).
- `build.cmd` / `compile.py` — Builds `real`, `v4`, `v3`, `unlocked` + OVMF harness and measures raw + EDK2 `LzmaCompress` footprint against the Dell DXE FV budget.
- `run.py` — Automated 15-boot QEMU/OVMF verification suite (`real`, `v4`, `v3`, `unlocked`, `rebar`, `f2-hook`, and 3-boot persistent-pflash `safemode`).
- `SHA256SUMS.txt` — Integrity manifest for all tracked Phase 4 files.

## Binary Sizes & Combined Dell DXE FV Budget

| Module | Uncompressed PE32 | EDK2 `LzmaCompress` | Share of Dell DXE FV Free (`1,775,000 B`) |
| --- | ---: | ---: | ---: |
| `T5810ModInitDxe.efi` (`real`) | `28,160 B` (`27.5 KiB`) | `6,303 B` (`6.2 KiB`) | `0.36%` |
| `T5810Gui.efi` (`build/p3v1/`, `real`) | `114,688 B` (`112.0 KiB`) | `36,260 B` (`35.4 KiB`) | `2.04%` |
| **Combined (`GUI + DXE`)** | **`142,848 B` (`139.5 KiB`)** | **`42,563 B` (`41.6 KiB`)** | **`2.40%`** |

Mock DXE builds (`v4`, `v3`, `unlocked`, gitignored) are `33,792 B` raw / `9.0 KiB` LZMA.

## Automated QEMU/OVMF Verification Results

Command: `python build/p4v1/run.py`
Result: **15 QEMU/OVMF boots, 131/131 checks PASS, 0 OVMF ASSERTs** (`debug.txt` verified clean on every boot).

| Suite | Boots | Checks | Key Verified Behaviors |
| --- | ---: | ---: | --- |
| `real` | 1 | `12/12` | `T5810_ALLOW_REAL_HW_APPLY==0`, `0` HW writes, `0` NVRAM/volatile variable writes, `0` S3 writes, `AMI_POST_MANAGER_PROTOCOL` unhooked |
| `v4` (`v4`, `v4-clamp`) | 2 | `20/20` | `locked-v4` (`0x406F1`) PL1/PL2 & Ring verified, v3 TBU gated off, S3 `INFO(1)` + `MEM(2)` + `<4 GiB` IA32 `DISPATCH(1)` (`DISPATCH_2=0`), `ReadyToBoot` clear; FIVR/TBU rejected with `0` HW writes |
| `v3` | 1 | `13/13` | `locked-v3` (`0x306F2`) PL1/PL2 + MSR `0x150` Core/Ring/SA offsets readback-verified, Haswell-EP v3 TBU scaffold armed (stock ucode untouched), 4 MSRs queued in 61-byte IA32 NVS thunk with `pushad`/`popad`/`ret` + bounded `MSR 0x150` `RUN_BUSY` poll |
| `unlocked` (`unlocked`, `unlocked-clamp`) | 2 | `19/19` | `unlocked-v3` (`OC_BINS=7`) PL1/PL2 + Ring + 4 FIVR domains + `1225 mV` Core override + ReBAR Auto `16 GiB` + full S3 (`MEM(2)+PCI(1)+IA32_DISPATCH(1)`); `-200 mV` rejected by `±150 mV` clamp |
| `rebar` (`locked`, `cap4g`, `auto`) | 3 | `22/22` | Blocked (`LOCKED`, `0` PCI writes) when `Setup +0x2A == 0`; capped accurately `256M -> 4G` (`code 12`) when `ReBarTargetSizeCode=12`; `256M -> 16G` (`code 14`) when `Auto (0)` + S3 `PCI_CONFIG_WRITE` |
| `f2-hook` (`gui`, `fallback`, `missing-gui`) | 3 | `25/25` | Plain `F2` launches `T5810StubGui` via `LoadImage`/`StartImage` & clears watchdog; `Shift+F2` and `F1` route directly to stock `AMITSE`; missing GUI automatically falls through to stock `AMITSE` |
| `safemode` (`fail1` -> `fail2` -> `boot3`) | 3 | `20/20` | Real multi-boot pflash persistence (`vars.fd`): Boot 1 `att=1`, Boot 2 `att=2`, Boot 3 latches `SafeModeActive=1` and skips OC, FIVR, ReBAR, S3, and `F2` hook (plain `F2` enters stock `AMITSE`) |
