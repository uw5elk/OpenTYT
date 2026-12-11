#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R131-DWEDIT (хост): «Меню -> Канали -> Змінити» у «Подвійному прийомі» не збиває картки A і B.
  А   СПРАВЖНІ ccEdit() (menuCodeplug.c), uiChannelModeDualEditBegin() і dualEditRestoreIfDue() (uiChannelMode.c) з моделлю стану (зона, «останній канал»,
      overrideTG, ТГ A/B, картки, вказівник): канал A або B -- без змін зони/last-used/ТГ/буферів, рація на цій картці, деталі відкриті; сторонній канал --
      стокова частина ccEdit() лише при «невидимому» режимі, а після виходу з деталей усе повернуто (A, B, зона, ТГ, overrideTG)
  Б   мутанти: ccEdit пише last-used у випадку 1; картка не стає на B; не відновлено зону; не скинуто dcIsOnB() перед стоковою частиною (dualSwapBufs над сміттям);
      режим не стає «невидимим»
  В   dcIsEnabled() == false під утриманням, блок 18 не чіпається (dual_channel.c, хостова збірка)
  Г   статика: шлях ccEdit() без DUAL_CHANNEL_ENABLED -- стоковий (токени); у деталях і на екрані каналу змін нема
Запуск: python3 tools/test_r131dwedit.py"""
import os, re, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
import test_r97 as T  # noqa
T.COMPAT_A_CHANNEL = False
T.COMPAT_FIX4 = False
T.COMPAT_FIX5 = False
T.COMPAT_FIX6 = False
T.COMPAT_FIX7 = False
import test_r98fix5 as F5  # noqa
T.COMPAT_FIX5 = False
FAILS = []; N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m); print("ПРОВАЛ: " + m)


APP = T.APP
UI = os.path.join(APP, "source", "user_interface")
run_c = F5.run_c; kv = F5.kv

HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#define DUAL_CHANNEL_ENABLED 1
typedef struct { char name[16]; uint32_t rxFreq; uint32_t txFreq; uint8_t chMode; uint8_t libreDMR_Power; } CodeplugChannel_t;
enum { SCAN_TYPE_NORMAL_STEP = 0, SCAN_TYPE_DUAL_CHANNEL = 5, SCAN_STATE_SCANNING = 0, SCAN_STATE_PAUSED = 2, QSO_DISPLAY_DEFAULT_SCREEN = 1, UI_CHANNEL_MODE = 3, MENU_CHANNEL_DETAILS = 23 };
#define SETTINGS_CHANNEL_MODE 0
struct { int16_t currentZone; uint32_t overrideTG; int16_t currentIndexInTRxGroupList[3]; } nonVolatileSettings;
struct { struct { bool active; int scanType; int state; } Scan; int displayQSOState; } uiDataGlobal;
static CodeplugChannel_t channelScreenChannelData, scanNextChannelData, settingsVFOChannel[2], *currentChannelData = &channelScreenChannelData;
static int directChannelNumber = 0, freqReset = 0;
static bool scanNextChannelReady;
static int16_t s_dualTgIdxA; static uint8_t s_dualTgIdxB, s_dualBKeep;
@@STATE@@
static int16_t codeplugGetLastUsedChannelNumberInCurrentZone(void);
static char lg[400];
#define L(...) do { char b_[40]; snprintf(b_, sizeof(b_), __VA_ARGS__); if (lg[0]) strcat(lg, ","); strcat(lg, b_); } while (0)
@@SETTERS@@
#define settingsSet(S, V) _Generic((S), bool: settingsSetBOOL, int8_t: settingsSetINT8, uint8_t: settingsSetUINT8, int16_t: settingsSetINT16, uint16_t: settingsSetUINT16, int32_t: settingsSetINT32, uint32_t: settingsSetUINT32)(&S, V)
/* --- модель DW (dual_channel.c) --- */
static bool dcEn = true, dcHold = false, dcOnB = false, dcPtrB = false, dcAVfo = false, dcBVfo = false, dcTxHold = false;
static int chBnum = 9, chAnum = 5, zoneCount = 4, lastAll = 5, lastZone0 = 2, curZoneIdx = 0;
static bool dcIsEnabled(void) { return dcEn && !dcHold; }
static void dcSetEditHold(bool h) { dcHold = h; L("hold%d", h); }
static bool dcIsOnB(void) { return dcOnB; }
static void dcSetOnB(bool b) { dcOnB = b; }
static bool dcPointerB(void) { return dcPtrB; }
static void dcSetPointerB(bool b) { dcPtrB = b; L("ptr%d", b); }
static bool dcAIsVfo(void) { return dcAVfo; }
static bool dcBIsVfo(void) { return dcBVfo; }
static uint16_t dcChannelB(void) { return (uint16_t)chBnum; }
static void dcSetTxHold(bool h) { dcTxHold = h; }
static uint16_t dualChannelA(void) { return (uint16_t)codeplugGetLastUsedChannelNumberInCurrentZone(); }
/* «останній канал зони»: зона 0 -- звичайна (A = lastZone0), зона «Всі канали» (індекс 3) -- lastAll */
static int16_t codeplugGetLastUsedChannelNumberInCurrentZone(void) { return (int16_t)(nonVolatileSettings.currentZone == 3 ? lastAll : lastZone0); }
static int16_t codeplugGetLastUsedChannelInZone(int z) { return (int16_t)(z == -1 ? lastAll : lastZone0); }
static void codeplugSetLastUsedChannelInZone(int z, int16_t v) { if (z == -1) lastAll = v; else lastZone0 = v; L("last%d=%d", z, v); }
static bool codeplugSaveLastUsedChannelInZone(void) { L("lastSave"); return true; }
static int codeplugZonesGetCount(void) { return zoneCount; }
static void settingsSaveIfNeeded(bool f) { (void)f; L("save"); }
static void uiChannelInitializeCurrentZone(void) { L("zoneInit%d", nonVolatileSettings.currentZone); }
static void freqEnterReset(void) { freqReset++; }
static void lastHeardClearLastID(void) {}
static void uiChannelModeUpdateScreen(int x) { (void)x; L("scr"); }
static void menuSystemPopAllAndDisplaySpecificRootMenu(int m, bool f) { (void)m; (void)f; L("popAll"); if (dcIsEnabled() == false && nonVolatileSettings.currentZone != 3) {} }
static void menuSystemPushNewMenu(int m) { (void)m; L("push"); }
/* буфери: що в канальному буфері (id каналу) і де копія A/B */
static int bufCh = 5, nextCh = 0;   /* канальний буфер / scanNextChannelData: номер каналу, 0 -- порожньо */
static bool dualBufHoldsB(void) { return (dcOnB && (currentChannelData == &channelScreenChannelData)); }
static void dualTune(bool toB)
{
	L("T%d", toB);
	if (toB) { if (!dcOnB) { nextCh = bufCh; bufCh = chBnum; } s_dualBKeep = 1; }
	else if (dcOnB && dualBufHoldsB()) { int t = bufCh; bufCh = nextCh; nextCh = t; L("swap"); }   /* dualSwapBufs над буфером -- справжній обмін */
	dcOnB = toB; currentChannelData = &channelScreenChannelData;
}
static void uiChannelModeLoadChannelData(bool mem, bool x) { (void)x; if (!mem) { bufCh = (nonVolatileSettings.currentZone == 3 ? lastAll : lastZone0); } L("load%d", mem); }
@@FNS@@
static void setup(void)
{
	lg[0] = 0; memset(&nonVolatileSettings, 0, sizeof(nonVolatileSettings)); memset(&uiDataGlobal, 0, sizeof(uiDataGlobal));
	dcEn = true; dcHold = false; dcOnB = false; dcPtrB = false; dcAVfo = false; dcBVfo = false; dcTxHold = false;
	chBnum = 9; lastAll = 5; lastZone0 = 5; zoneCount = 4; nonVolatileSettings.currentZone = 0; nonVolatileSettings.overrideTG = 77;
	nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE] = 2; s_dualTgIdxA = 2; s_dualTgIdxB = 4; s_dualBKeep = 0;
	bufCh = 5; nextCh = 0; directChannelNumber = 0; freqReset = 0; channelScreenChannelData.rxFreq = 100; currentChannelData = &channelScreenChannelData;
	uiDataGlobal.Scan.active = true; uiDataGlobal.Scan.scanType = SCAN_TYPE_DUAL_CHANNEL; uiDataGlobal.displayQSOState = 0; setCalls = 0;
}
static void st(const char *t)
{
	printf("%s=zone%d,last0=%d,lastAll=%d,tgA=%d,tgB=%d,tg=%d,ovr=%d,onB%d,ptr%d,hold%d,buf%d,keep%d,scan%d,rx%d,A%d\n", t, nonVolatileSettings.currentZone, lastZone0, lastAll,
	       s_dualTgIdxA, s_dualTgIdxB, nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE], (int)nonVolatileSettings.overrideTG, dcOnB, dcPtrB, dcHold, bufCh, s_dualBKeep, uiDataGlobal.Scan.active, (int)channelScreenChannelData.rxFreq, dualChannelA());
}
/* перший виклик uiChannelMode() після виходу з деталей */
static void afterDetails(void) { dualEditRestoreIfDue(); }
int main(void)
{
@@MAIN@@
	return 0;
}
"""

MAIN = r"""
	/* a1: A=5, B=9, обрана B (рація на B), ccEdit(9): нічого не змінено, деталі відкриті, рація на B */
	setup(); dcOnB = true; dcPtrB = true; bufCh = 9; nextCh = 5; s_dualBKeep = 1; nonVolatileSettings.currentIndexInTRxGroupList[0] = 4; ccEdit_set_ch(9); ccEdit(); printf("a1log=%s\n", lg); st("a1");
	lg[0] = 0; afterDetails(); printf("a1after=%s\n", lg); st("a1b");
	/* a2: обрана A (рація на A), ccEdit(5): рація на A, зона/last-used/ТГ не чіпані */
	setup(); ccEdit_set_ch(5); ccEdit(); printf("a2log=%s\n", lg); st("a2");
	/* a3: рація на A, вказівник на A, ccEdit(9) (B не обрана): рація стає на B, вказівник -- на B */
	setup(); ccEdit_set_ch(9); ccEdit(); printf("a3log=%s\n", lg); st("a3");
	/* a4: сторонній канал 7, A у зоні 0, B (9) з іншої зони, рація на B: стокова частина, після деталей усе повернуто */
	setup(); dcOnB = true; dcPtrB = true; bufCh = 9; nextCh = 5; s_dualBKeep = 1; nonVolatileSettings.currentIndexInTRxGroupList[0] = 6; ccEdit_set_ch(7); ccEdit(); st("a4in"); printf("a4log=%s\n", lg);
	lg[0] = 0; afterDetails(); printf("a4after=%s\n", lg); st("a4out");
	/* a5: те саме при зоні «Всі канали» (індекс 3): last-used(-1) відновлено */
	setup(); nonVolatileSettings.currentZone = 3; lastAll = 5; ccEdit_set_ch(7); ccEdit(); st("a5in"); lg[0] = 0; afterDetails(); st("a5out");
	/* a6: режим вимкнено під час деталей: нічого не відновлюємо, утримання знято */
	setup(); ccEdit_set_ch(7); ccEdit(); dcEn = false; lg[0] = 0; afterDetails(); st("a6"); printf("a6log=%s\n", lg);
	/* a7: режим вимкнено до «Змінити»: стокова ccEdit() без жодного стану режиму */
	setup(); dcEn = false; ccEdit_set_ch(7); ccEdit(); st("a7"); printf("a7log=%s\n", lg);
	/* a8: A = VFO (канальний буфер -- не A): сторонній канал -- відновлення повертає A на VFO */
	setup(); dcAVfo = true; ccEdit_set_ch(7); ccEdit(); lg[0] = 0; afterDetails(); st("a8"); printf("a8log=%s\n", lg);
	/* a9: другий виклик afterDetails без нового ccEdit -- нічого не робить (одноразово) */
	setup(); ccEdit_set_ch(7); ccEdit(); afterDetails(); lg[0] = 0; afterDetails(); printf("a9=%s\n", lg);
	/* a10: A==B (той самий канал 5), вказівник на A: ccEdit(5) -- картка з вказівником (A) */
	setup(); chBnum = 5; dcPtrB = false; ccEdit_set_ch(5); ccEdit(); printf("a10log=%s\n", lg);
	setup(); chBnum = 5; dcPtrB = true; ccEdit_set_ch(5); ccEdit(); printf("a10b=%s\n", lg);
"""


STATE = "static uint8_t s_dualEdOn; static int16_t s_dualEdZone, s_dualEdAll; static uint32_t s_dualEdOvr;"


def build(fns, state=STATE, main=MAIN):
    return HARNESS.replace("@@STATE@@", state).replace("@@SETTERS@@", F5.SETTERS).replace("@@FNS@@", "\n".join(fns)).replace("@@MAIN@@", main)


def run(fns, main=MAIN):
    return kv(run_c(build(fns, main=main)))


def carve(text, sig):
    f = T.carve_fn(text, sig)
    return f


def main():
    uic = T.rd(os.path.join(UI, "uiChannelMode.c"))
    mcp = T.rd(os.path.join(UI, "menuCodeplug.c"))
    dcc = T.rd(os.path.join(APP, "source", "functions", "dual_channel.c"))
    mst = T.rd(os.path.join(APP, "include", "user_interface", "menuSystem.h"))

    fb = carve(uic, "bool uiChannelModeDualEditBegin(int ch)")
    fr = carve(uic, "static void dualEditRestoreIfDue(void)")
    fe = carve(mcp, "static void ccEdit(void)")
    check(all((fb, fr, fe)), "А: uiChannelModeDualEditBegin / dualEditRestoreIfDue / ccEdit знайдено")
    if not all((fb, fr, fe)):
        return
    # ccEdit у гарнесі: ccChannel() замінено змінною; хук DUAL_CHANNEL_ENABLED залишено як є
    fe_h = fe.replace("int ch = ccChannel();", "int ch = g_ccCh;")
    pre = "static int g_ccCh; static void ccEdit_set_ch(int c) { g_ccCh = c; }\n"
    chan = pre + "static int ccChannelDummy(void) { return g_ccCh; }\n"
    fns = [chan, fb, fr, fe_h]

    o = run(fns)
    # --- випадок 1: канал B / A ---
    st1 = o.get("a1", ""); log1 = o.get("a1log", "")
    check("zone0,last0=5,lastAll=5,tgA=2,tgB=4,tg=4,ovr=77,onB1,ptr1,hold0,buf9,keep1" in st1,
          "А1: ccEdit(B), обрана B: зона/last-used/ТГ/overrideTG/буфери НЕ змінені, рація лишилась на B, режим видимий: %s" % st1)
    check("popAll" in log1 and log1.endswith("push") and "last" not in log1 and "lastSave" not in log1 and "save" not in log1,
          "А1: деталі відкрито (popAll + push), last-used і налаштування не писались: %s" % log1)
    check(o.get("a1after", "") == "", "А1: після виходу з деталей нічого не відновлюється (випадок 1 стану не має): %s" % o.get("a1after"))
    st2 = o.get("a2", "")
    check("zone0,last0=5,lastAll=5,tgA=2,tgB=4,tg=2,ovr=77,onB0,ptr0,hold0,buf5,keep0" in st2 and "popAll" in o.get("a2log", ""),
          "А2: ccEdit(A), обрана A: нічого не змінено, рація на A: %s" % st2)
    st3 = o.get("a3", "")
    check("ptr1" in o.get("a3log", "") and "T1" in o.get("a3log", "") and "onB1,ptr1" in st3 and "zone0,last0=5,lastAll=5" in st3,
          "А3: ccEdit(B) при вказівнику на A: рація й вказівник на B, зона/last-used не чіпані: %s | %s" % (st3, o.get("a3log")))
    # --- випадок 2: сторонній канал ---
    sin = o.get("a4in", "")
    check("onB0" in sin and "hold1" in sin and "keep0" in sin and "zone3" in sin and "lastAll=7" in sin and "ovr=0" in sin and "tgB=6" in sin and "tg=0" in sin,
          "А4: сторонній канал: режим «невидимий», dcIsOnB() скинуто, буфери порожні, стокова частина виконана (зона «Всі канали», last-used(-1)=7, overrideTG=0): %s" % sin)
    sout = o.get("a4out", "")
    check("zone0,last0=5,lastAll=5,tgA=2,tgB=6,tg=2,ovr=77,onB0,ptr1,hold0,buf5" in sout,
          "А4: після деталей: зона, last-used(-1) = колишній, overrideTG, ТГ A і B повернуто; A = 5 (з кодплага), вказівник на B, режим видимий: %s" % sout)
    a5 = o.get("a5out", "")
    check("zone3,last0=5,lastAll=5" in a5 and "hold0" in a5 and "A5" in a5, "А5: зона «Всі канали»: last-used(-1) повернуто на A=5: %s" % a5)
    a6 = o.get("a6", "")
    check("hold0" in a6 and "zone3" in a6 and o.get("a6log", "") == "hold0", "А6: режим вимкнено під час деталей -- утримання знято, нічого не відновлено: %s | %s" % (a6, o.get("a6log")))
    check("hold0" in o.get("a7", "") and "zone3" in o.get("a7", "") and "hold" not in o.get("a7log", ""), "А7: режим вимкнено: ccEdit() стокова, утримання не чіпається: %s | %s" % (o.get("a7"), o.get("a7log")))
    a8 = o.get("a8log", "")
    check("T0" in a8 and "load" not in a8 and "hold0" in o.get("a8", ""), "А8: A = VFO: після деталей A налаштовується через dualTune(0) (ізольований VFO), не стоковим завантаженням: %s" % a8)
    check(o.get("a9") == "", "А9: відновлення одноразове: %s" % o.get("a9"))
    check("T" not in o.get("a10log", "") and "ptr0" in o.get("a10log", "") and "ptr1" in o.get("a10b", ""), "А10: A == B (канал 5): береться картка з вказівником: %s | %s" % (o.get("a10log"), o.get("a10b")))

    # --- мутанти ---
    def mut(name, which, new, keys, want_diff):
        f2 = list(fns); old = f2[which]
        f2[which] = new(old) if callable(new) else old.replace(*new)
        mo = run(f2)
        changed = f2[which] != old
        check(changed and any(mo.get(k) != o.get(k) for k in keys), "Б (мутант): %s -- ловиться" % name)

    # ccEdit без хука -- стокова поведінка в усіх випадках (випадок 1 збиває A)
    mut("ccEdit без хука режиму (стара поведінка)", 3, lambda f: re.sub(r"#if defined\(DUAL_CHANNEL_ENABLED\).*?#endif", "", f, flags=re.S), ("a1", "a2"), True)
    mut("випадок 1 пише last-used", 1, ("dcSetPointerB(toB);", "dcSetPointerB(toB); codeplugSetLastUsedChannelInZone(-1, (int16_t)ch);"), ("a1",), True)
    mut("картка не стає на B (немає dualTune)", 1, ("if (dcIsOnB() != toB)\n\t\t{\n\t\t\tdualTune(toB);\n\t\t}", ""), ("a3",), True)
    mut("не відновлено зону", 2, ("settingsSet(nonVolatileSettings.currentZone, s_dualEdZone);", ""), ("a4out",), True)
    mut("не відновлено last-used(-1)", 2, ("codeplugSetLastUsedChannelInZone(-1, s_dualEdAll);", ""), ("a5out",), True)
    mut("не відновлено overrideTG", 2, ("settingsSet(nonVolatileSettings.overrideTG, s_dualEdOvr);", ""), ("a4out",), True)
    mut("не відновлено ТГ A", 2, ("settingsSet(nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE], s_dualTgIdxA);", ""), ("a4out",), True)
    mut("не скинуто dcIsOnB() перед стоковою частиною", 1, ("dcSetOnB(false);\n\ts_dualBKeep = 0U;", "s_dualBKeep = 0U;"), ("a4in",), True)
    mut("режим не «невидимий» (немає dcSetEditHold)", 1, ("dcSetEditHold(true);", ""), ("a4in",), True)
    mut("утримання не знімається після деталей", 2, ("dcSetEditHold(false);", ""), ("a4out",), True)
    mut("A = VFO: стокове завантаження замість dualTune(0)", 2, ("if (dcAIsVfo())", "if (0)"), ("a8log",), True)
    mut("TG B не зберігається перед скиданням", 1, ("s_dualTgIdxB = (uint8_t)nonVolatileSettings.currentIndexInTRxGroupList[SETTINGS_CHANNEL_MODE];", ""), ("a4out",), True)

    # --- В/Г: статика ---
    check("static uint8_t s_dcEditHold;" in dcc and "return ((s_dc.enabled != 0U) && (s_dcEditHold == 0U));" in dcc, "В1: dcIsEnabled() враховує RAM-утримання (s_dcEditHold)")
    i = dcc.index("void dcSetEditHold"); j = dcc.index("bool dcIsEnabled")
    check("codeplug" not in dcc[i:j] and "dcFlush" not in dcc[i:j] and "markDirty" not in dcc[i:j], "В2: dcSetEditHold() лише RAM -- блок 18 не чіпає, відкладеного запису не ставить")
    check("s_dcEditHold = 0U;   /* R131 */" in dcc, "В3: dcLoad() скидає утримання")
    check("bool uiChannelModeDualEditBegin(int ch);" in mst, "Г1: оголошено в menuSystem.h під DUAL_CHANNEL_ENABLED")
    k = mst.index("bool uiChannelModeDualOnVfo(void);"); d0 = mst.rfind("#if defined(DUAL_CHANNEL_ENABLED)", 0, k); d1 = mst.index("#else", k)
    check(d0 >= 0 and d0 < mst.index("uiChannelModeDualEditBegin") < d1, "Г1: оголошення саме в блоці #if DUAL_CHANNEL_ENABLED")
    check(re.search(r"#if defined\(DUAL_CHANNEL_ENABLED\)\s*\n\s*if \(uiChannelModeDualEditBegin\(ch\)\)", mcp) is not None, "Г2: хук у ccEdit() під DUAL_CHANNEL_ENABLED")
    m = re.search(r"static void ccEdit\(void\)\s*\{.*?\n\}", mcp, re.S)
    stock = re.sub(r"#if defined\(DUAL_CHANNEL_ENABLED\).*?#endif\n", "", m.group(0), flags=re.S)
    check(all(s in stock for s in ("settingsSet(nonVolatileSettings.overrideTG, 0);", "codeplugSetLastUsedChannelInZone(-1, (int16_t)ch);", "channelScreenChannelData.rxFreq = 0x00;",
                                   "menuSystemPopAllAndDisplaySpecificRootMenu(UI_CHANNEL_MODE, true);", "menuSystemPushNewMenu(MENU_CHANNEL_DETAILS);")),
          "Г3: без DUAL_CHANNEL_ENABLED ccEdit() -- стокова (усі п'ять кроків на місці)")
    check(re.search(r"menuChannelExitStatus = MENU_STATUS_SUCCESS;\n#if defined\(DUAL_CHANNEL_ENABLED\)\n\t\tdualEditRestoreIfDue\(\);", uic) is not None,
          "Г4: dualEditRestoreIfDue() викликається на початку КОЖНОГО не першого запуску uiChannelMode()")
    check(len(re.findall(r"^\s*dualEditRestoreIfDue\(\);", uic, re.M)) == 1, "Г4: рівно один виклик dualEditRestoreIfDue()")
    # нічого в деталях/екрані каналу не змінено: нові змінні тільки перелічені
    for v in ("s_dualEdOn", "s_dualEdZone", "s_dualEdAll", "s_dualEdOvr"):
        check(re.search(r"static (u?int(8|16|32)_t)\s+%s;" % v, uic) is not None, "Г5: змінна %s оголошена (1+2+2+4 = 9 Б .bss, не CCM)" % v)


if __name__ == "__main__":
    main()
    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    sys.exit(1 if FAILS else 0)
