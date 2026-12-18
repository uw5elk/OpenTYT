# -*- coding: utf-8 -*-
"""test_r149quickgrid.py -- R149-QUICKGRID: швидке меню плитками 3x3 на SK1 + зелена (ENABLE_QUICK_GRID).

Перевірки за текстом коду (без рації):
  А  жоден пункт старих швидких меню (канал, VFO) не загубився: кожен або видимий у списку під цифрою 0, або прихований
     І має свою плитку (канал: «Канал -> VFO» -- 4, «Подв. прийом» -- 7, «Без репітера» лише в DMR -- 8;
     VFO: «VFO у новий кан.» -- 4, «Dual Watch» -- 7); «Roaming» -- прихований ще з R74
  Б  без прапорця все стокове: виклики UI_CHANNEL_QUICK_MENU / UI_VFO_QUICK_MENU у #else, винесені дії always_inline
  В  прапорець: Makefile, обидві українські збірки CI, syntax_check.sh; рядки quickgrid_ua.h у cp1251 і вміщуються в плитку
  Г  меню: MENU_QUICK_GRID останній перед NUM_MENU_ENTRIES, у таблицях menuSystem.c під тим самим #if
  Д  монітор з плитки: фіксація лише під QUICK_GRID_ENABLED, скидається на обох шляхах
  Е  мутанти: зламана перевірка А ловиться
  Ж  клавіші: справжні функції uiQuickGrid.c зібрані gcc на хості з моделлю стека меню / сканування / подвійного прийому;
     сценарії «Подв. прийом» (зелена, ручка, та сама цифра, червона, 0), «Копія» під час чергування, «Монітор», 0;
     мутанти (не зупиняє сканування, ручка на 7 без дії, повтор цифри не запускає дію) мають провалитися
  З  «Без звуку» зі списку під 0 показує той самий напис, що довга 0; «Подв. прийом» з плиток іде шляхом dualSetMode
Запуск: python3 tools/test_r149quickgrid.py"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
REPO = os.path.dirname(FW)
APP = os.path.join(FW, "application")
INC = os.path.join(APP, "include")
UI = os.path.join(APP, "source", "user_interface")

FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ: " + m)


def rd(p, enc="utf-8"):
    with open(p, encoding=enc) as f:
        return f.read()


SH = rd(os.path.join(INC, "user_interface", "menuSystem.h"))
SC = rd(os.path.join(UI, "menuSystem.c"))
CH = rd(os.path.join(UI, "uiChannelMode.c"))
VF = rd(os.path.join(UI, "uiVFOMode.c"))
UT = rd(os.path.join(UI, "uiUtilities.c"))
QG = rd(os.path.join(UI, "uiQuickGrid.c"))
QH = rd(os.path.join(INC, "user_interface", "quick_grid.h"))
MK = rd(os.path.join(FW, "Makefile"))
CI = rd(os.path.join(REPO, ".github", "workflows", "build.yml"))
SX = rd(os.path.join(FW, "tools", "syntax_check.sh"))


def enum_items(text, first):
    """Імена пунктів enum, що починається з `first` (усі гілки #if -- повний перелік для української UV380)."""
    i = text.index(first)
    body = text[i:text.index("};", i)]
    names = re.findall(r"^\s*((?:CH|VFO)_SCREEN_QUICK_MENU_[A-Z0-9_]+)", body, re.M)
    out = []
    for n in names:
        if n.startswith("NUM_"):
            continue
        if n not in out:
            out.append(n)
    return out


def hidden_set(src, fname):
    i = src.index(fname + "(int item)\n{")
    body = src[i:src.index("\n}\n", i)]
    return set(re.findall(r"item == ((?:CH|VFO)_SCREEN_QUICK_MENU_[A-Z0-9_]+)", body))


# які приховані пункти мають плитку (і на якій)
TILE_OF = {
    "CH_SCREEN_QUICK_MENU_COPY2VFO": "4",
    "CH_SCREEN_QUICK_MENU_DUAL_CHANNEL": "7",
    "CH_SCREEN_QUICK_MENU_TALKAROUND": "8 (DMR)",
    "VFO_SCREEN_QUICK_MENU_VFO_TO_NEW": "4",
    "VFO_SCREEN_QUICK_MENU_DUAL_SCAN": "7",
}
HIDDEN_BEFORE = {"CH_SCREEN_QUICK_MENU_ROAMING"}   # R74, стоково приховано


def check_no_loss(ch_items, vf_items, ch_hidden, vf_hidden, tag=""):
    lost = []
    for it in ch_items + vf_items:
        hid = it in ch_hidden or it in vf_hidden
        if hid and it not in TILE_OF and it not in HIDDEN_BEFORE:
            lost.append(it)
    return lost


# ---- Ж: справжні функції клавіш з uiQuickGrid.c на хості (gcc) з моделлю стека меню, сканування й подвійного прийому
NEED = ["uiQuickGridOpen", "qgDualShown", "qgDualApplyPending", "qgClose", "qgChange", "qgAction", "qgIsActionTile", "uiQuickGrid"]

PRE = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#define DUAL_CHANNEL_ENABLED 1
typedef int menuStatus_t;
#define MENU_STATUS_SUCCESS 0
enum { UI_CHANNEL_MODE = 1, UI_VFO_MODE, UI_CHANNEL_QUICK_MENU, UI_VFO_QUICK_MENU, MENU_QUICK_GRID };
enum { KEY_EVENT = 1, FUNCTION_EVENT = 2 };
enum { EV_PRESS = 1, EV_UP = 2 };
enum { KEY_GREEN = 200, KEY_RED, KEY_RIGHT, KEY_LEFT, KEY_UP, KEY_DOWN };
#define FUNC_REDRAW 99
typedef struct { int key, event; } keys_t;
typedef struct { keys_t keys; int events, function; bool hasEvent; } uiEvent_t;
#define KEYCHECK_SHORTUP(k, K) (((k).key == (K)) && ((k).event == EV_UP))
#define KEYCHECK_PRESS(k, K) (((k).key == (K)) && ((k).event == EV_PRESS))
#define KEYCHECK_SHORTUP_NUMBER(k) (((k).event == EV_UP) && ((k).key >= '0') && ((k).key <= '9'))
static const int MELODY_ERROR_BEEP_V = 1;
#define MELODY_ERROR_BEEP (&MELODY_ERROR_BEEP_V)
static char LOG[4096];
static void lg(const char *s) { strcat(LOG, s); strcat(LOG, " "); }
static int stk[8] = { UI_CHANNEL_MODE }; static int sp = 0;
static bool dcOn, scanActive;
menuStatus_t uiQuickGrid(uiEvent_t *ev, bool isFirstRun);
static int menuSystemGetCurrentMenuNumber(void) { return stk[sp]; }
static void menuSystemPushNewMenu(int m) { char b[32]; stk[++sp] = m; snprintf(b, 32, "push%d", m); lg(b); if (m == MENU_QUICK_GRID) { uiEvent_t e = { {0,0}, 0, 0, false }; uiQuickGrid(&e, true); } }
static void menuSystemPopPreviousMenu(void) { if (sp > 0) sp--; lg("pop"); }
static void menuSystemPopAllAndDisplayRootMenu(void) { sp = 0; lg("popall"); }
static void soundSetMelody(const int *m) { if (m == MELODY_ERROR_BEEP) lg("beep"); }
static void uiChannelModeStopScanning(void) { lg("stopscan"); scanActive = false; }
static void uiChannelModeQgDualSet(bool on) { lg(stk[sp] == UI_CHANNEL_MODE ? (on ? "dual1@ch" : "dual0@ch") : (on ? "dual1@WRONG" : "dual0@WRONG")); if (on != dcOn) { dcOn = on; lg("dualchanged"); } }
static void uiVFOModeQgDualStart(void) { lg(stk[sp] == UI_VFO_MODE ? "vfodual@vfo" : "vfodual@WRONG"); sp = 0; stk[0] = UI_CHANNEL_MODE; dcOn = true; }
static bool dcIsEnabled(void) { return dcOn; }
static bool uiChannelModeQgDualOnVfo(void) { return false; }
static void uiChannelModeQgCopyToVfo(void) { lg(scanActive ? "copy@SCANNING" : "copy"); sp = 0; stk[0] = UI_VFO_MODE; }
static void uiVFOModeQgNewChannel(void) { lg("newch"); }
static bool uiVFOModeQgTakeNewChannelHandled(void) { return false; }
static bool uiUtilityQgMonitorStart(void) { lg(stk[sp] == MENU_QUICK_GRID ? "mon@WRONG" : "mon"); return true; }
static void uiVFOModeQgTgStep(int d) { (void)d; lg("tg"); }
static void uiChannelModeQgTgStep(int d) { (void)d; lg("tg"); }
static bool qgIsDigital(void) { return false; }
static void qgPowerStep(int d) { (void)d; lg("power"); }
static void qgSquelchStep(int d) { (void)d; lg("sql"); }
static void qgToneStep(int d) { (void)d; lg("tone"); }
static void qgSlotToggle(void) { lg("slot"); }
static void qgWidthToggle(void) { lg("width"); }
static bool qgTalkaroundAvailable(void) { return true; }
static void qgTalkaroundToggle(void) { lg("talk"); }
static bool qgVoxAvailable(void) { return true; }
static void qgVoxToggle(void) { lg("vox"); }
static void qgBrightStep(int d) { (void)d; lg("bright"); }
static void qgDraw(void) { }
static void qgRefreshStatus(void) { }
'''

POST = r'''
static void key(int k, int e) { uiEvent_t ev = { { k, e }, KEY_EVENT, 0, true }; if (stk[sp] == MENU_QUICK_GRID) uiQuickGrid(&ev, false); else lg("lost"); }
static void up(int k) { key(k, EV_PRESS); key(k, EV_UP); }
static void knob(void) { key(KEY_RIGHT, EV_PRESS); }
static void run(const char *name, bool fromVfo, bool dual, bool scan, const char *keys)
{
	LOG[0] = 0; sp = 0; stk[0] = (fromVfo ? UI_VFO_MODE : UI_CHANNEL_MODE); dcOn = dual; scanActive = scan; qgSel = 0;
	uiQuickGridOpen(fromVfo);
	for (const char *p = keys; *p; p++)
	{
		switch (*p)
		{
			case 'G': up(KEY_GREEN); break;
			case 'R': up(KEY_RED); break;
			case 'K': knob(); break;
			default: up(*p); break;
		}
	}
	printf("%s|%s|top=%d dc=%d scan=%d\n", name, LOG, stk[sp], dcOn, scanActive);
}
int main(void)
{
	run("open_scan_ch", false, false, true, "");
	run("open_vfo", true, false, true, "");
	run("dual_green_on", false, false, false, "7G");
	run("dual_green_off", false, true, true, "7G");
	run("dual_77", false, false, false, "77");
	run("dual_knob_green", false, false, false, "7KG");
	run("dual_knob_red", false, false, false, "7KR");
	run("dual_knob2_green", false, false, false, "7KKG");
	run("dual_knob_0", false, false, false, "7K0");
	run("vfo_dual_green", true, false, false, "7G");
	run("vfo_dual_knob_0", true, false, false, "7K0");
	run("copy_green", false, true, true, "4G");
	run("copy_44", false, false, false, "44");
	run("copy_knob", false, false, false, "4K");
	run("mon_55", false, false, false, "55");
	run("mon_green", false, false, false, "5G");
	run("rest_0", false, false, false, "0");
	run("value_11", false, false, false, "11");
	run("power_knob_red", false, false, false, "1KR");
	return 0;
}
'''

EXPECT = {
    "open_scan_ch":     (lambda l, t: l.startswith("push5 stopscan") and t.endswith("scan=0"), "відкриття з каналу спершу зупиняє сканування / чергування, як стоковий список"),
    "open_vfo":         (lambda l, t: "stopscan" not in l and t.endswith("scan=1"), "з VFO -- як стоковий список VFO (не зупиняє)"),
    "dual_green_on":    (lambda l, t: l.endswith("pop dual1@ch dualchanged") and "dc=1" in t, "7, зелена: увімкнено вже на екрані каналу"),
    "dual_green_off":   (lambda l, t: l.endswith("pop dual0@ch dualchanged") and "dc=0" in t, "7, зелена при увімкненому: вимкнено"),
    "dual_77":          (lambda l, t: l.endswith("pop dual1@ch dualchanged") and "dc=1" in t, "7, 7: як зелена"),
    "dual_knob_green":  (lambda l, t: "beep" not in l and l.endswith("pop dual1@ch dualchanged") and "dc=1" in t, "7, ручка, зелена: без звуку помилки, увімкнено"),
    "dual_knob_red":    (lambda l, t: "beep" not in l and l.endswith("pop dual1@ch dualchanged") and "dc=1" in t, "7, ручка, червона: показане On застосовано при закритті"),
    "dual_knob2_green": (lambda l, t: "dualchanged" not in l and "dc=0" in t, "7, ручка двічі (знову Off), зелена: нічого не змінено"),
    "dual_knob_0":      (lambda l, t: l.endswith("pop dual1@ch dualchanged push3") and "top=3" in t, "7, ручка, 0: застосовано, далі список"),
    "vfo_dual_green":   (lambda l, t: l.endswith("pop vfodual@vfo"), "VFO: 7, зелена -- вмикання вже на екрані VFO"),
    "vfo_dual_knob_0":  (lambda l, t: l.endswith("pop vfodual@vfo") and "push4" not in l, "VFO: 7, ручка, 0 -- режим на екрані каналів, список VFO не відкривається"),
    "copy_green":       (lambda l, t: "copy" in l and "SCANNING" not in l and "top=2" in t, "4, зелена під час чергування: копія вже без сканування, екран VFO"),
    "copy_44":          (lambda l, t: l.endswith("copy"), "4, 4: копія"),
    "copy_knob":        (lambda l, t: l.endswith("beep") and "copy" not in l and "top=5" in t, "4, ручка: помилка, копії нема, плитки лишаються"),
    "mon_55":           (lambda l, t: l.endswith("pop mon"), "5, 5: монітор після закриття плиток"),
    "mon_green":        (lambda l, t: l.endswith("pop mon"), "5, зелена: монітор після закриття плиток"),
    "rest_0":           (lambda l, t: l.endswith("pop push3") and "top=3" in t, "0: список каналу"),
    "value_11":         (lambda l, t: "pop" not in l and "top=5" in t, "1, 1 на плитці-значенні: нічого не закриває"),
    "power_knob_red":   (lambda l, t: l.endswith("power pop") and "dual" not in l, "1, ручка, червона: потужність, закрито, подвійний прийом не чіпали"),
}


def c_func(src, name):
    m = re.search(r"^((?:static )?[a-zA-Z_][^\n(]*\b%s\([^\n]*\))\n\{" % name, src, re.M)
    if m is None:
        return None
    i = src.index("{", m.end() - 1)
    depth = 0
    for j in range(i, len(src)):
        depth += {"{": 1, "}": -1}.get(src[j], 0)
        if depth == 0:
            return src[m.start():j + 1]
    return None


def keys_run(qg_src, cc="gcc"):
    """Повертає (словник сценарій -> (лог, хвіст), помилка або None)."""
    enum_line = re.search(r"enum \{ QG_T_POWER[^\n]*\n", qg_src).group(0)
    vars_ = re.search(r"static bool    qgFromVfo;\n(?:static [^\n]*\n)+", qg_src).group(0)
    bodies = []
    for n in NEED:
        b = c_func(qg_src, n)
        if b is None:
            return None, "функцію %s не знайдено" % n
        bodies.append(b)
    proto = "static bool qgAction(void);\nstatic bool qgIsActionTile(int t);\n"
    c = PRE + enum_line + vars_ + proto + "\n".join(bodies) + POST
    d = tempfile.mkdtemp(prefix="qgev")
    cf, exe = os.path.join(d, "qgev.c"), os.path.join(d, "qgev")
    with open(cf, "w", encoding="utf-8") as f:
        f.write(c)
    r = subprocess.run([cc, "-std=gnu11", "-Wall", "-Werror", "-Wno-unused-function", "-o", exe, cf], capture_output=True, text=True)
    if r.returncode != 0:
        return None, "gcc: " + r.stderr[:600]
    out = subprocess.run([exe], capture_output=True, text=True, timeout=20).stdout
    res = {}
    for line in out.splitlines():
        name, log, tail = line.split("|")
        res[name] = (log.strip(), tail)
    return res, None


def keys_failures(res):
    bad = []
    for name, (fn, msg) in EXPECT.items():
        if name not in res:
            bad.append((name, msg, "сценарію нема"))
        elif not fn(*res[name]):
            bad.append((name, msg, "%s | %s" % res[name]))
    return bad


def main():
    # ---- А
    ch_items = enum_items(SH, "CH_SCREEN_QUICK_MENU_COPY2VFO = 0")
    vf_items = enum_items(SH, "VFO_SCREEN_QUICK_MENU_VFO_A_B = 0")
    check(len(ch_items) >= 12, "А0: перелік пунктів швидкого меню каналу прочитано (%d)" % len(ch_items))
    check(len(vf_items) >= 13, "А0: перелік пунктів швидкого меню VFO прочитано (%d)" % len(vf_items))
    ch_hidden = hidden_set(CH, "bool uiChannelModeQgListItemHidden")
    vf_hidden = hidden_set(VF, "bool uiVFOModeQgListItemHidden")
    check(ch_hidden == {"CH_SCREEN_QUICK_MENU_ROAMING", "CH_SCREEN_QUICK_MENU_DUAL_CHANNEL", "CH_SCREEN_QUICK_MENU_COPY2VFO",
                        "CH_SCREEN_QUICK_MENU_TALKAROUND"}, "А1: у списку каналу приховано рівно Roaming, Канал->VFO, Подв. прийом, Без репітера: %s" % sorted(ch_hidden))
    check(vf_hidden == {"VFO_SCREEN_QUICK_MENU_VFO_TO_NEW", "VFO_SCREEN_QUICK_MENU_DUAL_SCAN"},
          "А2: у списку VFO приховано рівно «VFO у новий кан.» і «Dual Watch»: %s" % sorted(vf_hidden))
    check(re.search(r"\(item == CH_SCREEN_QUICK_MENU_TALKAROUND\) && \(currentChannelData->chMode == RADIO_MODE_DIGITAL\)", CH) is not None,
          "А3: «Без репітера» приховано ЛИШЕ в DMR (у FM плитка 8 -- смуга, пункт лишається в списку)")
    check(re.search(r"#if defined\(DUAL_CHANNEL_ENABLED\)\n\t+\(item == CH_SCREEN_QUICK_MENU_DUAL_CHANNEL\)", CH) is not None and
          re.search(r"#if defined\(DUAL_CHANNEL_ENABLED\)\n\t+\(item == VFO_SCREEN_QUICK_MENU_DUAL_SCAN\)", VF) is not None,
          "А4: «Подв. прийом» / «Dual Watch» приховано лише там, де плитка 7 його вмикає (DUAL_CHANNEL_ENABLED)")
    lost = check_no_loss(ch_items, vf_items, ch_hidden, vf_hidden)
    check(lost == [], "А5: жоден пункт не загубився (прихований без плитки): %s" % lost)
    # плитки справді викликають ці дії
    check("uiChannelModeQgCopyToVfo();" in QG and "uiVFOModeQgNewChannel();" in QG, "А6: плитка 4 -- «Канал -> VFO» / «VFO у новий кан.»")
    check("uiVFOModeQgDualStart();" in QG and "uiChannelModeQgDualSet(" in QG, "А7: плитка 7 -- «Подвійний прийом»")
    check("qgTalkaroundToggle();" in QG and "uiDataGlobal.talkaround = !uiDataGlobal.talkaround;" in QG, "А8: плитка 8 у DMR -- «Без репітера»")
    check("menuSystemPushNewMenu(qgFromVfo ? UI_VFO_QUICK_MENU : UI_CHANNEL_QUICK_MENU);" in QG, "А9: цифра 0 -- стоковий список")
    # навігація списку не зупиняється на прихованих
    for src, fn, num, tag in ((CH, "uiChannelModeQgListItemHidden", "NUM_CH_SCREEN_QUICK_MENU_ITEMS", "канал"),
                              (VF, "uiVFOModeQgListItemHidden", "NUM_VFO_SCREEN_QUICK_MENU_ITEMS", "VFO")):
        check(len(re.findall(r"while \(%s\(menuDataGlobal\.currentItemIndex\)\)" % fn, src)) == 3,
              "А10 (%s): перший показ, ▼ і ▲ перестрибують приховані (3 цикли)" % tag)
        check(re.search(r"\} while \(%s\(idx\)\);" % fn, src) is not None, "А11 (%s): сусідні рядки списку теж пропускають приховані" % tag)

    # ---- Б
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+uiQuickGridOpen\(false\);[^\n]*\n#else\n\t+menuSystemPushNewMenu\(UI_CHANNEL_QUICK_MENU\);\n#endif", CH) is not None,
          "Б1: канал -- SK1 + зелена відкриває плитки, без прапорця стоковий список")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+uiQuickGridOpen\(true\);[^\n]*\n#else\n\t+menuSystemPushNewMenu\(UI_VFO_QUICK_MENU\);\n#endif", VF) is not None,
          "Б2: VFO -- SK1 + зелена відкриває плитки, без прапорця стоковий список")
    check("static inline __attribute__((always_inline)) void quickMenuCopyChannelToVfo(void)" in CH and
          "static inline __attribute__((always_inline)) void vfoQuickMenuNewChannelAsk(void)" in VF,
          "Б3: винесені дії -- always_inline (збірка без прапорця байт-у-байт та сама)")
    for src, tag in ((CH, "канал"), (VF, "VFO")):
        check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\tif \(menuSystemGetCurrentMenuNumber\(\) == MENU_QUICK_GRID\)\n\t\{\n\t\treturn;", src) is not None,
              "Б4 (%s): екран під плитками не перемальовується" % tag)
    check(QH.count("#if defined(ENABLE_QUICK_GRID) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380)") == 1,
          "Б5: QUICK_GRID_ENABLED -- лише українська UV380 з прапорцем")
    check(QG.index("#if defined(QUICK_GRID_ENABLED)") < QG.index("#include \"user_interface/uiGlobals.h\""), "Б6: uiQuickGrid.c без прапорця порожній")

    # ---- В
    check(re.search(r"ifeq \(\$\(ENABLE_QUICK_GRID\),1\)\nDEFS \+= -DENABLE_QUICK_GRID\nendif", MK) is not None, "В1: Makefile")
    check(CI.count("ENABLE_MENU_GRID=1 ENABLE_QUICK_GRID=1") == 2, "В2: обидві українські збірки CI (10 і 5 Вт)")
    check("DEFS_QUICKGRID=" in SX and " QUICKGRID " in SX and "QUICKGRID_5W" in SX, "В3: syntax_check.sh перевіряє конфігурації з прапорцем")
    raw = open(os.path.join(INC, "user_interface", "languages", "quickgrid_ua.h"), "rb").read()
    try:
        raw.decode("utf-8")
        is_utf8 = any(b >= 0x80 for b in raw)
    except UnicodeDecodeError:
        is_utf8 = False
    check(not is_utf8, "В4: quickgrid_ua.h у cp1251, не UTF-8")
    txt = raw.decode("cp1251")
    strs = dict(re.findall(r'#define\s+(QG_[A-Z_]+)\s+"([^"]*)"', txt))
    for k in ("QG_POWER", "QG_SQL", "QG_TG", "QG_TONE", "QG_SLOT", "QG_COPY", "QG_NEWCH", "QG_MON", "QG_VOX", "QG_DUAL", "QG_WIDTH",
              "QG_TALKAROUND", "QG_BRIGHT"):
        check(k in strs and len(strs[k]) <= 13, "В5: назва %s вміщується в нижній рядок поруч із «0 Інші» (13 знаків по 8 px): %r" % (k, strs.get(k)))
    for k in ("QG_ON", "QG_OFF", "QG_NA", "QG_NONE", "QG_COPY_VAL", "QG_NEWCH_VAL"):
        check(k in strs and len(strs[k]) <= 5, "В6: значення %s вміщується в плитку великим шрифтом (5 знаків по 8 px): %r" % (k, strs.get(k)))
    check("QG_REST" in strs and len(strs["QG_REST"]) <= 6, "В7: «0 Інші» вміщується праворуч у нижньому рядку")
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import quickgrid_icons_gen
    check(quickgrid_icons_gen.main(["--check"]) == 0, "В8: quickgrid_icons.h збігається з tools/quickgrid_icons.txt")
    cols = re.search(r"QG_TILE_RGB\[QG_TILES\] = \{([^}]*)\}", QG)
    rgbs = [int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{6})U?", cols.group(1))] if cols else []

    def lum565(rgb):
        r, g, b = (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF
        r, g, b = (r >> 3) * 255 // 31, (g >> 2) * 255 // 63, (b >> 3) * 255 // 31
        lin = [c / 255.0 / 12.92 if c <= 10 else ((c / 255.0 + 0.055) / 1.055) ** 2.4 for c in (r, g, b)]
        return 0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2]
    check(len(rgbs) == 9, "В9: дев'ять кольорів плиток")
    for i, c in enumerate(rgbs):
        ratio = (1.05) / (lum565(c) + 0.05)
        check(ratio >= 4.5, "В10: білий текст на плитці %d (0x%06X) читається, контраст %.1f:1 (треба не менше 4.5)" % (i + 1, c, ratio))

    # ---- Г
    en = SH[SH.index("enum MENU_SCREENS"):]
    en = en[:en.index("NUM_MENU_ENTRIES")]
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\tMENU_QUICK_GRID,[^\n]*\n#endif\n\t$", en) is not None, "Г1: MENU_QUICK_GRID -- останній")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+\[MENU_QUICK_GRID\] = NULL,", SC) is not None, "Г2: явний індекс у data[]")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+\{ uiQuickGrid,", SC) is not None, "Г3: функція в menuFunctions[]")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\nmenuStatus_t uiQuickGrid\(", SH) is not None, "Г4: оголошення під власним #if")

    # ---- Д
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n[^\n]*\nstatic bool monitorLatched = false;\n#endif", UT) is not None, "Д1: фіксація монітора лише з прапорцем")
    check(UT.count("monitorLatched = false;") == 3, "Д2: фіксація скидається при вимкненні й при звичайному вмиканні SK2")
    check("ev->buttons == (BUTTON_SK2_EXTRA_LONG_DOWN | BUTTON_SK2)" in UT and
          ".buttons = (BUTTON_SK2_EXTRA_LONG_DOWN | BUTTON_SK2)" in UT, "Д3: плитка запускає монітор тим самим шляхом, що утримання SK2")
    i = QG.index("case QG_T_MON:\n\t\t\tqgClose();")
    check(i > 0 and QG.index("uiUtilityQgMonitorStart()", i) > i, "Д4: спершу закрити плитки, потім монітор (реверс ретранслятора бачить екран каналу/VFO)")

    # ---- Е мутанти
    m_lost = check_no_loss(ch_items, vf_items, ch_hidden | {"CH_SCREEN_QUICK_MENU_AUDIO_MUTE"}, vf_hidden)
    check(m_lost == ["CH_SCREEN_QUICK_MENU_AUDIO_MUTE"], "Е1: мутант (приховано «Без звуку») ловиться перевіркою А5")
    m_lost = check_no_loss(ch_items, vf_items, ch_hidden, vf_hidden | {"VFO_SCREEN_QUICK_MENU_TONE_SCAN"})
    check(m_lost == ["VFO_SCREEN_QUICK_MENU_TONE_SCAN"], "Е2: мутант (приховано «Скан тонів») ловиться перевіркою А5")

    # ---- Ж клавіші на хості
    if shutil.which("gcc") is None:
        print("test_r149quickgrid: gcc нема -- розділ Ж пропущено")
    else:
        res, err = keys_run(QG)
        check(err is None, "Ж0: функції uiQuickGrid.c збираються на хості (%s)" % err)
        if res is not None:
            for name, msg, got in keys_failures(res):
                check(False, "Ж %s: %s -- отримано: %s" % (name, msg, got))
            N[0] += len(EXPECT) - len(keys_failures(res))
        mutants = [
            ("без зупинки сканування", "\tif (qgFromVfo == false)\n\t\t{\n\t\t\tuiChannelModeStopScanning();", "\tif (0)\n\t\t{\n\t\t\tuiChannelModeStopScanning();", "copy_green"),
            ("ручка на 7 без дії", "\t\tcase QG_T_DUAL:\n#if defined(DUAL_CHANNEL_ENABLED)\n\t\t\tqgDualPending = (qgDualShown() ? 0 : 1);", "\t\tcase 99:\n#if defined(DUAL_CHANNEL_ENABLED)\n\t\t\tqgDualPending = (qgDualShown() ? 0 : 1);", "dual_knob_red"),
            ("повтор цифри не запускає дію", "if ((t == qgSel) && qgIsActionTile(t))", "if (0 && qgIsActionTile(t))", "dual_77"),
        ]
        for title, old, mut, scen in mutants:
            ok = old in QG
            mres = keys_run(QG.replace(old, mut, 1))[0] if ok else None
            caught = ok and mres is not None and any(b[0] == scen for b in keys_failures(mres))
            check(caught, "Ж-мутант «%s» ловиться сценарієм %s" % (title, scen))

    # ---- З
    for name, src in (("канал", CH), ("VFO", VF)):
        i = src.find("bool qgMuteChanged = false;")
        j = src.find("audioAmpMute(uiDataGlobal.QuickMenu.tmpAudioMute);", i)
        k = src.find("if (qgMuteChanged)", j)
        check(i > 0 and j > i and src.find("qgMuteChanged = true;", j) > j and k > j and
              "uiUtilityQgMuteNotify();" in src[k:k + 80] and "menuSystemPopPreviousMenu()" in src[j:k],
              "З1 (%s): список під 0 після зміни «Без звуку» показує напис" % name)
    check(re.search(r"void uiUtilityQgMuteNotify\(void\)\n\{[^}]*currentLanguage->mute, \(audioAmpIsMuted\(\)", UT) is not None,
          "З2: напис -- як у довгої 0 (назва + Так/Ні з поточного стану підсилювача)")
    check(re.search(r"void uiChannelModeQgDualSet\(bool on\)\n\{\n\tif \(on != dcIsEnabled\(\)\)\n\t\{\n\t\tdualSetMode\(on, true\);", CH) is not None,
          "З3: «Подв. прийом» з плиток -- той самий dualSetMode, що довга ▼ і старий список")
    check("uiChannelModeQgDualToggle" not in CH + QG + QH, "З4: старого перемикача (діяв на завмерлий стан) нема")

    print("test_r149quickgrid: %s (%d перевірок)" % ("ПРОВАЛІВ: %d" % len(FAILS) if FAILS else "усе гаразд", N[0]))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
