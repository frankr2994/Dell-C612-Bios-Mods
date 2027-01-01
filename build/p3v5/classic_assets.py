"""Pack local frame strips and glyph coverage for the 1024x768 GOP renderer."""
import hashlib
import os
import struct
from pathlib import Path

from PIL import ImageFont

here = Path(__file__).resolve().parent
target = here / "GuiPkg/ClassicAssets.h"
source = next((p / "261226204314.BMP" for p in here.parents
               if (p / "261226204314.BMP").exists()), None)
if source is None:
    raise SystemExit("Place the original 261226204314.BMP in the workspace root.")
data = source.read_bytes()
if hashlib.sha256(data).hexdigest() != "ccb1103675a21802039126307d6a895ff9dde9a720343a3fbe8fb7b1df9f770d":
    raise SystemExit("Unexpected classic frame source")
offset, _, width, height, planes, depth = struct.unpack_from("<IIiiHH", data, 10)
assert (width, abs(height), planes, depth) == (1024, 768, 1, 24)


def strip(x, y, w, h):
    for row in range(y, y+h):
        start = offset + 3 * ((767-row if height > 0 else row)*width+x)
        yield from data[start:start+w*3]


lines = ["// Generated locally. Do not redistribute the user's artwork or font data."]


def array(name, values):
    raw = bytes(values)
    lines.append(f"STATIC CONST UINT8 {name}[] = {{")
    for i in range(0, len(raw), 32):
        lines.append(",".join(map(str, raw[i:i+32])) + ",")
    lines.append("};")


# The original nameplate is excluded from the EFI. Its replacement is
# typeset by the renderer over a continuation of the dark header.
def header():
    for row in range(150):
        if row < 24:
            yield from strip(0, row, 424, 1)
            for _ in range(4):
                yield from strip(368, row, 44, 1)
            yield from strip(600, row, 424, 1)
        else:
            yield from strip(0, row, 1024, 1)


array("mHeader", header())
array("mLeftEdge", strip(0, 150, 64, 544))
array("mRightEdge", strip(936, 150, 88, 544))
array("mFooter", strip(0, 694, 1024, 74))
array("mWeave", strip(408, 480, 24, 24))
for size in [15, 28, 20]:
    face = "verdanab.ttf" if size == 20 else "verdana.ttf"
    font = ImageFont.truetype(str(Path(os.environ["WINDIR"]) / "Fonts" / face), size)
    glyphs = range(48, 59) if size == 28 else range(32, 127)
    bits, metrics = bytearray(), []
    for cp in glyphs:
        char = chr(cp)
        mask, (left, top) = font.getmask2(char, mode="L")
        w, h = mask.size
        metrics.append(f"  {{ {len(bits)}, {left}, {top}, {w}, {h}, {round(font.getlength(char))} }},")
        bits.extend(bytes(mask))
    array(f"mGlyphs{size}", bits)
    lines += [f"STATIC CONST CLASSIC_GLYPH mMetrics{size}[] = {{", *metrics, "};"]
content = "\n".join(lines) + "\n"
if not target.exists() or target.read_text() != content:
    target.write_text(content, newline="\n")
