"""Surgically splice XIP V4PeiProbe.ffs + 12-entry APRIORI into UD4P F23c (stock & rev-0).

Modifies ONLY two tightly fenced regions inside FV_BB (0xC00000..0xFFFFFF):
  1. File 01 (0x00C00078..0x00C00143, 0xCC bytes): original 11-entry APRIORI turned in-place
     into a valid EFI_FV_FILETYPE_FFS_PAD (0xF0) — ZERO modules shifted anywhere!
  2. Start of File 82 PAD free space (0x00D3F9F0..0x00D3F9F0 + total_spliced):
       - 0x00D3F9F0: New 12-entry APRIORI FFS (exact 11 stock GUIDs + V4PeiProbe as #12)
       - 0x00D3FAD0: V4PeiProbe.ffs (PEI_DEPEX + GenFw-rebased XIP IA32 PE32 @ 0xFFD3FB04 + UI + VER)
       - Aligned end: Shrunk EFI_FV_FILETYPE_FFS_PAD ending at 0x00FFDBB8 so Startup AP data
         at 0x00FFD000 and Volume Top File at 0x00FFDBB8 stay 100% byte-identical and unmoved!

Leaves Flash Descriptor, ME, GbE, DXE FV, FV_BB header, File 00 (ExtHeader), Files 02..81,
Microcodes, FIT, MPDT, Startup AP data (0x00FFD000), and Volume Top File 100% untouched.
"""
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from uuid import UUID

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
STOCK = ROOT / "BiosFiles/mb_bios_ga-x99-ud4p_f23c/X99UD4P.23c"
REV0 = ROOT / "build/c612-p1v7/runs/X99UD4P-F23c-Rev0.bin"
PEIM_EFI = HERE / "bin/V4PeiProbe.efi"
GENFW = ROOT / "toolchain/edk2/BaseTools/Bin/Win32/GenFw.exe"
UEFIEXTRACT = ROOT / "uefitool/UEFIExtract_NE_A76_win64/UEFIExtract.exe"
OUT_DIR = HERE / "runs"

STOCK_SHA256 = "27abdc6ac0e50d6d6ca0e937c0a7ab1efe8d2c53c46532b68f0cb1a5fb955517"
IMG_SIZE = 0x1000000
BASE_4G = 0x100000000 - IMG_SIZE

APRIORI_GUID = UUID("1B45CC0A-156A-428A-AF62-49864DA0E6E6")
V4PEIPROBE_GUID = UUID("9C4D82F0-5E71-4A13-B609-2E8C4F1A7D35")
PAD_GUID = UUID("FFFFFFFF-FFFF-FFFF-FFFF-FFFFFFFFFFFF")

# Stock F23c PEI_DEPEX: PUSH(gEfiPeiPcdPpiGuid) END
STOCK_PCD_DEPEX = bytes.fromhex("02254df301e24dad233ff336353ff323f108")

OLD_APRIORI_OFF = 0xC00078
OLD_APRIORI_SIZE = 0xCC
OLD_PAD82_OFF = 0xD3F9F0
OLD_PAD82_SIZE = 0x2BE1C8
STARTUP_AP_OFF = 0xFFD000
VTF_OFF = 0xFFDBB8

NEW_APRIORI_OFF = OLD_PAD82_OFF         # 0xD3F9F0, size 0xDC -> ends 0xD3FACC -> aligned 0xD3FAD0
NEW_PEIM_OFF = 0xD3FAD0                 # 24B FFS hdr -> 0xD3FAE8; 0x16B DEPEX -> 0xD3FAFE; 2B align -> 0xD3FB00
NEW_PE32_SEC_OFF = 0xD3FB00             # 4B sec hdr -> PE32 body @ 0xD3FB04
NEW_PE32_REBASE_VA = BASE_4G + 0xD3FB04 # 0xFFD3FB04


def sha256(buf: bytes) -> str:
    return hashlib.sha256(buf).hexdigest()


def ffs_header_checksum(hdr24: bytearray) -> int:
    # Checksum over bytes 0..15, 18..22 (excluding IntegrityCheck [16..17] and State [23])
    s = (sum(hdr24[0:16]) + sum(hdr24[18:23])) & 0xFF
    return (256 - s) & 0xFF


def make_ffs_header(guid: UUID, ftype: int, attr: int, total_size: int, state: int = 0xF8) -> bytes:
    assert 24 <= total_size < 0x1000000
    hdr = bytearray(24)
    hdr[0:16] = guid.bytes_le
    hdr[18] = ftype
    hdr[19] = attr
    hdr[20:23] = total_size.to_bytes(3, "little")
    hdr[23] = state
    hdr[16] = ffs_header_checksum(hdr)
    hdr[17] = 0xAA  # FFS_FIXED_CHECKSUM when FFS_ATTRIB_CHECKSUM == 0
    return bytes(hdr)


def make_section(stype: int, payload: bytes) -> bytes:
    total = 4 + len(payload)
    assert total < 0x1000000
    return total.to_bytes(3, "little") + bytes([stype]) + payload


def align4_pad(buf: bytearray):
    rem = len(buf) & 3
    if rem:
        buf.extend(b"\x00" * (4 - rem))


def build_peim_ffs() -> tuple[bytes, bytes]:
    if not PEIM_EFI.is_file():
        raise SystemExit(f"Missing {PEIM_EFI}; run compile.py first.")
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    rebased_efi = OUT_DIR / "V4PeiProbe-rebased.efi"
    shutil.copyfile(PEIM_EFI, rebased_efi)

    # Rebase XIP PE32 to exact flash VA 0xFFD3FB04 using EDK2 GenFw
    r = subprocess.run(
        [str(GENFW), "--rebase", hex(NEW_PE32_REBASE_VA), "-o", str(rebased_efi), str(rebased_efi)],
        capture_output=True, text=True,
    )
    if r.returncode != 0:
        raise SystemExit(f"GenFw rebase failed:\n{r.stdout}\n{r.stderr}")
    pe_bytes = rebased_efi.read_bytes()

    # Verify PE32 ImageBase matches exact flash VA 0xFFD3FB04
    pe_off = struct.unpack_from("<I", pe_bytes, 0x3C)[0]
    mach = struct.unpack_from("<H", pe_bytes, pe_off + 4)[0]
    ibase = struct.unpack_from("<I", pe_bytes, pe_off + 52)[0]
    assert mach == 0x014C, f"Unexpected machine {hex(mach)}"
    assert ibase == NEW_PE32_REBASE_VA, f"Rebase mismatch: {hex(ibase)} != {hex(NEW_PE32_REBASE_VA)}"

    # Build FFS sections matching stock F23c PEIMs: DEPEX (0x1B) -> PE32 (0x10) -> UI (0x15) -> VER (0x14)
    body = bytearray()
    sec_depex = make_section(0x1B, STOCK_PCD_DEPEX)
    assert len(sec_depex) == 0x16
    body.extend(sec_depex)
    align4_pad(body)
    assert 24 + len(body) == NEW_PE32_SEC_OFF - NEW_PEIM_OFF, (
        f"PE32 section offset mismatch: {hex(NEW_PEIM_OFF + 24 + len(body))} != {hex(NEW_PE32_SEC_OFF)}"
    )
    body.extend(make_section(0x10, pe_bytes))
    align4_pad(body)
    body.extend(make_section(0x15, "V4PeiProbe\0".encode("utf-16le")))
    align4_pad(body)
    body.extend(make_section(0x14, struct.pack("<H", 0) + "1.0\0".encode("utf-16le")))

    ffs = make_ffs_header(V4PEIPROBE_GUID, 0x06, 0x00, 24 + len(body)) + bytes(body)
    (OUT_DIR / "V4PeiProbe.ffs").write_bytes(ffs)
    return ffs, pe_bytes


def splice_image(base_img_path: Path, out_name: str, peim_ffs: bytes):
    base = base_img_path.read_bytes()
    assert len(base) == IMG_SIZE, f"Expected 16 MiB image, got {hex(len(base))}"
    assert base[0x10:0x14] == bytes.fromhex("5aa5f00f"), "Missing Intel Flash Descriptor"

    # Verify File 01 (APRIORI) and File 82 (PAD) match stock F23c layout
    assert base[OLD_APRIORI_OFF:OLD_APRIORI_OFF + 16] == APRIORI_GUID.bytes_le
    assert int.from_bytes(base[OLD_APRIORI_OFF + 20:OLD_APRIORI_OFF + 23], "little") == OLD_APRIORI_SIZE
    assert base[OLD_PAD82_OFF:OLD_PAD82_OFF + 16] == PAD_GUID.bytes_le
    assert base[OLD_PAD82_OFF + 18] == 0xF0
    assert int.from_bytes(base[OLD_PAD82_OFF + 20:OLD_PAD82_OFF + 23], "little") == OLD_PAD82_SIZE
    assert base[OLD_PAD82_OFF + 24:STARTUP_AP_OFF] == b"\xff" * (STARTUP_AP_OFF - (OLD_PAD82_OFF + 24))

    # Extract exact 11 stock APRIORI GUIDs (176 bytes starting at +28)
    stock_apriori_guids = base[OLD_APRIORI_OFF + 28:OLD_APRIORI_OFF + OLD_APRIORI_SIZE]
    assert len(stock_apriori_guids) == 11 * 16

    # 1. Build replacement 0xCC PAD file for old File 01 (0xC00078..0xC00143)
    old_slot_pad = make_ffs_header(PAD_GUID, 0xF0, 0x00, OLD_APRIORI_SIZE) + (b"\xff" * (OLD_APRIORI_SIZE - 24))
    assert len(old_slot_pad) == OLD_APRIORI_SIZE

    # 2. Build new 12-entry APRIORI FFS (0xDC bytes @ 0xD3F9F0)
    new_apriori_sec = make_section(0x19, stock_apriori_guids + V4PEIPROBE_GUID.bytes_le)
    new_apriori_ffs = make_ffs_header(APRIORI_GUID, 0x02, 0x00, 24 + len(new_apriori_sec)) + new_apriori_sec
    assert len(new_apriori_ffs) == 0xDC
    assert ((NEW_APRIORI_OFF + len(new_apriori_ffs) + 7) & ~7) == NEW_PEIM_OFF

    # 3. Compute new shrunk PAD file header immediately after V4PeiProbe.ffs
    new_pad_off = (NEW_PEIM_OFF + len(peim_ffs) + 7) & ~7
    new_pad_size = VTF_OFF - new_pad_off
    assert new_pad_off + 24 < STARTUP_AP_OFF - 0x10000, "Spliced PEIM unexpectedly close to Startup AP data"
    new_pad_hdr = make_ffs_header(PAD_GUID, 0xF0, 0x00, new_pad_size)

    # Apply surgical edit
    out = bytearray(base)
    out[OLD_APRIORI_OFF:OLD_APRIORI_OFF + OLD_APRIORI_SIZE] = old_slot_pad
    out[NEW_APRIORI_OFF:NEW_APRIORI_OFF + len(new_apriori_ffs)] = new_apriori_ffs
    out[NEW_PEIM_OFF:NEW_PEIM_OFF + len(peim_ffs)] = peim_ffs
    out[new_pad_off:new_pad_off + 24] = new_pad_hdr
    out_bytes = bytes(out)

    # Verify strict byte-diff fence
    allowed = [
        (OLD_APRIORI_OFF, OLD_APRIORI_OFF + OLD_APRIORI_SIZE),
        (NEW_APRIORI_OFF, new_pad_off + 24),
    ]
    changed = [i for i, (a, b) in enumerate(zip(base, out_bytes)) if a != b]
    for pos in changed:
        if not any(lo <= pos < hi for lo, hi in allowed):
            raise AssertionError(f"Unexpected byte change outside allowed ranges at {hex(pos)}")

    # Verify critical untouched regions
    assert out_bytes[:OLD_APRIORI_OFF] == base[:OLD_APRIORI_OFF]
    assert out_bytes[OLD_APRIORI_OFF + OLD_APRIORI_SIZE:OLD_PAD82_OFF] == base[OLD_APRIORI_OFF + OLD_APRIORI_SIZE:OLD_PAD82_OFF]
    assert out_bytes[STARTUP_AP_OFF:] == base[STARTUP_AP_OFF:]

    out_path = OUT_DIR / out_name
    out_path.write_bytes(out_bytes)

    # Independent UEFIExtract NE A76 verification
    rep_file = OUT_DIR / f"{out_name}.report.txt"
    if rep_file.exists():
        rep_file.unlink()
    r_out = subprocess.run([str(UEFIEXTRACT), str(out_path), "report"], capture_output=True, text=True)
    if r_out.returncode != 0:
        raise SystemExit(f"UEFIExtract failed on {out_path}:\n{r_out.stderr}")
    rep_text = rep_file.read_text(encoding="utf-8", errors="replace")

    # Compare stderr warnings against base image
    base_copy = OUT_DIR / f"_tmp_base_{out_name}"
    shutil.copyfile(base_img_path, base_copy)
    r_base = subprocess.run([str(UEFIEXTRACT), str(base_copy), "report"], capture_output=True, text=True)
    base_copy.unlink()
    base_rep = OUT_DIR / f"_tmp_base_{out_name}.report.txt"
    if base_rep.exists():
        base_rep.unlink()
    assert r_out.stderr == r_base.stderr, (
        f"UEFIExtract warnings differed for {out_name}!\nBase:\n{r_base.stderr}\nOut:\n{r_out.stderr}"
    )

    assert "V4PeiProbe" in rep_text, f"V4PeiProbe missing from UEFIExtract report for {out_name}"
    assert "9C4D82F0-5E71-4A13-B609-2E8C4F1A7D35" in rep_text
    assert "00D3F9F0" in rep_text and "1B45CC0A-156A-428A-AF62-49864DA0E6E6" in rep_text
    assert "00FFD000" in rep_text and "00000BB8" in rep_text

    print(f"=== Verified {out_name} ===")
    print(f"  Base input : {base_img_path.name} (SHA-256: {sha256(base)})")
    print(f"  Output     : {out_path} (SHA-256: {sha256(out_bytes)})")
    print(f"  Changed    : {len(changed)} bytes (strictly within 0xC00078..0xC00143 and 0xD3F9F0..{hex(new_pad_off + 24)})")
    print(f"  V4PeiProbe : FFS @ {hex(NEW_PEIM_OFF)} ({hex(len(peim_ffs))} B), PE32 XIP @ {hex(NEW_PE32_REBASE_VA)}")
    print(f"  Startup AP : 0xFFD000 intact (SHA-256 tail: {sha256(out_bytes[STARTUP_AP_OFF:])})")
    print(f"  UEFIExtract: 0 new warnings (identical to base image)")


def main():
    peim_ffs, _ = build_peim_ffs()
    assert sha256(STOCK.read_bytes()) == STOCK_SHA256
    splice_image(STOCK, "X99UD4P-F23c-PeiProbe.bin", peim_ffs)
    if REV0.is_file():
        splice_image(REV0, "X99UD4P-F23c-Rev0-PeiProbe.bin", peim_ffs)
    else:
        print(f"NOTE: {REV0} not found; run build/c612-p1v7/build_rev0_f23c.py to also splice Rev-0.")


if __name__ == "__main__":
    main()
