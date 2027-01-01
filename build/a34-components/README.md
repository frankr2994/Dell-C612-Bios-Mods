# Precision T5810 A34 offline integration

These experiments take the pinned factory 8 MiB BIOS region as input. They never read the owner's SPI dump. All results are local experiments in ignored `out/`. Do not flash them.

| Experiment | Contents | Verification |
|---|---|---|
| Setup 3.5 | Write-locked Setup, ModInit and policy-gated EDK2 NVMe drivers, factory microcode and FIT | Re-extracted EFI files match input, driver dependencies and binding version checked, 13 volumes and unchanged OEM tree checked with UEFIExtract NE A76 |
| Haswell only | 306F2 mask 6F revision 43 to 49 | 4,096 bytes left before MPDT |
| Broadwell only | 406F1 mask EF revision 0B000038 to 0B000041 | 3,072 bytes left before MPDT |

The CPU experiments preserve all five CPU signatures, maintain the existing FFS boundary and recalculate the FIT. The two donor payloads together grow by 9,216 bytes. The available contiguous area is 8,192 bytes. The builder rejects the combination. No TBU path or early microcode removal is part of these experiments.

## Reproduce

Use the original local workspace with the A34 factory region, F23f mod, EDK2 BaseTools, UEFIExtract and previously built p4v5 production binaries and dependencies. The [classic Setup build](../p3v5/README.md) requires the owner's local frame and font. Run the following commands from this Dell worktree. The application hash pins the reviewed production build. Recheck the reviewed binary and update the pin deliberately when the GUI changes.

```powershell
python -B build/p4v5/compile.py real unlocked
python -B build/p3v5/compile.py real
python -B build/p4v5/measure.py
python -B build/a34-components/microcode.py
python -B build/a34-components/integrate.py
python -B build/a34-components/test_components.py -v
```

The component tests reject altered inputs, unknown targets, overflow, changed FIT entries, corruption in CPU payloads or surrounding regions and changes outside the permitted DXE area. These are offline byte and parser checks. They cannot prove firmware dispatch, recoverability, CPU behavior or S3 resume.

## Hardware checkpoint

For an E5-1650 v3, [bench.py](bench.py) also reviews six active-core limits, OC lock, the CPU ratio capability, Turbo, power limits and saved A34 policy. Use `py -3.13 -B build/a34-components/bench.py <capture-folder> --preview-ratios 39` to calculate a hypothetical synced table from a verified v4 capture. Six non-increasing numbers select independent 1C through 6C limits. The preview requires consistent values on all 12 threads and checks the original A34 baseline. A faulted optional MSR leaves the ordinary PCIe summary available. Run `py -3.13 -B build/a34-components/test_bench.py -v` for the synthetic checks. See [measurement notes](../../docs/e5-1650-v3-benchmark.md).

The December 24 v3 capture recorded 12 threads and zero guarded samples. Keep its verified variable backups. Use the [read-only v4 collector](../c612-p1v4/README.md) for the missing MSR and platform evidence. A preboot capture alone does not establish firmware recovery or validate sleep and resume.

Run `python -B build/a34-components/bench.py <capture-folder>` to check the v4 log and backups and display the current and proposed ReBAR settings without writing to the capture. It checks for complete guarded CPU coverage and consistent MSR 13A samples. A rejected folder should be preserved for diagnosis.

The audited RAID pair and Intel Gigabit EFI candidate still need verified input files. The current AHCI path uses neither the RAID option ROM nor the EFI RAID driver. Preserve Dell network policy, Secure Boot ownership, ME and EC. Do not import motherboard policy modules from F23f.
