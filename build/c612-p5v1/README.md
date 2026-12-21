# C612 Stage 5A NoTBU packer

Shared offline dry-run assembler for Dell Precision T7810 and T5810 A34. Both targets require an explicit board selection. The only payloads accepted are the three write-locked Turn 2 production applications/drivers with their board-specific GUIDs and exact compiled DEPEX. The production NVMe binding stays at `0x10`.

```powershell
python -B build/c612-p5v1/assemble.py --board t7810
python -B build/c612-p5v1/verify.py --board t7810
python -B build/c612-p5v1/test_verify.py --board t7810
python -B build/c612-p5v1/assemble.py --board t5810
python -B build/c612-p5v1/verify.py --board t5810
python -B build/c612-p5v1/test_verify.py --board t5810
python -B build/c612-p5v1/privacy.py
```

The default inputs are the original owner captures under `Dell/`. A valid capture must match the selected board's stock A34 executable-area pin from SPI `0x8B0000` onward. The packer takes the remaining bytes from that capture, including the entire descriptor, PDR, GbE, ME, NVAR and DVAR regions. It inserts the GUI, ModInit and NvmExpress FFS into Dell DXE's erased tail, then recompresses with the EDK2 LZMA properties and carries the aligned Main DXE container forward byte for byte. Both independent assembly passes must match. The verifier must accept the full set before the directory is published.

Default results are under ignored `out/<board>/baseline/`. The `*-Full16M.bin` is exactly 16,777,216 bytes and `*-Bios8M.bin` is its exact 8,388,608-byte BIOS slice. Each directory has a private `SHA256SUMS.txt` for the owner images and `Diff-Ranges.csv` with every contiguous changed-byte run in both SPI and BIOS coordinates. End offsets are exclusive. An existing identical result can be reused. Differing results in an existing output directory are preserved.

A fresh 8 MiB stock capture can be used without supplying a full SPI dump. Repeat the same input arguments for assembly and verification.

```powershell
python -B build/c612-p5v1/assemble.py --board t7810 --base-bios8m <bios-readback>
python -B build/c612-p5v1/verify.py --board t7810 --base-bios8m <bios-readback>
```

`--base-bios8m` alone produces the BIOS output only. Add `--base-spi <full-readback>` if the 16 MiB capture is from the same machine and contains the 8 MiB capture byte for byte. A supplied `--base-spi` can also be used independently. Capture-specific output directories are keyed by the selected local input. This preserves previous captures and avoids grafting descriptor, management-engine, network or board data from another dump.

The package [SHA256SUMS.txt](SHA256SUMS.txt) covers reviewed LF-normalized files. Approved PE hashes are pinned in [spec.py](spec.py). Keep the image manifests, actual images, reports and extracts private. See the [verification report](T7810-NoTBU-Verification.md) and [hardware bring-up checklist](HARDWARE-BRINGUP.md). This checkpoint is offline-verified and pending physical bench review.
