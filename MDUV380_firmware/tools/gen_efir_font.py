#!/usr/bin/env python3
"""Генератор шрифтів «Ефіру» (application/source/user_interface/efirFont.c).

Растр з Liberation Mono Bold (SIL Open Font License 1.1, https://github.com/liberationfonts) у чотири моноширинні
розміри: 9x18, 10x20, 12x24, 14x28. Набір -- ASCII 32..126 і українська кирилиця в cp1251 (як у font_8x16 прошивки).
Запуск: python3 tools/gen_efir_font.py [шлях до LiberationMono-Bold.ttf] > application/source/user_interface/efirFont.c
"""
import sys
from PIL import Image, ImageDraw, ImageFont

TTF = sys.argv[1] if len(sys.argv) > 1 else '/usr/share/fonts/truetype/liberation/LiberationMono-Bold.ttf'
SIZES = [(9, 18, 15), (10, 20, 16), (12, 24, 20), (14, 28, 23)]   # клітинка W x H, кегль
THR = 110

codes = list(range(32, 127)) + list(range(192, 256)) + [165, 170, 175, 178, 179, 180, 186, 191]
codes.sort()

def glyph(f, cw, ch, base, c):
    im = Image.new('L', (cw * 2, ch), 0)
    d = ImageDraw.Draw(im)
    x = (cw - f.getlength(c)) / 2
    d.text((x, base), c, font=f, fill=255, anchor='ls')
    im = im.crop((0, 0, cw, ch))
    rows = []
    for y in range(ch):
        v = 0
        for xx in range(cw):
            if im.getpixel((xx, y)) >= THR:
                v |= 0x8000 >> xx
        rows.append(v)
    return rows

out = []
out.append('/* Шрифти «Ефіру»: 10x20, 12x24, 14x28 з кирилицею (cp1251). ЗГЕНЕРОВАНО tools/gen_efir_font.py -- не правити руками.')
out.append(' * Растр із Liberation Mono Bold, SIL Open Font License 1.1 (Copyright 2010 Google Corporation, 2012 Red Hat, Inc.). */')
out.append('#if defined(EFIR_ENABLED)')
out.append('#include <stdint.h>')
out.append('#include "user_interface/efirFont.h"')
out.append('')
idx = [0xFF] * 256
for i, c in enumerate(codes):
    idx[c] = i
out.append('static const uint8_t efirFontIndex[256] = {')
for r in range(0, 256, 16):
    out.append('\t' + ', '.join('0x%02X' % v for v in idx[r:r + 16]) + ',')
out.append('};')
for cw, ch, em in SIZES:
    f = ImageFont.truetype(TTF, em)
    asc, desc = f.getmetrics()
    base = (ch - (asc + desc)) // 2 + asc
    out.append('')
    out.append('static const uint16_t efirFont%dx%d[%d][%d] = {' % (cw, ch, len(codes), ch))
    for c in codes:
        rows = glyph(f, cw, ch, base, bytes([c]).decode('cp1251'))
        out.append('\t{ ' + ', '.join('0x%04X' % v for v in rows) + ' },   // %d' % c)
    out.append('};')
out.append('')
out.append('const efirFont_t efirFonts[EFIR_FONT_COUNT] = {')
for cw, ch, em in SIZES:
    out.append('\t{ %d, %d, &efirFont%dx%d[0][0] },' % (cw, ch, cw, ch))
out.append('};')
out.append('')
out.append('const uint8_t *efirFontGlyphIndex(void)')
out.append('{')
out.append('\treturn efirFontIndex;')
out.append('}')
out.append('#endif')
print('\n'.join(out))
