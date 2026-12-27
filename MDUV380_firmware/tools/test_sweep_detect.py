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
SIGS = ["static bool vfoSweepListenStopDetect(void)", "static bool vfoSweepHeardTick(void)"]
F = {s: func(VFO, s) for s in SIGS}
DET_MS = re.search(r"#define VFO_SWEEP_DETECT_MS\s+(\d+)U", VFO).group(1)

HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
enum { RADIO_MODE_ANALOG = 1, RADIO_MODE_DIGITAL = 2 };
enum { SWEEP_HEARD_NONE = 0, SWEEP_HEARD_FM, SWEEP_HEARD_DMR, SWEEP_HEARD_YSF };
enum { YSF_DET_NONE = 0, YSF_DET_FM, YSF_DET_DMR, YSF_DET_YSF };
#define CHANNEL_FLAG_BW_25K 1
#define VFO_SWEEP_DETECT_MS %(DET)sU
typedef struct { bool active; uint8_t dt; } ysfCall_t;
static ysfCall_t call; static const ysfCall_t *ysfRxCall(void) { return &call; }
static uint32_t now = 0; static uint32_t ticksGetMillis(void) { return now; }
static bool detectOn = false; static void ysfDetectSet(bool on) { detectOn = on; }
static bool holding = false; static bool ysfModemHolding(void) { return holding; }
static uint8_t modemSays = YSF_DET_NONE; static uint8_t ysfModemDetect(uint8_t *dt) { *dt = 0; return modemSays; }
static int mode = RADIO_MODE_DIGITAL; static int modeSets = 0;
static void trxSetModeAndBandwidth(int m, bool bw) { (void)bw; mode = m; modeSets++; }
static struct { int x; } chan; static void *currentChannelData = &chan;
static int codeplugChannelGetFlag(void *c, int f) { (void)c; (void)f; return 0; }
static uint8_t heard = SWEEP_HEARD_NONE;
static void uiVFOModeSweepHeardSet(uint8_t m, uint8_t dt) { (void)dt; heard = m; }
static uint8_t uiVFOModeSweepHeard(uint8_t *dt) { *dt = 0; return heard; }
static int fmStarts = 0; static void vfoSweepListenFm(uint32_t f) { (void)f; fmStarts++; }
static int tunes = 0; static void vfoSweepTune(uint32_t f) { (void)f; tunes++; }
static struct { struct { uint32_t scanSweepCurrentFreq; } Scan; } uiDataGlobal;
static bool vfoSweepListenDetect = false, vfoSweepListenWasFm = false, vfoSweepListenFmPending = false;
static uint32_t vfoSweepDetectStartMs = 0, vfoSweepListenFreq = 14550000U;
%(FUNCS)s
static void start(bool wasFm) { vfoSweepListenDetect = true; vfoSweepListenWasFm = wasFm; mode = RADIO_MODE_DIGITAL; detectOn = true;
	vfoSweepListenFmPending = false; heard = SWEEP_HEARD_NONE; modemSays = YSF_DET_NONE; call.active = false; holding = true;
	fmStarts = 0; modeSets = 0; now = 1000; vfoSweepDetectStartMs = now; }
int main(void)
{
	bool h;
	/* Д1/Д2: FM на VFO FM */
	start(true);
	now = 1500; h = vfoSweepHeardTick(); printf("fm half hold=%%d det=%%d\n", h, detectOn);
	now = 2000; h = vfoSweepHeardTick(); printf("fm end hold=%%d det=%%d pend=%%d heard=%%d mode=%%d fm=%%d\n", h, detectOn, vfoSweepListenFmPending, heard, mode, fmStarts);
	now = 2025; h = vfoSweepHeardTick(); printf("fm held hold=%%d mode=%%d fm=%%d\n", h, mode, fmStarts);
	holding = false; now = 2050; h = vfoSweepHeardTick(); printf("fm free hold=%%d mode=%%d fm=%%d pend=%%d\n", h, mode, fmStarts, vfoSweepListenFmPending);
	now = 2075; h = vfoSweepHeardTick(); printf("fm after hold=%%d fm=%%d\n", h, fmStarts);
	/* Д3: YSF */
	start(true); modemSays = YSF_DET_YSF; call.active = true;
	now = 1300; h = vfoSweepHeardTick(); now = 5000; h = vfoSweepHeardTick(); printf("ysf call hold=%%d det=%%d heard=%%d fm=%%d\n", h, detectOn, heard, fmStarts);
	modemSays = YSF_DET_NONE; call.active = false; now = 5100; h = vfoSweepHeardTick(); printf("ysf end hold=%%d det=%%d heard=%%d fm=%%d\n", h, detectOn, heard, fmStarts);
	/* Д4: DMR на VFO DMR */
	start(false); modemSays = YSF_DET_DMR;
	now = 1500; h = vfoSweepHeardTick(); now = 2000; h = vfoSweepHeardTick(); holding = false; now = 2025; vfoSweepHeardTick();
	printf("dmr heard=%%d mode=%%d sets=%%d fm=%%d\n", heard, mode, modeSets, fmStarts);
	/* Д5: кінець між розпізнаванням і FM */
	start(true); now = 2000; vfoSweepHeardTick(); h = vfoSweepListenStopDetect();
	printf("stop pend r=%%d mode=%%d pend=%%d det=%%d\n", h, mode, vfoSweepListenFmPending, detectOn);
	h = vfoSweepListenStopDetect(); printf("stop again r=%%d\n", h);
	return 0;
}
'''

WANT = [
    "fm half hold=1 det=1",
    "fm end hold=1 det=0 pend=1 heard=1 mode=2 fm=0",
    "fm held hold=1 mode=2 fm=0",
    "fm free hold=1 mode=1 fm=1 pend=0",
    "fm after hold=0 fm=1",
    "ysf call hold=1 det=1 heard=3 fm=0",
    "ysf end hold=0 det=1 heard=3 fm=0",
    "dmr heard=2 mode=2 sets=0 fm=1",
    "stop pend r=1 mode=1 pend=0 det=0",
    "stop again r=0",
]


def run(funcs):
    src = HARNESS % {"DET": DET_MS, "FUNCS": "\n".join(funcs[s] for s in SIGS)}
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

    mutant("FM без утримання в першу секунду", SIGS[1], "return (((ticksGetMillis() - vfoSweepDetectStartMs) < VFO_SWEEP_DETECT_MS) || ysfRxCall()->active);",
           "return ysfRxCall()->active;")
    mutant("аналог до звільнення чипа", SIGS[1], "if (ysfModemHolding())", "if (0)")
    mutant("YSF без утримання під час виклику", SIGS[1], "|| ysfRxCall()->active);", ");")
    mutant("кінець під час очікування FM не повертає аналог", SIGS[0],
           "if ((vfoSweepListenDetect == false) && (vfoSweepListenFmPending == false))", "if (vfoSweepListenDetect == false)")

# Д6: модем
amsm = re.search(r"static YSF_FAR void amsHalf\(void\)\n\{(.*?)\n\}\n", MODEM, re.S)
check(amsm is not None and "ysfChannelAms(currentChannelData) && (s.detect == 0u)" in amsm.group(1),
      "Д6: AMS модема в режимі розпізнавання FM не грає (FM -- звичайним прослуховуванням)")
tick = func(MODEM, "YSF_FAR bool ysfModemTaskTick(void)")
check("(ysfIsCurrent() && (ysfSweepOn() == false)) || det" in tick, "Д6: на час огляду модем не тримає чип і на VFO YSF")
init = func(VFO, "static void sweepScanInit(void)")
stop = func(VFO, "void uiVFOModeStopScanning(void)")
check("ysfSweepSet(true);" in init and "ysfSweepSet(false);" in stop, "Д6: прапорець огляду -- на вході в спектр і на виході")

print("test_sweep_detect: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
