#!/usr/bin/env python3
"""Генерує font.c: растровий шрифт 8x16 з DejaVu Sans Mono (вільна ліцензія).
Містить ASCII, українську кирилицю та кілька символів інтерфейсу.
Запуск: python3 tools/genfont.py  (потрібні Pillow і шрифт DejaVu Sans Mono)."""
from PIL import Image, ImageDraw, ImageFont
import sys

FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"
SIZE = 13

cps = list(range(0x20, 0x7F))
cps += list(range(0x410, 0x450))                      # А-я
cps += [0x401, 0x451, 0x404, 0x454, 0x406, 0x456, 0x407, 0x457, 0x490, 0x491]   # Ёё Єє Іі Її Ґґ
cps += [0x20B4, 0x2116, 0x2191, 0x25B2, 0x25BC, 0xD7, 0x2022, 0x2014, 0xB7, 0xAB, 0xBB, 0x2026]
cps = sorted(set(cps))

font = ImageFont.truetype(FONT, SIZE)
rows = []
for cp in cps:
    img = Image.new("1", (8, 16), 0)
    d = ImageDraw.Draw(img)
    d.fontmode = "1"                                   # без згладжування: чіткі пікселі
    d.text((0, 0), chr(cp), font=font, fill=1, anchor="ls") if False else None
    # базова лінія на y=12
    d.text((0, 12), chr(cp), font=font, fill=1, anchor="ls")
    px = img.load()
    glyph = []
    for y in range(16):
        b = 0
        for x in range(8):
            if px[x, y]: b |= 0x80 >> x
        glyph.append(b)
    rows.append(glyph)

out = ["/* Згенеровано tools/genfont.py з DejaVu Sans Mono. Не редагувати вручну. */",
       "#include <stdint.h>", "#include \"font.h\"", "",
       "const uint16_t font_cps[FONT_COUNT] = {"]
out.append("    " + ", ".join("0x%X" % c for c in cps))
out.append("};")
out.append("const uint8_t font_bits[FONT_COUNT][16] = {")
for g in rows:
    out.append("    {" + ",".join("0x%02X" % b for b in g) + "},")
out.append("};")
open("font.c", "w").write("\n".join(out) + "\n")
open("font.h", "w").write("""#ifndef FONT_H
#define FONT_H
#include <stdint.h>
#define FONT_COUNT %d
extern const uint16_t font_cps[FONT_COUNT];      /* відсортовані кодові точки Unicode */
extern const uint8_t font_bits[FONT_COUNT][16];  /* 16 рядків по 8 пікселів (старший біт - зліва) */
#endif
""" % len(cps))
print("glyphs:", len(cps))

# контрольний аркуш для перегляду
sheet = Image.new("RGB", (8*32*3, 16*((len(cps)+31)//32)*3), (20,20,60))
for i, g in enumerate(rows):
    gx, gy = (i % 32) * 8, (i // 32) * 16
    for y in range(16):
        for x in range(8):
            if g[y] & (0x80 >> x):
                for dx in range(3):
                    for dy in range(3):
                        sheet.putpixel(((gx+x)*3+dx, (gy+y)*3+dy), (255,255,255))
sheet.save("/tmp/fontsheet.png")
