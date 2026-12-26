#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""cps_art_gen.py -- R150: значки розділів CPS і логотип у бічному меню -> cps_ui/cps_art.py (PNG у base64, Tk 8.6 читає PNG сам).

Джерело -- цей файл (лінійні значки малюються кодом, як make_icon.py), бінарних картинок у репозиторії нема.
Логотип -- та сама іконка програми, що й app_icon.ico (make_icon.draw_icon), лише інших розмірів.
Pillow потрібен лише тут; самому CPS -- ні.

  python3 MDUV380_firmware/tools/cps_art_gen.py          # перегенерувати cps_ui/cps_art.py
  python3 MDUV380_firmware/tools/cps_art_gen.py --check  # чи збігається з закомміченим (для тестів)
"""
import base64
import io
import math
import os
import sys

from PIL import Image, ImageDraw

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_icon  # noqa: E402
import menu_grid_icons_data as mgi  # noqa: E402  -- значки плиток головного меню рації (R139-MENUGRID)

ICON_COLOR = (0xC5, 0xCB, 0xD8)       # як ghost_fg у gui_theme.PALETTE (світло-сірий на темному тлі)
DARK_ICON_COLOR = (0x1A, 0x12, 0x04)  # як dirty_fg
ICON_SIZES = (16, 20, 24, 32)        # 100 % / 125 % / 150 % / 200 % масштабу Windows
LOGO_SIZES = (32, 40, 48, 64)
BOX = 20.0                           # значки нижче намальовані в квадраті 20x20 умовних одиниць навколо центру (10, 10)
SS = 8                               # передискретизація

# розділ CPS (Panel.key) -> значок
SECTION_ICONS = {
    "basic": "idcard", "general": "sliders", "channels": "list", "roam": "roam", "vfo": "dial", "zones": "grid", "contacts": "users",
    "tglists": "tg", "dtmf": "keypad", "poscells": "pin", "aprs": "aprs", "wiresx": "remote", "rctl": "remote", "tonereply": "tone", "csv": "csv",
    "conn": "radio", "flash": "chip", "shot": "camera", "backup": "box", "dmrdb": "db", "satellites": "sat", "themes": "brush",
    "splash": "image", "melody": "music", "aes": "key", "allsettings": "gear",
}


class _Pen:
    """Малювання в умовних одиницях BOX x BOX на полотні size*SS."""

    def __init__(self, size):
        self.k = size * SS / BOX
        self.im = Image.new("RGBA", (size * SS, size * SS), (0, 0, 0, 0))
        self.d = ImageDraw.Draw(self.im)

    def _p(self, v):
        return v * self.k

    def line(self, pts, fill, width=1.6):
        self.d.line([(self._p(a), self._p(b)) for a, b in pts], fill=fill, width=max(1, int(round(self._p(width)))), joint="curve")

    def rect(self, x, y, w, h, fill, r=2, outline=None, width=1.6):
        self.d.rounded_rectangle([self._p(x), self._p(y), self._p(x + w), self._p(y + h)], radius=self._p(r), fill=fill, outline=outline,
                                 width=max(1, int(round(self._p(width)))) if outline else 0)

    def circle(self, cx, cy, r, fill=None, outline=None, width=1.6):
        self.d.ellipse([self._p(cx - r), self._p(cy - r), self._p(cx + r), self._p(cy + r)], fill=fill, outline=outline,
                       width=max(1, int(round(self._p(width)))) if outline else 0)

    def ellipse_box(self, x0, y0, x1, y1, col, width=1.6):
        self.d.ellipse([self._p(x0), self._p(y0), self._p(x1), self._p(y1)], outline=col, width=max(1, int(round(self._p(width)))))

    def arc(self, cx, cy, r, a0, a1, fill, width=1.6):
        self.d.arc([self._p(cx - r), self._p(cy - r), self._p(cx + r), self._p(cy + r)], a0, a1, fill=fill, width=max(1, int(round(self._p(width)))))


def ic(c, name, cx, cy, col):
    L = lambda pts, w=1.6: c.line(pts, col, w)
    if name == "radio":
        c.rect(cx - 5, cy - 3, 10, 11, None, 2, col, 1.6); L([(cx - 2, cy - 3), (cx - 2, cy - 8)]); L([(cx - 2, cy + 1), (cx + 2, cy + 1)]); L([(cx - 2, cy + 4), (cx + 2, cy + 4)])
    elif name == "chip":
        c.rect(cx - 5, cy - 5, 10, 10, None, 2, col, 1.6)
        for k in (-2.5, 2.5):
            L([(cx + k, cy - 8), (cx + k, cy - 5)]); L([(cx + k, cy + 5), (cx + k, cy + 8)]); L([(cx - 8, cy + k), (cx - 5, cy + k)]); L([(cx + 5, cy + k), (cx + 8, cy + k)])
    elif name == "box":
        c.rect(cx - 7, cy - 6, 14, 4, None, 1.5, col, 1.6); c.rect(cx - 6, cy - 2, 12, 9, None, 1.5, col, 1.6); L([(cx - 2, cy + 1.5), (cx + 2, cy + 1.5)])
    elif name == "sliders":
        for k, p in ((-4, -2), (0, 3), (4, -1)):
            L([(cx - 7, cy + k), (cx + 7, cy + k)]); c.circle(cx + p, cy + k, 1.8, fill=col)
    elif name == "list":
        for k in (-4, 0, 4):
            c.circle(cx - 6, cy + k, 1, fill=col); L([(cx - 3, cy + k), (cx + 7, cy + k)])
    elif name == "grid":
        for a in (-4, 3):
            for b in (-4, 3): c.rect(cx + a - 2.5, cy + b - 2.5, 5, 5, None, 1, col, 1.5)
    elif name == "users":
        c.circle(cx - 2, cy - 3, 3, outline=col); c.arc(cx - 2, cy + 7, 6, 200, 340, col); c.arc(cx + 5, cy - 3, 2.5, 270, 90, col); c.arc(cx + 5, cy + 7, 5, 250, 340, col)
    elif name == "tg":
        for k in (-4, 0, 4): L([(cx - 7, cy + k), (cx + 2, cy + k)])
        L([(cx + 4, cy + 1), (cx + 6, cy + 3), (cx + 9, cy - 2)])
    elif name == "roam":
        L([(cx - 7, cy - 3), (cx + 6, cy - 3)]); L([(cx + 3, cy - 6), (cx + 6, cy - 3), (cx + 3, cy)]); L([(cx + 7, cy + 4), (cx - 6, cy + 4)]); L([(cx - 3, cy + 1), (cx - 6, cy + 4), (cx - 3, cy + 7)])
    elif name == "dial":
        c.circle(cx, cy, 7, outline=col); L([(cx, cy), (cx + 4, cy - 4)]); c.circle(cx, cy, 1.4, fill=col)
    elif name == "keypad":
        for a in (-4, 0, 4):
            for b in (-4, 0, 4): c.circle(cx + a, cy + b, 1.3, fill=col)
    elif name == "pin":
        c.arc(cx, cy - 2, 5, 150, 390, col); L([(cx - 4.3, cy + 0.5), (cx, cy + 7), (cx + 4.3, cy + 0.5)]); c.circle(cx, cy - 2, 1.6, fill=col)
    elif name == "aprs":
        L([(cx - 7, cy + 6), (cx, cy - 7), (cx + 7, cy + 6), (cx - 7, cy + 6)]); c.circle(cx, cy + 1.5, 1.5, fill=col)
    elif name == "remote":
        c.circle(cx - 4, cy + 4, 1.6, fill=col); c.arc(cx - 4, cy + 4, 6, 270, 360, col); c.arc(cx - 4, cy + 4, 10, 270, 360, col)
    elif name == "tone":
        pts = [(cx - 8 + i * 0.5, cy + 5 * math.sin(i * 0.5 * 0.8)) for i in range(33)]; L(pts)
    elif name == "csv":
        c.rect(cx - 7, cy - 6, 14, 12, None, 1.5, col, 1.5); L([(cx - 7, cy - 2), (cx + 7, cy - 2)]); L([(cx - 7, cy + 2), (cx + 7, cy + 2)]); L([(cx - 1, cy - 6), (cx - 1, cy + 6)])
    elif name == "db":
        c.ellipse_box(cx - 6, cy - 7, cx + 6, cy - 3, col); L([(cx - 6, cy - 5), (cx - 6, cy + 5)]); L([(cx + 6, cy - 5), (cx + 6, cy + 5)]); c.arc(cx, cy + 3, 6, 0, 180, col); c.arc(cx, cy - 1, 6, 0, 180, col)
    elif name == "sat":
        c.rect(cx - 2.5, cy - 2.5, 5, 5, None, 1, col, 1.5); c.rect(cx - 9, cy - 2, 5, 4, None, 0.5, col, 1.3); c.rect(cx + 4, cy - 2, 5, 4, None, 0.5, col, 1.3); c.arc(cx, cy, 8, 220, 320, col, 1.3)
    elif name == "brush":
        c.circle(cx, cy, 7, outline=col); c.circle(cx - 3, cy - 2, 1.4, fill=col); c.circle(cx + 2, cy - 3.5, 1.4, fill=col); c.circle(cx + 3.5, cy + 1.5, 1.4, fill=col)
    elif name == "key":
        c.circle(cx - 3, cy, 3.5, outline=col); L([(cx + 0.5, cy), (cx + 8, cy)]); L([(cx + 6, cy), (cx + 6, cy + 3)]); L([(cx + 3.5, cy), (cx + 3.5, cy + 2.5)])
    elif name == "camera":
        c.rect(cx - 7, cy - 4, 14, 10, None, 2, col, 1.6); c.circle(cx, cy + 1, 2.6, outline=col); L([(cx - 3, cy - 4), (cx - 1.5, cy - 6), (cx + 1.5, cy - 6), (cx + 3, cy - 4)])
    elif name == "gear":
        c.circle(cx, cy, 4.5, outline=col); c.circle(cx, cy, 1.5, fill=col)
        for k in range(8):
            a = k * math.pi / 4; L([(cx + 5 * math.cos(a), cy + 5 * math.sin(a)), (cx + 7.5 * math.cos(a), cy + 7.5 * math.sin(a))], 2)
    elif name == "download":
        L([(cx, cy - 7), (cx, cy + 3)]); L([(cx - 4, cy - 1), (cx, cy + 3), (cx + 4, cy - 1)]); L([(cx - 7, cy + 3), (cx - 7, cy + 7), (cx + 7, cy + 7), (cx + 7, cy + 3)])
    elif name == "upload":
        L([(cx, cy + 3), (cx, cy - 7)]); L([(cx - 4, cy - 3), (cx, cy - 7), (cx + 4, cy - 3)]); L([(cx - 7, cy + 3), (cx - 7, cy + 7), (cx + 7, cy + 7), (cx + 7, cy + 3)])
    elif name == "folder":
        L([(cx - 7, cy + 6), (cx - 7, cy - 5), (cx - 2, cy - 5), (cx, cy - 3), (cx + 7, cy - 3), (cx + 7, cy + 6), (cx - 7, cy + 6)])
    elif name == "save":
        c.rect(cx - 7, cy - 7, 14, 14, None, 2, col, 1.6); c.rect(cx - 4, cy - 7, 8, 5, None, 0.5, col, 1.4); c.rect(cx - 4, cy + 2, 8, 5, None, 0.5, col, 1.4)
    elif name == "clock":
        c.circle(cx, cy, 7, outline=col); L([(cx, cy - 4), (cx, cy), (cx + 3, cy + 2)])
    elif name == "shield":
        L([(cx, cy - 8), (cx + 7, cy - 5), (cx + 6, cy + 2), (cx, cy + 8), (cx - 6, cy + 2), (cx - 7, cy - 5), (cx, cy - 8)]); L([(cx - 3, cy), (cx - 1, cy + 2.5), (cx + 3.5, cy - 2.5)])
    elif name == "music":
        L([(cx - 3, cy + 5), (cx - 3, cy - 6), (cx + 6, cy - 8), (cx + 6, cy + 3)]); c.circle(cx - 5, cy + 5, 2.3, fill=col); c.circle(cx + 4, cy + 3, 2.3, fill=col)
    elif name == "github":
        c.circle(cx, cy, 7, outline=col); L([(cx - 2, cy + 6.5), (cx - 2, cy + 2)]); L([(cx + 2, cy + 6.5), (cx + 2, cy + 2)]); c.arc(cx, cy - 1, 3.5, 180, 360, col)
    elif name == "plus":
        L([(cx - 5, cy), (cx + 5, cy)], 1.8); L([(cx, cy - 5), (cx, cy + 5)], 1.8)
    elif name == "copy":
        c.rect(cx - 6, cy - 3, 9, 9, None, 1.5, col, 1.5); L([(cx - 3, cy - 3), (cx - 3, cy - 6), (cx + 6, cy - 6), (cx + 6, cy + 3), (cx + 3, cy + 3)])
    elif name == "up":
        L([(cx, cy + 6), (cx, cy - 6)]); L([(cx - 4, cy - 2), (cx, cy - 6), (cx + 4, cy - 2)])
    elif name == "dn":
        L([(cx, cy - 6), (cx, cy + 6)]); L([(cx - 4, cy + 2), (cx, cy + 6), (cx + 4, cy + 2)])
    elif name == "trash":
        L([(cx - 6, cy - 4), (cx + 6, cy - 4)]); L([(cx - 2, cy - 4), (cx - 2, cy - 6), (cx + 2, cy - 6), (cx + 2, cy - 4)]); L([(cx - 5, cy - 4), (cx - 4, cy + 6), (cx + 4, cy + 6), (cx + 5, cy - 4)])
    elif name == "search":
        c.circle(cx - 1.5, cy - 1.5, 4.5, outline=col); L([(cx + 2, cy + 2), (cx + 6, cy + 6)])
    elif name == "refresh":
        c.arc(cx, cy, 6, 30, 330, col); L([(cx + 5.2, cy - 7), (cx + 5.2, cy - 3), (cx + 1.5, cy - 3)])
    elif name == "idcard":
        c.rect(cx - 8, cy - 6, 16, 12, None, 2, col, 1.6); c.circle(cx - 3.5, cy - 1, 2.2, outline=col, width=1.4)
        L([(cx + 1, cy - 2), (cx + 6, cy - 2)]); L([(cx + 1, cy + 2), (cx + 5, cy + 2)]); L([(cx - 6.5, cy + 4), (cx - 0.5, cy + 4)], 1.4)
    elif name == "image":
        c.rect(cx - 8, cy - 6, 16, 12, None, 2, col, 1.6); L([(cx - 6, cy + 4), (cx - 2, cy - 1), (cx + 1, cy + 2), (cx + 3, cy), (cx + 6, cy + 4)], 1.4)
        c.circle(cx + 3.5, cy - 3, 1.4, fill=col)


# R151: значки меню CPS -- кольорові плитки, як головне меню рації. Де в рації є такий самий пункт, береться ТОЙ САМИЙ піксельний значок
# (tools/menu_grid_icons.txt) і той самий колір плитки (menuDisplayMenuList.c, MAIN_MENU_TILES у screen_views.py) -- test_r151cpsui звіряє.
# Решта розділів (у рації їх у головному меню нема) -- лінійний значок звідси, білий, на своєму кольорі.
TILE_SIZES = (20, 26, 32, 40)        # 100 % / 125 % / 150 % / 200 %; плитка рації -- 32 px зі значком 24 px з відступом 4
TILES = {
    "general": ("radio:settings", 0x8C9BB4), "channels": ("radio:channels", 0x00D23C), "zones": ("radio:zone", 0x00B4FF),
    "contacts": ("radio:contacts", 0x0055FF), "tglists": ("radio:rxgroups", 0xC87800), "roam": ("radio:roam", 0x00C8E0),
    "aprs": ("radio:aprs", 0x00D0A0), "rctl": ("radio:rctl", 0xE6001E), "tonereply": ("radio:tone", 0xFF28B4),
    "satellites": ("radio:satellite", 0xFF2800), "conn": ("radio:radio_info", 0x4B3CFF),
    "basic": ("idcard", 0x2884FF), "vfo": ("dial", 0x0096D2), "dtmf": ("keypad", 0x0FA596), "csv": ("csv", 0x5A6478),
    "flash": ("chip", 0x8C50F0), "shot": ("camera", 0x0091B4), "backup": ("box", 0xE69B00), "dmrdb": ("db", 0x5A5AF0),
    "themes": ("brush", 0xE6468C), "splash": ("image", 0xA04BE6), "melody": ("music", 0xD7820A), "aes": ("key", 0xC83232),
    "allsettings": ("sliders", 0x5A6478), "poscells": ("pin", 0x00D0A0),
}


def _rgb(v):
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255)


def draw_tile(key, size):
    """Плитка size x size: заокруглений квадрат кольору розділу, значок білий. Радіус і відступ значка -- у тих самих частках, що в рації (5/32, 4/32)."""
    src, col = TILES[key]
    big = size * SS
    im = Image.new("RGBA", (big, big), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, big - 1, big - 1], radius=big * 5 // 32, fill=_rgb(col) + (255,))
    inner = big * 24 // 32
    off = big * 4 // 32
    if src.startswith("radio:"):
        data = mgi.ICONS[src[6:]]
        n = mgi.ICON_SIZE
        bm = Image.new("L", (n, n), 0)
        for y in range(n):
            for x in range(n):
                if data[y * (n // 8) + x // 8] & (1 << (x & 7)):
                    bm.putpixel((x, y), 255)
        bm = bm.resize((inner, inner), Image.NEAREST)
        im.paste(Image.new("RGBA", (inner, inner), (255, 255, 255, 255)), (off, off), bm)
    else:
        pen = _Pen(size)
        ic(pen, src, BOX / 2, BOX / 2, (255, 255, 255, 255))
        # лінійний значок на весь квадрат -- стискаємо до поля значка плитки (як 24 з 32 у рації) і товщаємо, щоб не губився поруч із піксельними
        g = pen.im.resize((inner, inner), Image.LANCZOS)
        g = Image.alpha_composite(g, g)
        im.alpha_composite(g, (off, off))
    return im.resize((size, size), Image.BOX)       # усереднення площі: на 32 px піксельний значок рації лягає піксель у піксель


def draw(name, size, color=ICON_COLOR):
    pen = _Pen(size)
    ic(pen, name, BOX / 2, BOX / 2, color + (255,))
    return pen.im.resize((size, size), Image.LANCZOS)


def _b64(img):
    buf = io.BytesIO()
    img.save(buf, "PNG", optimize=True)
    return base64.b64encode(buf.getvalue()).decode("ascii")


def render():
    names = sorted(set(SECTION_ICONS.values()) | {"download", "upload", "folder", "save", "clock", "refresh", "plus", "trash", "copy"})
    lines = ['# -*- coding: utf-8 -*-',
             '"""cps_art.py -- ЗГЕНЕРОВАНО tools/cps_art_gen.py, руками не правити. Значки розділів і логотип (PNG, base64)."""',
             '',
             'SECTION_ICONS = %r' % SECTION_ICONS,
             '',
             'ICONS = {']
    for n in names:
        lines.append('    %r: {' % n)
        for s in ICON_SIZES:
            lines.append('        %d: %r,' % (s, _b64(draw(n, s))))
        lines.append('    },')
    lines.append('}')
    lines.append('')
    lines.append('# темні варіанти -- для світлих кнопок (напр. «Записати в рацію», коли є незбережені зміни)')
    lines.append('ICONS_DARK = {')
    for n in ("upload",):
        lines.append('    %r: {' % n)
        for s in ICON_SIZES:
            lines.append('        %d: %r,' % (s, _b64(draw(n, s, DARK_ICON_COLOR))))
        lines.append('    },')
    lines.append('}')
    lines.append('')
    lines.append('# R151: кольорові плитки меню розділів (як головне меню рації) -- TILES[ключ розділу][розмір]')
    lines.append('TILES = {')
    for k in sorted(TILES):
        lines.append('    %r: {' % k)
        for s in TILE_SIZES:
            lines.append('        %d: %r,' % (s, _b64(draw_tile(k, s))))
        lines.append('    },')
    lines.append('}')
    lines.append('')
    lines.append('LOGO = {')
    for s in LOGO_SIZES:
        lines.append('    %d: %r,' % (s, _b64(make_icon.draw_icon(s, detailed=(s >= 48)))))
    lines.append('}')
    return "\n".join(lines) + "\n"


def main(argv):
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "cps_ui", "cps_art.py")
    text = render()
    if "--check" in argv:
        cur = open(out, encoding="utf-8").read() if os.path.exists(out) else ""
        if cur != text:
            print("cps_art.py застарів: запустіть tools/cps_art_gen.py")
            return 1
        print("cps_art.py актуальний")
        return 0
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("Записано %s" % out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
