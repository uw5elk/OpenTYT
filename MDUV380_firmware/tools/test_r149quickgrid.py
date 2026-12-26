# -*- coding: utf-8 -*-
"""test_r149quickgrid.py -- R149-QUICKGRID: швидке меню плитками 3x3 на утримання зеленої (ENABLE_QUICK_GRID).

Набір плиток (узгоджено 18.12.2026): 1 DMR фільтр / Фільтр FM, 2 TS фільтр / CTCSS-DCS, 3 Скан CC / Скан тонів,
4 Канал -> VFO / Новий канал, 5 Маяк APRS / Tx <-> Rx, 6 Talkaround / Rx -> Tx, 7 VOX, 8 Яскравість, 9 Тема.
Під цифрою 0 -- лише те, чого нема на плитках і що не має своєї клавіші.

Перевірки за текстом коду (без рації):
  А  жоден пункт старих швидких меню (канал, VFO) не загубився: кожен або видимий у списку під 0, або має плитку,
     або свою клавішу (довга 0, довга ▼, клавіша VFO A/B), або прихований ще з R74 (Roaming); плитки справді викликають ці дії
  Б  без прапорця все стокове: виклики UI_CHANNEL_QUICK_MENU / UI_VFO_QUICK_MENU у #else, винесені дії always_inline
  В  прапорець: Makefile, обидві українські збірки CI, syntax_check.sh; рядки quickgrid_ua.h у cp1251 і вміщуються;
     значки збігаються з джерелом, значок Tx <-> Rx -- горизонтальні стрілки; контраст білого тексту на плитках
  Г  меню: MENU_QUICK_GRID останній перед NUM_MENU_ENTRIES, у таблицях menuSystem.c під тим самим #if
  Д  швидкі клавіші SK2 + цифра для всіх дев'яти плиток (пункт 22 + плитка, перехоплення в applicationMain.c під прапорцем),
     власна мітка часу маяка APRS, голос, оновлення значень щосекунди
  Е  мутанти: зламана перевірка А ловиться
  Ж  клавіші: справжні функції uiQuickGrid.c зібрані gcc на хості з моделлю стека меню / сканування; сценарії плиток,
     цифри 0, SK2 + цифра в меню і швидкої клавіші з головного екрана; мутанти мають провалитися
  З  беззвучний режим прибрано: довге 0 вільне, «Без звуку» нема ні в списку під 0, ні напису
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


from ysf_strip import without_ysf  # noqa: E402


def rd(p, enc="utf-8"):
    with open(p, encoding=enc) as f:
        return f.read()


SH = without_ysf(rd(os.path.join(INC, "user_interface", "menuSystem.h")))   # типова збірка: з YSF плитка 3 -- «Режим», скани -- у «0 Інші» (2026-12-25)
SC = rd(os.path.join(UI, "menuSystem.c"))
CH = without_ysf(rd(os.path.join(UI, "uiChannelMode.c")))   # типова збірка: з YSF плитка 3 -- «Режим», скани -- у «0 Інші» (2026-12-25)
VF = without_ysf(rd(os.path.join(UI, "uiVFOMode.c")))   # типова збірка: з YSF плитка 3 -- «Режим», скани -- у «0 Інші» (2026-12-25)
UT = rd(os.path.join(UI, "uiUtilities.c"))
QG = without_ysf(rd(os.path.join(UI, "uiQuickGrid.c")))   # типова збірка: з YSF плитка 3 -- «Режим», скани -- у «0 Інші» (2026-12-25)
QH = rd(os.path.join(INC, "user_interface", "quick_grid.h"))
AM = rd(os.path.join(APP, "source", "applicationMain.c"))
AP = rd(os.path.join(APP, "source", "functions", "aprs_mode.c"))
APH = rd(os.path.join(INC, "functions", "aprs_mode.h"))
MK = rd(os.path.join(FW, "Makefile"))
CI = rd(os.path.join(REPO, ".github", "workflows", "build.yml"))
SX = rd(os.path.join(FW, "tools", "syntax_check.sh"))
ICONS = rd(os.path.join(FW, "tools", "quickgrid_icons.txt"))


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


def visible_set(src, fname):
    """Пункти, які функція «прихований» НЕ ховає (вона перелічує видимі через item != X)."""
    i = src.index(fname + "(int item)\n{")
    body = src[i:src.index("\n}\n", i)]
    return set(re.findall(r"item != ((?:CH|VFO)_SCREEN_QUICK_MENU_[A-Z0-9_]+)", body))


# де живе кожен прихований пункт: плитка (і доказ у коді uiQuickGrid.c) або своя клавіша
HOME = {
    "CH_SCREEN_QUICK_MENU_COPY2VFO":      ("плитка 4", "uiChannelModeQgCopyToVfo();"),
    "CH_SCREEN_QUICK_MENU_FILTER_FM":     ("плитка 1 (FM)", "*label = QG_FILTER_FM;"),
    "CH_SCREEN_QUICK_MENU_FILTER_DMR":    ("плитка 1 (DMR)", "*label = QG_FILTER_DMR;"),
    "CH_SCREEN_QUICK_MENU_DMR_CC_SCAN":   ("плитка 3 (DMR)", "qgCcTsToggle(DMR_CC_FILTER_PATTERN);"),
    "CH_SCREEN_QUICK_MENU_FILTER_DMR_TS": ("плитка 2 (DMR)", "qgCcTsToggle(DMR_TS_FILTER_PATTERN);"),
    "CH_SCREEN_QUICK_MENU_TALKAROUND":    ("плитка 6", "qgTalkaroundToggle();"),
    "CH_SCREEN_QUICK_MENU_AUDIO_MUTE":    ("довга 0", None),
    "CH_SCREEN_QUICK_MENU_DUAL_CHANNEL":  ("довга ▼", None),
    "VFO_SCREEN_QUICK_MENU_VFO_A_B":      ("клавіша VFO A/B", None),
    "VFO_SCREEN_QUICK_MENU_TX_SWAP_RX":   ("плитка 5", "uiVFOModeQgSwapTxRx();"),
    "VFO_SCREEN_QUICK_MENU_BOTH_TO_RX":   ("плитка 6", "uiVFOModeQgRxToTx();"),
    "VFO_SCREEN_QUICK_MENU_FILTER_FM":    ("плитка 1 (FM)", "*label = QG_FILTER_FM;"),
    "VFO_SCREEN_QUICK_MENU_FILTER_DMR":   ("плитка 1 (DMR)", "*label = QG_FILTER_DMR;"),
    "VFO_SCREEN_QUICK_MENU_DMR_CC_SCAN":  ("плитка 3 (DMR)", "qgCcTsToggle(DMR_CC_FILTER_PATTERN);"),
    "VFO_SCREEN_QUICK_MENU_FILTER_DMR_TS": ("плитка 2 (DMR)", "qgCcTsToggle(DMR_TS_FILTER_PATTERN);"),
    "VFO_SCREEN_QUICK_MENU_VFO_TO_NEW":   ("плитка 4", "uiVFOModeQgNewChannel();"),
    "VFO_SCREEN_QUICK_MENU_TONE_SCAN":    ("плитка 3 (FM)", "uiVFOModeQgToneScanStart();"),
    "VFO_SCREEN_QUICK_MENU_DUAL_SCAN":    ("довга ▼", None),
    "VFO_SCREEN_QUICK_MENU_AUDIO_MUTE":   ("довга 0", None),
}
HIDDEN_BEFORE = {"CH_SCREEN_QUICK_MENU_ROAMING"}   # R74, стоково приховано
LIST0 = ({"CH_SCREEN_QUICK_MENU_COPY_FROM_VFO", "CH_SCREEN_QUICK_MENU_DELETE", "CH_SCREEN_QUICK_MENU_ZONE_REMOVE"},
         {"VFO_SCREEN_QUICK_MENU_BOTH_TO_TX", "VFO_SCREEN_QUICK_MENU_FREQ_BIND_MODE"})


def check_no_loss(items, visible, home=HOME):
    """Пункти, що приховані й не мають ні плитки, ні своєї клавіші."""
    return [it for it in items if it not in visible and it not in home and it not in HIDDEN_BEFORE]


# ---- Ж: справжні функції клавіш з uiQuickGrid.c на хості (gcc) з моделлю стека меню й сканування
NEED = ["qgBeaconBusy", "uiQuickGridOpen", "qgClose", "qgChange", "qgRedrawRoot", "qgAction", "qgIsActionTile", "qgTileIsScreenSpecific",
        "qgSetKeyHandle", "uiQuickGridQuickKey", "uiQuickGrid"]

PRE = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#define APRS_RX 1
#define DUAL_CHANNEL_ENABLED 1
typedef int menuStatus_t;
#define MENU_STATUS_SUCCESS 0
enum { UI_CHANNEL_MODE = 1, UI_VFO_MODE, UI_CHANNEL_QUICK_MENU, UI_VFO_QUICK_MENU, MENU_QUICK_GRID, UI_OTHER };
enum { KEY_EVENT = 1, FUNCTION_EVENT = 2 };
enum { EV_PRESS = 1, EV_UP = 2 };
enum { KEY_GREEN = 200, KEY_RED, KEY_RIGHT, KEY_LEFT, KEY_UP, KEY_DOWN };
#define BUTTON_SK2 4
#define FUNC_REDRAW 99
#define FUNC_RIGHT 0x11
#define FUNC_LEFT 0x12
#define SCREEN_LINE_BUFFER_SIZE 17
#define DMR_TS_FILTER_PATTERN 0x01
#define DMR_CC_FILTER_PATTERN 0x02
typedef struct { int key, event; } keys_t;
typedef struct { keys_t keys; int events, function, buttons; bool hasEvent; } uiEvent_t;
#define KEYCHECK_SHORTUP(k, K) (((k).key == (K)) && ((k).event == EV_UP))
#define KEYCHECK_PRESS(k, K) (((k).key == (K)) && ((k).event == EV_PRESS))
#define KEYCHECK_SHORTUP_NUMBER(k) (((k).event == EV_UP) && ((k).key >= '0') && ((k).key <= '9'))
#define BUTTONCHECK_DOWN(e, b) (((e)->buttons & (b)) != 0)
static const int MELODY_ERROR_BEEP_V = 1;
#define MELODY_ERROR_BEEP (&MELODY_ERROR_BEEP_V)
static struct { int menuOptionsTimeout; } menuDataGlobal;
static char LOG[4096];
static void lg(const char *s) { strcat(LOG, s); strcat(LOG, " "); }
static int stk[8] = { UI_CHANNEL_MODE }; static int sp = 0;
static bool scanActive, digital, simplex, toneScanOk = true, newChOk = true, txInh;
enum { BIT_TX_INHIBIT = 1 };
static bool settingsIsOptionBitSet(int b) { (void)b; return txInh; }
menuStatus_t uiQuickGrid(uiEvent_t *ev, bool isFirstRun);
static int menuSystemGetCurrentMenuNumber(void) { return stk[sp]; }
static void menuSystemPushNewMenu(int m) { char b[32]; stk[++sp] = m; snprintf(b, 32, "push%d", m); lg(b); if (m == MENU_QUICK_GRID) { uiEvent_t e = { {0,0}, 0, 0, 0, false }; uiQuickGrid(&e, true); } }
static void menuSystemPopPreviousMenu(void) { lg("pop"); if (sp > 0) sp--; }
static void menuSystemPopAllAndDisplayRootMenu(void) { sp = 0; lg("popall"); }
static void soundSetMelody(const int *m) { if (m == MELODY_ERROR_BEEP) lg("beep"); }
static void uiChannelModeStopScanning(void) { lg("stopscan"); scanActive = false; }
static bool qgIsDigital(void) { return digital; }
static bool qgDualOnVfo(void) { return false; }
static bool qgFilterStep(int d) { (void)d; lg("filter"); return true; }
static void qgCcTsToggle(uint8_t p) { lg(p == DMR_TS_FILTER_PATTERN ? "ts" : "cc"); }
static void qgToneStep(int d) { (void)d; lg("tone"); }
static bool qgToneScanAvailable(void) { return toneScanOk; }
static bool uiVFOModeQgToneScanCSSStep(int d) { (void)d; lg("csstype"); return true; }
static bool qgTalkaroundAvailable(void) { return true; }
static void qgTalkaroundToggle(void) { lg("talk"); }
static bool qgVoxAvailable(void) { return true; }
static void qgVoxToggle(void) { lg("vox"); }
static void qgBrightStep(int d) { (void)d; lg("bright"); }
static void uiChannelModeOrVFOModeThemeDaytimeChange(bool a, bool b) { (void)a; (void)b; lg("theme"); }
static void uiChannelModeUpdateScreen(int x) { (void)x; lg("redraw"); }
static void uiVFOModeUpdateScreen(int x) { (void)x; lg("redraw"); }
static void uiVFOModeQgToneScanStart(void) { lg(stk[sp] == MENU_QUICK_GRID ? "tonescan@WRONG" : "tonescan"); }
static int uiVFOModeQgNewChannelNumber(void) { return newChOk ? 57 : 0; }
static void uiVFOModeQgNewChannel(void) { lg(stk[sp] == MENU_QUICK_GRID ? "newch@grid" : "newch@WRONG"); }
static bool uiVFOModeQgTakeNewChannelHandled(void) { return false; }
static void uiChannelModeQgCopyToVfo(void) { lg(scanActive ? "copy@SCANNING" : "copy"); sp = 0; stk[0] = UI_VFO_MODE; }
static bool qgSimplex(void) { return simplex; }
static void uiVFOModeQgSwapTxRx(void) { lg("swap"); }
static void uiVFOModeQgRxToTx(void) { lg("rx2tx"); }
static bool beaconBusy, smsCard;
static void aprsModeBeaconHotkey(void) { lg("beacon"); beaconBusy = true; }   /* R149: маяк з плиток -- плитки лишаються; далі «іде маяк» */
static bool aprsModeBeaconOnceBusy(void) { return beaconBusy; }
static bool uiNotificationIsVisible(void) { return smsCard; }
static bool uiNotificationIsSms(void) { return smsCard; }
static void qgTileText(int t, const char **label, uint8_t *icon, char *val, size_t cap, bool *dim) { (void)t; *label = "Label"; *icon = 0; snprintf(val, cap, "Val"); *dim = false; }
static void uiNotificationShowShort(unsigned ms, const char *s, bool imm) { char b[48]; (void)ms; (void)imm; snprintf(b, 48, "card[%s]", s); lg(b); }
static void qgAnnounce(int t, bool title) { char b[24]; snprintf(b, 24, "say%d%s", t + 1, title ? "T" : ""); lg(b); }
static void qgDraw(void) { }
static void qgDrawSetKey(void) { lg("setkey"); }
static void qgRefreshStatus(void) { }
static void saveQuickkeyMenuIndex(char key, int menuId, uint8_t entry, uint8_t function) { char b[48]; snprintf(b, 48, "save%c/m%d/e%d/f%d", key, menuId, entry, function); lg(b); }
static void qgClose(void); static bool qgChange(int t, int dir); static void qgRedrawRoot(void); static bool qgAction(int t);
static bool qgIsActionTile(int t); static bool qgTileIsScreenSpecific(int t); static void qgSetKeyHandle(uiEvent_t *ev);
void uiQuickGridOpen(bool fromVfo); bool uiQuickGridQuickKey(int menuId, int entry, int function);
'''

POST = r'''
static int sk2;
static void key(int k, int e) { uiEvent_t ev = { { k, e }, KEY_EVENT, 0, sk2, true }; if (stk[sp] == MENU_QUICK_GRID) uiQuickGrid(&ev, false); else lg("lost"); }
static void up(int k) { key(k, EV_PRESS); key(k, EV_UP); }
static void reset(bool fromVfo, bool dmr, bool simp, bool scan)
{
	LOG[0] = 0; sp = 0; stk[0] = (fromVfo ? UI_VFO_MODE : UI_CHANNEL_MODE); scanActive = scan; digital = dmr; simplex = simp;
	toneScanOk = true; newChOk = true; txInh = false; qgSel = 0; sk2 = 0; beaconBusy = false; smsCard = false;
}
static void done(const char *name) { printf("%s|%s|top=%d sel=%d scan=%d\n", name, LOG, stk[sp], qgSel + 1, scanActive); }
/* G зелена, R червона, K ручка вправо, L вліво, S -- наступна цифра з утриманням SK2 */
static void run(const char *name, bool fromVfo, bool dmr, bool simp, bool scan, const char *keys)
{
	reset(fromVfo, dmr, simp, scan);
	uiQuickGridOpen(fromVfo);
	for (const char *p = keys; *p; p++)
	{
		switch (*p)
		{
			case 'G': up(KEY_GREEN); break;
			case 'R': up(KEY_RED); break;
			case 'K': key(KEY_RIGHT, EV_PRESS); break;
			case 'L': key(KEY_LEFT, EV_PRESS); break;
			case 'P': up(KEY_RIGHT); break;
			case 'S': sk2 = BUTTON_SK2; up(*++p); sk2 = 0; break;
			default: up(*p); break;
		}
	}
	done(name);
}
/* швидка клавіша з головного екрана: root -- екран, menu -- меню, з якого призначено, tile 1..9 */
static void qk(const char *name, int root, bool dmr, bool simp, int menu, int tile, int function)
{
	reset(root == UI_VFO_MODE, dmr, simp, true);
	stk[0] = root;
	bool r = uiQuickGridQuickKey(menu, 21 + tile, function);
	if (!r) lg("stock");
	done(name);
}
int main(void)
{
	run("open_scan_ch", false, false, false, true, "");
	run("open_vfo", true, false, false, true, "");
	run("copy_green", false, false, false, true, "4G");
	run("copy_44", false, false, false, false, "44");
	run("copy_knob", false, false, false, false, "4K");
	run("newch_green", true, false, false, false, "4G");
	run("beacon_55", false, false, false, false, "55");
	reset(false, false, false, false); txInh = true; uiQuickGridOpen(false); up('5'); up('5'); done("beacon_inhibit");
	/* під час маяка: «0», 4, зелена нічого не роблять (не той канал, інше меню обірвало б маяк); червона закриває плитки */
	run("beacon_busy_keys", false, false, false, false, "5504GR");
	/* стійка картка (вікно маяка APRS / SMS) поверх плиток: клавіші плиток під нею не діють */
	reset(false, false, false, false); uiQuickGridOpen(false); smsCard = true; up('4'); up(KEY_GREEN); up('0'); done("card_over_grid");
	/* відпускання тієї самої зеленої, якою плитки щойно відкрили утриманням (довге натискання): нічого не робить */
	reset(false, false, false, false); uiQuickGridOpen(false); up('4'); key(KEY_GREEN, EV_PRESS | 4); key(KEY_GREEN, EV_UP | 4); done("long_green_release");
	run("swap_vfo", true, false, false, false, "5G");
	run("swap_simplex", true, false, true, false, "5G");
	run("rx2tx_66", true, false, false, false, "66");
	run("talk_ch_knob", false, false, false, false, "6K");
	run("talk_ch_green", false, false, false, false, "6G");
	run("tonescan_fm_ch", false, false, false, false, "3G");
	run("ccscan_dmr_33", false, true, false, false, "33");
	run("ccscan_dmr_knob", false, true, false, false, "3K");
	run("rest_0", false, false, false, false, "0");
	run("rest_0_vfo", true, false, false, false, "0");
	run("value_11", false, false, false, false, "11");
	run("vox_knob_red", false, false, false, false, "7KR");
	run("sel_say", false, false, false, false, "8");
	run("sk2_bright_green", false, false, false, false, "8S5G");
	run("sk2_vox_right", true, false, false, false, "7S2P");
	run("sk2_theme_red", false, false, false, false, "9S3R");
	qk("qk_vox_right", UI_CHANNEL_MODE, false, false, UI_CHANNEL_QUICK_MENU, 7, FUNC_RIGHT);
	qk("qk_bright_green", UI_CHANNEL_MODE, false, false, UI_CHANNEL_QUICK_MENU, 8, 0);
	qk("qk_theme_vfo_key_on_ch", UI_CHANNEL_MODE, false, false, UI_VFO_QUICK_MENU, 9, FUNC_LEFT);
	qk("qk_beacon_green", UI_CHANNEL_MODE, false, false, UI_CHANNEL_QUICK_MENU, 5, 0);
	qk("qk_beacon_on_vfo", UI_VFO_MODE, false, false, UI_CHANNEL_QUICK_MENU, 5, 0);
	qk("qk_newch_green", UI_VFO_MODE, false, false, UI_VFO_QUICK_MENU, 4, 0);
	qk("qk_swap_right", UI_VFO_MODE, false, false, UI_VFO_QUICK_MENU, 5, FUNC_RIGHT);
	qk("qk_rx2tx_simplex", UI_VFO_MODE, false, true, UI_VFO_QUICK_MENU, 6, 0);
	qk("qk_tonescan_green_fm", UI_CHANNEL_MODE, false, false, UI_CHANNEL_QUICK_MENU, 3, 0);
	qk("qk_scantype_right_fm", UI_CHANNEL_MODE, false, false, UI_CHANNEL_QUICK_MENU, 3, FUNC_RIGHT);
	qk("qk_ts_right_dmr", UI_CHANNEL_MODE, true, false, UI_CHANNEL_QUICK_MENU, 2, FUNC_RIGHT);
	qk("qk_stock_entry", UI_CHANNEL_MODE, false, false, UI_CHANNEL_QUICK_MENU, -15, 0);
	qk("qk_other_root", UI_OTHER, false, false, UI_CHANNEL_QUICK_MENU, 7, FUNC_RIGHT);
	return 0;
}
'''

GRID = "top=5"
EXPECT = {
    "open_scan_ch":       (lambda l, t: l.startswith("push5 stopscan say1T") and t.endswith("scan=0"), "відкриття з каналу зупиняє сканування й озвучує «Швидке меню» та плитку"),
    "open_vfo":           (lambda l, t: "stopscan" not in l and "say1T" in l and t.endswith("scan=1"), "з VFO -- як стоковий список VFO (не зупиняє)"),
    "copy_green":         (lambda l, t: l.endswith("say4 copy") and "top=2" in t, "4, зелена під час сканування: копія вже без сканування, екран VFO"),
    "copy_44":            (lambda l, t: l.endswith("say4 copy"), "4, 4: копія"),
    "copy_knob":          (lambda l, t: l.endswith("beep") and "copy" not in l and GRID in t, "4, ручка: помилка, плитки лишаються"),
    "newch_green":        (lambda l, t: l.endswith("newch@grid") and GRID in t, "VFO 4, зелена: вікно «Новий канал» поверх плиток"),
    "beacon_55":          (lambda l, t: l.endswith("say5 beacon") and "pop" not in l and GRID in t, "канал 5, 5: разовий маяк, плитки лишаються відкритими"),
    "beacon_busy_keys":   (lambda l, t: l.endswith("say5 beacon pop") and "push" not in l.split("beacon")[1] and "copy" not in l and "top=1" in t, "під час маяка 0, 4, зелена нічого не роблять; червона закриває плитки"),
    "card_over_grid":     (lambda l, t: "copy" not in l and "push3" not in l and "say4" not in l and GRID in t, "картка поверх плиток: 4, зелена, 0 під нею не діють"),
    "long_green_release": (lambda l, t: "copy" not in l and GRID in t, "утримання зеленої відкрило плитки; її довге відпускання на плитці 4 нічого не робить, плитки лишаються"),
    "beacon_inhibit":     (lambda l, t: l.endswith("beep") and "beacon" not in l and GRID in t, "канал 5, 5 при «Заборона TX»: сіра плитка -- помилка, маяка нема, плитки лишаються"),
    "swap_vfo":           (lambda l, t: l.endswith("swap pop redraw") and "top=2" in t, "VFO 5, зелена: Tx <-> Rx, закрито, екран оновлено"),
    "swap_simplex":       (lambda l, t: l.endswith("beep") and "swap" not in l and GRID in t, "VFO 5 на симплексі: помилка, плитки лишаються"),
    "rx2tx_66":           (lambda l, t: l.endswith("rx2tx pop redraw"), "VFO 6, 6: Rx -> Tx"),
    "talk_ch_knob":       (lambda l, t: l.endswith("talk say6") and GRID in t, "канал 6, ручка: Talkaround перемкнено й озвучено, плитки лишаються"),
    "talk_ch_green":      (lambda l, t: l.endswith("pop") and "talk" not in l, "канал 6, зелена: просто закрити (плитка-значення)"),
    "tonescan_fm_ch":     (lambda l, t: l.endswith("pop tonescan redraw") and "top=1" in t, "FM канал 3, зелена: скан тонів після закриття плиток"),
    "ccscan_dmr_33":      (lambda l, t: "pop" not in l and "cc" not in l and GRID in t, "DMR 3, 3: плитка-значення, повтор цифри нічого не робить"),
    "ccscan_dmr_knob":    (lambda l, t: l.endswith("cc say3"), "DMR 3, ручка: скан CC перемкнено"),
    "rest_0":             (lambda l, t: l.endswith("pop push3") and "top=3" in t, "0: список каналу"),
    "rest_0_vfo":         (lambda l, t: l.endswith("pop push4") and "top=4" in t, "0 з VFO: список VFO"),
    "value_11":           (lambda l, t: "pop" not in l and GRID in t, "1, 1 на плитці-значенні: нічого не закриває"),
    "vox_knob_red":       (lambda l, t: l.endswith("vox say7 pop"), "7, ручка, червона: VOX, закрито"),
    "sel_say":            (lambda l, t: l.endswith("say8") and "sel=8" in t, "цифра 8: вибір плитки озвучено"),
    "sk2_bright_green":   (lambda l, t: l.endswith("setkey save5/m3/e29/f0") and GRID in t, "SK2+5 на плитці 8, зелена: клавіша 5 = меню каналу, пункт 22+7, без функції"),
    "sk2_vox_right":      (lambda l, t: "save2/m4/e28/f17" in l, "SK2+2 на VOX у VFO, ►: меню VFO, пункт 22+6, крок вправо"),
    "sk2_theme_red":      (lambda l, t: "setkey" in l and "save" not in l and GRID in t, "SK2+3, червона: нічого не призначено"),
    "qk_vox_right":       (lambda l, t: l == "stopscan vox redraw card[Label: Val] say7" and "top=1" in t, "клавіша VOX ►: зупинити скан, змінити, картка, голос, без меню"),
    "qk_bright_green":    (lambda l, t: l.startswith("stopscan push5") and "say8T" in l and "sel=8" in t and GRID in t, "клавіша Яскравість, зелена: плитки відкрито на плитці 8"),
    "qk_theme_vfo_key_on_ch": (lambda l, t: "theme" in l and "card" in l and "beep" not in l, "клавіша Тема з VFO на екрані каналу: працює (плитка 9 однакова на обох)"),
    "qk_beacon_green":    (lambda l, t: l == "stopscan beacon" and "top=1" in t, "клавіша Маяк, зелена: маяк без меню й без зайвого закриття"),
    "qk_beacon_on_vfo":   (lambda l, t: l == "beep", "клавіша Маяк (канал) на екрані VFO: помилка, нічого не виконано"),
    "qk_newch_green":     (lambda l, t: l.endswith("push5 say4T newch@grid") and GRID in t, "клавіша Новий канал: плитки, потім вікно підтвердження поверх них"),
    "qk_swap_right":      (lambda l, t: l == "swap redraw" and "top=2" in t, "клавіша Tx <-> Rx ►: дія без меню, екран оновлено"),
    "qk_rx2tx_simplex":   (lambda l, t: l == "beep" and "top=2" in t, "клавіша Rx -> Tx на симплексі: помилка"),
    "qk_tonescan_green_fm": (lambda l, t: l == "stopscan tonescan redraw", "клавіша Скан тонів (FM канал), зелена: скан без меню"),
    "qk_scantype_right_fm": (lambda l, t: l == "stopscan csstype redraw card[Label: Val] say3", "клавіша Скан тонів ►: тип скану, картка, голос"),
    "qk_ts_right_dmr":    (lambda l, t: l == "stopscan ts redraw card[Label: Val] say2", "клавіша TS фільтр ►: перемкнено, картка, голос"),
    "qk_stock_entry":     (lambda l, t: l == "stock", "справжній пункт списку (не плитка): стокова обробка"),
    "qk_other_root":      (lambda l, t: l == "stock", "не з екрана каналу/VFO: не плитки"),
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
    enum_line = re.search(r"enum \{ QG_T_FILTER[^\n]*\n", qg_src).group(0)
    vars_ = re.search(r"static bool    qgFromVfo;\n(?:static [^\n]*\n)+", qg_src).group(0)
    base = re.search(r"#define QG_QK_ENTRY_BASE[^\n]*\n", qg_src).group(0)
    bodies = []
    for n in NEED:
        b = c_func(qg_src, n)
        if b is None:
            return None, "функцію %s не знайдено" % n
        bodies.append(b)
    c = PRE + enum_line + vars_ + base + "\n".join(bodies) + POST
    d = tempfile.mkdtemp(prefix="qgev")
    cf, exe = os.path.join(d, "qgev.c"), os.path.join(d, "qgev")
    with open(cf, "w", encoding="utf-8") as f:
        f.write(c)
    r = subprocess.run([cc, "-std=gnu11", "-Wall", "-Werror", "-Wno-unused-function", "-o", exe, cf], capture_output=True, text=True)
    if r.returncode != 0:
        return None, "gcc: " + r.stderr[:600]
    out = subprocess.run([exe], capture_output=True, text=True, timeout=20).stdout
    shutil.rmtree(d, ignore_errors=True)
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


def icon_rows(name):
    i = ICONS.index("@" + name + "\n")
    return ICONS[i:].split("\n")[1:17]


def max_run(s):
    return max((len(m) for m in re.findall(r"#+", s)), default=0)


def main():
    # ---- А
    ch_items = enum_items(SH, "CH_SCREEN_QUICK_MENU_COPY2VFO = 0")
    vf_items = enum_items(SH, "VFO_SCREEN_QUICK_MENU_VFO_A_B = 0")
    check(len(ch_items) >= 12, "А0: перелік пунктів швидкого меню каналу прочитано (%d)" % len(ch_items))
    check(len(vf_items) >= 13, "А0: перелік пунктів швидкого меню VFO прочитано (%d)" % len(vf_items))
    ch_vis = visible_set(CH, "bool uiChannelModeQgListItemHidden")
    vf_vis = visible_set(VF, "bool uiVFOModeQgListItemHidden")
    check(ch_vis == LIST0[0], "А1: у списку каналу під 0 лишилися рівно «VFO -> Канал», «Видалити канал», «Вийняти з зони» (два останні -- лише без ENABLE_CODEPLUG_MENU, див. Д12): %s" % sorted(ch_vis))
    check(vf_vis == LIST0[1], "А2: у списку VFO під 0 лишилися рівно «Tx -> Rx» і «TX за RX»: %s" % sorted(vf_vis))
    check(not (set(HOME) & (ch_vis | vf_vis)), "А3: жоден пункт не стоїть одночасно на плитці й у списку під 0 (без дублів)")
    lost = check_no_loss(ch_items, ch_vis) + check_no_loss(vf_items, vf_vis)
    check(lost == [], "А4: жоден пункт не загубився (прихований без плитки й без своєї клавіші): %s" % lost)
    for it, (where, proof) in sorted(HOME.items()):
        if proof is not None:
            check(proof in QG, "А5: %s -- %s (у коді плиток є «%s»)" % (it, where, proof))
    check("menuSystemPushNewMenu(qgFromVfo ? UI_VFO_QUICK_MENU : UI_CHANNEL_QUICK_MENU);" in QG, "А6: цифра 0 -- стоковий список")
    check("aprsModeBeaconHotkey();" in QG, "А7: плитка 5 на каналі -- той самий разовий маяк, що SK1+3")
    for src, fn, num, tag in ((CH, "uiChannelModeQgListItemHidden", "NUM_CH_SCREEN_QUICK_MENU_ITEMS", "канал"),
                              (VF, "uiVFOModeQgListItemHidden", "NUM_VFO_SCREEN_QUICK_MENU_ITEMS", "VFO")):
        check(len(re.findall(r"while \(%s\(menuDataGlobal\.currentItemIndex\)\)" % fn, src)) == 3,
              "А8 (%s): перший показ, ▼ і ▲ перестрибують приховані (3 цикли)" % tag)
        check(re.search(r"\} while \(%s\(idx\)\);" % fn, src) is not None, "А9 (%s): сусідні рядки списку теж пропускають приховані" % tag)

    # ---- Б
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n(\t+//[^\n]*\n)+\t+if \(KEYCHECK_LONGDOWN\(ev->keys, KEY_GREEN\) && \(BUTTONCHECK_DOWN\(ev, BUTTON_SK2\) == 0\) && \(directChannelNumber == 0\)\)\n\t+\{\n\t+uiQuickGridOpen\(false\);", CH) is not None,
          "Б1: канал -- утримання зеленої (без SK2, без набраного номера) відкриває плитки")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n(\t+//[^\n]*\n)+\t+if \(KEYCHECK_LONGDOWN\(ev->keys, KEY_GREEN\) && \(BUTTONCHECK_DOWN\(ev, BUTTON_SK2\) == 0\)\)\n\t+\{\n\t+uiQuickGridOpen\(true\);", VF) is not None,
          "Б2: VFO -- утримання зеленої (без SK2, поза набором частоти) відкриває плитки")
    for src, root, tag in ((CH, "UI_CHANNEL_QUICK_MENU", "канал"), (VF, "UI_VFO_QUICK_MENU", "VFO")):
        check(src.count("uiQuickGridOpen(") == 1, "Б2а (%s): плитки відкриває лише утримання зеленої, SK1 + зелена -- ні (без двох шляхів)" % tag)
        check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+//[^\n]*\n#else\n\t+menuSystemPushNewMenu\(%s\);\n" % root, src) is not None,
              "Б2б (%s): без прапорця SK1 + зелена -- стоковий список, як було" % tag)
    APM = open(os.path.join(APP, "source", "functions", "aprs_mode.c"), encoding="utf-8").read()
    AR = open(os.path.join(APP, "source", "functions", "aprs_rx.c"), encoding="utf-8").read()
    check(re.search(r"return \(menuNumber == UI_CHANNEL_MODE\) \|\| \(menuNumber == UI_VFO_MODE\)\n#if defined\(QUICK_GRID_ENABLED\)\n\t+\|\| \(menuNumber == MENU_QUICK_GRID\)", APM) is not None
          and "bool oneShotOnMain = (m->oneShot != 0U) && isMainScreenMenu(curMenu);" in APM,
          "Б2в: разовий маяк живе й на плитках (режим APRS не виходить, коли відкрито швидке меню)")
    check(AR.count("#if defined(QUICK_GRID_ENABLED)\n\t\t\t&& (m != MENU_QUICK_GRID)") == 2,
          "Б2г: вікно маяка APRS і банер APRS показуються й поверх плиток (winAllowed, bannerAllowed)")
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
    strs = dict(re.findall(r'#define\s+(QG_[A-Z0-9_]+)\s+"([^"]*)"', txt))
    for k in ("QG_FILTER_FM", "QG_FILTER_DMR", "QG_TSF", "QG_TONE", "QG_CCSCAN", "QG_TONESCAN", "QG_COPY", "QG_NEWCH", "QG_BEACON",
              "QG_SWAP", "QG_TALKAROUND", "QG_RX2TX", "QG_VOX", "QG_BRIGHT", "QG_THEME"):
        check(k in strs and len(strs[k]) <= 14, "В5: назва %s вміщується в нижній рядок до «0 Інші» (14 знаків по 8 px): %r" % (k, strs.get(k)))
    for k in ("QG_ON", "QG_OFF", "QG_NA", "QG_NONE", "QG_FILTER_TONE", "QG_BEACON_VAL", "QG_DAY", "QG_NIGHT", "QG_VFO_A", "QG_VFO_B",
              "QG_SIMPLEX", "QG_DW", "QG_VOX_THR0", "QG_NO_TX"):
        check(k in strs and len(strs[k]) <= 8, "В6: значення %s вміщується в плитку (до 5 знаків великим шрифтом, до 8 малим): %r" % (k, strs.get(k)))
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
    def rgbdef(name):
        m = re.search(r"#define %s\s+0x([0-9A-Fa-f]{6})U" % name, QG)
        return int(m.group(1), 16) if m else None
    na, na_t = rgbdef("QG_RGB_NA"), rgbdef("QG_RGB_NA_TEXT")
    if None in (na, na_t):
        check(False, "В10а: кольори сірої плитки визначено (QG_RGB_NA, _TEXT)")
    else:
        r_t = (lum565(na_t) + 0.05) / (lum565(na) + 0.05)
        check(r_t >= 7.0, "В10а: причина на сірій плитці (0x%06X на 0x%06X) чітко читається, контраст %.1f:1 (треба не менше 7)" % (na_t, na, r_t))
        check(lum565(na) < 0.05, "В10б: сіра плитка темна (власник: сіра «APRS» на старій світлій 0x5A6470 майже не читалась)")
        check("QG_RGB_NA_EDGE" not in QG, "В10в: сіра плитка без обвідки -- не схожа на рамку вибраної (фото власника, плитка 6)")
    for i, c in enumerate(rgbs):
        r_, g_, b_ = (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF
        check(min(r_, g_, b_) <= 0x20 and max(r_, g_, b_) <= 0xC8, "В10г: плитка %d (0x%06X) -- насичений колір (мінімальна складова не вище 0x20, головна не вище 0xC8): дисплей рації висвітлює середні тони" % (i + 1, c))
    sw = icon_rows("swap")
    cols_ = ["".join(r[x] for r in sw) for x in range(16)]
    check(len(sw) == 16 and max_run("".join(sw[:8])) >= 9 and max(max_run(r) for r in sw[8:]) >= 9 and max(max_run(c) for c in cols_) < 9,
          "В11: значок Tx <-> Rx -- дві горизонтальні стрілки (вліво-вправо), без вертикальних")
    top = [r.find("#") for r in sw[:8] if "#" in r]
    bot = [r.rfind("#") for r in sw[8:] if "#" in r]
    check(top and bot and min(top) <= 2 and max(bot) >= 13, "В12: верхня стрілка вказує вліво, нижня -- вправо")

    # ---- Г
    en = SH[SH.index("enum MENU_SCREENS"):]
    en = en[:en.index("NUM_MENU_ENTRIES")]
    en = re.sub(r"#if defined\(MAIN_MENU_EXTRA_ENABLED\)\n\tMENU_HOTSPOT_SETUP,[^\n]*\n#endif\n#if defined\(SFR_UI_ENABLED\)\n\tMENU_SFR,[^\n]*\n#endif\n(?:#if defined\(WIRESX_ENABLED\)\n\tMENU_WIRESX,[^\n]*\n#endif\n)?(?:#if defined\(YSF_GM_ENABLED\)\n\tMENU_YSF_GM,[^\n]*\n#endif\n)?\t$", "\t", en)   # SFR-UI: плитки після нього
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\tMENU_QUICK_GRID,[^\n]*\n#endif\n\t$", en) is not None, "Г1: MENU_QUICK_GRID -- останній (до плиток SFR-UI)")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+\[MENU_QUICK_GRID\] = NULL,", SC) is not None, "Г2: явний індекс у data[]")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+\{ uiQuickGrid,", SC) is not None, "Г3: функція в menuFunctions[]")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\nmenuStatus_t uiQuickGrid\(", SH) is not None, "Г4: оголошення під власним #if")

    # ---- Д
    base = int(re.search(r"#define QG_QK_ENTRY_BASE\s+(\d+)", QG).group(1))
    check(base >= len(ch_items) and base >= len(vf_items) and base + 9 <= 32,
          "Д1: пункти швидких клавіш плиток (%d..%d) поза пунктами обох списків (%d, %d) і в межах 5 біт" % (base, base + 8, len(ch_items), len(vf_items)))
    check(QG.count("_Static_assert(") >= 3, "Д2: межі пунктів перевіряє компілятор (_Static_assert)")
    m = re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n[^\n]*\n\t+if \(\(QUICKKEY_TYPE\(keyFunction\) == QUICKKEY_MENU\) &&\n\t+uiQuickGridQuickKey\(menuFunction, "
                  r"QUICKKEY_ENTRYID\(keyFunction\), QUICKKEY_FUNCTIONID\(keyFunction\)\)\)\n\t+\{\n(?:\t+[^\n]*\n)+?\t+\}\n\t+else\n#endif\n\t+if \(QUICKKEY_TYPE\(keyFunction\) == QUICKKEY_MENU\)", AM)
    check(m is not None, "Д3: applicationMain.c віддає клавішу плиткам ДО стокової обробки, під прапорцем; без прапорця -- стокова гілка")
    check("saveQuickkeyMenuIndex(qgSetKey, (qgFromVfo ? UI_VFO_QUICK_MENU : UI_CHANNEL_QUICK_MENU), (uint8_t)(QG_QK_ENTRY_BASE + qgSel), function);" in QG,
          "Д4: SK2 + цифра в меню зберігає меню екрана й пункт 22 + плитка")
    check("qgSetKey = ev->keys.key;" in QG and "MELODY_ERROR_BEEP" not in (c_func(QG, "uiQuickGrid") or "").split("SK2 + цифра")[1].split("return")[0],
          "Д5: SK2 + цифра доступне на кожній плитці (без звуку помилки)")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n(?:[ /*][^\n]*\n)*static uint32_t qgLastBeaconMs;", AP) is not None and
          re.search(r"m->lastBeaconMs = [^\n]*\n#if defined\(QUICK_GRID_ENABLED\)\n\t+qgLastBeaconMs = m->lastBeaconMs;\n#endif", AP) is not None,
          "Д6: час маяка для плитки -- власна змінна, під прапорцем, оновлюється разом з маяком")
    fb = c_func(QG, "qgFormatBeaconAge") or ""
    check("aprsModeQgLastBeaconAgeSec()" in fb and "aprsModeLastBeaconAgeSec()" not in fb.split("/*")[0] + fb.split("*/")[-1],
          "Д7: плитка маяка не читає буфер режиму APRS (позичена пам'ять поза режимом)")
    check("uint32_t aprsModeQgLastBeaconAgeSec(void);" in APH, "Д8: оголошення в aprs_mode.h")
    an = c_func(QG, "qgAnnounce") or ""
    check("AUDIO_PROMPT_MODE_VOICE_THRESHOLD" in an and "promptsPlayNotAfterTx();" in an, "Д9: голос лише з голосовими підказками й не після передачі")
    for t in ("QG_T_FILTER", "QG_T_TSF", "QG_T_SCAN", "QG_T_COPY", "QG_T_SWAP", "QG_T_TALK", "QG_T_VOX", "QG_T_BRIGHT"):
        check(("case %s:" % t) in an, "Д10: голос для плитки %s" % t)
    check("default:" in an, "Д10: голос для плитки Тема (default)")
    rs = c_func(QG, "qgRefreshStatus") or ""
    check("qgDraw();" in rs and "ticksTimerStart(&statusTimer, 500U);" in rs and "uiNotificationIsVisible() == false" in rs,
          "Д11: значення на плитках оновлюються раз на секунду (не поверх сповіщення)")
    # Д12-Д13: після перевірки на рації (збірка 65dc296)
    cp = rd(os.path.join(INC, "functions", "codeplug.h"))
    check(re.search(r"#if defined\(CHANNEL_DELETE_ENABLED\) && !defined\(CODEPLUG_MENU_ENABLED\)\s*#define CH_QUICKMENU_DELETE_ENABLED", cp) is not None
          and re.search(r"#if defined\(ZONE_EDIT_ENABLED\) && !defined\(CODEPLUG_MENU_ENABLED\)\s*#define CH_QUICKMENU_ZONE_REMOVE_ENABLED", cp) is not None,
          "Д12: зі збіркою ENABLE_CODEPLUG_MENU «Видалити канал» і «Вийняти з зони» не в швидкому меню (R44) -- під 0 на каналі лише «VFO -> Канал»")
    vx = QG[QG.index("case QG_T_VOX:"):]
    vx = vx[:vx.index("break;")]
    ua = rd(os.path.join(INC, "user_interface", "languages", "quickgrid_ua.h"), "cp1251")
    check("qgSetDim(val, cap, QG_VOX_APRS, QG_WHY_APRS, dim);" in vx and "QG_NA" not in vx and re.search(r'#define QG_VOX_APRS\s+"APRS"', ua) is not None,
          "Д13: сіра плитка VOX на FM-каналі / VFO з налаштуванням APRS пише «APRS», а не «Н/Д»")
    # Д14-Д17: причини сірих плиток (після питання «чи є ще причини, коли VOX не працює»)
    tb = QG[QG.index("static const char *qgTxBlockedWhy("):]
    tb = tb[:tb.index("\n}\n")]
    check("BIT_TX_INHIBIT" in tb and "CHANNEL_FLAG_RX_ONLY" in tb and "trxCheckFrequencyInAmateurBand" in tb and "txFreqLimited" in tb,
          "Д14: «Без TX» -- ті самі умови, що voxIsEnabled() і гейт передачі: заборона TX, канал тільки RX, TX поза діапазоном")
    vs = rd(os.path.join(APP, "source", "functions", "vox.c"))
    check("BIT_TX_INHIBIT" in vs and "CHANNEL_FLAG_RX_ONLY" in vs and "trxCheckFrequencyInAmateurBand" in vs,
          "Д14а: voxIsEnabled() досі перевіряє саме ці умови (інакше «Без TX» на VOX розійдеться з поведінкою)")
    check("qgSetDim(val, cap, QG_NO_TX, qgTxBlockedWhy(true), dim);" in vx and "qgTxBlockedWhy(true) == NULL" in QG,
          "Д15: VOX сірий «Без TX», коли передача заблокована, і ручка його не перемикає")
    check("qgSetDim(val, cap, QG_NONE, QG_WHY_NOFREE, dim);" in QG, "Д16: «Новий канал» без вільних каналів -- «Немає», внизу «Немає вільних каналів»")
    whys = {k: v for k, v in strs.items() if k.startswith("QG_WHY_")}
    check(len(whys) >= 9 and all(0 < len(v) <= 25 for v in whys.values()),
          "Д17: повні причини вміщуються в нижній рядок дрібним шрифтом (до 25 знаків): %r" % [k for k, v in whys.items() if len(v) > 25])
    check(re.search(r"qgSetDim\(val, cap, [A-Z0-9_]+, dim\)", QG) is None and "if (dim && (qgWhyLong != NULL))" in QG,
          "Д18: кожна сіра плитка має повну причину, і нижній рядок її показує")

    # ---- Е мутанти
    m_lost = check_no_loss(ch_items, ch_vis - {"CH_SCREEN_QUICK_MENU_DELETE"})
    check(m_lost == ["CH_SCREEN_QUICK_MENU_DELETE"], "Е1: мутант (сховано «Видалити канал») ловиться перевіркою А4")
    home2 = dict(HOME)
    home2.pop("VFO_SCREEN_QUICK_MENU_TONE_SCAN")
    m_lost = check_no_loss(vf_items, vf_vis, home2)
    check(m_lost == ["VFO_SCREEN_QUICK_MENU_TONE_SCAN"], "Е2: мутант (плитку «Скан тонів» прибрано) ловиться перевіркою А4")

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
            ("клавіша плитки 5 каналу діє і на VFO", "if (qgTileIsScreenSpecific(t) && (keyFromVfo != qgFromVfo))", "if (0 && (keyFromVfo != qgFromVfo))", "qk_beacon_on_vfo"),
            ("SK2 + цифра зберігає номер плитки без зсуву", "(uint8_t)(QG_QK_ENTRY_BASE + qgSel)", "(uint8_t)(qgSel)", "sk2_bright_green"),
            ("закриття без перевірки меню", "\tif (menuSystemGetCurrentMenuNumber() == MENU_QUICK_GRID)\n\t{\n\t\tmenuSystemPopPreviousMenu();",
             "\tif (1)\n\t{\n\t\tmenuSystemPopPreviousMenu();", "qk_swap_right"),
            ("швидка клавіша не зупиняє сканування", "\tif (qgFromVfo == false)\n\t{\n\t\tuiChannelModeStopScanning();   /* як відкриття меню чи стокового списку */",
             "\tif (0)\n\t{\n\t\tuiChannelModeStopScanning();", "qk_vox_right"),
            ("маяк закриває плитки", "\t\t\taprsModeBeaconHotkey();   /* як SK1+3 на головному екрані */", "\t\t\tqgClose(); aprsModeBeaconHotkey();", "beacon_55"),
            ("під час маяка клавіші плиток діють", "\tif (qgBeaconBusy())\n", "\tif (0)\n", "beacon_busy_keys"),
            ("клавіші плиток діють під карткою", "\tif (uiNotificationIsVisible() && uiNotificationIsSms())\n", "\tif (0)\n", "card_over_grid"),
        ]
        for title, old, mut, scen in mutants:
            ok = old in QG
            mres = keys_run(QG.replace(old, mut, 1))[0] if ok else None
            caught = ok and mres is not None and any(b[0] == scen for b in keys_failures(mres))
            check(caught, "Ж-мутант «%s» ловиться сценарієм %s" % (title, scen))

    # ---- З (беззвучний режим прибрано: довге 0 вільне, у списку під 0 його нема, напису нема)
    for name, src in (("канал", CH), ("VFO", VF)):
        k0 = src.find("else if (KEYCHECK_LONGDOWN(ev->keys, KEY_0) &&")
        g = src.rfind("#if !defined(QUICK_GRID_ENABLED)", 0, k0)
        e = src.find("#endif", g)
        check(k0 > 0 and g > 0 and e > k0 and src.count("else if (KEYCHECK_LONGDOWN(ev->keys, KEY_0) &&") == 1,
              "З1 (%s): довге 0 (беззвучний режим) є лише в збірці без плиток" % name)
        check("qgMuteChanged" not in src and "uiUtilityQgMuteNotify" not in src,
              "З2 (%s): у списку під 0 нема «Без звуку» і його напису" % name)
    check("uiUtilityQgMuteNotify" not in UT, "З3: напису «Без звуку» для списку нема")

    print("test_r149quickgrid: %s (%d перевірок)" % ("ПРОВАЛІВ: %d" % len(FAILS) if FAILS else "усе гаразд", N[0]))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
