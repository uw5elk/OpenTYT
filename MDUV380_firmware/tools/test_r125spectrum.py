#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r125spectrum.py -- R125-SPECTRUM: налаштування на екрані спектра, «Від–До», мін./макс. прослуховування, # «далі»,
точна частота сигналу, тимчасовий пропуск, поріг від середнього підвимірів (ENABLE_FAST_SCAN).

СПРАВЖНІ функції з uiVFOMode.c (геометрія огляду, «Від–До», виявлення з доміром країв, блокування/пропуск, прослуховування з годинником,
поріг, блок 20, налаштування: цифри / зміна / застосування / текст пунктів) і freqEnterRead/freqEnterReset з uiUtilities.c
збираються хостовим gcc із заглушками приймача (рівень залежить від частоти, на яку НАСПРАВДІ перебудовано), флешу (блок 20 у RAM),
годинника й екрана.

Т1  «Від–До»: N і крок (<= 2 МГц -- N = 1, перший стовпчик = Від, останній = До; 430-440 -- N = 5, останній вимір = До; 2 МГц + 12,5 кГц -- N = 2).
Т2  межі лише в одному діапазоні; режим лише з пунктом «Від-До» і дійсними межами.
Т3  центр сигналу: грубий крок (12,5 кГц) і дрібний -- слухається середина, не нижній край (С1).
Т4  блок * -- навколо центру на півширину сигналу (С2): наступний прохід не зупиняється й не доміряє.
Т5  # -- тимчасовий пропуск: до кінця проходу не зупиняє; новий прохід (пропуск скинуто) -- зупиняє знову.
Т6  мін. (хвіст 3 с) і макс. (10 с) з годинником; після макс. -- пропуск, не блок.
Т7  блок 20: нема / інша версія / індекс поза межами -> типові; запис лише при зміні.
Т8  поріг на N > 1 -- від середнього підвимірів (шум 60, піки 74 -> поріг 68, не 82); N = 1 -- як було.
Т9  налаштування: 6 цифр -> частота; поза діапазоном -- помилка; «Від-До» через межу діапазону не застосовується; без «Від-До» -- як стоковий скан.
Т10 рядки пунктів <= 16 символів (cp1251) за всіх значень; англійський запасний варіант теж.
Т11 статика: зелена/# у спектрі, бар'єр, екран налаштувань, перебудова до малювання, пропуск скидається в кінці проходу, enum = 20.
Т12 стокова гілка межі скану VFO (без ENABLE_FAST_SCAN) не змінена -- порівняння з базою R123 (нема коміту -- ПРОПУСК).
Мутанти ловляться (див. кінець).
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
BASE = "447e75e"   # R123-SWEEPSPEED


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
CP = rd(os.path.join(SRC, "functions", "codeplug.c"))
TABLE = re.search(r"const int VFO_SWEEP_SCAN_RANGE_SAMPLE_STEP_TABLE\[7\] = \{[^}]*\};", CP).group(0)
STEPT = re.search(r"const int VFO_FREQ_STEP_TABLE\[8\] = \{[^}]*\};", CP).group(0)
DEFS = "\n".join(l.split("//")[0] for l in VFO.splitlines()
                 if re.match(r"#define (VFO_SWEEP_(THRESH|PRIME|LISTEN_HANG|BLOCK|AUTO|WIDE_SUB|SPAN_WIDE|WIDE_FLAG)\w*)\s", l))
a = VFO.index("// ---- R125-SPECTRUM: «Від–До»")
b = VFO.index("/* R120-SPECTRUM: vfoSweepAvg[160]")
R125BLOCK = VFO[a:b]

SIGS = ["static uint8_t vfoSweepSubSamples(void)", "static int vfoSweepSubStep(void)", "static uint32_t vfoSweepSpan(void)",
        "static uint32_t vfoSweepFreqForOrdinal(int32_t ordinal)", "static uint32_t vfoSweepFreqForSample(int16_t index)",
        "static uint8_t vfoSweepNoiseOf(int count)", "static void vfoSweepUpdateAutoScale(int count)", "static uint32_t vfoSweepMeasureStep(void)",
        "static bool vfoSweepNear(uint32_t entry, uint32_t f)", "static bool vfoSweepIsBlocked(uint32_t f)", "static bool vfoSweepIsSkipped(uint32_t f)",
        "static uint32_t vfoSweepSignalEntry(uint32_t centre)", "static void vfoSweepBlockAdd(uint32_t f)", "static void vfoSweepBlockClear(void)",
        "static void vfoSweepNoiseReset(void)", "static void vfoSweepNoiseAddColumn(uint8_t mean)",
        "static bool vfoScanLimitsNormalise(int *fLower, int *fUpper)", "static bool vfoSweepRangeValid(uint32_t lo, uint32_t hi)",
        "static void vfoSweepRangeSetup(void)", "static void vfoSweepCfgBuild(uint8_t *raw, uint8_t tail, uint8_t maxIdx, bool range, uint8_t filter)",
        "static void vfoSweepCfgLoad(void)", "static bool vfoSweepCfgSave(void)", "static void vfoSweepTune(uint32_t f)",
        "static bool vfoSweepFreqAllowed(uint32_t f, uint32_t ref)", "static bool vfoSweepRefineKOk(int k)", "static void vfoSweepRefineTuneK(int k)",
        "static uint8_t vfoSweepRefineDrop(void)", "static bool vfoSweepRefineBelow(uint8_t level)", "static uint32_t vfoSweepSnapToStep(uint32_t c)",
        "static void vfoSweepRefineDone(void)", "static void vfoSweepRefineBeginUp(void)", "static void vfoSweepRefineBeginDown(void)",
        "static void vfoSweepRefineStart(void)", "static bool vfoSweepRefineStep(uint8_t level)",
        "static bool vfoSweepDetect(uint8_t level)", "static void vfoSweepListenFm(uint32_t f)", "static void vfoSweepStartListening(uint32_t f)", "static void vfoSweepListenTick(uint8_t level)",
        "static void vfoSweepDrawListenTime(bool clear)", "static void vfoSweepStopListening(void)",
        "static uint8_t vfoSweepSpanIdx(void)", "static uint32_t vfoSweepSpanOf(uint8_t idx)",
        "static void vfoSweepWidthFmt(char *b, int n, uint32_t span, bool shortUnits)", "static void vfoSweepSpanApply(uint8_t idx)",
        "static bool vfoSweepSettingsApply(void)", "static void vfoSweepSettingsDigit(int keyval)", "static void vfoSweepSettingsChange(int dir)",
        "static void vfoSweepSettingsItemText(uint8_t item, char *buffer)"]
FUNCS = {s: func(VFO, s) for s in SIGS}
FE = func(UU, "void freqEnterReset(void)") + func(UU, "int freqEnterRead(int startDigit, int endDigit, bool simpleDigits)")

HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#define MIN(a,b) (((a)<(b))?(a):(b))
#define MAX(a,b) (((a)>(b))?(a):(b))
#define SAFE_MIN(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a < _b ? _a : _b; })
#define SAFE_SWAP(a, b) ({ typeof (a) _a = a; a = b; b = _a; })
#define SAFE_MAX(a, b) ({ typeof (a) _a = (a); typeof (b) _b = (b); _a > _b ? _a : _b; })
#define VFO_SWEEP_NUM_SAMPLES 160
#define VFO_SWEEP_PIXELS_PER_STEP 4
#define VFO_SWEEP_GRAPH_START_Y 10
#define VFO_SWEEP_GRAPH_HEIGHT_Y 78
#define SCREEN_LINE_BUFFER_SIZE 17
#define DISPLAY_SIZE_X 160
#define DISPLAY_SIZE_Y 128
#define FREQ_ENTER_DIGITS_MAX 12
#define FREQUENCY_OUT_OF_BAND (-1)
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
#define VFO_SWEEP_STEP_TIME_ACTIVE 6
#define THEME_ITEM_FG_DECORATION 0
#define THEME_ITEM_BG 0
#define FONT_SIZE_1 0
#define CODEPLUG_CUSTOM_DATA_TYPE_SPECTRUM_CFG 20
#include "user_interface/uiFmtTrunc.h"
%(SPS)s
%(DEFS)s
%(TABLE)s
%(STEPT)s
static const int MELODY_ACK_BEEP = 1, MELODY_ERROR_BEEP = 2; static int melody = 0;
static void soundSetMelody(const int m) { melody = m; }
typedef struct { uint32_t start; uint32_t timeout; } ticksTimer_t;
static uint32_t NOW = 0;
static uint32_t ticksGetMillis(void) { return NOW; }
static void ticksTimerStart(ticksTimer_t *t, uint32_t ms) { t->start = NOW; t->timeout = ms; }
static bool ticksTimerHasExpired(ticksTimer_t *t) { return (NOW - t->start) >= t->timeout; }
typedef struct { uint16_t rxTone; uint32_t txFreq; uint32_t rxFreq; int chMode; uint8_t VFOflag5; } chan_t;
static chan_t chanData = { 0xFFFF, 14550000U, 14550000U, RADIO_MODE_ANALOG, 0x40 }; static chan_t *currentChannelData = &chanData;
static struct { struct { uint32_t scanSweepCurrentFreq; ticksTimer_t timer; int sweepStepSizeIndex; int sweepSampleIndex; int sweepSampleIndexIncrement; } Scan;
                struct { char digits[FREQ_ENTER_DIGITS_MAX]; int index; } FreqEnter; } uiDataGlobal;
static struct { uint32_t vfoScanLow[2]; uint32_t vfoScanHigh[2]; int currentVFONumber; uint16_t vfoSweepSettings; } nonVolatileSettings;
#define settingsSet(a, b) ((a) = (b))
static struct { const char *off; } langData = { "Off" }; static typeof(langData) *currentLanguage = &langData;
/* приймач: рівень залежить від частоти, на яку НАСПРАВДІ перебудовано */
static int mode = RADIO_MODE_ANALOG; static int amp = 0; static uint16_t css = 0xFFFF; static uint32_t tuned = 0; static int tunes = 0;
static int trxGetMode(void) { return mode; }
static void trxSetModeAndBandwidth(int m, bool bw) { (void)bw; mode = m; }
static void trxSetFrequency(uint32_t rx, uint32_t tx, int d) { (void)tx; (void)d; tuned = rx; tunes++; }
static int codeplugGetCSSType(uint16_t t) { return (t == 0xFFFF) ? CSS_TYPE_NONE : 1; }
static void trxSetRxCSS(int dev, uint16_t t) { (void)dev; css = t; }
static void radioSetAudioPath(bool fm) { (void)fm; }
static void audioAmpEnable(int c) { (void)c; amp = 1; }
static void LedWrite(int l, int v) { (void)l; (void)v; } static void displayLightTrigger(bool k) { (void)k; } static void settingsSetVFODirty(void) {}
static void trxTerminateCheckAnalogSquelch(int d) { (void)d; amp = 0; }
static int codeplugChannelGetFlag(chan_t *c, int f) { (void)c; (void)f; return 0; }
static int trxGetBandFromFrequency(uint32_t f) { if ((f >= 13600000U) && (f <= 17400000U)) return 0; if ((f >= 40000000U) && (f <= 48000000U)) return 2; return -1; }
static void vfoSweepDrawLastFound(bool r) { (void)r; }
static void vfoSweepDrawSample(int i) { (void)i; }
#define RADIO_BAND_UHF 2
#define TRX_RX_FREQ_BAND 0
static struct { int trxCurrentBand[2]; } radioDevices[1];
static void vfoSweepMarkListened(uint32_t f, uint8_t l) { (void)f; (void)l; }   /* R125-FIX2: маркер -- test_r125fix2 */
static void displayFillRect(int x, int y, int w, int h, bool c) { (void)x; (void)y; (void)w; (void)h; (void)c; }
static void displayRenderRows(int a, int b) { (void)a; (void)b; }
static void displayThemeApply(int a, int b) { (void)a; (void)b; }
static void displayThemeResetToDefault(void) {}
static void displayPrintCentered(int y, const char *t, int f) { (void)y; (void)t; (void)f; }
/* флеш: блок 20 */
static uint8_t flashBlk[8]; static int flashLen = 0; static int flashWrites = 0;
static bool codeplugGetOpenGD77CustomDataBounded(int t, uint8_t *buf, int maxLen) { (void)t; if (flashLen == 0) return false; memcpy(buf, flashBlk, (size_t)MIN(maxLen, flashLen)); return true; }
static int dmrAesEnsureCustomDataRegion(void) { return 1; }   /* R143 */
static bool codeplugSetOpenGD77CustomData(int t, uint8_t *buf, int len) { (void)t; if ((flashLen != 0) && (flashLen != len)) return false; memcpy(flashBlk, buf, (size_t)len); flashLen = len; flashWrites++; return true; }
/* змінні огляду (R120 і раніше) */
static bool vfoSweepWide = false; static uint8_t vfoSweepSubIndex = 0, vfoSweepColumnPeak = 0;
#define VFO_SWEEP_SETTINGS_WORD(stepIdx, floor, gain) \
	((uint16_t)((((stepIdx) & 0x7) << 12) | (((floor) & 0x1F) << 7) | ((gain) & 0x7F) | (vfoSweepWide ? VFO_SWEEP_WIDE_FLAG : 0)))
static bool vfoSweepAutoScroll = false, vfoSweepScrollPending = false;
static uint8_t vfoSweepSamples[VFO_SWEEP_NUM_SAMPLES];
static bool vfoSweepAutoScale = true, vfoSweepAutoPrimed = false;
static uint8_t vfoSweepAutoFloor = 14, vfoSweepAutoGain = 86;
static bool vfoSweepListening = false; static ticksTimer_t vfoSweepListenTimer; static uint32_t vfoSweepListenFreq = 0;
static uint8_t vfoSweepThreshold = 255; static bool vfoSweepThresholdManual = false, vfoSweepConfirmPending = false;
static bool vfoSweepListenModeSwitched = false, vfoSweepListenCssOff = false; static uint32_t vfoSweepLastFoundFreq = 0;
static uint32_t vfoSweepBlocked[VFO_SWEEP_BLOCK_NUM]; static uint8_t vfoSweepBlockedNext = 0, vfoSweepBlockedCount = 0;
%(R125)s
%(FE)s
static void vfoSweepStopListening(void);
static void vfoSweepDrawListenTime(bool clear);
static void vfoSweepStartListening(uint32_t f);
static void vfoSweepDrawSmeter(bool clear, bool render) { (void)clear; (void)render; }   /* R125-FIX1: S-рядок -- екран (перевіряє test_r125fix1) */
static void vfoSweepSmeterTick(void) { }
%(FUNCS)s

/* ---- огляд: сигнал -- плато рівня 110 у +-SIG_W навколо SIG_C, решта -- шум 60 ---- */
static uint32_t SIG_C = 0, SIG_W = 0; static int lastOrd = 0;
static uint8_t levelAt(uint32_t f) { if (SIG_C && (((f >= SIG_C) ? (f - SIG_C) : (SIG_C - f)) <= SIG_W)) return 110; return 60; }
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
			if (++guard > 200) break;   /* R125-FIX2: домір -- до 65 вимірів */
		}
	}
	return 0;
}
static long dist(uint32_t a, uint32_t b) { return (a >= b) ? (long)(a - b) : -(long)(b - a); }
static void setRange(uint32_t lo, uint32_t hi, bool on) { nonVolatileSettings.vfoScanLow[0] = lo; nonVolatileSettings.vfoScanHigh[0] = hi; vfoSweepCfgRange = on; vfoSweepRangeSetup(); }

int main(void)
{
	char buf[64];
	/* Т1 */
	setRange(14400000U, 14600000U, true);
	printf("T1a active=%%d n=%%u f0=%%u f159=%%u\n", vfoSweepRangeActive, vfoSweepRangeN, vfoSweepFreqForOrdinal(0), vfoSweepFreqForOrdinal(159));
	setRange(43000000U, 44000000U, true);
	printf("T1b n=%%u f0=%%u flast=%%u f1=%%u ms=%%u f400=%%u\n", vfoSweepRangeN, vfoSweepFreqForOrdinal(0), vfoSweepFreqForOrdinal(160 * vfoSweepRangeN - 1),
		vfoSweepFreqForOrdinal(1), (unsigned)(160 * vfoSweepRangeN * 6), vfoSweepFreqForOrdinal(400));
	setRange(14400000U, 14601250U, true);
	printf("T1c n=%%u\n", vfoSweepRangeN);
	/* Т2 */
	setRange(17000000U, 43000000U, true); printf("T2 cross=%%d", vfoSweepRangeActive);
	setRange(0U, 14600000U, true); printf(" zero=%%d", vfoSweepRangeActive);
	setRange(14600000U, 14400000U, true); printf(" rev=%%d", vfoSweepRangeActive);
	setRange(14400000U, 14600000U, false); printf(" off=%%d\n", vfoSweepRangeActive);
	vfoSweepRangeActive = false; vfoSweepRangeN = 1;
	/* Т3: грубий крок 12,5 кГц, сигнал не на сітці (145,506), плато +-7 кГц */
	vfoSweepThreshold = 80; uiDataGlobal.Scan.sweepStepSizeIndex = 6; chanData.rxFreq = 14550000U;
	SIG_C = 14550600U; SIG_W = 700;
	{ uint32_t r = passFrom(0); printf("T3a listen=%%u err=%%ld\n", r, dist(r, SIG_C)); }
	vfoSweepStopListening();
	/* Т3: дрібний крок (0,78 кГц), сигнал 145,5103, плато +-6 кГц */
	uiDataGlobal.Scan.sweepStepSizeIndex = 2; SIG_C = 14551030U; SIG_W = 600;
	{ uint32_t r = passFrom(0); printf("T3b listen=%%u err=%%ld edge=%%ld\n", r, dist(r, SIG_C), dist(vfoSweepFreqForOrdinal(lastOrd), SIG_C)); }
	vfoSweepStopListening();
	/* Т4: крок 3,125 кГц, плато +-8 кГц; слухаємо, *, новий прохід -- ні зупинки, ні доміру */
	uiDataGlobal.Scan.sweepStepSizeIndex = 4; SIG_C = 14550000U; SIG_W = 800;
	{ uint32_t r = passFrom(0); vfoSweepBlockAdd(vfoSweepSignalEntry(r)); vfoSweepStopListening(); tunes = 0;
	  uint32_t r2 = passFrom(0); printf("T4 first=%%ld again=%%u tunes=%%d\n", dist(r, SIG_C), r2, tunes); }
	vfoSweepBlockClear();
	/* Т5: # -- пропуск до кінця проходу */
	uiDataGlobal.Scan.sweepStepSizeIndex = 6; SIG_C = 14550600U; SIG_W = 700;
	{ uint32_t r = passFrom(0); vfoSweepSkip = vfoSweepSignalEntry(vfoSweepListenFreq); vfoSweepStopListening();
	  uint32_t r2 = passFrom(lastOrd); vfoSweepSkip = 0; uint32_t r3 = passFrom(0);
	  printf("T5 first=%%d rest=%%u next=%%d blocked=%%u\n", r != 0, r2, r3 != 0, vfoSweepBlockedCount); }
	vfoSweepStopListening();
	/* Т6: мін. 3 с */
	vfoSweepCfgTail = 4; vfoSweepCfgMax = 0; NOW = 1000; vfoSweepStartListening(14550000U);
	NOW = 2000; vfoSweepListenTick(110); NOW = 4900; vfoSweepListenTick(60); int l1 = vfoSweepListening;
	NOW = 5000; vfoSweepListenTick(60); printf("T6 tail 4900=%%d 5000=%%d\n", l1, vfoSweepListening);
	/* Т6: макс. 10 с */
	vfoSweepCfgTail = 1; vfoSweepCfgMax = 2; vfoSweepSkip = 0; vfoSweepBlockClear(); vfoSweepRefineLo = 0; vfoSweepRefineHi = 1248;
	NOW = 100000; vfoSweepStartListening(14550000U);
	for (NOW = 101000; NOW < 110000; NOW += 1000) vfoSweepListenTick(110);
	int l2 = vfoSweepListening; NOW = 110000; vfoSweepListenTick(110);
	printf("T6 max 109000=%%d 110000=%%d skip=%%d blocked=%%u amp=%%d\n", l2, vfoSweepListening, vfoSweepSkip != 0, vfoSweepBlockedCount, amp);
	vfoSweepCfgMax = 0; vfoSweepSkip = 0;
	/* Т7: блок 20 */
	flashLen = 0; flashWrites = 0; vfoSweepCfgLoad(); printf("T7 none=%%u,%%u,%%d", vfoSweepCfgTail, vfoSweepCfgMax, vfoSweepCfgRange);
	vfoSweepCfgSave(); printf(" w0=%%d", flashWrites);
	vfoSweepCfgTail = 3; vfoSweepCfgSave(); printf(" w1=%%d", flashWrites); vfoSweepCfgSave(); printf(" w2=%%d", flashWrites);
	vfoSweepCfgTail = 1; vfoSweepCfgLoad(); printf(" load=%%u", vfoSweepCfgTail);
	flashBlk[0] = 2; vfoSweepCfgLoad(); printf(" ver2=%%u,%%u,%%d", vfoSweepCfgTail, vfoSweepCfgMax, vfoSweepCfgRange);
	flashBlk[0] = 1; flashBlk[1] = 0x92; flashBlk[2] = 1; vfoSweepCfgLoad(); printf(" oob=%%u,%%u,%%d\n", vfoSweepCfgTail, vfoSweepCfgMax, vfoSweepCfgRange);
	vfoSweepCfgRange = false;
	/* Т8: поріг */
	vfoSweepThreshold = 255; vfoSweepThresholdManual = false; vfoSweepAutoPrimed = false;
	vfoSweepWide = true; memset(vfoSweepSamples, 74, sizeof(vfoSweepSamples)); vfoSweepNoiseReset();
	for (int i = 0; i < 160; i++) vfoSweepNoiseAddColumn(60);
	vfoSweepUpdateAutoScale(160); printf("T8 wide=%%u", vfoSweepThreshold);
	vfoSweepWide = false; vfoSweepThreshold = 255; vfoSweepAutoPrimed = false; memset(vfoSweepSamples, 70, sizeof(vfoSweepSamples));
	vfoSweepUpdateAutoScale(160); printf(" narrow=%%u\n", vfoSweepThreshold);
	/* Т9: налаштування */
	nonVolatileSettings.vfoScanLow[0] = 0; nonVolatileSettings.vfoScanHigh[0] = 0; flashLen = 0; flashWrites = 0;
	freqEnterReset(); vfoSweepSetTyped = 0; vfoSweepSetLo = 14550000U; vfoSweepSetHi = 14650000U; vfoSweepSetRange = true;   /* цифри меж -- у «Від–До» */
	vfoSweepSetSel = 1; { int d[6] = {1,4,4,0,0,0}; for (int i = 0; i < 6; i++) vfoSweepSettingsDigit(d[i]); }
	vfoSweepSetSel = 2; { int d[6] = {1,4,6,0,0,0}; for (int i = 0; i < 6; i++) vfoSweepSettingsDigit(d[i]); }
	vfoSweepSetRange = true; vfoSweepSetTail = 2; vfoSweepSetMax = 3;
	{ bool ok = vfoSweepSettingsApply(); printf("T9 lo=%%u hi=%%u ok=%%d lowNv=%%u highNv=%%u cfg=%%u,%%u,%%d w=%%d\n", vfoSweepSetLo, vfoSweepSetHi, ok,
	  nonVolatileSettings.vfoScanLow[0], nonVolatileSettings.vfoScanHigh[0], vfoSweepCfgTail, vfoSweepCfgMax, vfoSweepCfgRange, flashWrites); }
	vfoSweepSetSel = 1; melody = 0; { int d[6] = {5,0,0,0,0,0}; for (int i = 0; i < 6; i++) vfoSweepSettingsDigit(d[i]); }
	printf("T9 oob lo=%%u err=%%d\n", vfoSweepSetLo, melody == MELODY_ERROR_BEEP);
	vfoSweepSetLo = 17000000U; vfoSweepSetHi = 43000000U; vfoSweepSetRange = true;
	{ bool ok = vfoSweepSettingsApply(); printf("T9 cross range ok=%%d", ok); }
	vfoSweepSetRange = false; { bool ok = vfoSweepSettingsApply(); printf(" norange ok=%%d hiNv=%%u\n", ok, nonVolatileSettings.vfoScanHigh[0]); }
	vfoSweepSetSel = 3; vfoSweepSetTail = 5; vfoSweepSettingsChange(1); printf("T9 clamp tail=%%u", vfoSweepSetTail);
	vfoSweepSetSel = 4; vfoSweepSetMax = 0; vfoSweepSettingsChange(-1); printf(" max=%%u", vfoSweepSetMax);
	vfoSweepSetSel = 0; vfoSweepSetRange = false; vfoSweepSettingsChange(1); printf(" mode=%%d\n", vfoSweepSetRange);
	/* Т10: довжини рядків */
	{
		int worst = 0;
		vfoSweepSetLo = 47999900U; vfoSweepSetHi = 47999900U;
		for (int r = 0; r < 2; r++) for (int t = 0; t < (int)VFO_SWEEP_TAIL_NUM; t++) for (int m = 0; m < (int)VFO_SWEEP_MAX_NUM; m++)
		{
			vfoSweepSetRange = r; vfoSweepSetTail = (uint8_t)t; vfoSweepSetMax = (uint8_t)m;
			for (uint8_t it = 0; it < VFO_SWEEP_SET_NUM; it++) { memset(buf, 0, sizeof(buf)); vfoSweepSettingsItemText(it, buf); if ((int)strlen(buf) > worst) worst = (int)strlen(buf); }
		}
		vfoSweepSetSel = 1; vfoSweepSetTyped = 3; memcpy(uiDataGlobal.FreqEnter.digits, "145---", 6); vfoSweepSettingsItemText(1, buf);
		printf("T10 worst=%%d typing=%%s\n", worst, buf);
		vfoSweepSetTail = 1; vfoSweepSettingsItemText(3, buf); printf("T10 tail=%%s", buf); vfoSweepSetMax = 4; vfoSweepSettingsItemText(4, buf); printf(" max=%%s\n", buf);
	}
	/* Т11: «Центр» -- рядок 1 ширина (ручкою, межі 0..7), рядок 2 центр (ручкою або цифрами -- частота VFO), зелена пише ширину як SK2 + ручка */
	{
		char b1[SCREEN_LINE_BUFFER_SIZE], b2[SCREEN_LINE_BUFFER_SIZE], b3[SCREEN_LINE_BUFFER_SIZE], b4[SCREEN_LINE_BUFFER_SIZE];
		uint32_t lo0;
		vfoSweepSetRange = false; vfoSweepSetTyped = 0; vfoSweepWide = false; uiDataGlobal.Scan.sweepStepSizeIndex = 6;
		vfoSweepSetLo = nonVolatileSettings.vfoScanLow[0]; vfoSweepSetHi = nonVolatileSettings.vfoScanHigh[0];   /* межі не змінено (як після відкриття) */
		vfoSweepSetCentre = chanData.rxFreq;   /* як після відкриття: центр = частота VFO */
		nonVolatileSettings.vfoSweepSettings = (uint16_t)((6 << 12) | (5 << 7) | 33);
		vfoSweepSetSpan = vfoSweepSpanIdx(); vfoSweepSettingsItemText(1, b1); vfoSweepSettingsItemText(2, b2);
		vfoSweepSetSel = 1; vfoSweepSettingsChange(1); vfoSweepSettingsItemText(1, b3); vfoSweepSettingsChange(1);
		printf("T11 idx=%%u w=%%s c=%%s up=%%s clamp=%%u\n", vfoSweepSpanIdx(), b1, b2, b3, vfoSweepSetSpan);
		lo0 = vfoSweepSetLo; vfoSweepSetSel = 2; vfoSweepSettingsChange(1);
		vfoSweepSetSel = 1; { bool ok = vfoSweepSettingsApply(); printf("T11 apply ok=%%d wide=%%d word=%%04x lo=%%d\n", ok, vfoSweepWide, nonVolatileSettings.vfoSweepSettings, vfoSweepSetLo == lo0); }
		vfoSweepSetSpan = 0; for (int i = 0; i < 3; i++) vfoSweepSettingsChange(-1); vfoSweepSettingsItemText(1, b4); vfoSweepSettingsApply();
		printf("T11 low=%%s idx=%%u wide=%%d word=%%04x\n", b4, uiDataGlobal.Scan.sweepStepSizeIndex, vfoSweepWide, nonVolatileSettings.vfoSweepSettings);
	}
	return 0;
}
'''


def build(funcs, tag):
    sps = rd(os.path.join(INC, "user_interface", "languages", "spectrum_ua.h"), "cp1251")
    src = HARNESS % {"SPS": sps, "DEFS": DEFS, "TABLE": TABLE, "STEPT": STEPT, "R125": R125BLOCK, "FE": FE,
                     "FUNCS": "\n".join(funcs[s] for s in SIGS)}
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "h.c")
        with open(c, "wb") as f:
            f.write(src.encode("cp1251", errors="replace"))
        r = subprocess.run(["gcc", "-std=gnu11", "-w", "-I", INC, "-o", os.path.join(t, "h"), c], capture_output=True)
        if r.returncode != 0:
            check(False, "%s: збірка гарнесу: %s" % (tag, r.stderr.decode("utf-8", "replace")[-900:]))
            return None
        r = subprocess.run([os.path.join(t, "h")], capture_output=True, timeout=60)
    return r.stdout.decode("cp1251")


def verdict(out):
    bad = []
    d = {}
    for ln in out.splitlines():
        k, _, rest = ln.partition(" ")
        d.setdefault(k, []).append(rest)
    g = lambda k, i=0: d.get(k, [""] * (i + 1))[i] if len(d.get(k, [])) > i else ""
    if g("T1a") != "active=1 n=1 f0=14400000 f159=14600000":
        bad.append("Т1 <= 2 МГц: %s" % g("T1a"))
    m = re.match(r"n=(\d+) f0=(\d+) flast=(\d+) f1=(\d+) ms=(\d+) f400=(\d+)", g("T1b"))
    if not m or m.group(1) != "5" or m.group(2) != "43000000" or m.group(3) != "44000000" or m.group(4) != "43001251" or m.group(5) != "4800" or m.group(6) != "43500625":
        bad.append("Т1 430-440: %s" % g("T1b"))
    if g("T1c") != "n=2":
        bad.append("Т1 2 МГц + 12,5 кГц: %s" % g("T1c"))
    if g("T2") != "cross=0 zero=0 rev=0 off=0":
        bad.append("Т2 межі/режим: %s" % g("T2"))
    # R125-FIX2: слухаємо центр, округлений до кроку VFO (тут 12,5 кГц): 145,5060 -> 145,5000; 145,5103 -> 145,5125
    m = re.match(r"listen=(\d+) err=(-?\d+)", g("T3a"))
    if not m or m.group(1) != "14550000":
        bad.append("Т3 грубий крок -- не центр: %s" % g("T3a"))
    m = re.match(r"listen=(\d+) err=(-?\d+) edge=(-?\d+)", g("T3b"))
    if not m or m.group(1) != "14551250" or abs(int(m.group(3))) < 500:
        bad.append("Т3 дрібний крок -- не центр (або огляд став не на краю): %s" % g("T3b"))
    m = re.match(r"first=(-?\d+) again=(\d+) tunes=(\d+)", g("T4"))
    if not m or abs(int(m.group(1))) > 312 or m.group(2) != "0" or m.group(3) != "0":
        bad.append("Т4 блок навколо центру на ширину сигналу: %s" % g("T4"))
    if g("T5") != "first=1 rest=0 next=1 blocked=0":
        bad.append("Т5 # -- пропуск до кінця проходу: %s" % g("T5"))
    if g("T6", 0) != "tail 4900=1 5000=0":
        bad.append("Т6 мін. 3 с: %s" % g("T6", 0))
    if g("T6", 1) != "max 109000=1 110000=0 skip=1 blocked=0 amp=0":
        bad.append("Т6 макс. 10 с: %s" % g("T6", 1))
    if g("T7") != "none=1,0,0 w0=0 w1=1 w2=1 load=3 ver2=1,0,0 oob=2,0,1":
        bad.append("Т7 блок 20: %s" % g("T7"))
    if g("T8") != "wide=68 narrow=78":
        bad.append("Т8 поріг: %s" % g("T8"))
    if g("T9", 0) != "lo=14400000 hi=14600000 ok=1 lowNv=14400000 highNv=14600000 cfg=2,3,1 w=1":
        bad.append("Т9 застосування: %s" % g("T9", 0))
    if g("T9", 1) != "oob lo=14400000 err=1":
        bad.append("Т9 поза діапазоном: %s" % g("T9", 1))
    if g("T9", 2) != "cross range ok=0 norange ok=1 hiNv=43000000":
        bad.append("Т9 межа діапазону: %s" % g("T9", 2))
    if g("T9", 3) != "clamp tail=5 max=0 mode=1":
        bad.append("Т9 зміна значень: %s" % g("T9", 3))
    m = re.match(r"worst=(\d+) typing=(.*)", g("T10"))
    if not m or int(m.group(1)) > 16 or m.group(2) != "145.---":   # «Від» -- значком ліворуч (2026-12-27)
        bad.append("Т10 ширина/введення: %s" % g("T10"))
    if g("T10", 1) != "tail=Слух. мін.:0.8с max=Слух. макс.:30с":
        bad.append("Т10 значення: %s" % g("T10", 1))
    if g("T11") != "idx=6 w=2 МГц c=145.500 up=20 МГц clamp=7":
        bad.append("Т11 «Центр» ширина/центр: %s" % g("T11"))
    if g("T11", 1) != "apply ok=1 wide=1 word=e2a1 lo=1":
        bad.append("Т11 зелена: ширина 20 МГц: %s" % g("T11", 1))
    if g("T11", 2) != "low=31 кГц idx=0 wide=0 word=02a1":
        bad.append("Т11 найвужча ширина: %s" % g("T11", 2))
    return bad


HAVE_GCC = shutil.which("gcc") is not None
if HAVE_GCC:
    out = build(FUNCS, "справжні функції")
    if out is not None:
        b = verdict(out)
        check(not b, "справжні функції: " + "; ".join(b))
        print(out.strip().replace("\n", " | "))
else:
    print("test_r125spectrum: ПРОПУСК хостової частини -- немає gcc")


def mutant(name, sig, a, b):
    if not HAVE_GCC:
        return
    f = dict(FUNCS)
    if f[sig].count(a) != 1:
        check(False, "мутант «%s»: якір не знайдено" % name)
        return
    f[sig] = f[sig].replace(a, b)
    o = build(f, "мутант " + name)
    check(o is not None and verdict(o), "мутант «%s» НЕ піймано" % name)


mutant("«Від–До» вимкнено в геометрії", "static uint32_t vfoSweepFreqForOrdinal(int32_t ordinal)", "if (vfoSweepRangeActive)", "if (0)")
mutant("останній вимір не = До (без залишку)", "static uint32_t vfoSweepFreqForOrdinal(int32_t ordinal)", " + ((o * ((hi - lo) % last)) / last)", "")
mutant("межі через діапазон", "static bool vfoSweepRangeValid(uint32_t lo, uint32_t hi)", "&& (trxGetBandFromFrequency(hi) == band)", "")
mutant("слухати край (без центру)", "static void vfoSweepRefineDone(void)",
       "vfoSweepSnapToStep((uint32_t)((int32_t)f0 + ((int32_t)vfoSweepRefineLo + (int32_t)vfoSweepRefineHi) / 2))", "vfoSweepSnapToStep(f0)")
mutant("блок без півширини", "static uint32_t vfoSweepSignalEntry(uint32_t centre)",
       "return ((centre & VFO_SWEEP_ENTRY_FREQ_MASK) | (units << VFO_SWEEP_ENTRY_HALF_SHIFT));", "return (centre & VFO_SWEEP_ENTRY_FREQ_MASK);")
# R125-FIX2: пропуск перевіряється і в огляді (vfoSweepDetect), і на доміряному центрі (vfoSweepRefineDone) -- мутант прибирає обидва
if HAVE_GCC:
    _f = dict(FUNCS)
    _d, _r = "static bool vfoSweepDetect(uint8_t level)", "static void vfoSweepRefineDone(void)"
    if (_f[_d].count("&& (vfoSweepIsSkipped(f) == false)") == 1) and (_f[_r].count(" || vfoSweepIsSkipped(centre)") == 1):
        _f[_d] = _f[_d].replace("&& (vfoSweepIsSkipped(f) == false)", "")
        _f[_r] = _f[_r].replace(" || vfoSweepIsSkipped(centre)", "")
        _o = build(_f, "мутант без тимчасового пропуску")
        check(_o is not None and verdict(_o), "мутант «без тимчасового пропуску» НЕ піймано")
    else:
        check(False, "мутант «без тимчасового пропуску»: якір не знайдено")
mutant("хвіст фіксований 0,8 с", "static void vfoSweepListenTick(uint8_t level)",
       "ticksTimerStart(&vfoSweepListenTimer, VFO_SWEEP_TAIL_MS[vfoSweepCfgTail]);", "ticksTimerStart(&vfoSweepListenTimer, VFO_SWEEP_LISTEN_HANG_MS);")
mutant("макс. блокує замість пропуску", "static void vfoSweepListenTick(uint8_t level)",
       "vfoSweepSkip = vfoSweepSignalEntry(vfoSweepListenFreq);", "vfoSweepBlockAdd(vfoSweepSignalEntry(vfoSweepListenFreq));")
mutant("запис завжди", "static bool vfoSweepCfgSave(void)", "if (memcmp(old, raw, VFO_SWEEP_CFG_LEN) == 0)", "if (0)")
mutant("індекс поза межами не відкидається", "static void vfoSweepCfgLoad(void)",
       "vfoSweepCfgMax = ((maxIdx < VFO_SWEEP_MAX_NUM) ? maxIdx : VFO_SWEEP_MAX_DEFAULT);", "vfoSweepCfgMax = maxIdx;")
mutant("поріг від піку стовпчика", "static void vfoSweepUpdateAutoScale(int count)", "if ((vfoSweepSubSamples() > 1) && (vfoSweepNoiseNAll != 0))", "if (0)")
mutant("«Від-До» без перевірки діапазону", "static bool vfoSweepSettingsApply(void)",
       "(vfoSweepSetRange && (vfoSweepRangeValid((uint32_t)fLower, (uint32_t)fUpper) == false))", "0")

# ---------------------------------------------------------------- Т11: статика
he = func(VFO, "static void handleEvent(uiEvent_t *ev)")
i_set = he.find("if (vfoSweepSetOpen && (ev->events & (KEY_EVENT | FUNCTION_EVENT)))")
i_bar = he.find("// Stop the scan on any key except")
i_green = he.find("if (ev->keys.key == KEY_GREEN)")
i_hash = he.find("if (vfoSweepListening && (ev->keys.key == KEY_HASH))")
check(0 <= i_set < i_green < i_hash < i_bar, "Т11: налаштування, зелена, # -- до бар'єра «будь-яка клавіша = вихід» (%d %d %d %d)" % (i_set, i_green, i_hash, i_bar))
gblk = he[i_green:i_green + 300]
check("keyboardReset();" in gblk and gblk.index("keyboardReset();") < gblk.index("vfoSweepSettingsOpen();"), "Т11: зелена -- keyboardReset() перед відкриттям налаштувань")
hblk = he[i_hash:i_hash + 400]
check("vfoSweepSkip = vfoSweepSignalEntry(vfoSweepListenFreq);" in hblk and "keyboardReset();" in hblk and "vfoSweepBlockAdd" not in hblk,
      "Т11: # -- тимчасовий пропуск (не блок) і keyboardReset()")
star = he[he.find("if (vfoSweepListening && (ev->keys.key == KEY_STAR))"):]
check("vfoSweepBlockAdd(vfoSweepSignalEntry(vfoSweepListenFreq));" in star[:500], "Т11: * -- блок навколо центру на півширину сигналу")
sk = func(VFO, "static void vfoSweepSettingsKey(uiEvent_t *ev)")
check(all(x in sk for x in ("KEYCHECK_PRESS(ev->keys, KEY_FRONT_DOWN)", "KEYCHECK_PRESS(ev->keys, KEY_FRONT_UP)", "KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_INCREMENT)",
                                "KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_DECREMENT)", "KEYCHECK_SHORTUP(ev->keys, KEY_GREEN)", "KEYCHECK_SHORTUP(ev->keys, KEY_RED)",
                                "KEYCHECK_SHORTUP_NUMBER(ev->keys)")), "Т11: клавіші екрана налаштувань -- як у стокових меню MD-UV380")
red = sk[sk.index("KEYCHECK_SHORTUP(ev->keys, KEY_RED)"):]
check("vfoSweepSettingsClose();" in red[:200] and "vfoSweepSettingsApply" not in red[:200], "Т11: червона -- назад у спектр без збереження")
cl = func(VFO, "static void vfoSweepSettingsClose(void)")
check("vfoSweepRestart();" in cl and "vfoSweepUpdateSamples(0, true, 0);" in cl and "uiVFOModeStopScanning" not in cl, "Т11: вихід з налаштувань -- огляд з нуля в спектрі (не вихід зі спектра)")
op = func(VFO, "static void vfoSweepSettingsOpen(void)")
check("vfoSweepStopListening();" in op, "Т11: налаштування -- прослуховування зупинено")
step = func(VFO, "static void sweepScanStep(void)")
check(step.find("if (vfoSweepSetOpen)") < step.find("if (vfoSweepListening)"), "Т11: огляд стоїть, поки відкриті налаштування")
i_rt = step.find("retunedEarly = true;")
i_draw = step.find("vfoSweepDrawSample(uiDataGlobal.Scan.sweepSampleIndex);")
check(0 <= i_rt < i_draw, "Т11 (С3): перебудова на наступну частоту ДО малювання стовпчика")
check("if (retunedEarly == false)" in step, "Т11 (С3): у кінці тіку -- без повторної перебудови")
check("vfoSweepPassComplete = true;\n\t\t\tvfoSweepSkip = 0;" in step, "Т11: тимчасовий пропуск скидається в кінці проходу")
check(step.count("vfoSweepNoiseAddColumn(") == 1 and "vfoSweepNoiseColSum += radioDevices[RADIO_DEVICE_PRIMARY].trxRxSignal;" in step, "Т11 (С4): середнє підвимірів -- у огляді")
init = func(VFO, "static void sweepScanInit(void)")
check("vfoSweepCfgLoad();" in init and "vfoSweepRangeSetup();" in init, "Т11: вхід у спектр -- блок 20 і режим огляду")
stop = func(VFO, "void uiVFOModeStopScanning(void)")
check("vfoSweepSetOpen = false;" in stop and "vfoSweepRangeActive = false;" in stop, "Т11: вихід зі спектра закриває налаштування й «Від–До»")
st = func(VFO, "static void setSweepIncDecSetting(sweepSetting_t type, bool increment)")
check("if (vfoSweepRangeActive)" in st and "vfoSweepCfgSave" not in st, "Т11: SK2 + ротор з «Від–До» -- звичайні ширини на сеанс, без запису у флеш")
up = func(VFO, "static void handleUpKey(uiEvent_t *ev)")
dn = func(VFO, "static void handleDownKey(uiEvent_t *ev)")
check("if (vfoSweepRangeActive && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0))" in up and "if (vfoSweepRangeActive && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0))" in dn,
      "Т11: ручка без SK2 у «Від–До» центр не зсуває")
CH = rd(os.path.join(INC, "functions", "codeplug.h"))
m = re.search(r"#if defined\(ENABLE_FAST_SCAN\)\n\tCODEPLUG_CUSTOM_DATA_TYPE_SPECTRUM_CFG = 20,", CH)
check(m is not None, "Т11: блок 20 -- номер явно 20, під ENABLE_FAST_SCAN")
check(len(re.findall(r"= 20,", CH)) == 1, "Т11: номер 20 -- лише в одного блока")
UUH = func(UU, "void uiUtilityRenderHeader(bool isVFODualWatchScanning, bool isVFOSweepScanning, bool isSK1Pressed)") if "void uiUtilityRenderHeader(bool isVFODualWatchScanning, bool isVFOSweepScanning, bool isSK1Pressed)\n{" in UU else UU
check("if (uiVFOModeSweepRange(&rangeLo, &rangeHi))" in UUH, "Т11: шапка «Від–До» -- межі")
sps = rd(os.path.join(INC, "user_interface", "languages", "spectrum_ua.h"), "cp1251")
check("Від" in sps and "Слух. макс." in sps, "Т11: spectrum_ua.h читається як cp1251")
for ln in VFO[VFO.index("#include \"user_interface/languages/spectrum_ua.h\""):VFO.index("#include \"user_interface/languages/spectrum_ua.h\"") + 900].splitlines():
    mm = re.match(r'#define SPS_(MODE|FROM|TO|TAIL|MAX)\s+"([^"]*)"', ln)
    if mm:
        label = mm.group(2)
        worst = {"MODE": "From-To", "FROM": "480.000", "TO": "480.000", "TAIL": "0.8s", "MAX": "60s"}[mm.group(1)]
        check(len(label) + 1 + len(worst) <= 16, "Т10: англійський рядок «%s:%s» <= 16" % (label, worst))

# ---------------------------------------------------------------- Т12: стокова гілка без ENABLE_FAST_SCAN не змінена
r = subprocess.run(["git", "-C", FW, "cat-file", "-e", BASE + "^{commit}"], capture_output=True)
if r.returncode != 0:
    print("test_r125spectrum: ПРОПУСК Т12: база недоступна (CI/клон без історії)")
else:
    old = subprocess.run(["git", "-C", FW, "show", BASE + ":MDUV380_firmware/application/source/user_interface/uiVFOMode.c"], capture_output=True).stdout.decode("utf-8")
    a = old.index("\t\t\t\t\t\t// Reorg min/max")
    b = old.index("if ((trxGetBandFromFrequency(fLower) != FREQUENCY_OUT_OF_BAND) && (trxGetBandFromFrequency(fUpper) != FREQUENCY_OUT_OF_BAND))", a)
    stock = old[a:b]
    i = VFO.find(stock)
    check(i > 0 and "#else\n" in VFO[i - 20:i], "Т12: стокова перевірка меж скану VFO -- без змін у гілці #else (типова збірка)")

print("test_r125spectrum: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
