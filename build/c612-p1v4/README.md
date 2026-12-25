# T5810Probe v4 · single-launch A34 collector (IDT fix + CSR/ACPI/EC diagnostics)

Extends frozen [c612-p1v3](../c612-p1v3/README.md) after the first live Precision T5810 A34 capture (`T5810-000`) hit v3's strict pre-existing `Gate[13]` validation check on all 12 logical CPUs (`guard=0`). Earlier packages remain untouched.

## What changed in v4

1. **Private temporary IDT works even when stock A34 leaves `Gate[13]` blank or non-matching:**
   - Static 4 KiB `mPrivateIdt[256]` avoids AP stack pressure during `StartupThisAP`.
   - Copies up to 4 KiB of the firmware IDT, logs the exact original `IDTR` and `Gate[13]` metadata on every CPU, installs a complete 64-bit interrupt gate (`Selector = CurrentCs`, `Attributes = 0x8E`, `Ist = 0`, `Reserved = 0`) at vector 13, reads all 48 MSRs under interrupts disabled, and restores + verifies the exact original `IDTR` and interrupt flag.
   - Unrelated `#GP` faults chain to the original firmware handler when `Gate[13]` was valid, or restore the original `IDTR` and retry if `Gate[13]` was empty (never jumps to NULL).
   - Decodes `MSR 0x13A` (`BOOT_GUARD_SACM_INFO`) directly alongside all 48 raw MSR values and unlocks the 3-window PM-timer clock calibration (`MeasureClocks()`).
2. **Additional read-only diagnostics for final BIOS alignment:**
   - Logs ACPI `MCFG` base/bus ranges and `FACP` PM timer block / flags.
   - Calls `CpuCsrAccess` (`0067835F-...`) entry 0 (read-only address lookup) for `0x0A0040E8`/`0x0A0040EC` to verify dynamic PCU RAPL MMIO resolution (`0xDFFF00E8`/`0xDFFF00EC`) on live hardware.
   - Logs one direct read-only `DellEcIo->SendCommand(0xC9, {0x03, 0x00, 0x10})` status + raw bytes to confirm post-`ReadyToBoot` `DellEcIoProtectSmm` status, and queries `PwsEc` `+0xA0`/`+0xD0` when a sensor reports `health != 0`.
3. **Read-only invariant preserved:**
   - Verified by Capstone X64 opcode audit: **1 guarded `RDMSR` site, 0 `WRMSR`, 0 port `OUT`**, zero `SetVariable`, zero `RegisterInterruptHandler`.

## USB launch & decode

Copy [bin/t5810/T5810Probe.efi](bin/t5810/T5810Probe.efi) (for UEFI Shell) or [bin/t5810/EFI](bin/t5810/EFI) (`\EFI\BOOT\BOOTX64.EFI` for a dedicated FAT32 USB) to a writable removable FAT32 USB drive. It creates the next unused `T5810-xxx` folder (leaving `T5810-000` untouched).

After copying the folder back locally, run:

```powershell
python -B build/c612-p1v4/decode.py T5810-001
```

## Build & OVMF verification

```powershell
python -B build/c612-p1v4/compile.py --board t5810
python -B build/c612-p1v4/compile.py --board t5810 --fixture
python -B build/c612-p1v4/run.py --board t5810
python -B build/c612-p1v4/test_profile.py
```
