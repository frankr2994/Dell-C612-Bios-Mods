"""Surgically build and verify a FIT-compacted rev-0 (no 0x406F1 microcode) UD4P F23c image.

Modifies ONLY:
  1. PEI microcode FFS body (0xD321E0..0xD3F9DF): removes 0x406F1 (0x7000 bytes),
     shifts 0x406F0 (0x6800 bytes) down from 0xD391E0 to 0xD321E0, fills freed tail
     0xD389E0..0xD3F9DF with 0xFF, and preserves the MPDT trailer at 0xD3F9E0..0xD3F9EF.
  2. FIT header and slot 4 (0xBF000E..0xBF000F, 0xBF0040..0xBF004F): retires slot 4
     to 16 x 0xFF (Type 0x7F) since slot 3 (0xFFD321E0) now points to 0x406F0, sets
     C_V=1 and updates the FIT checksum byte so sum(FIT) & 0xFF == 0.

Leaves Flash Descriptor, ME, GbE, DXE FV, FFS headers, MPDT, Startup AP data (0xFFD000),
Volume Top File, Startup ACM (FIT Type 2), and all other bytes 100% identical to stock F23c.
"""
import glob
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
STOCK = ROOT / "BiosFiles/mb_bios_ga-x99-ud4p_f23c/X99UD4P.23c"
UEFIEXTRACT = ROOT / "uefitool/UEFIExtract_NE_A76_win64/UEFIExtract.exe"
OUT_DIR = HERE / "runs"
OUT_IMG = OUT_DIR / "X99UD4P-F23c-Rev0.bin"

STOCK_SHA256 = "27abdc6ac0e50d6d6ca0e937c0a7ab1efe8d2c53c46532b68f0cb1a5fb955517"
IMG_SIZE = 0x1000000
BASE_4G = 0x100000000 - IMG_SIZE

FIT_OFF = 0xBF0000
FIT_ENTRIES = 26
UCODE_FFS_OFF = 0xD215C8
UCODE_FFS_SIZE = 0x1E428

OFF_306F2 = 0xD215E0
LEN_306F2 = 0x8400
OFF_306F1 = 0xD299E0
LEN_306F1 = 0x8800
OFF_406F1 = 0xD321E0
LEN_406F1 = 0x7000
OFF_406F0 = 0xD391E0
LEN_406F0 = 0x6800
OFF_MPDT = 0xD3F9E0
LEN_MPDT = 0x10


def sha256(buf: bytes) -> str:
    return hashlib.sha256(buf).hexdigest()


def parse_ucode(buf: bytes, off: int):
    hver, rev, date, psid, mck, lver, pf, dsz, tsz = struct.unpack_from("<IIIIIIIII", buf, off)
    if tsz == 0:
        tsz = 2048
    if hver != 1 or lver != 1:
        raise AssertionError(f"Invalid microcode header at {hex(off)}: hver={hver} lver={lver}")
    sum32 = sum(struct.unpack_from(f"<{tsz // 4}I", buf, off)) & 0xFFFFFFFF
    if sum32 != 0:
        raise AssertionError(f"Bad microcode checksum at {hex(off)}: sum32={hex(sum32)}")
    return {"psid": psid, "rev": rev, "pf": pf, "date": date, "dsz": dsz, "tsz": tsz}


def scan_406f1_headers(buf: bytes):
    pat = struct.pack("<I", 0x000406F1)
    hits = []
    pos = 0
    while True:
        idx = buf.find(pat, pos)
        if idx == -1:
            break
        if idx >= 12 and idx + 24 <= len(buf):
            hver, rev, date, psid, mck, lver, pf, dsz, tsz = struct.unpack_from("<IIIIIIIII", buf, idx - 12)
            if hver == 1 and lver == 1 and psid == 0x406F1 and 2048 <= tsz <= 0x20000 and (tsz & 0x3FF) == 0:
                hits.append((idx - 12, rev, pf, tsz))
        pos = idx + 4
    return hits


def build_and_verify():
    if not STOCK.is_file():
        raise SystemExit(f"Stock F23c image not found: {STOCK}")
    stock = STOCK.read_bytes()
    assert len(stock) == IMG_SIZE, f"Expected {hex(IMG_SIZE)} bytes, got {hex(len(stock))}"
    assert sha256(stock) == STOCK_SHA256, f"Stock SHA-256 mismatch: {sha256(stock)}"
    assert stock[0x10:0x14] == bytes.fromhex("5aa5f00f"), "Missing Intel Flash Descriptor"

    # Verify stock FIT pointer and entries
    fit_ptr = struct.unpack_from("<I", stock, IMG_SIZE - 0x40)[0]
    assert fit_ptr == BASE_4G + FIT_OFF, f"Unexpected FIT ptr {hex(fit_ptr)}"
    assert stock[FIT_OFF:FIT_OFF + 8] == b"_FIT_   "
    assert int.from_bytes(stock[FIT_OFF + 8:FIT_OFF + 11], "little") == FIT_ENTRIES

    # Verify stock microcode FFS and all 4 records + MPDT
    assert int.from_bytes(stock[UCODE_FFS_OFF + 20:UCODE_FFS_OFF + 23], "little") == UCODE_FFS_SIZE
    assert (stock[UCODE_FFS_OFF + 19] & 0x40) == 0, "FFS_ATTRIB_CHECKSUM unexpectedly set"
    u0 = parse_ucode(stock, OFF_306F2)
    u1 = parse_ucode(stock, OFF_306F1)
    u2 = parse_ucode(stock, OFF_406F1)
    u3 = parse_ucode(stock, OFF_406F0)
    assert (u0["psid"], u0["tsz"]) == (0x306F2, LEN_306F2)
    assert (u1["psid"], u1["tsz"]) == (0x306F1, LEN_306F1)
    assert (u2["psid"], u2["rev"], u2["tsz"]) == (0x406F1, 0x0B00002E, LEN_406F1)
    assert (u3["psid"], u3["rev"], u3["tsz"]) == (0x406F0, 0x10, LEN_406F0)
    assert stock[OFF_MPDT:OFF_MPDT + 4] == b"MPDT"
    assert len(scan_406f1_headers(stock)) == 1

    # Perform surgical edit
    out = bytearray(stock)

    # 1. Shift 0x406F0 down over 0x406F1 and 0xFF-fill freed 0x7000 bytes
    out[OFF_406F1:OFF_406F1 + LEN_406F0] = stock[OFF_406F0:OFF_406F0 + LEN_406F0]
    out[OFF_406F1 + LEN_406F0:OFF_MPDT] = b"\xff" * LEN_406F1

    # 2. Retire FIT slot [4] (old 0x406F0 pointer) to Type 0x7F (16 x 0xFF)
    #    Slot [3] (0xFFD321E0) now points directly to shifted 0x406F0!
    slot4 = FIT_OFF + 4 * 16
    assert struct.unpack_from("<Q", stock, slot4)[0] == BASE_4G + OFF_406F0
    out[slot4:slot4 + 16] = b"\xff" * 16

    # 3. Set FIT Header C_V=1 and recompute checksum
    out[FIT_OFF + 14] = 0x80
    out[FIT_OFF + 15] = 0x00
    fit_sum = sum(out[FIT_OFF:FIT_OFF + FIT_ENTRIES * 16]) & 0xFF
    out[FIT_OFF + 15] = (256 - fit_sum) & 0xFF
    assert (sum(out[FIT_OFF:FIT_OFF + FIT_ENTRIES * 16]) & 0xFF) == 0

    out_bytes = bytes(out)

    # Verify strict byte-diff fence
    allowed_ranges = [
        (FIT_OFF + 14, FIT_OFF + 16),
        (slot4, slot4 + 16),
        (OFF_406F1, OFF_MPDT),
    ]
    changed = [i for i, (a, b) in enumerate(zip(stock, out_bytes)) if a != b]
    for pos in changed:
        if not any(lo <= pos < hi for lo, hi in allowed_ranges):
            raise AssertionError(f"Unexpected byte change outside allowed ranges at {hex(pos)}")

    # Verify untouched regions
    assert out_bytes[:FIT_OFF] == stock[:FIT_OFF]
    assert out_bytes[FIT_OFF + 5 * 16:OFF_406F1] == stock[FIT_OFF + 5 * 16:OFF_406F1]
    assert out_bytes[OFF_MPDT:] == stock[OFF_MPDT:]  # MPDT + Startup AP pad + Startup AP (0xFFD000) + VTF

    # Verify zero 0x406F1 microcodes anywhere in the 16 MiB image
    assert scan_406f1_headers(out_bytes) == [], "0x406F1 microcode header still present!"

    # Verify all 3 surviving FIT Type 1 entries
    expected_fit = [
        (1, BASE_4G + OFF_306F2, 0x306F2, 0x3D, LEN_306F2),
        (2, BASE_4G + OFF_306F1, 0x306F1, 0x80000013, LEN_306F1),
        (3, BASE_4G + OFF_406F1, 0x406F0, 0x10, LEN_406F0),
    ]
    for idx, exp_addr, exp_psid, exp_rev, exp_tsz in expected_fit:
        e = FIT_OFF + idx * 16
        addr = struct.unpack_from("<Q", out_bytes, e)[0]
        et = out_bytes[e + 14] & 0x7F
        assert addr == exp_addr and et == 1
        u = parse_ucode(out_bytes, addr - BASE_4G)
        assert (u["psid"], u["rev"], u["tsz"]) == (exp_psid, exp_rev, exp_tsz)
    for idx in range(4, 21):
        assert out_bytes[FIT_OFF + idx * 16:FIT_OFF + (idx + 1) * 16] == b"\xff" * 16

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    OUT_IMG.write_bytes(out_bytes)
    out_sha = sha256(out_bytes)

    # Independent UEFIExtract NE verification
    if not UEFIEXTRACT.is_file():
        raise SystemExit(f"UEFIExtract not found: {UEFIEXTRACT}")
    dump_dir = OUT_DIR / f"{OUT_IMG.name}.dump"
    if dump_dir.exists():
        shutil.rmtree(dump_dir)
    rep_file = OUT_DIR / f"{OUT_IMG.name}.report.txt"
    if rep_file.exists():
        rep_file.unlink()

    r_rep = subprocess.run([str(UEFIEXTRACT), str(OUT_IMG), "report"], capture_output=True, text=True)
    r_dmp = subprocess.run([str(UEFIEXTRACT), str(OUT_IMG), "all"], capture_output=True, text=True)
    if r_rep.returncode != 0 or r_dmp.returncode != 0:
        raise SystemExit(f"UEFIExtract failed: rep={r_rep.returncode} dmp={r_dmp.returncode}\n{r_rep.stderr}\n{r_dmp.stderr}")

    rep_text = rep_file.read_text(encoding="utf-8", errors="replace")
    ucode_lines = [l for l in rep_text.splitlines() if "Intel microcode" in l]
    startup_lines = [l for l in rep_text.splitlines() if "Startup AP data" in l]
    assert len(ucode_lines) == 3, f"Expected 3 Intel microcode lines in report, got {len(ucode_lines)}"
    assert any("00D215E0" in l for l in ucode_lines)
    assert any("00D299E0" in l for l in ucode_lines)
    assert any("00D321E0" in l and "00006800" in l for l in ucode_lines)
    assert any("00FFD000" in l and "00000BB8" in l for l in startup_lines)

    # Scan ALL extracted sections for any compressed/nested 0x406F1 microcode
    nested_hits = []
    for f in glob.glob(str(dump_dir / "*body.bin")):
        hits = scan_406f1_headers(Path(f).read_bytes())
        if hits:
            nested_hits.append((f, hits))
    assert not nested_hits, f"Found 0x406F1 in extracted sections: {nested_hits}"

    # Compare UEFIExtract stderr messages against stock F23c
    stock_rep_proc = subprocess.run([str(UEFIEXTRACT), str(STOCK), "report"], capture_output=True, text=True)
    stock_rep_path = STOCK.with_name(STOCK.name + ".report.txt")
    if stock_rep_path.exists():
        stock_rep_path.unlink()
    assert r_rep.stderr == stock_rep_proc.stderr, (
        f"UEFIExtract warnings differed!\nStock:\n{stock_rep_proc.stderr}\nRev0:\n{r_rep.stderr}"
    )

    summary = [
        "=== UD4P F23c Rev-0 Image Verification ===",
        f"Stock input : {STOCK} (SHA-256: {STOCK_SHA256})",
        f"Rev-0 output: {OUT_IMG} (SHA-256: {out_sha})",
        f"Total size  : {hex(len(out_bytes))} ({len(out_bytes)} bytes)",
        f"Changed bytes: {len(changed)} (strictly within FIT header/slot4 and 0xD321E0..0xD3F9DF)",
        f"FIT header  : entries={FIT_ENTRIES}, C_V=1 (0x{out_bytes[FIT_OFF+14]:02X}), cksum=0x{out_bytes[FIT_OFF+15]:02X}, sum=0x00",
        "Surviving FIT Type 1 microcodes:",
        "  [1] 0xFFD215E0 -> 0x306F2 rev 0x0000003D (0x8400 bytes, sum32=0)",
        "  [2] 0xFFD299E0 -> 0x306F1 rev 0x80000013 (0x8800 bytes, sum32=0)",
        "  [3] 0xFFD321E0 -> 0x406F0 rev 0x00000010 (0x6800 bytes, sum32=0)",
        "  [4..20]        -> retired Type 0x7F (16 x 0xFF)",
        f"MPDT + Startup AP (0xFFD000) + VTF SHA-256: {sha256(out_bytes[OFF_MPDT:])} (identical to stock)",
        "0x406F1 scan (raw image + all UEFIExtract sections): 0 matches",
        f"UEFIExtract NE A76 report: 3 microcodes, Startup AP intact, warnings identical to stock ({len(r_rep.stderr.splitlines())} lines)",
    ]
    report_txt = "\n".join(summary) + "\n"
    (OUT_DIR / "verification-summary.txt").write_text(report_txt, encoding="utf-8")
    print(report_txt)


if __name__ == "__main__":
    build_and_verify()
