"""Print a private, read-only A34 capture summary. Never write firmware or capture files."""
import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "c612-p1v4"))
from decode import verify


def saved_power_1650(intel):
    """A34 stored requests only. XTU and firmware can change the live limits."""
    if len(intel) != 0x165E:
        raise ValueError("Expected the complete A34 IntelSetup store")

    def word(offset):
        return int.from_bytes(intel[offset:offset+2], "little")

    lines = [
        f"Saved PL1={word(0x124C)} W override={intel[0x124E]} window={word(0x124F)} s | "
        f"PL2={word(0x1253)} W enabled={intel[0x1252]} | power lock={intel[0x1256]}",
        f"Saved current control CB0={intel[0x1242]} CB1={intel[0x14A1]} CB2=0x{word(0x1249):04X}",
    ]
    if intel[0x14A1] and word(0x1249) == 0x800:
        lines.append("CB2 0x0800 has unverified Xeon semantics. No effective current limit inferred.")
    return lines


def ratios_1650(log, intel, preview=None):
    """Report all six active-core limits on a verified v4 capture, never authorize writes."""
    if not re.search(r"^CPU brand=.*\bE5-1650\s+v3\b", log, re.M):
        if preview is not None:
            raise ValueError("Ratio preview requires an E5-1650 v3 capture")
        return []
    records = re.split(r"(?m)^CPU index=", log)[1:]
    if len(intel) != 0x165E or len(records) != 12:
        raise ValueError("Expected A34 IntelSetup and all 12 E5-1650 v3 threads")
    topology, ids, cores, samples = set(), set(), set(), []
    for record in records:
        header = re.match(r"(\d+) bsp=[01] package=(\d+) core=(\d+) thread=(\d+) "
                          r"apic=([\da-f]+) flags=[\da-f]+ signature=000306f2 guard=1 ", record, re.I)
        if not header:
            raise ValueError("Incomplete E5-1650 v3 topology or incorrect CPU signature")
        index, package, core, thread, apic = header.groups()
        topology.add((int(package), int(core), int(thread)))
        ids.add((int(index), int(apic, 16)))
        cores.add(int(core))
        registers = {}
        for address, value in re.findall(
                r"^  MSR ([0-9a-f]{3}) \w+ valid=1 value=([0-9a-f]{16})\r?$", record, re.M | re.I):
            key = int(address, 16)
            if key in registers:
                raise ValueError(f"Repeated MSR {key:03X} sample")
            registers[key] = int(value, 16)
        samples.append(registers)
    if (len({idx for idx, _ in ids}) != 12 or len({apic for _, apic in ids}) != 12 or
            len({p for p, c, t in topology}) != 1 or len(cores) != 6 or
            {(c, t) for p, c, t in topology} != {(c, t) for c in cores for t in (0, 1)}):
        raise ValueError("Expected six distinct cores with two threads each")

    def common(address, mask=(1 << 64) - 1):
        if any(address not in sample for sample in samples):
            raise ValueError(f"Missing guarded MSR {address:03X} reading")
        values = {sample[address] & mask for sample in samples}
        if len(values) != 1:
            raise ValueError(f"MSR {address:03X} fields disagree across threads")
        return values.pop()

    common(0x13A)
    revision = common(0x8B, 0xFFFFFFFF00000000) >> 32
    platform = common(0xCE, 0x3000FF00)
    flex = common(0x194, 0x1F0000)
    turbo_off = common(0x1A0, 1 << 38) >> 38
    table = common(0x1AD).to_bytes(8, "little")
    limits = table[:6]
    selector = common(0x1AF, 1 << 63) >> 63
    unit = 1 << common(0x606, 15)
    power = common(0x610)
    base, programmable = (platform >> 8) & 255, (platform >> 28) & 1
    bins, locked = (flex >> 17) & 7, (flex >> 20) & 1
    saved = [int.from_bytes(intel[i:i+2], "little") for i in range(0x155A, 0x1566, 2)]
    lines = [
        f"E5-1650 v3 | 6 cores / 12 threads | reported microcode {revision:08X} (uncleared latch)",
        f"Saved C75={intel[0x1271]} (1 disables lock) | PEI OC={intel[0x14B3]} | "
        f"Turbo={intel[0xB1]} | Flex override={intel[0xA1]} | Core max={intel[0x14D5]}",
        "Saved XE limits 1C..6C (0=Auto)   " + " ".join(map(str, saved)),
        f"CPU base={base}x | ratio programmable={programmable} | OC bins={bins} | "
        f"OC lock={locked} | turbo disabled={turbo_off}",
        "MSR 1AD limits 1C..6C   " + " ".join(f"{r}x" for r in limits) + f" | 1AF[63]={selector}",
        f"Preboot MSR 610 PL1={(power & 0x7FFF)/unit:g} W enabled={(power >> 15) & 1} | "
        f"PL2={((power >> 32) & 0x7FFF)/unit:g} W enabled={(power >> 47) & 1} | "
        f"package power lock={power >> 63}",
    ]
    if (revision != 0x43 or "PACKAGE_MISMATCH" in log or base != 35 or limits[0] != 38 or
            not programmable or bins != 7 or locked or turbo_off or selector or
            flex & (1 << 16) or not all(35 <= r <= 38 for r in limits) or
            sorted(limits, reverse=True) != list(limits) or any(saved) or
            (intel[0x1271], intel[0x14B3], intel[0xB1], intel[0xA1], intel[0x14D5]) != (1, 0, 1, 0, 0)):
        lines.append("Review CPU revision, lock, ratio and policy fields before treating this as stock A34.")
        if preview is not None:
            lines.append("Ratio preview withheld due to baseline differences.")
    elif preview is not None:
        requested = list(preview)
        if len(requested) == 1:
            requested *= 6
        if (len(requested) != 6 or not all(35 <= r <= 50 for r in requested) or
                requested != sorted(requested, reverse=True)):
            raise ValueError("Use one ratio or six non-increasing ratios in the 35..50 preview range")
        # Keep both unused high bytes. No selector, power, voltage or clock changes.
        planned = bytes(requested) + table[6:]
        lines.append("Requested MHz at nominal 100 MHz   " + " ".join(str(100 * r) for r in requested))
        lines.append(f"Offline 1AD layout only   {table[::-1].hex()} -> {planned[::-1].hex()}")
    lines.append("This preboot capture cannot establish Windows load clocks, XTU settings or benchmark scores.")
    return lines


def summarize(folder, fixture=False, preview=None):
    log, files = verify(folder, fixture=fixture)
    rows = re.findall(r"^CPU index=(\d+) bsp=.*? signature=([a-fA-F0-9]+) guard=1 ", log, re.M)
    guards = re.findall(r"^  MSR 13A BOOT_GUARD_SACM_INFO valid=1 value=([0-9A-Fa-f]{16})\r?$", log, re.M)
    if len({i for i, cpu in rows}) != len(rows) or len({cpu for i, cpu in rows}) != 1:
        raise ValueError("CPU indices or signatures disagree")
    if len(guards) != len(rows) or len(set(guards)) != 1:
        raise ValueError("Missing or inconsistent per-thread Boot Guard samples")
    setup = files["Setup.bin"]
    intel = files["IntelSetup.bin"]
    try:
        cpu_summary = ratios_1650(log, intel, preview)
    except ValueError as error:
        if preview is not None:
            raise
        # An optional MSR may fault even in an otherwise complete inventory.
        cpu_summary = [f"E5-1650 v3 ratio review unavailable. {error}"]
    result = [
        f"Capture {'FIXTURE' if fixture else 'physical'} | CPU {rows[0][1]} | {len(rows)} guarded samples",
        f"MSR 13A raw {guards[0]} | independent boot policy review required",
        *(saved_power_1650(intel) if re.search(r"^CPU brand=.*\bE5-1650\s+v3\b", log, re.M) else []),
        *cpu_summary,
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
    parser.add_argument("--preview-ratios", type=int, nargs="+", metavar="X",
                        help="E5-1650 v3 only. Preview one synced ratio or six 1C..6C limits offline.")
    args = parser.parse_args()
    try:
        print(*summarize(args.capture, preview=args.preview_ratios), sep="\n")
    except (ValueError, OSError) as exc:
        parser.error(str(exc))
