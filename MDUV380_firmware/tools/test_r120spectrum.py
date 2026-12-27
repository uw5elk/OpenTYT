#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r120spectrum.py -- R120-SPECTRUM: спектр «як у RT-4D» (ENABLE_FAST_SCAN).

СПРАВЖНІ функції з uiVFOMode.c (vfoSweepNoiseOf, vfoSweepUpdateAutoScale, vfoSweepMeasureStep, vfoSweepIsBlocked,
vfoSweepBlockAdd, vfoSweepBlockClear, vfoSweepStartListening, vfoSweepDetect, vfoSweepListenTick, vfoSweepStopListening,
vfoSweepFreqForOrdinal, vfoSweepFreqForSample, vfoSweepSubSamples, vfoSweepSubStep) і константи R120 збираються хостовим gcc
із заглушками trx/звуку/таймерів (ведуть журнал режиму, частоти, субтону, підсилювача).

П1  поріг -- із трасування, що малюється (vfoSweepSamples): шум = середнє нижньої половини, поріг = шум + 8; нулі (не виміряні
    стовпчики) не враховуються; нижня межа = шум - 4.
П2  підтвердження: одиночний сплеск (другий вимір нижче порогу) не зупиняє; два виміри поспіль -- зупинка.
П3  широкий огляд (10 вимірів у стовпчику): слухається частота ПІДВИМІРУ, не середини стовпчика.
П4  список блокування: 16, кільцем, +-пів кроку (не менше 6,25 кГц), очищення.
П5  прослуховування: звук увімкнено; рівень >= порогу -- тримається; нижче -- через 0,8 с кінець, звук вимкнено.
П6  VFO у DMR -- на час прослуховування FM (12,5), після -- знову DMR; VFO FM з RX-субтоном -- субтон вимкнено й повернено.
П7  статика: вихід зі спектра (uiVFOModeStopScanning) -- кінець прослуховування і очищення списку; PTT -- uiVFOModeSweepAdoptListenFreq
    перед uiVFOModeStopScanning; огляд не перебудовується, поки слухаємо; vfoSweepAvg прибрано.
Мутанти: без підтвердження; частота стовпчика замість підвиміру; без очищення списку при виході; кільце без обмеження 16 --
ловляться. Що НЕ доводить: справжній приймач і звук -- TESTING.md, блок SP.
"""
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


def rd(p):
    return open(p, encoding="utf-8").read()


def func(text, sig):
    a = text.index(sig + "\n{")   # визначення, не прототип
    b = text.index("\n}\n", a) + 3
    return text[a:b]


VFO = rd(os.path.join(SRC, "user_interface", "uiVFOMode.c"))
CP = rd(os.path.join(SRC, "functions", "codeplug.c"))
TABLE = re.search(r"const int VFO_SWEEP_SCAN_RANGE_SAMPLE_STEP_TABLE\[7\] = \{[^}]*\};", CP).group(0)
DEFS = "\n".join(l.split("//")[0] for l in VFO.splitlines()
                 if re.match(r"#define (VFO_SWEEP_(THRESH|PRIME|LISTEN_HANG|BLOCK|AUTO|WIDE_SUB)\w*)\s", l))
# R125-SPECTRUM: змінні й константи R125 (доміри, пропуск, хвіст/макс., «Від–До») -- з того самого блока у файлі
R125BLOCK = VFO[VFO.index("// ---- R125-SPECTRUM: «Від–До»"):VFO.index("/* R120-SPECTRUM: vfoSweepAvg[160]")]
SIGS = ["static uint8_t vfoSweepSubSamples(void)", "static int vfoSweepSubStep(void)", "static uint32_t vfoSweepSpan(void)", "static uint32_t vfoSweepFreqForOrdinal(int32_t ordinal)",
        "static uint32_t vfoSweepFreqForSample(int16_t index)", "static uint8_t vfoSweepNoiseOf(int count)", "static void vfoSweepUpdateAutoScale(int count)",
        "static uint32_t vfoSweepMeasureStep(void)", "static bool vfoSweepNear(uint32_t entry, uint32_t f)", "static bool vfoSweepIsBlocked(uint32_t f)",
        "static bool vfoSweepIsSkipped(uint32_t f)", "static uint32_t vfoSweepSignalEntry(uint32_t centre)", "static void vfoSweepBlockAdd(uint32_t f)",
        "static void vfoSweepBlockClear(void)", "static void vfoSweepTune(uint32_t f)", "static void vfoSweepListenFm(uint32_t f)", "static void vfoSweepStartListening(uint32_t f)",
        "static bool vfoSweepFreqAllowed(uint32_t f, uint32_t ref)", "static bool vfoSweepRefineKOk(int k)", "static void vfoSweepRefineTuneK(int k)",
        "static uint8_t vfoSweepRefineDrop(void)", "static bool vfoSweepRefineBelow(uint8_t level)", "static uint32_t vfoSweepSnapToStep(uint32_t c)",
        "static void vfoSweepRefineDone(void)", "static void vfoSweepRefineBeginUp(void)", "static void vfoSweepRefineBeginDown(void)",
        "static void vfoSweepRefineStart(void)", "static bool vfoSweepRefineStep(uint8_t level)",
        "static bool vfoSweepDetect(uint8_t level)",
        "static void vfoSweepListenTick(uint8_t level)", "static void vfoSweepStopListening(void)"]
FUNCS = {s: func(VFO, s) for s in SIGS}

HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#define MIN(a,b) (((a)<(b))?(a):(b))
#define MAX(a,b) (((a)>(b))?(a):(b))
#define VFO_SWEEP_NUM_SAMPLES 160
#define VFO_SWEEP_PIXELS_PER_STEP 4
#define RADIO_MODE_ANALOG 1
#define RADIO_MODE_DIGITAL 2
#define RADIO_DEVICE_PRIMARY 0
#define AUDIO_AMP_CHANNEL_RF 1
#define LED_GREEN 0
#define CSS_TYPE_NONE 0
#define CODEPLUG_CSS_TONE_NONE 0xFFFF
#define DMR_MODE_AUTO 0
#define DMR_MODE_DMO 1
#define CHANNEL_FLAG_FORCE_DMO 1
#define VFO_SWEEP_STEP_TIME_ACTIVE 25
#define SAFE_MIN(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a < _b ? _a : _b; })
#define SAFE_MAX(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a > _b ? _a : _b; })
#define VFO_SWEEP_GRAPH_START_Y 10
#define VFO_SWEEP_GRAPH_HEIGHT_Y 78
%(DEFS)s
%(TABLE)s
typedef struct { uint32_t start; uint32_t timeout; } ticksTimer_t;
static uint32_t NOW = 0;
static uint32_t ticksGetMillis(void) { return NOW; }   /* R125: макс. час прослуховування */
static void ticksTimerStart(ticksTimer_t *t, uint32_t ms) { t->start = NOW; t->timeout = ms; }
static bool ticksTimerHasExpired(ticksTimer_t *t) { return (NOW - t->start) >= t->timeout; }
typedef struct { uint16_t rxTone; uint32_t txFreq; uint32_t rxFreq; int chMode; uint8_t VFOflag5; } chan_t;
static chan_t chanData = { 0xFFFF, 14550000U, 14550000U, RADIO_MODE_ANALOG, 0x00 };   /* R125-FIX2: крок VFO 2,5 кГц */ static chan_t *currentChannelData = &chanData;
static struct { struct { uint32_t scanSweepCurrentFreq; ticksTimer_t timer; int sweepStepSizeIndex; int sweepSampleIndex; } Scan; } uiDataGlobal;
/* журнал */
static int mode = RADIO_MODE_ANALOG; static int amp = 0; static uint16_t css = 0xFFFF; static uint32_t tuned = 0; static int modeSwitches = 0;
static int trxGetMode(void) { return mode; }
static void trxSetModeAndBandwidth(int m, bool bw) { (void)bw; if (m != mode) modeSwitches++; mode = m; }
static void trxSetFrequency(uint32_t rx, uint32_t tx, int d) { (void)tx; (void)d; tuned = rx; }
static int codeplugGetCSSType(uint16_t t) { return (t == 0xFFFF) ? CSS_TYPE_NONE : 1; }
static void trxSetRxCSS(int dev, uint16_t t) { (void)dev; css = t; }
static void radioSetAudioPath(bool fm) { (void)fm; }
static void audioAmpEnable(int c) { (void)c; amp = 1; }
static void LedWrite(int l, int v) { (void)l; (void)v; } static void displayLightTrigger(bool k) { (void)k; }
static void trxTerminateCheckAnalogSquelch(int d) { (void)d; amp = 0; }
static int codeplugChannelGetFlag(chan_t *c, int f) { (void)c; (void)f; return 0; }
static void vfoSweepDrawLastFound(bool r) { (void)r; }
static void vfoSweepDrawSample(int i) { (void)i; }
#define FREQUENCY_OUT_OF_BAND (-1)
#define RADIO_BAND_UHF 2
#define TRX_RX_FREQ_BAND 0
static struct { int trxCurrentBand[2]; } radioDevices[1];
static int trxGetBandFromFrequency(int f) { if ((f >= 13600000) && (f <= 17400000)) return 0; if ((f >= 40000000) && (f <= 48000000)) return 2; return -1; }
static const int VFO_FREQ_STEP_TABLE[8] = {250,500,625,1000,1250,2500,3000,5000};
static void vfoSweepMarkListened(uint32_t f, uint8_t l) { (void)f; (void)l; }   /* R125-FIX2: маркер -- test_r125fix2 */
static bool vfoSweepWide = false;
static uint8_t vfoSweepSamples[VFO_SWEEP_NUM_SAMPLES];
static bool vfoSweepAutoScale = true, vfoSweepAutoPrimed = false;
static uint8_t vfoSweepAutoFloor = 14, vfoSweepAutoGain = 86;
static bool vfoSweepListening = false; static ticksTimer_t vfoSweepListenTimer; static uint32_t vfoSweepListenFreq = 0;
static uint8_t vfoSweepThreshold = 255; static bool vfoSweepThresholdManual = false, vfoSweepConfirmPending = false;
static bool vfoSweepListenModeSwitched = false, vfoSweepListenCssOff = false; static uint32_t vfoSweepLastFoundFreq = 0;
static uint32_t vfoSweepBlocked[VFO_SWEEP_BLOCK_NUM]; static uint8_t vfoSweepBlockedNext = 0, vfoSweepBlockedCount = 0;
static struct { uint32_t vfoScanLow[2]; uint32_t vfoScanHigh[2]; int currentVFONumber; } nonVolatileSettings;   /* R125: межі «Від–До» */
static bool vfoSweepAutoScroll = false, vfoSweepScrollPending = false;
%(R125)s
static void vfoSweepDrawListenTime(bool clear) { (void)clear; }   /* R125: рядок «0:07/0:30» -- екран */
static void vfoSweepDrawSmeter(bool clear, bool render) { (void)clear; (void)render; }   /* R125-FIX1: S-рядок -- екран */
static void vfoSweepSmeterTick(void) { }
static void vfoSweepStopListening(void);
%(FUNCS)s

/* огляд: один прохід, рівень вимірів -- level(f, k) (k -- номер спроби на частоті), повертає частоту зупинки або 0 */
static uint32_t SIG_F = 0; static int SIG_L = 0; static int SPIKE_ORD = -1; static int spikeSeen = 0;
static uint8_t levelAt(uint32_t f, int ord, int attempt)
{
	uint8_t noise = (uint8_t)(60 + ((ord * 7) %% 5));
	if ((SIG_F != 0) && (f == SIG_F)) return (uint8_t)SIG_L;
	if ((ord == SPIKE_ORD) && (attempt == 0)) { spikeSeen++; return 120; }
	return noise;
}
static uint32_t pass(void)
{
	int n = vfoSweepSubSamples();
	for (int ord = 0; ord < VFO_SWEEP_NUM_SAMPLES * n; ord++)
	{
		uiDataGlobal.Scan.sweepSampleIndex = ord / n;
		uiDataGlobal.Scan.scanSweepCurrentFreq = vfoSweepFreqForOrdinal(ord);
		int attempt = 0;
		tuned = uiDataGlobal.Scan.scanSweepCurrentFreq;
		while (vfoSweepDetect(levelAt(tuned, ord, attempt)))   /* R125: рівень там, куди перебудовано (домір країв) */
		{
			if (vfoSweepListening) return vfoSweepListenFreq;
			if (++attempt > 40) break;
		}
	}
	return 0;
}
int main(void)
{
	/* П1 */
	for (int i = 0; i < 160; i++) vfoSweepSamples[i] = (uint8_t)(70 + (i %% 7));
	for (int i = 100; i < 104; i++) vfoSweepSamples[i] = 0;    /* не виміряні */
	vfoSweepSamples[50] = 140;
	vfoSweepUpdateAutoScale(160);
	printf("P1 noise=%%u thr=%%u floor=%%u gain=%%u\n", vfoSweepNoiseOf(160), vfoSweepThreshold, vfoSweepAutoFloor, vfoSweepAutoGain);
	vfoSweepThresholdManual = true; vfoSweepThreshold = 99; vfoSweepUpdateAutoScale(160); printf("P1m thr=%%u\n", vfoSweepThreshold); vfoSweepThresholdManual = false;
	/* поріг для огляду */
	vfoSweepThreshold = 80;
	/* П2: вузький (крок 12,5 кГц) -- лише шум; потім одиночний сплеск */
	uiDataGlobal.Scan.sweepStepSizeIndex = 6; vfoSweepWide = false;
	printf("P2 noise %%u\n", pass());
	SPIKE_ORD = 40; spikeSeen = 0; { uint32_t r = pass(); printf("P2 spike %%u seen=%%d\n", r, spikeSeen); } SPIKE_ORD = -1;
	/* сигнал на 6-му стовпчику (вузький) */
	SIG_F = vfoSweepFreqForOrdinal(5); SIG_L = 110;
	{ uint32_t r = pass(); printf("P2 sig %%u want %%u amp=%%d\n", r, SIG_F, amp); }
	/* П5: хвіст */
	NOW += 500; vfoSweepListenTick(110); printf("P5 hold %%d amp=%%d\n", vfoSweepListening, amp);
	NOW += 700; vfoSweepListenTick(60); printf("P5 tail1 %%d\n", vfoSweepListening);
	NOW += 200; vfoSweepListenTick(60); printf("P5 end %%d amp=%%d\n", vfoSweepListening, amp);
	/* П4: блокування */
	vfoSweepBlockAdd(SIG_F);
	printf("P4 blocked-pass %%u\n", pass());
	printf("P4 near %%d %%d far %%d\n", vfoSweepIsBlocked(SIG_F + 625), vfoSweepIsBlocked(SIG_F - 600), vfoSweepIsBlocked(SIG_F + 1300));
	/* R125: запис блокування -- частота в молодших 26 бітах (до 671 МГц; рація -- до 520 МГц), тож тестові частоти -- 400 МГц, не 1 ГГц */
	for (int i = 0; i < 17; i++) vfoSweepBlockAdd(40000000U + (uint32_t)i * 100000U);
	printf("P4 ring count=%%u first=%%d last=%%d sig=%%d\n", vfoSweepBlockedCount, vfoSweepIsBlocked(40000000U), vfoSweepIsBlocked(40000000U + 1600000U), vfoSweepIsBlocked(SIG_F));
	vfoSweepBlockClear(); printf("P4 clear count=%%u sig=%%d\n", vfoSweepBlockedCount, vfoSweepIsBlocked(SIG_F));
	/* П3: широкий -- сигнал на 3-му підвимірі 7-го стовпчика */
	vfoSweepWide = true; SIG_F = vfoSweepFreqForOrdinal(6 * 10 + 3); SIG_L = 110;
	{ uint32_t r = pass(); printf("P3 wide %%u want %%u col %%u\n", r, SIG_F, vfoSweepFreqForSample(6)); }
	vfoSweepStopListening(); vfoSweepWide = false;
	/* П6: DMR VFO */
	mode = RADIO_MODE_DIGITAL; modeSwitches = 0; SIG_F = vfoSweepFreqForOrdinal(9);
	uint32_t f = pass(); printf("P6 dmr listen=%%u mode=%%d amp=%%d\n", f, mode, amp);
	vfoSweepStopListening(); printf("P6 dmr after mode=%%d amp=%%d switches=%%d\n", mode, amp, modeSwitches);
	/* П6: FM VFO з RX-субтоном */
	mode = RADIO_MODE_ANALOG; chanData.rxTone = 885; css = 885;
	f = pass(); printf("P6 css during=%%u\n", css);
	vfoSweepStopListening(); printf("P6 css after=%%u amp=%%d\n", css, amp);
	return 0;
}
'''


def run(funcs, tag):
    src = HARNESS % {"DEFS": DEFS, "TABLE": TABLE, "R125": R125BLOCK, "FUNCS": "\n".join(funcs[s] for s in SIGS)}
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "h.c")
        open(c, "w", encoding="utf-8").write(src)
        r = subprocess.run(["gcc", "-std=gnu11", "-w", "-o", os.path.join(t, "h"), c], capture_output=True, text=True)
        if r.returncode != 0:
            check(False, "%s: збірка harness: %s" % (tag, r.stderr[-800:]))
            return None
        r = subprocess.run([os.path.join(t, "h")], capture_output=True, text=True, timeout=60)
    return r.stdout


def parse(out):
    d = {}
    for ln in out.splitlines():
        k, _, rest = ln.partition(" ")
        d.setdefault(k, []).append(rest)
    return d


def verdict(out):
    bad = []
    d = parse(out)
    g = lambda k, i=0: d.get(k, [""] * (i + 1))[i]
    m = re.match(r"noise=(\d+) thr=(\d+) floor=(\d+) gain=(\d+)", g("P1"))
    if not m:
        return ["P1: нема виводу"]
    noise, thr, flo = int(m.group(1)), int(m.group(2)), int(m.group(3))
    vals = [70 + (i % 7) for i in range(160) if not (100 <= i < 104)] + [140]
    vals = [v for v in vals]
    mean = sum(vals) // len(vals)
    low = [v for v in vals if v <= mean]
    if noise != sum(low) // len(low):
        bad.append("П1 шум %d != %d (нулі мали б не враховуватись)" % (noise, sum(low) // len(low)))
    if thr != noise + 8:
        bad.append("П1 поріг %d != шум + 8 (%d)" % (thr, noise + 8))
    if flo != noise - 4:
        bad.append("П1 нижня межа %d != шум - 4" % flo)
    if g("P1m") != "thr=99":
        bad.append("П1 ручний поріг перезаписано автоматичним: %s" % g("P1m"))
    if g("P2", 0) != "noise 0":
        bad.append("П2 зупинка на шумі: %s" % g("P2", 0))
    if not re.match(r"spike 0 seen=\d+", g("P2", 1)) or g("P2", 1).endswith("seen=0"):
        bad.append("П2 одиночний сплеск зупинив (чи не було сплеску): %s" % g("P2", 1))
    m = re.match(r"sig (\d+) want (\d+) amp=(\d)", g("P2", 2))
    if not m or m.group(1) != m.group(2) or m.group(3) != "1":
        bad.append("П2 сигнал: %s" % g("P2", 2))
    if g("P5", 0) != "hold 1 amp=1" or g("P5", 1) != "tail1 1" or g("P5", 2) != "end 0 amp=0":
        bad.append("П5 хвіст: %s" % d.get("P5"))
    if g("P4", 0) != "blocked-pass 0":
        bad.append("П4 заблокована частота зупинила: %s" % g("P4", 0))
    if g("P4", 1) != "near 1 1 far 0":
        bad.append("П4 вікно блокування: %s" % g("P4", 1))
    if g("P4", 2) != "ring count=16 first=0 last=1 sig=0":
        bad.append("П4 кільце 16: %s" % g("P4", 2))
    if g("P4", 3) != "clear count=0 sig=0":
        bad.append("П4 очищення: %s" % g("P4", 3))
    m = re.match(r"wide (\d+) want (\d+) col (\d+)", g("P3"))
    if not m or m.group(1) != m.group(2) or m.group(1) == m.group(3):
        bad.append("П3 широкий -- не частота підвиміру: %s" % g("P3"))
    m = re.match(r"dmr listen=(\d+) mode=(\d) amp=(\d)", g("P6", 0))
    if not m or m.group(1) == "0" or m.group(2) != "1" or m.group(3) != "1":
        bad.append("П6 DMR: слухати FM: %s" % g("P6", 0))
    if g("P6", 1) != "dmr after mode=2 amp=0 switches=2":
        bad.append("П6 DMR: після -- знову DMR: %s" % g("P6", 1))
    if g("P6", 2) != "css during=65535" or g("P6", 3) != "css after=885 amp=0":
        bad.append("П6 субтон: %s %s" % (g("P6", 2), g("P6", 3)))
    return bad


out = run(FUNCS, "справжні функції")
if out is not None:
    b = verdict(out)
    check(not b, "справжні функції: " + "; ".join(b))
    print(out.strip().replace("\n", " | "))


def mutant(name, sig, a, b):
    f = dict(FUNCS)
    if f[sig].count(a) != 1:
        check(False, "мутант «%s»: якір не знайдено" % name)
        return
    f[sig] = f[sig].replace(a, b)
    o = run(f, "мутант " + name)
    check(o is not None and verdict(o), "мутант «%s» НЕ піймано" % name)


mutant("без підтвердження", "static bool vfoSweepDetect(uint8_t level)",
       "vfoSweepConfirmPending = true;   // повторний вимір на тій самій частоті наступним тіком\n\t\t\treturn true;", "vfoSweepConfirmPending = true;")
# R125: частота, яку слухаємо, береться в vfoSweepRefineDone (центр доміряних країв від частоти ПІДВИМІРУ)
mutant("частота стовпчика замість підвиміру", "static void vfoSweepRefineDone(void)",
       "uint32_t f0 = uiDataGlobal.Scan.scanSweepCurrentFreq;", "uint32_t f0 = vfoSweepFreqForSample(uiDataGlobal.Scan.sweepSampleIndex);")
mutant("кільце без обмеження 16", "static void vfoSweepBlockAdd(uint32_t f)", "if (vfoSweepBlockedCount < VFO_SWEEP_BLOCK_NUM)", "if (1)")
mutant("поріг із нулями", "static uint8_t vfoSweepNoiseOf(int count)", "if (vfoSweepSamples[i] != 0)\n\t\t{", "if (1)\n\t\t{")

# ---------------------------------------------------------------- П7: статика
stop = func(VFO, "void uiVFOModeStopScanning(void)")
i1 = stop.find("vfoSweepStopListening();")
i2 = stop.find("vfoSweepBlockClear();")
check(0 <= i1 < i2, "П7: вихід зі спектра -- кінець прослуховування, потім очищення списку блокування")
MUT_STOP = stop.replace("vfoSweepBlockClear();", ";")
check("vfoSweepBlockClear();" not in MUT_STOP, "П7 мутант «без очищення списку при виході» -- перевірка вище його ловить")
init = func(VFO, "static void sweepScanInit(void)")
check("vfoSweepBlockClear();" in init and "vfoSweepThreshold = 255;" in init and "vfoSweepThresholdManual = false;" in init,
      "П7: вхід -- порожній список, автоматичний поріг")
AM = rd(os.path.join(SRC, "applicationMain.c"))
m = re.search(r"uiVFOModeSweepAdoptListenFreq\(\);[^\n]*\n#endif\n\t+uiVFOModeStopScanning\(\);", AM)
check(m is not None and "#if defined(ENABLE_FAST_SCAN)" in AM[m.start() - 200:m.start()], "П7: PTT -- uiVFOModeSweepAdoptListenFreq() перед uiVFOModeStopScanning(), під ENABLE_FAST_SCAN")
ad = func(VFO, "void uiVFOModeSweepAdoptListenFreq(void)")
check("currentChannelData->rxFreq = vfoSweepListenFreq;" in ad and "currentChannelData->txFreq = vfoSweepListenFreq;" in ad and "vfoSweepListening" in ad,
      "П7: PTT -- RX = TX = частота прослуховування, лише якщо слухаємо")
us = func(VFO, "static void vfoSweepUpdateSamples(int offset, bool forceRedraw, int bandwidthRescale)")
check("(uiDataGlobal.Scan.state == SCAN_STATE_SCANNING) && (vfoSweepListening == false)" in us, "П7: поки слухаємо -- огляд не перебудовує приймач")
check("vfoSweepAvg" not in re.sub(r"/\*.*?\*/", "", VFO, flags=re.S).replace("// R120", ""), "П7: vfoSweepAvg (160 Б RAM) прибрано")
check("VFO_SWEEP_LISTEN_MIN_MS" not in VFO and "vfoSweepParkLimitTimer" not in VFO, "П7: «слухати пік у кінці проходу» і ліміт стоянки 6 с прибрано")
step = func(VFO, "static void sweepScanStep(void)")
check("if (vfoSweepDetect(radioDevices[RADIO_DEVICE_PRIMARY].trxRxSignal))" in step and "vfoSweepListenTick(radioDevices[RADIO_DEVICE_PRIMARY].trxRxSignal);" in step,
      "П7: огляд викликає vfoSweepDetect на кожному вимірі і vfoSweepListenTick під час прослуховування")
check("SCAN_STATE_PAUSED" not in re.sub(r"//[^\n]*", "", step), "П7: огляд більше не паркується через SCAN_STATE_PAUSED (шумодав VFO не втручається)")

print("test_r120spectrum: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
