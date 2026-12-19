#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R151-CPSUI: компонування CPS для ноутбука (за фото власника 2026-12-19) і значки як у рації.
  З1  значки меню CPS: для розділів, що є в головному меню рації, -- той самий піксельний значок (menu_grid_icons.txt) і той самий колір
      плитки, що в прошивці (menuDisplayMenuList.c); cps_art.py актуальний;
  В1  кнопки документа -- у верхній панелі в один ряд, стан рації праворуч; у бічній панелі лише меню;
  В2  на ноутбуці 1366x768 (вікно 1366x697) видно всі пункти меню без прокрутки;
  В3  «Позиції» -- вкладка розділу «APRS і позиції»: у меню один пункт, show("poscells") відкриває його другу вкладку;
  В4  журнал за замовчуванням схований; помилка в рядку стану відкриває його;
  В5  опис розділу згорнутий («▸ Докладніше»), розгортається й запам'ятовується для всіх розділів;
  В6  «Застосувати до документа» -- у закріпленому рядку під областю прокрутки: видно без прокрутки й на найменшому вікні;
  В7  на вузькому вікні кнопки закріпленого рядка стають одна під одною, а не обрізаються.
Запуск: xvfb-run python3 tools/test_r151cpsui.py"""
import os
import re
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
FAILS = []
N = [0]


def check(cond, msg):
    N[0] += 1
    if not cond:
        FAILS.append(msg)
        print("ПРОВАЛ:", msg)


def fw_tile_colours():
    """{ім'я значка рації: колір RGB888} з таблиці плиток menuDisplayMenuList.c."""
    p = os.path.join(HERE, "..", "application", "source", "user_interface", "menuDisplayMenuList.c")
    src = open(p, encoding="utf-8", errors="replace").read()
    out = {}
    for icon, rgb in re.findall(r"\{\s*MENU_\w+\s*,\s*MENU_GRID_ICON_(\w+)\s*,\s*0x([0-9A-Fa-f]{6})U\s*\}", src):
        out[icon.lower()] = int(rgb, 16)
    return out


def _tiles_without_pillow():
    """TILES із тексту cps_art_gen.py (там, де нема Pillow, модуль не імпортується)."""
    import ast
    src = open(os.path.join(HERE, "cps_art_gen.py"), encoding="utf-8").read()
    m = re.search(r"^TILES = (\{.*?^\})", src, re.S | re.M)
    return ast.literal_eval(m.group(1)) if m else {}


def test_tiles():
    import menu_grid_icons_data as mgi
    try:
        import cps_art_gen as g
    except ImportError:
        g = None
    tiles = g.TILES if g is not None else _tiles_without_pillow()
    cols = fw_tile_colours()
    check(len(cols) >= 10, "З1: кольори плиток прошивки прочитано (%d)" % len(cols))
    radio = {k: v for k, v in tiles.items() if v[0].startswith("radio:")}
    check({k for k in radio} >= {"zones", "contacts", "roam", "satellites", "channels", "aprs", "rctl", "tglists", "tonereply", "general", "conn"},
          "З1: зони, контакти, роумінг, супутники та ін. -- зі значками рації: %r" % sorted(radio))
    for key, (src, rgb) in radio.items():
        name = src[6:]
        check(name in mgi.ICONS, "З1: %s -- значок рації «%s» існує" % (key, name))
        check(cols.get(name) == rgb, "З1: %s -- колір плитки як у рації (%06X / прошивка %s)" % (key, rgb, ("%06X" % cols[name]) if name in cols else None))
    # мутант: інший колір ловиться
    check(cols.get("zone") != 0x123456, "З1: мутант кольору ловиться")
    # плитка справді з піксельного значка: центр значка «zone» білий, кут -- колір
    if g is None:
        print("пропуск піксельної перевірки: нема Pillow")
        return
    im = g.draw_tile("zones", 32).convert("RGB")
    data = mgi.ICONS["zone"]
    white = [(x, y) for y in range(24) for x in range(24) if data[y * 3 + x // 8] & (1 << (x & 7))]
    hits = sum(1 for x, y in white if im.getpixel((x + 4, y + 4)) == (255, 255, 255))
    check(hits >= 0.95 * len(white), "З1: плитка 32 px «Зони» -- піксель у піксель значок рації (%d з %d)" % (hits, len(white)))
    check(im.getpixel((16, 2)) == (0x00, 0xB4, 0xFF), "З1: тло плитки «Зони» -- колір рації")
    cur = open(os.path.join(HERE, "cps_ui", "cps_art.py"), encoding="utf-8").read()
    check(cur == g.render(), "З1: cps_ui/cps_art.py актуальний (tools/cps_art_gen.py)")


def spin(app, t=0.3):
    import time
    end = time.time() + t
    while time.time() < end:
        app.update()
        time.sleep(0.02)


def test_ui():
    try:
        import tkinter as tk
        tk.Tk().destroy()
    except Exception:  # noqa: BLE001
        print("пропуск Tk-частини: нема tkinter або дисплея (xvfb-run)")
        return
    from tkinter import ttk
    import cps_ui.document as D
    import test_cps_csv as tc
    from cps_ui.app import CpsApp
    from cps_ui.settings import Settings
    tmp = tempfile.mkdtemp(prefix="r151_")
    spath = os.path.join(tmp, "ui.json")
    os.environ["TYT_CPS_SETTINGS"] = spath
    os.environ["HOME"] = tmp
    app = CpsApp(settings=Settings(spath), autoprobe=False)
    try:
        spi = tc.make_fixture_spi()
        cp, _d = tc.codeplug_of(spi)
        app.set_document(D.Document(cp, D.ORIGIN_FILE, source_file="x.zip"))
        app.geometry("1366x697+0+0")
        spin(app, 0.8)
        # В1
        check(str(app._docbtn_row.master) == str(app.topbar), "В1: кнопки документа -- у верхній панелі")
        ys = {b.winfo_rooty() for b in app.docbtn.values()}
        check(len(ys) == 1, "В1: кнопки в один ряд: %r" % ys)
        last = max(b.winfo_rootx() + b.winfo_width() for b in app.docbtn.values())
        check(app.docbar_radio.winfo_rootx() >= last, "В1: стан рації праворуч від кнопок")
        check([w for w in app.left.pack_slaves()] == [app._tree_box], "В1: у бічній панелі лише меню")
        # В2
        items = [k for g in app.tree.get_children() for k in app.tree.get_children(g)]
        check(len(items) == 24, "В2: 24 пункти меню (є %d)" % len(items))
        check(not app.tree_vsb.winfo_ismapped(), "В2: на 1366x697 меню без прокрутки (рядок %s px, висота %d)" % (
            ttk.Style(app).lookup("Nav.Treeview", "rowheight"), app.tree.winfo_height()))
        check(all(app.tree.item(k, "image") for k in items), "В2: у кожного пункту плитка-значок")
        # В3
        check(not app.tree.exists("poscells") and app.tree.item("aprs", "text") == "APRS і позиції", "В3: у меню один пункт «APRS і позиції»")
        app.show("poscells")
        spin(app)
        nb = app._tabbooks["aprs"]
        check(app.tree.selection() == ("aprs",) and nb.index("current") == 1 and app.current_key == "poscells", "В3: show(«poscells») -- вкладка «Мої позиції»")
        nb.select(0)
        spin(app)
        check(app.current_key == "aprs", "В3: клік по вкладці «Станція APRS» перемикає розділ")
        check(app.get_panel("poscells").winfo_exists() and app.get_panel("aprs").winfo_ismapped(), "В3: обидві панелі на місці")
        # В4
        check(not app._log_open, "В4: журнал за замовчуванням схований")
        app.set_status("Помилка для перевірки", "err")
        spin(app)
        check(app._log_open and app.log_frame.winfo_ismapped(), "В4: помилка відкрила журнал")
        app.toggle_log()
        spin(app)
        # В5
        app.show("general")
        spin(app)
        gp = app.get_panel("general")
        check(gp.about_toggle is not None and not gp._about_box.winfo_ismapped(), "В5: опис згорнутий")
        gp.about_toggle.event_generate("<Button-1>")
        spin(app)
        check(gp._about_box.winfo_ismapped() and app.settings.get("about_open") is True, "В5: «Докладніше» розгортає й запам'ятовує")
        app.show("roam")
        spin(app)
        check(app.get_panel("roam")._about_box.winfo_ismapped(), "В5: розгорнуте й в іншому розділі")
        app.get_panel("roam").set_about_open(False)
        spin(app)
        # В6
        app.show("general")
        spin(app)
        foot = gp._host._footer
        check(foot is not None and str(gp.apply_button.winfo_toplevel()) == str(app), "В6: рядок дій є")
        a = gp.apply_button
        canvas = gp._host.canvas
        check(a.winfo_rooty() >= canvas.winfo_rooty() + canvas.winfo_height() - 2, "В6: «Застосувати» -- під областю прокрутки, а не в ній")
        for size in ((1366, 697), tuple(app.min_window_size())):
            app.geometry("%dx%d" % size)
            spin(app, 0.6)
            vis = a.winfo_ismapped() and a.winfo_rooty() + a.winfo_height() <= app.winfo_rooty() + app.winfo_height()
            check(vis, "В6: на %dx%d «Застосувати» видно без прокрутки" % size)
            # В7
            cut = [b for b in (gp.apply_button, gp.reload_button, gp.table_button) if b.winfo_width() < b.winfo_reqwidth() - 2]
            check(not cut, "В7: на %dx%d кнопки рядка дій не обрізані: %r" % (size + ([str(b.cget("text")) for b in cut],)))
    finally:
        app.destroy()


def main():
    test_tiles()
    test_ui()
    if FAILS:
        print("R151-CPSUI: провалів %d (з %d перевірок)" % (len(FAILS), N[0]))
        return 1
    print("R151-CPSUI: усі перевірки пройдено (%d)" % N[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
