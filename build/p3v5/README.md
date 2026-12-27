# Precision T5810 A34 Setup 3.5

## Classic preview

Double-click [Preview-Classic.cmd](Preview-Classic.cmd) to open the unlocked v3 virtual machine. A 1024×768 GOP mode selects the classic layout. The original diagnostic renderer remains available with F2 or when that GOP mode is unavailable. The preview uses simulated components and private virtual disks.

Use Left and Right for tabs, Up and Down for rows, Enter to open a submenu or choice list, and Esc to cancel or go back. Space and +/- adjust settings directly. Press 4 for Peripherals, V for PCI slot details, F6 for sensors and F10 to review edits. The preview uses a separate virtual variable file under `runs/classic-unlocked`.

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
python build/p3v5/compile.py real v3 v4 unlocked
python build/p3v5/run.py real v3 v4 unlocked
```

The unlocked fixture begins with both 64-bit controls off, Small allocation, a 4 TiB base and 128 GiB window. The keyboard test enables, disables and re-enables the preset, edits the size limit, forces an Above 4G conflict, corrects it and checks all five native fields after reboot. The real build must reject writes.

## Remaining integration

- Extend the seven-tab design. F6 shows fan telemetry, F7 shows live firmware readings and reference versions, and 6 opens the HII inspector. Validate the display adapter control values against OS resource assignments.
- Integrate CPU-specific v3 TBU and unlocked ratio controls, frequency, power, voltage, memory and cooling controls with per-board validation.
- Verify Dell split policy against the physical slots, pre-enumeration GPU detection, BAR readback, multi-device allocation, resume and recovery. Review mixed-store failures before enabling physical writes. In-memory rollback cannot guarantee atomic writes across firmware variables.
- Integrate diagnostics, profiles, change review, boot recovery and component versions. Use the component inventory at `research/x99-c612-firmware-components:docs/firmware/x99-c612-update-list.csv` to evaluate replacements separately. Keep the T5810-specific and shared C612 configuration formats distinct.

## Verification record

QEMU/OVMF passed 62 checks on December 27, 2026. The write-locked build passed 5, locked v3 passed 18, v4 passed 12 and unlocked v3 passed 27. All five native preset fields were read back on the second unlocked boot. The write-locked EFI compressed to 212,812 bytes using the EDK2 compressor. These checks cover the GUI and virtual stores only.
