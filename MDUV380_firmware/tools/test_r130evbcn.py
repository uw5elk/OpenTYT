#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r130evbcn.py -- R130-EVBCN: DMR-маяк лише за подією (PTT / зміна каналу / зміна TG), TG у рядку QSY FM APRS, зміна TG скидає інтервал.

Справжній код, мутанти на кожен пункт брифа:
 DMR-маяк (СПРАВЖНІ dmr_pos.c, dmr_pos_pdu.c, tg_watch.h; гарнес і стаби -- з test_r127dmrpos, модель часу 100 мс на тік):
  Е1  Triggered 60 с від BM -> 0B..38; один звіт після реєстрації (старт = зміна каналу); далі 1 год без PTT -- жодного 0D/07, лише ARS Refresh
  Е2  PTT -> звіт ~2 с після спаду; друге PTT у межах 15 хв -- нема
  Е3  зміна каналу -> ARS + один звіт (id BM); без запиту -- один запасний через 60 с після ACK; далі тиша
  Е4  ARS «нема відп.» -> один запасний 0D id 00000001, далі тиша
  Е5  зміна TG (стабільна 2 с) -> наступний PTT дає звіт одразу (у межах 15 хв), ARS не повторюється
  Е6  TG змінився й повернувся за < 2 с -- нічого; TG змінився лише на час передачі -- нічого
  Е7  «Після PTT = Ні» -> PTT звіту не дає, зміна каналу -- дає
  Е8  Immediate -> 07 одразу
  Е9  типовий інтервал 15 хв; збережений індекс читається як був
  Е10 рядок «Звіт»: після ARS / PTT за N хв / подія / чекає PTT / лише канал / вимк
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
Мутанти: періодичний звіт за запитом сервера; запасний за розкладом; зміна TG перереєстровує ARS; TG в аналоговому QSY; TG при приватному
виклику; обрізається QSY замість коментаря; подія без 2-с стабільності; на TG -- весь aprsBeaconingResetTimers().
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_r127dmrpos as base   # noqa: E402

FW = base.FW
ROOT = base.ROOT
SRC = base.SRC
INC = base.INC
FAILS = []
N = [0]
BASE_COMMIT = "aacf021"   # R127-FIX3 + OPT1: aprs.c до R130


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p):
    return base.rd(p)


# ------------------------------------------------------------------------------------------------------------------------------------
# 1. DMR-маяк: модель часу
# ------------------------------------------------------------------------------------------------------------------------------------

MAIN = r'''
static void ev(const char *tag)
{
	uint8_t m = 0;
	uint8_t e = dmrPosEvtState(&m);
	printf("EV %s t=%u e=%u m=%u\n", tag, (unsigned)W_now, e, m);
}
static void enableF(uint8_t flags, uint8_t intIdx)
{
	uint8_t raw[8];
	dmrPosCfgBuild(raw, flags, intIdx, 255999U);
	memcpy(W_blk, raw, 8); W_blkValid = 1;
}
/* реєстрація + Triggered 60 с від BM */
static void regTrig(void)
{
	registered(); run(4500); rx(4001, "090C22047FFFFFFF54625734313C");
}

int main(int argc, char **argv)
{
	const char *s = (argc > 1) ? argv[1] : "";
	setvbuf(stdout, NULL, _IONBF, 0);

	if (!strcmp(s, "E1")) { enable(2); regTrig(); printf("MARK reg t=%u\n", (unsigned)W_now); run(60000); { int n0 = nTx; for (int i = 0; i < 40 * 600 && nTx == n0; i++) run(100); } run(4000); rx(4005, "0002BF02"); run(29UL * 60000UL); printf("MARK hour t=%u\n", (unsigned)W_now); st("end"); }
	else if (!strcmp(s, "E2")) {
		enable(2); regTrig(); run(16UL * 60000UL);
		printf("MARK ptt1 t=%u\n", (unsigned)W_now); voice(3000); run(10000);
		printf("MARK ptt2 t=%u\n", (unsigned)W_now); run(60000); voice(3000); run(10000);
		printf("MARK end t=%u\n", (unsigned)W_now);
	}
	else if (!strcmp(s, "E3")) {
		enable(2); regTrig(); run(20UL * 60000UL);
		printf("MARK ch t=%u\n", (unsigned)W_now); W_ch.rxFreq = W_ch.txFreq = 43850000; run(8000);
		rx(4005, "0002BF01"); run(5000); rx(4001, "090C22047FFFFFFF54625734313C"); run(30000);
		printf("MARK ch2 t=%u\n", (unsigned)W_now); W_ch.rxFreq = W_ch.txFreq = 43862500; run(8000);
		rx(4005, "0002BF01"); printf("MARK ack2 t=%u\n", (unsigned)W_now); run(30UL * 60000UL); st("end");
	}
	else if (!strcmp(s, "E4")) { enable(2); run(20UL * 60000UL); printf("MARK noresp t=%u\n", (unsigned)W_now); st("noresp"); run(40UL * 60000UL); st("end"); }
	else if (!strcmp(s, "E5")) {
		enable(2); regTrig(); run(2UL * 60000UL);
		printf("MARK tg t=%u\n", (unsigned)W_now); trxTalkGroupOrPcId = 9; run(1900); ev("tg19"); run(300); ev("tg22");
		run(3000); printf("MARK ptt t=%u\n", (unsigned)W_now); voice(3000); run(10000);
		printf("MARK ptt2 t=%u\n", (unsigned)W_now); voice(3000); run(10000);
		printf("MARK end t=%u\n", (unsigned)W_now); run(60000);
	}
	else if (!strcmp(s, "E6")) {
		enable(2); regTrig(); run(2UL * 60000UL);
		printf("MARK flap t=%u\n", (unsigned)W_now); trxTalkGroupOrPcId = 9; run(1500); trxTalkGroupOrPcId = 2551; run(3000); ev("flap");
		voice(3000); run(10000);
		printf("MARK txtg t=%u\n", (unsigned)W_now);
		{ int m = W_menu; W_menu = UI_TX_SCREEN; trxTransmissionEnabled = 1; trxTalkGroupOrPcId = 91; run(5000); trxTalkGroupOrPcId = 2551; run(500); trxTransmissionEnabled = 0; W_menu = m; }
		run(5000); ev("txtg"); voice(3000); run(10000);
		printf("MARK end t=%u\n", (unsigned)W_now);
	}
	else if (!strcmp(s, "E7")) {
		enableF(DMR_POS_CFG_F_ENABLED, 2); regTrig(); run(20UL * 60000UL);
		printf("MARK ptt t=%u\n", (unsigned)W_now); voice(3000); run(10000); ev("noptt");
		printf("MARK ch t=%u\n", (unsigned)W_now); W_ch.rxFreq = W_ch.txFreq = 43850000; run(8000);
		rx(4005, "0002BF01"); run(5000); rx(4001, "090C22047FFFFFFF54625734313C"); run(30000); printf("MARK end t=%u\n", (unsigned)W_now);
	}
	else if (!strcmp(s, "E8")) { enable(2); regTrig(); run(2UL * 60000UL); printf("MARK imm t=%u\n", (unsigned)W_now); rx(4001, "050822047FFFFFFF5152"); run(20000); }
	else if (!strcmp(s, "E9")) {
		uint8_t f, i; uint32_t sv;
		uint8_t old[8] = { 1, 3, 1, 0, 0x7F, 0xE7, 0x03, 0 };
		dmrPosCfgParse(NULL, 0, &f, &i, &sv); printf("CFG none %u %u\n", i, (unsigned)dmrPosIntervalMin(i));
		dmrPosCfgParse(old, 1, &f, &i, &sv); printf("CFG old %u %u\n", i, (unsigned)dmrPosIntervalMin(i));
	}
	else if (!strcmp(s, "E10")) {
		enable(2); run(1000); ev("start"); regTrig(); run(30000); ev("rep");
		trxTalkGroupOrPcId = 9; run(3000); ev("tg");
		voice(3000); run(10000); ev("ptt");
		run(15UL * 60000UL); ev("ready");
		{ uint8_t fl = dmrPosGetFlags(); dmrPosSetFlags((uint8_t)(fl & ~DMR_POS_CFG_F_AFTER_PTT)); }
		run(1000); ev("noptt");
		W_ch.aes = 3; run(1000); ev("off");
	}
	return 0;
}
'''
HARNESS = base.HARNESS[:base.HARNESS.index("int main(int argc, char **argv)")] + MAIN


def evs(other):
    r = {}
    for l in other:
        p = l.split()
        if p and p[0] == "EV":
            r[p[1]] = {kv.split("=")[0]: int(kv.split("=")[1]) for kv in p[2:]}
    return r


def cfgs(other):
    return {" ".join(l.split()[:2]): l.split()[2:] for l in other if l.startswith("CFG ")}


REP = "0D"          # звіт (Triggered / запасний)
IMM = "07"
BMID = "0D1722047FFFFFFF34"
FBID = "0D17220400000001"


def lr(tx, prefix=""):
    return [x for x in tx if x[1] == 4001 and x[2].startswith(prefix)]


def dmr_scenarios(b, report=True):
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)

    # Е1
    tx, rx, mk, st, _ = b.run("E1")
    ans = lr(tx, "0B0722047FFFFFFF38")
    reps = lr(tx, REP)
    ok(len(ans) == 1, "Е1: Triggered 60 с -> одна відповідь 0B..38 (%d)" % len(ans))
    ok(len(reps) == 1 and reps[0][2].startswith(BMID) and reps[0][0] - ans[0][0] <= 10200,
       "Е1: один звіт після реєстрації (старт = зміна каналу) з id BM (%s)" % [(x[0], x[2][:18]) for x in reps])
    after = [x for x in tx if x[0] > reps[0][0] and x[0] <= mk["hour"]] if reps else []
    ok(not [x for x in after if x[1] == 4001], "Е1: за годину без PTT -- жодного 0D/07/0B (%s)" % [(x[0], x[2][:4]) for x in after if x[1] == 4001][:5])
    ars_after = [x for x in after if x[1] == 4005]
    ok(len(ars_after) >= 1 and all(x[2] == base.ARS_REFR for x in ars_after), "Е1: без PTT ідуть лише ARS Refresh (%s)" % [(x[0], x[2][4:8]) for x in ars_after])
    ok(st.get("end", {}).get("req") == 1 and st["end"].get("srv") == 60, "Е1: «Запит BM: є (60 с)» -- лише діагностика (%s)" % st.get("end"))

    # Е2
    tx, rx, mk, st, _ = b.run("E2")
    reps = lr(tx, REP)
    p1 = [x for x in reps if mk["ptt1"] <= x[0] < mk["ptt2"]]
    ok(len(p1) == 1 and 4900 <= p1[0][0] - mk["ptt1"] <= 6000 and p1[0][2].startswith(BMID),
       "Е2: PTT (16 хв від звіту) -> звіт ~2 с після спаду, id BM (%s)" % [x[0] - mk["ptt1"] for x in p1])
    p2 = [x for x in reps if x[0] >= mk["ptt2"]]
    ok(len(p2) == 0, "Е2: друге PTT за 1 хв (у межах 15 хв) -- нема (%d)" % len(p2))

    # Е3
    tx, rx, mk, st, _ = b.run("E3")
    a1 = [x for x in tx if x[1] == 4005 and mk["ch"] <= x[0] < mk["ch2"]]
    r1 = [x for x in lr(tx, REP) if mk["ch"] <= x[0] < mk["ch2"]]
    ok(len(a1) == 1 and 5000 <= a1[0][0] - mk["ch"] <= 5200, "Е3: зміна каналу -> ARS через 5 с (%s)" % [x[0] - mk["ch"] for x in a1])
    ok(len(r1) == 1 and r1[0][2].startswith(BMID), "Е3: ... і один звіт без PTT (id BM) (%s)" % [(x[0], x[2][:18]) for x in r1])
    r2 = [x for x in lr(tx, REP) if x[0] >= mk["ch2"]]
    ok(len(r2) == 1 and r2[0][2].startswith(FBID) and 60000 <= r2[0][0] - mk["ack2"] <= 60200,
       "Е3: зміна каналу, запиту BM нема -> один запасний 0D id 00000001 через 60 с після ACK, далі 30 хв тиша (%s)" % [(x[0] - mk["ack2"], x[2][:16]) for x in r2])

    # Е4
    tx, rx, mk, st, _ = b.run("E4")
    fb = lr(tx, FBID)
    ok(st.get("noresp", {}).get("ars") == 3, "Е4: «нема відп.» (%s)" % st.get("noresp"))
    ok(len(fb) == 1, "Е4: «нема відп.» -> один запасний 0D id 00000001, за 40 хв більше нема (%s)" % [x[0] for x in fb])
    ok(len(lr(tx, REP)) == 1, "Е4: інших звітів нема")

    # Е5
    tx, rx, mk, st, other = b.run("E5")
    e = evs(other)
    ok(e.get("tg19", {}).get("e") != 3 and e.get("tg22", {}).get("e") == 3, "Е5: подія TG -- лише після 2 с стабільності (1,9 с: %s; 2,2 с: %s)" % (e.get("tg19"), e.get("tg22")))
    p = [x for x in lr(tx, REP) if mk["ptt"] <= x[0] < mk["ptt2"]]
    ok(len(p) == 1 and 4900 <= p[0][0] - mk["ptt"] <= 6000, "Е5: зміна TG -> наступний PTT (у межах 15 хв) дає звіт одразу (%s)" % [x[0] - mk["ptt"] for x in p])
    p2 = [x for x in lr(tx, REP) if x[0] >= mk["ptt2"]]
    ok(len(p2) == 0, "Е5: друге PTT після нього -- знову «не частіше» (%d)" % len(p2))
    ok(not [x for x in tx if x[1] == 4005 and x[0] >= mk["tg"]], "Е5: зміна TG ARS не повторює")

    # Е6
    tx, rx, mk, st, other = b.run("E6")
    e = evs(other)
    ok(e.get("flap", {}).get("e") == 5, "Е6: TG змінився й повернувся за 1,5 с -- події нема (%s)" % e.get("flap"))
    ok(not [x for x in lr(tx, REP) if mk["flap"] <= x[0] < mk["txtg"]], "Е6: ... PTT звіту не дає")
    ok(e.get("txtg", {}).get("e") == 5, "Е6: TG змінився лише на час передачі -- події нема (%s)" % e.get("txtg"))
    ok(not [x for x in lr(tx, REP) if x[0] >= mk["txtg"]], "Е6: ... PTT звіту не дає")

    # Е7
    tx, rx, mk, st, other = b.run("E7")
    e = evs(other)
    ok(not [x for x in lr(tx, REP) if mk["ptt"] <= x[0] < mk["ch"]], "Е7: «Після PTT = Ні» -- PTT звіту не дає")
    ok(e.get("noptt", {}).get("e") == 2, "Е7: рядок «Звіт: лише канал» (%s)" % e.get("noptt"))
    rc = [x for x in lr(tx, REP) if x[0] >= mk["ch"]]
    ok(len(rc) == 1, "Е7: зміна каналу -- один звіт (%d)" % len(rc))
    ok(len(lr(tx, REP)) == 2, "Е7: усього два звіти: старт і зміна каналу (%d)" % len(lr(tx, REP)))

    # Е8
    tx, rx, mk, st, _ = b.run("E8")
    im = [x for x in lr(tx, IMM) if x[0] >= mk["imm"]]
    ok(len(im) == 1 and im[0][0] - mk["imm"] <= 500 and im[0][2].startswith("071722047FFFFFFF34"), "Е8: Immediate -> 07 одразу (%s)" % [x[0] - mk["imm"] for x in im])

    # Е9
    tx, rx, mk, st, other = b.run("E9")
    c = cfgs(other)
    ok(c.get("CFG none") == ["2", "15"], "Е9: чисті налаштування -> «Не частіше» 15 хв (індекс 2) (%s)" % c.get("CFG none"))
    ok(c.get("CFG old") == ["1", "10"], "Е9: збережений індекс 1 (10 хв) читається як був (%s)" % c.get("CFG old"))

    # Е10
    tx, rx, mk, st, other = b.run("E10")
    e = evs(other)
    ok(e.get("start", {}).get("e") == 1, "Е10: до реєстрації -- «після ARS» (%s)" % e.get("start"))
    ok(e.get("rep", {}).get("e") == 5 and e["rep"].get("m") == 15, "Е10: після звіту -- «PTT за 15 хв» (%s)" % e.get("rep"))
    ok(e.get("tg", {}).get("e") == 3, "Е10: після зміни TG -- «подія» (%s)" % e.get("tg"))
    ok(e.get("ptt", {}).get("e") == 5, "Е10: PTT дав звіт -- знову «PTT за N хв» (%s)" % e.get("ptt"))
    ok(e.get("ready", {}).get("e") == 4, "Е10: через 15 хв -- «чекає PTT» (%s)" % e.get("ready"))
    ok(e.get("noptt", {}).get("e") == 2, "Е10: «Після PTT = Ні» -- «лише канал» (%s)" % e.get("noptt"))
    ok(e.get("off", {}).get("e") == 0, "Е10: служба на паузі -- «-» (%s)" % e.get("off"))
    return bad


# ------------------------------------------------------------------------------------------------------------------------------------
# 2. tg_watch.h окремо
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
}


def nocom(t):
    """Текст C без коментарів (рядки зберігаються)."""
    return re.sub(r"/\*.*?\*/", lambda m_: "\n" * m_.group(0).count("\n"), re.sub(r"//[^\n]*", "", t), flags=re.S)


def static_checks():
    pos = nocom(rd(os.path.join(SRC, "functions", "dmr_pos.c")))
    check("reportIntMs" not in pos, "Ст1: dmr_pos.c -- reportIntMs() (розклад звітів) прибрано")
    check("s_srvIntS * 1000U" not in pos, "Ст2: інтервал сервера більше не планує звітів")
    blk = pos[pos.index("if (tgWatchStep(&s_tgw"):]
    blk = blk[:blk.index("}") + 1]
    check("PD_ARS" not in blk and "s_chHash" not in blk and "ST_EVENT" in blk, "Ст3: зміна TG -- лише ST_EVENT (без ARS, без channelHash)")
    ch = func(pos, "static uint32_t channelHash(void)")
    check("trxTalkGroupOrPcId" not in ch, "Ст4: TG не входить у channelHash")
    h = rd(os.path.join(INC, "functions", "dmr_pos.h"))
    check("#define DMR_POS_INT_DEFAULT      2U" in h and "#define DMR_POS_CFG_VERSION      1U" in h and "#define DMR_POS_CFG_LEN          8" in h,
          "Ст5: типовий індекс 2 (15 хв); формат блока 21 (версія 1, 8 Б) не змінено")
    ua = open(os.path.join(INC, "user_interface", "languages", "aprsmode_ua.h"), "rb").read().decode("cp1251")
    v = dict(re.findall(r'#define (DPOS_\w+)\s+"([^"]*)"', ua))
    rows = [v["DPOS_L_INT"] + ":60 хв"] + [v["DPOS_L_EVT"] + ":" + v[k] for k in ("DPOS_V_EVT_CHG", "DPOS_V_EVT_NOPTT", "DPOS_V_EVT_EVENT", "DPOS_V_EVT_READY")]
    rows.append(v["DPOS_L_EVT"] + ":" + (v["DPOS_V_EVT_WAIT"] % 60))
    check(all(len(r) <= 18 for r in rows), "Ст6: рядки «Не частіше» / «Звіт» <= 18 стовпців: %s" % [(r, len(r)) for r in rows if len(r) > 18])
    check(v.get("DPOS_L_INT") == "Не частіше", "Ст7: підпис «Інтервал» -> «Не частіше»")
    menu = rd(os.path.join(SRC, "user_interface", "menuAprsSettings.c"))
    check("case AS_D_INT: return DPOS_L_INT;" in menu and "APRSM_L_BINT" in menu, "Ст8: «Не частіше» лише для DMR-маяка; «Інтервал» FM APRS -- як був")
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
    testing = rd(os.path.join(ROOT, "TESTING.md"))
    check(all(("EB%d" % k) in testing for k in range(1, 9)), "Ст14: TESTING.md -- блок EB1-EB8")
    check("Звіт іде **лише за подією**" in usage and "TG2551" in usage, "Ст15: USAGE -- маяк за подією, TG у QSY")
    rt_sh = rd(os.path.join(FW, "tests", "run_tests.sh"))
    check(" test_r130evbcn" in rt_sh, "Ст16: test_r130evbcn у tests/run_tests.sh")


# ------------------------------------------------------------------------------------------------------------------------------------
# 6. мутанти
# ------------------------------------------------------------------------------------------------------------------------------------

MUT_POS = [
    ("періодичний звіт за запитом сервера не прибрано", [
        ("	return (((s_pend & PD_CHG) != 0U) && reportReady(now)) ? 1 : 0;",
         "	return ((((s_pend & PD_CHG) != 0U) || ((s_st & ST_TRIG) && timeReached(now, s_tRep + menuIntMs()))) && reportReady(now)) ? 1 : 0;"),
        ("		if ((s_pend & PD_CHG) && ready)\n",
         "		if ((s_st & ST_TRIG) && timeReached(now, s_tRep + menuIntMs())) { s_pend |= PD_CHG; }\n		if ((s_pend & PD_CHG) && ready)\n")]),
    ("запасний за розкладом не прибрано", [
        ("	return (((s_pend & PD_CHG) != 0U) && reportReady(now)) ? 1 : 0;",
         "	return ((((s_pend & PD_CHG) != 0U) || (fallbackActive(now) && timeReached(now, s_tRep + menuIntMs()))) && reportReady(now)) ? 1 : 0;"),
        ("		if ((s_pend & PD_CHG) && ready)\n",
         "		if (fallbackActive(now) && timeReached(now, s_tRep + menuIntMs())) { s_pend |= PD_CHG; }\n		if ((s_pend & PD_CHG) && ready)\n")]),
    ("зміна TG перереєстровує ARS", [
        ("	{\n		s_st |= ST_EVENT;\n	}\n", "	{\n		s_st |= ST_EVENT;\n		s_pend |= PD_ARS; s_tArs = now;\n	}\n")]),
    ("зміна TG не дає події", [
        ("	{\n		s_st |= ST_EVENT;\n	}\n", "	{\n	}\n")]),
    ("після зміни каналу звіту нема", [
        ("	s_pend = (uint8_t)(PD_ARS | PD_CHG);", "	s_pend = (uint8_t)(PD_ARS);")]),
]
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
    if not base.HAVE_GCC:
        print("ПРОПУСК: gcc нема -- сценарії й мутанти не запускались")
        return finish()

    # tg_watch.h
    check(not tgw_checks(tgw_test([INC]), report=True), "tg_watch: усі перевірки")

    # DMR-маяк
    b = base.Build(tag="справжній", harness=HARNESS)
    check(b.ok, "гарнес R130 зібрано (СПРАВЖНІ dmr_pos.c, dmr_pos_pdu.c, tg_watch.h)")
    if b.ok:
        check("warning" not in b.warn, "гарнес без попереджень: %s" % b.warn[:500])
        try:
            dmr_scenarios(b, report=True)
        except (IndexError, KeyError, ValueError) as e:
            import traceback
            traceback.print_exc()
            check(False, "сценарій обірвався: %r" % e)
    b.close()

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

    # мутанти dmr_pos.c
    pos0 = rd(os.path.join(SRC, "functions", "dmr_pos.c"))
    for name, reps in MUT_POS:
        mut = pos0
        for a, z in reps:
            check(mut.count(a) == 1, "мутант «%s»: місце знайдено" % name)
            mut = mut.replace(a, z)
        mb = base.Build(pos_c=mut, tag=name, harness=HARNESS)
        check(mb.ok, "мутант «%s»: зібрався" % name)
        try:
            caught = mb.ok and bool(dmr_scenarios(mb, report=False))
        except (IndexError, KeyError, ValueError):
            caught = True
        mb.close()
        check(caught, "мутант dmr_pos.c «%s» ловиться" % name)

    # мутант tg_watch.h -- і в маяку, і в FM APRS, і окремим тестом
    tw0 = rd(os.path.join(INC, "functions", "tg_watch.h"))
    name, a, z = TGW_MUT
    check(tw0.count(a) == 1, "мутант «%s»: місце знайдено" % name)
    mi = tempfile.mkdtemp(prefix="r130tw_")
    os.makedirs(os.path.join(mi, "functions"))
    with open(os.path.join(mi, "functions", "tg_watch.h"), "w", encoding="utf-8") as f:
        f.write(tw0.replace(a, z))
    check(bool(tgw_checks(tgw_test([mi, INC]), report=False)), "мутант tg_watch.h «%s» ловиться тестом tg_watch" % name)
    saved = dict(base.STUBS)
    base.STUBS["functions/tg_watch.h"] = tw0.replace(a, z)
    mb = base.Build(tag=name, harness=HARNESS)
    base.STUBS.clear()
    base.STUBS.update(saved)
    try:
        caught = mb.ok and bool(dmr_scenarios(mb, report=False))
    except (IndexError, KeyError, ValueError):
        caught = True
    mb.close()
    check(caught, "мутант tg_watch.h «%s» ловиться сценаріями маяка" % name)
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
