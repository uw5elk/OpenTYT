#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r138taonly.py -- R138-TAONLY: DMR-позиція лише в TA голосового виклику, з обмеженням «Не частіше / нова позиція».

Хостова збірка зі СПРАВЖНІМИ текстами прошивки: functions/dmr_ta_pos.c цілком; з HR-C6000.c -- блок прапорців позиції, getCurrentTATxFlag,
hrc6000TransmitTalkerAlias, стоковий кодер LC і HRC6000SetTalkerAliasLocationMicro/TaPosArm/TaPosTakeOnAir, фіксація дозволу з
DMR_STATE_TX_START_5 і прапорець «вийшло в ефір» з DMR_STATE_TX_2. Модель передачі: 6 слотів по 30 мс до голосу, далі кадр на 60 мс,
суперкадр = 6 кадрів; після відпускання PTT суперкадр дограється до кінця (як DMR_STATE_TX_1 -> TX_END_1). Час НЕ виміряний на залізі.

  Т1-Т3  кодування LC (колишній R128-TAPOS): позиція APRS = незалежний еталон; лише «Локація» -- байт-у-байт як стоково;
  Т4     таймер: перший PTT несе позицію; раніше за інтервал DPRS -- ні; після -- так; старі значення 5/10/15/30/60 з блоку 21 (R140: див. test_r140uifix);
  Т5     нова позиція -> одразу; зміна каналу / TG без нової позиції таймер не скидає;
  Т6     короткий PTT (суперкадр із GPS не вийшов) і обірваний суперкадр таймер не «з'їдають»;
  Т7     «APRS» без часу -> TA вимкнено; «Обидва» -> лише текст (GPS-блока нема, loopSize 9);
  Т8     AES-канал -- без позиції (і в «Обидва»); немає позиції -- без позиції; канал без APRS у TA -- кодплаг не читається;
  Т9     голос без екрана передачі (RCTL-монітор) і невдале пробудження -- без позиції; передача даних дозвіл не витрачає;
  Т10    блок 21: типовий, чужа версія, поза межами; запис міняє лише байт [3] (R140: хвилини);
  статика: службу маяка прибрано (файли, виклики, меню, мовні поля), refresh до trxSetTX() і після стрибка роумінгу.
Мутанти на кожен пункт.
"""
import os
import random
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
APP = os.path.join(FW, "application")
SRC = os.path.join(APP, "source")
INC = os.path.join(APP, "include")
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p):
    with open(p, "rb") as f:
        b = f.read()
    try:
        return b.decode("utf-8")
    except UnicodeDecodeError:
        return b.decode("cp1251", "replace")


def func(text, sig):
    """Текст функції від рядка sig до відповідної закриваючої дужки."""
    a = text.index(sig)
    i = text.index("{", a)
    d = 0
    for k in range(i, len(text)):
        d += (text[k] == "{") - (text[k] == "}")
        if d == 0:
            return text[a:k + 1]
    raise ValueError(sig)


def block(text, start):
    """Від рядка start (усередині #if defined(DMR_POS)) до відповідного #endif -- без зовнішніх директив."""
    a = text.index(start)
    d = 0
    out = []
    for ln in text[a:].splitlines(True):
        s = ln.strip()
        if s.startswith("#if"):
            d += 1
        elif s.startswith("#endif"):
            d -= 1
            if d < 0:
                return "".join(out)
        out.append(ln)
    raise ValueError(start)


HRC = rd(os.path.join(SRC, "hardware", "HR-C6000.c"))
SET = rd(os.path.join(SRC, "functions", "settings.c"))
UIU = rd(os.path.join(SRC, "user_interface", "uiUtilities.c"))
TAP = rd(os.path.join(SRC, "functions", "dmr_ta_pos.c"))
TXS = rd(os.path.join(SRC, "user_interface", "uiTxScreen.c"))

FWI = ("-I{fw}/tools/hoststub -include {fw}/tools/hoststub/host_compat.h -I{fw} -I{fw}/Core/Inc -I{fw}/Drivers/CMSIS/Device/ST/STM32F4xx/Include "
       "-I{fw}/Drivers/CMSIS/Include -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc/Legacy "
       "-I{fw}/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc -I{fw}/Middlewares/ST/STM32_USB_Device_Library/Core/Inc "
       "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 -I{fw}/Middlewares/Third_Party/FreeRTOS/Source/include "
       "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F -I{fw}/USB_DEVICE/App -I{fw}/USB_DEVICE/Target "
       "-I{fw}/application/include").format(fw=FW).split()
FLAGS = ("-O1 -w -std=gnu11 -DENABLE_AES -DENABLE_DMR_DATA -DENABLE_DUAL_CHANNEL -DENABLE_APRS_RX -DENABLE_DMR_POS -DUSE_HAL_DRIVER -DSTM32F405xx "
         "-DPLATFORM_MDUV380 -DPLATFORM_VARIANT_UV380_PLUS_10W -DNDEBUG -DLANGUAGE_BUILD_UKRAINIAN").split()


def hrc_parts():
    """Справжні фрагменти HR-C6000.c, що стосуються позиції TA."""
    a = HRC.index("#if defined(DMR_POS)\n/* R128-TAPOS / R138-TAONLY: позиція для «TA Tx = APRS/Обидва».")
    b = HRC.index("uint8_t getCurrentTATxFlag(void)")
    return {
        "cache": HRC[a:b],
        "flag": func(HRC, "uint8_t getCurrentTATxFlag(void)"),
        "ta": func(HRC, "static void hrc6000TransmitTalkerAlias(void)"),
        "stock": func(HRC, "void HRC6000SetTalkerAliasLocation(uint32_t Lat, uint32_t Lon)"),
        "api": block(HRC, "/* R128-TAPOS: те саме кодування LC 0x08"),
        "latch": block(HRC, "			// R138-TAONLY: дозвіл на позицію -- на весь голосовий виклик."),
        "onair": block(HRC, "			// R138-TAONLY: embedded LC іде в burst-ах B..E"),
    }


def settings_parts():
    return (func(UIU, "double latLonFixed32ToDouble(uint32_t fixedVal)"), func(UIU, "uint32_t latLonDoubleToFixed32(double value)"),
            func(SET, "bool settingsLocationIsValid(void)"), func(SET, "double settingsLocationGetLatitude(void)"),
            func(SET, "double settingsLocationGetLongitude(void)"))


HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "hardware/radioHardwareInterface.h"
#include "functions/trx.h"
#include "functions/aprs_mode.h"
#include "functions/ticks.h"
#include "hardware/HR-C6000.h"
#include "functions/dmr_ta_pos.h"
#include "crypto/dmr_aes_hook.h"

/* ---- заглушки ---- */
#define SUPERFRAME_NUM_FRAMES 6
#define LC_DATA_LENGTH 12
static struct { uint8_t talkAliasLocation[7]; char talkAliasText[33]; uint32_t TAPhase; uint32_t txSequence; } hrc;
settingsStruct_t nonVolatileSettings;
static CodeplugChannel_t W_ch;
CodeplugChannel_t *currentChannelData = &W_ch;
static TRXDevice_t W_dev;
TRXDevice_t *currentRadioDevice = &W_dev;
volatile bool trxTransmissionEnabled;
volatile int settingsUsbMode;
static int W_ts;
int trxGetDMRTimeSlot(void) { return W_ts; }

static uint32_t W_now = 1000;
uint32_t ticksGetMillis(void) { return W_now; }

static int W_data, W_cfgSession, W_reads, W_calls;
#define W_key W_ch.encrypt
uint8_t codeplugChannelGetFlag(CodeplugChannel_t *c, ChannelFlag_t f) { (void)c; (void)f; return 0; }
int  dmrAesTxActive(void) { return (W_key >= 1) && (W_key < 16); }
int  dmrDataTxActive(void) { return W_data; }
bool aprsModeCfgSessionActive(void) { return W_cfgSession != 0; }
int  dmrAesEnsureCustomDataRegion(void) { return 1; }

static uint8_t W_blk[8];
static int     W_blkHave, W_writes;
bool codeplugGetOpenGD77CustomDataBounded(CodeplugCustomDataType_t t, uint8_t *b, int m)
{
	W_reads++;
	if ((t != CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG) || !W_blkHave) return false;
	memcpy(b, W_blk, (size_t)((m < 8) ? m : 8));
	return true;
}
bool codeplugSetOpenGD77CustomData(CodeplugCustomDataType_t t, uint8_t *b, int l)
{
	if (t != CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG || l != 8) return false;
	memcpy(W_blk, b, 8); W_blkHave = 1; W_writes++;
	return true;
}

static int     W_havePos;
static int32_t W_lat = 50450100, W_lon = 30523400;
/* контракт aprsModeOwnPositionAny: позиція APRS -> «Локація» -> false */
bool aprsModeOwnPositionAny(int32_t *latU, int32_t *lonU)
{
	W_calls++;
	if (W_havePos) { *latU = W_lat; *lonU = W_lon; return true; }
	if (settingsLocationIsValid())
	{
		double la = settingsLocationGetLatitude(), lo = settingsLocationGetLongitude();
		*latU = (int32_t)(la * 1000000.0 + ((la >= 0.0) ? 0.5 : -0.5));
		*lonU = (int32_t)(lo * 1000000.0 + ((lo >= 0.0) ? 0.5 : -0.5));
		return true;
	}
	return false;
}

/* ---- запис у «чип» ---- */
static int     W_gps, W_text;
static uint8_t W_gpsLc[7];
int SPI0WritePageRegByteArray(uint8_t page, uint8_t reg, const uint8_t *v, uint8_t len)
{
	(void)page; (void)reg;
	if ((len >= 9) && (v[0] == 8)) { W_gps++; memcpy(W_gpsLc, v + 2, 7); }
	else if (v[0] >= 4) { W_text++; }
	return 0;
}
static void hrc6000SendPcOrTgLCHeader(void) { }

/* ---- справжні тексти ---- */
@SETTINGS@
@CACHE@
@FLAG@
@TA@
@STOCK@
@API@
#include "dmr_ta_pos_real.c"

static void isrStartTx(void)
{
	hrc.TAPhase = 0;
@LATCH@
	hrc.txSequence = 0;
}
static void isrVoiceFrame(void)
{
	if ((hrc.txSequence == 0) && (getCurrentTATxFlag() != TA_TX_OFF))
	{
		hrc6000TransmitTalkerAlias();
	}
@ONAIR@
	hrc.txSequence = ((hrc.txSequence + 1) % SUPERFRAME_NUM_FRAMES);
}
static void mainTick(void) { W_now += 1; dmrTaPosTick(); }
static void ms(uint32_t d) { while (d--) mainTick(); }

/* Голосовий PTT тривалістю durMs (screen = 0 -- без екрана передачі, wake = 0 -- ретранслятор не прокинувся). */
static void ptt(uint32_t durMs, int screen, int wake, const char *tag)
{
	uint32_t t0 = W_now;
	W_gps = 0; W_text = 0; memset(W_gpsLc, 0, 7);
	trxTransmissionEnabled = false;
	if (screen) { dmrTaPosRefresh(); }
	trxTransmissionEnabled = true;
	if (wake)
	{
		ms(180);                                          /* TX_START_1..5 */
		isrStartTx();
		do
		{
			isrVoiceFrame();
			ms(60);
		} while (((W_now - t0) < durMs) || (hrc.txSequence != 0));
	}
	else { ms(durMs); }
	trxTransmissionEnabled = false;
	ms(500);
	printf("%s gps=%d text=%d lc=", tag, W_gps, W_text);
	for (int i = 0; i < 7; i++) printf("%02X", W_gpsLc[i]);
	printf("\n");
}
static void loc(int have, double la, double lo)
{
	if (have) { nonVolatileSettings.location.lat = latLonDoubleToFixed32(la); nonVolatileSettings.location.lon = latLonDoubleToFixed32(lo); }
	else { nonVolatileSettings.location.lat = SETTINGS_UNITIALISED_LOCATION_LAT; nonVolatileSettings.location.lon = 0; }
}
static void mode(int ta) { W_ch.flag1 = (uint8_t)(ta | (ta << 2)); }
#define MIN_MS 60000UL

int main(int argc, char **argv)
{
	const char *s = (argc > 1) ? argv[1] : "";
	W_dev.trxDMRModeTx = DMR_MODE_AUTO;
	strcpy(hrc.talkAliasText, "UW5ELK Bogdan");
	loc(0, 0, 0);
	mode(TA_TX_APRS);
	W_havePos = 1;

	if (!strcmp(s, "LA"))   /* LA lat lon -- позиція APRS */
	{
		W_lat = atoi(argv[2]); W_lon = atoi(argv[3]);
		ptt(2000, 1, 1, "R");
	}
	else if (!strcmp(s, "LOC"))   /* LOC lat lon ... -- лише «Локація»: LC з refresh і стоковий LC для тих самих координат */
	{
		W_havePos = 0;
		for (int i = 2; i + 1 < argc; i += 2)
		{
			uint8_t a[7], b[7];
			loc(1, atof(argv[i]), atof(argv[i + 1]));
			dmrTaPosRefresh(); memcpy(a, hrc.talkAliasLocation, 7);
			HRC6000SetTalkerAliasLocation(nonVolatileSettings.location.lat, nonVolatileSettings.location.lon); memcpy(b, hrc.talkAliasLocation, 7);
			printf("P%d same=%d armed=%d\n", i, memcmp(a, b, 7) == 0, (int)s_taPosArmed);
		}
	}
	else if (!strcmp(s, "TIMER"))   /* TIMER idx -- індекс «Не частіше» з блоку 21 (-1 -- блоку нема) */
	{
		int idx = atoi(argv[2]);
		if (idx >= 0) { uint8_t b[8] = { 1, 2, (uint8_t)idx, 0, 0xFF, 0xE7, 3, 0 }; memcpy(W_blk, b, 8); W_blkHave = 1; }
		uint32_t m = dmrPosGetIntervalMin();
		printf("MIN %u\n", (unsigned)m);
		ptt(2000, 1, 1, "first");
		ms(m * MIN_MS - 10000); ptt(2000, 1, 1, "early");
		ms(10000);              ptt(2000, 1, 1, "due");
		ptt(2000, 1, 1, "again");
		printf("WR %d\n", W_writes);
	}
	else if (!strcmp(s, "NEW"))
	{
		ptt(2000, 1, 1, "first");
		ms(5000); W_lat = 49839700; W_lon = 24029700; ptt(2000, 1, 1, "moved");
		ms(5000); ptt(2000, 1, 1, "same");
		W_ch.rxFreq = 14500000; W_ch.txFreq = 14500000; W_ts = 1; ms(5000); ptt(2000, 1, 1, "chan");
		W_lat += 100; ms(5000); ptt(2000, 1, 1, "small");
		W_lat -= 100; ms(5000); ptt(2000, 1, 1, "back");
	}
	else if (!strcmp(s, "SHORT"))
	{
		ptt(100, 1, 1, "s1");                /* відпущено ще до голосу: один суперкадр без GPS */
		ms(1000); ptt(3000, 1, 1, "l1");
		ms(1000); ptt(3000, 1, 1, "l2");
	}
	else if (!strcmp(s, "ABORT"))   /* передача обірвана посеред суперкадру з GPS -- не «передано» */
	{
		trxTransmissionEnabled = false; dmrTaPosRefresh(); trxTransmissionEnabled = true;
		ms(180); isrStartTx(); W_gps = 0;
		for (int i = 0; (i < 40) && !W_gps; i++) { isrVoiceFrame(); ms(60); }
		isrVoiceFrame(); printf("cut %d\n", W_gps);
		trxTransmissionEnabled = false; ms(1000); ptt(3000, 1, 1, "next");
	}
	else if (!strcmp(s, "BOTH"))
	{
		mode(TA_TX_BOTH);
		ptt(1500, 1, 1, "shortB");           /* GPS у «Обидва» -- лише в 10-му суперкадрі */
		ms(1000); ptt(6000, 1, 1, "longB");
		ms(1000); ptt(6000, 1, 1, "nogps");
		mode(TA_TX_APRS); ms(1000); ptt(3000, 1, 1, "aprs");
	}
	else if (!strcmp(s, "AES"))
	{
		W_key = 3; ptt(3000, 1, 1, "aprs"); mode(TA_TX_BOTH); ptt(6000, 1, 1, "both");
		W_key = 0; mode(TA_TX_APRS); ptt(3000, 1, 1, "clear");
		W_key = 3; ms(20 * MIN_MS); ptt(3000, 1, 1, "aes2");
	}
	else if (!strcmp(s, "NOPOS"))
	{
		W_havePos = 0; ptt(3000, 1, 1, "aprs"); mode(TA_TX_BOTH); ptt(6000, 1, 1, "both");
		mode(TA_TX_TEXT); W_havePos = 1; W_calls = 0; W_reads = 0; ptt(3000, 1, 1, "textch"); printf("CALLS %d %d\n", W_calls, W_reads);
		mode(TA_TX_OFF); ptt(3000, 1, 1, "offch"); printf("CALLS %d %d\n", W_calls, W_reads);
	}
	else if (!strcmp(s, "PATHS"))
	{
		ptt(3000, 0, 1, "noscreen");         /* голос без екрана передачі */
		ptt(8000, 1, 0, "nowake");           /* ретранслятор не відповів */
		ptt(3000, 0, 1, "after");            /* дозвіл не лишився чужій передачі */
		trxTransmissionEnabled = false; dmrTaPosRefresh(); trxTransmissionEnabled = true; W_data = 1; isrStartTx(); W_data = 0;
		printf("ARMED %d\n", (int)s_taPosArmed);
		W_gps = 0; ms(180); isrStartTx(); for (int i = 0; i < 24; i++) { isrVoiceFrame(); ms(60); }
		printf("voice gps=%d text=0 lc=00000000000000\n", W_gps);
	}
	else if (!strcmp(s, "FALLBACK"))   /* задана «Локація»: обмеження все одно діє */
	{
		W_havePos = 0; loc(1, 50.4501, 30.5234);
		ptt(3000, 1, 1, "first"); ms(5000); ptt(3000, 1, 1, "early");
		mode(TA_TX_BOTH); ms(5000); ptt(6000, 1, 1, "earlyB");
	}
	else if (!strcmp(s, "CFG"))
	{
		printf("D %u\n", dmrPosGetIntervalMin());
		dmrPosSetIntervalMin(15); dmrPosCfgSave(); printf("W0 %d\n", W_writes);
		dmrPosSetIntervalMin(30); W_cfgSession = 1; mainTick(); printf("W1 %d\n", W_writes);
		W_cfgSession = 0; mainTick(); printf("W2 %d %02X%02X%02X%02X%02X%02X%02X%02X\n", W_writes, W_blk[0], W_blk[1], W_blk[2], W_blk[3], W_blk[4], W_blk[5], W_blk[6], W_blk[7]);
		W_blk[1] = 0x55; W_blk[2] = 7; W_blk[4] = 0x11;
		dmrPosSetIntervalMin(10); dmrPosSetIntervalMin(0); dmrPosSetIntervalMin(200); dmrPosCfgSave();
		printf("W3 %d %02X%02X%02X%02X%02X%02X%02X%02X\n", W_writes, W_blk[0], W_blk[1], W_blk[2], W_blk[3], W_blk[4], W_blk[5], W_blk[6], W_blk[7]);
	}
	else if (!strcmp(s, "BAD"))   /* BAD version idx */
	{
		uint8_t b[8] = { (uint8_t)atoi(argv[2]), 2, (uint8_t)atoi(argv[3]), 0, 0, 0, 0, 0 };
		memcpy(W_blk, b, 8); W_blkHave = 1;
		printf("D %u\n", dmrPosGetIntervalMin());
	}
	return 0;
}
'''


def build(tag, ta_c=None, **over):
    p = hrc_parts()
    p.update(over)
    src = HARNESS.replace("@SETTINGS@", "\n".join(settings_parts()))
    for k, v in p.items():
        src = src.replace("@%s@" % k.upper(), v)
    d = tempfile.mkdtemp(prefix="r138_")
    with open(os.path.join(d, "h.c"), "w", encoding="utf-8") as f:
        f.write(src)
    with open(os.path.join(d, "dmr_ta_pos_real.c"), "w", encoding="utf-8") as f:
        f.write(ta_c if ta_c is not None else TAP)
    exe = os.path.join(d, "h")
    r = subprocess.run(["gcc"] + FLAGS + ["-I", INC, "-I", os.path.join(INC, "crypto"), "-I", d] + FWI + [os.path.join(d, "h.c"), "-lm", "-o", exe],
                       capture_output=True, text=True)
    if r.returncode != 0:
        print("СКЛАДАННЯ (%s):" % tag, r.stderr[-2500:])
        return None
    return exe


def run(exe, *a):
    """-> {мітка: {gps, text, lc}} для рядків PTT; інші рядки -- {мітка: [поля]}."""
    r = subprocess.run([exe] + [str(x) for x in a], capture_output=True, text=True, timeout=120)
    if r.returncode != 0:
        raise RuntimeError("гарнес впав: %d" % r.returncode)
    out = {}
    for ln in r.stdout.splitlines():
        p = ln.split()
        if not p:
            continue
        if len(p) > 1 and p[1].startswith("gps="):
            kv = dict(x.split("=") for x in p[1:])
            out[p[0]] = {"gps": int(kv["gps"]), "text": int(kv["text"]), "lc": kv["lc"]}
        else:
            out.setdefault(p[0], []).append(p[1:])
    return out


def ref_enc(lat, lon):
    """Незалежний еталон: ETSI GPS Info (як стоковий HRC6000SetTalkerAliasLocation): lon 25 біт, lat 24 біти."""
    il = int(33554432 * lon / 360)
    ia = int(16777216 * lat / 180)
    b = [(il >> 24) & 1, (il >> 16) & 0xFF, (il >> 8) & 0xFF, il & 0xFF, (ia >> 16) & 0xFF, (ia >> 8) & 0xFF, ia & 0xFF]
    return "".join("%02X" % x for x in b)


COORDS = [(50450100, 30523400), (-33868800, 151209300), (-22906800, -43172900), (40712800, -74006000), (89999999, 179999999),
          (-89999999, -179999999), (0, 0), (1, -1), (-1, 1), (49839700, 24029700)]


def scenarios(exe, report=True, full=True):
    """Список перевірок, що не пройшли (для мутантів); report -- заносити в загальний підсумок."""
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)

    for la, lo in (COORDS if full else COORDS[:2]):
        o = run(exe, "LA", la, lo)["R"]
        ok(o["gps"] > 0 and o["lc"] == ref_enc(la / 1e6, lo / 1e6), "Т1: позиція APRS -> GPS-блок з її координатами (%d,%d): %s" % (la, lo, o))
    rnd = random.Random(138)
    args = []
    for _ in range(1000 if full else 10):
        args += ["%.9f" % rnd.uniform(-89.9, 89.9), "%.9f" % rnd.uniform(-179.9, 179.9)]
    o = run(exe, "LOC", *args)
    ok(len(o) == len(args) // 2 and all(v[0] == ["same=1", "armed=1"] for v in o.values()),
       "Т3: лише «Локація» -> LC байт-у-байт як стоково, позиція дозволена (%d випадків)" % (len(args) // 2))

    for idx, mins in ((-1, 15), (0, 5), (1, 10), (2, 15), (3, 30), (4, 60)):
        o = run(exe, "TIMER", idx)
        ok(o["MIN"] == [[str(mins)]], "Т4: індекс %d -> %d хв (%s)" % (idx, mins, o["MIN"]))
        ok(o["first"]["gps"] > 0, "Т4: перший PTT після ввімкнення -- з позицією (%d хв)" % mins)
        ok(o["early"]["gps"] == 0, "Т4: раніше за %d хв -- без позиції" % mins)
        ok(o["due"]["gps"] > 0, "Т4: через %d хв -- з позицією" % mins)
        ok(o["again"]["gps"] == 0 and o["WR"] == [["0"]], "Т4: одразу після передачі -- знову без; блок 21 не пишеться")

    o = run(exe, "NEW")
    ok(o["first"]["gps"] > 0 and o["moved"]["gps"] > 0 and o["moved"]["lc"] == ref_enc(49.8397, 24.0297), "Т5: нова позиція -> одразу, нові координати (%s)" % o["moved"])
    ok(o["same"]["gps"] == 0, "Т5: та сама позиція -- без")
    ok(o["chan"]["gps"] == 0, "Т5: зміна каналу / слота без нової позиції таймер не скидає")
    ok(o["small"]["gps"] > 0 and o["back"]["gps"] > 0, "Т5: порівняння з останньою ПЕРЕДАНОЮ (зміна й повернення -- обидві передаються)")

    o = run(exe, "SHORT")
    ok(o["s1"]["gps"] == 0, "Т6: дуже короткий PTT -- GPS-блока в ефірі нема")
    ok(o["l1"]["gps"] > 0, "Т6: наступний довгий -- з позицією (короткий таймер не «з'їв»)")
    ok(o["l2"]["gps"] == 0, "Т6: після переданої -- без")

    o = run(exe, "ABORT")
    ok(o["cut"] == [["1"]] and o["next"]["gps"] > 0, "Т6: суперкадр із GPS обірвано до burst F -- не «передано», наступний PTT з позицією (%s)" % o)

    o = run(exe, "BOTH")
    ok(o["shortB"]["gps"] == 0 and o["shortB"]["text"] > 0, "Т7: «Обидва», PTT 1,5 с -- лише текст (%s)" % o["shortB"])
    ok(o["longB"]["gps"] > 0 and o["longB"]["text"] > 0, "Т7: «Обидва», 6 с -- текст і позиція (короткий таймер не «з'їв»)")
    ok(o["nogps"]["gps"] == 0 and o["nogps"]["text"] > 0, "Т7: «Обидва» не час -- лише текст")
    ok(o["aprs"]["gps"] == 0 and o["aprs"]["text"] == 0, "Т7: «APRS» не час -- TA нема взагалі")

    o = run(exe, "AES")
    ok(o["aprs"]["gps"] == 0 and o["aprs"]["text"] == 0, "Т8: AES-канал, «APRS» -- без позиції")
    ok(o["both"]["gps"] == 0 and o["both"]["text"] > 0, "Т8: AES-канал, «Обидва» -- лише текст")
    ok(o["clear"]["gps"] > 0, "Т8: далі відкритий канал -- з позицією (AES таймер не чіпав)")
    ok(o["aes2"]["gps"] == 0, "Т8: AES і після 20 хв -- без позиції")

    o = run(exe, "NOPOS")
    ok(o["aprs"]["gps"] == 0 and o["both"]["gps"] == 0 and o["both"]["text"] > 0, "Т8: позиції нема -- без позиції («Обидва» -- текст)")
    ok(o["textch"]["gps"] == 0 and o["offch"]["gps"] == 0 and o["CALLS"] == [["0", "0"], ["0", "0"]],
       "Т8: канал без APRS у TA -- позиція й кодплаг не читаються (%s)" % o["CALLS"])

    o = run(exe, "PATHS")
    ok(o["noscreen"]["gps"] == 0, "Т9: голос без екрана передачі -- без позиції")
    ok(o["nowake"]["gps"] == 0 and o["after"]["gps"] == 0, "Т9: пробудження не вдалось -- дозвіл не лишається чужій передачі")
    ok(o["ARMED"] == [["1"]] and o["voice"]["gps"] > 0, "Т9: передача даних дозвіл PTT не витрачає (%s)" % o["ARMED"])

    o = run(exe, "CFG")
    ok(o["D"] == [["15"]] and o["W0"] == [["0"]], "Т10: блоку нема -> 15 хв; типове значення не пишеться")
    ok(o["W1"] == [["0"]] and o["W2"] == [["1", "0102021EFFE70300"]], "Т10: під час «Налаштувань» запису нема; потім один, хвилини в байті [3] (%s)" % o["W2"])
    ok(o["W3"] == [["2", "0155070A11E70300"]], "Т10: у наявному блоці міняється лише байт [3]; 0 та 200 ігноруються (%s)" % o["W3"])
    ok(run(exe, "BAD", 2, 0)["D"] == [["15"]] and run(exe, "BAD", 1, 5)["D"] == [["15"]] and run(exe, "BAD", 1, 3)["D"] == [["30"]],
       "Т10: чужа версія / старий індекс поза межами -> 15 хв")
    return bad


def mutate(text, a, z):
    assert text.count(a) == 1, a
    return text.replace(a, z)


def statics():
    for f in ("source/functions/dmr_pos.c", "source/functions/dmr_pos_pdu.c", "include/functions/dmr_pos.h", "include/functions/dmr_pos_pdu.h"):
        check(not os.path.exists(os.path.join(APP, f)), "Ст1: %s прибрано" % f)
    gone = re.compile(r"\b(dmrPosTick|dmrPosPttReleased|dmrPosRxUdp|dmrPosTxAcked|dmrSmsSendUdp|dmrSmsPosBusy|dmrPosArs\w+|dmrPosLrrp\w+)\s*\(")
    hits = []
    for top in (SRC, INC):
        for dp, _, fs in os.walk(top):
            for f in fs:
                if f.endswith((".c", ".h")):
                    for m in gone.finditer(rd(os.path.join(dp, f))):
                        hits.append("%s: %s" % (f, m.group(1)))
    check(not hits, "Ст2: викликів служби маяка нема (%s)" % hits[:5])
    sms = rd(os.path.join(SRC, "functions", "dmr_sms.c"))
    udp = sms[sms.index("/* R138-TAONLY: службові датаграми MOTOTRBO"):] if "/* R138-TAONLY: службові датаграми MOTOTRBO" in sms else ""
    check("DMR_SMS_PORT_LRRP" in sms and "DMR_SMS_PORT_ARS" in sms, "Ст3: порти 4001/4005 у прийомі лишились")
    check(udp == "" or "dmrDataTxLoad" not in udp[:200], "Ст3: гілка 4001/4005 власних пакетів не шле")
    menu = rd(os.path.join(SRC, "user_interface", "menuAprsSettings.c"))
    check(set(re.findall(r"\bAS_D_\w+", menu)) == {"AS_D_INT"}, "Ст4: від DMR-позиції в меню лише рядок «DPRS» (%s)" % sorted(set(re.findall(r"\bAS_D_\w+", menu))))
    ua = open(os.path.join(INC, "user_interface", "languages", "aprsmode_ua.h"), "rb").read().decode("cp1251")
    v = dict(re.findall(r'#define (DPOS_\w+)\s+"([^"]*)"', ua))
    check(v == {"DPOS_L_INT": "DPRS"}, "Ст5: мовні поля DPOS (cp1251): %s" % v)
    check(len(v.get("DPOS_L_INT", "") + ":180 хв") <= 18, "Ст5: рядок «DPRS:180 хв» <= 18 стовпців")
    a = TXS.index("dmrTaPosRefresh();")
    b = TXS.index("trxSetTX();", a)
    pre = TXS[:a]
    check(pre.rfind("#if defined(DMR_POS)") > pre.rfind("#endif") and "#else" in TXS[a:b] and
          "HRC6000SetTalkerAliasLocation(nonVolatileSettings.location.lat" in TXS[a:b],
          "Ст6: uiTxScreen.c -- refresh до trxSetTX(), під DMR_POS; без DMR_POS -- стокова гілка")
    hop = TXS[TXS.index("wakeHopTry())"):]
    check("dmrTaPosRefresh();" in hop[:600], "Ст6: після стрибка роумінгу -- refresh для нового каналу")
    check(TAP.count("#if defined(DMR_POS)") == 1 and TAP.rstrip().endswith("#endif /* DMR_POS */"), "Ст7: dmr_ta_pos.c -- увесь код під DMR_POS")
    p = hrc_parts()
    check("#define hrc6000TaPositionValid() settingsLocationIsValid()" in p["cache"], "Ст8: без DMR_POS -- стокова settingsLocationIsValid()")
    check("aprs_mode.h" not in HRC and "codeplugGetOpenGD77CustomData" not in p["flag"] + p["ta"] + p["latch"] + p["onair"],
          "Ст9: у перериваннях HR-C6000 ні кодплага, ні aprs_mode")
    am = rd(os.path.join(SRC, "applicationMain.c"))
    check("dmrTaPosTick();" in am, "Ст10: головний цикл кличе dmrTaPosTick()")


def main():
    print("test_r138taonly:")
    statics()
    exe = build("справжній")
    check(exe is not None, "хостова збірка зі справжніми текстами прошивки")
    if exe is not None:
        scenarios(exe)
        p = hrc_parts()
        muts = [
            ("без таймера (позиція кожен PTT)", dict(ta_c=mutate(TAP, "if ((s_sentValid != 0U) &&", "if (0 &&"))),
            ("без «нової позиції»", dict(ta_c=mutate(TAP, "(memcmp(s_callLc, s_sentLc, sizeof(s_sentLc)) == 0) &&", ""))),
            ("«передано» вже на PTT (короткий з'їдає таймер)", dict(ta_c=mutate(TAP, "	HRC6000TaPosArm(true);\n",
                "	HRC6000TaPosArm(true);\n	s_sentMs = ticksGetMillis(); memcpy(s_sentLc, s_callLc, sizeof(s_sentLc)); s_sentValid = 1U;\n"))),
            ("«передано» одразу при записі LC у чип", dict(ta=mutate(p["ta"], "s_taGpsInFrame = true;", "s_taGpsOnAir = true;"))),
            ("AES-канал не відсіюється", dict(ta_c=mutate(TAP, "if ((k >= 1U) && (k < DMR_AES_MAX_KEYS))", "if (0)"),
                                             latch=mutate(p["latch"], " && !dmrAesTxActive()", ""))),
            ("запасна гілка «Локації» обходить обмеження", dict(cache=mutate(p["cache"], "return s_taPosCall;", "return (s_taPosCall || settingsLocationIsValid());"),
                                                               api=p["api"])),
            ("дозвіл не скидається після невдалого PTT", dict(ta_c=mutate(TAP, "	if (trxTransmissionEnabled == false)\n	{\n		HRC6000TaPosArm(false);\n	}\n", ""),
                                                             latch=mutate(p["latch"], "				s_taPosArmed = false;\n", ""))),
            ("передача даних витрачає дозвіл", dict(latch=mutate(p["latch"], "if (dmrDataTxActive() || (settingsUsbMode == USB_MODE_HOTSPOT))", "if (0)"))),
            ("refresh читає позицію для каналу без APRS", dict(ta_c=mutate(TAP, "((currentChannelData->flag1 & TA_TX_FLAGS_APRS_MASK) == 0U)", "0"))),
            ("мікроградуси як градуси", dict(api=mutate(p["api"], "((double)lonU) / 1000000.0", "((double)lonU) / 100000.0"))),
            ("запис блока затирає решту байтів", dict(ta_c=mutate(TAP, "if (!ok || (raw[0] != DMR_POS_CFG_VERSION))", "if (1)"))),
        ]
        # мутант «запасна гілка» потребує заданої «Локації» -- окремим сценарієм нижче
        for name, kw in muts:
            e = build(name, **kw)
            if e is None:
                check(False, "мутант «%s» не зібрався" % name)
                continue
            try:
                if name.startswith("запасна гілка"):
                    caught = run(e, "FALLBACK").get("early", {}).get("gps", 0) > 0
                else:
                    caught = bool(scenarios(e, report=False, full=False))
            except (RuntimeError, KeyError, ValueError):
                caught = True
            check(caught, "мутант «%s» ловиться" % name)
        o = run(exe, "FALLBACK")
        check(o["first"]["gps"] > 0 and o["early"]["gps"] == 0 and o["earlyB"]["gps"] == 0 and o["earlyB"]["text"] > 0,
              "Т4: задана «Локація» обмеження не обходить -- ні «APRS», ні «Обидва» (%s)" % o)

    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    if FAILS:
        print("ПРОВАЛ")
        sys.exit(1)
    print("OK")


if __name__ == "__main__":
    main()
