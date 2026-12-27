#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_sweep_detect.py -- спектр: автовизначення мод і звук (2026-12-27, після wx10/wx11: FM і DMR тихо, YSF -- миготіння).

СПРАВЖНІ функції з uiVFOMode.c (vfoSweepHeardTick, vfoSweepListenStopDetect) збираються хостовим gcc із заглушками модема й приймача.

Д1  FM: перша секунда -- модем розпізнає, прослуховування тримається незалежно від рівня; на 1 с -- модем вимикається, шапка FM.
Д2  аналог і звичайне FM-прослуховування -- лише коли модем звільнив чип (до того -- чекаємо, VFO не перемикається).
Д3  YSF: розпізнано -- лишаємось у модемі, тримаємось, поки йде виклик; виклик скінчився -- рівень вирішує.
Д4  DMR: шапка DMR, далі FM-прослуховування.
Д5  кінець прослуховування між розпізнаванням і FM: VFO FM повертається в аналог, очікування скинуто.
Д6  AMS модема в режимі розпізнавання FM не грає; на час огляду модем не тримає чип і на VFO YSF.
Д7  DMR: одразу, як модем бачить DMR, -- прийом DMR (будь-який CC і TS); тримається, поки йде виклик; кінець -- фільтри й CC VFO назад.
Д8  фільтр мод: не та мода -- пропуск (YSF, DMR -- одразу; FM -- за секунду); тон CTCSS береться з модема.
Мутанти ловляться.
"""
import os
import re
import shutil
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


def rd(p):
    with open(p, encoding="utf-8") as f:
        return f.read()


def func(text, sig):
    a = text.index(sig + "\n{")
    b = text.index("\n}\n", a) + 3
    return text[a:b]


VFO = rd(os.path.join(SRC, "user_interface", "uiVFOMode.c"))
MODEM = rd(os.path.join(SRC, "functions", "ysf_modem.c"))
SIGS = ["static bool vfoSweepListenStopDetect(void)", "static void vfoSweepListenDmrStart(void)", "static uint8_t vfoSweepHeardTick(void)"]
F = {s: func(VFO, s) for s in SIGS}
DET_MS = re.search(r"#define VFO_SWEEP_DETECT_MS\s+(\d+)U", VFO).group(1)
TRIAL_MS = re.search(r"#define VFO_SWEEP_DMR_TRIAL_MS\s+(\d+)U", VFO).group(1)

HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
enum { RADIO_MODE_ANALOG = 1, RADIO_MODE_DIGITAL = 2 };
enum { SWEEP_HEARD_NONE = 0, SWEEP_HEARD_FM, SWEEP_HEARD_DMR, SWEEP_HEARD_YSF };
enum { YSF_DET_NONE = 0, YSF_DET_FM, YSF_DET_DMR, YSF_DET_YSF };
enum { DMR_STATE_IDLE = 0, DMR_STATE_RX_1 = 1 };
#define DMR_MODE_AUTO 0
#define CHANNEL_FLAG_BW_25K 1
#define VFO_SWEEP_DETECT_MS %(DET)sU
#define VFO_SWEEP_DMR_TRIAL_MS %(TRIAL)sU
#define VFO_SWEEP_HT_NONE 0U
#define VFO_SWEEP_HT_HOLD 1U
#define VFO_SWEEP_HT_SKIP 2U
typedef struct { bool active; uint8_t dt; } ysfCall_t;
static ysfCall_t call; static const ysfCall_t *ysfRxCall(void) { return &call; }
static uint32_t now = 0; static uint32_t ticksGetMillis(void) { return now; }
static bool detectOn = false; static void ysfDetectSet(bool on) { detectOn = on; }
static bool holding = false; static bool ysfModemHolding(void) { return holding; }
static uint16_t tone = 0; static uint16_t ysfModemToneHz10(void) { return tone; }
static uint8_t modemSays = YSF_DET_NONE; static uint8_t ysfModemDetect(uint8_t *dt) { *dt = 0; return modemSays; }
static int mode = RADIO_MODE_DIGITAL; static int modeSets = 0;
static void trxSetModeAndBandwidth(int m, bool bw) { (void)bw; mode = m; modeSets++; }
static struct { uint8_t txColor; uint32_t txFreq; } chan = { 7, 0 }; static typeof(chan) *currentChannelData = &chan;
static int codeplugChannelGetFlag(void *c, int f) { (void)c; (void)f; return 0; }
static uint8_t heard = SWEEP_HEARD_NONE, heardDt = 0;
static void uiVFOModeSweepHeardSet(uint8_t m, uint8_t dt) { heard = m; heardDt = dt; }
static uint8_t uiVFOModeSweepHeard(uint8_t *dt) { *dt = heardDt; return heard; }
static int fmStarts = 0; static void vfoSweepListenFm(uint32_t f) { (void)f; fmStarts++; }
static int tunes = 0; static void vfoSweepTune(uint32_t f) { (void)f; tunes++; }
static bool hrcSweepMonitor = false; static int ccNow = 1; static int ccClears = 0, retunes = 0;
static void trxSetDMRColourCode(uint8_t cc) { ccNow = cc; }
static uint8_t trxGetDMRColourCode(void) { return (uint8_t)ccNow; }
static void HRC6000ClearColorCodeSynchronisation(void) { ccClears++; }
static int ccLocked = 1; static int HRC6000LockedColourCode(void) { return (ccLocked ? ccNow : -1); }
static void trxSetFrequency(uint32_t rx, uint32_t tx, int m) { (void)rx; (void)tx; (void)m; retunes++; }
static int slotState = DMR_STATE_IDLE;
static struct { struct { uint32_t scanSweepCurrentFreq; } Scan; } uiDataGlobal;
static bool vfoSweepListenDetect = false, vfoSweepListenWasFm = false, vfoSweepListenDmr = false, vfoSweepDmrTrial = false;
static uint32_t vfoSweepDmrTrialMs = 0;
static uint8_t vfoSweepListenPending = 0, vfoSweepCfgFilter = 0;
static uint16_t vfoSweepToneHz10 = 0;
static uint32_t vfoSweepDetectStartMs = 0, vfoSweepListenFreq = 14550000U;
%(FUNCS)s
static void start(bool wasFm) { vfoSweepListenDetect = true; vfoSweepListenWasFm = wasFm; mode = RADIO_MODE_DIGITAL; detectOn = true;
	vfoSweepListenPending = 0; vfoSweepListenDmr = false; hrcSweepMonitor = false; heard = SWEEP_HEARD_NONE; heardDt = 0;
	modemSays = YSF_DET_NONE; call.active = false; holding = true; fmStarts = 0; modeSets = 0; tone = 0; vfoSweepToneHz10 = 0;
	slotState = DMR_STATE_IDLE; ccNow = 7; now = 1000; vfoSweepDetectStartMs = now; }
int main(void)
{
	uint8_t h;
	/* Д1/Д2: FM на VFO FM, тон 88.5 */
	start(true); tone = 885;
	now = 1500; h = vfoSweepHeardTick(); printf("fm half ht=%%u det=%%d\n", h, detectOn);
	now = 2000; h = vfoSweepHeardTick(); printf("fm end ht=%%u det=%%d pend=%%u heard=%%u mode=%%d fm=%%d tone=%%u\n", h, detectOn, vfoSweepListenPending, heard, mode, fmStarts, vfoSweepToneHz10);
	now = 2025; h = vfoSweepHeardTick(); printf("fm held ht=%%u mode=%%d fm=%%d dmr=%%d\n", h, mode, fmStarts, vfoSweepListenDmr);
	holding = false; now = 2050; h = vfoSweepHeardTick(); printf("fm free ht=%%u mode=%%d fm=%%d pend=%%u dmr=%%d mon=%%d\n", h, mode, fmStarts, vfoSweepListenPending, vfoSweepListenDmr, hrcSweepMonitor);
	now = 2800; h = vfoSweepHeardTick(); printf("fm trial ht=%%u fm=%%d heard=%%u\n", h, fmStarts, heard);
	now = 2850; h = vfoSweepHeardTick(); printf("fm trial end ht=%%u mode=%%d fm=%%d heard=%%u dmr=%%d mon=%%d cc=%%d\n", h, mode, fmStarts, heard, vfoSweepListenDmr, hrcSweepMonitor, ccNow);
	now = 2875; h = vfoSweepHeardTick(); printf("fm after ht=%%u fm=%%d\n", h, fmStarts);
	/* wx13e: DMR, якого модем не впізнав, -- його приймає чип у спробі */
	start(false); now = 2000; vfoSweepHeardTick(); holding = false; now = 2050; vfoSweepHeardTick();
	slotState = DMR_STATE_RX_1; ccLocked = 0; now = 2300; h = vfoSweepHeardTick(); printf("trial dmr ht=%%u heard=%%u trial=%%d fm=%%d\n", h, heard, vfoSweepDmrTrial, fmStarts);
	slotState = DMR_STATE_IDLE; now = 3500; h = vfoSweepHeardTick(); printf("trial dmr idle ht=%%u fm=%%d dmr=%%d\n", h, fmStarts, vfoSweepListenDmr); ccLocked = 1;
	/* Д3: YSF */
	start(true); modemSays = YSF_DET_YSF; call.active = true;
	now = 1300; h = vfoSweepHeardTick(); now = 5000; h = vfoSweepHeardTick(); printf("ysf call ht=%%u det=%%d heard=%%u fm=%%d\n", h, detectOn, heard, fmStarts);
	modemSays = YSF_DET_NONE; call.active = false; now = 5100; h = vfoSweepHeardTick(); printf("ysf end ht=%%u det=%%d heard=%%u fm=%%d\n", h, detectOn, heard, fmStarts);
	/* Д7: DMR на VFO FM -- одразу, без секунди очікування */
	start(true); modemSays = YSF_DET_DMR;
	now = 1100; h = vfoSweepHeardTick(); printf("dmr seen ht=%%u det=%%d pend=%%u heard=%%u\n", h, detectOn, vfoSweepListenPending, heard);
	holding = false; now = 1125; h = vfoSweepHeardTick(); printf("dmr start ht=%%u dmr=%%d mon=%%d mode=%%d fm=%%d\n", h, vfoSweepListenDmr, hrcSweepMonitor, mode, fmStarts);
	slotState = DMR_STATE_RX_1; ccNow = 5; ccLocked = 0; now = 1400; h = vfoSweepHeardTick(); printf("dmr probe ht=%%u heard=%%u dt=%%u\n", h, heard, heardDt);
	ccLocked = 1; ccNow = 3; now = 1500; h = vfoSweepHeardTick(); printf("dmr call ht=%%u heard=%%u dt=%%u\n", h, heard, heardDt);
	slotState = DMR_STATE_IDLE; now = 9000; h = vfoSweepHeardTick(); printf("dmr idle ht=%%u\n", h);
	{ bool r = vfoSweepListenStopDetect(); printf("dmr stop r=%%d mon=%%d dmr=%%d cc=%%d mode=%%d\n", r, hrcSweepMonitor, vfoSweepListenDmr, ccNow, mode); }
	/* Д5: кінець між розпізнаванням і FM */
	start(true); now = 2000; vfoSweepHeardTick(); { bool r = vfoSweepListenStopDetect();
	printf("stop pend r=%%d mode=%%d pend=%%u det=%%d\n", r, mode, vfoSweepListenPending, detectOn); }
	{ bool r = vfoSweepListenStopDetect(); printf("stop again r=%%d\n", r); }
	/* Д8: фільтр мод */
	vfoSweepCfgFilter = SWEEP_HEARD_FM; start(true); modemSays = YSF_DET_YSF; call.active = true; now = 1100; h = vfoSweepHeardTick(); printf("filt fm ysf ht=%%u\n", h);
	start(true); modemSays = YSF_DET_DMR; now = 1100; h = vfoSweepHeardTick(); printf("filt fm dmr ht=%%u\n", h);
	vfoSweepCfgFilter = SWEEP_HEARD_DMR; start(true); now = 1500; h = vfoSweepHeardTick(); now = 2000; h = vfoSweepHeardTick(); printf("filt dmr fm ht=%%u det=%%d\n", h, detectOn);
	holding = false; now = 2050; vfoSweepHeardTick(); now = 2850; h = vfoSweepHeardTick(); printf("filt dmr trial ht=%%u fm=%%d\n", h, fmStarts);
	vfoSweepCfgFilter = SWEEP_HEARD_FM; start(true); now = 2000; h = vfoSweepHeardTick(); printf("filt fm none ht=%%u pend=%%u\n", h, vfoSweepListenPending);
	vfoSweepCfgFilter = SWEEP_HEARD_YSF; start(true); modemSays = YSF_DET_YSF; call.active = true; now = 1100; h = vfoSweepHeardTick(); printf("filt ysf ysf ht=%%u\n", h);
	vfoSweepCfgFilter = 0;
	return 0;
}
'''

WANT = [
    "fm half ht=1 det=1",
    "fm end ht=1 det=0 pend=2 heard=0 mode=2 fm=0 tone=885",
    "fm held ht=1 mode=2 fm=0 dmr=0",
    "fm free ht=1 mode=2 fm=0 pend=0 dmr=1 mon=1",
    "fm trial ht=1 fm=0 heard=0",
    "fm trial end ht=1 mode=1 fm=1 heard=1 dmr=0 mon=0 cc=7",
    "fm after ht=0 fm=1",
    "trial dmr ht=1 heard=2 trial=0 fm=0",
    "trial dmr idle ht=0 fm=0 dmr=1",
    "ysf call ht=1 det=1 heard=3 fm=0",
    "ysf end ht=0 det=1 heard=3 fm=0",
    "dmr seen ht=1 det=0 pend=2 heard=2",
    "dmr start ht=1 dmr=1 mon=1 mode=2 fm=0",
    "dmr probe ht=1 heard=2 dt=0",
    "dmr call ht=1 heard=2 dt=4",
    "dmr idle ht=0",
    "dmr stop r=1 mon=0 dmr=0 cc=7 mode=1",
    "stop pend r=1 mode=1 pend=0 det=0",
    "stop again r=0",
    "filt fm ysf ht=2",
    "filt fm dmr ht=2",
    "filt dmr fm ht=1 det=0",
    "filt dmr trial ht=2 fm=0",
    "filt fm none ht=1 pend=1",
    "filt ysf ysf ht=1",
]


def run(funcs):
    src = HARNESS % {"DET": DET_MS, "TRIAL": TRIAL_MS, "FUNCS": "\n".join(funcs[s] for s in SIGS)}
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "h.c")
        with open(c, "w", encoding="utf-8") as f:
            f.write(src)
        r = subprocess.run(["gcc", "-std=gnu11", "-w", "-o", os.path.join(t, "h"), c], capture_output=True)
        if r.returncode != 0:
            return None, r.stderr.decode("utf-8", "replace")[-600:]
        r = subprocess.run([os.path.join(t, "h")], capture_output=True, timeout=30)
        return r.stdout.decode("utf-8").splitlines(), ""


if shutil.which("gcc") is None:
    print("test_sweep_detect: ПРОПУСК хостової частини -- немає gcc")
    check(False, "gcc відсутній -- хостова частина не виконана")
else:
    out, err = run(F)
    check(out is not None, "збірка гарнесу: " + err)
    if out is not None:
        for i, w in enumerate(WANT):
            got = out[i] if i < len(out) else None
            check(got == w, "Д%d: очікувано %r, є %r" % (i + 1, w, got))

    def mutant(name, sig, x, y):
        fm = dict(F)
        assert x in fm[sig], (name, "немає фрагмента для мутації")
        fm[sig] = fm[sig].replace(x, y, 1)
        o, e = run(fm)
        check(o is not None, "мутант %r не зібрався: %s" % (name, e[:200]))
        check(o is None or o[:len(WANT)] != WANT, "мутант «%s» НЕ піймано" % name)

    mutant("FM без утримання в першу секунду", SIGS[2], "return ((detecting || ysfRxCall()->active) ? VFO_SWEEP_HT_HOLD : VFO_SWEEP_HT_NONE);",
           "return (ysfRxCall()->active ? VFO_SWEEP_HT_HOLD : VFO_SWEEP_HT_NONE);")
    mutant("аналог до звільнення чипа", SIGS[2], "if (ysfModemHolding())", "if (0)")
    mutant("YSF без утримання під час виклику", SIGS[2], "return ((detecting || ysfRxCall()->active)", "return ((detecting)")
    mutant("кінець під час очікування FM не повертає аналог", SIGS[0],
           "if ((vfoSweepListenDetect == false) && (vfoSweepListenPending == 0U) && (vfoSweepListenDmr == false))", "if (vfoSweepListenDetect == false)")
    mutant("DMR лише через секунду", SIGS[2], "if ((h == SWEEP_HEARD_YSF) || ((h != SWEEP_HEARD_DMR) && detecting))", "if ((h == SWEEP_HEARD_YSF) || detecting)")
    mutant("DMR: фільтри не відновлюються", SIGS[0], "hrcSweepMonitor = false;", ";")
    mutant("DMR: CC VFO не відновлюється", SIGS[0], "trxSetDMRColourCode(currentChannelData->txColor);", ";")
    mutant("фільтр мод не діє", SIGS[2], "if ((vfoSweepCfgFilter != 0U) && (vfoSweepCfgFilter != m))", "if (0)")
    mutant("без спроби DMR на чипі", SIGS[2], "vfoSweepDmrTrial = ((m == SWEEP_HEARD_FM) && (vfoSweepCfgFilter != SWEEP_HEARD_FM));", "vfoSweepDmrTrial = false;")
    mutant("спроба DMR не повертає фільтри", SIGS[2], "hrcSweepMonitor = false;", ";")

# Д6: модем
amsm = re.search(r"static YSF_FAR void amsHalf\(void\)\n\{(.*?)\n\}\n", MODEM, re.S)
check(amsm is not None and "ysfChannelAms(currentChannelData) && (s.detect == 0u)" in amsm.group(1),
      "Д6: AMS модема в режимі розпізнавання FM не грає (FM -- звичайним прослуховуванням)")
tick = func(MODEM, "YSF_FAR bool ysfModemTaskTick(void)")
check("(ysfIsCurrent() && (ysfSweepOn() == false)) || det" in tick, "Д6: на час огляду модем не тримає чип і на VFO YSF")
init = func(VFO, "static void sweepScanInit(void)")
stop = func(VFO, "void uiVFOModeStopScanning(void)")
check("ysfSweepSet(true);" in init and "ysfSweepSet(false);" in stop, "Д6: прапорець огляду -- на вході в спектр і на виході")

# Д9: збереження в канал і відомості (статично; поведінку видно на картинках емулятора)
save = func(VFO, "static void vfoSweepSaveChannel(void)")
check("ysfChannelSet(&ch, true);" in save and "ch.txColor = trxGetDMRColourCode();" in save and "ch.rxTone = ((vfoSweepToneHz10 != 0U)" in save,
      "Д9: канал отримує моду: YSF, DMR з CC сигналу, FM з тоном CTCSS")
check("codeplugAllChannelsIndexIsInUse(idx) == false" in save and "codeplugChannelSaveDataForIndex(idx, &ch)" in save,
      "Д9: перший вільний канал, запис у кодплаг")
he = func(VFO, "static void handleEvent(uiEvent_t *ev)")
check("BUTTONCHECK_DOWN(ev, BUTTON_SK2) &&" in he and "vfoSweepSaveChannel();" in he, "Д9: SK2 + зелена в спектрі -- зберегти")
info = func(VFO, "static bool vfoSweepInfoText(char *b)")
check('strncmp(LinkHead->contact, "ID:", 3)' in info and "LH_ITEM_IS_YSF(LinkHead) == false" in info,
      "Д9: DMR -- позивний з бази або номер ID (не «ID:»), лише записи DMR")
check("(int32_t)(LinkHead->time - vfoSweepListenStartMs) >= 0" in info, "Д9: DMR -- лише абонент, почутий у цьому прослуховуванні")
HRC = rd(os.path.join(SRC, "hardware", "HR-C6000.c"))
check(HRC.count("nonVolatileSettings.dmrCcTsFilter") == 2 and HRC.count("nonVolatileSettings.dmrDestinationFilter") == 2,
      "Д7: HR-C6000 читає фільтри CC/TS і TG лише через HRC_CCTS_FILTER / HRC_DEST_FILTER")

print("test_sweep_detect: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
