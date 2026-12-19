# Offline A34 BIOS region and private SPI builder

No flashing or publication is authorized. [Verification report](Phase5-NoTBU-Verification.md)
covers the two release candidates and reference merges. Keep out/ and work/
private. A 16 MiB file contains owner data. An 8 MiB file includes the
factory variable template and must never replace a complete owner BIOS region.

## Reproduce

Build the [GUI](../p3v2/README.md) and [driver](../p4v3/README.md) first.
Use the BaseTools and parser versions in [AGENTS.md](../../AGENTS.md).
Stop on any error. The pipeline rejects a change to any pinned input or output.

```powershell
python build/p5v3/assemble.py --regions-only
python build/p5v3/verify.py --regions-only
python build/p5v3/assemble.py
python build/p5v3/verify.py
```

The first pair needs clean A34 and the four EFI inputs. The second pair
also uses the pinned private SPI dump. The builder compares repeated
assemblies before promotion. The full verifier regenerates the report,
runs `test_verify.py` and `privacy.py`, and compares both unmodified
baselines to the appropriate outputs. Run one builder at a time.

## Local owner merge

From the repository root, use either command with a stock A34 T5810 backup.
Only Python, `assemble.py`, `spec.py`, the backup and selected region are
needed. The optional `--region` argument defaults to the known file in out/.

```powershell
python build/p5v3/assemble.py --stage 5b --merge-dump .\owner-backup.bin --region .\T5810-A34-Mod-Stage5B-GuiReadOnly-8M-BiosRegion.bin
python build/p5v3/assemble.py --stage 5c --merge-dump .\owner-backup.bin --region .\T5810-A34-Mod-Stage5C-NoTBU-8M-BiosRegion.bin
```

The CLI checks lengths, the descriptor region map, the stock A34 code
hash from SPI 0x8B0000 and the entire release hash. Different owners
can supply different protected prefixes. Modified code and other BIOS
revisions are rejected. Bytes below SPI 0x8B0000 always come from the
backup. The rest comes from BIOS offset 0xB0000 onward. The helper creates
`out/private-owner-5b-16M.bin` or `out/private-owner-5c-16M.bin` exclusively
and checks the readback. Preserve the backup separately. No device is accessed.

## Stop

Follow [the physical prerequisites](../p5v2/HARDWARE-BRINGUP.md) before
requesting a new hardware decision. The offline exception covers builds
and OVMF only. FIT and all five stock microcodes remain intact. WithTBU
and late microcode loading are outside this milestone.
