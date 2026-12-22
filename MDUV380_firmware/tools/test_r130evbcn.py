#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r130evbcn.py -- R130-EVBCN: TG у рядку QSY FM APRS; ручна зміна TG скидає інтервал біконів (DMR-маяк прибрано в R138-TAONLY).

Справжній код, мутанти:
 tg_watch.h: стабільна 2 с -- одна подія; < 2 с -- нічого; під час передачі -- нічого (окремий C-тест).
 QSY FM APRS (СПРАВЖНІЙ aprs.c через #include, кадр розкодовується назад із NRZI/бітстаффінгу):
  Q1  аналог -- байт-у-байт як до R130 (порівняння з aprs.c бази та з цим самим aprs.c без DMR_POS): тони CTCSS/DCS/інверсний DCS, зсув +/-,
      понад 9,9 МГц, вузька смуга, коментар 0/3/24 символи, курс/швидкість, стиснений формат
  Q2  DMR, груповий: TG 2551, 9, 9999999, 16777215; без коментаря -- без кінцевого пробілу
  Q3  DMR, приватний виклик / TG 0 -- як до R130
  Q4  довжина <= 43 (з курсом/швидкістю у нестисненому -- 36), обрізається коментар, а не QSY+TG
  Q5  зміна TG у тіку FM APRS: стабільна 2 с -- скидається ЛИШЕ nextBeaconTimer (затухання, таймер перевірки, конфіг -- ні); < 2 с і під час TX -- нічого
 «Режим APRS» (вирізана СПРАВЖНЯ qsyForChannel() з aprs_mode.c + справжні aprsModeQsyFormat/aprsModeCommentWithQsy):
  Р1  TG, зафіксований при вході, у QSY; аналог -- без TG; разом з коментарем <= 43 байти, QSY+TG цілі
Мутанти: TG в аналоговому QSY; TG при приватному виклику; обрізається QSY замість коментаря; подія без 2-с стабільності; на TG -- весь
aprsBeaconingResetTimers().
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
ROOT = os.path.normpath(os.path.join(FW, ".."))
SRC = os.path.join(FW, "application", "source")
INC = os.path.join(FW, "application", "include")
HAVE_GCC = shutil.which("gcc") is not None
FAILS = []
N = [0]
BASE_COMMIT = "aacf021"   # R127-FIX3 + OPT1: aprs.c до R130


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p):
    with open(p, encoding="utf-8") as f:
        return f.read()


# ------------------------------------------------------------------------------------------------------------------------------------
# tg_watch.h
# ------------------------------------------------------------------------------------------------------------------------------------

TGW_C = r'''
#include <stdio.h>
#include "functions/tg_watch.h"
int main(void)
{
	tgWatch_t w; uint32_t t = 1000, n = 0;
	tgWatchRebase(&w, 2551);
	for (int i = 0; i < 50; i++) { t += 100; n += tgWatchStep(&w, 2551, 0, t); } printf("same %u\n", n);
	n = 0; for (int i = 0; i < 15; i++) { t += 100; n += tgWatchStep(&w, 9, 0, t); } for (int i = 0; i < 50; i++) { t += 100; n += tgWatchStep(&w, 2551, 0, t); } printf("flap %u\n", n);
	n = 0; { uint32_t t0 = t, te = 0; for (int i = 0; i < 50; i++) { t += 100; if (tgWatchStep(&w, 9, 0, t)) { n++; te = t - t0; } } printf("stable %u %u\n", n, te); }
	n = 0; for (int i = 0; i < 50; i++) { t += 100; n += tgWatchStep(&w, 91, 1, t); } for (int i = 0; i < 5; i++) { t += 100; n += tgWatchStep(&w, 9, 1, t); } printf("hold %u\n", n);
	n = 0; { uint32_t t0 = t, te = 0; for (int i = 0; i < 50; i++) { t += 100; if (tgWatchStep(&w, 91, (i < 10) ? 1 : 0, t)) { n++; te = t - t0; } } printf("after_hold %u %u\n", n, te); }
	n = 0; { uint32_t te = 0; t = 0xFFFFFF00U; for (int i = 0; i < 50; i++) { t += 100; if (tgWatchStep(&w, 7, 0, t)) { n++; te = i; } } printf("wrap %u %u\n", n, te); }
	return 0;
}
'''


def tgw_test(inc_dirs):
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "t.c")
        with open(c, "w") as f:
            f.write(TGW_C)
        exe = os.path.join(t, "x")
        cmd = ["gcc", "-std=gnu11", "-Wall", "-Werror"] + sum([["-I", d] for d in inc_dirs], []) + [c, "-o", exe]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stderr[-1500:])
            return None
        out = subprocess.run([exe], capture_output=True, text=True).stdout
    return {l.split()[0]: l.split()[1:] for l in out.splitlines() if l.strip()}


def tgw_checks(res, report=True):
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)
    if res is None:
        ok(False, "tg_watch: тест не зібрався")
        return bad
    ok(res.get("same") == ["0"], "tg_watch: TG не змінювався -- подій нема")
    ok(res.get("flap") == ["0"], "tg_watch: змінився на 1,5 с і повернувся -- нічого")
    ok(res.get("stable", [""])[0] == "1" and 2000 <= int(res["stable"][1]) <= 2200, "tg_watch: стабільна зміна -> одна подія через 2 с (%s)" % res.get("stable"))
    ok(res.get("hold") == ["0"], "tg_watch: під час передачі -- нічого")
    ok(res.get("after_hold", [""])[0] == "1" and 3000 <= int(res["after_hold"][1]) <= 3200, "tg_watch: після передачі відлік 2 с -- заново (%s)" % res.get("after_hold"))
    ok(res.get("wrap", [""])[0] == "1", "tg_watch: перехід лічильника мс через 0 (%s)" % res.get("wrap"))
    return bad


# ------------------------------------------------------------------------------------------------------------------------------------
# 3. aprs.c: QSY + TG у кадрі, зміна TG у тіку FM APRS
# ------------------------------------------------------------------------------------------------------------------------------------

APRS_H = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include APRS_C

static uint32_t s_now = 100000;
uint32_t ticksGetMillis(void) { return s_now; }
void ticksTimerReset(ticksTimer_t *t) { t->start = 0U; t->timeout = 0U; }
void ticksTimerStart(ticksTimer_t *t, uint32_t to) { t->start = s_now; t->timeout = to; }
bool ticksTimerHasExpired(ticksTimer_t *t) { return ((s_now - t->start) >= t->timeout); }
CodeplugCSSTypes_t codeplugGetCSSType(uint16_t tone)   /* як codeplug.c */
{
	if ((tone == CODEPLUG_CSS_TONE_NONE) || (tone == 0x0)) return CSS_TYPE_NONE;
	if ((tone & CSS_TYPE_DCS_MASK) == 0) return CSS_TYPE_CTCSS;
	if (tone & CSS_TYPE_DCS_INVERTED) return (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED);
	return CSS_TYPE_DCS;
}
int menuSystemGetCurrentMenuNumber(void) { return UI_CPS; }
uiDataGlobal_t uiDataGlobal;
volatile bool trxTransmissionEnabled = false;
volatile bool trxIsTransmitting = false;
uint32_t trxTalkGroupOrPcId = 2551;
static CodeplugChannel_t s_ch;
CodeplugChannel_t *currentChannelData = &s_ch;

/* Кадр назад: NRZI (1 -- без зміни рівня) + вилучення вставлених бітів після п'яти одиниць. */
static size_t decode(const AX25Encoder_t *e, char *out, size_t cap)
{
	int prev = 0, ones = 0, nb = 0; unsigned cur = 0; size_t n = 0;
	for (unsigned i = 0; i < e->packetBufferBitPosition; i++)
	{
		int b = (e->packetBuffer[i / 8U] >> (i % 8U)) & 1;
		int d = (b == prev) ? 1 : 0;
		prev = b;
		if (ones == 5) { ones = 0; continue; }   /* вставлений біт */
		ones = d ? (ones + 1) : 0;
		cur |= ((unsigned)d << nb);
		if (++nb == 8) { if (n + 1 < cap) { out[n++] = (char)cur; } cur = 0; nb = 0; }
	}
	out[n] = 0;
	return n;
}

static void qsy(const char *name, int chMode, uint32_t rx, uint32_t tx, uint16_t tone, int wide, uint32_t tgRaw, const char *comment, const char *cs, int compressed)
{
	static AX25Encoder_t enc;
	static CodeplugAPRSConfig_t cfg;
	aprsChannelSettingsInUse_t chs;
	char buf[300];
	size_t pre;

	memset(&enc, 0, sizeof(enc));
	memset(&cfg, 0x55, sizeof(cfg));                         /* за comment[24] -- ненульові байти, як у кодплазі */
	cfg.flags = CODEPLUG_APRS_CONFIG_FLAG_TRANSMIT_QSY_INFO;
	cfg.txFrequency = 14480000U;
	cfg.iconTable = 0; cfg.iconIndex = '[' - '!';
	memset(cfg.comment, 0, sizeof(cfg.comment));
	memcpy(cfg.comment, comment, strnlen(comment, sizeof(cfg.comment)));
	aprsConfig = &cfg;
	s_modeComment = NULL;
	if (compressed) aprsBcnData.settings.state |= APRS_BEACONING_STATE_COMPRESSED_FORMAT;
	else aprsBcnData.settings.state &= ~APRS_BEACONING_STATE_COMPRESSED_FORMAT;
	memset(&chs, 0, sizeof(chs));
	chs.chMode = (uint8_t)chMode; chs.rxFreq = rx; chs.txFreq = tx; chs.rxTone = tone; chs.wideBW = wide ? true : false;
	trxTalkGroupOrPcId = tgRaw;
#if defined(R130_HAS_QSYTG)
	chs.qsyTg = aprsQsyTg(chs.chMode);
#endif
	enqueuePayload(&enc, compressed ? "ABCD" : "5030.00N", compressed ? "EFGH" : "03015.00E", cs, &chs, false);
	decode(&enc, buf, sizeof(buf));
	pre = compressed ? 14U : (20U + (cs ? strlen(cs) : 0U));
	printf("Q %s|%s\n", name, (strlen(buf) >= pre) ? (buf + pre) : "?");
}

#define AN RADIO_MODE_ANALOG
#define DG RADIO_MODE_DIGITAL
#define PC(x) (((uint32_t)PC_CALL_FLAG << 24) | (x))
static const char C24[] = "ABCDEFGHIJKLMNOPQRSTUVWX";

static void tgev(void)
{
	int resets = 0;
	aprsBcnData.settings.mode = APRS_BEACONING_MODE_PTT;
	aprsBcnData.settings.state |= (APRS_BEACONING_STATE_ENABLED | APRS_BEACONING_STATE_HAS_APRS_CONFIG);
	aprsBcnData.decayMult = 4;
	aprsTxProgress = APRS_TX_IDLE;
	s_ch.aprsConfigIndex = 0;
	trxTalkGroupOrPcId = 2551;
#if defined(R130_HAS_QSYTG)
	tgWatchRebase(&s_aprsTgw, trxTalkGroupOrPcId);
#endif
	ticksTimerStart(&aprsBcnData.nextBeaconTimer, 600000U);
	aprsBcnData.checkTimer.start = 777U; aprsBcnData.checkTimer.timeout = 1234U;
#define STEP(ms, tag) for (uint32_t k_ = 0; k_ < (ms); k_ += 100) { uiEvent_t ev_; memset(&ev_, 0, sizeof(ev_)); s_now += 100; aprsBeaconingTick(&ev_); \
		if ((aprsBcnData.nextBeaconTimer.start == 0U) && (aprsBcnData.nextBeaconTimer.timeout == 0U)) { resets++; printf("RESET %s t=%u\n", tag, (unsigned)s_now); ticksTimerStart(&aprsBcnData.nextBeaconTimer, 600000U); } }
	printf("MARK a t=%u\n", (unsigned)s_now); STEP(5000, "same");
	printf("MARK flap t=%u\n", (unsigned)s_now); trxTalkGroupOrPcId = 9; STEP(1500, "flap"); trxTalkGroupOrPcId = 2551; STEP(5000, "flap");
	printf("MARK tx t=%u\n", (unsigned)s_now); trxTransmissionEnabled = true; trxTalkGroupOrPcId = 91; STEP(5000, "tx"); trxTalkGroupOrPcId = 2551; STEP(500, "tx"); trxTransmissionEnabled = false; STEP(5000, "tx");
	printf("MARK scan t=%u\n", (unsigned)s_now); uiDataGlobal.Scan.active = true; trxTalkGroupOrPcId = 92; STEP(5000, "scan"); trxTalkGroupOrPcId = 2551; STEP(500, "scan"); uiDataGlobal.Scan.active = false; STEP(5000, "scan");
	printf("MARK tg t=%u\n", (unsigned)s_now); trxTalkGroupOrPcId = 9; STEP(5000, "tg");
	printf("MARK pc t=%u\n", (unsigned)s_now); trxTalkGroupOrPcId = PC(2550313); STEP(5000, "pc");
	printf("DONE resets=%d decay=%u check=%u/%u cfg=%d\n", resets, (unsigned)aprsBcnData.decayMult, (unsigned)aprsBcnData.checkTimer.start,
	       (unsigned)aprsBcnData.checkTimer.timeout, aprsBeaconingStateEnabled(APRS_BEACONING_STATE_HAS_APRS_CONFIG) ? 1 : 0);
}

int main(int argc, char **argv)
{
	const char *s = (argc > 1) ? argv[1] : "";
	setvbuf(stdout, NULL, _IONBF, 0);
	if (!strcmp(s, "QSY"))
	{
		/* аналог */
		qsy("a_none", AN, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, 2551, "TYT", NULL, 0);
		qsy("a_ctcss", AN, 14550000, 14490000, 885, 0, 2551, C24, NULL, 0);
		qsy("a_dcs", AN, 43007500, 43767500, 0x8023, 1, 2551, "", NULL, 0);
		qsy("a_dcsinv", AN, 43007500, 43007500, 0xC123, 1, 2551, "x", NULL, 0);
		qsy("a_bigoff", AN, 43880000, 42000000, 1000, 1, 2551, "ab", NULL, 0);
		qsy("a_cs", AN, 14550000, 14550000, 885, 1, 2551, C24, "123/045", 0);
		qsy("a_cmp", AN, 14550000, 14550000, 885, 1, 2551, C24, "!!", 1);
		/* DMR, приватний / TG 0 -- як до R130 */
		qsy("d_pc", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, PC(2550313), "TYT", NULL, 0);
		qsy("d_pc24", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, PC(2550313), C24, NULL, 0);
		qsy("d_tg0", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, 0, "TYT", NULL, 0);
		/* DMR, груповий */
		qsy("d_2551", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, 2551, "TYT", NULL, 0);
		qsy("d_9", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, 9, "TYT", NULL, 0);
		qsy("d_7d", DG, 43880000, 43120000, CODEPLUG_CSS_TONE_NONE, 0, 9999999, "TYT", NULL, 0);
		qsy("d_max", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, 16777215, "TYT", NULL, 0);
		qsy("d_nocom", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, 2551, "", NULL, 0);
		qsy("d_c24", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, 2551, C24, NULL, 0);
		qsy("d_c24cs", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, 9999999, C24, "123/045", 0);
		qsy("d_c24cmp", DG, 43880000, 43880000, CODEPLUG_CSS_TONE_NONE, 1, 2551, C24, "!!", 1);
	}
	else if (!strcmp(s, "TGEV"))
	{
		tgev();
	}
	return 0;
}
'''

APRS_FLAGS = ("-std=gnu11 -O1 -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MDUV380 -DPLATFORM_VARIANT_UV380_PLUS_10W -DNDEBUG -DLANGUAGE_BUILD_UKRAINIAN "
              "-DENABLE_APRS_RX -DAPRS_MODE_NO_TRACE -Wl,--unresolved-symbols=ignore-all -fsanitize=address,undefined -fno-sanitize-recover=undefined "
              "-Wno-unused-parameter -Wno-sign-compare -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable").split()
POS_FLAGS = ["-DENABLE_DMR_POS", "-DENABLE_DMR_DATA", "-DENABLE_AES"]


def fwi():
    return ("-I{fw}/tools/hoststub -include {fw}/tools/hoststub/host_compat.h -I{fw} -I{fw}/Core/Inc -I{fw}/Drivers/CMSIS/Device/ST/STM32F4xx/Include "
            "-I{fw}/Drivers/CMSIS/Include -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc/Legacy "
            "-I{fw}/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc -I{fw}/Middlewares/ST/STM32_USB_Device_Library/Core/Inc "
            "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 -I{fw}/Middlewares/Third_Party/FreeRTOS/Source/include "
            "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F -I{fw}/USB_DEVICE/App -I{fw}/USB_DEVICE/Target "
            "-I{fw}/application/include").format(fw=FW).split()


class AprsBuild:
    """aprs.c (текст) + гарнес; pos -- з DMR_POS; new -- є поле qsyTg (R130); extra_inc -- каталог із підмінними заголовками (мутант tg_watch.h)."""

    def __init__(self, aprs_c, pos=True, new=True, extra_inc=None, tag=""):
        self.ok = False
        self.t = tempfile.mkdtemp(prefix="r130a_")
        src = os.path.join(self.t, "aprs.c")
        with open(src, "w", encoding="utf-8") as f:
            f.write(aprs_c)
        h = os.path.join(self.t, "h.c")
        with open(h, "w", encoding="utf-8") as f:
            f.write(APRS_H)
        self.exe = os.path.join(self.t, "h")
        cmd = ["gcc"] + APRS_FLAGS + (POS_FLAGS if pos else []) + (["-DR130_HAS_QSYTG"] if (pos and new) else []) + ['-DAPRS_C="%s"' % src]
        cmd += (["-I", extra_inc] if extra_inc else []) + fwi()
        cmd += [h] + [os.path.join(SRC, "functions", x) for x in ("aprs_mode_cfg.c", "aprs_rx_parse.c", "dmr_sms_text.c")] + ["-o", self.exe, "-lm"]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print("ЗБІРКА ГАРНЕСА aprs.c ВПАЛА %s:\n%s" % (tag, r.stderr[-3000:]))
            return
        self.ok = True

    def run(self, sc):
        r = subprocess.run([self.exe, sc], capture_output=True, text=True, timeout=120)
        if r.returncode != 0:
            print("aprs.c сценарій %s впав: %s" % (sc, r.stderr[-1500:]))
            return None
        return r.stdout

    def close(self):
        shutil.rmtree(self.t, ignore_errors=True)


def qsy_map(out):
    m = {}
    for l in (out or "").splitlines():
        if l.startswith("Q "):
            k, v = l[2:].split("|", 1)
            m[k] = v
    return m


ANALOG = ("a_none", "a_ctcss", "a_dcs", "a_dcsinv", "a_bigoff", "a_cs", "a_cmp")
SAME_AS_BEFORE = ANALOG + ("d_pc", "d_pc24", "d_tg0")


def qsy_checks(new, ref, ref_name, report=True):
    """new -- карта нового aprs.c з DMR_POS; ref -- карта еталона (aprs.c бази або без DMR_POS)."""
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)
    for k in SAME_AS_BEFORE:
        ok(k in new and new.get(k) == ref.get(k), "Q1/Q3 %s: «%s» байт-у-байт як %s («%s»)" % (k, new.get(k), ref_name, ref.get(k)))
    return bad


def qsy_expect(new, report=True):
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)
    exp = {
        "d_2551": "438.800MHz Toff +000 TG2551 TYT",
        "d_9": "438.800MHz Toff +000 TG9 TYT",
        "d_7d": "438.800MHz toff -760 TG9999999 TYT",
        "d_max": "438.800MHz Toff +000 TG16777215 TYT",
        "d_nocom": "438.800MHz Toff +000 TG2551",
        "d_c24": "438.800MHz Toff +000 TG2551 ABCDEFGHIJKLMNO",
        "d_c24cs": "438.800MHz Toff +000 TG9999999 ABCDE",
        "d_c24cmp": "438.800MHz Toff +000 TG2551 ABCDEFGHIJKLMNO",
    }
    for k, v in exp.items():
        ok(new.get(k) == v, "Q2/Q4 %s: «%s» (очікувано «%s»)" % (k, new.get(k), v))
    ok(len(new.get("d_c24", "x" * 99)) == 43 and len(new.get("d_c24cmp", "x" * 99)) == 43, "Q4: QSY+TG + коментар 24 символи -> рівно 43")
    ok(len(new.get("d_c24cs", "x" * 99)) == 36, "Q4: з курсом/швидкістю (нестиснений) -> рівно 36")
    ok(new.get("a_ctcss", "").startswith("145.500MHz c088 -060 ") and new.get("a_ctcss", "").endswith(C24), "Q1: аналог CTCSS -- стоковий формат і коментар повністю (24)")
    return bad


C24 = "ABCDEFGHIJKLMNOPQRSTUVWX"


def tgev_checks(out, report=True):
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)
    if out is None:
        ok(False, "Q5: сценарій TGEV впав")
        return bad
    mk = {}
    resets = []
    done = {}
    for l in out.splitlines():
        p = l.split()
        if not p:
            continue
        if p[0] == "MARK":
            mk[p[1]] = int(p[2][2:])
        elif p[0] == "RESET":
            resets.append((p[1], int(p[2][2:])))
        elif p[0] == "DONE":
            done = {kv.split("=")[0]: kv.split("=")[1] for kv in p[1:]}
    ok(not [r for r in resets if r[0] in ("same", "flap")], "Q5: TG той самий / змінився на 1,5 с -- nextBeaconTimer не скидається (%s)" % resets)
    ok(not [r for r in resets if r[0] in ("tx", "scan")], "Q5: TG змінився лише на час передачі / скану -- не скидається (%s)" % resets)
    tg = [r for r in resets if r[0] == "tg"]
    ok(len(tg) == 1 and 2000 <= tg[0][1] - mk.get("tg", 0) <= 2200, "Q5: стабільна зміна TG -> nextBeaconTimer скинуто один раз через 2 с (%s)" % [r[1] - mk.get("tg", 0) for r in tg])
    ok(len([r for r in resets if r[0] == "pc"]) == 1, "Q5: перехід на приватний виклик (ціль PTT змінилась) -- теж подія (%s)" % resets)
    ok(done.get("decay") == "4" and done.get("check") == "777/1234" and done.get("cfg") == "1",
       "Q5: скидається ЛИШЕ nextBeaconTimer -- затухання, таймер перевірки, конфіг APRS не чіпаються (%s)" % done)
    return bad


# ------------------------------------------------------------------------------------------------------------------------------------
# 4. «Режим APRS»: вирізана справжня qsyForChannel()
# ------------------------------------------------------------------------------------------------------------------------------------

MODE_C = r'''
#include <stdio.h>
#include <string.h>
#include "functions/aprs_mode_cfg.h"
#include "functions/codeplug.h"
#include "functions/trx.h"
#include "functions/dmr_pos_cfg.h"
CodeplugCSSTypes_t codeplugGetCSSType(uint16_t tone)
{
	if ((tone == CODEPLUG_CSS_TONE_NONE) || (tone == 0x0)) return CSS_TYPE_NONE;
	if ((tone & CSS_TYPE_DCS_MASK) == 0) return CSS_TYPE_CTCSS;
	return CSS_TYPE_DCS;
}
uint8_t codeplugChannelGetFlag(CodeplugChannel_t *c, ChannelFlag_t f) { (void)c; (void)f; return 1; }
typedef struct { struct { uint8_t flags; } eff; CodeplugChannel_t *savedChan; uint32_t savedTg; } aprsModeMem_t;
FUNC
int main(void)
{
	static CodeplugChannel_t ch;
	aprsModeMem_t m;
	char q[APRSM_QSY_LEN + 8U], out[APRSM_COMMENT_AIR_MAX + 1U];
	static const char *c24 = "ABCDEFGHIJKLMNOPQRSTUVWX";
	memset(&m, 0, sizeof(m)); memset(&ch, 0, sizeof(ch));
	m.eff.flags = APRSM_RAW_FLAG_QSY; m.savedChan = &ch;
	ch.rxFreq = ch.txFreq = 43880000; ch.rxTone = CODEPLUG_CSS_TONE_NONE; ch.chMode = RADIO_MODE_DIGITAL;
	m.savedTg = 2551; qsyForChannel(&m, q, sizeof(q)); aprsModeCommentWithQsy(c24, q, out, sizeof(out)); printf("M dmr|%s|%s\n", q, out);
	m.savedTg = 16777215; qsyForChannel(&m, q, sizeof(q)); aprsModeCommentWithQsy(c24, q, out, sizeof(out)); printf("M max|%s|%s\n", q, out);
	m.savedTg = 0; qsyForChannel(&m, q, sizeof(q)); printf("M pc|%s\n", q);
	ch.chMode = RADIO_MODE_ANALOG; ch.rxTone = 885; m.savedTg = 2551; qsyForChannel(&m, q, sizeof(q)); printf("M an|%s\n", q);
	return 0;
}
'''


def func(text, sig):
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


def mode_test(aprs_mode_c):
    fn = func(aprs_mode_c, "static void qsyForChannel(")
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "m.c")
        with open(c, "w", encoding="utf-8") as f:
            f.write(MODE_C.replace("FUNC", fn))
        exe = os.path.join(t, "x")
        cmd = ["gcc"] + APRS_FLAGS + POS_FLAGS + fwi() + [c] + [os.path.join(SRC, "functions", x) for x in ("aprs_mode_cfg.c", "aprs_rx_parse.c", "dmr_sms_text.c")] + ["-o", exe, "-lm"]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print("ЗБІРКА qsyForChannel ВПАЛА:\n" + r.stderr[-2000:])
            return None
        out = subprocess.run([exe], capture_output=True, text=True).stdout
    return {l.split("|")[0][2:]: l.split("|")[1:] for l in out.splitlines() if l.startswith("M ")}


# ------------------------------------------------------------------------------------------------------------------------------------
# 5. статичні перевірки
# ------------------------------------------------------------------------------------------------------------------------------------

# Усі, хто пише trxTalkGroupOrPcId (R130-EVBCN, результат брифа) -- новий писач мусить потрапити в цей перелік і в claude/r130-evbcn-result.md.
# R135-HOTSPOT: третій запис у hotspot.c -- група з вбудованого LC, лише в Hotspot (група там і раніше мінялась із Voice LC header; після виходу відновлюється)
TG_WRITERS = {
    "applicationMain.c": 3, "functions/dmr_rctl_tx.c": 2, "functions/hotspot.c": 3, "functions/trx.c": 1, "functions/wake_hop.c": 1,
    "user_interface/uiChannelMode.c": 6, "user_interface/uiHotspot.c": 2, "user_interface/uiVFOMode.c": 6,
    # Parrot (2026-12-22): адреса повтору на час його передачі; до неї зберігає поточний TG і повертає його в обох кінцях
    # (м'якому й PTT), тож QSY R130, якщо він діяв, лишається як був.
    "functions/parrot.c": 4,
}


def nocom(t):
    """Текст C без коментарів (рядки зберігаються)."""
    return re.sub(r"/\*.*?\*/", lambda m_: "\n" * m_.group(0).count("\n"), re.sub(r"//[^\n]*", "", t), flags=re.S)


def static_checks():
    aprs = nocom(rd(os.path.join(SRC, "functions", "aprs.c")))
    tick = func(aprs, "void aprsBeaconingTick(uiEvent_t *ev)")
    tb = tick[:tick.index("#endif")]
    check("ticksTimerReset(&aprsBcnData.nextBeaconTimer);" in tb and "aprsBeaconingResetTimers" not in tb, "Ст9: FM APRS на зміну TG -- лише nextBeaconTimer")
    rt = func(aprs, "void aprsBeaconingResetTimers(void)")
    check("tgWatchRebase(&s_aprsTgw, trxTalkGroupOrPcId);" in rt, "Ст10: зміна каналу (aprsBeaconingResetTimers) -- нова база TG, без другого скидання")
    am = nocom(rd(os.path.join(SRC, "functions", "aprs_mode.c")))
    check(re.search(r"chMode == RADIO_MODE_DIGITAL\) && \(\(trxTalkGroupOrPcId >> 24\) == TG_CALL_FLAG\)\)\s*\{\s*m->savedTg = \(trxTalkGroupOrPcId & 0x00FFFFFFU\);", am) is not None,
          "Ст11: «Режим APRS» -- TG фіксується при вході (лише цифровий канал, груповий виклик)")
    # усі блоки R130 в aprs.c / aprs_mode.c -- під DMR_POS (типова збірка без змін; check_default_build у CI)
    for name, text in (("aprs.c", aprs), ("aprs_mode.c", am)):
        lines = text.splitlines()
        depth = []
        bad = []
        for i, l in enumerate(lines):
            s = l.strip()
            if s.startswith("#if"):
                depth.append(s)
            elif s.startswith("#endif") and depth:
                depth.pop()
            elif s.startswith("#elif") and depth:
                depth[-1] = s
            elif s.startswith("#else") and depth:
                depth[-1] = "#else " + depth[-1]
            if ("qsyTg" in l or "s_aprsTgw" in l or "savedTg" in l or "tgWatch" in l) and not any(("DMR_POS" in d and not d.startswith("#else")) for d in depth):
                bad.append(i + 1)
        check(not bad, "Ст12: %s -- код R130 лише під DMR_POS (рядки поза ним: %s)" % (name, bad[:5]))
    # писачі TG
    found = {}
    for dp, dn, fn in os.walk(SRC):
        for f in fn:
            if f.endswith(".c"):
                p = os.path.join(dp, f)
                n = len(re.findall(r"\btrxTalkGroupOrPcId\s*(?:\|=|=(?!=))", rd(p)))
                if n:
                    found[os.path.relpath(p, SRC)] = n
    check(found == TG_WRITERS, "Ст13: перелік писачів trxTalkGroupOrPcId не змінився (новий -- оцінити й дописати): %s" % found)
    usage = rd(os.path.join(ROOT, "USAGE.md"))
    check("TG2551" in usage, "Ст15: USAGE -- TG у QSY")
    rt_sh = rd(os.path.join(FW, "tests", "run_tests.sh"))
    check(" test_r130evbcn" in rt_sh, "Ст16: test_r130evbcn у tests/run_tests.sh")


# ------------------------------------------------------------------------------------------------------------------------------------
# 6. мутанти
# ------------------------------------------------------------------------------------------------------------------------------------

TGW_MUT = ("подія без 2-с стабільності", "if ((uint32_t)(now - w->since) >= TG_WATCH_STABLE_MS)", "if ((uint32_t)(now - w->since) >= 0U)")
MUT_APRS = [
    ("TG в аналоговому QSY", "if ((chMode != RADIO_MODE_DIGITAL) || ((v >> 24) != TG_CALL_FLAG))", "if (((v >> 24) != TG_CALL_FLAG))"),
    ("TG при приватному виклику", "if ((chMode != RADIO_MODE_DIGITAL) || ((v >> 24) != TG_CALL_FLAG))", "if ((chMode != RADIO_MODE_DIGITAL))"),
    ("обрізається QSY замість коментаря",
     "				if (room < commentCap)\n				{\n					commentCap = room;\n				}",
     "				if (room < commentCap)\n				{\n					size_t cut_ = (size_t)(commentCap - room);\n					freqStr[(l > cut_) ? (l - cut_) : 0U] = 0;\n				}"),
    ("на зміну TG -- весь aprsBeaconingResetTimers()",
     "	{\n		ticksTimerReset(&aprsBcnData.nextBeaconTimer);\n	}\n#endif\n	if (aprsTxProgress != APRS_TX_IDLE)",
     "	{\n		aprsBeaconingResetTimers();\n	}\n#endif\n	if (aprsTxProgress != APRS_TX_IDLE)"),
    ("межа коментаря не враховує курс/швидкість", "? 36U : 43U;", "? 43U : 43U;"),
]


def base_aprs():
    """aprs.c бази (до R130) або None з повідомленням (CI/клон без історії)."""
    try:
        r = subprocess.run(["git", "-C", ROOT, "cat-file", "-e", BASE_COMMIT + "^{commit}"], capture_output=True)
        if r.returncode != 0:
            # як test_r125spectrum: рядок не з «ПРОПУСК» на початку -- у CI (клон без історії) це не неочікуваний пропуск; порівняння з цим самим
            # aprs.c без DMR_POS (Q1/Q3) виконується завжди
            print("test_r130evbcn: ПРОПУСК: база недоступна (CI/клон без історії) -- порівняння з aprs.c %s; лишається порівняння з цим aprs.c без DMR_POS" % BASE_COMMIT)
            return None
        r = subprocess.run(["git", "-C", ROOT, "show", BASE_COMMIT + ":MDUV380_firmware/application/source/functions/aprs.c"], capture_output=True, text=True)
        return r.stdout if r.returncode == 0 else None
    except OSError:
        print("test_r130evbcn: ПРОПУСК: база недоступна (нема git)")
        return None


def main():
    print("test_r130evbcn:")
    static_checks()
    if not HAVE_GCC:
        print("ПРОПУСК: gcc нема -- сценарії й мутанти не запускались")
        return finish()

    # tg_watch.h
    check(not tgw_checks(tgw_test([INC]), report=True), "tg_watch: усі перевірки")

    # aprs.c
    aprs0 = rd(os.path.join(SRC, "functions", "aprs.c"))
    nb = AprsBuild(aprs0, pos=True, new=True, tag="новий")
    sb = AprsBuild(aprs0, pos=False, new=False, tag="без DMR_POS")
    check(nb.ok and sb.ok, "гарнес aprs.c зібрано (з DMR_POS і без)")
    if nb.ok and sb.ok:
        new = qsy_map(nb.run("QSY"))
        stock = qsy_map(sb.run("QSY"))
        check(len(new) == 18 and len(stock) == 18, "QSY: усі 18 випадків розкодовано (%d / %d)" % (len(new), len(stock)))
        qsy_checks(new, stock, "цей aprs.c без DMR_POS")
        b0 = base_aprs()
        if b0 is not None:
            bb = AprsBuild(b0, pos=True, new=False, tag="база")
            check(bb.ok, "гарнес aprs.c бази %s зібрано" % BASE_COMMIT)
            if bb.ok:
                qsy_checks(new, qsy_map(bb.run("QSY")), "aprs.c бази %s" % BASE_COMMIT)
                tg_base = bb.run("TGEV") or ""
                check("resets=0" in tg_base, "Q5: у базі зміна TG інтервалу не скидала (еталон моделі) (%s)" % tg_base.splitlines()[-1:])
            bb.close()
        qsy_expect(new)
        tgev_checks(nb.run("TGEV"))
    nb.close()
    sb.close()

    # «Режим APRS»
    am = rd(os.path.join(SRC, "functions", "aprs_mode.c"))
    m = mode_test(am)
    check(m is not None, "qsyForChannel() вирізано й зібрано")
    if m:
        check(m.get("dmr") == ["438.800MHz Toff +000 TG2551", "438.800MHz Toff +000 TG2551 ABCDEFGHIJKLMNO"], "Р1: режим APRS, DMR TG2551: QSY+TG і коментар <= 43 (%s)" % m.get("dmr"))
        check(m.get("max", ["", ""])[0] == "438.800MHz Toff +000 TG16777215" and len(m.get("max", ["", ""])[1]) <= 43 and m["max"][1].startswith(m["max"][0] + " "),
              "Р1: TG 16777215 вміщається, QSY цілий, коментар обрізано (%s)" % m.get("max"))
        check(m.get("pc") == ["438.800MHz Toff +000"], "Р1: TG 0 (приватний виклик при вході) -- як до R130 (%s)" % m.get("pc"))
        check(m.get("an") == ["438.800MHz T088 +000"], "Р1: аналоговий канал -- без TG (%s)" % m.get("an"))

    # мутант tg_watch.h -- і в FM APRS, і окремим тестом
    tw0 = rd(os.path.join(INC, "functions", "tg_watch.h"))
    name, a, z = TGW_MUT
    check(tw0.count(a) == 1, "мутант «%s»: місце знайдено" % name)
    mi = tempfile.mkdtemp(prefix="r130tw_")
    os.makedirs(os.path.join(mi, "functions"))
    with open(os.path.join(mi, "functions", "tg_watch.h"), "w", encoding="utf-8") as f:
        f.write(tw0.replace(a, z))
    check(bool(tgw_checks(tgw_test([mi, INC]), report=False)), "мутант tg_watch.h «%s» ловиться тестом tg_watch" % name)
    ab = AprsBuild(aprs0, extra_inc=mi, tag=name)
    check(ab.ok and bool(tgev_checks(ab.run("TGEV"), report=False)), "мутант tg_watch.h «%s» ловиться сценарієм FM APRS" % name)
    ab.close()
    shutil.rmtree(mi, ignore_errors=True)

    # мутанти aprs.c
    for name, a, z in MUT_APRS:
        check(aprs0.count(a) == 1, "мутант «%s»: місце знайдено" % name)
        ab = AprsBuild(aprs0.replace(a, z), tag=name)
        caught = True
        if ab.ok:
            new = qsy_map(ab.run("QSY"))
            sb = AprsBuild(aprs0, pos=False, new=False)
            stock = qsy_map(sb.run("QSY")) if sb.ok else {}
            sb.close()
            caught = bool(qsy_checks(new, stock, "без DMR_POS", report=False) + qsy_expect(new, report=False) + tgev_checks(ab.run("TGEV"), report=False))
        ab.close()
        check(caught, "мутант aprs.c «%s» ловиться" % name)
    # мутант aprs_mode.c: TG і для аналогового каналу режиму
    mm = am.replace("if ((m->savedTg != 0U) && (ch->chMode == RADIO_MODE_DIGITAL) && (out[0] != 0))", "if ((m->savedTg != 0U) && (out[0] != 0))")
    check(mm != am, "мутант «режим APRS: TG і в аналоговому QSY»: місце знайдено")
    r = mode_test(mm)
    check(r is not None and r.get("an") != ["438.800MHz T088 +000"], "мутант aprs_mode.c «TG і в аналоговому QSY» ловиться")
    return finish()


def finish():
    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    if FAILS:
        print("ПРОВАЛ")
        sys.exit(1)
    print("OK")


if __name__ == "__main__":
    main()
