#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r125fix2.py -- R125-FIX2: точна частота сигналу (за піком, не за порогом) + крок VFO, шапка «Від–До», цифри меж, маркер піку.

СПРАВЖНІ функції з uiVFOMode.c / uiUtilities.c / menuSystem.c збираються хостовим gcc (чотири гарнеси):

Г1  огляд + домір (vfoSweepDetect ... vfoSweepRefine* / vfoSweepSnapToStep / блок / пропуск) з моделлю АЧХ ПЧ: плоска +-6,25 кГц, далі
    схил 4 відліки (~4,7 дБ) на кГц, шум 35, поріг 43. Сигнал 153.200 слабкий (48) / середній (60) / сильний (85, ~S9+30, вище порогу
    на +-16,75 кГц), «Від–До» 153.000(+зсув)-160.500 (N = 4, крок ~11,7 кГц), «Центр» 3,1 кГц і 0,2 кГц, з «шумом» відліків і без.
    Ф1  результат рівно 153.20000 при кроці VFO 12,5 кГц; центр ДО округлення -- не далі 2 кГц (найгірше -- друкується);
    Ф2  поза сіткою: 153.2125 (крок 12,5), 153.20625 (крок 6,25) -- саме вони (не «кругле» число);
    Ф3  межі: «Від» 153.010, крок 50 кГц -- найближче кратне (153.000) поза «Від–До» -> 153.050; домір не міряє нижче «Від»;
    Ф4  блок * і пропуск # -- від округленої частоти (запис = 153.200, сигнал поза сіткою 153.2058); наступний прохід не слухає;
        PTT бере vfoSweepListenFreq (= округлена) -- статично;
    Ф5  гіпотеза R125-FIX2 п.1: СТАРИЙ домір (база R125-FIX1, з git) на сильному сигналі дає зсув центру > 5 кГц униз (нема коміту -- ПРОПУСК).
Г2  шапка: headerSweepRangeText / headerSweepPowerFits -- «153.0-160.5» для кратних 100 кГц, інакше 15 символів; потужність лише без
    перетину, напис не доходить до заряду/годинника.
Г3  цифри меж: vfoSweepSettingsKey з ТІЄЮ подією, яку дає клавіатура MD-UV380 (keyboard.c: натиск -- KEY_MOD_DOWN|KEY_MOD_PRESS,
    коротке відпускання -- лише KEY_MOD_UP): «Від» 153000 -> 153.000 МГц, «До» -- так само; на інших пунктах цифри нічого не роблять.
Г4  маркер піку: vfoSweepSampleForFreq (зворотне до vfoSweepFreqForSample, «Від–До» і «Центр»), vfoSweepMarkListened (▼ над стовпчиком
    сигналу, підпис = його частота), фільтр шуму на N > 1; маркера середини в «Від–До» нема (статично).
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
INC = os.path.join(FW, "application", "include")
FAILS = []
N = [0]
BASE = "fcb5a2c"   # R125-FIX1 у main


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
UU = rd(os.path.join(SRC, "user_interface", "uiUtilities.c"))
MS = rd(os.path.join(SRC, "user_interface", "menuSystem.c"))
CP = rd(os.path.join(SRC, "functions", "codeplug.c"))
TABLE = re.search(r"const int VFO_SWEEP_SCAN_RANGE_SAMPLE_STEP_TABLE\[7\] = \{[^}]*\};", CP).group(0)
STEPT = re.search(r"const int VFO_FREQ_STEP_TABLE\[8\] = \{[^}]*\};", CP).group(0)
HAVE_GCC = shutil.which("gcc") is not None


def defs_of(text):
    return "\n".join(l.split("//")[0] for l in text.splitlines()
                     if re.match(r"#define (VFO_SWEEP_(THRESH|PRIME|LISTEN_HANG|BLOCK|AUTO|WIDE_SUB)\w*)\s", l))


def r125block(text):
    return text[text.index("// ---- R125-SPECTRUM: «Від–До»"):text.index("/* R120-SPECTRUM: vfoSweepAvg[160]")]


def gcc_run(src, stdin=b"", tag=""):
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "h.c")
        with open(c, "wb") as f:
            f.write(src.encode("cp1251", errors="replace"))
        r = subprocess.run(["gcc", "-std=gnu11", "-w", "-I", INC, "-o", os.path.join(t, "h"), c], capture_output=True)
        if r.returncode != 0:
            return None, r.stderr.decode("utf-8", "replace")[-900:]
        r = subprocess.run([os.path.join(t, "h")], input=stdin, capture_output=True, timeout=120)
        return r.stdout.decode("cp1251", "replace"), ""


# ======================================================================================== Г1: домір
COMMON_SIGS = ["static uint8_t vfoSweepSubSamples(void)", "static int vfoSweepSubStep(void)", "static uint32_t vfoSweepSpan(void)",
               "static uint32_t vfoSweepFreqForOrdinal(int32_t ordinal)", "static uint32_t vfoSweepFreqForSample(int16_t index)",
               "static uint32_t vfoSweepMeasureStep(void)", "static bool vfoSweepNear(uint32_t entry, uint32_t f)",
               "static bool vfoSweepIsBlocked(uint32_t f)", "static bool vfoSweepIsSkipped(uint32_t f)",
               "static uint32_t vfoSweepSignalEntry(uint32_t centre)", "static void vfoSweepBlockAdd(uint32_t f)", "static void vfoSweepBlockClear(void)",
               "static bool vfoSweepRangeValid(uint32_t lo, uint32_t hi)", "static void vfoSweepRangeSetup(void)",
               "static void vfoSweepTune(uint32_t f)", "static void vfoSweepListenFm(uint32_t f)", "static void vfoSweepStartListening(uint32_t f)", "static void vfoSweepStopListening(void)"]
NEW_SIGS = ["static bool vfoSweepFreqAllowed(uint32_t f, uint32_t ref)", "static bool vfoSweepRefineKOk(int k)", "static void vfoSweepRefineTuneK(int k)",
            "static uint8_t vfoSweepRefineDrop(void)", "static bool vfoSweepRefineBelow(uint8_t level)", "static uint32_t vfoSweepSnapToStep(uint32_t c)",
            "static void vfoSweepRefineDone(void)", "static void vfoSweepRefineBeginUp(void)", "static void vfoSweepRefineBeginDown(void)",
            "static void vfoSweepRefineStart(void)", "static bool vfoSweepRefineStep(uint8_t level)", "static bool vfoSweepDetect(uint8_t level)"]
OLD_SIGS = ["static int16_t vfoSweepRefineDownMax(void)", "static void vfoSweepRefineDone(void)", "static bool vfoSweepRefineStep(uint8_t level)",
            "static bool vfoSweepDetect(uint8_t level)"]

H1 = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdbool.h>
#define MIN(a,b) (((a)<(b))?(a):(b))
#define MAX(a,b) (((a)>(b))?(a):(b))
#define SAFE_MIN(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a < _b ? _a : _b; })
#define SAFE_MAX(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a > _b ? _a : _b; })
#define VFO_SWEEP_NUM_SAMPLES 160
#define VFO_SWEEP_PIXELS_PER_STEP 4
#define VFO_SWEEP_GRAPH_START_Y 10
#define VFO_SWEEP_GRAPH_HEIGHT_Y 78
#define FREQUENCY_OUT_OF_BAND (-1)
#define RADIO_MODE_ANALOG 1
#define RADIO_MODE_DIGITAL 2
#define RADIO_DEVICE_PRIMARY 0
#define RADIO_BAND_UHF 2
#define TRX_RX_FREQ_BAND 0
#define AUDIO_AMP_CHANNEL_RF 1
#define LED_GREEN 0
#define CSS_TYPE_NONE 0
#define CODEPLUG_CSS_TONE_NONE 0xFFFF
#define DMR_MODE_AUTO 0
#define DMR_MODE_DMO 1
#define CHANNEL_FLAG_FORCE_DMO 1
#define VFO_SWEEP_STEP_TIME_ACTIVE 6
%(DEFS)s
%(TABLE)s
%(STEPT)s
typedef struct { uint32_t start; uint32_t timeout; } ticksTimer_t;
static uint32_t NOW = 0;
static uint32_t ticksGetMillis(void) { return NOW; }
static void ticksTimerStart(ticksTimer_t *t, uint32_t ms) { t->start = NOW; t->timeout = ms; }
static bool ticksTimerHasExpired(ticksTimer_t *t) { return (NOW - t->start) >= t->timeout; }
typedef struct { uint16_t rxTone; uint32_t txFreq; uint32_t rxFreq; int chMode; uint8_t VFOflag5; } chan_t;
static chan_t chanData = { 0xFFFF, 15320000U, 15320000U, RADIO_MODE_ANALOG, 0x40 }; static chan_t *currentChannelData = &chanData;
static struct { struct { uint32_t scanSweepCurrentFreq; ticksTimer_t timer; int sweepStepSizeIndex; int sweepSampleIndex; int sweepSampleIndexIncrement; } Scan; } uiDataGlobal;
static struct { uint32_t vfoScanLow[2]; uint32_t vfoScanHigh[2]; int currentVFONumber; } nonVolatileSettings;
static struct { int trxCurrentBand[2]; } radioDevices[1];
static int mode = RADIO_MODE_ANALOG; static int amp = 0; static uint32_t tuned = 0; static long tunes = 0;
static uint32_t tunedMin = 0xFFFFFFFFU, tunedMax = 0;
static int trxGetMode(void) { return mode; }
static void trxSetModeAndBandwidth(int m, bool bw) { (void)bw; mode = m; }
static void trxSetFrequency(uint32_t rx, uint32_t tx, int d) { (void)tx; (void)d; tuned = rx; tunes++; if (rx < tunedMin) tunedMin = rx; if (rx > tunedMax) tunedMax = rx; }
static int codeplugGetCSSType(uint16_t t) { return (t == 0xFFFF) ? CSS_TYPE_NONE : 1; }
static void trxSetRxCSS(int dev, uint16_t t) { (void)dev; (void)t; }
static void radioSetAudioPath(bool fm) { (void)fm; }
static void audioAmpEnable(int c) { (void)c; amp = 1; }
static void LedWrite(int l, int v) { (void)l; (void)v; } static void displayLightTrigger(bool k) { (void)k; } static void settingsSetVFODirty(void) {}
static void trxTerminateCheckAnalogSquelch(int d) { (void)d; amp = 0; }
static int codeplugChannelGetFlag(chan_t *c, int f) { (void)c; (void)f; return 0; }
static int trxGetBandFromFrequency(int f) { if ((f >= 13600000) && (f <= 17400000)) return 0; if ((f >= 40000000) && (f <= 48000000)) return 2; return -1; }
static void vfoSweepDrawLastFound(bool r) { (void)r; }
static void vfoSweepDrawSample(int i) { (void)i; }
static void vfoSweepDrawListenTime(bool c) { (void)c; }
static void vfoSweepDrawSmeter(bool c, bool r) { (void)c; (void)r; }
static void vfoSweepSmeterTick(void) { }
static uint32_t markF = 0; static int markL = -1;
static void vfoSweepMarkListened(uint32_t f, uint8_t l) { markF = f; markL = l; }
static bool vfoSweepWide = false; static uint8_t vfoSweepSubIndex = 0, vfoSweepColumnPeak = 0;
static bool vfoSweepAutoScroll = false, vfoSweepScrollPending = false;
static uint8_t vfoSweepSamples[VFO_SWEEP_NUM_SAMPLES];
static bool vfoSweepListening = false; static ticksTimer_t vfoSweepListenTimer; static uint32_t vfoSweepListenFreq = 0;
static uint8_t vfoSweepThreshold = 255; static bool vfoSweepThresholdManual = false, vfoSweepConfirmPending = false;
static bool vfoSweepListenModeSwitched = false, vfoSweepListenCssOff = false; static uint32_t vfoSweepLastFoundFreq = 0;
static uint32_t vfoSweepBlocked[VFO_SWEEP_BLOCK_NUM]; static uint8_t vfoSweepBlockedNext = 0, vfoSweepBlockedCount = 0;
%(R125)s
static void vfoSweepStopListening(void);
static void vfoSweepStartListening(uint32_t f);
%(FUNCS)s

/* ---- модель АЧХ ПЧ: плоска +-6,25 кГц, далі 4 відліки на кГц; шум 35 ---- */
static long SIG_F = 0; static int SIG_L = 0, JIT = 0;
static uint8_t levelAt(uint32_t f)
{
	long d = labs((long)f - SIG_F);
	int l = (d <= 625) ? SIG_L : (SIG_L - (int)(((d - 625) * 4) / 100));
	if ((SIG_F == 0) || (l < 35)) l = 35;
	if (JIT) l += (int)(((f / 97U) * 7U) %% 3U) - 1;
	return (uint8_t)l;
}
static int lastOrd = 0;
static uint32_t passFrom(int startOrd)
{
	int n = vfoSweepSubSamples();
	for (int ord = startOrd; ord < VFO_SWEEP_NUM_SAMPLES * n; ord++)
	{
		uiDataGlobal.Scan.sweepSampleIndex = ord / n;
		uiDataGlobal.Scan.scanSweepCurrentFreq = vfoSweepFreqForOrdinal(ord);
		tuned = uiDataGlobal.Scan.scanSweepCurrentFreq;
		int guard = 0;
		while (vfoSweepDetect(levelAt(tuned)))
		{
			if (vfoSweepListening) { lastOrd = ord; return vfoSweepListenFreq; }
			if (++guard > 300) break;
		}
	}
	return 0;
}

int main(void)
{
	char cmd[16];
	unsigned lo, hi, flag; int stepIdx, lvl, jit, rng; long fs;
	vfoSweepThreshold = 43;
	while (scanf("%%15s", cmd) == 1)
	{
		/* run <range 0/1> <lo> <hi> <stepIdx> <vfoflag5> <Fs> <level> <jitter> */
		if (strcmp(cmd, "run") == 0)
		{
			scanf("%%d %%u %%u %%d %%u %%ld %%d %%d", &rng, &lo, &hi, &stepIdx, &flag, &fs, &lvl, &jit);
			vfoSweepStopListening(); vfoSweepBlockClear(); vfoSweepSkip = 0;
			nonVolatileSettings.vfoScanLow[0] = lo; nonVolatileSettings.vfoScanHigh[0] = hi;
			vfoSweepCfgRange = (rng != 0); vfoSweepRangeSetup();
			if (!rng) { vfoSweepRangeActive = false; vfoSweepRangeN = 1; chanData.rxFreq = lo; }
			uiDataGlobal.Scan.sweepStepSizeIndex = stepIdx; chanData.VFOflag5 = (uint8_t)flag;
			SIG_F = fs; SIG_L = lvl; JIT = jit; tunedMin = 0xFFFFFFFFU; tunedMax = 0;
			uint32_t r = passFrom(0);
			long raw = (long)uiDataGlobal.Scan.scanSweepCurrentFreq + (vfoSweepRefineLo + vfoSweepRefineHi) / 2;
			printf("res listen=%%u raw=%%ld tmin=%%u tmax=%%u ent=%%u mark=%%u\n", r, raw, tunedMin, tunedMax,
				(unsigned)(vfoSweepSignalEntry(vfoSweepListenFreq) & VFO_SWEEP_ENTRY_FREQ_MASK), markF);
		}
		/* block: * на тому, що слухаємо, і новий прохід; skip: # і решта проходу */
		else if (strcmp(cmd, "block") == 0)
		{
			vfoSweepBlockAdd(vfoSweepSignalEntry(vfoSweepListenFreq)); vfoSweepStopListening();
			uint32_t r2 = passFrom(0); printf("block again=%%u\n", r2); vfoSweepStopListening();
		}
		else if (strcmp(cmd, "skip") == 0)
		{
			vfoSweepSkip = vfoSweepSignalEntry(vfoSweepListenFreq); vfoSweepStopListening();
			uint32_t r2 = passFrom(lastOrd); printf("skip rest=%%u\n", r2); vfoSweepStopListening();
		}
	}
	return 0;
}
'''


def h1_src(text, sigs):
    funcs = "\n".join(func(text, s) for s in sigs)
    return H1 % {"DEFS": defs_of(text), "TABLE": TABLE, "STEPT": STEPT, "R125": r125block(text), "FUNCS": funcs}


RANGE_LO, RANGE_HI = 15300000, 16050000
FS = 15320000
CASES = []
for lvl in (48, 60, 85):
    for jit in (0, 1):
        for d in (0, 250, 500, 750, 1000):          # зсув першого виміру (сітка «Від–До» ~11,7 кГц)
            CASES.append(("run 1 %d %d 0 64 %d %d %d" % (RANGE_LO + d, RANGE_HI, FS, lvl, jit), FS, "Від–До L%d j%d +%d" % (lvl, jit, d)))
        for d in (0, 100, 200):                     # «Центр» 3,1 кГц
            CASES.append(("run 0 %d 0 4 64 %d %d %d" % (FS + d, FS, lvl, jit), FS, "Центр 3,1 L%d j%d +%d" % (lvl, jit, d)))
        for d in (0, 700, -900):                    # «Центр» 0,2 кГц (вікно +-15,6 кГц)
            CASES.append(("run 0 %d 0 0 64 %d %d %d" % (FS + d, FS, lvl, jit), FS, "Центр 0,2 L%d j%d %+d" % (lvl, jit, d)))
OFFGRID = [("run 1 %d %d 0 64 15321250 85 0" % (RANGE_LO, RANGE_HI), 15321250, "153.2125 крок 12,5"),
           ("run 1 %d %d 0 32 15320625 60 0" % (RANGE_LO, RANGE_HI), 15320625, "153.20625 крок 6,25"),
           ("run 0 15321250 0 4 64 15321250 60 1" % (), 15321250, "153.2125 Центр")]
BOUND = ("run 1 15301000 %d 0 112 15301000 48 0" % RANGE_HI, 15305000, "межа: Від 153.010, крок 50 кГц")
BLK = "run 1 %d %d 0 64 15320580 85 0" % (RANGE_LO, RANGE_HI)
BLK2 = "run 0 15320580 0 4 64 15320580 85 0"   # пропуск: крок 3,1 кГц -- є виміри на схилі за вікном пропуску


def parse_res(line):
    return dict(kv.split("=") for kv in line.split()[1:])


def h1_judge(out):
    """(провали, найгірший зсув центру до округлення, рядок найгіршого)."""
    bad = []
    lines = [l for l in out.splitlines() if l.startswith(("res", "block", "skip"))]
    allc = CASES + OFFGRID + [BOUND]
    worst, worstTag = 0, ""
    for i, (cmd, want, tag) in enumerate(allc):
        if i >= len(lines):
            bad.append("нема результату: " + tag)
            continue
        r = parse_res(lines[i])
        if int(r["listen"]) != want:
            bad.append("%s: слухаємо %s, треба %d" % (tag, r["listen"], want))
        if i < len(CASES) + len(OFFGRID):
            e = abs(int(r["raw"]) - (want if i >= len(CASES) else FS))
            if e > worst:
                worst, worstTag = e, tag
            if e > 200:
                bad.append("%s: центр до округлення %s (зсув %d x 10 Гц > 2 кГц)" % (tag, r["raw"], e))
        if int(r["mark"]) != want:
            bad.append("%s: маркер (vfoSweepMarkListened) %s" % (tag, r["mark"]))
        cmdp = cmd.split()
        if cmdp[1] == "1" and int(r["tmin"]) < int(cmdp[2]):
            bad.append("%s: домір міряв нижче «Від» (%s)" % (tag, r["tmin"]))
    rest = lines[len(allc):]
    if len(rest) < 4:
        bad.append("блок/пропуск: нема результатів")
    else:
        r = parse_res(rest[0])
        if r["listen"] != "15320000" or r["ent"] != "15320000":
            bad.append("Ф4: поза сіткою 153.2058 -> слухаємо %s, запис блоку %s (треба 15320000)" % (r["listen"], r["ent"]))
        if rest[1] != "block again=0":
            bad.append("Ф4: * -- наступний прохід знову слухає: " + rest[1])
        if rest[3] != "skip rest=0":
            bad.append("Ф4: # -- до кінця проходу знову слухає: " + rest[3])
    return bad, worst, worstTag


H1_STDIN = ("\n".join(c for c, _, _ in CASES + OFFGRID + [BOUND]) + "\n" + BLK + "\nblock\n" + BLK2 + "\nskip\n").encode()

WORST = None
if HAVE_GCC:
    out, err = gcc_run(h1_src(VFO, COMMON_SIGS + NEW_SIGS), H1_STDIN)
    check(out is not None, "Г1: збірка гарнесу: " + err)
    if out is not None:
        bad, WORST, wt = h1_judge(out)
        check(not bad, "Г1 справжні функції: " + "; ".join(bad[:8]))
        print("Г1: %d випадків; найгірший зсув центру ДО округлення: %d x 10 Гц (%.2f кГц) -- %s" % (len(CASES) + len(OFFGRID), WORST, WORST / 100.0, wt))

    def mutant1(name, sig, a, b):
        src = VFO
        f = func(src, sig)
        if f.count(a) != 1:
            check(False, "мутант «%s»: якір не знайдено" % name)
            return
        src = src.replace(f, f.replace(a, b))
        o, e = gcc_run(h1_src(src, COMMON_SIGS + NEW_SIGS), H1_STDIN)
        if o is None:
            check(False, "мутант «%s» не зібрався: %s" % (name, e[:200]))
            return
        check(len(h1_judge(o)[0]) > 0, "мутант «%s» НЕ піймано" % name)

    mutant1("домір за порогом замість піку", "static bool vfoSweepRefineBelow(uint8_t level)",
            "return (level < ((vfoSweepRefineMaxLevel > drop) ? (uint8_t)(vfoSweepRefineMaxLevel - drop) : 0));", "return (level < vfoSweepThreshold);")
    mutant1("несиметричний домір (вгору лише +12,5 кГц)", "static bool vfoSweepRefineKOk(int k)", "(k <= VFO_SWEEP_REFINE_HALF_K)", "(k <= 8)")
    mutant1("домір без пошуку максимуму (максимум = перший вимір)", "static bool vfoSweepRefineStep(uint8_t level)",
            "if (level > vfoSweepRefineMaxLevel)", "if (vfoSweepRefineMaxLevel == 0)")
    mutant1("без округлення", "static void vfoSweepRefineDone(void)",
            "vfoSweepSnapToStep((uint32_t)((int32_t)f0 + ((int32_t)vfoSweepRefineLo + (int32_t)vfoSweepRefineHi) / 2))",
            "((uint32_t)((int32_t)f0 + ((int32_t)vfoSweepRefineLo + (int32_t)vfoSweepRefineHi) / 2))")
    mutant1("округлення не до кроку VFO (10 кГц)", "static uint32_t vfoSweepSnapToStep(uint32_t c)",
            "(uint32_t)VFO_FREQ_STEP_TABLE[((currentChannelData->VFOflag5 >> 4) & 0x07)]", "1000U")
    mutant1("вихід за межі після округлення", "static uint32_t vfoSweepSnapToStep(uint32_t c)",
            "\tif (vfoSweepFreqAllowed(r, ref))\n\t{\n\t\treturn r;\n\t}", "\treturn r;")
    mutant1("домір перетинає «Від–До»", "static bool vfoSweepFreqAllowed(uint32_t f, uint32_t ref)", "if (vfoSweepRangeActive &&", "if (0 &&")
    mutant1("край -- останній вимір нижче, не вище (-1 крок)", "static bool vfoSweepRefineStep(uint8_t level)",
            "vfoSweepRefineLo = (int16_t)((k + 1) * VFO_SWEEP_REFINE_STEP);", "vfoSweepRefineLo = (int16_t)((k - 3) * VFO_SWEEP_REFINE_STEP);")
    mutant1("блок/пропуск від сирого центру", "static void vfoSweepRefineDone(void)",
            "vfoSweepStartListening(centre);", "vfoSweepStartListening((uint32_t)((int32_t)f0 + ((int32_t)vfoSweepRefineLo + (int32_t)vfoSweepRefineHi) / 2));")
    mutant1("пропущений центр слухається знову", "static void vfoSweepRefineDone(void)",
            "if (vfoSweepIsBlocked(centre) || vfoSweepIsSkipped(centre))", "if (vfoSweepIsBlocked(centre))")

    # Ф5: гіпотеза -- старий домір (база R125-FIX1) на сильному сигналі зсуває центр униз на кілька кГц
    ok = subprocess.run(["git", "-C", FW, "cat-file", "-e", BASE + "^{commit}"], capture_output=True).returncode == 0
    if not ok:
        print("Ф5: ПРОПУСК -- нема коміту бази %s (неглибокий клон)" % BASE)
    else:
        old = subprocess.run(["git", "-C", FW, "show", BASE + ":MDUV380_firmware/application/source/user_interface/uiVFOMode.c"],
                             capture_output=True).stdout.decode("utf-8")
        oldsrc = H1 % {"DEFS": defs_of(old), "TABLE": TABLE, "STEPT": STEPT, "R125": r125block(old),
                       "FUNCS": "\n".join(func(old, s) for s in COMMON_SIGS + OLD_SIGS if (s + "\n{") in old)}   # vfoSweepListenFm -- новіша за базу
        oldsrc = oldsrc.replace("(unsigned)(vfoSweepSignalEntry(vfoSweepListenFreq) & VFO_SWEEP_ENTRY_FREQ_MASK)", "0U")
        stdin = "".join("run 1 %d %d 0 64 %d 85 0\n" % (RANGE_LO + d, RANGE_HI, FS) for d in (0, 250, 500, 750, 1000)).encode()
        o, e = gcc_run(oldsrc, stdin)
        check(o is not None, "Ф5: збірка старого доміру: " + e[:300])
        if o is not None:
            offs = [int(parse_res(l)["listen"]) - FS for l in o.splitlines() if l.startswith("res")]
            print("Ф5: старий домір (R125-FIX1), сильний сигнал 153.200, «Від–До» 153-160.5: зсув центру, 10 Гц: %s" % offs)
            check(len(offs) == 5 and all(x < -500 for x in offs), "Ф5: гіпотеза (старий домір зсуває центр униз > 5 кГц) не підтвердилась: %s" % offs)

# ======================================================================================== Г2: шапка
H2 = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#define SCREEN_LINE_BUFFER_SIZE 17
%(F)s
int main(void)
{
	unsigned lo, hi; char buf[32];
	while (scanf("%%u %%u", &lo, &hi) == 2)
	{
		bool s = headerSweepRangeText(buf, lo, hi);
		printf("%%d %%s\n", s, buf);
	}
	printf("fits %%d %%d %%d\n", headerSweepPowerFits(67, 69), headerSweepPowerFits(67, 68), headerSweepPowerFits(91, 75));
	return 0;
}
'''
HDR_CASES = [(15300000, 16050000, "1 153.0-160.5"), (14400000, 14600000, "1 144.0-146.0"), (15300000, 16050100, "0 153.000-160.501"),
             (43012500, 43987500, "0 430.125-439.875"), (13600000, 17400000, "1 136.0-174.0")]
POWER = ["50mW", "100mW", "250mW", "500mW", "750mW", "1W", "2W", "3W", "4W", "5W", "10W", "25W", "+W-"]
MODE_X, COLOR_CODE_X_CENTER = 1, 92
RIGHT_MIN = 160 - ((5 * 6) + 3) - ((4 * 6) + 3)   # годинник «11:30» + заряд у вольтах (найширший варіант правого краю): 100


def h2_judge(fsrc):
    bad = []
    o, e = gcc_run(H2 % {"F": fsrc}, "".join("%d %d\n" % (a, b) for a, b, _ in HDR_CASES).encode())
    if o is None:
        return ["збірка: " + e[:300]]
    lines = o.splitlines()
    for (a, b, want), got in zip(HDR_CASES, lines):
        if got != want:
            bad.append("напис %d-%d: %r, треба %r" % (a, b, got, want))
    if lines[-1] != "fits 1 0 0":
        bad.append("headerSweepPowerFits: " + lines[-1])
    # геометрія: для кожного напису й кожної потужності -- або потужність не малюється, або не перетинається; напис не доходить до правого блоку
    for got in lines[:-1]:
        text = got.split(" ", 1)[1]
        end = MODE_X + len(text) * 6
        if end + 2 > RIGHT_MIN:
            bad.append("напис %r доходить до заряду/годинника (%d)" % (text, end))
        for p in POWER:
            px = (COLOR_CODE_X_CENTER - 11) - ((len(p) * 6) >> 1)
            fits = (px >= end + 2)            # те саме правило, що headerSweepPowerFits (перевірено вище)
            if fits and (px < end):
                bad.append("потужність %s перетинає %r" % (p, text))
    return bad


HS = ["static bool headerSweepRangeText(char *buf, uint32_t lo, uint32_t hi)", "static bool headerSweepPowerFits(int16_t textEnd, int16_t powerX)"]
if HAVE_GCC:
    F2 = "\n".join(func(UU, s) for s in HS)
    b2 = h2_judge(F2)
    check(not b2, "Г2 шапка: " + "; ".join(b2))
    m = F2.replace("return (powerX >= (textEnd + 2));", "return true;")
    check(len(h2_judge(m)) > 0, "мутант «потужність завжди» НЕ піймано")
    m = F2.replace("if (((lo % 10000U) == 0) && ((hi % 10000U) == 0))", "if (1)")
    check(len(h2_judge(m)) > 0, "мутант «короткий запис з втратою точності» НЕ піймано")
# статично: потужність у спектрі -- лише через headerSweepPowerFits від кінця напису огляду
i = UU.index("if (isVFOSweepScanning) // Need to shift to the right due to sweep span")
blk = UU[i:i + 600]
check("headerSweepPowerFits(sweepTextEnd," in blk and blk.index("headerSweepPowerFits") < blk.index("displayPrintCore("),
      "Г2: потужність у спектрі малюється лише якщо вміщується (headerSweepPowerFits)")
check("sweepTextEnd = (int16_t)(MODE_TEXT_X_OFFSET + (strlen(buffer) * 6));" in UU and "headerSweepRangeText(buffer, rangeLo, rangeHi);" in UU,
      "Г2: напис «Від–До» -- headerSweepRangeText, кінець напису запам'ятовується")
check(all(("#if defined(ENABLE_FAST_SCAN)" in UU[max(0, UU.index(k) - 400):UU.index(k)]) for k in
          ("static bool headerSweepRangeText(", "int16_t sweepTextEnd = 0;", "if (headerSweepPowerFits(sweepTextEnd")),
      "Г2: усе нове в шапці -- під ENABLE_FAST_SCAN (типова збірка не змінюється)")

# ======================================================================================== Г3: цифри
KB = rd(os.path.join(INC, "io", "keyboard.h"))
KDEFS = "\n".join(l for l in KB.splitlines() if re.match(r"#define (KEY_(MOD_\w+|FRONT_UP|FRONT_DOWN|ROTARY_\w+|GREEN|RED|STAR|HASH|UP|DOWN|\d))\s", l)
                  or re.match(r"#define KEYCHECK_(SHORTUP|PRESS|SHORTUP_NUMBER)\(", l))
SET_SIGS = ["static void vfoSweepSettingsDigit(int keyval)", "static void vfoSweepSettingsChange(int dir)", "static void vfoSweepSettingsKey(uiEvent_t *ev)"]
SETDEFS = "\n".join(l.split("//")[0] for l in VFO.splitlines() if re.match(r"#define VFO_SWEEP_(SET_\w+|TAIL_NUM|MAX_NUM)\s", l))
MGK = func(MS, "int menuGetKeypadKeyValue(uiEvent_t *ev, bool digitsOnly)")
H3 = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#define PLATFORM_MDUV380 1
#define FREQ_ENTER_DIGITS_MAX 12
#define FREQUENCY_OUT_OF_BAND (-1)
#define BUTTON_SK1 0x02
#define BUTTON_SK2 0x20
#define BUTTONCHECK_DOWN(e, sk) (((e)->buttons & sk))
#define NON_NUMERICAL_KEYS 6
%(KDEFS)s
typedef struct { uint8_t event; char key; } keyboardCode_t;
typedef struct { uint32_t buttons; keyboardCode_t keys; uint32_t rotary; uint16_t function; int events; bool hasEvent; uint32_t time; } uiEvent_t;
static const uint16_t VFO_SWEEP_TAIL_MS[] = { 500, 800, 1000, 2000, 3000, 5000 };
static const uint8_t  VFO_SWEEP_MAX_S[]   = { 0, 5, 10, 15, 30, 60 };
%(SETDEFS)s
static struct { struct { char digits[FREQ_ENTER_DIGITS_MAX]; int index; } FreqEnter; } uiDataGlobal;
static uint8_t vfoSweepSetSel = 0, vfoSweepSetTyped = 0, vfoSweepSetTail = 1, vfoSweepSetMax = 0; static bool vfoSweepSetRange = true;   /* цифри меж -- лише у «Від-До» (2026-12-27) */
static uint8_t vfoSweepSetSpan = 6;
#define VFO_SWEEP_SPAN_WIDE 7
#ifndef SAFE_MAX
#define SAFE_MAX(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a > _b ? _a : _b; })
#endif
#ifndef SAFE_MIN
#define SAFE_MIN(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a < _b ? _a : _b; })
#endif
static uint32_t vfoSweepSetLo = 14400000U, vfoSweepSetHi = 14600000U; static uint32_t vfoSweepSetCentre = 14500000U;
static int melody = 0, closed = 0, applied = 0, draws = 0; enum { MELODY_ACK_BEEP = 1, MELODY_ERROR_BEEP = 2 };
static void soundSetMelody(int m) { melody = m; }
static int trxGetBandFromFrequency(int f) { if ((f >= 13600000) && (f <= 17400000)) return 0; if ((f >= 40000000) && (f <= 48000000)) return 2; return -1; }
static void freqEnterReset(void) { memset(uiDataGlobal.FreqEnter.digits, '-', FREQ_ENTER_DIGITS_MAX); uiDataGlobal.FreqEnter.index = 0; }
static int freqEnterRead(int a, int b, bool s) { int r = 0; (void)s; for (int i = a; i < b; i++) r = r * 10 + (uiDataGlobal.FreqEnter.digits[i] - '0'); return r; }
static bool vfoSweepSettingsApply(void) { applied++; return true; }
static void vfoSweepSettingsClose(void) { closed++; }
static void vfoSweepSettingsDraw(void) { draws++; }
%(MGK)s
%(FUNCS)s
/* подія -- як keyboard.c MD-UV380: натиск KEY_PRESS -> KEY_MOD_DOWN|KEY_MOD_PRESS, коротке відпускання KEY_WAITLONG -> KEY_MOD_UP */
static void key(char k)
{
	uiEvent_t ev; memset(&ev, 0, sizeof(ev)); ev.hasEvent = true; ev.events = 1;
	ev.keys.key = k; ev.keys.event = KEY_MOD_DOWN | KEY_MOD_PRESS; vfoSweepSettingsKey(&ev);
	ev.keys.key = k; ev.keys.event = KEY_MOD_UP; vfoSweepSettingsKey(&ev);
}
static void typeStr(const char *s) { while (*s) key(*s++); }
int main(void)
{
	freqEnterReset();
	vfoSweepSetSel = 1; typeStr("153000"); printf("from=%%u", vfoSweepSetLo);
	key(KEY_FRONT_DOWN); typeStr("160500"); printf(" to=%%u sel=%%u", vfoSweepSetHi, vfoSweepSetSel);
	key(KEY_FRONT_DOWN); { uint32_t a = vfoSweepSetLo, b = vfoSweepSetHi; uint8_t t = vfoSweepSetTail; typeStr("145000");
	  printf(" other=%%d", (a == vfoSweepSetLo) && (b == vfoSweepSetHi) && (t == vfoSweepSetTail) && (vfoSweepSetSel == 3) && (closed == 0)); }
	vfoSweepSetSel = 0; { bool r = vfoSweepSetRange; typeStr("1"); printf(" mode=%%d", (r == vfoSweepSetRange) && (closed == 0)); }
	vfoSweepSetSel = 1; typeStr("500000"); printf(" oob=%%u err=%%d", vfoSweepSetLo, melody == MELODY_ERROR_BEEP);
	vfoSweepSetSel = 1; typeStr("0"); printf(" zero=%%u", vfoSweepSetTyped);
	/* «Центр»: рядок 1 -- ширина, цифри не діють; ▼ -- рядок центру (2026-12-27: центр задається цифрами, межі «Від–До» не чіпає) */
	vfoSweepSetRange = false; vfoSweepSetSel = 1; { uint32_t a = vfoSweepSetLo; typeStr("145000"); printf(" centre=%%d", (a == vfoSweepSetLo) && (vfoSweepSetTyped == 0)); }
	key(KEY_FRONT_DOWN); printf(" skip=%%u", vfoSweepSetSel);
	{ uint32_t a = vfoSweepSetLo, b = vfoSweepSetHi; typeStr("438100"); printf(" c=%%u keep=%%d", vfoSweepSetCentre, (a == vfoSweepSetLo) && (b == vfoSweepSetHi)); }
	key(KEY_FRONT_UP); printf(",%%u\n", vfoSweepSetSel);
	return 0;
}
'''


def h3_run(funcs):
    src = H3 % {"KDEFS": KDEFS, "SETDEFS": SETDEFS, "MGK": MGK, "FUNCS": "\n".join(funcs[s] for s in SET_SIGS)}
    return gcc_run(src)


H3WANT = "from=15300000 to=16050000 sel=2 other=1 mode=1 oob=15300000 err=1 zero=0 centre=1 skip=2 c=43810000 keep=1,1"
if HAVE_GCC:
    F3 = {s: func(VFO, s) for s in SET_SIGS}
    o, e = h3_run(F3)
    check(o is not None and o.strip() == H3WANT, "Г3 цифри (подія MD-UV380): %r / %s" % (o, e[:300]))
    m = dict(F3)
    m[SET_SIGS[2]] = m[SET_SIGS[2]].replace("int keyval = (ev->keys.key - KEY_0);", "int keyval = menuGetKeypadKeyValue(ev, true);")
    o, e = h3_run(m)
    check(o is not None and o.strip() != H3WANT and "from=14400000" in o, "мутант «menuGetKeypadKeyValue на KEY_MOD_UP» (вада R125) НЕ піймано: %r %s" % (o, e[:200]))
    m = dict(F3)
    m[SET_SIGS[2]] = m[SET_SIGS[2]].replace("if ((((vfoSweepSetSel == VFO_SWEEP_SET_FROM) && vfoSweepSetRange) || (vfoSweepSetSel == VFO_SWEEP_SET_TO)) && (keyval < 10) &&",
                                            "if ((keyval < 10) &&")
    assert m[SET_SIGS[2]] != F3[SET_SIGS[2]], "мутант «цифри діють на всіх пунктах»: фрагмент не знайдено"
    o, e = h3_run(m)
    check(o is not None and o.strip() != H3WANT, "мутант «цифри діють на всіх пунктах» НЕ піймано")
kc = rd(os.path.join(SRC, "io", "keyboard.c"))
check("keys->event = KEY_MOD_DOWN | KEY_MOD_PRESS;" in kc and re.search(r"keys->key = oldKeyboardCode;\s*keys->event = KEY_MOD_UP;", kc),
      "Г3: подія в гарнесі відповідає keyboard.c (натиск -- DOWN|PRESS, коротке відпускання -- лише UP)")
he = func(VFO, "static void handleEvent(uiEvent_t *ev)")
check(he.find("if (vfoSweepSetOpen && (ev->events & (KEY_EVENT | FUNCTION_EVENT)))") >= 0 and
      he.find("vfoSweepSetOpen") < he.find("if (uiDataGlobal.Scan.active && (ev->events & KEY_EVENT))"),
      "Г3: налаштування забирають усі клавіші до бар'єра «будь-яка клавіша = вихід» (цифри не виходять зі спектра)")

# ======================================================================================== Г4: маркер
MK_SIGS = ["static uint8_t vfoSweepSubSamples(void)", "static int vfoSweepSubStep(void)", "static uint32_t vfoSweepFreqForOrdinal(int32_t ordinal)",
           "static uint32_t vfoSweepFreqForSample(int16_t index)", "static int16_t vfoSweepSampleForFreq(uint32_t f)",
           "static void vfoSweepDrawPeakMarker(void)", "static void vfoSweepMarkListened(uint32_t f, uint8_t level)"]
H4 = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#define SAFE_MIN(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a < _b ? _a : _b; })
#define SAFE_MAX(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a > _b ? _a : _b; })
#define VFO_SWEEP_NUM_SAMPLES 160
#define VFO_SWEEP_PIXELS_PER_STEP 4
#define VFO_SWEEP_GRAPH_START_Y 10
#define VFO_SWEEP_GRAPH_HEIGHT_Y 78
#define VFO_SWEEP_LABEL_BAND_H 8
#define VFO_SWEEP_PEAK_MARGIN 6
#define VFO_SWEEP_WIDE_SUBSAMPLES 10
#define VFO_SWEEP_WIDE_SUBSTEP_IDX 6
#define SCREEN_LINE_BUFFER_SIZE 17
#define DISPLAY_SIZE_X 160
#define FONT_SIZE_1 1
enum { THEME_ITEM_FG_DECORATION, THEME_ITEM_BG, THEME_ITEM_FG_RX_FREQ };
%(TABLE)s
static uint8_t floorV = 40;
#define VFO_SWEEP_FLOOR_ACTIVE floorV
typedef struct { uint32_t rxFreq; } chan_t; static chan_t chanData = { 14550000U }; static chan_t *currentChannelData = &chanData;
static struct { struct { int sweepStepSizeIndex; } Scan; } uiDataGlobal;
static struct { uint32_t vfoScanLow[2]; uint32_t vfoScanHigh[2]; int currentVFONumber; } nonVolatileSettings;
static bool vfoSweepRangeActive = false, vfoSweepWide = false, vfoSweepSetOpen = false; static uint8_t vfoSweepRangeN = 1;
static uint8_t vfoSweepSamples[VFO_SWEEP_NUM_SAMPLES], vfoSweepHold[VFO_SWEEP_NUM_SAMPLES];
static uint8_t vfoSweepPeakLevel = 0, vfoSweepShownPeakLevel = 0, vfoSweepThreshold = 255; static int16_t vfoSweepPeakIndex = -1, vfoSweepShownPeakIndex = -1;
static uint32_t vfoSweepLastFoundFreq = 0;
static int tipX = -1; static char label[32]; static int drawnCol = -1;
static void displayFillRect(int x, int y, int w, int h, bool i) { tipX = -1; label[0] = 0; }
static void displayThemeApply(int a, int b) { }
static void displayThemeResetToDefault(void) { }
static void displayFillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, bool c) { tipX = x2; }
static void displayPrintAt(int x, int y, const char *t, int f) { strncpy(label, t, 31); }
static void displayRenderRows(int a, int b) { }
static void vfoSweepDrawSample(int c) { drawnCol = c; }
%(FUNCS)s
int main(void)
{
	/* «Від–До» 153.000-160.500, N = 4 */
	nonVolatileSettings.vfoScanLow[0] = 15300000U; nonVolatileSettings.vfoScanHigh[0] = 16050000U; vfoSweepRangeActive = true; vfoSweepRangeN = 4;
	int inv = 0; for (int c = 0; c < 160; c++) if (vfoSweepSampleForFreq(vfoSweepFreqForSample(c)) != c) inv++;
	printf("inv_range=%%d", inv);
	printf(" out=%%d,%%d", vfoSweepSampleForFreq(15299999U), vfoSweepSampleForFreq(16050001U));
	vfoSweepThreshold = 50; vfoSweepLastFoundFreq = 15320000U;
	vfoSweepMarkListened(15320000U, 90);
	printf(" col=%%d tip=%%d label=%%s drawn=%%d peak=%%d", vfoSweepSampleForFreq(15320000U), tipX, label, drawnCol, vfoSweepPeakIndex);
	/* шум (пік стовпчика нижче порогу) на N > 1 -- маркера нема */
	vfoSweepShownPeakIndex = 86; vfoSweepShownPeakLevel = 48; vfoSweepLastFoundFreq = 0; vfoSweepDrawPeakMarker();
	printf(" noise_tip=%%d", tipX);
	/* «Центр» +-1000 кГц (крок 12,5 кГц, N = 1) і широкий (N = 10) */
	vfoSweepRangeActive = false; vfoSweepRangeN = 1; uiDataGlobal.Scan.sweepStepSizeIndex = 6;
	inv = 0; for (int c = 0; c < 160; c++) if (vfoSweepSampleForFreq(vfoSweepFreqForSample(c)) != c) inv++;
	vfoSweepWide = true; for (int c = 0; c < 160; c++) if (vfoSweepSampleForFreq(vfoSweepFreqForSample(c)) != c) inv++;
	vfoSweepWide = false;
	printf(" inv_centre=%%d", inv);
	vfoSweepThreshold = 255; vfoSweepLastFoundFreq = 14550000U; vfoSweepMarkListened(14550000U, 90);
	printf(" ccol=%%d ctip=%%d clabel=%%s\n", vfoSweepSampleForFreq(14550000U), tipX, label);
	return 0;
}
'''


def h4_run(funcs):
    return gcc_run(H4 % {"TABLE": TABLE, "FUNCS": "\n".join(funcs[s] for s in MK_SIGS)})


H4WANT = "inv_range=0 out=-1,-1 col=4 tip=4 label=153.2000 drawn=4 peak=4 noise_tip=-1 inv_centre=0 ccol=80 ctip=80 clabel=145.5000"
if HAVE_GCC:
    F4 = {s: func(VFO, s) for s in MK_SIGS}
    o, e = h4_run(F4)
    check(o is not None and o.strip() == H4WANT, "Г4 маркер: %r / %s" % (o, e[:400]))

    def mutant4(name, sig, a, b):
        m = dict(F4)
        if m[sig].count(a) != 1:
            check(False, "мутант «%s»: якір не знайдено" % name)
            return
        m[sig] = m[sig].replace(a, b)
        o, e = h4_run(m)
        check(o is not None and o.strip() != H4WANT, "мутант «%s» НЕ піймано" % name)

    mutant4("«Від–До» за формулою «Центру»", "static int16_t vfoSweepSampleForFreq(uint32_t f)", "if (vfoSweepRangeActive)", "if (0)")
    mutant4("підпис -- середина стовпчика", "static void vfoSweepDrawPeakMarker(void)",
            "if ((vfoSweepLastFoundFreq != 0) && (vfoSweepSampleForFreq(vfoSweepLastFoundFreq) == vfoSweepShownPeakIndex))", "if (0)")
    mutant4("маркер на шумі (N > 1)", "static void vfoSweepDrawPeakMarker(void)",
            "if ((vfoSweepSubSamples() > 1) && (vfoSweepThreshold != 255) && (vfoSweepShownPeakLevel < vfoSweepThreshold))", "if (0)")
    mutant4("слухане не стає маркером", "static void vfoSweepMarkListened(uint32_t f, uint8_t level)",
            "vfoSweepShownPeakIndex = col;", ";")
ds = func(VFO, "static void vfoSweepDrawSample(int offset)")
check("&& (vfoSweepRangeActive == false)   // R125: у «Від–До» середина графіка -- не частота VFO" in ds, "Г4: маркера середини в «Від–До» нема")
rd_ = func(VFO, "static void vfoSweepRefineDone(void)")
check(rd_.index("vfoSweepStartListening(centre);") < rd_.index("vfoSweepMarkListened(centre, vfoSweepRefineMaxLevel);"),
      "Г4: після початку прослуховування -- маркер над сигналом (рівень -- максимум доміру)")
ad = func(VFO, "void uiVFOModeSweepAdoptListenFreq(void)")
check("currentChannelData->rxFreq = vfoSweepListenFreq;" in ad, "Ф4: PTT -> VFO бере vfoSweepListenFreq (= округлена частота)")
st = func(VFO, "static void vfoSweepStartListening(uint32_t f)") + func(VFO, "static void vfoSweepListenFm(uint32_t f)")   # FM-прослуховування -- окремою функцією (2026-12-27)
check("vfoSweepListenFreq = f;" in st and "vfoSweepLastFoundFreq = f;" in st, "Ф4: показ «>…» і PTT -- від частоти, з якою почали слухати (округленої)")

# ======================================================================================== статика / RAM
blkR = r125block(VFO)
newvars = [l for l in blkR.splitlines() if re.match(r"static .*vfoSweepRefine\w*", l)]
check(all("[" not in l for l in newvars) and len(newvars) == 6, "RAM: домір -- 6 скалярів, без масивів: %r" % newvars)
check("vfoSweepRefineDownMax" not in VFO and "VFO_SWEEP_REFINE_MAX " not in VFO, "старий домір за порогом прибрано")

print("test_r125fix2: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
