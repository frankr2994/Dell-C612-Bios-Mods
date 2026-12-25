# T5810Probe v3 · single-launch A34 capture

One X64 application combines the T5810 settings backups with the CPU, platform and NVMe observations previously collected by three separate apps. Source and binaries from earlier phases remain unchanged. Use **v3** for this workflow. The older [p1v2 implementation](../p1v2/ProbePkg/ProbeMain.c) could unregister a pre-existing firmware #GP handler without restoring it.

## USB and scope

This is an **offline-tested build, pending separate physical bench approval and recovery verification** under the [project handoff](../../handoff.md). Use only the intended Precision T5810 on stock BIOS A34 with a supported Intel 306F2 or 406F1 CPU. Do not change settings, bypass a boot-policy refusal, or flash an image. Firmware identity checks cannot authenticate the installed ROM.

After the bench prerequisites are met, use a private writable removable FAT32 USB.

- With an existing x64 UEFI Shell, copy only [T5810Probe.efi](bin/t5810/T5810Probe.efi) to the USB root. Leave the shell's own BOOTX64.EFI alone. Use F12 on a cold boot to choose the UEFI USB. Use `map -r` and `fs0:`, `fs1:` etc. with `dir` to find the USB volume. Launch `T5810Probe.efi` from that volume with no arguments. No other probe is needed for this snapshot.
- For a dedicated blank FAT32 USB, the byte-identical [EFI folder](bin/t5810/EFI) is the alternative. Its path on the USB is `\EFI\BOOT\BOOTX64.EFI`. The application runs once per launch and returns to firmware. Avoid putting both launch methods on the same drive.

The app reserves the first free folder from `T5810-000` through `T5810-999` on its launch volume. It skips occupied numbers including interrupted attempts. Wait until it returns. Preserve the **whole folder** privately, even if the console reports a problem. Under this repository, folders matching that name are ignored. Do not upload them or commit any raw contents.

| File | Contents |
|---|---|
| T5810Probe.log | Combined report, including CPU, PCIe, sensor, register and policy observations, store attributes and backup CRCs |
| Setup.bin | Exact 1,009-byte Dell setup variable |
| IntelSetup.bin | Exact 5,726-byte platform variable |
| BifurcationData.bin | Optional 2,602-byte revision 2 policy record |
| ModConfig.bin | Optional 240-byte T5810ModConfig snapshot when present. Raw backup only, with no assumption of valid contents |

The primary variables are read once, length checked, and used for both the report and the backups. Each backup is flushed, closed, reopened, checked for exact size and compared byte for byte. The app records its CRC32. The folder is never reused. A production capture requires `fixture=0`, `GATE native=1 layout=1`, enabled/sampled/guarded counts that agree, `END T5810 status=OK`, and successful file closure. A completed run may still have unavailable sensors, variables or individual MSRs. Check those lines. A mismatch or IO error can leave a partial folder. Keep the console message with it.

## Private analysis

Copy the entire numbered folder back. This command, run from the repository root, verifies the physical log and backups, prints SHA-256 hashes and creates a new Settings.csv in that folder. Substitute the actual capture number.

```powershell
python -B build/c612-p1v3/decode.py T5810-000
```

The decoder uses the pinned [A34 question index](../phase0-A34-v01/IFR-questions.csv). It reports 5,379 question rows, including 5,227 from Setup and IntelSetup. Thirty auxiliary stores provide up to 152 additional rows. Exact declared length is mandatory. Missing or differently sized variables, including variable-length order lists, yield `unavailable`. Only the Quiet Boot field is sampled from AMITSESetup. The CSV describes saved raw values. A value can be hidden, inactive or overridden by hardware. The CSV and backups are local evidence, unsuitable as a settings import.

## Implementation and limits

- The new app uses the [V4 probe](../c612-p1v2/README.md) policy and platform readers, with a versioned CPU collector and the same guarded assembly. It serializes per-CPU reads, validates and copies each IDT with interrupts masked, handles faults only at the designated RDMSR, chains unrelated exceptions, restores IDTR and interrupt state, and verifies restoration. No firmware exception-handler registration. The application does not call SetVariable, write PCI configuration, program MSRs, send OC commands or request a reset.
- The exact vendor must be Dell Inc. Accepted Type 1 products are `Precision Tower 5810` (seen in the A34 DellPolicyPei image and a [reported A34 DMI record](https://bbs.archlinux.org/viewtopic.php?id=264084)) and `Dell Precision Tower 5810` from the shared profile. No substring matching. The [v1 platform collector](../c612-p1v1/README.md) supplies PCI trees, root windows, NVMe owner, SPI protection, PCU mirror and the Dell no-This EC getters. Reads include 48 MSRs per guarded logical processor, v3/v4 selectors, boot-time counter windows where available, the Above 4G setting and separate SetupPrep UI byte, PCI BAR resources, ReBAR entries, Type 9 slots, IMC candidates, DIMM records, GOP modes and thermal/fan channels. The microcode read is the existing latch, potentially stale. The log records active Secure Boot variable metadata and string indicators only. Certificate labels are not trust validation.
- Firmware protocol getters and SPD reads can cause controller transactions. Only the currently selected DDR4 base block is used if its CRC validates. No SPD page writes, XMP page selection, direct Super I/O configuration or EC setters. No firmware key material or full AMITSESetup dump is exported. Real Dell EC scaling, hidden buses and physical timing remain unverified.
- One launch cannot establish OS workload frequency, S3 sleep/wake or AP restore sequencing, a private full-chip SPI backup, recovery readiness or Boot Guard policy. This is a collector, not a modified ROM or a deployment clearance.

## Reproduce offline

Use the existing Windows VS2022, EDK2, NASM, QEMU and Python toolchain. Stop if a step fails. The fixture is test-only and stays under ignored runs.

```powershell
python -B build/c612-p1v3/compile.py --board t5810
python -B build/c612-p1v3/compile.py --board t5810 --fixture
python -B build/c612-p1v3/run.py --board t5810
python -B build/c612-p1v3/test_profile.py
```

The 11 Q35/OVMF cases passed with zero firmware ASSERTs. These include production virtualization and fixed-USB rejection, both T5810 names, synthetic v3 and v4 selectors, 32 logical processors, incorrect model and BIOS, missing and incorrectly sized required stores, wrong optional size and version, previous capture preservation and CRC rejection. The executable audit found one RDMSR site and no WRMSR or port OUT. The host profile checks cover all 32 store layouts and the 5,379-row decode.

See [SHA256SUMS.txt](SHA256SUMS.txt) for local production and source pins. The production app rejects native capture on a virtual CPU. Q35/TCG exercises fault recovery and virtual inventory. A separate fixture tests synthetic variables and ratio decoding with all native platform access disabled. No physical board has been tested with this build.
