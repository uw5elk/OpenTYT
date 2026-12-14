#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r114stockdev.py -- R114-STOCKDEV: девіація голосу (0x59[15:6]) повертається після тону; 1750 Гц і CW ID -- з девіацією каналу (ENABLE_TONE_DEV_FIX).

СПРАВЖНІ тексти функцій із прошивки (AT1846sSelectVoiceChannel, radioSetTone1, trxSelectVoiceChannel, trxSetTone1, trxToneApplyChannelDeviation, обгортки R113,
trTxStart/trTxStop) збираються хостовим gcc з моделлю регістрів AT1846S -- двічі: БЕЗ прапорця (стокова вада відтворена) і З -DENABLE_TONE_DEV_FIX.
Сценарії (для таблиць смуги 0x0B90 -- 12,5 кГц і 0x0BA0 -- 25 кГц; ключ = значення 0x59 під час/після):
  С1  radioSetTone1(1750) -> radioSetTone1(0)         (стокова 1750 Гц, CW ID)
  С2  TONE1, TONE1, MIC напряму                       (повторний TONE1 без MIC не має «зберегти» 0x40)
  С3  APRS: TONE1 напряму -> MIC                       (AFSK лишається 0x40, після -- значення каналу)
  С4  «Тон-відгук» R113: trTxStart -> trTxStop         (Save/Restore R113 поверх нової правки)
  С5  MIC без попереднього TONE1                       (початок кожної FM-передачі: нічого не пишеться)
  С6  збій першого читання 0x59 у TONE1                (нічого не зберігаємо, без падіння)
Без прапорця очікується стокова вада (після тону 0x40) у С1-С3; С4 -- як у R113 (девіація каналу). З прапорцем -- див. verdict().
Статика: AT1846S.c зберігає `*deviation = 0x40;` у стоковій гілці; aprs.c, HR-C6000.c, uiTxScreen.c, hotspot.c не мають нових викликів; прапорець у Makefile й лише в
build-ukrainian; конфігурації syntax_check. Мутанти: без перевірки 0xFF, без запису в radioSetTone1 -- ловляться.
Що НЕ доводить: справжній AT1846S і слух на другій рації -- TESTING.md, блок FSD.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
FW = os.path.normpath(os.path.join(HERE, ".."))
APP = os.path.join(FW, "application")
SRC = os.path.join(APP, "source")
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
    a = text.index(sig)
    b = text.index("\n}\n", a) + 3
    return text[a:b]


HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#define AT1846_VOICE_CHANNEL_NONE  0x00
#define AT1846_VOICE_CHANNEL_TONE1 0x10
#define AT1846_VOICE_CHANNEL_TONE2 0x20
#define AT1846_VOICE_CHANNEL_DTMF  0x30
#define AT1846_VOICE_CHANNEL_MIC   0x40
static uint16_t R[256]; static int g_readFail;
bool radioReadReg2byte(uint8_t reg, uint8_t *h, uint8_t *l) { if (g_readFail && reg == 0x59) { g_readFail = 0; return false; } *h = R[reg] >> 8; *l = R[reg] & 0xff; return true; }
bool radioWriteReg2byte(uint8_t reg, uint8_t h, uint8_t l) { R[reg] = (uint16_t)((h << 8) | l); return true; }
bool radioSetClearReg2byteWithMask(uint8_t reg, uint8_t m1, uint8_t m2, uint8_t v1, uint8_t v2)
{ uint8_t h, l; if (!radioReadReg2byte(reg, &h, &l)) return false; h = v1 | (h & m1); l = v2 | (l & m2); return radioWriteReg2byte(reg, h, l); }
@@SET@@
@@SEL@@
@@WRAP@@
static uint8_t trxSaveVoiceGainTx = 0xff; static uint16_t trxSaveDeviation = 0xff;
static void radioSelectVoiceChannel(uint8_t c, uint8_t *g, uint16_t *d) { AT1846sSelectVoiceChannel(c, g, d); }   /* radioHardwareInterface.c: пряма передача */
@@TRXSEL@@
#if defined(ENABLE_TONE_DEV_FIX)
@@APPLY@@
#endif
static void HRC6000SetMic(bool on) { (void)on; } static bool AT1846sWriteTone1Reg(uint16_t v) { (void)v; return true; }
@@RST1@@
@@TRXTONE@@
/* заглушки tone_reply.c */
typedef struct { uint32_t txFreq; int txTone; int rxTone; } chan_t;
static chan_t g_chan = { 145500000U, 0, 0 }; static chan_t *currentChannelData = &g_chan;
typedef struct { uint32_t freqHz; } cfg_t; static cfg_t s_trCfg = { 1000 };
static uint32_t s_trTxFreq;
enum { ECOPHASE_POWERSAVE_INACTIVE = 0, LED_GREEN = 0, LED_RED = 1, RADIO_DEVICE_PRIMARY = 0, UI_CHANNEL_MODE = 3, UI_VFO_MODE = 4, QSO_DISPLAY_DEFAULT_SCREEN = 1 };
static struct { int displayQSOState; } uiDataGlobal; static bool trxTransmissionEnabled, trxIsTransmitting;
static void rxPowerSavingSetState(int s) { (void)s; } static void LedWrite(int l, int v) { (void)l; (void)v; } static void HRC6000ClearIsWakingState(void) {}
static void trxSetTxCSS(int t) { (void)t; } static void trxSetRxCSS(int d, int t) { (void)d; (void)t; }
static void trxSetTX(void) { trxTransmissionEnabled = true; trxIsTransmitting = true; } static void trxActivateRx(bool b) { (void)b; }
static int menuSystemGetCurrentMenuNumber(void) { return UI_CHANNEL_MODE; }
static uint16_t s_trDev; static bool s_trDevOk;
@@START@@
@@STOP@@
static void reset(uint16_t init) { memset(R, 0, sizeof R); R[0x41] = 0x0055; R[0x59] = init; trxSaveVoiceGainTx = 0xff; trxSaveDeviation = 0xff; g_readFail = 0; s_trDevOk = false; trxTransmissionEnabled = trxIsTransmitting = false; }
static void rep(const char *k, const char *ph, uint16_t init) { printf("%s %04X %s %04X %d\n", k, init, ph, R[0x59], R[0x59] >> 6); }
int main(void)
{
	static const uint16_t init[2] = { 0x0B90, 0x0BA0 };
	for (int i = 0; i < 2; i++)
	{
		uint16_t t = init[i];
		reset(t); radioSetTone1(1750); rep("C1", "during", t); radioSetTone1(0); rep("C1", "after", t);
		reset(t); trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_TONE1); trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_TONE1); rep("C2", "during", t);
		trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_MIC); rep("C2", "after", t);
		reset(t); trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_TONE1); rep("C3", "during", t); trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_MIC); rep("C3", "after", t);
		reset(t); trTxStart(); rep("C4", "during", t); trTxStop(); rep("C4", "after", t);
		reset(t); trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_MIC); rep("C5", "after", t);
		reset(t); g_readFail = 1; trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_TONE1); rep("C6", "during", t); trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_MIC); rep("C6", "after", t);
	}
	return 0;
}
'''


def build(at, rhi, trx, tr):
    h = HARNESS
    h = h.replace("@@SET@@", func(at, "void I2C_AT1846_set_register_with_mask("))
    h = h.replace("@@SEL@@", func(at, "void AT1846sSelectVoiceChannel(").replace("#warning REASON FOR HARDCODED VALUE ??\n", ""))
    h = h.replace("@@WRAP@@", func(at, "bool AT1846sToneDevSave(") + func(at, "void AT1846sToneDevRestore("))
    h = h.replace("@@TRXSEL@@", func(trx, "void trxSelectVoiceChannel("))
    h = h.replace("@@APPLY@@", func(trx, "void trxToneApplyChannelDeviation("))
    h = h.replace("@@RST1@@", func(rhi, "void radioSetTone1("))
    h = h.replace("@@TRXTONE@@", func(trx, "void trxSetTone1(").replace("    radioSetTone1(toneFreq);", "    radioSetTone1(toneFreq);"))
    h = h.replace("@@START@@", func(tr, "static void trTxStart(void)")).replace("@@STOP@@", func(tr, "static void trTxStop(void)"))
    return h


def run(srcs, flag, tag):
    at, rhi, trx, tr = srcs
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "h.c")
        open(c, "w", encoding="utf-8").write(build(at, rhi, trx, tr))
        cmd = ["gcc", "-std=gnu11", "-Wall", "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-o", os.path.join(t, "h"), c]
        if flag:
            cmd.insert(1, "-DENABLE_TONE_DEV_FIX")
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            check(False, "%s: збірка harness: %s" % (tag, r.stderr[-700:]))
            return None
        r = subprocess.run([os.path.join(t, "h")], capture_output=True, text=True)
        out = {}
        for ln in r.stdout.splitlines():
            m = re.match(r"(C\d) ([0-9A-F]{4}) (during|after) ([0-9A-F]{4}) (\d+)", ln)
            if m:
                out[(m.group(1), int(m.group(2), 16), m.group(3))] = (int(m.group(4), 16), int(m.group(5)))
        if r.returncode != 0 or len(out) != 22:
            check(False, "%s: harness дав %d значень (чекали 22), код %d" % (tag, len(out), r.returncode))
            return None
        return out


def verdict(out, flag):
    bad = []
    for t in (0x0B90, 0x0BA0):
        def g(k, ph):
            return out[(k, t, ph)]
        exp = {}   # (сценарій, фаза) -> ("reg", повне значення) | ("dev", 0x40)
        if flag:
            exp = {("C1", "during"): t, ("C1", "after"): t, ("C2", "after"): t, ("C3", "after"): t, ("C4", "during"): t, ("C4", "after"): t, ("C5", "after"): t}
            devs = {("C2", "during"): 0x40, ("C3", "during"): 0x40, ("C6", "during"): 0x40, ("C6", "after"): 0x40}
        else:
            exp = {("C4", "during"): t, ("C4", "after"): t, ("C5", "after"): t}
            devs = {("C1", "during"): 0x40, ("C1", "after"): 0x40, ("C2", "during"): 0x40, ("C2", "after"): 0x40,
                    ("C3", "during"): 0x40, ("C3", "after"): 0x40, ("C6", "during"): 0x40, ("C6", "after"): 0x40}
        for (k, ph), want in exp.items():
            if g(k, ph)[0] != want:
                bad.append("%s %04X %s: 0x59=%04X (чекали %04X)" % (k, t, ph, g(k, ph)[0], want))
        for (k, ph), want in devs.items():
            if g(k, ph)[1] != want:
                bad.append("%s %04X %s: dev=%X (чекали %X)" % (k, t, ph, g(k, ph)[1], want))
    return bad


def main():
    at = rd(os.path.join(SRC, "hardware", "AT1846S.c"))
    rhi = rd(os.path.join(SRC, "hardware", "radioHardwareInterface.c"))
    trx = rd(os.path.join(SRC, "functions", "trx.c"))
    tr = rd(os.path.join(SRC, "functions", "tone_reply.c"))
    o0 = run((at, rhi, trx, tr), False, "без прапорця")
    o1 = run((at, rhi, trx, tr), True, "з прапорцем")
    if o0 is not None:
        b = verdict(o0, False)
        check(not b, "без прапорця (стокова вада має відтворюватись): " + "; ".join(b[:6]))
    if o1 is not None:
        b = verdict(o1, True)
        check(not b, "з прапорцем: " + "; ".join(b[:6]))
        print("з прапорцем, 12,5 кГц: 1750 Гц під час 0x%04X, після 0x%04X; APRS під час dev=0x%X, після 0x%04X" %
              (o1[("C1", 0x0B90, "during")][0], o1[("C1", 0x0B90, "after")][0], o1[("C3", 0x0B90, "during")][1], o1[("C3", 0x0B90, "after")][0]))
    # статика
    check("*deviation = 0x40;" in at and "#warning REASON FOR HARDCODED VALUE ??" in at, "статика: стокова гілка `*deviation = 0x40;` і #warning на місці")
    check("#if defined(ENABLE_TONE_DEV_FIX)" in func(at, "void AT1846sSelectVoiceChannel("), "статика: правка SelectVoiceChannel -- під ENABLE_TONE_DEV_FIX")
    check("#if defined(ENABLE_TONE_DEV_FIX)\n\t\ttrxToneApplyChannelDeviation();" in func(rhi, "void radioSetTone1("), "статика: виклик у radioSetTone1 -- під ENABLE_TONE_DEV_FIX")
    check("#if defined(ENABLE_TONE_REPLY) || defined(ENABLE_TONE_DEV_FIX)\nbool AT1846sToneDevSave" in at, "статика: обгортки AT1846S.c -- під ENABLE_TONE_REPLY || ENABLE_TONE_DEV_FIX")
    for rel in (("functions", "aprs.c"), ("hardware", "HR-C6000.c"), ("user_interface", "uiTxScreen.c"), ("functions", "hotspot.c")):
        p = os.path.join(SRC, *rel)
        if os.path.exists(p):
            t = rd(p)
            check("ToneDev" not in t and "TONE_DEV_FIX" not in t and "trxToneApplyChannelDeviation" not in t, "статика: %s не чіпано" % rel[1])
    mk = rd(os.path.join(FW, "Makefile"))
    check("ifeq ($(ENABLE_TONE_DEV_FIX),1)\nDEFS += -DENABLE_TONE_DEV_FIX\nendif" in mk, "проводка: прапорець у Makefile")
    yml = rd(os.path.join(os.path.dirname(FW), ".github", "workflows", "build.yml"))
    runs = [l for l in yml.splitlines() if "run: make" in l and "ENABLE_TONE_DEV_FIX=1" in l and " RADIO=5w " not in l]   # R144-5W: рядок 5 Вт -- копія build-ukrainian (прапорці звіряє test_r109release)
    check(len(runs) == 1 and "ENABLE_TONE_REPLY=1" in runs[0] and "LANGUAGE_UKRAINIAN=1" in runs[0], "проводка: ENABLE_TONE_DEV_FIX=1 лише в build-ukrainian: %d" % len(runs))
    sc = rd(os.path.join(HERE, "syntax_check.sh"))
    check(re.search(r" TONEDEV TONEDEVEN TONEDEVBARE[ )]", sc) is not None, "проводка: конфігурації TONEDEV* у syntax_check")
    # мутанти
    muts = (("без перевірки 0xFF", "AT1846S.c", at, "if ((*deviation == 0xFF) && radioReadReg2byte(0x59, &valh, &vall))", "if (radioReadReg2byte(0x59, &valh, &vall))"),
            ("без запису в radioSetTone1", "radioHardwareInterface.c", rhi, "\t\ttrxToneApplyChannelDeviation();", "\t\t;"))
    for name, _, txt, old, new in muts:
        check(old in txt, "мутант «%s»: фрагмент знайдено" % name)
        t2 = txt.replace(old, new)
        srcs = (t2 if txt is at else at, t2 if txt is rhi else rhi, trx, tr)
        o2 = run(srcs, True, "мутант " + name)
        check(o2 is not None and bool(verdict(o2, True)), "мутант «%s» не спіймано" % name)
    print("test_r114stockdev: перевірок %d, провалів %d" % (N[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
