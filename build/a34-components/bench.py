"""Print a private, read-only A34 capture summary. Never write firmware or capture files."""
import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "c612-p1v4"))
from decode import verify


def summarize(folder, fixture=False):
    log, files = verify(folder, fixture=fixture)
    rows = re.findall(r"^CPU index=(\d+) bsp=.*? signature=([a-fA-F0-9]+) guard=1 ", log, re.M)
    guards = re.findall(r"^  MSR 13A BOOT_GUARD_SACM_INFO valid=1 value=([0-9A-Fa-f]{16})\r?$", log, re.M)
    if len({i for i, cpu in rows}) != len(rows) or len({cpu for i, cpu in rows}) != 1:
        raise ValueError("CPU indices or signatures disagree")
    if len(guards) != len(rows) or len(set(guards)) != 1:
        raise ValueError("Missing or inconsistent per-thread Boot Guard samples")
    setup = files["Setup.bin"]
    intel = files["IntelSetup.bin"]
    result = [
        f"Capture {'FIXTURE' if fixture else 'physical'} | CPU {rows[0][1]} | {len(rows)} guarded samples",
        f"MSR 13A raw {guards[0]} | independent boot policy review required",
        f"UEFI {setup[0xdb]} | CSM {setup[0x54]} | legacy ROM {setup[0x25c]}",
        f"Requested split codes (slots 1, 2, 4) {intel[0x534]}, {intel[0x52c]}, {intel[0x530]}",
        "BifurcationData " + ("verified" if "BifurcationData.bin" in files else "unavailable"),
        "ReBAR preset preview (saved A34 enum -> staged enum)",
    ]
    for name, current, target in [
        ("Above 4G", setup[0x2a], 1),
        ("64-bit allocation", intel[0x54], 1),
        ("PCI MMIO", setup[0x2b9], 2),
        ("High base", int.from_bytes(intel[0xf71:0xf75], "little"), 0),
        ("High size", int.from_bytes(intel[0xf75:0xf79], "little"), 0),
    ]:
        result.append(f"  {name}   {current} -> {target}")
    for section in re.split(r"(?m)(?=^PCI )", log):
        match = re.match(r"PCI ([0-9a-fA-F:.]+) id=([0-9a-fA-F]{8}) class=03", section)
        if match:
            result.append(f"Display {match[1]} PCI ID {match[2]}")
            for bar, length in re.findall(r"BAR(\d+) resource type=0 base=\w+ length=(\w+)", section):
                result.append(f"  BAR{bar} {int(length, 16):,} bytes")
    result.append("This summary does not establish ReBAR support, S3 behavior or recovery readiness.")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    args = parser.parse_args()
    try:
        print(*summarize(args.capture), sep="\n")
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
