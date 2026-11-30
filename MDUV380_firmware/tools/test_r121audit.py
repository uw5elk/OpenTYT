#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r121audit.py -- R121-AUDIT: правки рівня Р1.

А1  Конверт «D ✉ N» і замок AES: СПРАВЖНІ uiAesLockShown(), headerEnvelopeX(), msgEnvelopeWidth() з uiUtilities.c (хостовий gcc,
    заглушки меню). На всіх екранах, де замок малюється (канал, VFO, ПЕРЕДАЧА з каналу/VFO), правий край конверта + 2 px <= лівий
    край замка для 1, 9, 10, 99 непрочитаних; де не малюється (передача супутника, спектр, меню) -- конверт притиснутий до правого
    краю. Мутант «умова лише канал/VFO» (як до R121) -- ловиться (екран передачі).
А2  Спектр: конверти «D»/«A» у шапці не малюються (статика: лічильники обнуляються при isVFOSweepScanning).
А5  uiNotification.c: x3/y3 оголошені лише в гілці без APRS_RX (там, де їх використовує стокова голка).
А3  ini прошивальника: UTF-8 при записі (CPS, p_flash.py) і читання з запасним варіантом (кодування системи, latin-1) --
    шлях донора з кирилицею зберігається й читається; старий файл у cp1252 читається.
"""
import configparser
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
SRC = os.path.join(FW, "application", "source")
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def func(text, sig):
    a = text.index(sig + "\n{")
    b = text.index("\n}\n", a) + 3
    return text[a:b]


UU = open(os.path.join(SRC, "user_interface", "uiUtilities.c"), encoding="utf-8").read()
F_LOCK = func(UU, "bool uiAesLockShown(void)")
F_ENVX = func(UU, "static int16_t headerEnvelopeX(unsigned count)")
F_ENVW = func(UU, "static int16_t msgEnvelopeWidth(unsigned count)")
DEFS = "\n".join(l.split("//")[0] for l in UU.splitlines() if re.match(r"#define (MSG_ENV_\w+|UI_AES_PADLOCK_[WH]|UI_ICON_GAP)\s", l))

HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#define DISPLAY_SIZE_X 160
#define DISPLAY_Y_POS_BAR 10
enum { UI_CHANNEL_MODE = 1, UI_VFO_MODE, UI_TX_SCREEN, MENU_SATELLITE, MENU_MAIN, MENU_LAST_HEARD };
%(DEFS)s
static int CUR, PREV, SWEEP, AES;
static int menuSystemGetCurrentMenuNumber(void) { return CUR; }
static int menuSystemGetPreviousMenuNumber(void) { return PREV; }
static bool uiVFOModeSweepScanning(bool p) { (void)p; return SWEEP; }
static int uiChannelHasAesEnabled(void) { return AES; }
%(LOCK)s
%(ENVW)s
%(ENVX)s
int main(void)
{
	static const int scr[][3] = {   /* поточне, попереднє, спектр */
		{ UI_CHANNEL_MODE, MENU_MAIN, 0 }, { UI_VFO_MODE, MENU_MAIN, 0 }, { UI_TX_SCREEN, UI_CHANNEL_MODE, 0 }, { UI_TX_SCREEN, UI_VFO_MODE, 0 },
		{ UI_TX_SCREEN, MENU_SATELLITE, 0 }, { UI_VFO_MODE, MENU_MAIN, 1 }, { MENU_LAST_HEARD, UI_CHANNEL_MODE, 0 }, { MENU_SATELLITE, UI_CHANNEL_MODE, 0 } };
	static const unsigned cnt[] = { 1, 9, 10, 99 };
	for (unsigned s = 0; s < sizeof scr / sizeof scr[0]; s++)
		for (AES = 0; AES < 2; AES++)
			for (unsigned c = 0; c < 4; c++)
			{
				CUR = scr[s][0]; PREV = scr[s][1]; SWEEP = scr[s][2];
				int x = headerEnvelopeX(cnt[c]);
				printf("%%u %%d %%u %%d %%d %%d\n", s, AES, cnt[c], uiAesLockShown(), x, x + msgEnvelopeWidth(cnt[c]));
			}
	return 0;
}
'''


def run(lock):
    src = HARNESS % {"DEFS": DEFS, "LOCK": lock, "ENVW": F_ENVW, "ENVX": F_ENVX}
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "h.c")
        open(c, "w").write(src)
        r = subprocess.run(["gcc", "-std=gnu11", "-w", "-o", os.path.join(t, "h"), c], capture_output=True, text=True)
        if r.returncode != 0:
            check(False, "збірка harness: %s" % r.stderr[-600:])
            return None
        out = subprocess.run([os.path.join(t, "h")], capture_output=True, text=True, timeout=30).stdout
    return [tuple(int(v) for v in l.split()) for l in out.splitlines()]


LOCK_X = 160 - 10 - 3          # лівий край замка (uiDrawAesEnabledIcon: DISPLAY_SIZE_X - UI_AES_PADLOCK_W - 3)
EXPECT_LOCK = {0: True, 1: True, 2: True, 3: True, 4: False, 5: False, 6: False, 7: False}
NAMES = ["канал", "VFO", "передача з каналу", "передача з VFO", "передача супутника", "спектр VFO", "останні виклики", "супутники"]


def verdict(rows):
    bad = []
    for s, aes, cnt, lock, x, end in rows:
        want = bool(aes) and EXPECT_LOCK[s]
        if bool(lock) != want:
            bad.append("%s, ключ=%d: замок %s (очікувалось %s)" % (NAMES[s], aes, lock, want))
        if lock and (end + 2 > LOCK_X):
            bad.append("%s, %u непрочитаних: конверт x=%d..%d накладається на замок (x=%d)" % (NAMES[s], cnt, x, end - 1, LOCK_X))
        if (not lock) and (end != 160 - 2):
            bad.append("%s, %u непрочитаних: без замка конверт не притиснутий до правого краю (кінець %d)" % (NAMES[s], cnt, end))
        if x < 0:
            bad.append("%s: конверт за лівим краєм" % NAMES[s])
    return bad


rows = run(F_LOCK)
if rows is not None:
    check(len(rows) == 8 * 2 * 4, "А1: рядків %d" % len(rows))
    b = verdict(rows)
    check(not b, "А1: " + "; ".join(b[:5]))
    tx = [r for r in rows if r[0] == 2 and r[1] == 1 and r[2] == 99]
    if tx:
        print("А1: передача з каналу, ключ, 99 SMS: конверт x=%d..%d, замок x=%d..%d" % (tx[0][4], tx[0][5] - 1, LOCK_X, LOCK_X + 9))
    old = F_LOCK.replace("((menu == UI_CHANNEL_MODE) || (menu == UI_VFO_MODE) ||\n\t\t\t((menu == UI_TX_SCREEN) && (menuSystemGetPreviousMenuNumber() != MENU_SATELLITE)))",
                         "((menu == UI_CHANNEL_MODE) || (menu == UI_VFO_MODE))")
    check(old != F_LOCK, "А1: мутант підставлено")
    rm = run(old)
    # мутант: замок на екрані передачі малюється (стара умова його не бачить) -- перевіряємо проти справжнього малювання:
    # до R121 uiDrawAesEnabledIcon малював замок за uiChannelHasAesEnabled() на будь-якому екрані, що його кличе (у т.ч. передача)
    if rm is not None:
        ovl = [r for r in rm if r[0] in (2, 3) and r[1] == 1 and (r[5] + 2 > LOCK_X)]
        check(len(ovl) > 0, "А1: мутант «умова лише канал/VFO» НЕ піймано (на екрані передачі конверт мав би накласти замок)")

# А1 статика: обидва місця -- через спільну умову
check("if (uiAesLockShown())" in func(UU, "void uiDrawAesEnabledIcon(void)"), "А1: uiDrawAesEnabledIcon -- через uiAesLockShown()")
check("bool lockShown = uiAesLockShown();" in F_ENVX, "А1: headerEnvelopeX -- через uiAesLockShown()")
TX = open(os.path.join(SRC, "user_interface", "uiTxScreen.c"), encoding="utf-8").read()
check("uiChannelModeUpdateScreen(timeInSeconds);" in TX and "uiVFOModeUpdateScreen(timeInSeconds);" in TX,
      "А1: екран передачі перемальовує екран каналу/VFO (тому замок там є)")
# А2
check("int unread = (isVFOSweepScanning ? 0 : dmrSmsUnreadCount());" in UU and "(isVFOSweepScanning == false)) ? aprsMsgUnreadCount(ab) : 0U)" in UU,
      "А2: у спектрі конверти шапки не малюються")

# А5
UN = open(os.path.join(SRC, "user_interface", "uiNotification.c"), encoding="utf-8").read()
m5 = re.search(r"#if defined\(APRS_RX\)\n\t+int16_t x1, x2, y1, y2;[^\n]*\n#else\n\t+int16_t x1, x2, x3, y1, y2, y3;\n#endif", UN)
check(m5 is not None, "А5: x3/y3 лише в гілці без APRS_RX")

# А3: ini
sys.path.insert(0, HERE)
from cps_ui import common  # noqa: E402
with tempfile.TemporaryDirectory() as t:
    p = os.path.join(t, "x.ini")
    cfg = configparser.ConfigParser()
    cfg["GLOBAL"] = {"SourceSTM32Firmware": "C:\\Користувач\\донор.bin"}
    with open(p, "w", encoding="utf-8") as f:
        cfg.write(f)
    c2 = common.read_config(configparser.ConfigParser(), p)
    check(c2["GLOBAL"]["SourceSTM32Firmware"] == "C:\\Користувач\\донор.bin", "А3: кирилиця в UTF-8 читається")
    with open(p, "w", encoding="cp1252") as f:
        f.write("[GLOBAL]\nSourceSTM32Firmware = C:\\Benutzer\\d\xf6nor.bin\n")
    c3 = common.read_config(configparser.ConfigParser(), p)
    check(c3["GLOBAL"]["SourceSTM32Firmware"].endswith(".bin"), "А3: старий файл у cp1252 читається запасним шляхом")
    # файл від стокового CLI-прошивальника на Windows (кодування системи cp1251) з кирилицею -- читається правильно
    import locale
    with open(p, "w", encoding="cp1251") as f:
        f.write("[GLOBAL]\nSourceSTM32Firmware = C:\\Прошивки\\Ширяєв.bin\n")
    _gpe = locale.getpreferredencoding
    locale.getpreferredencoding = lambda do_setlocale=True: "cp1251"
    try:
        c4 = common.read_config(configparser.ConfigParser(), p)
    finally:
        locale.getpreferredencoding = _gpe
    check(c4["GLOBAL"]["SourceSTM32Firmware"] == "C:\\Прошивки\\Ширяєв.bin", "А3: файл у cp1251 (Windows, стоковий CLI) з кирилицею читається правильно")
PF = open(os.path.join(HERE, "cps_ui", "p_flash.py"), encoding="utf-8").read()
check('open(CONFIG_FILENAME, "w", encoding="utf-8")' in PF and "cfg.read(CONFIG_FILENAME)" not in PF, "А3: p_flash.py пише й читає ini в UTF-8")

print("test_r121audit: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
