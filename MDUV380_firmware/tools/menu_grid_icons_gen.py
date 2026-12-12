#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R139-MENUGRID: tools/menu_grid_icons.txt -> значки плиток головного меню.

Пише два файли з ОДНИМИ Й ТИМИ байтами:
  application/include/user_interface/menu_grid_icons.h -- const-масиви для прошивки (XBM: молодший біт -- лівий піксель);
  tools/menu_grid_icons_data.py                        -- для передпоказу (screen_views.py, зокрема всередині CPS).
Запуск:  python3 tools/menu_grid_icons_gen.py          (перезаписати)
         python3 tools/menu_grid_icons_gen.py --check  (лише звірити, код 1 -- файли застаріли)
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "menu_grid_icons.txt")
OUT_H = os.path.join(os.path.dirname(HERE), "application", "include", "user_interface", "menu_grid_icons.h")
OUT_PY = os.path.join(HERE, "menu_grid_icons_data.py")
SIZE = 24
ROW_BYTES = (SIZE + 7) // 8


def parse(text):
    """-> [(ім'я, bytes)] у порядку файла. Запасний значок "other" мусить бути першим (індекс 0)."""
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
        if not line or line.startswith("# ") or line == "#":
            continue
        if line.startswith("@"):
            close()
            name, rows = line[1:], []
        else:
            rows.append(line)
    close()
    if not icons or icons[0][0] != "other":
        raise ValueError("першим має бути запасний значок @other")
    return icons


def c_header(icons):
    out = ["/* ЗГЕНЕРОВАНО tools/menu_grid_icons_gen.py з tools/menu_grid_icons.txt -- не правити руками. */",
           "#ifndef _OPENGD77_MENU_GRID_ICONS_H_", "#define _OPENGD77_MENU_GRID_ICONS_H_", "", "#include <stdint.h>", "",
           "#define MENU_GRID_ICON_SIZE   %d" % SIZE, "#define MENU_GRID_ICON_BYTES  %d" % (ROW_BYTES * SIZE), "", "enum", "{"]
    out += ["\tMENU_GRID_ICON_%s%s," % (n.upper(), " = 0" if i == 0 else "") for i, (n, _d) in enumerate(icons)]
    out += ["\tMENU_GRID_ICON_COUNT", "};", "", "static const uint8_t menuGridIcons[MENU_GRID_ICON_COUNT][MENU_GRID_ICON_BYTES] =", "{"]
    for n, data in icons:
        out.append("\t[MENU_GRID_ICON_%s] =" % n.upper())
        out.append("\t{")
        for i in range(0, len(data), 12):
            out.append("\t\t" + " ".join("0x%02X," % b for b in data[i:i + 12]))
        out.append("\t},")
    out += ["};", "", "#endif", ""]
    return "\n".join(out)


def py_module(icons):
    out = ["# -*- coding: utf-8 -*-", '"""ЗГЕНЕРОВАНО tools/menu_grid_icons_gen.py з tools/menu_grid_icons.txt -- не правити руками."""', "", "ICON_SIZE = %d" % SIZE, "",
           "ICONS = {"]
    out += ['    "%s": bytes.fromhex("%s"),' % (n, d.hex()) for n, d in icons]
    out += ["}", ""]
    return "\n".join(out)


def main(argv):
    with open(SRC, encoding="utf-8") as fh:
        icons = parse(fh.read())
    wanted = {OUT_H: c_header(icons), OUT_PY: py_module(icons)}
    stale = []
    for path, text in wanted.items():
        old = open(path, encoding="utf-8").read() if os.path.exists(path) else None
        if old != text:
            stale.append(path)
            if "--check" not in argv:
                with open(path, "w", encoding="utf-8", newline="\n") as fh:
                    fh.write(text)
    if "--check" in argv and stale:
        print("застарілі файли: %s" % ", ".join(stale))
        return 1
    print("значків: %d" % len(icons))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
