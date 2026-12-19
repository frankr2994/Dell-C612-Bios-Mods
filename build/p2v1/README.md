# Dell Precision T5810 A34 — Offline Phase 2 (`build/p2v1/`)

Verified configuration backend, hardware-first Requested-vs-Actual policy evaluator, versioned OC profile & 2-failure Safe Mode watchdog library (`T5810ConfigLib`), and read-only `DellEcIo`/`PwsEc` telemetry spec.

**Safety boundary:** Real-hardware NVRAM writes remain **disabled at both compile time and runtime** (`T5810_ALLOW_REAL_NVRAM_WRITE == 0`). Only isolated QEMU/OVMF TCG mock builds permit guest pflash writes. No original ROM/SPI image or `build/p1v1/`/`build/p1v2/` artifact is modified.

## Contents

- `gen_profile.py` -> `ConfigLib/Include/T5810BoardProfile.h` — Deterministic generator parsing `build/phase0-A34-v01/IFR-questions.csv` into 100 strongly-typed A34 controls (`IntelSetup` `0x165E` B, `Setup` `0x03F1` B, explicit `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9` scopes, inverted `C75` polarity flag, hard voltage clamps, UI dependencies, and `RequiresHardwareValidation = TRUE` on every field).
- `ConfigLib/` — Self-contained EDK2 package (`ConfigLib.dec`, `ConfigLib.dsc`, `T5810ConfigLib`) structured for direct linking by Phase 3 (`T5810Gui.efi`) and Phase 4 (`T5810ModInitDxe`):
  - `Lib/NvramStore.c` — Dual safety gate, exact-length store load, pre-change backup snapshot, in-memory staging, diff tracking, `SetVariable` + immediate byte-for-byte readback, rollback, and explicit inverted-polarity `C75` (`+1271h`) helpers.
  - `Lib/PolicyEval.c` — Hardware-first CPU archetype gating (`locked-v4`, `locked-v3`, `unlocked-v3`) and 6-state evaluator (`Verified`, `Pending`, `Locked`, `Mismatch`, `Unsupported`, `Unknown`).
  - `Lib/ModConfig.c` — Versioned, IEEE CRC32-checked `T5810ModConfig` NVRAM struct (dedicated GUID `5810C612-A340-4B2E-9158-10D311C61201`), 3 named OC profiles, hard voltage/power/Xeon-current clamps, and 2-consecutive-failure Safe Mode watchdog.
  - `Test/T5810ConfigTest.c` — Automated OVMF verification harness.
- `ec-telemetry-notes.md` — Read-only static addendum documenting `DellEcIo` (`A48E3FDC-...`), `0x910`/`0x911` mailbox protocol, `PwsEcDxe` (`94FBA9BC-...`, EC cmd `0xC9`), and the T5810's 9 board temperature sensors + 5 fan channels (`DellAdvSysMgmtConfigDxe`).
- `build.cmd`, `compile.py`, `run.py` — Reproducible EDK2 build + QEMU/OVMF test runner.
- `T5810ConfigTest.efi` / `bin/real/EFI/BOOT/BOOTX64.EFI` — Production-gated (`real`, write-blocked) test binary.
- `SHA256SUMS.txt` — SHA-256 manifest of all tracked `build/p2v1/` files.

## Pre-DXE Memory Training Recovery Gate

A DXE boot watchdog (`T5810WatchdogBeginBoot` / `T5810WatchdogMarkBootSuccess`) executes **after** PEI memory initialization (MRC). If aggressive DDR4 frequency, voltage, or timing overrides cause an MRC hang or reset loop during PEI, DXE code never runs and cannot roll back those settings.

Accordingly, all `T5810_CAT_MEMORY_ECC` fields carry `T5810_FFLAG_PRE_DXE_MRC_RISK` and are **strictly blocked from staging** (`EFI_ACCESS_DENIED`) unless `Caps->PreDxeRecoveryVerified == TRUE` (indicating a verified CMOS/NVRAM recovery jumper path or validated PEI recovery guard is in place).

## Reproduce Locally

```powershell
# 1. Regenerate T5810BoardProfile.h deterministically from A34 IFR-questions.csv
python build/p2v1/gen_profile.py

# 2. Build all targets (real + 3 OVMF mock archetypes)
python build/p2v1/compile.py v4 v3 unlocked real

# 3. Run automated QEMU/OVMF verification across all 4 targets
python build/p2v1/run.py real v4 v3 unlocked
```
