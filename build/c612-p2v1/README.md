# C612 ConfigLib v1

Shared A34 ConfigLib for Tower 5810 and Tower 7810, derived from frozen `p2v2`. The build and generator require `--board t5810|t7810`. Both native write/apply gates are locked at zero. The synthetic fixtures write only inside an explicitly detected QEMU TCG guest.

```powershell
python build/c612-p2v1/gen_profile.py --board t5810
python build/c612-p2v1/gen_profile.py --board t7810
python build/c612-p2v1/compile.py --board t5810
python build/c612-p2v1/run.py --board t5810
python build/c612-p2v1/compile.py --board t7810
python build/c612-p2v1/run.py --board t7810
```

`gen_profile.py` generates each board's identity and setup headers from the audited IFR and topology tables. All common controls use the same curated specification. T5810 has 150 controls. T7810 has 153 including the three read-only IIO 1 bifurcation references at `0x535/0x52D/0x531`. The six physical slots remain on IIO 0 and the PCH. The generated EC maps map rows to nine/five and ten/six temperature/fan channels, respectively.

Native reads require exact SMBIOS Type 1 vendor and product, A34 BIOS and the stock setup-variable GUID with exact `0x3F1/0x165E` lengths. Type 2 is reported for corroboration by the probe. T5810 retains its project GUIDs and config wire identity. T7810 has a distinct variable name, payload magic and GUID namespace for the config, NVMe policy, GUI FFS, ModInit FFS and NVMe FFS. Schema `0x0202` retains its 240-byte CRC32 layout and default-off `Edk2NvmeEnable`.

Package evaluation reports topology validity, mixed CPU signatures/archetypes, missing lock evidence and the aggregate OC/power lock states. T5810 supports a single package. T7810 evaluates one or two populated packages and rejects WithTBU in both the profile validator and the serialized config validator. Policy approval itself does not write a register. The initial T7810 port is NoTBU with stock early microcode preserved.

The OVMF runner passed **877 checks across eight boots with zero ASSERTs**. T5810 passed 426 and T7810 passed 451. Each board ran the production lockout and three isolated synthetic CPU fixtures (`v4`, `v3` and `unlocked`). Tests cover cross-board identity, GUID and payload rejection, CRC recovery, NVMe defaults, per-package locks, the two-failure watchdog and the inherited store/field regression suite. EFI test artifacts and QEMU outputs stay local. [Manifest](SHA256SUMS.txt)
