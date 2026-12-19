"""Rebuild solely from factory firmware and the four pinned payloads."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
from spec import ROOT, HERE, WORK, TOOLS, CLEAN, PE, REGIONS, SPLIT, BASE, require


def check():
    WORK.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        root = Path(tmp)
        # Recreate only the relative paths used by assembly. No SPI backup,
        # parsed private trees, prior work directories or outputs are staged.
        inputs = [CLEAN, HERE / "assemble.py", HERE / "spec.py"]
        for payloads in PE.values():
            inputs.extend(payloads.values())
        for src in inputs:
            dst = root / src.relative_to(ROOT)
            dst.parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(src, dst)
        build = root / HERE.relative_to(ROOT)
        cmd = [sys.executable, "-I", "-B", "-c", """
import sys
sys.path.insert(0, '.')
import assemble
from spec import STOCK, REGIONS, require, RELEASE_HASH, digest, Path
require(not STOCK.exists(), 'Unexpected backup')
assemble.TOOLS = Path(sys.argv[1])
for stage in REGIONS:
    data = assemble.assemble(stage)
    require(digest(data) == RELEASE_HASH[stage], 'Clean-room hash')
    REGIONS[stage].parent.mkdir(exist_ok=True)
    REGIONS[stage].write_bytes(data)
""", TOOLS]
        subprocess.run(cmd, cwd=build, check=True)
        for stage, region in REGIONS.items():
            candidate = (root / region.relative_to(ROOT)).read_bytes()
            require(candidate == region.read_bytes(), "Factory-only reproduction failed")
            print("PASS factory-only reproduction", stage)

        # Test the helper as an owner without a toolchain or original project dump.
        prefix = bytearray([0x53])*SPLIT
        prefix[16:20] = bytes.fromhex("5aa5f00f")
        prefix[22] = 4
        prefix[64:84] = bytes.fromhex("00000000 0008ff0f 1500ff07 11001400 01001000")
        backup = root / "synthetic.bin"
        owner = prefix + CLEAN.read_bytes()[SPLIT-BASE:]
        backup.write_bytes(owner)
        for stage, region in REGIONS.items():
            cmd = [sys.executable, "-B", "assemble.py", "--stage", stage,
                   "--merge-dump", backup, "--region", root / region.relative_to(ROOT)]
            subprocess.run(cmd, cwd=build, check=True)
            merged = build / "out" / ("private-owner-" + stage + "-16M.bin")
            require(merged.read_bytes() == prefix + region.read_bytes()[SPLIT-BASE:],
                    "Owner merge mismatch")
            repeat = subprocess.run(cmd, cwd=build, capture_output=True)
            require(repeat.returncode != 0 and b"FileExistsError" in repeat.stderr and
                    backup.read_bytes() == owner, "Owner overwrite protection")
            print("PASS owner CLI, preservation and no overwrite", stage)


if __name__ == "__main__":
    check()
