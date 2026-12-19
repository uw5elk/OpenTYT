#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R149-QUICKGRID: tools/quickgrid_icons.txt -> application/include/user_interface/quickgrid_icons.h (значки плиток швидкого меню, 16x16, XBM:
молодший біт байта -- лівий піксель, 2 байти на рядок).
Запуск:  python3 tools/quickgrid_icons_gen.py          (перезаписати)
         python3 tools/quickgrid_icons_gen.py --check  (лише звірити, код 1 -- файл застарів)
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "quickgrid_icons.txt")
OUT_H = os.path.join(os.path.dirname(HERE), "application", "include", "user_interface", "quickgrid_icons.h")
SIZE = 16
ROW_BYTES = (SIZE + 7) // 8


def parse(text):
    """-> [(ім'я, bytes)] у порядку файла."""
    icons, name, rows = [], None, []

    def close():
        if name is None:
            return
        if len(rows) != SIZE or any(len(r) != SIZE or set(r) - {"#", "."} for r in rows):
            raise ValueError("значок %s: треба %d рядків по %d символів '#' / '.'" % (name, SIZE, SIZE))
        data = bytearray(ROW_BYTES * SIZE)
        for y, row in enumerate(rows):
            for x, ch in enumerate(row):
                if ch == "#":
                    data[y * ROW_BYTES + x // 8] |= 1 << (x & 7)
        icons.append((name, bytes(data)))

    for line in text.splitlines():
        line = line.strip()
        if not line or line.startswith("# "):
            continue
        if line.startswith("@"):
            close()
            name, rows = line[1:], []
        else:
            rows.append(line)
    close()
    return icons


def header_text(icons):
    out = ["/* ЗГЕНЕРОВАНО tools/quickgrid_icons_gen.py з tools/quickgrid_icons.txt -- не правити руками. */",
           "#ifndef _OPENGD77_QUICKGRID_ICONS_H_", "#define _OPENGD77_QUICKGRID_ICONS_H_", "", "#include <stdint.h>", "",
           "#define QG_ICON_SIZE   %d" % SIZE, "#define QG_ICON_BYTES  %d" % (ROW_BYTES * SIZE), "", "enum", "{"]
    for i, (name, _d) in enumerate(icons):
        out.append("\tQG_ICON_%s%s," % (name.upper(), " = 0" if i == 0 else ""))
    out += ["\tQG_ICON_COUNT", "};", "", "static const uint8_t qgIcons[QG_ICON_COUNT][QG_ICON_BYTES] =", "{"]
    for name, data in icons:
        out.append("\t{ %s }, // %s" % (", ".join("0x%02X" % b for b in data), name))
    out += ["};", "", "#endif", ""]
    return "\n".join(out)


def main(argv):
    with open(SRC, encoding="utf-8") as f:
        text = header_text(parse(f.read()))
    if "--check" in argv:
        try:
            with open(OUT_H, encoding="utf-8") as f:
                return 0 if f.read() == text else 1
        except OSError:
            return 1
    with open(OUT_H, "w", encoding="utf-8") as f:
        f.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
