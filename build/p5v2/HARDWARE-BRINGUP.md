# T5810 A34 hardware bring-up

**Stop at offline 5B. Do not flash.** The private candidate contains
machine data. Stock firmware can still make changes. The custom driver
cannot increment a persistent recovery counter with writes disabled.

- Image `build/p5v2/out/T5810-A34-Mod-Stage5B-GuiReadOnly.bin`
- SHA-256 `a05ef5e109fb822dedbb1467240e689f05f67c9fd1a5184211a6e1b3031d0bea`
- [Production DXE and OVMF results](../p4v2/README.md)
- [Offline report](Phase5B-Verification.md)

## Reproduce the offline result

Run from the repository root using the [local prerequisites](../../AGENTS.md)
and tool locations in [spec.py](spec.py). Check every exit code.

```powershell
python build/p4v2/compile.py real v4 v3 unlocked stage5b-real
python build/p4v2/run.py
python build/p5v2/assemble.py
python build/p5v2/verify.py
```

The verifier also runs `python build/p5v2/test_verify.py`. Rebuild twice
and compare the image SHA-256 with the pin above. Assembly validates a
temporary candidate before publication. Ignore a stale output after any
failure. Keep out/ and work/ private, including the A76 extraction cache.

## Read-only acceptance checklist

- [ ] Build profile zero with `T5810_ALLOW_REAL_F2_HOOK=1`. Require
  `T5810_ALLOW_REAL_HW_APPLY=0`, `T5810_ALLOW_REAL_NVRAM_WRITE=0`,
  `T5810_OVMF_MOCK_BUILD=0` and `T5810_TEST_PROFILE=0`. Check SHA-256 pins.
- [ ] Repeat `python build/p4v2/run.py stage5b-real`. Require 43 passes,
  no ASSERTs, zero SetVariable calls (including volatile status), zero
  PCI configuration writes, no OC/Power/Ring/FIVR or S3 actions, and
  no ReadyToBoot watchdog changes. Check the build's link and opcode tests.
- [ ] Check late POST notify, real GUI launch via FV2 and keyboard restoration.
  Require stock fallback for Shift+F2, F1, missing GUI, LoadImage failure,
  StartImage failure and latched Safe Mode. The AMI and FV2 interfaces are
  simulated. Repeat on hardware only after authorization and recovery review.
- [ ] Require 12 volumes, 8 unchanged pads, unchanged FIT and 5 microcodes,
  unchanged board-specific areas, 3 corruption tests and no new diagnostics.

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
   [the GUI hash](Phase5B-Verification.md). Record protocol 94FBA9BC presence,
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

## 3. Hardware stop and Stage 5C prerequisites

No hardware release is authorized. Require all stock measurements above,
reviewed Boot Guard status, two verified backups, tested external recovery,
and separate explicit authorization before any integrated hardware test.
Confirm AMI protocol timing, F2/stock fallback, no custom writes and actual
dispatch relative to PpmInitialize, PciBus and ExitPmAuth on the target.
An independent recovery path remains essential while the watchdog is read-only.

Stage 5C requires a new version and approval of active NVRAM and hardware
apply gates after live cold and S3 evidence. The current v2 compile-time
locks reject either gate set to 1. Keep mock and test profiles zero. Recheck
all OVMF suites, watchdog recovery, safe limits and firmware preservation.
Keep the two-failure watchdog and ReadyToBoot reset in active builds. Keep
memory-training overrides locked pending proven pre-DXE recovery.

Configurable Haswell-EP v3 TBU policy, FIT/microcode selection and any
`EFI_MP_SERVICES_PROTOCOL` MSR 0x79 late-loading design remain deferred
for separate Stage 5C review. Require CPU-specific compatibility evidence,
per-processor revision validation and rollback review. This build leaves
the five stock microcodes and FIT unchanged and performs no late load.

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
