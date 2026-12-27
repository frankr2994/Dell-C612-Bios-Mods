"""Build and offline-verify GA-X99-UD4P F23f Control (PeiProbe) and Full-Boat Lab images.

Inputs:
  - BiosFiles/X99UD4P_Complete (1)/X99UD4PMod.F23f (16 MiB)
  - build/c612-p1v9/bin/V4PeiProbe.efi (IA32 XIP PEIM, Capstone-audited 0 static writes)
  - build/c612-p1v10/bin/UD4PModDxe.efi (X64 DXE driver, Capstone-audited)

Outputs (in gitignored build/c612-p1v10/runs/):
  1. X99UD4P-F23f-PeiProbe.bin  - Control image: F23f + V4PeiProbe XIP PEIM ONLY (stock uCode 0x0B000041 in FIT/PEI)
  2. X99UD4P-F23f-FullLab.bin   - Full-boat 5-pillar image:
       Pillar 1: 0x406F1 rev 0x0B000041 removed from FIT/PEI (compacted, C_V=1) -> moved to DXE RAW FFS (5A4F6F10)
       Pillar 2: V4PeiProbe XIP PEIM spliced in FV_BB APRIORI #12 (rebased to 0xFFD43EE4)
       Pillar 3: PlatformCpuPolicy RDIMM check patched to preserve explicit Enabled while keeping Auto stock-safe
       Pillar 4: Setup IFR (Gear Ratio / Host-PCIe Clock / Spread Spectrum) + Platform IFR (Form 0x0385 Auto Cstate) unhidden
       Pillar 5: UD4PModDxe (F9 Lab Menu, Microcode ON/OFF toggle default ON, Rev-0 probes, 0xE2 control, USB export)
"""
import glob
import hashlib
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from uuid import UUID
import zlib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "toolchain/python"))
import capstone
import pefile

BASE_F23F = ROOT / "BiosFiles/X99UD4P_Complete (1)/X99UD4PMod.F23f"
PEIM_EFI = ROOT / "build/c612-p1v9/bin/V4PeiProbe.efi"
DXE_EFI = HERE / "bin/UD4PModDxe.efi"
GENFW = ROOT / "toolchain/edk2/BaseTools/Bin/Win32/GenFw.exe"
LZMA = ROOT / "toolchain/edk2/BaseTools/Bin/Win32/LzmaCompress.exe"
UEFIEXTRACT = ROOT / "uefitool/UEFIExtract_NE_A76_win64/UEFIExtract.exe"
OUT_DIR = HERE / "runs"

BASE_F23F_SHA256 = "4793c4cfab3a757895f38cb20affbe5a6cf77f12ed00a8297fb7b0fbbd4e085b"
IMG_SIZE = 0x1000000
BASE_4G = 0x100000000 - IMG_SIZE

# GUIDs
APRIORI_GUID = UUID("1B45CC0A-156A-428A-AF62-49864DA0E6E6")
V4PEIPROBE_GUID = UUID("9C4D82F0-5E71-4A13-B609-2E8C4F1A7D35")
PAD_GUID = UUID("FFFFFFFF-FFFF-FFFF-FFFF-FFFFFFFFFFFF")
LZMA_SEC_GUID = UUID("EE4E5898-3914-4259-9D6E-DC7BD79403CF")
UD4P_UCODE_GUID = UUID("5A4F6F10-F23F-4B41-9A01-202612260041")
UD4P_DXE_GUID = UUID("6D4F23F0-994D-4B10-A1C2-202612260001")

SETUP_GUID = UUID("899407D7-99FE-43D8-9A21-79EC328CAC21")
CPUPOLICY_GUID = UUID("76A7B4FC-C8D5-462D-A4D2-6E88338A772A")
PLATFORM_GUID = UUID("ABBCE13D-E25A-4D9F-A1F9-2F7710786892")

# DXE DEPEX for UD4PModDxe:
# VariableArch AND VariableWriteArch AND MpService AND HiiDatabase AND HiiString AND HiiConfigRouting
VAR_ARCH_GUID    = UUID("1E5668E2-8481-11D4-BCF1-0080C73C8881")
VAR_WRITE_GUID   = UUID("6441F818-6362-4E44-B570-7DBA31DD2453")
MP_SVC_GUID      = UUID("3FDDA605-A76E-4F46-AD29-12F4531B3D08")
HII_DB_GUID      = UUID("EF9FC172-A1B2-4693-B327-6D32FC416042")
HII_STR_GUID     = UUID("0FD96974-23AA-4CDC-B9CB-98D17750322A")
HII_ROUTING_GUID = UUID("587E72D7-CC50-4F79-8209-CA291FC1A10F")
UD4P_DXE_DEPEX = (
    b"\x02" + VAR_ARCH_GUID.bytes_le +
    b"\x02" + VAR_WRITE_GUID.bytes_le + b"\x03" +
    b"\x02" + MP_SVC_GUID.bytes_le + b"\x03" +
    b"\x02" + HII_DB_GUID.bytes_le + b"\x03" +
    b"\x02" + HII_STR_GUID.bytes_le + b"\x03" +
    b"\x02" + HII_ROUTING_GUID.bytes_le + b"\x03" +
    b"\x08"
)
STOCK_PCD_DEPEX = bytes.fromhex("02254df301e24dad233ff336353ff323f108")

# Audited NVAR StdDefaults -> Setup / IntelSetup offsets + external StdDefaults mirror
NVAR_STDDEFAULTS_OFF = 0x200060
NVAR_STDDEFAULTS_SIZE = 0x1EAB
NVAR_SETUP_DATA_OFF = 0x200088
SETUP_STORAGE_BOOT_OFF = NVAR_SETUP_DATA_OFF + 0x047F  # 0x200507: 0x02 (Legacy Only) -> 0x01 (UEFI Only)
NVAR_INTELSETUP_OFF = 0x2006A8
NVAR_INTELSETUP_DATA_OFF = 0x2006BE  # after 11B NVAR header + "IntelSetup\0"
INTELSETUP_IOU2_PCIE3_OFF = NVAR_INTELSETUP_DATA_OFF + 0x0539  # 0x200BF7: 0xFF (Auto) -> 0x00 (x4x4)
EXT_DEFAULTS_OFF = 0x742FF0
EXT_DEFAULTS_END = 0x7433E8
EXT_DEFAULTS_GUID = UUID("9221315B-30BB-46B5-813E-1B1BF4712BD3")
SETUP_STORAGE_IFR_SITES = ((0x1B840, 0x01DE), (0x1CCFF, 0x0254))

# Audited PeiCore FFS (FV_BB) for PcdPeiCoreMaxPeimPerFv: 0x40 (64) -> 0x50 (80)
PEICORE_FFS_OFF = 0xC016A8
PEICORE_GUID = UUID("52C05B14-0B98-496C-BC3B-04B50211D680")
PEICORE_PE_OFF = 0xC016C4
PEICORE_PE_VA = BASE_4G + PEICORE_PE_OFF  # 0xFFC016C4

# Audited F23f offsets
FIT_OFF = 0xBF0000
FIT_ENTRIES = 26
UCODE_FFS_OFF = 0xD215A8
UCODE_FFS_SIZE = 0x22828
OFF_306F2, LEN_306F2 = 0xD215C0, 0x9800
OFF_306F1, LEN_306F1 = 0xD2ADC0, 0x8800
OFF_406F1, LEN_406F1 = 0xD335C0, 0x8C00
OFF_406F0, LEN_406F0 = 0xD3C1C0, 0x7C00
OFF_MPDT = 0xD43DC0

OLD_APRIORI_OFF, OLD_APRIORI_SIZE = 0xC00078, 0xCC
OLD_PAD82_OFF, OLD_PAD82_SIZE = 0xD43DD0, 0x2B9DE8
STARTUP_AP_OFF = 0xFFD000
VTF_OFF = 0xFFDBB8

NEW_APRIORI_OFF = OLD_PAD82_OFF         # 0xD43DD0, len 0xDC -> aligned 0xD43EB0
NEW_PEIM_OFF = 0xD43EB0                 # +0x18 hdr +0x16 depex +2B pad = 0xD43EE0 sec -> PE32 @ 0xD43EE4
NEW_PE32_SEC_OFF = 0xD43EE0
NEW_PE32_REBASE_VA = BASE_4G + 0xD43EE4 # 0xFFD43EE4

DXE_FV_OFF = 0x280000
DXE_FV_END = 0xBF0000
DXE_FREE_START = 0x820538
SETUP_FFS_OFF = 0x2C9118
CPUPOLICY_FFS_OFF = 0x33A808
PLATFORM_FFS_OFF = 0x341E20


def sha256(buf: bytes) -> str:
    return hashlib.sha256(buf).hexdigest()


def ffs_header_checksum(hdr24: bytearray) -> int:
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


def update_pe_checksum(pe_bytes: bytes) -> bytes:
    pe = pefile.PE(data=pe_bytes, fast_load=True)
    ck = pe.generate_checksum()
    out = bytearray(pe_bytes)
    pe_off = struct.unpack_from("<I", out, 0x3C)[0]
    struct.pack_into("<I", out, pe_off + 24 + 64, ck)
    pe.close()
    verify = pefile.PE(data=bytes(out), fast_load=True)
    assert verify.verify_checksum(), "PE checksum verification failed"
    verify.close()
    return bytes(out)


def parse_ucode(buf: bytes, off: int):
    hver, rev, date, psid, mck, lver, pf, dsz, tsz = struct.unpack_from("<9I", buf, off)
    if tsz == 0:
        tsz = 2048
    assert hver == 1 and lver == 1, f"Bad ucode hdr at {hex(off)}"
    sum32 = sum(struct.unpack_from(f"<{tsz // 4}I", buf, off)) & 0xFFFFFFFF
    assert sum32 == 0, f"Bad ucode checksum at {hex(off)}"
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
            hver, rev, date, psid, mck, lver, pf, dsz, tsz = struct.unpack_from("<9I", buf, idx - 12)
            if hver == 1 and lver == 1 and psid == 0x406F1 and 2048 <= tsz <= 0x20000 and (tsz & 0x3FF) == 0:
                hits.append((idx - 12, rev, pf, tsz))
        pos = idx + 4
    return hits


def lzma_decompress(blob: bytes, tag: str) -> bytes:
    tmp_in = OUT_DIR / f"_tmp_{tag}.lzma"
    tmp_out = OUT_DIR / f"_tmp_{tag}.dec"
    tmp_in.write_bytes(blob)
    r = subprocess.run([str(LZMA), "-d", "-o", str(tmp_out), str(tmp_in)], capture_output=True, text=True)
    assert r.returncode == 0, f"LZMA decompress failed for {tag}: {r.stderr}"
    data = tmp_out.read_bytes()
    tmp_in.unlink(missing_ok=True)
    tmp_out.unlink(missing_ok=True)
    return data


def lzma_compress(blob: bytes, tag: str, dictionary_bits=None) -> bytes:
    tmp_in = OUT_DIR / f"_tmp_{tag}.raw"
    tmp_out = OUT_DIR / f"_tmp_{tag}.lzma"
    tmp_in.write_bytes(blob)
    opts = [] if dictionary_bits is None else ["d", str(dictionary_bits)]
    r = subprocess.run([str(LZMA), "-e", *opts, "-o", str(tmp_out), str(tmp_in)], capture_output=True, text=True)
    assert r.returncode == 0, f"LZMA compress failed for {tag}: {r.stderr}"
    comp = tmp_out.read_bytes()
    tmp_in.unlink(missing_ok=True)
    tmp_out.unlink(missing_ok=True)
    # Round-trip assert
    assert lzma_decompress(comp, tag + "_rt") == blob, f"LZMA round-trip mismatch for {tag}"
    return comp


def sync_external_defaults(full: bytearray, base: bytes):
    """Sync Setup[0x047F]=0x01 (UEFI Only) and IntelSetup[0x0539]=0x00 (x4x4) into external StdDefaults FFS."""
    slot = base[EXT_DEFAULTS_OFF:EXT_DEFAULTS_END]
    assert slot[:16] == EXT_DEFAULTS_GUID.bytes_le and slot[17:20] == b"\xaa\x02\x00"
    orig_sz = int.from_bytes(slot[20:23], "little")
    assert ((orig_sz + 7) & ~7) == (EXT_DEFAULTS_END - EXT_DEFAULTS_OFF)
    assert slot[24 + 4:24 + 20] == LZMA_SEC_GUID.bytes_le
    raw = bytearray(lzma_decompress(slot[48:orig_sz], "ext_defaults_orig"))
    assert len(raw) == 0x1ECF and raw[:4] == bytes.fromhex("cf1e0019")
    assert raw[4:4 + NVAR_STDDEFAULTS_SIZE] == base[NVAR_STDDEFAULTS_OFF:NVAR_STDDEFAULTS_OFF + NVAR_STDDEFAULTS_SIZE]
    assert raw[0x4AB] == 0x02 and raw[0xB9B] == 0xFF
    raw[0x4AB] = 0x01  # Setup[0x047F] = UEFI Only
    raw[0xB9B] = 0x00  # IntelSetup[0x0539] = x4x4
    assert raw[4:4 + NVAR_STDDEFAULTS_SIZE] == full[NVAR_STDDEFAULTS_OFF:NVAR_STDDEFAULTS_OFF + NVAR_STDDEFAULTS_SIZE]
    comp = lzma_compress(bytes(raw), "ext_defaults_new", dictionary_bits=12)
    sec = make_section(0x02, LZMA_SEC_GUID.bytes_le + struct.pack("<HH", 24, 1) + comp)
    new_sz = 24 + len(sec)
    assert ((new_sz + 7) & ~7) == (EXT_DEFAULTS_END - EXT_DEFAULTS_OFF), f"External defaults overflow: {new_sz}"
    hdr = make_ffs_header(EXT_DEFAULTS_GUID, 0x02, 0x00, new_sz)
    full[EXT_DEFAULTS_OFF:EXT_DEFAULTS_END] = (hdr + sec).ljust(EXT_DEFAULTS_END - EXT_DEFAULTS_OFF, b"\xff")
    # Round-trip verify external mirror matches primary StdDefaults byte-for-byte
    new_slot = bytes(full[EXT_DEFAULTS_OFF:EXT_DEFAULTS_END])
    chk_sz = int.from_bytes(new_slot[20:23], "little")
    chk_raw = lzma_decompress(new_slot[48:chk_sz], "ext_defaults_chk")
    assert chk_raw == bytes(raw) and chk_raw[4:4 + NVAR_STDDEFAULTS_SIZE] == bytes(full[NVAR_STDDEFAULTS_OFF:NVAR_STDDEFAULTS_OFF + NVAR_STDDEFAULTS_SIZE])


def unpack_dxe_lzma_ffs(img: bytes, ffs_off: int, exp_guid: UUID, tag: str):
    """Extract (ffs_size, depex_section, inner_pe_bytes, inner_tail_sections, guid_sec_attrs)."""
    hdr = img[ffs_off:ffs_off + 24]
    assert hdr[0:16] == exp_guid.bytes_le, f"GUID mismatch at {hex(ffs_off)}"
    ffs_sz = int.from_bytes(hdr[20:23], "little")
    assert hdr[18] == 0x07 and hdr[19] == 0x00, f"Unexpected FFS type/attr at {hex(ffs_off)}"
    sec0_sz = int.from_bytes(img[ffs_off + 24:ffs_off + 27], "little")
    assert img[ffs_off + 27] == 0x13, "Expected DXE_DEPEX section first"
    depex_sec = img[ffs_off + 24:ffs_off + 24 + sec0_sz]
    sec1_off = ffs_off + 24 + ((sec0_sz + 3) & ~3)
    sec1_sz = int.from_bytes(img[sec1_off:sec1_off + 3], "little")
    assert img[sec1_off + 3] == 0x02, "Expected GUID_DEFINED LZMA section second"
    assert img[sec1_off + 4:sec1_off + 20] == LZMA_SEC_GUID.bytes_le
    data_off, attrs = struct.unpack_from("<HH", img, sec1_off + 20)
    assert data_off == 0x18
    dec = lzma_decompress(img[sec1_off + data_off:sec1_off + sec1_sz], tag)
    # Inner section 0 must be PE32 (type 0x10)
    pe_sec_sz = int.from_bytes(dec[0:3], "little")
    assert dec[3] == 0x10, f"Expected PE32 inner section in {tag}"
    pe_bytes = dec[4:pe_sec_sz]
    tail_off = (pe_sec_sz + 3) & ~3
    tail_bytes = dec[tail_off:]
    return ffs_sz, depex_sec, pe_bytes, tail_bytes, attrs


def repack_dxe_lzma_ffs(guid: UUID, depex_sec: bytes, pe_bytes: bytes, tail_bytes: bytes, attrs: int, tag: str) -> bytes:
    inner = bytearray(make_section(0x10, pe_bytes))
    align4_pad(inner)
    inner.extend(tail_bytes)
    comp = lzma_compress(bytes(inner), tag)
    guid_sec_payload = LZMA_SEC_GUID.bytes_le + struct.pack("<HH", 0x18, attrs) + comp
    guid_sec = make_section(0x02, guid_sec_payload)
    body = bytearray(depex_sec)
    align4_pad(body)
    body.extend(guid_sec)
    return make_ffs_header(guid, 0x07, 0x00, 24 + len(body)) + bytes(body)


def walk_ifr_verify(pe_bytes: bytes, pkg_off: int, pkg_len: int, label: str):
    pos = pkg_off + 4
    end = pkg_off + pkg_len
    depth = 0
    count = 0
    while pos < end:
        op = pe_bytes[pos]
        hdr2 = pe_bytes[pos + 1]
        length = hdr2 & 0x7F
        scope = (hdr2 >> 7) & 1
        assert length >= 2 and pos + length <= end, f"Broken IFR in {label} at {hex(pos)}"
        if op == 0x29:
            depth -= 1
            assert depth >= 0, f"Negative IFR scope depth in {label} at {hex(pos)}"
        elif scope:
            depth += 1
        pos += length
        count += 1
    assert pos == end and depth == 0, f"Unbalanced IFR in {label}: pos={hex(pos)} end={hex(end)} depth={depth}"
    return count


def patch_platform_cpu_policy(pe_bytes: bytes) -> bytes:
    """Patch RDIMM check (0x081D..0x08A8) so Auto(0)->Disabled(1) while explicit Enabled(2) is preserved."""
    out = bytearray(pe_bytes)

    # Verify exact original bytes before patching
    orig_guid_bytes = bytes.fromhex(
        "c644243886c6442439f7c644243a3ec644243beec644243cd2c644243d5ac644243e7fc644243f47"
    )
    assert out[0x081B:0x0843] == orig_guid_bytes, "PlatformCpuPolicy GUID store bytes mismatch"
    orig_mid = bytes(out[0x0843:0x089B])
    assert orig_mid[0x0854 - 0x0843:0x0856 - 0x0843] == bytes.fromhex("7553")  # jne 0x08A9
    assert orig_mid[0x086A - 0x0843:0x086C - 0x0843] == bytes.fromhex("753d")  # jne 0x08A9
    assert orig_mid[0x0899 - 0x0843:0x089B - 0x0843] == bytes.fromhex("740e")  # je  0x08A9
    orig_force = bytes.fromhex("c686ab00000001c686ac00000001")
    assert out[0x089B:0x08A9] == orig_force, "PlatformCpuPolicy RDIMM overwrite bytes mismatch"

    # Verify ZERO RIP-relative instructions in the 88-byte relocated block 0x0843..0x089A
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.detail = True
    for ins in md.disasm(orig_mid, 0x0843):
        for op in ins.operands:
            if op.type == capstone.x86.X86_OP_MEM and op.mem.base == capstone.x86.X86_REG_RIP:
                raise AssertionError(f"Unexpected RIP-rel instruction at {hex(ins.address)}: {ins.mnemonic} {ins.op_str}")

    # Build exact 142-byte replacement for 0x081B..0x08A8
    # 1. Compact 2x mov dword ptr [rsp+0x38/0x3C] (16 bytes, replaces 40 bytes)
    new_guid = bytes.fromhex("c744243886f73eeec744243cd25a7f47")
    # 2. Relocated middle block shifted down by 24 bytes (0x18), updating the 3 rel8 jumps to 0x08A9
    new_mid = bytearray(orig_mid)
    new_mid[0x0854 - 0x0843:0x0856 - 0x0843] = bytes([0x75, 0x53 + 0x18])  # 0x083C: jne 0x08A9 (+0x6B)
    new_mid[0x086A - 0x0843:0x086C - 0x0843] = bytes([0x75, 0x3D + 0x18])  # 0x0852: jne 0x08A9 (+0x55)
    new_mid[0x0899 - 0x0843:0x089B - 0x0843] = bytes([0x74, 0x0E + 0x18])  # 0x0881: je  0x08A9 (+0x26)
    # 3. Exact copy of Gigabyte's own XMP Auto-only logic (0x07AE..0x07CD, 32 bytes)
    auto_only = bytes(out[0x07AE:0x07CE])
    assert auto_only == bytes.fromhex(
        "4438a6ab0000007507c686ab000000014438a6ac0000007507c686ac00000001"
    )
    # 4. 6x NOP padding to land cleanly at 0x08A9
    replacement = new_guid + bytes(new_mid) + auto_only + (b"\x90" * 6)
    assert len(replacement) == (0x08A9 - 0x081B)
    out[0x081B:0x08A9] = replacement

    # Capstone-verify every single instruction in 0x0813..0x08AF lands cleanly on 0x08A9!
    insns = list(md.disasm(bytes(out[0x0813:0x08B0]), 0x0813))
    addrs = {i.address for i in insns}
    assert 0x08A9 in addrs, "Disassembly did not re-sync at 0x08A9!"
    for i in insns:
        if i.address in (0x083C, 0x0852, 0x0881):
            assert i.operands[0].imm == 0x08A9, f"Bad jump target at {hex(i.address)}: {i.op_str}"
        if i.address == 0x088A:
            assert i.operands[0].imm == 0x0893
        if i.address == 0x089A:
            assert i.operands[0].imm == 0x08A3

    return update_pe_checksum(bytes(out))


def patch_setup_ifr(pe_bytes: bytes) -> bytes:
    """Unhide M.I.T. Host/PCIe Clock (0x0E), Gear Ratio (0x0F), Spread Spectrum (0x10) + default Storage Boot to UEFI Only."""
    out = bytearray(pe_bytes)
    orig_cnt = walk_ifr_verify(pe_bytes, 0x146F4, 0xC21D, "Setup-orig")

    # 1. Patch EQ_ID_VAL(qid=0x0354 == 0x0000) -> EQ_ID_VAL(qid=0x0354 == 0xFFFF)
    for off in (0x014EC3, 0x014F13, 0x014F63):
        assert out[off:off + 6] == bytes.fromhex("120654030000"), f"Unexpected Setup IFR at {hex(off)}"
        out[off:off + 6] = bytes.fromhex("12065403ffff")

    # 2. Switch both Storage Boot Option Control questions (Setup[0x047F]) standard default Legacy Only (0x02) -> UEFI Only (0x01)
    for pos, qid in SETUP_STORAGE_IFR_SITES:
        orig_seq = (
            struct.pack("<BB5H", 0x05, 0x91, 0x0933, 0x0934, qid, 1, 0x047F)
            + bytes.fromhex("1010000200 5b0600000002")
            + bytes.fromhex("09073709000000 09073809000001 09073909000002 2902")
        )
        assert out[pos:pos + len(orig_seq)] == orig_seq, f"Unexpected Storage Boot IFR at {hex(pos)}"
        out[pos + 0x11 + 5] = 0x01  # UEFI Only

    new_cnt = walk_ifr_verify(bytes(out), 0x146F4, 0xC21D, "Setup-patched")
    assert new_cnt == orig_cnt
    return update_pe_checksum(bytes(out))


def patch_platform_ifr(pe_bytes: bytes) -> bytes:
    """Unhide Form 0x0385 (CPU HWPM / Auto Cstate) AND set Q 0x0219 IOU2 (PCIE_3) default to x4x4 (0x00)."""
    out = bytearray(pe_bytes)
    orig_cnt = walk_ifr_verify(pe_bytes, 0x16834, 0x3185A, "Platform-orig")

    # 1. Patch NOT(EQ_ID_VAL(0x136D == 2)) -> TO_BOOLEAN(EQ_ID_VAL(0x136D == 0xFFFF)) == FALSE
    # UEFI 2.10 Spec: EFI_IFR_NOT_OP = 0x17, EFI_IFR_TO_BOOLEAN_OP = 0x4A
    for off in (0x03AB80, 0x03AC34):
        assert out[off:off + 10] == bytes.fromhex("12866d13020017022902"), f"Unexpected Platform IFR at {hex(off)}"
        out[off:off + 10] = bytes.fromhex("12866d13ffff4a022902")

    # 2. Switch Q 0x0219 IOU2 (PCIE_3, IntelSetup[0x0539]) Default|MfgDefault from Auto(0xFF) -> x4x4(0x00)
    iou2_orig = bytes.fromhex(
        "0591ca04d604190201003905101000ff00"
        "0907db04000000"
        "09075c0a000001"
        "090777033000ff"
        "2902"
    )
    iou2_new = bytes.fromhex(
        "0591ca04d604190201003905101000ff00"
        "0907db04300000"
        "09075c0a000001"
        "090777030000ff"
        "2902"
    )
    assert out[0x1BC5F:0x1BC5F + len(iou2_orig)] == iou2_orig, "Platform IFR Q 0x0219 (IOU2) bytes mismatch"
    out[0x1BC5F:0x1BC5F + len(iou2_new)] = iou2_new

    new_cnt = walk_ifr_verify(bytes(out), 0x16834, 0x3185A, "Platform-patched")
    assert new_cnt == orig_cnt
    return update_pe_checksum(bytes(out))


def build_f23f_peim_ffs() -> bytes:
    assert PEIM_EFI.is_file(), f"Missing {PEIM_EFI}"
    rebased = OUT_DIR / "V4PeiProbe-f23f-rebased.efi"
    shutil.copyfile(PEIM_EFI, rebased)
    r = subprocess.run(
        [str(GENFW), "--rebase", hex(NEW_PE32_REBASE_VA), "-o", str(rebased), str(rebased)],
        capture_output=True, text=True,
    )
    assert r.returncode == 0, f"GenFw rebase failed:\n{r.stdout}\n{r.stderr}"
    pe_bytes = rebased.read_bytes()
    pe_off = struct.unpack_from("<I", pe_bytes, 0x3C)[0]
    assert struct.unpack_from("<H", pe_bytes, pe_off + 4)[0] == 0x014C
    assert struct.unpack_from("<I", pe_bytes, pe_off + 52)[0] == NEW_PE32_REBASE_VA

    body = bytearray()
    body.extend(make_section(0x1B, STOCK_PCD_DEPEX))
    align4_pad(body)
    assert 24 + len(body) == NEW_PE32_SEC_OFF - NEW_PEIM_OFF
    body.extend(make_section(0x10, pe_bytes))
    align4_pad(body)
    body.extend(make_section(0x15, "V4PeiProbe\0".encode("utf-16le")))
    align4_pad(body)
    body.extend(make_section(0x14, struct.pack("<H", 0) + "1.0\0".encode("utf-16le")))
    ffs = make_ffs_header(V4PEIPROBE_GUID, 0x06, 0x00, 24 + len(body)) + bytes(body)
    (OUT_DIR / "V4PeiProbe-f23f.ffs").write_bytes(ffs)
    return ffs


def patch_peicore_max_peims(out: bytearray, base: bytes):
    """Bump PeiCore PcdPeiCoreMaxPeimPerFv from 0x40 (64) -> 0x50 (80) in-place across all 15 audited sites.

    Stock F23f FV_BB has 69 PEIMs (#1..#64 WdtPei..SoftStrapsPeim, #65..#68 recovery-only, #69 CapsuleX64 FALSE).
    V4PeiProbe at 0xD43EB0 is PEIM #70; bumping 0x40->0x50 (+1 KiB CAR out of 256+ KiB) lets PeiCore discover
    and dispatch V4PeiProbe at APRIORI #12 without shifting any FFS files or waking any non-recovery stock PEIMs.
    """
    assert base[PEICORE_FFS_OFF:PEICORE_FFS_OFF + 16] == PEICORE_GUID.bytes_le
    assert base[PEICORE_FFS_OFF + 17:PEICORE_FFS_OFF + 20] == bytes([0xAA, 0x04, 0x00])
    assert base[PEICORE_PE_OFF:PEICORE_PE_OFF + 2] == b"MZ"
    fsz = int.from_bytes(base[PEICORE_FFS_OFF + 20:PEICORE_FFS_OFF + 23], "little")
    pe_sec_sz = int.from_bytes(base[PEICORE_PE_OFF - 4:PEICORE_PE_OFF - 1], "little")
    assert base[PEICORE_PE_OFF - 1] == 0x10 and (PEICORE_PE_OFF - 4 + pe_sec_sz) <= (PEICORE_FFS_OFF + fsz)

    # Collect PE relocation target offsets so we prove zero patched bytes overlap any relocation fixup
    pe = pefile.PE(data=base[PEICORE_PE_OFF:PEICORE_PE_OFF + pe_sec_sz - 4], fast_load=False)
    reloc_vas = set()
    if hasattr(pe, "DIRECTORY_ENTRY_BASERELOC"):
        for blk in pe.DIRECTORY_ENTRY_BASERELOC:
            for ent in blk.entries:
                if ent.type != 0:
                    for b in range(4):
                        reloc_vas.add(PEICORE_PE_VA + ent.rva + b)
    pe.close()

    # Exact 15 audited in-place sites: (VA, orig_hex, new_hex, expected_mnemonic, expected_op_substring)
    sites = [
        (0xFFC022AF, "be00020000",     "be80020000",     "mov",  "0x280"),
        (0xFFC022DD, "c7042400080000", "c70424000a0000", "mov",  "0xa00"),
        (0xFFC022F4, "be00010000",     "be40010000",     "mov",  "0x140"),
        (0xFFC02302, "83c240",         "83c250",         "add",  "0x50"),
        (0xFFC0233C, "c7042400040000", "c7042400050000", "mov",  "0x500"),
        (0xFFC0234F, "c7042404010000", "c7042444010000", "mov",  "0x144"),
        (0xFFC04424, "6800010000",     "6840010000",     "push", "0x140"),
        (0xFFC04456, "83fb40",         "83fb50",         "cmp",  "0x50"),
        (0xFFC04468, "83fb40",         "83fb50",         "cmp",  "0x50"),
        (0xFFC045F3, "6800010000",     "6840010000",     "push", "0x140"),
        (0xFFC0461B, "6800010000",     "6840010000",     "push", "0x140"),
        (0xFFC046F7, "83ff40",         "83ff50",         "cmp",  "0x50"),
        (0xFFC04770, "83f840",         "83f850",         "cmp",  "0x50"),
        (0xFFC04C56, "837d6c40",       "837d6c50",       "cmp",  "0x50"),
        (0xFFC04C66, "6800010000",     "6840010000",     "push", "0x140"),
    ]
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    for va, orig_h, new_h, exp_mn, exp_op in sites:
        orig_b = bytes.fromhex(orig_h)
        new_b = bytes.fromhex(new_h)
        assert len(orig_b) == len(new_b)
        img_off = va - BASE_4G
        for b in range(len(orig_b)):
            assert (va + b) not in reloc_vas, f"PeiCore patch overlaps relocation at {hex(va + b)}"
        assert out[img_off:img_off + len(orig_b)] == orig_b, f"PeiCore mismatch at {hex(va)}"
        out[img_off:img_off + len(new_b)] = new_b
        ins = next(md.disasm(bytes(out[img_off:img_off + len(new_b)]), va))
        assert ins.size == len(new_b) and ins.mnemonic == exp_mn and exp_op in ins.op_str, (
            f"Capstone verify failed at {hex(va)}: {ins.mnemonic} {ins.op_str}"
        )


def splice_peiprobe_fvbb(out: bytearray, base: bytes, peim_ffs: bytes):
    patch_peicore_max_peims(out, base)
    assert base[OLD_APRIORI_OFF:OLD_APRIORI_OFF + 16] == APRIORI_GUID.bytes_le
    assert int.from_bytes(base[OLD_APRIORI_OFF + 20:OLD_APRIORI_OFF + 23], "little") == OLD_APRIORI_SIZE
    assert base[OLD_PAD82_OFF:OLD_PAD82_OFF + 16] == PAD_GUID.bytes_le
    assert int.from_bytes(base[OLD_PAD82_OFF + 20:OLD_PAD82_OFF + 23], "little") == OLD_PAD82_SIZE
    assert base[OLD_PAD82_OFF + 24:STARTUP_AP_OFF] == b"\xff" * (STARTUP_AP_OFF - (OLD_PAD82_OFF + 24))

    stock_guids = base[OLD_APRIORI_OFF + 28:OLD_APRIORI_OFF + OLD_APRIORI_SIZE]
    assert len(stock_guids) == 11 * 16

    old_slot_pad = make_ffs_header(PAD_GUID, 0xF0, 0x00, OLD_APRIORI_SIZE) + (b"\xff" * (OLD_APRIORI_SIZE - 24))
    new_ap_sec = make_section(0x19, stock_guids + V4PEIPROBE_GUID.bytes_le)
    new_ap_ffs = make_ffs_header(APRIORI_GUID, 0x02, 0x00, 24 + len(new_ap_sec)) + new_ap_sec
    assert len(new_ap_ffs) == 0xDC
    assert ((NEW_APRIORI_OFF + len(new_ap_ffs) + 7) & ~7) == NEW_PEIM_OFF

    new_pad_off = (NEW_PEIM_OFF + len(peim_ffs) + 7) & ~7
    new_pad_size = VTF_OFF - new_pad_off
    assert new_pad_off + 24 < STARTUP_AP_OFF - 0x10000
    new_pad_hdr = make_ffs_header(PAD_GUID, 0xF0, 0x00, new_pad_size)

    out[OLD_APRIORI_OFF:OLD_APRIORI_OFF + OLD_APRIORI_SIZE] = old_slot_pad
    out[NEW_APRIORI_OFF:NEW_APRIORI_OFF + len(new_ap_ffs)] = new_ap_ffs
    out[NEW_PEIM_OFF:NEW_PEIM_OFF + len(peim_ffs)] = peim_ffs
    out[new_pad_off:new_pad_off + 24] = new_pad_hdr
    return new_pad_off + 24


def remove_406f1_fit_pei(out: bytearray, base: bytes) -> bytes:
    """Remove 0x406F1 rev 0x0B000041 from FIT & PEI FFS, compact 0x406F0, return extracted 0x8C00B payload."""
    assert base[FIT_OFF:FIT_OFF + 8] == b"_FIT_   "
    assert int.from_bytes(base[FIT_OFF + 8:FIT_OFF + 11], "little") == FIT_ENTRIES
    assert int.from_bytes(base[UCODE_FFS_OFF + 20:UCODE_FFS_OFF + 23], "little") == UCODE_FFS_SIZE
    assert (base[UCODE_FFS_OFF + 19] & 0x40) == 0
    assert base[OFF_MPDT:OFF_MPDT + 4] == b"MPDT"

    u0 = parse_ucode(base, OFF_306F2)
    u1 = parse_ucode(base, OFF_306F1)
    u2 = parse_ucode(base, OFF_406F1)
    u3 = parse_ucode(base, OFF_406F0)
    assert (u0["psid"], u0["rev"], u0["tsz"]) == (0x306F2, 0x49, LEN_306F2)
    assert (u1["psid"], u1["rev"], u1["tsz"]) == (0x306F1, 0x14, LEN_306F1)
    assert (u2["psid"], u2["rev"], u2["tsz"]) == (0x406F1, 0x0B000041, LEN_406F1)
    assert (u3["psid"], u3["rev"], u3["tsz"]) == (0x406F0, 0x14, LEN_406F0)

    ucode_406f1 = base[OFF_406F1:OFF_406F1 + LEN_406F1]
    assert (zlib.crc32(ucode_406f1) & 0xFFFFFFFF) == 0xAF0F71BD

    # Shift 0x406F0 down over 0x406F1, 0xFF-fill tail to MPDT
    out[OFF_406F1:OFF_406F1 + LEN_406F0] = base[OFF_406F0:OFF_406F0 + LEN_406F0]
    out[OFF_406F1 + LEN_406F0:OFF_MPDT] = b"\xff" * LEN_406F1

    # Retire FIT slot 4 -> 16 x 0xFF (slot 3 0xFFD335C0 now points directly to shifted 0x406F0)
    slot4 = FIT_OFF + 4 * 16
    assert struct.unpack_from("<Q", base, slot4)[0] == BASE_4G + OFF_406F0
    out[slot4:slot4 + 16] = b"\xff" * 16

    # Set FIT C_V=1 and update checksum
    out[FIT_OFF + 14] = 0x80
    out[FIT_OFF + 15] = 0x00
    fit_sum = sum(out[FIT_OFF:FIT_OFF + FIT_ENTRIES * 16]) & 0xFF
    out[FIT_OFF + 15] = (256 - fit_sum) & 0xFF
    assert (sum(out[FIT_OFF:FIT_OFF + FIT_ENTRIES * 16]) & 0xFF) == 0
    return ucode_406f1


def build_ucode_dxe_ffs(ucode_406f1: bytes) -> bytes:
    sec_raw = make_section(0x19, ucode_406f1)  # EFI_SECTION_RAW
    body = bytearray(sec_raw)
    align4_pad(body)
    body.extend(make_section(0x15, "Ud4pUcode406F1\0".encode("utf-16le")))
    return make_ffs_header(UD4P_UCODE_GUID, 0x02, 0x00, 24 + len(body)) + bytes(body)


def build_ud4pmod_dxe_ffs() -> bytes:
    assert DXE_EFI.is_file(), f"Missing {DXE_EFI}; run compile.py first."
    pe_bytes = DXE_EFI.read_bytes()
    tail = bytearray()
    tail.extend(make_section(0x15, "UD4PModDxe\0".encode("utf-16le")))
    align4_pad(tail)
    tail.extend(make_section(0x14, struct.pack("<H", 0) + "1.0\0".encode("utf-16le")))
    depex_sec = make_section(0x13, UD4P_DXE_DEPEX)
    return repack_dxe_lzma_ffs(UD4P_DXE_GUID, depex_sec, pe_bytes, bytes(tail), 0x0001, "UD4PModDxe")


def verify_with_uefiextract(img_path: Path, base_stderr: str, expect_full: bool):
    rep = OUT_DIR / f"{img_path.name}.report.txt"
    dmp = OUT_DIR / f"{img_path.name}.dump"
    if rep.exists():
        rep.unlink()
    if dmp.exists():
        shutil.rmtree(dmp)
    r_rep = subprocess.run([str(UEFIEXTRACT), str(img_path), "report"], capture_output=True, text=True)
    assert r_rep.returncode == 0, f"UEFIExtract report failed on {img_path}:\n{r_rep.stderr}"
    assert r_rep.stderr == base_stderr, (
        f"UEFIExtract warnings differed for {img_path.name}!\nBase:\n{base_stderr}\nOut:\n{r_rep.stderr}"
    )
    txt = rep.read_text(encoding="utf-8", errors="replace")
    assert "V4PeiProbe" in txt and "9C4D82F0-5E71-4A13-B609-2E8C4F1A7D35" in txt
    assert "00FFD000" in txt and "00000BB8" in txt

    ucode_lines = [l for l in txt.splitlines() if "Intel microcode" in l]
    if expect_full:
        fvbb_ucodes = [l for l in ucode_lines if any(a in l for a in ("00D215C0", "00D2ADC0", "00D335C0"))]
        dxe_ucodes = [l for l in ucode_lines if "AF0F71BD" in l and "00008C00" in l]
        assert len(ucode_lines) == 4 and len(fvbb_ucodes) == 3 and len(dxe_ucodes) == 1, (
            f"Unexpected microcode distribution in FullLab: total={len(ucode_lines)} fvbb={len(fvbb_ucodes)} dxe={len(dxe_ucodes)}"
        )
        assert "UD4PModDxe" in txt and "6D4F23F0-994D-4B10-A1C2-202612260001" in txt
        assert "Ud4pUcode406F1" in txt and "5A4F6F10-F23F-4B41-9A01-202612260041" in txt
        assert "ReBarDxe" in txt and "NvStrapsReBar" in txt

        # Full extraction verification: re-extract patched modules & verify 0x406F1 exists ONLY in Ud4pUcode406F1!
        r_dmp = subprocess.run([str(UEFIEXTRACT), str(img_path), "all"], capture_output=True, text=True)
        assert r_dmp.returncode == 0, f"UEFIExtract all failed: {r_dmp.stderr}"
        allowed_ancestors = {
            "body.bin",
            r"3 BIOS region\body.bin",
            r"3 BIOS region\2 5C60F367-A505-419A-859E-2A4FF6CA6FE5\body.bin",
        }
        hits_406f1 = []
        for f in glob.glob(str(dmp / "**" / "*body.bin"), recursive=True):
            if scan_406f1_headers(Path(f).read_bytes()):
                rel = str(Path(f).relative_to(dmp))
                if rel not in allowed_ancestors:
                    hits_406f1.append(rel)
        assert hits_406f1 and all("Ud4pUcode406F1" in h for h in hits_406f1), (
            f"Unexpected 0x406F1 locations in FullLab dump: {hits_406f1}"
        )
        # Verify re-extracted Setup & Platform IFRs and PlatformCpuPolicy PE checksums!
        for name, guid, ifr_args in [
            ("Setup", "899407D7-99FE-43D8-9A21-79EC328CAC21", (0x146F4, 0xC21D)),
            ("Platform", "ABBCE13D-E25A-4D9F-A1F9-2F7710786892", (0x16834, 0x3185A)),
            ("PlatformCpuPolicy", "76A7B4FC-C8D5-462D-A4D2-6E88338A772A", None),
        ]:
            ex_dir = OUT_DIR / f"_verify_{name}"
            if ex_dir.exists():
                shutil.rmtree(ex_dir)
            subprocess.run([str(UEFIEXTRACT), str(img_path), guid, "-o", str(ex_dir), "-m", "body"],
                           capture_output=True, check=True)
            pe_data = (ex_dir / "body_1.bin").read_bytes()
            pe = pefile.PE(data=pe_data, fast_load=True)
            assert pe.verify_checksum(), f"Re-extracted {name} PE checksum invalid!"
            pe.close()
            if ifr_args:
                walk_ifr_verify(pe_data, ifr_args[0], ifr_args[1], f"reextracted-{name}")
            shutil.rmtree(ex_dir)
        shutil.rmtree(dmp)
    else:
        assert len(ucode_lines) == 4, f"Expected 4 microcodes in Control image, got {len(ucode_lines)}"


def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    base = BASE_F23F.read_bytes()
    assert len(base) == IMG_SIZE
    assert sha256(base) == BASE_F23F_SHA256, f"Base F23f SHA-256 mismatch: {sha256(base)}"
    assert base[0x10:0x14] == bytes.fromhex("5aa5f00f")
    assert base[DXE_FREE_START:DXE_FV_END] == b"\xff" * (DXE_FV_END - DXE_FREE_START)

    # Capture base UEFIExtract stderr for exact 0-new-warnings comparison
    tmp_base = OUT_DIR / "_tmp_base_f23f.bin"
    shutil.copyfile(BASE_F23F, tmp_base)
    r_base = subprocess.run([str(UEFIEXTRACT), str(tmp_base), "report"], capture_output=True, text=True)
    assert r_base.returncode == 0
    base_stderr = r_base.stderr
    tmp_base.unlink(missing_ok=True)
    (OUT_DIR / "_tmp_base_f23f.bin.report.txt").unlink(missing_ok=True)

    peim_ffs = build_f23f_peim_ffs()

    # =========================================================================
    # IMAGE 1: X99UD4P-F23f-PeiProbe.bin (Control Image)
    # =========================================================================
    ctrl = bytearray(base)
    peim_end = splice_peiprobe_fvbb(ctrl, base, peim_ffs)
    ctrl_bytes = bytes(ctrl)
    assert ctrl_bytes[:OLD_APRIORI_OFF] == base[:OLD_APRIORI_OFF]
    assert ctrl_bytes[STARTUP_AP_OFF:] == base[STARTUP_AP_OFF:]
    ctrl_path = OUT_DIR / "X99UD4P-F23f-PeiProbe.bin"
    ctrl_path.write_bytes(ctrl_bytes)
    verify_with_uefiextract(ctrl_path, base_stderr, expect_full=False)

    # =========================================================================
    # IMAGE 2: X99UD4P-F23f-FullLab.bin (Full-Boat 5-Pillar Image)
    # =========================================================================
    full = bytearray(base)

    # Pillar 1: Relocate 0x406F1 rev 0x0B000041 out of FIT/PEI
    ucode_406f1 = remove_406f1_fit_pei(full, base)

    # Pillar 2: Splice V4PeiProbe XIP PEIM into FV_BB APRIORI #12
    splice_peiprobe_fvbb(full, base, peim_ffs)

    # Pillar 3: Patch PlatformCpuPolicy (RDIMM check preserves explicit Enabled)
    cp_sz, cp_depex, cp_pe, cp_tail, cp_attrs = unpack_dxe_lzma_ffs(base, CPUPOLICY_FFS_OFF, CPUPOLICY_GUID, "CpuPolicy")
    cp_pe_new = patch_platform_cpu_policy(cp_pe)
    cp_ffs_new = repack_dxe_lzma_ffs(CPUPOLICY_GUID, cp_depex, cp_pe_new, cp_tail, cp_attrs, "CpuPolicy_new")

    # Pillar 4: Patch Setup IFR & Platform IFR
    st_sz, st_depex, st_pe, st_tail, st_attrs = unpack_dxe_lzma_ffs(base, SETUP_FFS_OFF, SETUP_GUID, "Setup")
    st_pe_new = patch_setup_ifr(st_pe)
    st_ffs_new = repack_dxe_lzma_ffs(SETUP_GUID, st_depex, st_pe_new, st_tail, st_attrs, "Setup_new")

    pl_sz, pl_depex, pl_pe, pl_tail, pl_attrs = unpack_dxe_lzma_ffs(base, PLATFORM_FFS_OFF, PLATFORM_GUID, "Platform")
    pl_pe_new = patch_platform_ifr(pl_pe)
    pl_ffs_new = repack_dxe_lzma_ffs(PLATFORM_GUID, pl_depex, pl_pe_new, pl_tail, pl_attrs, "Platform_new")

    # Pillar 5: Build dedicated DXE 0x406F1 RAW FFS + UD4PModDxe FFS
    ucode_ffs = build_ucode_dxe_ffs(ucode_406f1)
    dxe_ffs = build_ud4pmod_dxe_ffs()

    # Replace old DXE FFS slots in-place with valid PAD files (ZERO shifted existing DXE files!)
    for off, sz in [(SETUP_FFS_OFF, st_sz), (CPUPOLICY_FFS_OFF, cp_sz), (PLATFORM_FFS_OFF, pl_sz)]:
        pad_file = make_ffs_header(PAD_GUID, 0xF0, 0x00, sz) + (b"\xff" * (sz - 24))
        assert len(pad_file) == sz
        full[off:off + sz] = pad_file

    # Append updated + new DXE FFS files sequentially into 3.81 MiB DXE free tail (8-byte aligned)
    cursor = DXE_FREE_START
    placed = {}
    for label, blob in [
        ("Setup (IFR patched)", st_ffs_new),
        ("PlatformCpuPolicy (RDIMM C-state fix)", cp_ffs_new),
        ("Platform (Form 0x385 IFR patched)", pl_ffs_new),
        ("Ud4pUcode406F1 (0x0B000041 RAW)", ucode_ffs),
        ("UD4PModDxe (Lab Menu + Toggle)", dxe_ffs),
    ]:
        cursor = (cursor + 7) & ~7
        assert cursor + len(blob) < DXE_FV_END - 0x10000, f"DXE FV overflow placing {label}"
        full[cursor:cursor + len(blob)] = blob
        placed[label] = (cursor, len(blob))
        cursor += len(blob)

    # Pillar 6: Bake Dual U.2 cold-start defaults into BOTH StdDefaults records (primary + external mirror):
    #   - Setup[0x047F] (Storage Boot Option Control @ 0x200507): 0x02 (Legacy Only) -> 0x01 (UEFI Only)
    #   - IntelSetup[0x0539] (IOU2 / PCIE_3 @ 0x200BF7):          0xFF (Auto)        -> 0x00 (x4x4)
    assert base[NVAR_INTELSETUP_OFF:NVAR_INTELSETUP_OFF + 4] == b"NVAR"
    assert base[NVAR_INTELSETUP_OFF + 9] == 0x83  # VALID|ASCII_NAME|RUNTIME (no ext header/checksum)
    assert base[NVAR_INTELSETUP_OFF + 11:NVAR_INTELSETUP_DATA_OFF] == b"IntelSetup\x00"
    assert base[SETUP_STORAGE_BOOT_OFF] == 0x02, f"Unexpected StdDefaults Storage byte: {hex(base[SETUP_STORAGE_BOOT_OFF])}"
    assert base[INTELSETUP_IOU2_PCIE3_OFF] == 0xFF, f"Unexpected StdDefaults IOU2 byte: {hex(base[INTELSETUP_IOU2_PCIE3_OFF])}"
    full[SETUP_STORAGE_BOOT_OFF] = 0x01
    full[INTELSETUP_IOU2_PCIE3_OFF] = 0x00
    sync_external_defaults(full, base)

    full_bytes = bytes(full)

    # Verify critical untouched regions: Descriptor/GbE/ME/NVRAM except the two audited StdDefaults bytes
    exp_prefix = bytearray(base[:DXE_FV_OFF])
    exp_prefix[SETUP_STORAGE_BOOT_OFF] = 0x01
    exp_prefix[INTELSETUP_IOU2_PCIE3_OFF] = 0x00
    assert full_bytes[:DXE_FV_OFF] == bytes(exp_prefix), "Pre-DXE region modified outside 0x200507 & 0x200BF7!"
    assert full_bytes[STARTUP_AP_OFF:] == base[STARTUP_AP_OFF:], "Startup AP / VTF unexpectedly modified!"
    assert full_bytes[OFF_MPDT:OFF_MPDT + 16] == base[OFF_MPDT:OFF_MPDT + 16], "MPDT unexpectedly modified!"

    # Verify raw 0x406F1 microcode header occurs ONLY at Ud4pUcode406F1 in DXE FV
    raw_hits = scan_406f1_headers(full_bytes)
    u_off, u_len = placed["Ud4pUcode406F1 (0x0B000041 RAW)"]
    assert len(raw_hits) == 1 and u_off < raw_hits[0][0] < u_off + u_len, f"Bad 0x406F1 scan: {raw_hits}"

    full_path = OUT_DIR / "X99UD4P-F23f-FullLab.bin"
    full_path.write_bytes(full_bytes)
    verify_with_uefiextract(full_path, base_stderr, expect_full=True)

    lines = [
        "=== GA-X99-UD4P F23f Control & FullLab Verification Summary ===",
        f"Base image : {BASE_F23F.name} (SHA-256: {BASE_F23F_SHA256})",
        f"Control    : {ctrl_path.name} (SHA-256: {sha256(ctrl_bytes)})",
        f"FullLab    : {full_path.name} (SHA-256: {sha256(full_bytes)})",
        f"V4PeiProbe : FFS @ {hex(NEW_PEIM_OFF)} ({hex(len(peim_ffs))} B), XIP PE32 @ {hex(NEW_PE32_REBASE_VA)}",
        f"FIT header : C_V=1 (0x{full_bytes[FIT_OFF+14]:02X}), cksum=0x{full_bytes[FIT_OFF+15]:02X}, sum=0x00, 3 microcodes (306F2/306F1/406F0)",
        "DXE Free-Tail Placements (all existing DXE modules unshifted):",
    ]
    for label, (off, sz) in placed.items():
        lines.append(f"  - {label:42s} @ 0x{off:06X} ({sz} bytes)")
    lines.append(f"DXE free space remaining: {(DXE_FV_END - ((cursor + 7) & ~7)) / 1024:.1f} KiB")
    lines.append(f"PeiCore    : PcdPeiCoreMaxPeimPerFv bumped 0x40 (64) -> 0x50 (80) across 15 audited in-place sites (enables V4PeiProbe PEIM #70)")
    lines.append(f"StdDefaults Setup[0x047F] (Storage Boot @ 0x{SETUP_STORAGE_BOOT_OFF:06X}) & Q01DE/Q0254: 0x02 -> 0x01 (UEFI Only)")
    lines.append(f"StdDefaults IntelSetup[0x0539] (PCIE_3/IOU2 @ 0x{INTELSETUP_IOU2_PCIE3_OFF:06X}) & Q0219: 0xFF -> 0x00 (x4x4)")
    lines.append(f"External StdDefaults @ 0x{EXT_DEFAULTS_OFF:06X} synced byte-for-byte with primary StdDefaults")
    lines.append(f"Untouched Descriptor/ME/NVRAM (except 0x200507 & 0x200BF7) & Startup AP/VTF (0xFFD000..0xFFFFFF): VERIFIED")
    lines.append(f"UEFIExtract NE A76: 0 new warnings on both Control and FullLab images; 0x406F1 isolated strictly in 5A4F6F10")
    summary = "\n".join(lines) + "\n"
    (OUT_DIR / "verification-summary.txt").write_text(summary, encoding="utf-8")
    print(summary)


if __name__ == "__main__":
    main()
