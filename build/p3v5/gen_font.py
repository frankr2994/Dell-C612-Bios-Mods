"""Generate compact 8x16 bitmap font header (Font8x16.h) from EDK2 LaffStd.c (BSD-2-Clause-Patent)."""
import re
from pathlib import Path

here = Path(__file__).resolve().parent
laff = here.parents[1] / "toolchain/edk2/MdeModulePkg/Universal/Console/GraphicsConsoleDxe/LaffStd.c"
out = here / "GuiPkg/Font8x16.h"
out.parent.mkdir(parents=True, exist_ok=True)

txt = laff.read_text(encoding="utf-8", errors="replace")
matches = re.findall(r"\{\s*(0x[0-9a-fA-F]+),\s*0x00,\s*\{([^}]+)\}", txt)

glyphs: dict[int, list[int]] = {}
for cp_s, bs in matches:
    cp = int(cp_s, 16)
    if 0x20 <= cp <= 0x7E:
        vals = [int(x.strip(), 16) for x in bs.split(",")]
        assert len(vals) == 19
        if cp == 0x60:
            # Backtick touches row 1; shift down 1 px so rows 2..17 are lossless.
            rows = vals[1:17]
        else:
            rows = vals[2:18]
        glyphs[cp] = rows

assert len(glyphs) == 95

# Extra crisp 8x16 UI glyphs (0x80..0x87):
# 0x80: degree symbol
# 0x81: right arrow ->
# 0x82: left arrow <-
# 0x83: up arrow
# 0x84: down arrow
# 0x85: checkmark
# 0x86: lock icon
# 0x87: bullet dot
EXTRA_GLYPHS = {
    0x80: [0x00, 0x00, 0x38, 0x44, 0x44, 0x38, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00],
    0x81: [0x00, 0x00, 0x00, 0x00, 0x08, 0x0C, 0xFE, 0xFF, 0xFE, 0x0C, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00],
    0x82: [0x00, 0x00, 0x00, 0x00, 0x10, 0x30, 0x7F, 0xFF, 0x7F, 0x30, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00],
    0x83: [0x00, 0x00, 0x00, 0x18, 0x3C, 0x7E, 0xFF, 0x18, 0x18, 0x18, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00],
    0x84: [0x00, 0x00, 0x00, 0x18, 0x18, 0x18, 0x18, 0xFF, 0x7E, 0x3C, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00],
    0x85: [0x00, 0x00, 0x00, 0x02, 0x06, 0x0C, 0x18, 0xB0, 0xE0, 0x60, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00],
    0x86: [0x00, 0x00, 0x3C, 0x66, 0x66, 0x66, 0xFF, 0xFF, 0xE7, 0xE7, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00],
    0x87: [0x00, 0x00, 0x00, 0x00, 0x00, 0x3C, 0x7E, 0x7E, 0x7E, 0x3C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00],
}

lines = [
    "/** @file",
    "  Pre-rasterized 8x16 monospace bitmap font (ASCII 0x20..0x7E + 8 UI glyphs).",
    "  ASCII glyphs derived from EDK2 MdeModulePkg GraphicsConsoleDxe LaffStd.c",
    "  (Copyright (c) 2006 - 2008, Intel Corporation, SPDX-License-Identifier: BSD-2-Clause-Patent).",
    "**/",
    "",
    "#ifndef T5810_FONT_8X16_H_",
    "#define T5810_FONT_8X16_H_",
    "",
    "#include <Uefi.h>",
    "",
    "#define T5810_FONT_W           8U",
    "#define T5810_FONT_H           16U",
    "#define T5810_FONT_FIRST_CHAR  0x20U",
    "#define T5810_FONT_LAST_ASCII  0x7EU",
    "#define T5810_FONT_GLYPH_COUNT (95U + 8U)",
    "",
    "STATIC CONST UINT8 gT5810Font8x16[T5810_FONT_GLYPH_COUNT][16] = {",
]

for cp in range(0x20, 0x7F):
    bs = ", ".join(f"0x{b:02X}" for b in glyphs[cp])
    ch = chr(cp).replace("\\", "\\\\")
    lines.append(f"  {{ {bs} }}, // 0x{cp:02X} '{ch}'")

for cp in range(0x80, 0x88):
    bs = ", ".join(f"0x{b:02X}" for b in EXTRA_GLYPHS[cp])
    lines.append(f"  {{ {bs} }}, // 0x{cp:02X} UI glyph")

lines.extend([
    "};",
    "",
    "#endif // T5810_FONT_8X16_H_",
    "",
])

out.write_text("\n".join(lines), encoding="utf-8", newline="\n")
print(f"Wrote {out} ({len(glyphs) + len(EXTRA_GLYPHS)} glyphs, {(len(glyphs)+len(EXTRA_GLYPHS))*16} bytes)")
