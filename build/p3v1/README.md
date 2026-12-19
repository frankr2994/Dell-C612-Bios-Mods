# Offline Phase 3 (`build/p3v1/`) — `T5810Gui.efi`

Compact native UEFI Graphical Setup & Telemetry Dashboard for the **Dell Precision T5810** (Intel C612 / Grantley / BIOS **A34**).

## Architecture & Size Budget

- **Standalone `UEFI_APPLICATION`** (`build/p3v1/GuiPkg/T5810Gui.inf`) linking directly against `build/p2v1/ConfigLib/` (`T5810ConfigLib`) via `PACKAGES_PATH` without modifying `build/p2v1/`.
- **Double-buffered GOP 2D renderer** (`GopDraw.c`) preferring `1280x720` (fallback `1024x768`, down to `800x600`) with a pre-rasterized 8×16 bitmap font (`Font8x16.h`, 1,648 B derived from EDK2 BSD-2-Clause-Patent `LaffStd.c` + 8 crisp UI glyphs) blitted tear-free via `EFI_GRAPHICS_OUTPUT_PROTOCOL.Blt(EfiBltBufferToVideo)`.
- **Dual Input:** First-class keyboard (`EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL` + `ConIn` fallback) plus optional software mouse cursor (`EFI_SIMPLE_POINTER_PROTOCOL`).
- **Hard Write-Safety Gate:** Production `real` build keeps `T5810_ALLOW_REAL_NVRAM_WRITE == 0` (`EFI_WRITE_PROTECTED` on all NVRAM commit/save paths), functioning as a 100% read-only interactive viewer on physical hardware until live Phase 1 logs and backups exist.
- **Hard Size Gate (`< 300 KiB` LZMA-compressed):**
  - Production `real` `T5810Gui.efi`: **114,688 B (112.0 KiB)** uncompressed, **36,260 B (35.4 KiB)** EDK2 `LzmaCompress` (11.8% of the 300 KiB budget; 2.1% of the 1.69 MiB free space in Dell DXE FV).
  - OVMF mock builds (`v4`, `v3`, `unlocked`): **125,952 B (123.0 KiB)** uncompressed, **38,598–38,618 B (37.7 KiB)** EDK2 `LzmaCompress`.

## Tabs, Inspector & Modals

1. **Top Status Bar & Safe Mode Banner:** Displays `T5810 A34 Custom UEFI`, detected CPU archetype badge + model, active OC profile, pending change count, write-safety pill (`READ-ONLY` / `OVMF MOCK`), GOP mode, and a full-width crimson Safe Mode alert banner whenever `OcBootWatchdog.SafeModeActive == 1`.
2. **Dashboard:** `#GP`-guarded CPU/MSR telemetry (ratios, `MSR 0x194` OC lock/bins, RAPL `0x610`, thermal `0x1A2`/`0x19C`/`0x1B1`, Core VID `0x198`, passive `0x150`), live `DELL_PWS_EC_PROTOCOL` (`94FBA9BC-...`) 9-temp / 5-fan readout (with explicit 0-EC-voltage-probe note), SMBIOS/IMC ECC status, and PCIe/ReBAR + Watchdog summary.
3. **OC & Power:** Hardware-first gating via `PolicyEval.c` (`locked-v4`: 20 visible / 50 gated; `locked-v3`: 53 visible / 17 gated exposing conditional v3 TBU + FIVR offsets; `unlocked-v3`: all 70 visible), decoded `1/8 A` `CB0`/`CB1`/`CB2` Amps, inverted `C75` display (`0`=Lock On, `1`=Lock Off), and clamped FIVR controls.
4. **Memory & ECC:** ECC Support, SPD-gated XMP, timings, and prominent `PRE_DXE_MRC_RISK` lock banners preventing unrecoverable PEI MRC overrides.
5. **PCIe & Storage:** Populated PCIe endpoint table (`BDF`, `VID:DID`, Link width/speed, ExtCap `0x0015` ReBAR & `0x0010` SR-IOV), `T5810ModConfig` ReBAR toggle/size rows, `Setup +0x2A` reflecting `Setup +0x70` (`0x2AD`) UI-grayed dependency, `MMIOH`/`MMIOL`, and IIO bifurcation.
6. **Hardware & Fans:** Full 9-sensor thermal table (`0..8`), 5-fan tachometer table (`EC 0, 2, 3, 4, 6`), EC protocol availability (`DellEcIo`/`PwsEc`/`AdvSysMgmt`), and read-only placeholder for future S3-persistent fan policies.
7. **Raw HII / Fallback:** Live `EFI_HII_DATABASE_PROTOCOL` FormSet enumerator plus Stock Setup fallback key (`F1` / `Shift+F2`) status & preview modal.
8. **Right-Hand Control Inspector:** Live Requested-vs-Actual badge, `VarStore` + hex offset + bit width + QID, staged/committed/actual raw vs. decoded values, IFR & safety clamps, polarity/dependency callouts, and `RequiresHardwareValidation` flag.
9. **Interactive Modals:** `F10` Save & Exit Diff Review (Commit & Verify / Discard / Exit / Cancel), `F9` OC Profiles & 2-Failure Safe Mode Watchdog (Load / Save / Reset Safe / Clear Safe Mode), and `F1` / `Shift+F2` Stock Setup Fallback Preview.

## Build, Verify & Interactive Launch

```powershell
# Compile all 4 targets and assert < 300 KiB LZMA gate
python build/p3v1/compile.py real v4 v3 unlocked

# Run full automated QEMU/OVMF visual + functional verification suite (22 checks, 16 PNGs)
python build/p3v1/run.py real v4 v3 unlocked

# Launch a live interactive QEMU window (keyboard + mouse) for manual testing
python build/p3v1/run.py --interactive unlocked
```

Keyboard controls: `Left`/`Right`/`Tab` or `1`–`6` switch tabs; `Up`/`Down`/`PgUp`/`PgDn` select rows; `Enter`/`Space`/`+`/`-` edit values; `H` toggle policy-hidden rows; `F5` discard staged changes; `F9` OC Profiles & Watchdog; `F10` Save & Exit Diff; `F1`/`Shift+F2` Stock Setup Fallback Preview; `ESC` back/exit.
