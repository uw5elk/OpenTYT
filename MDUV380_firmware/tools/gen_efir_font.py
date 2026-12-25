#!/usr/bin/env python3
"""Генератор шрифтів «Ефіру» (application/source/user_interface/efirFont.c).

Бітмапи з Terminus Font Bold (SIL Open Font License 1.1, Copyright (c) 2010-2014 Dimitar Toshkov Zhekov), Unicode PCF
з пакета xfonts-terminus: ter-u18b (10x18), ter-u20b (10x20), ter-u24b (12x24), ter-u28b (14x28). Terminus намальований
під пікселі, тож лінії рівні. Набір -- ASCII 32..126 і українська кирилиця в cp1251 (як у font_8x16 прошивки).
Запуск: python3 tools/gen_efir_font.py [тека з ter-u*b_unicode.pcf.gz] > application/source/user_interface/efirFont.c
"""
import sys, gzip, io, os
from PIL import PcfFontFile

DIR = sys.argv[1] if len(sys.argv) > 1 else '/usr/share/fonts/X11/misc'
SIZES = [18, 20, 24, 28]
BOLDEN_MIN = 24   # з цього розміру (герой) кожен рядок ще й зсунутий на 1 px праворуч: вертикалі 3 px, вага як у цифр 16x32

codes = list(range(32, 127)) + list(range(192, 256)) + [165, 170, 175, 178, 179, 180, 186, 191] + [0x92, 0x96, 0x97, 0xAB, 0xBB, 0xB9]   # + ’ – — « » №
codes.sort()

TTF = os.environ.get('EFIR_TTF')   # шлях до TTF: растр із хінтингом без згладжування (замість Terminus)
CELLS = {18: (10, 18), 20: (10, 20), 24: (12, 24), 28: (14, 28)}

class TtfGlyphs:
    def __init__(self, path, cw, ch):
        from PIL import ImageFont, ImageDraw, Image
        em = None
        for e in range(6, 80):
            f = ImageFont.truetype(path, e)
            if round(f.getlength('M')) == cw:
                em = e
            if f.getlength('M') > cw + 0.5:
                break
        self.f = ImageFont.truetype(path, em)
        asc, desc = self.f.getmetrics()
        self.base = (ch - (asc + desc)) // 2 + asc
        self.cw, self.ch = cw, ch
        self.Image, self.ImageDraw = Image, ImageDraw
        self.glyph = self

    def __getitem__(self, b):
        c = bytes([b]).decode('cp1251')
        im = self.Image.new('L', (self.cw * 2, self.ch), 0)
        d = self.ImageDraw.Draw(im)
        d.fontmode = '1'   # хінтинг TrueType, без згладжування: рівні лінії в пікселях
        d.text((0, self.base), c, font=self.f, fill=255, anchor='ls')
        return ((self.cw, 0), None, None, im.crop((0, 0, self.cw, self.ch)))

def load(size):
    if TTF:
        cw, ch = CELLS[size]
        return TtfGlyphs(TTF, cw, ch)
    p = os.path.join(DIR, 'ter-u%db_unicode.pcf.gz' % size)
    return PcfFontFile.PcfFontFile(io.BytesIO(gzip.open(p).read()), 'cp1251')

out = []
out.append('/* Шрифти «Ефіру»: Terminus Bold 10x18, 10x20, 12x24, 14x28 з кирилицею (cp1251). ЗГЕНЕРОВАНО tools/gen_efir_font.py --')
out.append(' * не правити руками. Terminus Font: SIL Open Font License 1.1, Copyright (c) 2010-2014 Dimitar Toshkov Zhekov. */')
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
dims = []
for size in SIZES:
    ff = load(size)
    g0 = ff.glyph[ord('A')]
    cw, ch = g0[3].size
    dims.append((cw, ch))
    out.append('')
    out.append('static const uint16_t efirFont%dx%d[%d][%d] = {' % (cw, ch, len(codes), ch))
    for c in codes:
        g = ff.glyph[c]
        assert g is not None and g[3].size == (cw, ch), (size, c)
        im = g[3].convert('L')
        rows = []
        for y in range(ch):
            v = 0
            for x in range(cw):
                if im.getpixel((x, y)) > 127:
                    v |= 0x8000 >> x
            if (TTF is None) and (size >= BOLDEN_MIN):
                v |= (v >> 1) & (0xFFFF << (16 - cw)) & 0xFFFF
            rows.append(v)
        out.append('\t{ ' + ', '.join('0x%04X' % v for v in rows) + ' },   // %d' % c)
    out.append('};')
out.append('')
out.append('const efirFont_t efirFonts[EFIR_FONT_COUNT] = {')
for cw, ch in dims:
    out.append('\t{ %d, %d, &efirFont%dx%d[0][0] },' % (cw, ch, cw, ch))
out.append('};')
out.append('')
out.append('const uint8_t *efirFontGlyphIndex(void)')
out.append('{')
out.append('\treturn efirFontIndex;')
out.append('}')
out.append('#endif')
print('\n'.join(out))
