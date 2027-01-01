# Precision T5810 A34 Setup 3.5

## E5-1650 v3 benchmark preview

Open [Preview-1650.cmd](Preview-1650.cmd) for the six-core VM. It uses its own virtual storage in `runs/blasted-1650`. The previous unlocked preview still models the E5-1680 v3. Neither preview overclocks the host.

1. Press **B** in the classic interface, or choose **M.I.T. → Benchmark Turbo Ratios**. The first row changes all six limits together, starting from the one-core value. Each other row applies to a count of active cores. For example, the first row below Sync is the limit when one core is active, whichever core that happens to be.
2. Use **Up/Down** to navigate and **Left/Right** or **+/−** for one multiplier step. Raising a limit brings any lower values above it up to match. Lowering a limit brings any higher values below it down to match. For example, raising 6C to 48× keeps a 49× 1C limit and raises any lower 2C–5C limits to 48×. Auto entries start from the simulated reference table. **R** resets the draft to Auto. **Esc** cancels. **Enter** stages the complete table.
3. **F10** reviews *all* pending edits. **T** queues the complete edit set for one virtual session. Exit and relaunch the same preview to inspect it with **B**. **F5** discards edits. A subsequent launch returns to the saved settings unless another trial is explicitly queued. The benchmark table cannot be committed, and F9 profile slots exclude these six native fields.

The fixture uses simulated CPU readings and a nominal 100 MHz reference. Its 35–50× input range describes the editor. No frequency in that range is a validated result. The real GUI shows a read-only table when the model matches. There is no active unlocked-ratio writer in p4v5. The [bench notes](../../docs/e5-1650-v3-benchmark.md) cover the physical evidence and next measurement.

## Voltage entry

Open **M.I.T. → Advanced Voltage Settings** on the 1650 v3, or press **F9**, then **V**. Type whole millivolts and press **Enter** to stage the core override. For example, typing `1450` in the virtual preview models the owner's reported 1.45 V setting. Enter `0` to clear an override. **Tab** cycles through the remaining fields, including signed offsets. **Backspace** edits a number and **Esc** cancels a draft. Close F9 with **Esc**, then press **F10** to review changes. Offsets appear in core, ring, uncore and VCCU order. F9 saves voltage requests in virtual profiles. The six benchmark ratios are still one-session settings.

[The generator](board_fields.py) removes the project's narrower numeric ranges from all 12 voltage fields. Native settings follow the A34 IFR ranges and retain their dependencies. The separate DXE profile uses [the mailbox representation](FivrEncoding.h). It rejects numbers that cannot be encoded and never saturates them. These field boundaries say nothing about electrical safety. The default is Auto. CPU eligibility, power and current checks, memory training gates, recovery and the physical write locks are unchanged.

## Classic preview

Double-click [Preview-Classic.cmd](Preview-Classic.cmd) to open the unlocked v3 virtual machine. A 1024×768 GOP mode selects the classic layout. The original diagnostic renderer remains available with F2 or when that GOP mode is unavailable. The preview uses simulated components and private virtual disks.

Use Left and Right for tabs, Up and Down for rows, Enter to open a submenu or choice list, and Esc to cancel or go back. Space and +/- adjust settings directly. Press 4 for Peripherals, V for PCI slot details, F6 for sensors and F10 to review edits. The preview uses a separate virtual variable file under `runs/blasted-unlocked`.

The classic build uses the owner's local `261226204314.BMP` frame and Windows Verdana glyphs. Keep the generated header and binaries local. The reference supplies the frame, branding, tab artwork and background texture. The EFI application draws the settings, clock, selection stripe, menus and values. Run `python compile.py unlocked` from this directory to rebuild. The local build requires Pillow with FreeType support, the original BMP in the workspace root, and the same font file to reproduce the reviewed EFI hash.

This standalone, write-locked UEFI application extends [the slot inspector](../p3v4/README.md). It uses [ConfigLib 2.2](../p2v2/README.md) and the existing [DXE size policy](../p4v5/DxePkg/ReBarHook.c). The physical target cannot commit changes. QEMU fixtures can write their private virtual stores. This package contains no SPI image.

## Re-Size BAR Support

Open **Peripherals** with **4**, press Enter on **Re-Size BAR Support**, select Enabled and press Enter. The switch checks for a PCIe Resizable BAR capability with advertised sizes and loaded Setup stores. Each transition from Off to On stages the following preset. A failed stage restores the entire preceding edit session.

| Setting | Initial selection | Purpose |
|---|---|---|
| Re-Size BAR Size Limit | Auto / Max | The driver chooses a supported size up to 32 GiB. A manual value is a ceiling. |
| Above 4G Decoding | Enabled | Allows resources above the 32-bit address range. |
| 64-bit PCI Resource Allocation | Enabled | Enables the Intel allocation setting. |
| PCI MMIO Space Size | Dynamic | Starting allocation policy, adjustable. |
| MMIO High Base | A34 default, 3 TiB | Starting address, adjustable. |
| MMIO High Size | 256 GiB | Starting window, adjustable. |

Use Enter or +/- to change a row. **F10** reviews changes. Disabling either required allocation control while ReBAR is on blocks the commit until you correct the conflict or switch ReBAR off. Off keeps the shared allocation controls. **F5 discards all unsaved edits**, including unrelated tuning. Enabling again resets the preset. Loading a ReBAR-enabled profile from Off stages the same dependencies and retains its saved size limit. Existing profiles do not contain the Dell MMIO fields.

The preset leaves boot mode, CSM, legacy ROM policy, MMIO Low, SR-IOV, bifurcation and the Dell UI gate untouched. The December 24 capture already uses UEFI with CSM off. Presence of a capable endpoint does not prove that the display adapter supports ReBAR. The saved setting is a request. Confirm actual GPU allocation after boot and resume before reporting active status.

## USB capture

Connect one writable removable FAT32 USB drive. F12 saves the current screen to a top-down BMP. F8 writes a text report with the requested settings, saved and staged PCI fields, and enumerated endpoints. These exports use the first unused file number from 000 to 999, separately for BMP and TXT. The application refuses fixed disks and ambiguous destinations. Keep screenshots and reports private.

## Offline verification

Run from the Dell worktree with the existing VS2022, EDK2 and QEMU installation.

```powershell
python build/p3v5/compile.py real v3 v4 unlocked 1650
python build/p3v5/run.py real v3 v4 unlocked
python -B build/p3v5/test_1650.py
python -B build/p3v5/test_recovery.py
```

The unlocked fixture begins with both 64-bit controls off, Small allocation, a 4 TiB base and 128 GiB window. The keyboard test enables, disables and re-enables the preset, edits the size limit, forces an Above 4G conflict, corrects it and checks all five native fields after reboot. The real build must reject writes.

## Remaining integration

- Extend the seven-tab design. F6 shows fan telemetry, F7 shows live firmware readings and reference versions, and 6 opens the HII inspector. Validate the display adapter control values against OS resource assignments.
- Integrate CPU-specific v3 TBU and unlocked ratio controls, frequency, power, voltage, memory and cooling controls with per-board validation.
- Verify Dell split policy against the physical slots, pre-enumeration GPU detection, BAR readback, multi-device allocation, resume and recovery. Review mixed-store failures before enabling physical writes. In-memory rollback cannot guarantee atomic writes across firmware variables.
- Integrate diagnostics, profiles, change review, boot recovery and component versions. Use the component inventory at `research/x99-c612-firmware-components:docs/firmware/x99-c612-update-list.csv` to evaluate replacements separately. Keep the T5810-specific and shared C612 configuration formats distinct.

## Verification record

January 1, 2027. The four existing targets passed 70 QEMU checks across the write-locked GUI, locked v3, locked v4 and unlocked v3. Six E5-1650 v3 boots cover cancel, automatic ratio ordering, C75 conflict, permanent ratio save denial, exact trial recall, expiration, Auto reset, Safe Mode, millivolt entry, signed input rejection and profile readback. The 6C test raises that row to 48× and checks that a higher 1C request survives. The combined virtual trial retained six 48× requests and a 1,450 mV core override. The updated write-locked GUI measures 224,617 bytes with the EDK2 compressor. Only that GUI is used by the offline stock-CPU integration.

QEMU/OVMF passed 62 checks on December 27, 2026. The write-locked build passed 5, locked v3 passed 18, v4 passed 12 and unlocked v3 passed 27. All five native preset fields were read back on the second unlocked boot. The write-locked EFI compressed to 212,812 bytes using the EDK2 compressor. These checks cover the GUI and virtual stores only.
