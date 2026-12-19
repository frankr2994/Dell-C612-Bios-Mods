# T5810ModInitDxe WithTBU (Stage 5C Offline)

**Offline-verified / pending physical T5810 bench testing. Do not flash.**
The active `stage5c-withtbu` driver enables native NVRAM, hardware apply,
F2 hotkey interception, and configurable Haswell-EP v3 (`0x306F2`) Turbo
Boost Unlock (TBU) with BSP+AP `EFI_MP_SERVICES_PROTOCOL` / `MSR 0x79`
late microcode loading. Physical T5810 captures, Boot Guard confirmation,
private NVRAM backups, and external SPI recovery remain required before
any hardware use.

```powershell
python build/p4v4/compile.py
python build/p4v4/run.py
```

- `T5810ModInitDxe-WithTBU.efi`: `42,496` bytes raw (`13,648` bytes EDK2 LZMA),
  SHA-256 `d119b42e274df85fa1af80cf8a3741b055b6f050d53fc5e1388fea5d2ad82838`.
- FFS GUID `5810D4E0-C612-4A34-B401-202612190001` (`EFI_FV_FILETYPE_DRIVER`).
- Extended 90-byte DXE DEPEX: `gEfiVariableArchProtocolGuid AND
  gEfiVariableWriteArchProtocolGuid AND gEfiMpServiceProtocolGuid AND
  gEfiCpuArchProtocolGuid AND gEfiSmbiosProtocolGuid`.
- Relocated stock `0x306F2` microcode FFS GUID:
  `5810C306-C612-4A34-B404-202612190004` (`EFI_FV_FILETYPE_FREEFORM`,
  raw section, `34,816` bytes, rev `0x43`, CRC32 `0x72998099`).
- Shared `ConfigLib` remains untouched in `build/p2v1/`; native runtime
  checks remain in `build/p3v2/RuntimeChecks.h`. Pre-implementation static
  analysis is documented in [tbu-static-notes.md](tbu-static-notes.md).

## Runtime behavior

- **Native identity & safety gates:** Only `stage5c-withtbu` (and the
  regression `stage5c-notbu` target) compiles with all three native gates
  at `1` and mock/test profile at `0`. On boot it validates Dell Precision
  T5810 A34 SMBIOS identity, exact `IntelSetup`/`Setup` lengths and
  attributes, and runs the 2-failure Safe Mode watchdog before applying
  custom settings. `T5810_FFLAG_PRE_DXE_MRC_RISK` stays locked.
- **TBU ON (locked Haswell-EP v3 `0x306F2` only):** Requires
  `CpuArchetype == T5810_CPU_LOCKED_V3`, `SafeModeActive == 0`,
  `ActiveSettings.TbuV3Enabled == 1`, `IntelSetup +0x1271 == 1` (OC lock
  disabled), `IntelSetup +0x14B3 == 0` (PEI `OcInit` idle), C6 reporting
  disabled (`IntelSetup +0x6A == 0` and `+0x6B == 0`), a valid profile,
  an available `EFI_S3_SAVE_STATE_PROTOCOL`, and every enabled processor
  reporting microcode revision `0` via serialized BSP+AP `VisitAll()`.
  Programs `MSR 0x1AD..0x1AF` (with readback verification and rollback on
  mismatch) and queues the mailbox capability read, ratios, limits, and
  verified FIVR writes into the guarded IA32 S3 replay thunk
  (`X64/S3Guard.nasm`, registered via `DISPATCH 0x08` below 4 GiB).
- **TBU OFF / Safe Mode / Precondition failure:** Locates the relocated
  `0x306F2` RAW section by `T5810_UCODE_306F2_FFS_GUID`, validates header
  fields, 32-bit additive checksum (`== 0`), and CRC32 (`0x72998099`),
  then late-loads `MSR 0x79` serially on BSP and all APs via
  `EFI_MP_SERVICES_PROTOCOL` with revision `0x43` readback. Corrupt or
  missing patches fail closed with zero hardware writes.

## Verified caveats

1. **Unlocked Haswell-EP v3 (`0x306F2`) CPUs:** Unlocked v3 SKUs (e.g.
   E5-1650/1660/1680 v3) share CPUID `0x306F2` with locked v3 SKUs.
   Removing `0x306F2` from the early Microcode FV/FIT in `WithTBU`
   removes pre-DXE microcode loading for unlocked v3 CPUs as well, while
   `Tbu.c` skips any CPU with `CpuArchetype != T5810_CPU_LOCKED_V3`.
   **Use `Stage 5C-NoTBU` (`build/p5v3/`) for unlocked v3 CPUs.** A future
   follow-up can late-load stock `0x306F2` on unlocked v3 CPUs if a single
   unified ROM is desired.
2. **GUI TBU flag behavior & offline config editor workaround:** Frozen
   `build/p3v2/T5810Gui-Active.efi` zeroes `ActiveSettings.TbuV3Enabled`
   whenever a profile is edited and saved in the GUI. Until a future
   `build/p3v3/` GUI update adds in-GUI TBU toggling, use the included
   offline payload editor to toggle the flag on a raw `240`-byte
   `T5810ModConfig` v0201 payload with CRC32 validation and Safe Mode
   guarding:
   ```powershell
   python build/p4v4/tbu_profile.py on  .\modconfig-in.bin .\modconfig-tbu-on.bin
   python build/p4v4/tbu_profile.py off .\modconfig-in.bin .\modconfig-tbu-off.bin
   ```

## OVMF evidence

`python build/p4v4/run.py` passed **28 QEMU/OVMF boots, 282/282 checks,
0 OVMF ASSERTs** (9 new WithTBU boots / 85 checks + 19 NoTBU/Stage 5B/
Phase 4 regression boots / 197 checks):

- `stage5c-withtbu` (17/17): native gates compiled; virtual Q35 denied
  with zero HW/NVRAM/S3 writes; exact clamp boundaries verified.
- `v3-tbu-on` (10/10, 4-vCPU SMP): all 4 CPUs verified at rev 0
  (`CPU 4/4 MSR79 0`), TBU ratios + PL/Ring/FIVR verified, 10-record
  guarded IA32 S3 replay table verified.
- `v3-tbu-off` (9/9, 4-vCPU SMP): FV2 RAW section read and BSP+3 AP
  `MSR 0x79` late-load (`CPU 4/4 MSR79 4`, rev `0x43`), no unlock.
- `v3-tbu-safemode` (10/10, 4-vCPU SMP): Safe Mode restores stock `0x43`
  on all 4 CPUs and bypasses OC, S3, and F2 hooks.
- `v3-tbu-corrupt` (8/8, 4-vCPU SMP): 1-bit patch corruption rejected,
  zero HW writes, fail-closed.
- `v3-tbu-c6` (9/9, 4-vCPU SMP): C6 reporting enabled (`+0x6A/+0x6B`)
  blocks TBU and reloads stock `0x43` on all 4 CPUs.
- `v3-tbu-patched` (8/8, 4-vCPU SMP): non-zero revision blocks TBU with
  zero HW writes (`CPU 0/4 MSR79 0`).
- `v4-untouched` (7/7) and `unlocked-untouched` (7/7): Broadwell-EP
  `0x406F1` and unlocked v3 `0x306F2` perform zero patch lookup or MSR
  modification.
- `tbu_profile.py`: offline `on`/`off`, CRC32 recomputation, and Safe Mode
  refusal verified.

No physical T5810 POST, real `MSR 0x79` silicon microcode load, or true
hardware S3 resume has been executed. See
[Stage 5C-WithTBU hardware bring-up](../p5v4/HARDWARE-BRINGUP.md).
