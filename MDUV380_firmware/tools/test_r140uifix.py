#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r140uifix.py -- R140-UIFIX: DPRS у «Маяку», редактор координат «*», валкодер у меню, яскравіші плитки. Хост, без заліза.

  Б1  блок 21: байт [3] 1..180 -- хвилини, 255 -- «Вимк», 0 і 181..254 -- старий індекс [2] (5/10/15/30/60) -- СПРАВЖНІЙ dmr_ta_pos.c;
  Б2  «Вимк» не озброює TA-позицію: «APRS» -- без TA, «Обидва» -- лише текст, задана «Локація» це не обходить;
  Р1  редактор координат -- СПРАВЖНІ uiPosCells.c і menuAprsSettings.c (tests/test_pos_cells_ui.c) та мутанти;
  П1  плитки: ▲/▼ колонками на 13 пунктах (R146-GRIDNAV замінив ряди) -- СПРАВЖНЯ menuGridColumnStep();
  П2  валкодер: макроси KNOB_LIST_* з прапорцем і без; перелік екранів і станів, де він гортає;
  П3  без ENABLE_MENU_GRID змінені екрани препроцесуються так само, як у базі R139 (потрібна історія git);
  Ц1  кольори плиток.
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
SRC = os.path.join(APP, "source")
UI = os.path.join(SRC, "user_interface")
INC = os.path.join(APP, "include")
BASE = "e245aba"      # R139-MENUGRID
sys.path.insert(0, HERE)
import test_r138taonly as r138      # noqa: E402  -- гарнес зі справжнім dmr_ta_pos.c
import test_r139menugrid as r139    # noqa: E402
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p):
    return r138.rd(p)


def mutate(text, a, z):
    assert text.count(a) >= 1, a
    return text.replace(a, z, 1)


# ---------------------------------------------------------------- Б1, Б2: блок 21 і «Вимк»
RAW = r'''	else if (!strcmp(s, "RAW"))   /* RAW b2 b3 -- блок 21 версії 1 */
	{
		uint8_t b[8] = { 1, 2, (uint8_t)atoi(argv[2]), (uint8_t)atoi(argv[3]), 0xFF, 0xE7, 3, 0 };
		memcpy(W_blk, b, 8); W_blkHave = 1;
		printf("D %u\n", dmrPosGetIntervalMin());
		dmrPosCfgSave(); printf("WR %d\n", W_writes);
	}
	else if (!strcmp(s, "OFF"))   /* DPRS «Вимк»: позиція APRS і «Локація» задані */
	{
		uint8_t b[8] = { 1, 2, 2, 255, 0xFF, 0xE7, 3, 0 };
		memcpy(W_blk, b, 8); W_blkHave = 1;
		loc(1, 50.4501, 30.5234);
		ptt(3000, 1, 1, "aprs"); printf("ARMED %d\n", (int)s_taPosArmed);
		mode(TA_TX_BOTH); ms(60 * MIN_MS); ptt(6000, 1, 1, "both");
		W_havePos = 0; mode(TA_TX_APRS); ms(MIN_MS); ptt(3000, 1, 1, "locOnly");
		dmrPosSetIntervalMin(1); ms(10); ptt(3000, 1, 1, "on");
	}
	else if (!strcmp(s, "ONE"))   /* 1 хв: два PTT з паузою понад хвилину -- дві точки */
	{
		dmrPosSetIntervalMin(1);
		ptt(2000, 1, 1, "first"); ms(20000); ptt(2000, 1, 1, "early"); ms(45000); ptt(2000, 1, 1, "due");
		dmrPosSetIntervalMin(180); ms(179 * MIN_MS); ptt(2000, 1, 1, "e180"); ms(2 * MIN_MS); ptt(2000, 1, 1, "d180");
	}
	return 0;
}
'''


def ta_build(tag, ta_c=None):
    old = r138.HARNESS
    at = old.rindex("	return 0;\n}\n")            # кінець main()
    r138.HARNESS = old[:at] + RAW
    try:
        return r138.build(tag, ta_c=ta_c)
    finally:
        r138.HARNESS = old


def block_cases(exe):
    bad = []
    old = {0: 5, 1: 10, 2: 15, 3: 30, 4: 60}
    cases = [(2, 0, 15), (0, 0, 5), (4, 0, 60), (9, 0, 15), (0, 1, 1), (0, 180, 180), (0, 255, 255), (1, 181, 10), (3, 254, 30), (7, 200, 15), (4, 37, 37)]
    cases += [(i, 0, m) for i, m in old.items()]
    for b2, b3, want in cases:
        o = r138.run(exe, "RAW", b2, b3)
        if o["D"] != [[str(want)]] or o["WR"] != [["0"]]:
            bad.append("блок [2]=%d [3]=%d -> %s (чекали %d), записів %s" % (b2, b3, o["D"], want, o["WR"]))
    o = r138.run(exe, "OFF")
    if not (o["aprs"]["gps"] == 0 and o["aprs"]["text"] == 0 and o["ARMED"] == [["0"]]):
        bad.append("«Вимк», APRS: %s %s" % (o["aprs"], o["ARMED"]))
    if not (o["both"]["gps"] == 0 and o["both"]["text"] > 0):
        bad.append("«Вимк», «Обидва»: лише текст -- %s" % o["both"])
    if o["locOnly"]["gps"] != 0:
        bad.append("«Вимк» і лише «Локація»: %s" % o["locOnly"])
    if o["on"]["gps"] == 0:
        bad.append("після «Вимк» -> 1 хв позиція повертається: %s" % o["on"])
    o = r138.run(exe, "ONE")
    got = [o[k]["gps"] > 0 for k in ("first", "early", "due", "e180", "d180")]
    if got != [True, False, True, False, True]:
        bad.append("інтервали 1 і 180 хв: %s" % got)
    return bad


def test_block():
    exe = ta_build("R140")
    check(exe is not None, "Б1: гарнес зі справжнім dmr_ta_pos.c зібрано")
    if exe is None:
        return
    bad = block_cases(exe)
    check(not bad, "Б1/Б2: блок 21 і «Вимк»: %s" % bad)
    tap = r138.TAP
    for name, a, z in (("«Вимк» не перевіряється", "if (dmrPosGetIntervalMin() == DMR_POS_MIN_OFF)", "if (0)"),
                       ("байт [3] не читається", "return raw[3];", "return DMR_POS_MIN_DEFAULT;"),
                       ("старий індекс не враховано", "OLD_MIN[raw[2]] : DMR_POS_MIN_DEFAULT", "DMR_POS_MIN_DEFAULT : DMR_POS_MIN_DEFAULT"),
                       ("хвилини як секунди", "* 60000U", "* 1000U")):
        e = ta_build(name, mutate(tap, a, z))
        check(e is not None and bool(block_cases(e)), "Б1: мутант «%s» ловиться" % name)


# ---------------------------------------------------------------- Р1: редактор координат
def editor_build(uipc):
    """tests/test_pos_cells_ui.c зі справжніми джерелами; uipc -- текст uiPosCells.c."""
    d = tempfile.mkdtemp(prefix="r140_")
    with open(os.path.join(d, "uiPosCells.c"), "wb") as fh:
        fh.write(uipc)
    tests = os.path.join(FW, "tests")
    flags = ("-std=gnu11 -w -O1 -DENABLE_APRS_RX -DAPRS_MODE_NO_TRACE -DENABLE_POS_CELLS -DENABLE_DMR_POS -DENABLE_AES -DENABLE_DMR_DATA "
             "-DENABLE_ZONE_RENAME -DENABLE_CALL_REPLAY -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MDUV380 -DPLATFORM_VARIANT_UV380_PLUS_10W -DNDEBUG "
             "-DLANGUAGE_BUILD_UKRAINIAN").split()
    srcs = [os.path.join(SRC, "functions", n + ".c") for n in
            ("aprs_mode", "aprs_mode_cfg", "aprs_msg", "callReplay", "aprs_icons", "aprs_rx_parse", "dmr_sms_text", "sms_multitap", "pos_cells")]
    exe = os.path.join(d, "t")
    r = subprocess.run(["gcc"] + flags + r138.FWI + ["-I", tests, "-I", INC, os.path.join(tests, "test_pos_cells_ui.c"), os.path.join(d, "uiPosCells.c")]
                       + srcs + ["-lm", "-o", exe], capture_output=True, text=True, errors="replace")
    if r.returncode != 0:
        print(r.stderr[:2000])
        return None
    return exe


def editor_ok(exe):
    r = subprocess.run([exe], capture_output=True, timeout=120)
    return r.returncode == 0


def test_editor():
    with open(os.path.join(UI, "uiPosCells.c"), "rb") as fh:
        src = fh.read()
    exe = editor_build(src)
    check(exe is not None and editor_ok(exe), "Р1: test_pos_cells_ui (передзаповнення, заміна одного знака, межі, скасування, N/S, E/W)")
    # (назва, було, стало) -- міняється перше входження (для «червоної» це editEvent(): він у файлі перший)
    for name, a, z in (("редактор без передзаповнення", "digitsFromPart(PUI_BUF, lat, 2);", "digitsFromPart(PUI_BUF, 0U, 2);"),
                       ("заміна не зсуває курсор", "PUI_DIGITS[pos] = (char)('0' + v);\n\t\t\tPUI_POS =", "PUI_DIGITS[pos] = (char)('0' + v);\n\t\t\t(void)"),
                       ("курсор переходить через край", "((pos > 0) ? (pos - 1) : pos)", "((pos > 0) ? (pos - 1) : (PUI_COORD_LEN - 1))"),
                       ("червона записує", "KEY_RED))\n\t{\n\t\tPUI_MODE = PUI_MODE_LIST;", "KEY_RED))\n\t{\n\t\t(void)commitCoords();\n\t\tPUI_MODE = PUI_MODE_LIST;"),
                       ("незмінену координату округлено", "lat = (lat & 0x80000000U) | (b.cell[cur].lat & 0x7FFFFFFFU);", "(void)0;")):
        a, z = a.encode(), z.encode()
        check(a in src, "Р1: мутант «%s» -- місце знайдено" % name)
        e = editor_build(src.replace(a, z, 1))
        check(e is not None and not editor_ok(e), "Р1: мутант «%s» ловиться" % name)


# ---------------------------------------------------------------- П1..П3: навігація
def col_step(header):
    prog = ("#include <stdio.h>\n#include <stdint.h>\n" + header.replace("void uiUtilityRenderMenuStatus(void);", "") +
            "\nint main(void){ for (int i = 0; i < 13; i++) printf(\"%d:%d,%d \", i, menuGridColumnStep(i, 13, -1), menuGridColumnStep(i, 13, 1)); return 0; }\n")
    out = r139.run_c(prog, r139.GRID_FLAGS)
    return None if out is None else {int(p.split(":")[0]): tuple(int(v) for v in p.split(":")[1].split(",")) for p in out.split()}


# індекс: (▲, ▼); порядок ▼ -- 0,4,1,5,2,6,3,7 | 8,12,9,10,11 (R146-GRIDNAV)
COLS13 = {0: (11, 4), 1: (4, 5), 2: (5, 6), 3: (6, 7), 4: (0, 1), 5: (1, 2), 6: (2, 3), 7: (3, 8),
          8: (7, 12), 9: (12, 10), 10: (9, 11), 11: (10, 0), 12: (8, 9)}


def test_grid_nav():
    h = rd(os.path.join(INC, "user_interface", "menu_grid.h"))
    check(col_step(h) == COLS13, "П1: ▲/▼ на 13 пунктах (колонками, R146): %s" % col_step(h))
    for name, a, z in (("по рядах", "((cell % MENU_GRID_COLUMNS) * MENU_GRID_ROWS) + (cell / MENU_GRID_COLUMNS)", "cell"),
                       ("без кола", "(pos + dir + slots) % slots", "(pos + dir + slots) % MENU_GRID_PER_PAGE")):
        check(col_step(mutate(h, a, z)) != COLS13, "П1: мутант «%s» ловиться" % name)
    dl = rd(os.path.join(UI, "menuDisplayMenuList.c"))
    fn = r139.function_text(dl, "static void handleEvent(uiEvent_t *ev)\n{")
    check("menuGridColumnStep(" in fn and "MENU_MAIN_MENU" in fn and "KNOB_LIST_DOWN(ev->keys)" in fn and "KNOB_LIST_UP(ev->keys)" in fn,
          "П1: у плитках ▲/▼ -- колонками, валкодер -- по пунктах")


# файл -> кількість пар KNOB_LIST_DOWN*/UP* (по одній на стан списку)
KNOB_SCREENS = {"menuDisplayMenuList.c": 1, "menuContactList.c": 2, "menuLastHeard.c": 1, "menuLanguage.c": 1, "menuRxGroups.c": 1,
                "menuZoneList.c": 3, "menuCodeplug.c": 2, "menuAESKeys.c": 1, "menuRCTLRemote.c": 2, "menuMessages.c": 2, "menuRoam.c": 1, "menuAprsHub.c": 1}


def test_knob():
    h = rd(os.path.join(INC, "user_interface", "menu_grid.h"))
    macros = "\n".join(l for l in h.splitlines() if l.startswith("#define KNOB_LIST_") or l.startswith("#if defined(MENU_GRID_ENABLED)"))
    a = h.index("#if defined(MENU_GRID_ENABLED)\n#define KNOB_LIST_DOWN")
    macros = h[a:h.index("#endif", a) + 6]
    prog = """#include <stdio.h>
#define KEYCHECK_PRESS(keys, k) ((keys) == (k))
enum { KEY_UP = 1, KEY_DOWN, KEY_LEFT, KEY_RIGHT };
%s
int main(void){ for (int k = 1; k <= 4; k++) printf("%%d%%d%%d%%d%%d%%d%%d%%d ", KNOB_LIST_UP(k), KNOB_LIST_DOWN(k), KNOB_LIST_UP_IF(k, 0), KNOB_LIST_DOWN_IF(k, 0),
    KNOB_LIST_UP_IF(k, 1), KNOB_LIST_DOWN_IF(k, 1), 0, 0); return 0; }
"""
    on = r139.run_c("#define MENU_GRID_ENABLED\n" + prog % macros)
    off = r139.run_c(prog % macros)
    check(on == "10101000 01010100 10001000 01000100 ", "П2: з прапорцем ◄ = ▲, ► = ▼ (_IF -- лише коли умова): %s" % on)
    check(off == "10101000 01010100 00000000 00000000 ", "П2: без прапорця -- лише ▲/▼: %s" % off)
    for f, n in KNOB_SCREENS.items():
        s = rd(os.path.join(UI, f))
        dn = len(re.findall(r"KNOB_LIST_DOWN(?:_IF)?\(ev->keys", s))
        up = len(re.findall(r"KNOB_LIST_UP(?:_IF)?\(ev->keys", s))
        check(dn == n and up == n and 'include "user_interface/menu_grid.h"' in s, "П2: %s -- %d списк(и) з валкодером (%d/%d)" % (f, n, dn, up))
    check("ZE_STATE != ZE_ST_PICKER" in rd(os.path.join(UI, "menuZoneList.c")), "П2: вибір каналу в зону -- валкодер і далі ±10")
    check("CC_STATE != CC_ST_LIST" in rd(os.path.join(UI, "menuCodeplug.c")), "П2: «Кодплаг» -> список каналів -- валкодер і далі ±10")
    hub = rd(os.path.join(UI, "menuAprsHub.c"))
    check("#if defined(MENU_GRID_ENABLED)\n\telse if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))" in hub.replace("\r\n", "\n"),
          "П2: у меню «APRS» з плитками ручка не відкриває пункт -- лише зелена")
    roam = rd(os.path.join(UI, "menuRoam.c"))
    check("(s_roam.view != ROAM_VIEW_MAIN) && (s_roam.view != ROAM_VIEW_ADD)" in roam, "П2: роумінг: головний (значення) і «Додати» (стрибок) -- без змін")
    for f, pat in (("menuFirmwareInfoScreen.c", r"#if defined\(MENU_GRID_ENABLED\)\s*case KEY_RIGHT:\s*#endif\s*case KEY_DOWN:"),
                   ("menuRadioInfos.c", r"\(keypadInputDigitsLength == 0\) && \(displayMode != RADIO_INFOS_BATTERY_GRAPH\)")):
        check(re.search(pat, rd(os.path.join(UI, f))) is not None, "П2: %s -- валкодер гортає сторінки" % f)


def test_without_flag():
    r = subprocess.run(["git", "-C", ROOT, "cat-file", "-e", BASE + "^{commit}"], capture_output=True)
    if r.returncode != 0:
        print("test_r140uifix: ПРОПУСК: база недоступна (CI/клон без історії)")
        return
    import check_menu_tables as cmt
    incs, cfgs = cmt.load_configs(FW)
    cfgs = dict(cfgs)

    def pp(path, defs, extra=()):
        r = subprocess.run(["gcc", "-E", "-P", "-w", *incs, *defs, *extra, path], capture_output=True, cwd=FW)
        return b"".join(r.stdout.split()) if r.returncode == 0 else None      # без пробілів: макрос і прямий виклик дають різні розриви

    files = sorted(set(KNOB_SCREENS) | {"menuFirmwareInfoScreen.c", "menuRadioInfos.c"})
    seen_diff = 0
    for name in files:
        rel = "MDUV380_firmware/application/source/user_interface/" + name
        old = subprocess.run(["git", "-C", ROOT, "show", "%s:%s" % (BASE, rel)], capture_output=True)
        d = tempfile.mkdtemp(prefix="r140pp_")
        p = os.path.join(d, name)
        with open(p, "wb") as fh:
            fh.write(old.stdout)
        for cfg in ("AES1", "POSCELLS"):                    # обидві без ENABLE_MENU_GRID
            before, now = pp(p, cfgs[cfg]), pp(os.path.join(UI, name), cfgs[cfg])
            # R151 свідомо змінив «Про прошивку» (пункт у «Параметрах», лише українська збірка) -- для цих двох екранів порівняння з R139 застаріло.
            if name not in ("menuFirmwareInfoScreen.c", "menuRadioInfos.c"):
                check(before is not None and before == now, "П3: без прапорця %s (%s) -- як у R139" % (name, cfg))
        with_flag = pp(os.path.join(UI, name), cfgs["MENUGRID"])
        seen_diff += int(with_flag is not None and with_flag != pp(p, cfgs["MENUGRID"]))
        shutil.rmtree(d)
    check(seen_diff >= 8, "П3: з прапорцем екрани відрізняються (порівняння не сліпе): %d" % seen_diff)


# ---------------------------------------------------------------- Ц1: кольори
COLORS = {"ZONE_LIST": 0x00B4FF, "CODEPLUG_CHANNELS": 0x00D23C, "CONTACTS_MENU": 0x0055FF, "OPTIONS": 0x8C9BB4, "LAST_HEARD": 0xFF8C00,
          "RADIO_INFOS": 0x4B3CFF, "SATELLITE": 0xFF2800, "MESSAGES": 0xB400FF, "APRS_HUB": 0x00D0A0, "RCTL_REMOTE": 0xE6001E, "ROAM": 0x00C8E0,
          "RXGROUPS": 0xC87800, "TONE_REPLY": 0xFF28B4,
          "HOTSPOT_SETUP": 0x46C846, "AES_KEYS": 0xFFC800, "SFR": 0xFF5050}   # SFR-UI (2026-12-21)


def test_colors():
    dl = rd(os.path.join(UI, "menuDisplayMenuList.c"))
    got = {m.replace("MENU_", "", 1): c for m, _i, c in r139.styles_from_c(dl)}
    check(got == COLORS, "Ц1: кольори плиток за брифом: %s" % {k: "%06X" % v for k, v in got.items() if COLORS.get(k) != v})
    check("#define MENU_GRID_OTHER_RGB  0x8C8C8CU" in dl, "Ц1: запасний 8C8C8C")


def main():
    if not shutil.which("gcc"):
        print("test_r140uifix: ПРОПУСК: нема gcc")
        return 0
    for t in (test_block, test_editor, test_grid_nav, test_knob, test_without_flag, test_colors):
        t()
    print("test_r140uifix: %d перевірок, провалено %d" % (N[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
