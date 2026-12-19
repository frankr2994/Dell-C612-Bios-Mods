# T5810 A34 Stage 5C-WithTBU (GUI Fix) Hardware Bring-Up

**Offline-verified / pending physical T5810 bench testing. STOP — do not
flash or publish a GitHub Release.**
The physical T5810 capture prerequisite in `AGENTS.md` was waived strictly
for offline compilation, OVMF simulation, and local 8 MiB / 16 MiB ROM
assembly. No physical Boot Guard reading, stock cold/S3 evidence, verified
variable backups, external SPI recovery test, or live silicon `MSR 0x79`
late-load has been performed.

- Private 16 MiB candidate:
  `build/p5v5/out/T5810-A34-Mod-Stage5C-WithTBU-16M.bin`
  (`16,777,216` B, SHA-256 `dc6d1a578e6e8ee4fd0c7239d2e41c7a702cacdc3df3bd363fea18d5befce3d6`)
- Factory 8 MiB region:
  `build/p5v5/out/T5810-A34-Mod-Stage5C-WithTBU-8M-BiosRegion.bin`
  (`8,388,608` B, SHA-256 `214a64e3dc29bd9b7b60bb4a27a1d174c553044de391a17f58a1539a877455a8`)
- [Interactive TBU GUI & OVMF coverage](../p3v3/README.md)
- [Frozen WithTBU DXE & OVMF coverage](../p4v4/README.md)
- [Static microcode/FIT/S3 audit](../p4v4/tbu-static-notes.md)
- [Offline ROM verification report](Phase5-WithTBU-GuiFix-Verification.md)
- [Baseline stock evidence & external SPI recovery checklist](../p5v2/HARDWARE-BRINGUP.md)

## Caveats before any bench test

1. **Unlocked Haswell-EP v3 (`0x306F2`) CPUs (ACTIVE CAVEAT):** Unlocked v3
   parts share CPUID `0x306F2` with locked v3 parts. Removing `0x306F2`
   from the early Microcode FV/FIT leaves unlocked v3 CPUs without early
   microcode coverage as well, while `T5810ModInitDxe-WithTBU.efi` skips
   unlocked v3 CPUs (`CpuArchetype != T5810_CPU_LOCKED_V3`). **Use
   `Stage 5C-NoTBU` (`build/p5v3/`) on unlocked Haswell-EP v3 CPUs.** A
   future driver revision is required if late-loading `0x306F2` on unlocked
   v3 CPUs is desired.
2. **GUI TBU flag behavior (RESOLVED in `build/p3v3/`):**
   `build/p3v3/T5810Gui-Active.efi` natively exposes `TbuV3Enabled` on
   locked Haswell-EP v3 (Tab 2 `OC & Power` row 0 and `F9` OC Profiles),
   preserves it across `F9` edits/saves/loads and `F10` commits, displays
   live `MSR 0x8B` / TBU state, and warns when `TbuV3Enabled == 1` while
   `C3 Report` (`+0x6A`) or `C6 Report` (`+0x6B`) is enabled. The offline
   `tbu_profile.py` workaround is no longer required.

## 1. Mandatory stock A34 & recovery prerequisites (unchanged)

Complete all baseline prerequisites from
[build/p5v2/HARDWARE-BRINGUP.md](../p5v2/HARDWARE-BRINGUP.md) before
requesting hardware test authorization:

- [ ] Run production `build/p1v2/T5810Probe.efi` (`2c7ebcde...`) from
      FAT32 UEFI USB on stock A34 (cold boot + true OS S3 sleep/resume).
- [ ] Record raw `MSR 0x13A` and confirm Boot Guard policy does not block
      the modified BIOS region (`0x8B0000..0xFFFFFF`) or FIT/Microcode FV.
- [ ] Save private backups of `IntelSetup.bin` (`5,726` B) and `Setup.bin`
      (`1,009` B), verifying exact runtime variable attributes under
      `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`.
- [ ] Perform two independent external SPI reads (`16,777,216` B) with
      matching SHA-256 and prove full chip erase/restore/readback recovery
      on spare hardware before programming the target board.
- [ ] Confirm `Stage 5B` read-only and `Stage 5C-NoTBU` baseline stability
      before enabling `Stage 5C-WithTBU` on a locked Haswell-EP v3 CPU.

## 2. Stage 5C-WithTBU specific bench checks (locked v3 `0x306F2`)

Execute in order only after explicit hardware authorization:

1. **First boot with `TbuV3Enabled = 0` (stock late-load path):**
   - [ ] Confirm POST succeeds with `0x306F2` absent from FIT/Microcode FV
         (and verify Broadwell-EP `0x406F1` still boots cleanly if tested
         on a v4 CPU, proving compacted FIT/Microcode FV scanning works).
   - [ ] Verify `T5810ModInitDxe` dispatches after `EFI_MP_SERVICES_PROTOCOL`,
         `EFI_CPU_ARCH_PROTOCOL`, `EFI_SMBIOS_PROTOCOL`, and NVRAM write
         services, yet before `PciBus::Start()` and `ExitPmAuth`.
   - [ ] Confirm `Tbu.c` locates `5810C306-C612-4A34-B404-202612190004`,
         validates checksum/CRC32 (`0x72998099`), and late-loads stock
         microcode `0x43` across BSP and **all APs** via `MSR 0x79`.
   - [ ] Press `F2` to enter `T5810Gui` (`p3v3`), verify Dashboard reads
         `MSR 0x8B = 0x00000043 (Stock Microcode Loaded)`, and verify
         `TbuV3Enabled = 0` in Tab 2 and `F9`.
2. **In-GUI TBU configuration & precondition gating checks:**
   - [ ] In `T5810Gui`, toggle `TbuV3Enabled` to `1` while `C3 Report` /
         `C6 Report` are enabled and confirm the amber C3/C6 stability
         warning displays and that DXE blocks TBU / reloads `0x43` on boot.
   - [ ] Set `IntelSetup +0x1271 = 1` (OC Lock Disabled), `+0x14B3 = 0`
         (PEI OcInit Idle), `+0x6A = 0` (C3 Report Disabled), `+0x6B = 0`
         (C6 Report Disabled), enable `TbuV3Enabled = 1`, save an `F9`
         profile slot, and commit via `F10`. Confirm `TbuV3Enabled = 1`
         persists across reboot.
   - [ ] Trigger 2-failure watchdog Safe Mode (`SafeModeActive == 1`) and
         confirm Boot 3 late-loads stock `0x43` on all CPUs while bypassing
         OC, FIVR, ReBAR, S3 replay, and the F2 hook (stock AMITSE intact).
3. **Experimental TBU ON bench test (`TbuV3Enabled = 1`, locked v3 only):**
   - [ ] Confirm `MSR 0x8B` reads `0` on BSP and every AP before ratio
         programming, and `T5810Gui` Dashboard reports `Rev 0x0 Active`.
   - [ ] Confirm `MSR 0x194[20:17] == 0`, OC Mailbox command `0x01` returns
         completion `0`, and `MSR 0x1AD..0x1AF` writes read back identically
         (bounded ratio `10..45`, semaphore bit 63 set on `0x1AF`).
   - [ ] Measure actual per-core sustained frequencies, package power,
         VRM/CPU temperatures, and stability under load (an accepted MSR
         write does not prove sustained frequency or persistence across OS
         microcode loaders such as `mcupdate_GenuineIntel.dll` or Linux
         early microcode).
4. **S3 Sleep/Resume verification (critical limitation):**
   - [ ] Verify the `< 4 GiB` `EfiACPIMemoryNVS` guarded IA32 replay thunk
         (`X64/S3Guard.nasm`, `DISPATCH 0x08`) re-checks CPUID `0x306F2`,
         cold BSP revision, and `MSR 0x194[20:17]`, and bounds `MSR 0x150`
         `RUN_BUSY` polling (1,000 iterations).
   - [ ] **Check per-core (BSP + every AP) `MSR 0x8B` after S3 resume**
         in both TBU ON and TBU OFF / Safe Mode states. Because Dell A34
         `S3Resume.efi` runs BSP-only IA32 `DISPATCH` without DXE MP
         services, AP microcode revision after S3 is **unverified offline**
         and must be measured on hardware before relying on S3.
   - [ ] Stop immediately on any hang, unexpected microcode revision on an
         AP, thermal excursion, mailbox timeout, or boot-script error;
         archive sanitized logs under `docs/hardware-runs/` and restore
         from external SPI backup if needed.
