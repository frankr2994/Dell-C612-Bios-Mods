# T5810 A34 hardware bring-up

**Stop at 5A.** No target measurements exist. The private 5A image is a
reproducibility test containing the original machine's data. Keep it off all
programmers. The custom payload gates cannot prevent stock firmware writes.

## Reproduce the offline result

From the repository root with Python 3.13, EDK2 BaseTools Win32 (GenSec,
GenFfs and LzmaCompress), UEFIExtract NE A76 and UEFIReplace 0.28.0 in
the paths in [spec.py](spec.py), run

```powershell
python build/p5v1/assemble.py
python build/p5v1/verify.py
python build/p5v1/test_verify.py
```

Assembly checks the three SHA-256 pins and source gates, then verifies a
temporary candidate before replacing the private output. The second command
reopens that output and writes the [report](Phase5-Verification.md) and
private CSV. The third corrupts temporary copies. Check each exit code.
A failed build can leave a previous success on disk. Ignore stale results.
The first run unpacks stock into ignored work/. Keep work/ and out/ local.
The verifier pins the A76 binary inventory and exact 5A image hash.

## 1. Collect evidence on stock A34

1. Confirm target model, CPU and stock A34. Use a writable FAT32 UEFI USB.
   Copy the contents of `build/p1v2/bin/real/` preserving
   `EFI/BOOT/BOOTX64.EFI`. This is the production `build/p1v2/T5810Probe.efi`.
   There is no `bin/real/T5810Probe.efi`. Verify the USB file with
   `Get-FileHash` against
   `2c7ebcde3cb4bfb4699ed8add5e1a08febe5c70157ddc9126108901b05d4f185`.
   Never deploy OVMF fixtures. Use F12 for a cold UEFI USB boot. Stop if
   boot policy rejects the application.
2. Preserve each new `ProbeNNN` directory privately. Require a complete
   `T5810Probe.log` ending in `END T5810 status=OK`, successful variable
   reads and private `IntelSetup.bin` (5,726 bytes) and `Setup.bin`
   (1,009 bytes). Hash both. Record actual runtime attributes under
   `EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9`. Raw NVAR flags and successful
   reads do not establish write access. Reject any length mismatch before
   interpreting offsets. Record Setup +0x2A and +0x70 separately. Only +0x2A
   sets Above 4G. +0x70 is SetupPrep UI state.
3. Record raw MSR 0x13A and obtain a platform-specific Boot Guard policy
   review covering the modified region. A fault, ambiguous policy or enforced
   coverage without a validated authorized image blocks hardware work.
   The static ACM/KeyManifest diagnostic cannot settle this. Log 0x194[20],
   0x610[63], 0x620 and 0x150. Correlate with inverted IntelSetup +0x1271
   (1 disables lock), +0x14B3 and Turbo Power Limit Lock. Observe existing
   settings only. Check CPUBUSNO, PCU MMCFG, PCI0._CRS and GPU/root BDF,
   BAR sizes, supported sizes and ExtCap 0x0015. Fill gaps with reviewed
   read-only instrumentation.
4. The v2 probe inspects the SIO and EMI. For live PwsEc readings use the
   separate production Phase 3 GUI from a second USB, verified against
   [the GUI hash](Phase5-Verification.md). Record protocol 94FBA9BC presence,
   0xC9 scaling, temperatures 0..8 and fans 0,2,3,4,6. Compare with independent
   observations. Record unavailable channels as unknown. No EC voltage rails.
   Preserve the no-This ABI and issue no EC writes.
5. Capture a real OS S3 sleep/resume with paired pre-sleep and post-resume
   read-only instrumentation in the same boot. A new USB boot loses resume
   state. Verify S3 was entered, compare locks, ratios, PCU, GPU link and
   BAR state. Keep missing measurements open. Redact serials, Service Tag,
   asset, MAC, licensing and unique identifiers before putting reviewed text
   only in `docs/hardware-runs/`. Keep raw captures outside Git.

## 2. Establish independent recovery before any hardware release

Identify the actual chip, density, voltage, orientation, isolation and
programmer support from the part and board documentation. Stop for uncertain
wiring, power interaction, unstable ID or inconsistent capacity. Use a
qualified isolated setup under the equipment instructions. No erase or write.

Read the entire device twice in separate sessions with fresh buffers and
different private filenames (for example the [flashrom full read option](https://manpages.debian.org/testing/flashrom/flashrom.8.en.html)
`-r` on a supported programmer). In the private backup directory run

```powershell
$reads = Get-Item -LiteralPath .\read1.bin, .\read2.bin -ErrorAction Stop
if ($reads.Count -ne 2 -or ($reads | Where-Object Length -ne 16777216)) { throw 'Size mismatch' }
$hashes = $reads | Get-FileHash -Algorithm SHA256
if ($hashes[0].Hash -ne $hashes[1].Hash) { throw 'Readback mismatch' }
$hashes
```

Validate descriptor boundaries, FIT, ME, both variable banks and target
identity privately. Reject empty or implausible reads even when identical.
Retain immutable independent backups and prove restoration and full
readback on compatible spare hardware. If current stock differs from the
pinned dump, review all changes and rebase a future build on the verified
target backup. Never transplant another machine's data. Require explicit
approval before any programming. After any future authorized write require
a full independent matching readback before power-on.

## 3. Release gates

| Stage | T5810_ALLOW_REAL_NVRAM_WRITE | T5810_ALLOW_REAL_HW_APPLY | T5810_OVMF_MOCK_BUILD | Behavior |
|---|---:|---:|---:|---|
| 5A offline | 0 | 0 | 0 | RAM status and stock F2 |
| 5B future | 0 | 0 | 0 | Separately reviewed read-only F2 path |
| 5C future | 1 | 1 | 0 | Approved active build with watchdog |

Keep `T5810_TEST_PROFILE=0` on hardware. The NVRAM gate lives in
`build/p2v1/ConfigLib/Include/T5810BuildFlags.h` and apply in
`build/p4v1/DxePkg/Include/T5810DxeInternal.h`. Never edit the pinned
versions to advance stages. Each transition needs separate approval,
a versioned build, reviewed new hashes and fresh OVMF results with zero
ASSERTs. Rerun Phases 2, 3 and 4 together for shared ConfigLib changes.
Re-pin the future pipeline only after review, preserving the single
`assemble.py` entry point and independent round-trip checks.

**5B prerequisites.** Complete stock evidence and recovery first.
`ModInitMain.c` currently returns before `T5810HotkeyHookInit` when apply
is locked. `HotkeyHook.c` also checks ApplyCustomActions, SafeModeActive
and F2HookEnabled. There is no existing GUI-only switch. A future dedicated
read-only hook path must leave apply and persistence off. Require independent
recovery and a verified failure guard before relying on it, since the
persistent watchdog cannot count failures with writes disabled. Validate
plain F2, Shift+F2/F1, stock fallback on load/start error and Safe Mode,
unchanged settings and no custom S3 or OC actions. Confirm actual dispatch
relative to PpmInitialize, PciBus and ExitPmAuth. Stop for deviations.

**5C prerequisites.** Require accepted 5B results, validated cold and
resume policy, backups and explicit permission for both gates. Preserve
the two-failure watchdog and ReadyToBoot reset. Test boot 3 bypass in
OVMF. Keep pre-DXE MRC risk locked pending separate proven recovery.
Start with custom actions disabled, then validate approved features
individually. Verify 0x194[20] and 0x610[63] clear under the intended
unlocked policy, PEI OcInit idle and the actual PCU bus before relying on
0x8FF0F0E8/EC. Verify resource allocation against PCI0._CRS.

On the first authorized active S3 test, compare pre/post 0x610, 0x620,
0x150 and the PCU mirror. Confirm the below-4-GiB ACPI NVS IA32 thunk
uses DISPATCH 0x08, preserves registers and bounds RUN_BUSY polling after
each mailbox write (EDX bit 31, 1,000 iterations). Never use X64
DISPATCH_2. Validate native MEM_WRITE and PCI_CONFIG_WRITE replay, live
BDF after retrain, ReBAR control and assigned aperture. Stop on timeouts,
unexpected writes, fallback failure, resource errors or resume drift.
Preserve evidence and use the approved recovery procedure.
