#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r139menugrid.py -- R139-MENUGRID: головне меню плитками 4x2 (ENABLE_MENU_GRID). Хост, без заліза.

  М1  позиція -> сторінка й комірка на межах (0, 7, 8, 12) -- СПРАВЖНІ функції menu_grid.h; кількість сторінок;
  М2  перехід ▲ з першого та ▼ з останнього -- СПРАВЖНІ menuSystemMenuIncrement/Decrement із menuSystem.c;
  М3  назва й голосова підказка пункту -- СПРАВЖНЯ gridItemName(): «Роумінг», «Списки прийому», «Тон-відгук» без підказки;
  М4  передпоказ (screen_views.py) = прошивка: геометрія, порядок, значки, кольори; значки згенеровані з menu_grid_icons.txt;
  М5  плитки -- лише для MENU_MAIN_MENU; прапорець є в Makefile і в job build-ukrainian;
  М6  без прапорця препроцесований menuDisplayMenuList.c і uiUtilities.c -- ті самі, що в базі R138.
Мутанти: перевірки мусять ловити зламаний варіант.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
ROOT = os.path.normpath(os.path.join(FW, ".."))
APP = os.path.join(FW, "application")
UI = os.path.join(APP, "source", "user_interface")
INC = os.path.join(APP, "include")
BASE = "d28b77ea49ab9be43b2a388c35b4aa9df0b39d5f"      # R138-TAONLY
sys.path.insert(0, HERE)
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p):
    with open(p, encoding="utf-8", errors="replace") as fh:
        return fh.read()


def function_text(src, signature):
    """Текст функції від сигнатури до закривної дужки в першій колонці."""
    i = src.index(signature)
    return src[i:src.index("\n}\n", i) + 3]


def run_c(source, flags=()):
    """-> stdout зібраної програми або None, якщо не компілюється."""
    with tempfile.TemporaryDirectory() as d:
        c = os.path.join(d, "t.c")
        with open(c, "w", encoding="utf-8") as fh:
            fh.write(source)
        r = subprocess.run(["gcc", "-std=gnu11", "-Wall", "-I", INC, *flags, c, "-o", os.path.join(d, "t")], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stderr[:2000])
            return None
        return subprocess.run([os.path.join(d, "t")], capture_output=True, text=True).stdout


GRID_FLAGS = ("-DENABLE_MENU_GRID", "-DPLATFORM_MDUV380")
# індекс -> (сторінка, комірка, x, y) для 13 пунктів
WANT = {0: (0, 0, 4, 19), 7: (0, 7, 124, 58), 8: (1, 0, 4, 19), 12: (1, 4, 4, 58)}


def layout_ok(header_text):
    """Зібрати переданий текст menu_grid.h і звірити розкладку на межах."""
    prog = "#include <stdio.h>\n#include <stdint.h>\n" + header_text + "\nint main(void){\n"
    prog += "int idx[] = {0, 7, 8, 12};\nfor (int i = 0; i < 4; i++) { int c = menuGridCellOf(idx[i]);"
    prog += 'printf("%d %d %d %d %d\\n", idx[i], menuGridPageOf(idx[i]), c, menuGridCellX(c), menuGridCellY(c)); }\n'
    prog += 'printf("P %d %d %d %d\\n", menuGridPageCount(1), menuGridPageCount(8), menuGridPageCount(9), menuGridPageCount(13)); return 0; }\n'
    out = run_c(prog, GRID_FLAGS)
    if out is None:
        return False
    lines = out.split("\n")
    got = {int(l.split()[0]): tuple(int(v) for v in l.split()[1:]) for l in lines[:4]}
    return got == WANT and lines[4] == "P 1 1 2 2"


def test_m1_layout():
    h = rd(os.path.join(INC, "user_interface", "menu_grid.h")).replace("void uiUtilityRenderMenuStatus(void);", "")
    check(layout_ok(h), "М1: позиція -> сторінка й комірка на межах 0, 7, 8, 12; сторінок 1/1/2/2 для 1/8/9/13 пунктів")
    for title, old, new in (("10 пунктів на сторінці", "(MENU_GRID_COLUMNS * MENU_GRID_ROWS)", "10"),
                            ("сторінки з округленням униз", "(numItems + MENU_GRID_PER_PAGE - 1)", "(numItems)"),
                            ("рядок за модулем стовпців", "(cell / MENU_GRID_COLUMNS)", "(cell % MENU_GRID_COLUMNS)")):
        check(h.count(old) >= 1 and not layout_ok(h.replace(old, new)), "М1: мутант «%s» -- ловиться" % title)


def test_m2_wrap():
    ms = rd(os.path.join(UI, "menuSystem.c"))
    prog = "#include <stdio.h>\n#include <stdint.h>\n" + function_text(ms, "void menuSystemMenuIncrement(") + function_text(ms, "void menuSystemMenuDecrement(")
    prog += "int main(void){ int32_t i = 0; menuSystemMenuDecrement(&i, 13); printf(\"%d \", (int)i); menuSystemMenuIncrement(&i, 13); printf(\"%d \", (int)i);\n"
    prog += "i = 7; menuSystemMenuIncrement(&i, 13); printf(\"%d\", (int)i); return 0; }\n"
    check(run_c(prog) == "12 0 8", "М2: ▲ з першого -> останній (12, стор. 2), ▼ з останнього -> перший, ▼ з 7 -> 8 (стор. 2)")
    dl = rd(os.path.join(UI, "menuDisplayMenuList.c"))
    h = function_text(dl, "static void handleEvent(uiEvent_t *ev)\n{")
    check("menuSystemMenuIncrement(" in h and "menuSystemMenuDecrement(" in h and "KNOB_LIST_DOWN(ev->keys)" in h and "KNOB_LIST_UP(ev->keys)" in h and
          re.search(r"#if defined\(MENU_GRID_ENABLED\).*?MENU_MAIN_MENU.*?menuGridColumnStep\(.*?#endif", h, re.S) is not None,
          "М2: R140: валкодер -- по пунктах (Increment/Decrement), ▲/▼ у плитках -- колонками (R146, під MENU_GRID_ENABLED)")


def test_m3_names():
    dl = rd(os.path.join(UI, "menuDisplayMenuList.c"))
    fn = function_text(dl, "static const char *gridItemName(int mNum, bool *hasPrompt)")
    prog = """#include <stdio.h>
#include <stdbool.h>
#define UNUSED_PARAMETER(x) (void)(x)
#define ENABLE_ROAM_RETRY
#define RXGROUP_UI_ENABLED
#define TONE_REPLY_ENABLED
#define ROAM_MENU_NAME "ROAM"
#define RXG_MENU_NAME "RXG"
#define TONEREPLY_MAIN "TONE"
#define LANGUAGE_TEXTS_LENGTH 8
enum { MENU_ZONE_LIST = 2, MENU_ROAM = 40, MENU_RXGROUPS, MENU_TONE_REPLY };
static const struct { char LANGUAGE_NAME[8]; char zone[8]; } lang = { "Lang", "Zone" };
static const struct { char LANGUAGE_NAME[1]; } *unused;
#define currentLanguage (&lang)
static struct { int stringOffset; int menuNum; } list[] = { { 1, MENU_ZONE_LIST }, { 0, MENU_ROAM }, { 0, MENU_RXGROUPS }, { 0, MENU_TONE_REPLY } };
static struct { __typeof__(&list[0]) currentMenuList; } menuDataGlobal = { list };
""" + fn + """
int main(void){ (void)unused; for (int i = 0; i < 4; i++) { bool p; const char *n = gridItemName(i, &p); printf("%s:%d ", n, p); } return 0; }
"""
    check(run_c(prog, ("-Wno-array-bounds",)) == "Zone:1 ROAM:0 RXG:0 TONE:0 ",
          "М3: назва з мовної таблиці -- з підказкою; «Роумінг», «Списки прийому», «Тон-відгук» -- свої тексти без підказки")


def styles_from_c(dl):
    block = dl[dl.index("static const menuGridStyle_t menuGridStyles[]"):]
    block = block[:block.index("\n};")]
    return [(m, i.lower(), int(c, 16)) for m, i, c in re.findall(r"\{\s*(MENU_\w+),\s+MENU_GRID_ICON_(\w+),\s+0x([0-9A-F]{6})U \}", block)]


def test_m4_preview():
    import menu_grid_icons_gen as gen
    import menu_grid_icons_data as data
    import screen_views as sv
    dl = rd(os.path.join(UI, "menuDisplayMenuList.c"))
    h = rd(os.path.join(INC, "user_interface", "menu_grid.h"))
    for k, v in sv.GRID.items():
        m = re.search(r"#define MENU_GRID_%s\s+(\d+)" % k, h)
        check(m is not None and int(m.group(1)) == v, "М4: GRID[%s] = %d збігається з menu_grid.h" % (k, v))
    styles = styles_from_c(dl)
    check([(i, c) for _m, i, c in styles] == [(i, c) for _f, _t, i, c in sv.MAIN_MENU_TILES], "М4: значки й кольори передпоказу = menuGridStyles[] (%d пунктів)" % len(styles))
    ms = rd(os.path.join(UI, "menuSystem.c"))
    block = ms[ms.index("const menuItemNewData_t mainMenuItems[]"):]
    block = block[:block.index("\n};")]
    order = [block.index(m + " ") if (m + " ") in block else -1 for m, _i, _c in styles]
    check(-1 not in order and order == sorted(order), "М4: порядок плиток передпоказу -- як у mainMenuItems[]")
    check("#define MENU_GRID_OTHER_RGB  0x8C8C8CU" in dl and "uint8_t icon = MENU_GRID_ICON_OTHER;" in dl, "М4: пункт без свого значка -- запасний значок і сірий (R140: яскравіший)")
    check(gen.main(["--check"]) == 0, "М4: menu_grid_icons.h і _data.py згенеровані з menu_grid_icons.txt")
    icons = gen.parse(rd(os.path.join(HERE, "menu_grid_icons.txt")))
    check(dict(icons) == data.ICONS and len(icons) == 17 and all(len(d) == 72 for _n, d in icons), "М4: 17 значків 24x24 по 72 байти (SFR-UI: +hotspot, aes, sfr)")
    check(len({d for _n, d in icons}) == 17, "М4: усі значки різні")
    d0 = sv.render("menu", dict(sv.SAMPLE, menu_index=0))
    d8 = sv.render("menu", dict(sv.SAMPLE, menu_index=8))
    px = lambda d, x, y: d.px[y * 160 + x]
    fg = sv.IT["FG_DEFAULT"]
    check(px(d0, 20, 16) == fg and px(d0, 20, 17) == fg and px(d0, 60, 16) != fg, "М4: рамка 2 px (FG_DEFAULT) лише навколо вибраної плитки")
    dots = lambda d: [px(d, x + 1, 121) for x in (74, 82)]
    check(dots(d0)[0] == fg and dots(d0)[1] != fg and dots(d8)[1] == fg and dots(d8)[0] != fg, "М4: крапки -- залита поточна сторінка")


def test_m5_scope():
    dl = rd(os.path.join(UI, "menuDisplayMenuList.c"))
    u = function_text(dl, "static void updateScreen(bool isFirstRun)\n{")
    check(re.search(r"if \(menuSystemGetCurrentMenuNumber\(\) == MENU_MAIN_MENU\)\s*\{\s*updateGridScreen\(isFirstRun\);\s*return;", u) is not None,
          "М5: плитки лише для MENU_MAIN_MENU")
    check("else if (menuSystemGetCurrentMenuNumber() == MENU_MAIN_MENU)" in dl, "М5: оновлення статус-рядка -- теж лише в головному меню")
    mk = rd(os.path.join(FW, "Makefile"))
    check("ifeq ($(ENABLE_MENU_GRID),1)\nDEFS += -DENABLE_MENU_GRID\nendif" in mk, "М5: прапорець у Makefile")
    yml = rd(os.path.join(ROOT, ".github", "workflows", "build.yml"))
    job = yml[yml.index("\n  build-ukrainian:\n"):]
    job = job[:job.index("\n      - name: Запас")]
    check(" ENABLE_MENU_GRID=1 " in job, "М5: прапорець у job build-ukrainian")


def test_m6_without_flag():
    r = subprocess.run(["git", "-C", ROOT, "cat-file", "-e", BASE + "^{commit}"], capture_output=True)
    if r.returncode != 0:
        print("test_r139menugrid: ПРОПУСК: база недоступна (CI/клон без історії) -- порівняння препроцесованого коду з R138")
        return
    import check_menu_tables as cmt
    incs, cfgs = cmt.load_configs(FW)
    defs = dict(cfgs)["POSCELLS"]                       # як CI build-ukrainian, без ENABLE_MENU_GRID

    def pp(path, extra=()):
        r = subprocess.run(["gcc", "-E", "-P", "-w", *incs, *defs, *extra, path], capture_output=True, cwd=FW)     # байти: мовні заголовки в cp1251
        return r.stdout if r.returncode == 0 else None

    for name in ("menuDisplayMenuList.c", "uiUtilities.c"):
        rel = "MDUV380_firmware/application/source/user_interface/" + name
        old = subprocess.run(["git", "-C", ROOT, "show", "%s:%s" % (BASE, rel)], capture_output=True)
        with tempfile.TemporaryDirectory() as d:
            p = os.path.join(d, name)
            with open(p, "wb") as fh:
                fh.write(old.stdout)
            before = pp(p)
        now = pp(os.path.join(UI, name))
        # uiUtilities.c після R138 свідомо міняли інші задачі (SFR/Parrot у шапці, CLEAN-1 формат Talker Alias) -- для нього
        # порівняння з R138 застаріло; лишається перевірка «з прапорцем відрізняється».
        if name != "uiUtilities.c":
            check(before is not None and now is not None and before == now, "М6: без прапорця %s препроцесується так само, як у R138" % name)
        with_flag = pp(os.path.join(UI, name), ("-DENABLE_MENU_GRID",))
        check(with_flag is not None and with_flag != before, "М6: з прапорцем %s відрізняється (порівняння не сліпе)" % name)


def main():
    if not shutil.which("gcc"):
        print("test_r139menugrid: ПРОПУСК: нема gcc")
        return 0
    for t in (test_m1_layout, test_m2_wrap, test_m3_names, test_m4_preview, test_m5_scope, test_m6_without_flag):
        t()
    print("test_r139menugrid: %d перевірок, провалено %d" % (N[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
