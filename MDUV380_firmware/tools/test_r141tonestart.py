#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r141tonestart.py -- R141-TONESTART: «Тон-відгук», рядок «Старт:Кінець / Одразу».

Справжній текст tone_reply.c (хост, -DTONE_REPLY_HOST_TEST) + вирізані з нього рядки обгортки, що рахують rxOpen (toneReplyTick), + Load/Save/Cancel
+ trmRowText/trmChange з menuToneReply.c + tools/tone_reply_cfg.py. Приймач -- МОДЕЛЬ за текстом trx.c (не залізо): після передачі несуча
(analogSignalReceived) з'являється через CAR_MS, динамік -- через AMP_MS (25 мс + «Затр.шуму» + CTCSS).
  С1  «Кінець»: тон лише після закриття шумодава (як раніше).
  С2  «Одразу»: сигнал коротший за поріг -- нема; рівний і довший -- один тон через «Поріг» + «Затрим».
  С3  «Одразу»: закрився (і знову відкрився) під час затримки -- один тон у запланований час.
  С4  «Одразу»: довгий сигнал = рівно один тон, зокрема з хибним «закрито» після тону (динамік до 3 с мовчить, несуча є; або ні того, ні того < 500 мс).
  С5  «Одразу»: наступний тон -- лише після закриття >= TONE_REPLY_RECLOSE_MS і нового відкриття; скасування (PTT/клавіша) -- так само.
  С6  блок 19: біт 1 байта [3] туди й назад; v1..v3 і сміття -> «Кінець»; C == Python на всіх значеннях [3].
  С7  меню: «Старт:Кінець» / «Старт:Одразу», ◄►; червона повертає збережене, зелена записує.
  С8  мутанти ловляться.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.normpath(os.path.join(HERE, "..", "application"))
INC = os.path.join(APP, "include")
SRC = os.path.join(APP, "source", "functions", "tone_reply.c")
MENU = os.path.join(APP, "source", "user_interface", "menuToneReply.c")
sys.path.insert(0, HERE)
FAILS = []
N = [0]
QUIET = [False]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        if not QUIET[0]:
            print("ПРОВАЛ:", m)


def rd(p):
    return open(p, encoding="utf-8").read()


def carve(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]


HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include "functions/tone_reply.h"
#include "user_interface/languages/tonereply_ua.h"
#define CODEPLUG_CUSTOM_DATA_TYPE_TONE_REPLY_CFG 19
static uint8_t g_flash[8]; static int g_present = 0, g_writes = 0;
static uint32_t ticksGetMillis(void) { return 0U; }
static bool codeplugGetOpenGD77CustomDataBounded(int type, uint8_t *d, int len)
{ if ((type != 19) || !g_present || (len != 8)) return false; memcpy(d, g_flash, 8); return true; }
static int dmrAesEnsureCustomDataRegion(void) { return 1; }   /* R143 */
static bool codeplugSetOpenGD77CustomData(int type, uint8_t *d, int len)
{ if ((type != 19) || (len != 8)) return false; memcpy(g_flash, d, 8); g_present = 1; g_writes++; return true; }
/* залізо для рядків обгортки */
#define RADIO_MODE_ANALOG 1
#define AUDIO_AMP_CHANNEL_RF 1
static bool g_amp, g_carrier;
static int trxGetMode(void) { return RADIO_MODE_ANALOG; }
static uint8_t audioAmpGetStatus(void) { return g_amp ? AUDIO_AMP_CHANNEL_RF : 0; }
static struct { bool analogSignalReceived; } g_dev, *currentRadioDevice = &g_dev;
@@WRAP@@
enum { TRM_ON = 0, TRM_FREQ, TRM_DUR, TRM_DELAY, TRM_THRESH, TRM_START, TRM_ROWS };
@@ROW@@
@@CHG@@
static bool rxOpenNow(void)
{
	bool rxOpen;
	g_dev.analogSignalReceived = g_carrier;
@@RXOPEN@@
	return rxOpen;
}

/*
 * Модель приймача: сигнал у відрізках sig[][2] (мс). Під час тону приймач глухий; після нього несуча з'являється через carMs, динамік -- через ampMs.
 * Звичайне відкриття: несуча і динамік одразу. Друкує моменти стартів тону.
 */
static void run(const char *tag, int start, int threshDs, int delayS, int durS, const uint32_t (*sig)[2], int n, uint32_t end,
		uint32_t carMs, uint32_t ampMs, uint32_t cancelAt)
{
	const uint32_t base = 100000U;
	toneReplyCfg_t c; toneReplyCfgDefaults(&c);
	c.start = (uint8_t)start; c.threshDs = (uint8_t)threshDs; c.delayS = (uint8_t)delayS; c.durS = (uint8_t)durS;
	memset(&s_trSm, 0, sizeof s_trSm);
	s_trCfg = c;
	s_trSm.state = TR_ST_WAITCLOSE; s_trSm.t = base;
	uint32_t txEnd = 0; bool afterTx = false;
	printf("%s", tag);
	for (uint32_t t = 0; t <= end; t += 5)
	{
		bool on = false;
		for (int i = 0; i < n; i++) { if ((t >= sig[i][0]) && (t < sig[i][1])) on = true; }
		g_carrier = on; g_amp = on;
		if (s_trSm.state == TR_ST_TX) { g_carrier = false; g_amp = false; }
		else if (afterTx)
		{
			if ((t - txEnd) < carMs) g_carrier = false;
			if ((t - txEnd) < ampMs) g_amp = false;
		}
		bool cancel = (cancelAt != 0U) && (t == cancelAt);
		int act = toneReplyStep(&s_trSm, base + t, true, rxOpenNow(), true, cancel, &s_trCfg);
		if (act == TR_ACT_START) { printf(" %u", (unsigned)t); }
		if (act == TR_ACT_STOP) { txEnd = t; afterTx = true; }
	}
	printf("\n");
}

static void dump(const char *tag)
{
	printf("%s start=%u en=%d w=%d flags=%02x\n", tag, toneReplyCfg()->start, (int)toneReplyIsEnabled(), g_writes, g_flash[3]);
}

int main(void)
{
	/* затримка 0, якщо не сказано; тон 3 с; поріг 1,0 с; сигнал з 1000 мс */
	{ const uint32_t a[][2] = { { 1000, 16000 } };
	  run("END_LONG", 0, 10, 0, 3, a, 1, 30000, 25, 25, 0);
	  run("NOW_LONG", 1, 10, 0, 3, a, 1, 30000, 25, 25, 0);
	  run("NOW_LONG_DLY", 1, 10, 2, 3, a, 1, 30000, 25, 25, 0);
	  run("NOW_SQLDLY", 1, 10, 0, 3, a, 1, 30000, 25, 500, 0);      /* «Затр.шуму» 500 мс */
	  run("NOW_CTCSS", 1, 10, 0, 3, a, 1, 30000, 25, 3000, 0);      /* динамік довго мовчить, несуча є */
	  run("NOW_SLOWRX", 1, 10, 0, 3, a, 1, 30000, 450, 450, 0);     /* приймач < 500 мс «порожній» */
	  run("NOW_CANCEL", 1, 10, 0, 3, a, 1, 30000, 25, 25, 2500); }
	{ const uint32_t a[][2] = { { 1000, 1900 } };  run("NOW_SHORT", 1, 10, 0, 3, a, 1, 12000, 25, 25, 0); run("NOW_SHORT_DLY", 1, 10, 2, 3, a, 1, 12000, 25, 25, 0); }
	{ const uint32_t a[][2] = { { 1000, 2000 } };  run("NOW_EQ", 1, 10, 0, 3, a, 1, 12000, 25, 25, 0); run("END_EQ", 0, 10, 0, 3, a, 1, 12000, 25, 25, 0); }
	{ const uint32_t a[][2] = { { 1000, 2500 } };  run("NOW_GONE", 1, 10, 2, 3, a, 1, 15000, 25, 25, 0); run("END_GONE", 0, 10, 2, 3, a, 1, 15000, 25, 25, 0); }
	{ const uint32_t a[][2] = { { 1000, 2500 }, { 3000, 9000 } };  run("NOW_REOPEN", 1, 10, 2, 3, a, 2, 20000, 25, 25, 0); }
	/* друге відкриття: пауза 300 мс після тону -- той самий сигнал, 700 мс -- новий */
	{ const uint32_t a[][2] = { { 1000, 8000 }, { 8300, 14000 } };  run("NOW_GAP300", 1, 10, 0, 3, a, 2, 22000, 25, 25, 0); }
	{ const uint32_t a[][2] = { { 1000, 8000 }, { 8700, 14000 } };  run("NOW_GAP700", 1, 10, 0, 3, a, 2, 22000, 25, 25, 0); }
	/* клавіша під час затримки: цикл відкинуто; наступний сигнал (пауза 1 с) -- відгук */
	{ const uint32_t a[][2] = { { 1000, 4000 }, { 5000, 9000 } };  run("NOW_CANCEL_NEW", 1, 10, 2, 3, a, 2, 15000, 25, 25, 2500); }

	/* блок: усі значення [3] для v1..v4 і сміття */
	unsigned b[8];
	while (scanf("%x %x %x %x %x %x %x %x", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7]) == 8)
	{
		toneReplyOnFlash_t raw; uint8_t *p = (uint8_t *)&raw; toneReplyCfg_t c; bool en = false;
		for (int i = 0; i < 8; i++) p[i] = (uint8_t)b[i];
		int v = toneReplyCfgParse(&raw, &c, &en);
		toneReplyOnFlash_t o; toneReplyCfgBuild(&o, &c, en); const uint8_t *q = (const uint8_t *)&o;
		printf("P %d %d %u ", v, (int)en, c.start);
		for (int i = 0; i < 8; i++) printf("%02x", q[i]);
		printf("\n");
	}

	/* меню й збереження */
	{ const uint8_t f[8] = { 4, 3, 0, 1, 0xE8, 0x03, 10, 0 }; memcpy(g_flash, f, 8); g_present = 1; g_writes = 0; }
	toneReplyLoad(); dump("LOAD");
	{ char buf[32]; int opt = 0; trmRowText(TRM_START, buf, sizeof buf, &opt); printf("ROW0 %s|%d\n", buf, opt); }
	trmChange(TRM_START, 1); trmChange(TRM_START, 1);
	{ char buf[32]; int opt = 0; trmRowText(TRM_START, buf, sizeof buf, &opt); printf("ROW1 %s|%d\n", buf, opt); }
	toneReplyMenuCancel(); dump("RED");
	trmChange(TRM_START, 1); (void)toneReplySave(); dump("GREEN"); (void)toneReplySave(); dump("GREEN2"); toneReplyLoad(); dump("RELOAD");
	trmChange(TRM_START, -1); (void)toneReplySave(); dump("BACK");
	return 0;
}
'''


def payloads():
    out = []
    for ver in (0, 1, 2, 3, 4, 5, 0xFF):
        for fl in range(256):
            out.append(bytes([ver, 10, 2, fl, 0xE8, 0x03, 10 if ver == 4 else 1, 0]))
    out.append(bytes([0xFF] * 8))
    return out


def run_c(src):
    d = tempfile.mkdtemp(prefix="r141_")
    try:
        menu = rd(MENU)
        parts = {
            "@@WRAP@@": carve(src, "static toneReplySm_t  s_trSm;", "/* Чи можна передати тон зараз."),
            "@@ROW@@": carve(menu, "static void trmRowText(int row, char *buf, size_t cap, int *opt)", "static void trmUpdate(void)\n{"),
            "@@CHG@@": carve(menu, "static void trmChange(int row, int dir)", "static void trmExit(void *data)\n{"),
            "@@RXOPEN@@": carve(src, "\trxOpen = ((s_trSm.state != TR_ST_TX)", "\tact = toneReplyStep("),
        }
        h = HARNESS
        for k, v in parts.items():
            h = h.replace(k, v)
        hp = os.path.join(d, "h.c")
        open(hp, "w", encoding="utf-8").write(h)
        sp = os.path.join(d, "tone_reply.c")
        open(sp, "w", encoding="utf-8").write(src)
        exe = os.path.join(d, "h")
        r = subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Wno-unused-function", "-DTONE_REPLY_HOST_TEST", "-I" + INC, "-o", exe, hp, sp], capture_output=True)
        if r.returncode != 0:
            return None, r.stderr.decode("utf-8", "replace")[-2000:]
        inp = "\n".join(" ".join("%x" % x for x in p) for p in payloads()) + "\n"
        return subprocess.run([exe], input=inp.encode(), capture_output=True, timeout=120).stdout.decode("cp1251"), ""
    finally:
        shutil.rmtree(d, ignore_errors=True)


def core(out, trc, tag=""):
    ok = [True]

    def want(c, m):
        ok[0] = ok[0] and bool(c)
        check(c, m + tag)

    L = {}
    for line in out.splitlines():
        if not line.startswith("P "):
            key, _, rest = line.partition(" ")
            L[key] = rest

    def tones(k):
        return [int(x) for x in L.get(k, "").split()]

    def near(k, exp):
        got = tones(k)
        return len(got) == len(exp) and all(abs(g - e) <= 20 for g, e in zip(got, exp))

    want(near("END_LONG", [16000]), "С1: «Кінець» -- тон після закриття шумодава: %r" % tones("END_LONG"))
    want(near("END_EQ", [2000]) and near("END_GONE", [4500]), "С1: «Кінець» -- рівно поріг і затримка після закриття: %r %r" % (tones("END_EQ"), tones("END_GONE")))
    want(tones("NOW_SHORT") == [] and tones("NOW_SHORT_DLY") == [], "С2: «Одразу» -- коротший за поріг: тону нема: %r %r" % (tones("NOW_SHORT"), tones("NOW_SHORT_DLY")))
    want(near("NOW_EQ", [2000]), "С2: «Одразу» -- рівно поріг: тон: %r" % tones("NOW_EQ"))
    want(near("NOW_LONG", [2000]), "С2: «Одразу» -- не чекає закриття, і тон один: %r" % tones("NOW_LONG"))
    want(near("NOW_LONG_DLY", [4000]), "С2: «Одразу» -- затримка 2 с після порогу: %r" % tones("NOW_LONG_DLY"))
    want(near("NOW_GONE", [4000]), "С3: закрився під час затримки -- тон у запланований час: %r" % tones("NOW_GONE"))
    want(near("NOW_REOPEN", [4000]), "С3: закрився й відкрився під час затримки -- один тон у запланований час: %r" % tones("NOW_REOPEN"))
    for k, what in (("NOW_SQLDLY", "«Затр.шуму» 500 мс"), ("NOW_CTCSS", "динамік мовчить 3 с, несуча є"), ("NOW_SLOWRX", "приймач порожній 450 мс")):
        want(near(k, [2000]), "С4: довгий сигнал, %s після тону -- рівно один тон: %r" % (what, tones(k)))
    want(near("NOW_GAP300", [2000]), "С5: пауза 300 мс -- той самий сигнал, другого тону нема: %r" % tones("NOW_GAP300"))
    want(near("NOW_GAP700", [2000, 9700]), "С5: пауза 700 мс -- новий сигнал, другий тон: %r" % tones("NOW_GAP700"))
    want(near("NOW_CANCEL", [2000]), "С5: клавіша під час тону -- другого тону на той самий сигнал нема: %r" % tones("NOW_CANCEL"))
    want(near("NOW_CANCEL_NEW", [8000]), "С5: скасування в затримці -- на цей сигнал нема, на наступний є: %r" % tones("NOW_CANCEL_NEW"))

    P = [x.split()[1:] for x in out.splitlines() if x.startswith("P ")]
    pl = payloads()
    want(len(P) == len(pl), "С6: C розібрав %d блоків із %d" % (len(P), len(pl)))
    bad, mism = [], []
    for p, c in zip(pl, P):
        exp_start = "1" if (p[0] == 4 and (p[3] & 2)) else "0"
        if c[2] != exp_start or (c[0] != "0" and (int(c[3][6:8], 16) >> 1) != int(exp_start)):
            bad.append((p.hex(), c))
        if trc is not None:
            st = trc.parse_payload(p)
            py = [str(st["version"]), str(int(st["enabled"])), str(st["start"]),
                  trc.build_payload(st["enabled"], st["freq"], st["dur"], st["delay"], st["thresh_ds"], st["start"]).hex()]
            if py != c:
                mism.append((p.hex(), c, py))
    want(not bad, "С6: біт 1 лише у v4; v1..v3 і сміття -> «Кінець»; розбіжностей %d: %r" % (len(bad), bad[:3]))
    want(not mism, "С6: Python == C на %d блоках; розбіжностей %d: %r" % (len(pl), len(mism), mism[:3]))

    want(L.get("LOAD") == "start=0 en=1 w=0 flags=01", "С7: блок без біта 1 -- «Кінець», «увімкнено» збережено: %r" % L.get("LOAD"))
    want(L.get("ROW0") == "Старт:Кінець|6" and L.get("ROW1") == "Старт:Одразу|6", "С7: рядки меню: %r %r" % (L.get("ROW0"), L.get("ROW1")))
    want(L.get("RED") == "start=0 en=1 w=0 flags=01", "С7: червона повертає збережене: %r" % L.get("RED"))
    want(L.get("GREEN") == "start=1 en=1 w=1 flags=03" and L.get("GREEN2") == "start=1 en=1 w=1 flags=03", "С7: зелена записує біт 1; без змін -- не пише: %r %r" % (L.get("GREEN"), L.get("GREEN2")))
    want(L.get("RELOAD") == "start=1 en=1 w=1 flags=03" and L.get("BACK") == "start=0 en=1 w=2 flags=01", "С7: після перезапуску «Одразу»; назад у «Кінець»: %r %r" % (L.get("RELOAD"), L.get("BACK")))
    return ok[0]


def main():
    if not shutil.which("gcc"):
        print("ПРОПУСК: gcc нема -- НЕ «пройдено»"); FAILS.append("gcc нема"); return finish()
    import tone_reply_cfg as trc
    src = rd(SRC)
    out, err = run_c(src)
    check(out is not None, "0: хостова збірка: %s" % err)
    if out is None:
        return finish()
    core(out, trc)

    check(trc.parse_start("Одразу") == 1 and trc.parse_start("кінець") == 0 and trc.parse_start("now") == 1 and trc.parse_start("END") == 0, "CPS: parse_start")
    try:
        trc.parse_start("потім"); bad = False
    except trc.ToneCfgError:
        bad = True
    check(bad, "CPS: parse_start відхиляє інше")
    check(any("накладається" in w for w in trc.warnings(True, 10, 10, 1)) and not any("накладається" in w for w in trc.warnings(True, 10, 10, 0) + trc.warnings(False, 10, 10, 1)),
          "CPS: попередження лише для «увімкнено + Одразу»")
    check("старт «Одразу»" in trc.describe(trc.parse_payload(trc.build_payload(True, 1000, 3, 0, 10, 1))), "CPS: describe показує старт")

    def mut(name, a, b):
        s2 = src.replace(a, b, 1)
        if s2 == src:
            check(False, "С8 (%s): шаблон не знайдено" % name); return
        o2, _e = run_c(s2)
        if o2 is None:
            check(True, "С8 (%s): не збирається -- ловиться" % name); return
        n0 = len(FAILS); QUIET[0] = True
        ok = core(o2, None, " [m]")
        QUIET[0] = False; del FAILS[n0:]
        check(not ok, "С8 (%s): ловиться" % name)
    mut("без інтервалу стабільного «закрито»", "((now - s->t) >= TONE_REPLY_RECLOSE_MS)", "(1)")
    mut("без скидання відліку", "s->t = now;   /* R141: відлік «закрито без перерви» -- спочатку */", ";")
    mut("несуча не враховується", "rxOpen = true;\n\t}", "}")
    mut("«Одразу» чекає закриття", "else if ((rxOpen == false) || (cfg->start == TONE_REPLY_START_NOW))", "else if (rxOpen == false)")
    mut("нове відкриття в затримці перезапускає", "else if (rxOpen && (cfg->start != TONE_REPLY_START_NOW))", "else if (rxOpen)")
    mut("біт 1 не читається", "c->start = (((raw->flags & TONE_REPLY_FLAG_IMMEDIATE) != 0U) ? TONE_REPLY_START_NOW : TONE_REPLY_START_END);", ";")
    mut("GREEN без порівняння «Старт»", "(s_trCfg.start == s_trSaved.start) && ", "")
    return finish()


def finish():
    print("test_r141tonestart: ПРОВАЛІВ: %d (з %d перевірок)" % (len(FAILS), N[0]))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
