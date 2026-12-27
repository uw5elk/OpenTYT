#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r125fix1.py -- R125-FIX1: S-метр у спектрі «Від–До», «VFO A/B» у налаштуваннях, українські підказки клавіш (Зел./Черв.).

СПРАВЖНІ функції з uiVFOMode.c (vfoSweepSmeterCode, vfoSweepDrawSmeter, vfoSweepSmeterTick, vfoSweepSettingsDraw)
збираються хостовим gcc із заглушками екрана/приймача; сценарій іде через stdin.

Ф1  код S за dBm -- зі стокових порогів SMETER_* (без власних чисел): S0..S9, S9+10..S9+60, обмеження зверху й знизу.
Ф2  vfoSweepDrawSmeter: лише «Від–До»; порожньо без сигналу; «S7», «S9», «S9+10».. на місці частоти VFO (DISPLAY_Y_POS_TX_FREQ).
Ф3  vfoSweepSmeterTick: лише слухаючи в «Від–До»; середнє за період, не частіше разу на VFO_SWEEP_SM_PERIOD_MS; без зайвих перемальовувань.
Ф4  екран спектра: у «Від–До» велика частота VFO не малюється (структура updateScreen), S-рядок гаситься в кінці прослуховування.
Ф5  налаштування: угорі «VFO A»/«VFO B» за currentVFONumber; підказка -- SPS_HINT (українська: «Зел.:зберегти Черв.:назад»).
Ф6  українські *_ua.h: жодного GRN/GREEN/RED у рядках; усі підказки <= 26 символів (FONT_SIZE_1, 160 px); контрольні рядки.
Ф7  menuAESKeys.c: підказки -- через AESK_HEX_HINT*, українські в aeskeys_ua.h, англійські лишились; англійські файли не чіпані.
Ф8  RAM: нових масивів немає (лише скаляри блока R125-FIX1).
Мутанти ловляться.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import glob

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
SRC = os.path.join(FW, "application", "source")
INC = os.path.join(FW, "application", "include")
LANG = os.path.join(INC, "user_interface", "languages")
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p, enc="utf-8"):
    with open(p, encoding=enc) as f:
        return f.read()


def func(text, sig):
    a = text.index(sig + "\n{")
    b = text.index("\n}\n", a) + 3
    return text[a:b]


VFO = rd(os.path.join(SRC, "user_interface", "uiVFOMode.c"))
GLOB = rd(os.path.join(INC, "user_interface", "uiGlobals.h"))

SIG_CODE = "static int8_t vfoSweepSmeterCode(int dbm)"
SIG_DRAW = "static void vfoSweepDrawSmeter(bool clear, bool render)"
SIG_TICK = "static void vfoSweepSmeterTick(void)"
SIG_SET = "static void vfoSweepSettingsDraw(void)"
SIG_ROW = "static void vfoSweepSettingsRow(uint8_t i, int16_t y, bool focused, const char *buffer)"   # рядок зі значками (2026-12-27)
F = {s: func(VFO, s) for s in (SIG_CODE, SIG_DRAW, SIG_TICK, SIG_SET, SIG_ROW)}

a = VFO.index("// R125-FIX1: S-метр сигналу, що слухаємо")
b = VFO.index("static uint16_t vfoSweepSmCnt = 0;\n") + len("static uint16_t vfoSweepSmCnt = 0;\n")
SMVARS = VFO[a:b]
SMETER_DEFS = "\n".join(l for l in GLOB.splitlines() if re.match(r"#define SMETER_S(\d|9_\d)+\s", l))
SETDEFS = "\n".join(l.split("//")[0] for l in VFO.splitlines()
                    if re.match(r"#define VFO_SWEEP_SET_(TITLE_Y|ITEM_Y|HINT_Y|ROWS)\s", l)) \
    + "\n#define VFO_SWEEP_SET_NUM 5"

HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include "user_interface/languages/spectrum_ua.h"
#include "user_interface/spectrum_icons.h"
#define SCREEN_LINE_BUFFER_SIZE 17
#define VFO_SWEEP_SET_MODE 0
#define VFO_SWEEP_SET_FROM 1
#define VFO_SWEEP_SET_TO 2
static bool vfoSweepSetRange = false;
#define DISPLAY_SIZE_X 160
#define DISPLAY_SIZE_Y 128
#define DISPLAY_Y_POS_TX_FREQ 96
#define FONT_SIZE_3_HEIGHT 16
#define FONT_SIZE_1 1
#define FONT_SIZE_3 3
#define MENU_ENTRY_HEIGHT 16
#define DISPLAY_X_POS_MENU_OFFSET 0
#define DISPLAY_X_POS_MENU_TEXT_OFFSET 0
#define TEXT_ALIGN_LEFT 0
#define VFO_SWEEP_GRAPH_START_Y 10
%(SMETER)s
%(SETDEFS)s
enum { THEME_ITEM_BG, THEME_ITEM_FG_RX_FREQ, THEME_ITEM_FG_DECORATION, THEME_ITEM_FG_MENU_NAME, THEME_ITEM_BG_MENU_ITEM_SELECTED,
       THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_COLOUR_NONE, THEME_ITEM_BG_MENU_NAME };
typedef enum { RADIO_DEVICE_PRIMARY = 0 } RadioDevice_t;
struct { int currentVFONumber; } nonVolatileSettings;
static bool vfoSweepRangeActive = false, vfoSweepListening = false;
static uint8_t vfoSweepSetSel = 0;
static uint32_t nowMs = 0; static int rssiDbm = -129;
%(VARS)s
static uint32_t ticksGetMillis(void) { return nowMs; }
static int trxGetRSSIdBm(RadioDevice_t d) { (void)d; return rssiDbm; }
static char LOG[4096]; static int LOGN = 0;
#define LOGF(...) (LOGN += snprintf(LOG + LOGN, sizeof(LOG) - LOGN, __VA_ARGS__))
static void displayFillRect(int x, int y, int w, int h, bool inv) { LOGF("F %%d %%d\n", y, h); }
static void displayFillRoundRect(int x, int y, int w, int h, int r, bool inv) { }
static void displayPrintCentered(int y, const char *t, int f) { LOGF("C %%d %%s\n", y, t); }
static void displayPrintCore(int x, int y, const char *t, int f, int a, bool i) { LOGF("P %%d %%s\n", y, t); }
static void displayDrawXBitmap(int x, int y, const uint8_t *b, int w, int h, bool i) { LOGF("X %%d %%d\n", x, y); }
static void displayRenderRows(int a, int b) { LOGF("R %%d %%d\n", a, b); }
static void displayThemeApply(int a, int b) { }
static void displayThemeResetToDefault(void) { }
static void vfoSweepSettingsItemText(uint8_t i, char *b) { snprintf(b, SCREEN_LINE_BUFFER_SIZE, "item%%d", i); }
%(FUNCS)s
static void dump(void) { LOG[LOGN] = 0; fputs(LOG, stdout); printf("state %%d %%d %%d\n", vfoSweepSmCode, vfoSweepSmCnt, (int)vfoSweepSmSum); fputs("--\n", stdout); LOGN = 0; }
int main(void)
{
	char cmd[32]; int v;
	while (scanf("%%31s", cmd) == 1)
	{
		if (!strcmp(cmd, "code")) { scanf("%%d", &v); printf("code %%d\n", vfoSweepSmeterCode(v)); }
		else if (!strcmp(cmd, "range")) { scanf("%%d", &v); vfoSweepRangeActive = v; }
		else if (!strcmp(cmd, "listen")) { scanf("%%d", &v); vfoSweepListening = v; }
		else if (!strcmp(cmd, "smcode")) { scanf("%%d", &v); vfoSweepSmCode = v; }
		else if (!strcmp(cmd, "next")) { scanf("%%d", &v); vfoSweepSmNextMs = v; }
		else if (!strcmp(cmd, "now")) { scanf("%%d", &v); nowMs = v; }
		else if (!strcmp(cmd, "rssi")) { scanf("%%d", &v); rssiDbm = v; }
		else if (!strcmp(cmd, "vfo")) { scanf("%%d", &v); nonVolatileSettings.currentVFONumber = v; }
		else if (!strcmp(cmd, "tick")) { vfoSweepSmeterTick(); }
		else if (!strcmp(cmd, "draw")) { int c, r; scanf("%%d %%d", &c, &r); vfoSweepDrawSmeter(c, r); }
		else if (!strcmp(cmd, "settings")) { vfoSweepSettingsDraw(); }
		else if (!strcmp(cmd, "dump")) { dump(); }
	}
	return 0;
}
'''


def build(funcs):
    t = tempfile.mkdtemp()
    c = os.path.join(t, "h.c")
    src = HARNESS % {"SMETER": SMETER_DEFS, "SETDEFS": SETDEFS, "VARS": SMVARS,
                     "FUNCS": funcs[SIG_CODE] + "\n" + funcs[SIG_DRAW] + "\n" + funcs[SIG_TICK] + "\n" + funcs[SIG_ROW] + "\n" + funcs[SIG_SET]}
    with open(c, "w", encoding="cp1251", errors="replace") as f:
        f.write(src)
    r = subprocess.run(["gcc", "-std=gnu11", "-w", "-I", INC, "-o", os.path.join(t, "h"), c], capture_output=True)
    if r.returncode != 0:
        return None, t, r.stderr.decode("utf-8", "replace")
    return os.path.join(t, "h"), t, ""


def run(exe, script):
    r = subprocess.run([exe], input=script.encode("utf-8"), capture_output=True, timeout=30)
    return r.stdout.decode("cp1251", "replace")


def scenario(exe):
    """Повертає словник результатів сценаріїв (для справжніх функцій і мутантів)."""
    out = {}
    # Ф1 -- коди
    dbms = [-150, -129, -128, -125, -101, -97, -94, -93, -84, -83, -73, -63, -53, -43, -33, -20, 0]
    o = run(exe, " ".join("code %d" % d for d in dbms))
    out["codes"] = [int(x.split()[1]) for x in o.split("\n") if x.startswith("code ")]
    # Ф2 -- малювання
    def draw(rng, code, clear=0, render=1):
        s = "range %d smcode %d draw %d %d dump" % (rng, code, clear, render)
        return run(exe, s)
    out["draw_off"] = draw(0, 7)
    out["draw_none"] = draw(1, -1)
    out["draw7"] = draw(1, 7)
    out["draw9"] = draw(1, 9)
    out["draw10"] = draw(1, 10)
    out["draw12"] = draw(1, 12)
    out["draw15"] = draw(1, 15)
    out["draw_clear"] = draw(1, 7, clear=1)
    out["draw_norender"] = draw(1, 7, render=0)
    # Ф3 -- тік
    out["tick_norange"] = run(exe, "range 0 listen 1 now 1000 next 1000 rssi -100 tick dump")
    out["tick_nolisten"] = run(exe, "range 1 listen 0 smcode -1 now 1000 next 1000 rssi -100 tick dump")
    # перший тік -- одразу; другий у межах періоду -- без; третій після періоду -- середнє (-100 + -60)/2 = -80 -> S9+10
    out["tick_seq"] = run(exe, "range 1 listen 1 smcode -1 now 1000 next 1000 rssi -100 tick dump "
                               "now 1100 rssi -60 tick dump now 1300 rssi -100 tick dump "
                               "now 1700 rssi -80 tick dump now 1800 rssi -100 tick dump")
    # Ф5 -- налаштування
    out["set_a"] = run(exe, "vfo 0 settings dump")
    out["set_b"] = run(exe, "vfo 1 settings dump")
    return out


def judge(o, tag):
    """Усі перевірки поведінки; tag -- префікс повідомлень (для мутантів повертаємо кількість провалів)."""
    bad = []

    def ok(c, m):
        if not c:
            bad.append(m)
    exp = [0, 0, 0, 1, 7, 8, 8, 9, 9, 10, 11, 12, 13, 14, 15, 15, 15]
    ok(o["codes"] == exp, "Ф1: коди S %r != %r" % (o["codes"], exp))
    ok("C " not in o["draw_off"], "Ф2: поза «Від–До» S-рядок не малюється: %r" % o["draw_off"])
    ok("F 96 16" in o["draw_none"] and "C " not in o["draw_none"], "Ф2: без сигналу -- порожній рядок (лише заливка): %r" % o["draw_none"])
    ok("C 96 S7\n" in o["draw7"], "Ф2: S7 на місці частоти VFO (y=96): %r" % o["draw7"])
    ok("C 96 S9\n" in o["draw9"], "Ф2: S9: %r" % o["draw9"])
    ok("C 96 S9+10\n" in o["draw10"], "Ф2: S9+10: %r" % o["draw10"])
    ok("C 96 S9+30\n" in o["draw12"], "Ф2: S9+30: %r" % o["draw12"])
    ok("C 96 S9+60\n" in o["draw15"], "Ф2: S9+60: %r" % o["draw15"])
    ok("C " not in o["draw_clear"] and "state -1" in o["draw_clear"], "Ф2: clear -- порожньо і код скинуто: %r" % o["draw_clear"])
    ok("R " in o["draw7"] and "R " not in o["draw_norender"], "Ф2: render керує перемальовуванням рядків")
    ok("C " not in o["tick_norange"] and "state -1 0 0" in o["tick_norange"], "Ф3: поза «Від–До» тік нічого не робить: %r" % o["tick_norange"])
    ok("C " not in o["tick_nolisten"] and "state -1 0 0" in o["tick_nolisten"], "Ф3: не слухаємо -- тік нічого не робить: %r" % o["tick_nolisten"])
    parts = o["tick_seq"].split("--\n")
    ok(len(parts) >= 6 and "C 96 S7\n" in parts[0], "Ф3: перший тік -- одразу S7 (-100 дБм): %r" % parts[:1])
    ok(len(parts) >= 6 and "C " not in parts[1] and "state 7 1 -60" in parts[1], "Ф3: у межах періоду -- без перемальовування, накопичується: %r" % parts[1:2])
    ok(len(parts) >= 6 and "C 96 S9+10\n" in parts[2], "Ф3: після періоду -- середнє (-60,-100) = -80 -> S9+10: %r" % parts[2:3])
    ok(len(parts) >= 6 and "C " not in parts[3], "Ф3: код не змінився -- без перемальовування: %r" % parts[3:4])
    ok(len(parts) >= 6 and "C " not in parts[4], "Ф3: у межах нового періоду -- без перемальовування: %r" % parts[4:5])
    ok("C 11 VFO A\n" in o["set_a"], "Ф5: VFO A при currentVFONumber=0: %r" % o["set_a"])
    ok("C 11 VFO B\n" in o["set_b"], "Ф5: VFO B при currentVFONumber=1: %r" % o["set_b"])
    ua_hint = "Зел.:зберегти Черв.:назад"
    ok(("C 120 " + ua_hint + "\n") in o["set_a"], "Ф5: підказка внизу -- «%s»: %r" % (ua_hint, o["set_a"]))
    ok("Налаштування" not in o["set_a"], "Ф5: назви екрана вгорі нема")
    return bad


# ---------------------------------------------------------------- хостова частина
if shutil.which("gcc") is None:
    print("test_r125fix1: ПРОПУСК хостової частини -- немає gcc")
    check(False, "gcc відсутній -- хостова частина не виконана")
else:
    exe, tmp, err = build(F)
    check(exe is not None, "збірка гарнесу: " + err[:400])
    if exe:
        res = scenario(exe)
        for m in judge(res, ""):
            check(False, m)
        check(True, "Ф1-Ф5: справжні функції відпрацювали")

        def mutant(name, sig, x, y):
            fm = dict(F)
            assert x in fm[sig], (name, "немає фрагмента для мутації")
            fm[sig] = fm[sig].replace(x, y, 1)
            e2, t2, er2 = build(fm)
            if e2 is None:
                check(False, "мутант %r не зібрався: %s" % (name, er2[:200]))
                return
            bad = judge(scenario(e2), name)
            check(len(bad) > 0, "мутант «%s» НЕ піймано" % name)
            shutil.rmtree(t2, ignore_errors=True)

        mutant("малює і поза «Від–До»", SIG_DRAW, "if (vfoSweepRangeActive == false)", "if (0)")
        mutant("тік без перевірки «Від–До»", SIG_TICK, "(vfoSweepRangeActive == false) || ", "")
        mutant("тік без перевірки прослуховування", SIG_TICK, " || (vfoSweepListening == false)", "")
        mutant("без періоду оновлення", SIG_TICK, "if (ticksGetMillis() >= vfoSweepSmNextMs)", "if (1)")
        mutant("миттєве значення замість середнього", SIG_TICK,
               "(int)(vfoSweepSmSum / (int32_t)vfoSweepSmCnt)", "trxGetRSSIdBm(RADIO_DEVICE_PRIMARY)")
        mutant("перемальовує і без зміни коду", SIG_TICK, "if (code != vfoSweepSmCode)", "if (1)")
        mutant("текст і без сигналу", SIG_DRAW, "if (vfoSweepSmCode != VFO_SWEEP_SM_NONE)", "if (1)")
        mutant("clear не скидає код", SIG_DRAW, "vfoSweepSmCode = VFO_SWEEP_SM_NONE;", ";")
        mutant("крок S не від стокових порогів", SIG_CODE, "(SMETER_S1 - SMETER_S0)", "5")
        mutant("S9+ без обмеження зверху", SIG_CODE, "((over > 6) ? 6 : over)", "over")
        mutant("шапка завжди VFO A", SIG_SET, "(char)('A' + nonVolatileSettings.currentVFONumber)", "'A'")
        shutil.rmtree(tmp, ignore_errors=True)

# ---------------------------------------------------------------- Ф1: без власної шкали
body = F[SIG_CODE]
check(not re.search(r"-\s*(129|125|93|83)\b", body), "Ф1: у vfoSweepSmeterCode нема власних числових порогів (лише SMETER_*)")
check("SMETER_S9_10" in body and "SMETER_S0" in body and "SMETER_S9" in body, "Ф1: функція користується SMETER_S0/S9/S9_10")
check(re.search(r"#define SMETER_S0\s+-129", GLOB) and re.search(r"#define SMETER_S9\s+-93", GLOB), "Ф1: стокова шкала SMETER_* не змінена")

# ---------------------------------------------------------------- Ф4: структура екрана спектра
def screen_ok(text):
    i = text.find("R125-FIX1: «Від–До» -- велика частота VFO нічого не означає")
    if i < 0:
        return False
    pre = text[max(0, i - 260):i]
    post = text[i:i + 700]
    return ("VFO_SCREEN_OPERATION_SWEEP) && vfoSweepRangeActive)" in pre and "vfoSweepDrawSmeter(false, false);" in post
            and "else" in post and "uiUtilityDisplayFrequency(" in post
            and post.index("else") < post.index("uiUtilityDisplayFrequency("))


check(screen_ok(VFO), "Ф4: у «Від–До» велика частота VFO не малюється (гілка if/else у uiVFOModeUpdateScreen)")
check(not screen_ok(VFO.replace("VFO_SCREEN_OPERATION_SWEEP) && vfoSweepRangeActive)", "VFO_SCREEN_OPERATION_SWEEP) && 1)")),
      "Ф4: мутант без перевірки «Від–До» у екрані НЕ піймано")
check(not screen_ok(VFO.replace("\t\t\t\t\t\telse\n#endif\n\t\t\t\t\t\t{\n\t\t\t\t\t\t\tuiUtilityDisplayFrequency(", "\t\t\t\t\t\t#endif\n\t\t\t\t\t\t{\n\t\t\t\t\t\t\tuiUtilityDisplayFrequency(")),
      "Ф4: мутант без else (частота малюється і в «Від–До») НЕ піймано")
sl = func(VFO, "static void vfoSweepStopListening(void)")
check("vfoSweepDrawSmeter(true, true);" in sl, "Ф4: кінець прослуховування гасить S-рядок")
lt = func(VFO, "static void vfoSweepListenTick(uint8_t level)")
_lt = lt.split("{", 1)[1].lstrip()
if _lt.startswith("bool hold = false;"):   # 2026-12-27: оголошення прапорця утримання -- перед викликами
    _lt = _lt[len("bool hold = false;"):].lstrip()
check(_lt.startswith("vfoSweepSmeterTick();"), "Ф4: тік прослуховування першим викликає vfoSweepSmeterTick")
st = func(VFO, "static void vfoSweepStartListening(uint32_t f)") + func(VFO, "static void vfoSweepListenFm(uint32_t f)")   # FM-прослуховування -- окремою функцією (2026-12-27)
check("vfoSweepSmCode = VFO_SWEEP_SM_NONE;" in st and "vfoSweepSmNextMs = ticksGetMillis();" in st,
      "Ф4: початок прослуховування скидає S-метр і показує з першого тіку")
init_i = VFO.index("vfoSweepNoiseColSum = 0;\n\tvfoSweepListenShownS = VFO_SWEEP_SHOWN_NONE;")
check("vfoSweepSmCode = VFO_SWEEP_SM_NONE;" in VFO[init_i:init_i + 400], "Ф4: sweepScanInit скидає S-метр")
check("#define SPS_TITLE" not in VFO and "SPS_TITLE" not in rd(os.path.join(LANG, "spectrum_ua.h"), "cp1251"), "Ф5: SPS_TITLE прибрано з обох місць")

# ---------------------------------------------------------------- Ф6: українські рядки
HINT_NAME = re.compile(r"HINT|FOOTER|CALL_KEYS|RESET|SPS_")
COLOR = re.compile(r"\b(GRN|GREEN|RED)\b")


def scan_lang(files):
    """(літерали з GRN/GREEN/RED, підказки довші за 26) для словника {ім'я: текст}."""
    left, long_ = [], []
    for name, text in files.items():
        for i, l in enumerate(text.split("\n"), 1):
            if l.lstrip().startswith(("*", "/*", "//")):
                continue
            code = l.split("/*")[0]
            for m in re.finditer(r'#define\s+(\w+)\s+"([^"]*)"', code):
                if COLOR.search(m.group(2)):
                    left.append("%s:%d %s" % (name, i, m.group(1)))
                if re.search(r"HINT|FOOTER|CALL_KEYS", m.group(1)) and len(m.group(2)) > 26:
                    long_.append("%s:%d %s (%d)" % (name, i, m.group(1), len(m.group(2))))
    return left, long_


UA = {os.path.basename(p): rd(p, "cp1251") for p in glob.glob(os.path.join(LANG, "*_ua.h"))}
check(len(UA) >= 15, "Ф6: знайдено *_ua.h: %d" % len(UA))
left, long_ = scan_lang(UA)
check(left == [], "Ф6: у *_ua.h лишились GRN/GREEN/RED: %r" % left)
check(long_ == [], "Ф6: підказки довші за 26 символів (FONT_SIZE_1): %r" % long_)
mut = dict(UA)
mut["messages_ua.h"] = UA["messages_ua.h"].replace('"Черв.:назад"', '"RED:назад"', 1)
check(scan_lang(mut)[0] != [], "Ф6: мутант (RED повернуто) НЕ піймано")
mut["aprsmsg_ua.h"] = UA["aprsmsg_ua.h"].replace('"Зел.:вибір Черв.:назад"', '"Зел.:вибір Черв.:назад і ще багато зайвого"', 1)
check(scan_lang(mut)[1] != [], "Ф6: мутант (задовга підказка) НЕ піймано")


def val(f, name):
    m = re.search(r'#define\s+%s\s+"([^"]*)"' % name, UA[f])
    return m.group(1) if m else None


EXP = [("messages_ua.h", "MSGS_HINT_BACK", "Черв.:назад"), ("messages_ua.h", "MSGS_HINT_SENT_ITEM", "SK2+Зел.:вид Зел.:ще раз"),
       ("messages_ua.h", "MSGS_HINT_YES_NO", "Зел. -- так, Черв. -- ні"), ("messages_ua.h", "MSGS_DG4_HINT", "U/D:гортати дов.Зел.:скид"),
       ("aprsmode_ua.h", "APRSM_V_RESET", "Зел."), ("aprsmode_ua.h", "APRSM_V_RESET_ASK", "Зел. ще раз!"),
       ("aprsmode_ua.h", "APRSM_G_RESET_ASK", "Скинути? Зел."), ("aprsmsg_ua.h", "APRSMSG_Q_HINT", "Зел.:так Черв.:ні"),
       ("aprsrx_ua.h", "APRSRX_HINT_LIST", "Зел.:картка #:діагн."), ("aprsprobe_ua.h", "APRSPROBE_FOOTER_SC2", "Зел. скин. Черв. вихід"),
       ("rctl_ua.h", "RCFG_HINT2", "Зел. зберегти  Черв. вихід"), ("rctl_ua.h", "RCTL_CALL_ALERT_HINT", "Зел.:виклик Черв.:закр"),
       ("wakediag_ua.h", "WAKE_HINT", "U/D:сеанс дов.Зел.:скид"), ("spectrum_ua.h", "SPS_HINT", "Зел.:зберегти Черв.:назад"),
       ("aeskeys_ua.h", "AESK_HEX_HINT2", "0-9 ввід  Зел.:зберегти"), ("aeskeys_ua.h", "AESK_HEX_HINT3", "Черв.:скасувати")]
for f, n, e in EXP:
    check(val(f, n) == e, "Ф6: %s.%s = %r, очікувалось %r" % (f, n, val(f, n), e))
# U/D, L/R, DN, ^v, <> не міняли
for f, n, frag in [("messages_ua.h", "MSGS_DG_HINT", "DN:"), ("messages_ua.h", "MSGS_DG_HINT2", "U/D"), ("aprsrx_ua.h", "APRSRX_PKT_HINT", "U/D:"),
                   ("aprsprobe_ua.h", "APRSPROBE_FOOTER1", "^v"), ("aprsprobe_ua.h", "APRSPROBE_FOOTER2", "<>"), ("aprsmode_ua.h", "APRSM_S_HINT_R", "<>:"),
                   ("aeskeys_ua.h", "AESK_HEX_HINT1", "U/D:0-F  L/R:")]:
    check(frag in (val(f, n) or ""), "Ф6: %s.%s зберіг %r" % (f, n, frag))

# ---------------------------------------------------------------- Ф7: menuAESKeys і англійські файли
AES = rd(os.path.join(SRC, "user_interface", "menuAESKeys.c"))
check(not re.search(r'displayPrintCentered\([^;"]*"[^"]*\b(GRN|RED|GREEN)\b', AES), "Ф7: menuAESKeys -- підказки не літералами з GRN/RED")
check(all(("displayPrintCentered(%d, AESK_HEX_HINT%d, FONT_SIZE_1);" % (y, k)) in AES for y, k in ((88, 1), (100, 2), (112, 3))),
      "Ф7: menuAESKeys друкує AESK_HEX_HINT1..3")
i = AES.index("#include \"user_interface/languages/aeskeys_ua.h\"   /* R96/А3")
blk = AES[i:i + 520]
check("#else" in blk and 'AESK_HEX_HINT2        "0-9 type  GRN:save"' in blk and 'AESK_HEX_HINT3        "RED:cancel"' in blk,
      "Ф7: англійський запасний варіант підказок AES лишився")
check(val("aeskeys_ua.h", "AESK_HEX_HINT1") and val("aeskeys_ua.h", "AESK_HEX_HINT3"), "Ф7: український варіант у aeskeys_ua.h")
for fn, frag in [("user_interface/menuMessages.c", '"GRN:to  RED:cancel"'), ("user_interface/menuRCTLRemote.c", '"GRN:send  RED:back"'),
                 ("user_interface/menuRCTLConfig.c", '"GRN save  RED cancel"'), ("user_interface/uiNotification.c", '"GRN:call RED:close"')]:
    check(frag in rd(os.path.join(SRC, fn)), "Ф7: англійський рядок %s у %s лишився" % (frag, fn))
check('#define SPS_HINT           "GRN save  RED back"' in VFO, "Ф7: англійський SPS_HINT у uiVFOMode.c лишився")

# ---------------------------------------------------------------- Ф8: RAM
decl = [l for l in VFO.splitlines() if re.match(r"static .*\bvfoSweepSm\w+", l) and "(" not in l]
check(len(decl) == 4 and all("[" not in l for l in decl), "Ф8: блок R125-FIX1 -- лише 4 скаляри, без масивів: %r" % decl)

print("test_r125fix1: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
