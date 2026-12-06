#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r128tapos.py -- R128-TAPOS: «TA Tx = APRS/Обидва» бере координати з налаштувань APRS (запасне джерело -- «Локація»).

Хостова збірка зі СПРАВЖНІМИ текстами, вирізаними з прошивки:
  * dmr_ta_pos.c (dmrTaPosRefresh) -- цілком;
  * з HR-C6000.c: кеш s_taPosCached + hrc6000TaPositionValid, getCurrentTATxFlag, HRC6000SetTalkerAliasLocation (СТОКОВИЙ кодер LC 0x08 з fixed32),
    HRC6000SetTalkerAliasLocationMicro;
  * з settings.c / uiUtilities.c: settingsLocation*, latLonFixed32ToDouble / latLonDoubleToFixed32.
Заглушки: лише aprsModeOwnPositionAny (контракт: оверрайд/слот APRS -> «Локація» -> false) і дрібниця навколо (канал, режим).

Перевіряється:
  Т1  «Локація» порожня, позиція APRS задана -> TA APRS лишається ввімкненим, LC = кодування цих координат (еталон -- незалежний python-кодер ETSI:
      lon 25 біт, lat 24 біти, знак), зворотне декодування в межах 1 молодшого розряду (пів-півкулі, ±180/±90);
  Т2  зміна позиції APRS -> наступний refresh -> інші байти LC;
  Т3  позиції APRS нема, «Локація» задана -> LC БАЙТ-У-БАЙТ як стокова HRC6000SetTalkerAliasLocation (на 3000 випадкових координатах);
  Т4  обох нема -> TA APRS вимикається (getCurrentTATxFlag == TA_TX_OFF), навіть після того, як перед тим позиція була (кеш скидається);
  Т5  канал без «APRS» у TA -> refresh нічого не читає (aprsModeOwnPositionAny не викликається) і не чіпає кеш;
  Т6  DMO (ts1|ts2) і TA = «Обидва»: вимикання/ввімкнення за кешем, як для APRS;
  Т7  стан-машина (getCurrentTATxFlag) НЕ викликає aprsModeOwnPositionAny/кодплаг -- переривання читають лише кеш;
  Т8  без refresh (передача минула екран передачі): стокова поведінка -- «Локація» задана -> TA APRS є;
  статика: розгалуження за DMR_POS, loopSize «Обидва» за кешем, порядок у uiTxScreen.c (refresh до trxSetTX), HR-C6000.c не включає aprs_mode.h.
Мутанти на кожен пункт.
"""
import math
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
        return b.decode("cp1251")


def func(text, sig):
    """Текст функції від рядка sig до відповідної закриваючої дужки."""
    a = text.index(sig)
    i = text.index("{", a)
    d = 0
    for k in range(i, len(text)):
        if text[k] == "{":
            d += 1
        elif text[k] == "}":
            d -= 1
            if d == 0:
                return text[a:k + 1]
    raise ValueError(sig)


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
    a = HRC.index("#if defined(DMR_POS)\n/* R128-TAPOS: позиція для «TA Tx = APRS».")
    b = HRC.index("uint8_t getCurrentTATxFlag(void)")
    cache = HRC[a:b]
    flag = func(HRC, "uint8_t getCurrentTATxFlag(void)")
    stock = func(HRC, "void HRC6000SetTalkerAliasLocation(uint32_t Lat, uint32_t Lon)")
    micro = func(HRC, "void HRC6000SetTalkerAliasLocationMicro(bool valid, int32_t latU, int32_t lonU)")
    return cache, flag, stock, micro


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
#include "hardware/HR-C6000.h"
#include "functions/dmr_ta_pos.h"

/* ---- заглушки ---- */
static struct { uint8_t talkAliasLocation[7]; } hrc;
settingsStruct_t nonVolatileSettings;
static CodeplugChannel_t W_ch;
CodeplugChannel_t *currentChannelData = &W_ch;
static TRXDevice_t W_dev;
TRXDevice_t *currentRadioDevice = &W_dev;
static int W_ts;
int trxGetDMRTimeSlot(void) { return W_ts; }

static int  W_aprsHave, W_calls, W_inIsr;
static int32_t W_aprsLat, W_aprsLon;
static int  W_isrCalls;
/* контракт aprsModeOwnPositionAny: позиція APRS -> «Локація» (округлена до мікроградуса, як у справжній) -> false */
bool aprsModeOwnPositionAny(int32_t *latU, int32_t *lonU)
{
	W_calls++;
	if (W_inIsr) W_isrCalls++;
	if (W_aprsHave) { *latU = W_aprsLat; *lonU = W_aprsLon; return true; }
	if (settingsLocationIsValid())
	{
		double la = settingsLocationGetLatitude(), lo = settingsLocationGetLongitude();
		*latU = (int32_t)(la * 1000000.0 + ((la >= 0.0) ? 0.5 : -0.5));
		*lonU = (int32_t)(lo * 1000000.0 + ((lo >= 0.0) ? 0.5 : -0.5));
		return true;
	}
	return false;
}

/* ---- справжні тексти ---- */
@SETTINGS@
@CACHE@
@FLAG@
@STOCK@
@MICRO@
#include "dmr_ta_pos_real.c"

static void loc(int have, double la, double lo)
{
	if (have) { nonVolatileSettings.location.lat = latLonDoubleToFixed32(la); nonVolatileSettings.location.lon = latLonDoubleToFixed32(lo); }
	else { nonVolatileSettings.location.lat = SETTINGS_UNITIALISED_LOCATION_LAT; nonVolatileSettings.location.lon = 0; }
}
static void pr(const char *tag)
{
	W_inIsr = 1; int fl = (int)getCurrentTATxFlag(); W_inIsr = 0;
	printf("%s flag=%d calls=%d isr=%d lc=", tag, fl, W_calls, W_isrCalls);
	for (int i = 0; i < 7; i++) printf("%02X", hrc.talkAliasLocation[i]);
	printf("\n");
}
static void clr(void) { memset(hrc.talkAliasLocation, 0, 7); HRC6000SetTalkerAliasLocationMicro(false, 0, 0); W_calls = 0; W_isrCalls = 0; }

int main(int argc, char **argv)
{
	const char *s = (argc > 1) ? argv[1] : "";
	W_dev.trxDMRModeTx = DMR_MODE_AUTO;
	W_ch.flag1 = (TA_TX_APRS) | (TA_TX_APRS << 2);

	if (!strcmp(s, "LA"))   /* LA lat lon  -- позиція APRS, «Локація» порожня, refresh, друк */
	{
		loc(0, 0, 0); clr(); W_aprsHave = 1; W_aprsLat = atoi(argv[2]); W_aprsLon = atoi(argv[3]);
		dmrTaPosRefresh(); pr("R");
	}
	else if (!strcmp(s, "LOC"))   /* LOC lat lon  -- лише «Локація» (градуси), refresh; друк LC і стокового LC для тих самих координат */
	{
		double la = atof(argv[2]), lo = atof(argv[3]);
		loc(1, la, lo); clr(); W_aprsHave = 0; dmrTaPosRefresh(); pr("R");
		memset(hrc.talkAliasLocation, 0, 7);
		HRC6000SetTalkerAliasLocation(nonVolatileSettings.location.lat, nonVolatileSettings.location.lon); pr("S");
	}
	else if (!strcmp(s, "CHG"))
	{
		loc(0, 0, 0); clr(); W_aprsHave = 1; W_aprsLat = 50450100; W_aprsLon = 30523400; dmrTaPosRefresh(); pr("A");
		W_aprsLat = 49839700; W_aprsLon = 24029700; dmrTaPosRefresh(); pr("B");
	}
	else if (!strcmp(s, "NONE"))   /* була позиція -> зникла -> TA APRS вимикається */
	{
		loc(0, 0, 0); clr(); W_aprsHave = 1; W_aprsLat = 50450100; W_aprsLon = 30523400; dmrTaPosRefresh(); pr("A");
		W_aprsHave = 0; dmrTaPosRefresh(); pr("B");
		W_ch.flag1 = (TA_TX_BOTH) | (TA_TX_BOTH << 2); dmrTaPosRefresh(); pr("C");
	}
	else if (!strcmp(s, "NOAPRS"))   /* канал без APRS у TA */
	{
		loc(0, 0, 0); clr(); W_aprsHave = 1; W_aprsLat = 1000000; W_aprsLon = 2000000;
		W_ch.flag1 = (TA_TX_TEXT) | (TA_TX_OFF << 2); dmrTaPosRefresh(); pr("T");
		W_ch.flag1 = (TA_TX_OFF) | (TA_TX_TEXT << 2); dmrTaPosRefresh(); pr("U");
	}
	else if (!strcmp(s, "DMO"))
	{
		loc(0, 0, 0); clr(); W_dev.trxDMRModeTx = DMR_MODE_DMO; W_aprsHave = 1; W_aprsLat = 50450100; W_aprsLon = 30523400;
		W_ch.flag1 = (TA_TX_APRS) | (TA_TX_TEXT << 2); dmrTaPosRefresh(); pr("D");   /* ts1|ts2 = Обидва */
		W_aprsHave = 0; dmrTaPosRefresh(); pr("E");
		W_dev.trxDMRModeTx = DMR_MODE_AUTO; W_ts = 1; W_ch.flag1 = (TA_TX_TEXT) | (TA_TX_APRS << 2); W_aprsHave = 1; dmrTaPosRefresh(); pr("F");
	}
	else if (!strcmp(s, "NOREFRESH"))   /* передача минула екран передачі: кеш не оновлювався */
	{
		loc(1, 50.4501, 30.5234); clr(); pr("L"); loc(0, 0, 0); clr(); pr("N");
	}
	return 0;
}
'''


def build(tag, cache=None, flag=None, stock=None, micro=None, ta=None):
    c0, f0, s0, m0 = hrc_parts()
    st = settings_parts()
    src = HARNESS.replace("@SETTINGS@", "\n".join(st)).replace("@CACHE@", cache or c0).replace("@FLAG@", flag or f0)
    src = src.replace("@STOCK@", stock or s0).replace("@MICRO@", micro or m0)
    d = tempfile.mkdtemp(prefix="r128_")
    with open(os.path.join(d, "h.c"), "w", encoding="utf-8") as f:
        f.write(src)
    with open(os.path.join(d, "dmr_ta_pos_real.c"), "w", encoding="utf-8") as f:
        f.write(ta if ta is not None else TAP)
    exe = os.path.join(d, "h")
    r = subprocess.run(["gcc"] + FLAGS + ["-I", INC, "-I", os.path.join(INC, "crypto"), "-I", d] + FWI + [os.path.join(d, "h.c"), "-lm", "-o", exe],
                       capture_output=True, text=True)
    if r.returncode != 0:
        print("СКЛАДАННЯ (%s):" % tag, r.stderr[-2500:])
        return None
    return exe


def run(exe, *a):
    r = subprocess.run([exe] + [str(x) for x in a], capture_output=True, text=True, timeout=30)
    out = {}
    for l in r.stdout.splitlines():
        p = l.split()
        if not p:
            continue
        kv = dict(x.split("=") for x in p[1:])
        out[p[0]] = (int(kv["flag"]), int(kv["calls"]), int(kv["isr"]), kv["lc"])
    return out


def ref_enc(lat, lon):
    """Незалежний еталон: ETSI GPS Info (як у стоковому HRC6000SetTalkerAliasLocation): lon 25 біт, lat 24 біти, дві дробові точності double."""
    il = int(33554432 * lon / 360)
    ia = int(16777216 * lat / 180)
    b = [(il >> 24) & 1, (il >> 16) & 0xFF, (il >> 8) & 0xFF, il & 0xFF, (ia >> 16) & 0xFF, (ia >> 8) & 0xFF, ia & 0xFF]
    return "".join("%02X" % x for x in b)


def decode(lc):
    b = bytes.fromhex(lc)
    il = ((b[0] & 1) << 24) | (b[1] << 16) | (b[2] << 8) | b[3]
    if il & 0x1000000:
        il -= 0x2000000
    ia = (b[4] << 16) | (b[5] << 8) | b[6]
    if ia & 0x800000:
        ia -= 0x1000000
    return ia * 180.0 / 16777216, il * 360.0 / 33554432


TA_APRS, TA_OFF = 1, 0
COORDS = [(50450100, 30523400), (-33868800, 151209300), (-22906800, -43172900), (40712800, -74006000), (89999999, 179999999),
          (-89999999, -179999999), (0, 0), (1, -1), (-1, 1), (49839700, 24029700)]


def scenarios(exe, report=True):
    """Повертає список імен перевірок, що не пройшли (для мутантів); report -- чи заносити в загальний підсумок."""
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)

    # Т1
    for la, lo in COORDS:
        o = run(exe, "LA", la, lo)["R"]
        ok(o[0] == TA_APRS, "Т1: позиція APRS задана, «Локація» порожня -> TA APRS лишається (%d,%d)" % (la, lo))
        ok(o[3] == ref_enc(la / 1e6, lo / 1e6), "Т1: LC = кодування координат APRS (%d,%d): %s != %s" % (la, lo, o[3], ref_enc(la / 1e6, lo / 1e6)))
        dla, dlo = decode(o[3])
        ok(abs(dla - la / 1e6) < 1.2e-5 and abs(dlo - lo / 1e6) < 1.2e-5, "Т1: зворотне декодування в межах розряду (%d,%d): %.6f %.6f" % (la, lo, dla, dlo))
    # Т2
    o = run(exe, "CHG")
    ok(o["A"][3] != o["B"][3] and o["B"][3] == ref_enc(49.8397, 24.0297) and o["A"][3] == ref_enc(50.4501, 30.5234),
       "Т2: зміна позиції APRS -> наступний refresh несе нові координати (%s -> %s)" % (o["A"][3], o["B"][3]))
    # Т3 -- 3000 випадкових «Локацій»: побайтно як стокова
    rnd = random.Random(128)
    diff = 0
    for i in range(3000):
        la = rnd.uniform(-89.9, 89.9)
        lo = rnd.uniform(-179.9, 179.9)
        o = run(exe, "LOC", "%.9f" % la, "%.9f" % lo)
        if i < 3 or o["R"][3] != o["S"][3]:
            ok(o["R"][3] == o["S"][3] and o["R"][0] == TA_APRS, "Т3: лише «Локація» -> LC байт-у-байт як стоково (%.7f, %.7f): %s != %s" % (la, lo, o["R"][3], o["S"][3]))
            diff += (o["R"][3] != o["S"][3])
    ok(diff == 0, "Т3: 3000 випадкових координат «Локації» -- розбіжностей зі стоковим кодуванням: %d" % diff)
    # Т4
    o = run(exe, "NONE")
    ok(o["A"][0] == TA_APRS, "Т4: позиція була -> TA APRS є")
    ok(o["B"][0] == TA_OFF, "Т4: обох нема (кеш скинуто) -> TA APRS вимкнено")
    ok(o["C"][0] == 3, "Т4: «Обидва» без позиції -> прапорець 3 (текст лишається; loopSize 9 -- статично)")
    # Т5
    o = run(exe, "NOAPRS")
    ok(o["T"][1] == 0 and o["U"][1] == 0, "Т5: канал без APRS у TA -> aprsModeOwnPositionAny не викликається (%s, %s)" % (o["T"][1], o["U"][1]))
    # Т6
    o = run(exe, "DMO")
    ok(o["D"][0] == 3 and o["E"][0] == 3, "Т6: DMO -- прапорці ts1|ts2 (APRS|TEXT = «Обидва»)")
    ok(o["F"][0] == TA_APRS, "Т6: дуплекс, TS2 = APRS, позиція є -> TA APRS")
    # Т7
    allc = [run(exe, "LA", la, lo)["R"] for la, lo in COORDS[:3]]
    ok(all(c[2] == 0 for c in allc), "Т7: getCurrentTATxFlag (стан-машина/переривання) не кличе aprsModeOwnPositionAny")
    # Т8
    o = run(exe, "NOREFRESH")
    ok(o["L"][0] == TA_APRS and o["N"][0] == TA_OFF, "Т8: без refresh -- стокова поведінка (задана «Локація» -> є; нема -> вимкнено)")
    return bad


def mutate(text, a, z):
    assert text.count(a) == 1, a
    return text.replace(a, z)


def main():
    print("test_r128tapos:")
    cache, flag, stock, micro = hrc_parts()
    exe = build("справжній")
    check(exe is not None, "хостова збірка зі справжніми текстами прошивки")
    if exe is not None:
        scenarios(exe)

    # ---- статика ----
    check("#if defined(DMR_POS)" in cache and "s_taPosCached" in cache and "#define hrc6000TaPositionValid() settingsLocationIsValid()" in cache,
          "HR-C6000.c: кеш під DMR_POS, без DMR_POS -- стокова settingsLocationIsValid()")
    tr = func(HRC, "static void hrc6000TransmitTalkerAlias(void)")
    check("loopSize = (hrc6000TaPositionValid() == false) ? 9 : 11;" in tr, "HR-C6000.c: loopSize «Обидва» -- за кешем позиції")
    check("settingsLocationIsValid" not in tr and "settingsLocationIsValid" not in flag, "HR-C6000.c: стан-машина TA не звертається до settingsLocationIsValid напряму")
    check("aprs_mode.h" not in HRC and "aprsModeOwnPositionAny" not in HRC and "codeplugGetOpenGD77CustomData" not in flag + tr,
          "HR-C6000.c: ні aprs_mode.h, ні кодплага в ISR-шляху (переривання читають лише кеш)")
    a = TXS.index("dmrTaPosRefresh();")
    b = TXS.index("trxSetTX();", a)
    pre = TXS[:a]
    check(pre.rfind("#if defined(DMR_POS)", 0, a) > pre.rfind("#endif") and "#else" in TXS[a:b] and "HRC6000SetTalkerAliasLocation(nonVolatileSettings.location.lat" in TXS[a:b],
          "uiTxScreen.c: refresh до trxSetTX() (цифровий режим), під DMR_POS; без DMR_POS -- стокова гілка")
    check(TAP.count("#if defined(DMR_POS)") == 1 and TAP.rstrip().endswith("#endif /* DMR_POS */"), "dmr_ta_pos.c: увесь код лише під DMR_POS")
    # локалізація: нових мовних рядків нема (рішення R94: «TA Tx» не перекладати)
    check(not re.search(r"R128|TAPOS", rd(os.path.join(INC, "user_interface", "languages", "ukrainian.h"))),
          "підписи «TA Tx TS1/TS2» не чіпано (нових мовних полів нема)")

    # ---- мутанти ----
    if exe is not None:
        muts = [
            ("джерело -- лише «Локація»", dict(ta=mutate(TAP, "have = aprsModeOwnPositionAny(&latU, &lonU);", "have = aprsModeOwnPositionAny(&latU, &lonU) && settingsLocationIsValid();"))),
            ("кеш/LC не оновлюється при зміні позиції APRS", dict(ta=mutate(TAP, "	HRC6000SetTalkerAliasLocationMicro(have, latU, lonU);\n", ""))),
            ("стан-машина у ISR кличе aprsModeOwnPositionAny без кешу",
             dict(cache=mutate(cache, "return (s_taPosCached || settingsLocationIsValid());", "int32_t a, b; return aprsModeOwnPositionAny(&a, &b);"))),
            ("прапорець TA APRS -- лише за «Локацією» (стокове)",
             dict(cache=mutate(cache, "return (s_taPosCached || settingsLocationIsValid());", "return settingsLocationIsValid();"))),
            ("кеш не скидається, коли позиції нема", dict(micro=mutate(micro, "	s_taPosCached = valid;", "	if (valid) { s_taPosCached = true; }"))),
            ("refresh читає кодплаг для каналу без APRS у TA", dict(ta=mutate(TAP, "((currentChannelData->flag1 & TA_TX_FLAGS_APRS_MASK) == 0U)", "0"))),
            ("мікроградуси як градуси (хибний масштаб)", dict(micro=mutate(micro, "((double)lonU) / 1000000.0", "((double)lonU) / 100000.0"))),
            ("без перевірки знаку/півкулі в стоковому порядку байтів", dict(micro=mutate(micro, "hrc.talkAliasLocation[0] = (intLong >> 24) & 0x01;", "hrc.talkAliasLocation[0] = 0;"))),
        ]
        for name, kw in muts:
            e = build(name, **kw)
            if e is None:
                check(False, "мутант «%s» не зібрався" % name)
                continue
            try:
                caught = bool(scenarios(e, report=False))
            except Exception as ex:   # noqa: BLE001
                caught = True
            check(caught, "мутант «%s» ловиться" % name)

    # мутанти статики
    m_tr = tr.replace("loopSize = (hrc6000TaPositionValid() == false) ? 9 : 11;", "loopSize = (settingsLocationIsValid() == false) ? 9 : 11;")
    check("loopSize = (hrc6000TaPositionValid() == false) ? 9 : 11;" not in m_tr, "мутант «loopSize «Обидва» за стоковою Локацією» ловиться статикою")

    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    if FAILS:
        print("ПРОВАЛ")
        sys.exit(1)
    print("OK")


if __name__ == "__main__":
    main()
