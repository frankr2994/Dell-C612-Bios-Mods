"""Exercise verification failures against locally generated scratch mutations."""
from pathlib import Path
import sys
import tempfile
from uuid import UUID

from assemble import repack, unpack_dell
from spec import BASE, BOARDS, DELL_TAIL, FULL, WORK, check_stock, output_directory, parser, production, require, source
from verify import FIT, MICROCODES, audit_binary, audit_outputs, image_paths, read_ffs, u24


def rejected(label, expected, check):
    try:
        check()
    except ValueError as error:
        require(expected in str(error), f"{label}: rejected by an unintended check ({error})")
        print(f"PASS rejected {label} ({expected})")
    else:
        raise ValueError("Unexpected acceptance: " + label)


def flip(data, position):
    return data[:position] + bytes((data[position] ^ 1,)) + data[position+1:]


def regression(board, stock, payloads, output, scratch):
    bios_path, full_path = image_paths(board, output)
    bios = bios_path.read_bytes()
    candidate = (full_path if len(stock) == FULL else bios_path).read_bytes()
    audit_binary(board, stock, candidate, payloads)
    shift = len(stock)-FULL
    faults = [
        ("FIT C_V bit", FIT+14, "FIT preservation"),
        ("early microcode payload", MICROCODES[0][0]+0x100, "Early microcode preservation"),
        ("NVAR bank", BASE+0x1000, "NVAR banks preservation"),
        ("Dell DVAR", 0x890104, "Dell DVAR preservation"),
        ("ACM", 0xDE0100, "Startup ACM preservation"),
    ]
    if len(stock) == FULL:
        faults.extend((("ME", 0x15040, "ME preservation"),
                       ("descriptor master mask", 0x62, "Descriptor preservation")))
    for label, address, reason in faults:
        changed = flip(candidate, address+shift)
        rejected(label, reason, lambda: audit_binary(board, stock, changed, payloads))

    sections = unpack_dell(candidate, scratch)
    first = 16 + DELL_TAIL
    _, modinit = read_ffs(sections, first, payloads[0].guid, payloads[0].kind)
    _, nvme = read_ffs(sections, modinit, payloads[1].guid, payloads[1].kind)
    require(sections[first+27] == 0x10 and sections[modinit+27] == 0x13
            and sections[nvme+27] == 0x13, "Mutation fixture section order")

    for label, pos, expected in (
        ("GUI PE32 byte inside recompressed Dell FFS", first+28+0x100, "Injected PE32 mismatch"),
        ("ModInit DEPEX byte inside recompressed Dell FFS", modinit+29, "Injected DEPEX mismatch"),
        ("NVMe DEPEX byte inside recompressed Dell FFS", nvme+29, "Injected DEPEX mismatch"),
    ):
        changed = repack(board, stock, flip(sections, pos), scratch)
        rejected(label, expected, lambda: audit_binary(board, stock, changed, payloads))

    peer = "5810" if board.model == "7810" else "7810"
    rejected("wrong-board stock intake", "Stock A34 executable area",
             lambda: check_stock(BOARDS["t" + peer], stock))
    for position, payload in zip((first, modinit, nvme), payloads):
        changed = bytearray(sections)
        other_guid = UUID(peer + str(payload.guid)[4:])
        changed[position:position+16] = other_guid.bytes_le
        header = changed[position:position+24]
        header[16] = 0
        changed[position+16] = (-sum(header[:17])-sum(header[18:23])) & 0xFF
        require(u24(header, 20) > 24, "Valid wrong-board fixture size")
        mutated = repack(board, stock, changed, scratch)
        rejected("wrong-board " + payload.name + " GUID", "Unexpected FFS GUID",
                 lambda: audit_binary(board, stock, mutated, payloads))

    if len(stock) == FULL:
        out = scratch / "slice"
        out.mkdir()
        wrong_bios, good_full = image_paths(board, out)
        wrong_bios.write_bytes(flip(bios, 0x1000))
        good_full.write_bytes(candidate)
        rejected("mismatched 8 MiB slice", "Exact 8 MiB slice equality",
                 lambda: audit_outputs(board, stock, payloads, out, scratch / "slice-audit"))
    return len(faults) + 7 + (len(stock) == FULL)


def main():
    args = parser(__doc__).parse_args()
    board = BOARDS[args.board]
    stock = source(board, args.base_spi, args.base_bios8m)
    WORK.mkdir(exist_ok=True)
    require(WORK.resolve() == WORK, "Work directory must stay inside the package")
    with tempfile.TemporaryDirectory(dir=WORK) as tmp:
        count = regression(board, stock, production(board), output_directory(board, args, stock), Path(tmp))
    print(f"{board.name}: {count}/{count} negative regressions passed")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as exc:
        sys.exit(str(exc))
