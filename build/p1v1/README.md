# T5810 Phase 1 offline lab

Only the [production application](T5810Probe.efi) or [real USB tree](bin/real/) belongs on hardware. The test applications write synthetic data to a private TCG guest. They are separate builds. Never use synthetic backups to initialize a workstation. No ROM was rebuilt.

## Reproduce

Run from the BiosMods workspace in PowerShell. The Python scripts resolve workspace paths from their own directory. The build depends on the sibling Phase 0 IFR index. The first command is needed only to rebuild host tools.

```powershell
.\build\p1v1\build.cmd tools
python build/p1v1/compile.py v4 v3 unlocked real
python build/p1v1/run.py smoke
python build/p1v1/run.py real
python build/p1v1/run.py v4
python build/p1v1/run.py v3
python build/p1v1/run.py unlocked
python build/p1v1/audit.py
```

Use one compile.py invocation at a time. It generates Config.h per profile and restores the real configuration. The default C build has no seeding path. The smoke image is the initial minimal app built from Probe.c before switching the INF to ProbeMain.c. The profile names refer to fixtures, not emulated Intel silicon. Each run resets its own test disk and OVMF VARS file. Save copies first if you need earlier VM results. The runner uses Q35, TCG, no network, fresh 96 MiB FAT32 USB media, x64 code from the local QEMU installation, and a 528 KiB private variable store. It captures a screenshot, serial output, firmware debug log and FAT files. It checks seeded bytes in the varstore and the exported backups. This is not a warm reboot or S3 test.

## Offline and physical scope

The application prints CPU and completion status. It logs SMBIOS, GOP, CPU topology, PCI BAR register contents, bridge ranges, link state, ReBAR and SR-IOV capabilities, and reads Setup and IntelSetup using the A34 GUID. A missing store is recorded and never fabricated by the real application. A repeat run uses Probe001 and subsequent directories. Backups are sensitive. Keep them private.

Native MSRs require Dell 5810 Type 1 and A34 Type 0, GenuineIntel, MSR support, no hypervisor bit, and signature 306F2 or 406F1. This is a CPUID gate, **no exception recovery handler**. It cannot rule out a fault on an unsupported individual MSR. A 150h read is a snapshot only. No mailbox commands, SetVariable calls in the real build, or MSR, PCI configuration or EC writes are requested. The declared NVRAM attributes never establish writability. No live T5810 run has taken place.

Root-bridge and PCI IO reads use 8086 and device-family/BDF filters. IMC-neighborhood dwords are evidence for later timing decoding. ECC fields are marked candidates. Negotiated link and slot status require a valid platform mapping. SPD uses the first available SMBus HC and reads 128 bytes on the current page only. XMP, calibrated sensors, and live timing conversions remain unverified. Monitor discovery checks A34 protocol GUIDs. SMBIOS nominal data is not live telemetry.

Mock firmware requires the TCG hypervisor signature and absent Dell variable names. Each build uses a distinct synthetic CPU, OC lock, ECC and ReBAR fixture plus synthetic NVRAM. QEMU CPU, SMBIOS, PCI and GOP observations remain separate. All other bytes start at zero. These are partial fixtures, not complete Dell defaults or CPU emulation.

## Toolchain

EDK2 edk2-stable202611 at 556dcfb466e9f05affeaff881d738807f8156d3c under toolchain/edk2 with BaseTools Brotli, MdePkg libfdt and mipisyst submodules. VS2022 Community, Python 3.13.12, NASM 3.02 and QEMU 11.2.0 are installed locally. OVMF reports edk2-stable202608-prebuilt.qemu.org. Toolchain also contains local Python dependencies, Microsoft JDK 25 for Ghidra 12.2 and Windows ACPICA iASL 20260408. The separate downloaded source archive remains untouched. Project UUIDs in the INF and DSC are new build identifiers only. They are not OEM module or variable identifiers.
