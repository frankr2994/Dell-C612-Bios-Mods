# T5810ModInitDxe NoTBU

Offline build and OVMF only. Do not flash. The driver can issue native
MSR, PCI, S3 and firmware variable writes. Hardware captures are absent.

```powershell
python build/p4v3/compile.py real v4 v3 unlocked stage5b-real stage5c-notbu
python build/p4v3/run.py
python build/p4v3/run.py stage5c-notbu
```

`T5810ModInitDxe-NoTBU.efi` is 33,792 bytes (9,304 bytes EDK2 LZMA).
SHA-256 `1eb00f6e3ee491cd6d5428013fa49002232eb4c255e9c5b727f285afecc821a1`.
FFS GUID `5810D4E0-C612-4A34-B401-202612190001`.
Only the explicit active target compiles with all three real gates at 1,
mock and test profile at 0. The build checks the active link map.
Stage 5B still uses a dedicated GUI-only entry point. Both use the same
AMI POST and GUI file GUIDs. ConfigLib remains in p2v1.

## Runtime behavior

- The active driver uses [native runtime checks](../p3v2/RuntimeChecks.h)
  after loading both stores. A34 SMBIOS identity, a supported native CPU,
  guarded MSR reads and exact stores with NV+BS or NV+BS+RT are required.
  The live snapshot gate cannot prove external backups or lab validation.
  Missing or late SMBIOS or a busy GP handler can prevent activation.
- Absent config loads safe defaults. CRC errors, a failed watchdog save or
  missing ReadyToBoot event prevent apply. Attempt three after two failures
  latches Safe Mode and bypasses the custom hook and engines. Setup entry
  or ReadyToBoot clears the attempt count. PRE_DXE_MRC_RISK stays locked.
- Active means the engines are compiled in. The stock profile requests
  no overclock. Power, ring, FIVR and ReBAR follow profile and lock checks.
  The driver ignores legacy TBU requests. FIT, CPU updates and MSR 0x79
  late loading are outside this driver. Stock Setup remains available via
  Shift+F2, F1 and failed GUI launches.

## OVMF evidence

19 boots, 197/197 checks and zero ASSERTs. The dedicated NoTBU group
covers 142/142 checks across 16 of those boots. The native driver loaded
in OVMF, reported the compiled apply gate and rejected virtual Q35.
The harness checked accepted bounds and rejected offsets outside +/-150 mV,
core/CLR overrides above 1350/1300 mV, PL1/PL2 above 250/300 W, Xeon
CB2 0x800 and a ring ratio above 42.

TCG fixtures exercised successful writes, FIVR readback, Above 4G gating,
S3 opcode recording, IA32 thunk bytes, POST fallback, denied watchdog
persistence and three successive boots using guest pflash. The 5B regression
uses the previous production GUI. The active mock hook uses a stub.
No assembled SPI boot, actual S3 resume or physical T5810 was tested.
PCU addressing, S3 replay, live variable attributes, Boot Guard and
dispatch timing still require [physical evidence](../p5v2/HARDWARE-BRINGUP.md).
