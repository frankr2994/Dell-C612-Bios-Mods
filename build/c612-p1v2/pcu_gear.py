"""Offline F23c cross-check. Uses only supplied V4P logs and extracted stock PE bodies."""
import argparse
import hashlib
import re
import struct
from pathlib import Path


PM_HZ = 3_579_545
HASHES = {
    "GenericComponentPeiEntry": "5333262c8a3e2b2a9fddd7d1433da367fc0cf764e47a4f7601517216fae855ac",
    "GenericComponentDxeEntry": "09287f9ac7579cd5baa20be0ca5eba9909c9eec53a4636d60e27e8cc6bfd8f1b",
    "IccPlatform": "720256683fdc6a932b98dd22b87f5defdfdb080756f2e2a2ec9f50b6eca5b788",
    "Volume_Top_File": "5e8fe947e21152b81747c0710a4df7a123c6ff39bbe589abd6685b5c9a2eba59",
}


def check(condition, message):
    if not condition:
        raise ValueError(message)


def inspect_modules(directory):
    images = {}
    for name, digest in HASHES.items():
        path, = directory.glob(f"Section_PE32_image_*_{name}_body.bin")
        data = path.read_bytes()
        check(hashlib.sha256(data).hexdigest() == digest, f"Unexpected F23c body: {name}")
        images[name] = data
    pei = images["GenericComponentPeiEntry"]
    dxe = images["GenericComponentDxeEntry"]
    icc = images["IccPlatform"]
    print("Stock F23c modules match. Static predictions only.")
    print("Cmd01 domain, tested data mask, retained mask, fallback ID")
    for pos in range(0x8E0, 0x950, 16):
        domain, mask, bit, fallback = struct.unpack_from("<4I", pei, pos)
        print(f"  {domain} 0x{mask:03X} 0x{bit:04X} 0x{fallback:02X}")
    check(pei[0x8924:0x8960] == dxe[0xD5A8:0xD5E4], "PEI and DXE tables differ")
    bands = list(struct.iter_unpack("<3I", pei[0x8924:0x8954]))
    print("Gear lookup in hundredths of MHz:", bands)
    print("Conditional record-0 range (Hz):", struct.unpack_from("<I", icc, 0x1B31)[0],
          struct.unpack_from("<I", icc, 0x1B0D)[0])
    print("Hypothetical valid manual inputs, both references 100.00 MHz")
    print("target    gear_cap  gear_record  host_record")
    for target in (10000, 10100, 10600, 10601, 12500):
        candidate, = (g for low, high, g in bands if low <= target <= high)
        for cap in (0, 1):
            gear = candidate if cap else 10000
            host = (10000 * target) // gear
            print(f"{target/100:7.2f}   {cap:7d}   {gear/100:10.2f}   {host/100:10.2f}")


def fields(line):
    return dict(p.split("=", 1) for p in line.split() if "=" in p)


def power(a, b, ticks, unit):
    check(0 < ticks < PM_HZ, "Invalid PM timer interval")
    return ((b - a) & 0xFFFFFFFF) * PM_HZ / ticks / (1 << unit)


def loaded(lines, unit):
    start, = (fields(s) for s in lines if s.startswith("PCU_LOAD cores="))
    cores = int(start["cores"])
    check(1 <= cores <= 16, "Invalid core count")
    points = {}
    for row in lines:
        if row.startswith("PCU_POINT "):
            p = fields(row)
            key = int(p["core"]), int(p["n"])
            check(key not in points and int(p["valid_mask"], 16) == 0x7FF, "Duplicate or invalid reading")
            points[key] = p
    check(len(points) == cores * 4, "Missing worker or sample")
    for n in (1, 2, 3):
        summary, = (fields(s) for s in lines if s.startswith(f"PCU_WINDOW n={n} "))
        check(summary["valid"] == "1" and int(summary["cores"]) == cores, f"Rejected window {n}")
        ratios, clocks, req, rows, limits, therm, tables = [], [], set(), set(), set(), set(), set()
        selectors, delivered = set(), set()
        latest, earliest = 0, PM_HZ
        for core in range(cores):
            a, b = points[core, n-1], points[core, n]
            first, last = int(a["t"]), int(b["t"])
            latest, earliest = max(latest, first), min(earliest, last)
            ap, mp, tsc = (int(b[k]) - int(a[k]) for k in ("ap", "mp", "tsc"))
            check(0 <= first < last <= PM_HZ and PM_HZ//25 <= last-first <= PM_HZ//16 and
                  117000000 <= tsc <= 143000000 and tsc*98//100 <= mp <= tsc*102//100 and
                  0 < ap <= 4*mp and int(b["blocks"]) >= 2, f"Bad interval core {core} n={n}")
            ratios.append((26000*ap + mp//2)//mp)
            clocks.append(ap * PM_HZ / (last-first) / 1e6)
            for p in (a, b):
                tables.add((p["sel"], p["ad"], p["ae"]))
                selectors.add(int(p["sel"], 16) >> 63)
                delivered.add((int(p["status"], 16) >> 8) & 255)
                req.add((int(p["req"], 16) >> 8) & 255)
                table = int(p["ae" if cores > 8 else "ad"], 16)
                rows.add((table >> (8*((cores-1) % 8))) & 255)
                limits.add(f'{int(p["limit"], 16) & 0xffff:04X}')
                therm.add(f'{int(p["therm"], 16) & 0x5555:04X}')
        check(earliest-latest > PM_HZ//25 and earliest-latest == int(summary["overlap_ticks"]) and
              min(ratios) == int(summary["min_x1000"]) and max(ratios) == int(summary["max_x1000"]),
              "Window summary or overlap mismatch")
        # 611 and 613 are package counters. Sample once, never sum across cores.
        a, b = points[0, n-1], points[0, n]
        watts = power(int(a["energy"], 16), int(b["energy"], 16), int(b["t"])-int(a["t"]), unit)
        perf = (int(b["pkgperf"], 16) - int(a["pkgperf"], 16)) & 0xFFFFFFFF
        print(f"  n={n} cores={cores} overlap_ms={(earliest-latest)*1000/PM_HZ:.2f} "
              f"row={sorted(rows)} req={sorted(req)} status={sorted(delivered)} "
              f"selector={sorted(selectors)} selector+table_variants={len(tables)} "
              f"busy_x1000={min(ratios)}..{max(ratios)} aperf_MHz={min(clocks):.1f}..{max(clocks):.1f} "
              f"690_active={sorted(limits)} 19C_status={sorted(therm)} W={watts:.2f} delta613={perf}")


def inspect_log(path, allow_fixture=False):
    text = path.read_text(encoding="ascii")
    lines = text.splitlines()
    check(lines and lines[0].startswith("V4TURBOPROBE ") and "board=ud4p" in lines[0], "Wrong probe")
    fixture = fields(lines[0])["fixture"]
    check(lines[-1] == f"END V4TURBOPROBE board=ud4p fixture={fixture}", "Incomplete capture")
    if fixture == "1":
        check(allow_fixture, "Synthetic capture, use --fixture for a decoder test")
        print(path.name, "SYNTHETIC, NO HARDWARE RESULT")
    else:
        check(fixture == "0" and "GATE native=1 layout=1" in lines and "signature=000406F1 virtual=0" in text,
              "No native F23c Broadwell measurement")
        print(path.name, "native")
    units = {int(v, 16) for v in re.findall(r"MSR 606 \S+ valid=1 value=(\w+)", text)}
    raw, = units
    unit = (raw >> 8) & 31
    if fixture == "0":
        watts = []
        for window in text.split("WINDOW index=")[1:]:
            m = re.search(r"msr=611 valid_start=1 start=(\w+) valid_end=1 end=(\w+)", window)
            timer = re.search(r"CLOCK pm_ticks=(\d+)", window)
            if m and timer:
                watts.append(round(power(int(m[1], 16), int(m[2], 16), int(timer[1]), unit), 2))
        lim = sorted({x[-4:] for x in re.findall(r"MSR 690 \S+ valid=1 value=(\w+)", text)})
        perf = sorted({int(x, 16) for x in re.findall(r"MSR 613 \S+ valid=1 value=(\w+)", text)})
        print(f"  serial 690_active={lim} 613_snapshot={perf} BSP_window_pkg_W={watts}")
        for s in lines:
            if s.startswith(("GEAR_", "OC_HOB ", "OC_PROVIDER ", "CLOCK_INPUT_", "PREBOOT ", "ICC clock=1 ")):
                print(" ", s)
    if any(s.startswith("PCU_LOAD failed=") for s in lines):
        raise ValueError(next(s for s in lines if s.startswith("PCU_LOAD failed=")))
    if any(s.startswith("PCU_LOAD cores=") for s in lines):
        loaded(lines, unit)
    elif "version=1.3 " in lines[0]:
        print("  No loaded result.", *[s for s in lines if s.startswith("PCU_LOAD")])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--modules", type=Path, help="Stock F23c UEFIExtract directory")
    parser.add_argument("--fixture", action="store_true", help="Allow clearly labeled synthetic logs")
    parser.add_argument("logs", type=Path, nargs="*")
    args = parser.parse_args()
    if not args.modules and not args.logs:
        parser.error("Supply logs or --modules")
    if args.modules:
        inspect_modules(args.modules)
    for pattern in args.logs:
        matches = sorted(pattern.parent.glob(pattern.name))
        if not matches:
            parser.error(f"No files matching {pattern}")
        for path in matches:
            try:
                inspect_log(path, args.fixture)
            except (KeyError, ValueError, IndexError) as exc:
                parser.error(f"{path}: {exc}")
