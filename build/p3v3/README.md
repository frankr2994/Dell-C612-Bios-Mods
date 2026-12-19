# T5810Gui Active WithTBU (`build/p3v3/`)

**Offline-verified / pending physical T5810 bench testing. Do not flash.**
Active-write GOP UEFI Setup application pairing with frozen
`build/p4v4/T5810ModInitDxe-WithTBU.efi`. Eliminates the offline
`tbu_profile.py` workaround by exposing `TbuV3Enabled` directly inside
Setup on locked Haswell-EP v3 (`0x306F2`) CPUs while preserving all
production safety gates and clamps.

```powershell
python build/p3v3/compile.py active real v4 v3 unlocked
python build/p3v3/run.py
```

- `T5810Gui-Active.efi`: `123,392` bytes raw (`40,324` bytes EDK2 LZMA,
  well below the `300 KiB` gate), SHA-256
  `eadb5127f0c045348ac0e4ed488fd0ef13b0a099c9113f5e9f4fecd1a0b00469`.
- FFS Application GUID (unchanged): `5810D303-C612-4A34-8B2E-202612190003`.
- Compile-time flags on `active`: `T5810_ALLOW_REAL_NVRAM_WRITE=1`,
  `T5810_OVMF_MOCK_BUILD=0`, `T5810_TEST_PROFILE=0` (`real` regression
  keeps read-only defaults). Zero `WRMSR` (`0F 30`) opcodes.
- Shared `ConfigLib` remains untouched in `build/p2v1/`; hard FIVR clamps
  (`±150 mV`, Core/CLR override caps), 2-failure Safe Mode watchdog clear,
  and `T5810_FFLAG_PRE_DXE_MRC_RISK` lock protection remain intact.

## Changes vs. frozen `build/p3v2/`

1. **Interactive `TbuV3Enabled` toggle & preservation (locked v3 only):**
   - Exposes `T5810ModConfig: Haswell-EP v3 TBU Mode` (`0` = Off / Stock
     `0x306F2` Late-Load, `1` = On / Rev-`0x0` TBU) on Tab 2 (`OC & Power`,
     row 0) and in the `F9` OC Profiles modal (`mSetting = 10`) on locked
     Haswell-EP v3 (`0x306F2`) systems only.
   - Keeps `TbuV3Enabled` hidden/read-only-disabled (`0`) on Broadwell-EP
     v4 (`0x406F1`) and unlocked CPUs.
   - Preserves `TbuV3Enabled` across GUI startup, `F9` DXE edits, `F9`
     slot saves/loads, and `F10` Commit & Verify writes using the exact
     `240`-byte `T5810ModConfig` v0201 CRC32 layout expected by
     `build/p4v4/T5810ModInitDxe-WithTBU.efi`.
2. **`MSR 0x8B` status & C3/C6 stability warning:**
   - Reads `MSR 0x8B` (`IA32_BIOS_SIGN_ID`, `#GP`-guarded `RDMSR` only)
     and displays live microcode revision + locked-v3 TBU state
     (`Rev 0x0 Active` vs. `Stock Microcode Loaded`) on the Dashboard,
     Control Inspector, and `F9` modal.
   - Displays an amber stability warning banner in Tab 2 (`OC & Power`),
     Control Inspector, `F9` modal, and `F10` diff modal whenever
     `TbuV3Enabled == 1` while `IntelSetup` `C3 Report` (`+0x006A`) or
     `C6 Report` (`+0x006B`) is enabled (matching `p4v4`'s `v3-tbu-c6`
     gating).

## OVMF verification

`python build/p3v3/run.py` passed **49/49 checks across 7 QEMU/OVMF boots
with 0 OVMF ASSERTs and 22 captured PNGs**:

- `real` (4/4) & `active` (5/5): 1280x720 GOP render, `canWrite=0` on
  virtual Q35, `F10` Commit hard-blocked (`Write Protected`), clean exit.
- `v4` (7/7): `ucode=0xB000038`, `TbuV3Enabled` hidden on Tab 2
  (`items=20 hidden=50`) and blocked in `F9` (`DXE_BLOCKED edit=10`).
- `v3` Boot 1 + Boot 2 (18/18):
  - Boot 1 (`0x43` stock): Tab 2 exposes TBU toggle (`items=54 hidden=17`);
    toggling `0 -> 1` triggers C3/C6 stability warning (`c3=1 c6=1 cstate_warn=1`);
    `F9` PL1 edit + Slot 3 save preserves `TbuV3Enabled == 1`; persisted
    `240`-byte `T5810ModConfig` round-trips byte-for-byte + CRC32 through
    `build/p4v4/tbu_profile.py`.
  - Boot 2 (same `vars.fd` + `REV0.TXT`): `TbuV3Enabled == 1` survives
    reboot, Dashboard displays `Rev 0x0 Active`, loading Slot 3 preserves
    `TbuV3Enabled == 1`, toggling `1 -> 0` in `F9` + `F10` Commit & Verify
    persists `TbuV3Enabled == 0` with valid CRC32.
- `unlocked` Boot 1 + Boot 2 Safe Mode (15/15): Tab 2 hides TBU
  (`items=70 hidden=0`), `F9` blocks TBU enable (`tbu=0`), `F10` commits
  C75 + ReBAR with `TbuV3Enabled == 0`, 2-failure watchdog triggers Safe
  Mode on Boot 3 and `F9` `[W]` clears it cleanly.

No physical Dell Precision T5810 POST or hardware NVRAM write has been
executed. See [Stage 5C-WithTBU hardware bring-up](../p5v5/HARDWARE-BRINGUP.md).
