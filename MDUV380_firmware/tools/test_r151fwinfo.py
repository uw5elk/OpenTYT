#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R151-FWINFO (хост, без заліза): «Про прошивку» в українській збірці -- останній пункт «Параметрів» (екран menuRadioInfos), а не «Налаштувань».
  1  «Параметри» (UA): ▼ з останньої сторінки викликає menuFirmwareInfoOpenFromRadioInfos(); у НЕ-UA конфігурації такого виклику нема;
  2  «Налаштування» (UA): MENU_FIRMWARE_INFO нема (порядок решти перевіряє test_r91a); НЕ-UA без змін;
  3  «Про прошивку»: відкрите з «Параметрів» -- ▲ з першої сторінки повертає (menuSystemPopPreviousMenu), відпускання ▼, яким відкрили,
     не гортає сторінку; відкрите інакше (швидка клавіша) -- як раніше;
  4  мутанти: кожна перевірка ловить зламаний варіант;
  5  типова збірка (AES0) і AES1 без змін: коду й оголошення R151 у них нема (tools/default_build.sha256).
Запуск: python3 tools/test_r151fwinfo.py"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import check_menu_tables as cmt  # noqa: E402
import test_r91a as r91  # noqa: E402

UI = "application/source/user_interface/"
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ: " + m)


def down_opens_fwinfo(t):
    """У препроцесованому menuRadioInfos.c: гілка KEY_DOWN, коли сторінки скінчились (else після displayMode < NUM-1), відкриває «Про прошивку»."""
    m = re.search(r"if\s*\(\s*displayMode\s*<\s*\(\s*\w+\s*-\s*1\s*\)\s*\)\s*\{(.*?)\}\s*else\s*\{\s*menuFirmwareInfoOpenFromRadioInfos\s*\(\s*\)\s*;\s*\}", t, re.S)
    return bool(m)


def fw_logic_ok(src):
    """Вихідний текст menuFirmwareInfoScreen.c: прапорці, повернення ▲ з першої сторінки, пропуск відпускання ▼."""
    ok_open = re.search(r"void menuFirmwareInfoOpenFromRadioInfos\(void\)\s*\{[^}]*fromRadioInfosPending\s*=\s*true;[^}]*menuSystemPushNewMenu\(MENU_FIRMWARE_INFO\);", src, re.S)
    ok_first = re.search(r"fromRadioInfos\s*=\s*fromRadioInfosPending;\s*skipDownRelease\s*=\s*fromRadioInfosPending;\s*fromRadioInfosPending\s*=\s*false;", src)
    ok_up = re.search(r"else if \(fromRadioInfos\)\s*\{[^}]*menuSystemPopPreviousMenu\(\);", src, re.S)
    ok_down = re.search(r"if \(skipDownRelease && \(ev->keys\.key == KEY_DOWN\)\)\s*\{\s*skipDownRelease = false;[^}]*break;", src, re.S)
    return bool(ok_open and ok_first and ok_up and ok_down)


def main():
    incs, cfgs = cmt.load_configs(FW)
    cf = dict(cfgs)
    for name in ("R44", "FULLUSER"):
        t = r91.pp(incs, cf[name], UI + "menuRadioInfos.c")
        check(t is not None, "%s: menuRadioInfos.c препроцесується" % name)
        if t is None:
            continue
        check(down_opens_fwinfo(t), "%s: ▼ з останньої сторінки «Параметрів» відкриває «Про прошивку»" % name)
        check(not down_opens_fwinfo(t.replace("menuFirmwareInfoOpenFromRadioInfos();", ";")), "мутант: виклик прибрано -- ловиться")
        o = r91.pp(incs, cf[name], UI + "menuSystem.c")
        opt = r91.table(o, "optionsMenuItems") if o else None
        check(opt is not None and "MENU_FIRMWARE_INFO" not in opt, "%s: у «Налаштуваннях» «Про прошивку» нема" % name)
        check(not (opt is not None and "MENU_FIRMWARE_INFO" not in (opt + ["MENU_FIRMWARE_INFO"])), "мутант: пункт лишився -- ловиться")
    t = r91.pp(incs, cf["AES0"], UI + "menuRadioInfos.c")
    check(t is not None and "menuFirmwareInfoOpenFromRadioInfos();" not in t and not down_opens_fwinfo(t), "AES0 (не-UA): «Параметри» без змін (виклику нема)")
    src = r91.rd(os.path.join(FW, UI, "menuFirmwareInfoScreen.c"))
    check(fw_logic_ok(src), "«Про прошивку»: повернення ▲ у «Параметри» і пропуск відпускання ▼")
    check(not fw_logic_ok(src.replace("else if (fromRadioInfos)", "else if (false)")), "мутант: ▲ не повертає -- ловиться")
    check(not fw_logic_ok(src.replace("skipDownRelease = fromRadioInfosPending;", "skipDownRelease = false;")), "мутант: відпускання ▼ гортає -- ловиться")
    h = r91.rd(os.path.join(FW, "application/include/user_interface/menuSystem.h"))
    check("void menuFirmwareInfoOpenFromRadioInfos(void);" in h, "оголошення в menuSystem.h")
    # 5: типова збірка (і будь-яка не-UA) БЕЗ змін -- CLAUDE.md, tools/default_build.sha256 (check_default_build): уся логіка R151 лише під
    # LANGUAGE_BUILD_UKRAINIAN. Раніше екран «Про прошивку» мінявся безумовно -- контрольна сума типової збірки розійшлась.
    marks = ("fromRadioInfos", "skipDownRelease", "menuFirmwareInfoOpenFromRadioInfos")
    def clean(txt):
        return txt is not None and not any(m in txt for m in marks)
    for name in ("AES0", "AES1"):
        fi = r91.pp(incs, cf[name], UI + "menuFirmwareInfoScreen.c")
        check(clean(fi), "%s (не-UA): екран «Про прошивку» без коду R151 -- типова збірка без змін" % name)
        ms = r91.pp(incs, cf[name], UI + "menuSystem.c")
        check(clean(ms), "%s (не-UA): menuSystem.h без оголошення R151 (токени типової збірки ті самі)" % name)
    fu = r91.pp(incs, cf["UA"], UI + "menuFirmwareInfoScreen.c")
    check(fu is not None and all(m in fu for m in marks), "UA: код R151 у екрані «Про прошивку» є")
    check(not clean(fu), "мутант: код без умови LANGUAGE_BUILD_UKRAINIAN -- ловиться")
    if FAILS:
        print("test_r151fwinfo: ПРОВАЛІВ: %d (з %d перевірок)" % (len(FAILS), N[0]))
        return 1
    print("test_r151fwinfo: усе гаразд (%d перевірок)" % N[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
