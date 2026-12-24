#!/usr/bin/env python3
"""Regenerates assets/miyabi.fnt and include/ttos/glyphs.h.

Usage: build-assets.py FONT_DIRECTORY (with MiyabiSans-*.ttf). Needs Pillow.
"""
import struct
import sys
from PIL import Image, ImageDraw, ImageFont

FACES = [("Regular", 14), ("SemiBold", 14), ("Regular", 12), ("SemiBold", 18), ("SemiBold", 28), ("SemiBold", 92)]
TEXT = "".join(map(chr, range(32, 127))) + "".join(map(chr, range(0xa1, 0x180))) + "–—‘’“”•…€←↑→↓₺✓"
folder = sys.argv[1]
header, tables, data = b"", b"", b""
table_base = 8 + 12 * len(FACES)
glyph_lists = []
for style, size in FACES:
    font = ImageFont.truetype(f"{folder}/MiyabiSans-{style}.ttf", size)
    ascent, descent = font.getmetrics()
    chars = sorted(set("0123456789:.? " + "…" if size > 50 else TEXT))
    glyphs = []
    for c in chars:
        left, top, right, bottom = font.getbbox(c)
        w, h = max(0, right - left), max(0, bottom - top)
        bitmap = b""
        if w and h:
            image = Image.new("L", (w, h))
            ImageDraw.Draw(image).text((-left, -top), c, font=font, fill=255)
            bitmap = image.tobytes()
        glyphs.append((ord(c), left, top, w, h, round(font.getlength(c)), bitmap))
    glyph_lists.append((ascent + descent, ascent, glyphs))
data_base = table_base + sum(12 * len(g) for _, _, g in glyph_lists)
offset = table_base
for height, ascent, glyphs in glyph_lists:
    header += struct.pack("<HHHHI", height, ascent, len(glyphs), 0, offset)
    offset += 12 * len(glyphs)
    for cp, x, y, w, h, advance, bitmap in glyphs:
        tables += struct.pack("<HbbBBBBI", cp, x, y, w, h, advance, 0, data_base + len(data))
        data += bitmap
open("assets/miyabi.fnt", "wb").write(struct.pack("<II", 0x464E5454, len(FACES)) + header + tables + data)

art, name = {}, None
for line in open("assets/glyphs.txt", encoding="utf-8"):
    line = line.rstrip("\n")
    if line.startswith("@"):
        name = line[1:]
        art[name] = []
    elif name:
        art[name].append(int("".join("1" if c == "#" else "0" for c in line.ljust(16, ".")), 2))
with open("include/ttos/glyphs.h", "w", encoding="utf-8") as out:
    out.write("/* tools/build-assets.py tarafından assets/glyphs.txt dosyasından üretilir. */\n"
              "#ifndef TTOS_GLYPHS_H\n#define TTOS_GLYPHS_H\n\n#include <stdint.h>\n\n"
              "static const struct {\n    const char *name;\n    uint16_t rows[16];\n} glyph_table[] = {\n")
    for name, rows in art.items():
        assert len(rows) == 16, (name, len(rows))
        out.write(f'    {{ "{name}", {{ ' + ", ".join(f"0x{r:04x}" for r in rows) + " } },\n")
    out.write("};\n\n#endif\n")
