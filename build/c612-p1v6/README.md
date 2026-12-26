# V4MailboxProbe 1.0

Standalone x64 UEFI application for the Gigabyte GA-X99-UD4P F23c and Xeon E5-2697A v4 (`0x406F1`) — compatible with both stock microcode (`0x0B00002E`) and rev-0 microcode (`0x00000000`).

It issues only `#GP`-guarded **read-only** OC Mailbox (`MSR 0x150`) commands already used by stock F23c (`0x01`, `0x10`, `0x1C`) and logs the PCU completion-status byte (`0x150[39:32]`) and 32-bit data word (`0x150[31:0]`). It never issues write opcodes (`0x11`, `0x1D`, voltage/ratio setters), never modifies ratio tables, and never writes NVRAM or flash.

## Queries Executed (After Explicit Confirmation)

| Index | Command | Param1 | Param2 | Purpose |
|---:|---:|---:|---:|---|
| 0 | `0x01` | `0x00` | `0x00` | Get OC Capabilities — IA Core (domain 0) |
| 1 | `0x01` | `0x01` | `0x00` | Get OC Capabilities — GT (domain 1) |
| 2 | `0x01` | `0x02` | `0x00` | Get OC Capabilities — Ring/Uncore (domain 2) |
| 3 | `0x01` | `0x03` | `0x00` | Get OC Capabilities — System Agent (domain 3) |
| 4 | `0x10` | `0x00` | `0x00` | Read V/F — IA Core (domain 0, matches F23c `1A169`) |
| 5 | `0x10` | `0x02` | `0x00` | Read V/F — Ring/Uncore (domain 2) |
| 6 | `0x1C` | `0x00` | `0x00` | Broadwell read command `0x1C` (matches F23c `19A78`) |

## Safety & Audit Guarantees

- **Assembly-enforced opcode allowlist:** [Guard.nasm](MailboxProbePkg/Guard.nasm) rejects any opcode outside `{0x01, 0x10, 0x1C}` before loading `ECX=0x150`, forcing `EAX=0`, setting `EDX[31]` (`RUN_BUSY`), and executing the single `WRMSR` site.
- **Capstone build audit:** [compile.py](compile.py) verifies x64 EFI subsystem, zero `OUT` instructions, exactly 1 `RDMSR`, and exactly 1 `WRMSR` (0 in the QEMU fixture) preceded by the exact `MSR 0x150` sequence.
- **Confirmation gate:** Defaults to read-only inspection (`BEFORE` snapshot only). Direct USB boot prompts for uppercase `TEST` within 30 seconds; UEFI shell invocation requires `--probe-mailbox` plus the `TEST` prompt.
- **Output:** Writes `V4M-000.TXT`..`V4M-999.TXT` on the launching removable writable FAT32 USB volume.

## Bench Procedure

1. Copy [BOOTX64.EFI](bin/ud4p/EFI/BOOT/BOOTX64.EFI) to `\EFI\BOOT\BOOTX64.EFI` on a removable FAT32 USB drive (saving any prior `BOOTX64.EFI` first).
2. Boot the USB drive on UD4P F23c (first on stock `0x0B00002E`, later on Step 4 rev-0 `0x00000000`).
3. Verify the reported microcode revision and `READY` status, then type uppercase `TEST` to run the 7 read-opcode queries (or press Enter / wait 30 s to log baseline only).
4. Retain the generated `V4M-###.TXT` log and compare `status=` and `data=` across stock vs. rev-0 boots.

## Offline Build & QEMU Verification

```powershell
python -B build/c612-p1v6/compile.py
python -B build/c612-p1v6/run.py
```
