#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r146gridnav.py -- R146-GRIDNAV: ▲/▼ у плитках головного меню -- змійкою по колонках. Хост, без заліза.

  К1  СПРАВЖНЯ menuGridColumnStep() (menu_grid.h) на 8, 9, 12, 13 пунктах: ▼ від першого обходить кожен пункт рівно раз у
      колонковому порядку й повертається на перший; ▲ -- точно у зворотному порядку; з будь-якого пункту ▲ скасовує ▼;
  К2  13 пунктів на справжньому mainMenuItems[] (набір build-ukrainian): послідовність назв, як у брифі;
  К3  handleEvent(): ▲/▼ у плитках -- menuGridColumnStep() з фактичною кількістю пунктів, валкодер -- Increment/Decrement.
Мутанти: перевірки мусять ловити зламаний варіант.
"""
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_r139menugrid as r139    # noqa: E402

UI = r139.UI
INC = r139.INC
FAILS = []
N = [0]

# кількість пунктів -> номери (від 1) у порядку натискань ▼
WANT = {8:  [1, 5, 2, 6, 3, 7, 4, 8],
        9:  [1, 5, 2, 6, 3, 7, 4, 8, 9],
        12: [1, 5, 2, 6, 3, 7, 4, 8, 9, 10, 11, 12],
        13: [1, 5, 2, 6, 3, 7, 4, 8, 9, 13, 10, 11, 12]}

# порядок з брифа: Зона, Останні виклики, Канали, Параметри, Контакти, Супутники, Налаштування, SMS DMR, APRS, Тон-відгук, RCTL, Роумінг, Списки прийому
WANT_MENUS = ["MENU_ZONE_LIST", "MENU_LAST_HEARD", "MENU_CODEPLUG_CHANNELS", "MENU_RADIO_INFOS", "MENU_CONTACTS_MENU", "MENU_SATELLITE",
              "MENU_OPTIONS", "MENU_MESSAGES", "MENU_APRS_HUB", "MENU_TONE_REPLY", "MENU_RCTL_REMOTE", "MENU_ROAM", "MENU_RXGROUPS"]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def walk(header, n):
    """-> (обхід ▼, обхід ▲ -- по n натискань від першого пункту; чи ▲ скасовує ▼ з будь-якого) або None."""
    prog = ("#include <stdio.h>\n#include <stdint.h>\n" + header.replace("void uiUtilityRenderMenuStatus(void);", "") +
            "\nint main(void){ int n = N_ITEMS; for (int d = 1; d >= -1; d -= 2) { int i = 0; for (int k = 0; k < n; k++) { i = menuGridColumnStep(i, n, d);"
            " printf(\"%d \", i); } printf(\"\\n\"); }\n"
            "for (int i = 0; i < n; i++) { if ((menuGridColumnStep(menuGridColumnStep(i, n, 1), n, -1) != i) ||"
            " (menuGridColumnStep(menuGridColumnStep(i, n, -1), n, 1) != i)) { printf(\"0\\n\"); return 0; } }\n"
            "printf(\"1\\n\"); return 0; }\n").replace("N_ITEMS", str(n))
    out = r139.run_c(prog, r139.GRID_FLAGS)
    if out is None:
        return None
    down, up, inv = out.split("\n")[:3]
    return [int(v) for v in down.split()], [int(v) for v in up.split()], inv == "1"


def walk_ok(header, n):
    got = walk(header, n)
    if got is None:
        return False
    down, up, inv = got
    want = [v - 1 for v in WANT[n]]
    return down == want[1:] + want[:1] and up == want[::-1] and inv


def main_menu_ids():
    """ID пунктів головного меню в порядку mainMenuItems[] для прапорців build-ukrainian (що впливають на таблицю)."""
    ms = r139.rd(os.path.join(UI, "menuSystem.c"))
    a = ms.index("const menuItemNewData_t mainMenuItems[]")
    block = ms[a:ms.index("\n};", a) + 3]
    block = re.sub(r"\{[^{}]*?,\s*(MENU_\w+)\s*\},", r"ITEM \1", block)
    flags = ("ENABLE_AES", "ENABLE_DMR_DATA", "ENABLE_CALL_REPLAY", "APRS_RX", "CODEPLUG_MENU_ENABLED", "ENABLE_ROAM_RETRY",
             "RXGROUP_UI_ENABLED", "TONE_REPLY_ENABLED", "LANGUAGE_BUILD_UKRAINIAN", "HAS_GPS", "FORK_NO_GPS_MENU")
    r = subprocess.run(["gcc", "-E", "-P", "-x", "c", "-", *("-D" + f for f in flags)], input=block, capture_output=True, text=True)
    return re.findall(r"ITEM (MENU_\w+)", r.stdout)


def main():
    h = r139.rd(os.path.join(INC, "user_interface", "menu_grid.h"))
    for n in sorted(WANT):
        check(walk_ok(h, n), "К1: %d пунктів -- ▼ %s, ▲ у зворотному порядку: %s" % (n, WANT[n], walk(h, n)))
    for title, old, new in (("по рядах", "((cell % MENU_GRID_COLUMNS) * MENU_GRID_ROWS) + (cell / MENU_GRID_COLUMNS)", "cell"),
                            ("порожні комірки не пропускаються", "while (target >= numItems);", "while (0);"),
                            ("без переходу через край", "pos = (pos + dir + slots) % slots;", "pos = (pos + dir + slots) % MENU_GRID_PER_PAGE;")):
        check(old in h and not all(walk_ok(h.replace(old, new), n) for n in WANT), "К1: мутант «%s» -- ловиться" % title)

    ids = main_menu_ids()
    check(len(ids) == 13, "К2: у головному меню build-ukrainian 13 пунктів: %s" % ids)
    if len(ids) == 13:
        check([ids[v - 1] for v in WANT[13]] == WANT_MENUS, "К2: порядок ▼ по пунктах: %s" % [ids[v - 1] for v in WANT[13]])

    fn = r139.function_text(r139.rd(os.path.join(UI, "menuDisplayMenuList.c")), "static void handleEvent(uiEvent_t *ev)\n{")
    check("menuGridColumnStep(menuDataGlobal.currentItemIndex, menuDataGlobal.numItems, (KEYCHECK_PRESS(ev->keys, KEY_DOWN) ? 1 : -1))" in fn,
          "К3: ▲/▼ у плитках -- menuGridColumnStep() з фактичною кількістю пунктів")
    check("menuSystemMenuIncrement(" in fn and "menuSystemMenuDecrement(" in fn, "К3: валкодер -- по одному пункту (Increment/Decrement)")

    if FAILS:
        print("test_r146gridnav: ПРОВАЛ %d з %d" % (len(FAILS), N[0]))
        return 1
    print("test_r146gridnav: ПРОЙДЕНО %d перевірок" % N[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
