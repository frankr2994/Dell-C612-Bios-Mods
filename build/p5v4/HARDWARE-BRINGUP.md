# T5810 A34 Stage 5C-WithTBU Hardware Bring-Up

**Offline-verified / pending physical T5810 bench testing. STOP — do not
flash or publish a GitHub Release.**
The physical T5810 capture prerequisite in `AGENTS.md` was waived strictly
for offline compilation, OVMF simulation, and local 8 MiB / 16 MiB ROM
assembly. No physical Boot Guard reading, stock cold/S3 evidence, verified
variable backups, external SPI recovery test, or live silicon `MSR 0x79`
late-load has been performed.

- Private 16 MiB candidate:
  `build/p5v4/out/T5810-A34-Mod-Stage5C-WithTBU-16M.bin`
  (`16,777,216` B, SHA-256 `badd3d0204ea075db96d02406fa603cf61d83741aa0c8469cfd8fc367bee6080`)
- Factory 8 MiB region:
  `build/p5v4/out/T5810-A34-Mod-Stage5C-WithTBU-8M-BiosRegion.bin`
  (`8,388,608` B, SHA-256 `391f428bb3b0600b0ef51a7783aa7f3598760e443ac75cf5fa28644d4b2d8c79`)
- [WithTBU DXE & OVMF coverage](../p4v4/README.md)
- [Static microcode/FIT/S3 audit](../p4v4/tbu-static-notes.md)
- [Offline ROM verification report](Phase5-WithTBU-Verification.md)
- [Baseline stock evidence & external SPI recovery checklist](../p5v2/HARDWARE-BRINGUP.md)

## Known caveats before any bench test

1. **Unlocked Haswell-EP v3 (`0x306F2`) CPUs:** Unlocked v3 parts share
   CPUID `0x306F2` with locked v3 parts. Removing `0x306F2` from the early
   Microcode FV/FIT leaves unlocked v3 CPUs without early microcode
   coverage as well, while `T5810ModInitDxe-WithTBU.efi` skips unlocked
   v3 CPUs (`CpuArchetype != T5810_CPU_LOCKED_V3`). **Use `Stage 5C-NoTBU`
   (`build/p5v3/`) on unlocked Haswell-EP v3 CPUs.** A future driver
   revision is required if late-loading `0x306F2` on unlocked v3 CPUs is
   desired.
2. **GUI TBU flag cleared on profile edits:** Frozen
   `build/p3v2/T5810Gui-Active.efi` resets `ActiveSettings.TbuV3Enabled`
   to `0` whenever a profile is edited and saved in Setup. Use the offline
   config editor `build/p4v4/tbu_profile.py` to toggle the flag on raw
   v0201 `T5810ModConfig` payloads until a future `build/p3v3/` GUI update
   adds native TBU toggling.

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
   - [ ] Confirm `MSR 0x8B` reads `0x43` on every logical thread in OS/EFI
         and that `TbuV3State == Locked` with zero OC mailbox unlock writes.
2. **Precondition gating checks (fail-closed behavior):**
   - [ ] Confirm TBU is blocked and stock `0x43` is late-loaded on all CPUs
         if C6 reporting (`IntelSetup +0x6A` or `+0x6B`) is enabled, if
         `IntelSetup +0x1271 != 1` (OC lock enabled), or if `IntelSetup
         +0x14B3 != 0` (PEI `OcInit` enabled).
   - [ ] Trigger 2-failure watchdog Safe Mode (`SafeModeActive == 1`) and
         confirm Boot 3 late-loads stock `0x43` on all CPUs while bypassing
         OC, FIVR, ReBAR, S3 replay, and the F2 hook (stock AMITSE intact).
3. **Experimental TBU ON bench test (`TbuV3Enabled = 1`, locked v3 only):**
   - [ ] Confirm `IntelSetup +0x1271 = 1`, `+0x14B3 = 0`, `+0x6A = 0`,
         `+0x6B = 0`, and that `MSR 0x8B` reads `0` on BSP and every AP
         before ratio programming.
   - [ ] Confirm `MSR 0x194[20:17] == 0`, OC Mailbox command `0x01` returns
         completion `0`, and `MSR 0x1AD..0x1AF` writes read back identically
         (bounded ratio `10..45`, semaphore bit 63 set on `0x1AF`).
   - [ ] Measure actual per-core sustained frequencies, package power,
         VRM/CPU temperatures, and stability under load (remember: an
         accepted MSR write does not by itself prove sustained all-core
         turbo or persistence across OS microcode loaders such as
         `mcupdate_GenuineIntel.dll` or Linux early microcode).
4. **S3 Sleep/Resume verification (critical limitation):**
   - [ ] Verify the `< 4 GiB` `EfiACPIMemoryNVS` guarded IA32 replay thunk
         (`X64/S3Guard.nasm`, `DISPATCH 0x08`) re-checks CPUID `0x306F2`,
         cold BSP revision, and `MSR 0x194[20:17]`, and bounds `MSR 0x150`
         `RUN_BUSY` polling (1,000 iterations).
   - [ ] **Check per-core (BSP + every AP) `MSR 0x8B` after S3 resume**
         in both TBU ON and TBU OFF / Safe Mode states. Because Dell A34
         `S3Resume.efi` runs BSP-only IA32 `DISPATCH` without DXE MP
         services, AP microcode revision after S3 is **unverified offline**
         and must be measured on hardware before relying on S3 with either
         TBU ON or TBU OFF.
   - [ ] Stop immediately on any hang, unexpected microcode revision on an
         AP, thermal excursion, mailbox timeout, or boot-script error;
         archive sanitized logs under `docs/hardware-runs/` and restore
         from external SPI backup if needed.
