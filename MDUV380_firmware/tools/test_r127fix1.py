#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r127fix1.py -- R127-FIX1: DMR-маяк на ретрансляторі -- «ARS: чекає» назавжди, хибний «звіт після PTT», рядок діагностики.

СПРАВЖНІ functions/dmr_pos.c і dmr_pos_pdu.c, гарнес і стаби -- з tools/test_r127dmrpos.py (модель часу 100 мс на тік). Сценарії:
  Ф1  ретранслятор (RX != TX), приймач сам перемикає TS (захоплення TS чужого виклику) і CC (проба CC) -- сесія НЕ скидається:
      6 спроб ARS без відповіді -> «нема відп.» (~17 хв), далі ОДИН запасний звіт (R130-EVBCN: за подією «зміна каналу», розкладу нема)
  Ф2  шлях даних зайнятий ПОСТІЙНО -> ARS не йде, але кожне вікно спроби (30 с … 8 хв, 60 с) рахується невдачею: «нема відп.», невдач 6, причина «зайн.»;
      канал звільнився -> запасний звіт іде (один, R130-EVBCN)
  Ф3  зайнято періодично (25 с з 30 с) -> ARS зрештою йде у вільні проміжки; повтори й «нема відп.» настають; запасний іде
  Ф4  dmrSmsSendUdp постійно падає (-2) -> «помил.2», невдачі ростуть, «нема відп.»; помилки зникли -> запасний іде
  Ф5  хвіст власної передачі даних (передача без екрана передачі) -- звіту «після PTT» нема; справжній голос (екран передачі) -- один звіт ~2 с після,
      повторне PTT у межах інтервалу -- нема
  Ф6  остання відповідь: від чужого ID -- з позначкою «відкинуто»; від сервера -- без; типи ACK / відмова / Query / LRRP / інше
  Ф7  лічильники насичуються на 255 (без переповнення в 0); R130-EVBCN: невдачі -- з повторів Immediate під помилкою постановки (розкладу нема)
  Ф8  у каналі чути голос -- пакет чекає, причина «голос»
Мутанти: без межі відкладення ARS; хеш каналу з живого TS приймача; голос за «чергою даних»; діагностика лише прийнятих; без насичення;
без затримки на чужий голос; тиша для маяка за будь-яким data-sync burst-ом (dmr_sms.c, через tests/test_dmr_pos_rx.c).
"""
import os
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_r127dmrpos as base   # noqa: E402

FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


MAIN = r'''
static void dg(const char *tag)
{
	uint8_t tx, fail, why, rxk; uint32_t peer;
	dmrPosDiag(&tx, &fail, &why, &rxk, &peer);
	printf("DG %s t=%u tx=%u fail=%u why=%u err=%u rx=%u drop=%u peer=%u ars=%u req=%u\n", tag, (unsigned)W_now, tx, fail, why & 0x0F, why >> 4,
	       rxk & 0x7F, (rxk & 0x80) ? 1 : 0, (unsigned)peer, dmrPosArsState(), dmrPosReqState());
}

int main(int argc, char **argv)
{
	const char *s = (argc > 1) ? argv[1] : "";
	setvbuf(stdout, NULL, _IONBF, 0);
	W_ch.rxFreq = 43842500; W_ch.txFreq = 43082500; W_ch.txColor = 1;   /* ретранслятор: рознесення -7,6 МГц */

	if (!strcmp(s, "F1")) {
		enable(0);
		for (int i = 0; i < 300; i++) { W_ts = (i % 3 == 0) ? 2 : 1; W_cc = (i % 5 == 0) ? 3 : 1; W_freq = W_ch.rxFreq; run(7000); }   /* 35 хв: TS/CC приймача стрибають */
		dg("end");
	}
	else if (!strcmp(s, "F2")) {
		enable(0); W_busy = 1; run(20UL * 60000UL); dg("busy"); printf("MARK free t=%u\n", (unsigned)W_now); W_busy = 0; run(12UL * 60000UL); dg("end");
	}
	else if (!strcmp(s, "F3")) {
		enable(0);
		for (int i = 0; i < 70; i++) { W_busy = 1; run(25000); W_busy = 0; run(5000); }   /* 35 хв */
		dg("end");
	}
	else if (!strcmp(s, "F4")) {
		enable(0); W_sendRet = -2; run(20UL * 60000UL); dg("err"); printf("MARK ok t=%u\n", (unsigned)W_now); W_sendRet = 0; run(12UL * 60000UL); dg("end");
	}
	else if (!strcmp(s, "F5")) {
		enable(1); registered(); run(4500); rx(4001, "090B22047FFFFFFF5434319C10"); run(30000);   /* сервер 3600 с: звіти раз на годину */
		run(15UL * 60000UL);
		printf("MARK tail t=%u\n", (unsigned)W_now);
		for (int k = 0; k < 5; k++) { trxTransmissionEnabled = 1; W_dataTx = 0; run(300); trxTransmissionEnabled = 0; run(20000); }   /* хвости передачі даних */
		printf("MARK voice t=%u\n", (unsigned)W_now); voice(3000); run(10000);
		printf("MARK voice2 t=%u\n", (unsigned)W_now); run(60000); voice(3000); run(10000);
		printf("MARK end t=%u\n", (unsigned)W_now); dg("end");
	}
	else if (!strcmp(s, "F6")) {
		enable(1); run(30000);
		rxFrom(2550314U, 4005, "0002BF01"); dg("foreign_ack");
		rxFrom(255999U, 4005, "0002BF01"); dg("server_ack");
		rxFrom(255999U, 4005, "0002FF00"); dg("refused");
		rxFrom(255999U, 4005, "000174"); dg("query");
		rxFrom(255999U, 4001, "090C22047FFFFFFF54625734313C"); dg("lrrp");
		rxFrom(255999U, 4001, "0D0122"); dg("other");
		W_ch.aes = 3; run(1000); rxFrom(255999U, 4001, "090C22047FFFFFFF54625734313C"); dg("paused");
	}
	else if (!strcmp(s, "F7")) {
		enable(0); registered(); run(4500);
		for (int i = 0; i < 300; i++) { rx(4001, "050822047FFFFFFF5152"); run(10500); }
		dg("tx");
		W_sendRet = -5; rx(4001, "050822047FFFFFFF5152"); run(300UL * 60000UL); dg("fail");   /* R130-EVBCN: Immediate повторюється кожні 60 с після помилки */
	}
	else if (!strcmp(s, "F8")) {
		enable(1); W_amp = 1; run(60000); dg("voice"); printf("MARK quiet t=%u\n", (unsigned)W_now); W_amp = 0; run(1000); dg("end");
	}
	return 0;
}
'''
HARNESS = base.HARNESS[:base.HARNESS.index("int main(int argc, char **argv)")] + MAIN


def dgs(other):
    r = {}
    for l in other:
        p = l.split()
        if p and p[0] == "DG":
            r[p[1]] = {kv.split("=")[0]: int(kv.split("=")[1]) for kv in p[2:]}
    return r


ARS_INIT = base.ARS_INIT
FB = "0D17220400000001"


def scenarios(b, report=True):
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)

    # Ф1
    tx, rx, mk, st, other = b.run("F1")
    d = dgs(other)
    a = [x for x in tx if x[1] == 4005]
    gaps = [round((a[i + 1][0] - a[i][0]) / 1000) for i in range(len(a) - 1)]
    ok(len(a) == 6 and gaps == [30, 60, 120, 240, 480], "Ф1: ретранслятор, TS/CC приймача стрибають -- сесія не скидається: 6 ARS, повтори 30 с…8 хв (%s)" % gaps)
    ok(d.get("end", {}).get("ars") == 3, "Ф1: «нема відп.» (%s)" % d.get("end"))
    fb = [x for x in tx if x[2].startswith(FB)]
    ok(len(fb) == 1 and fb[0][0] > a[-1][0] + 59000, "Ф1: після «нема відп.» -- один запасний (R130-EVBCN: за інтервалом -- нема) (%s)" % [x[0] for x in fb])

    # Ф2
    tx, rx, mk, st, other = b.run("F2")
    d = dgs(other)
    ok(not [x for x in tx if x[0] < mk["free"]], "Ф2: поки зайнято -- нічого")
    ok(d.get("busy", {}).get("ars") == 3 and d["busy"].get("fail") == 6 and d["busy"].get("why") == 1,
       "Ф2: постійно зайнято -> «нема відп.», невдач 6, причина «зайн.» (%s)" % d.get("busy"))
    fb = [x for x in tx if x[0] >= mk["free"] and x[2].startswith(FB)]
    ok(len(fb) == 1 and fb[0][0] - mk["free"] <= 1000, "Ф2: канал звільнився -> один запасний одразу, далі за інтервалом -- нема (R130-EVBCN) (%s)" % [x[0] - mk["free"] for x in fb])
    ok(not [x for x in tx if x[1] == 4005], "Ф2: після «нема відп.» ARS більше не шлемо (до зміни каналу)")

    # Ф3
    tx, rx, mk, st, other = b.run("F3")
    d = dgs(other)
    a = [x for x in tx if x[1] == 4005]
    ok(len(a) == 6, "Ф3: зайнято 25 с з 30 -- ARS зрештою йде у вільні проміжки, усі 6 спроб (%d)" % len(a))
    ok(d.get("end", {}).get("ars") == 3 and len([x for x in tx if x[2].startswith(FB)]) == 1, "Ф3: «нема відп.» і один запасний звіт (R130-EVBCN) (%s)" % d.get("end"))

    # Ф4
    tx, rx, mk, st, other = b.run("F4")
    d = dgs(other)
    e = d.get("err", {})
    ok(e.get("ars") == 3 and e.get("why") == 5 and e.get("err") == 2 and e.get("fail", 0) >= 6 and e.get("tx") == 0,
       "Ф4: dmrSmsSendUdp -> -2: «помил.2», невдачі ростуть, «нема відп.» (%s)" % e)
    fb = [x for x in tx if x[0] >= mk["ok"] and x[2].startswith(FB)]
    ok(len(fb) == 1 and fb[0][0] - mk["ok"] <= 61000, "Ф4: помилки зникли -> один запасний іде (R130-EVBCN) (%s)" % [x[0] - mk["ok"] for x in fb])

    # Ф5
    tx, rx, mk, st, other = b.run("F5")
    rep = [x for x in tx if x[2].startswith("0D")]
    tail = [x for x in rep if mk["tail"] <= x[0] < mk["voice"]]
    ok(len(tail) == 0, "Ф5: хвости власної передачі даних -- звіту «після PTT» нема (%d)" % len(tail))
    v1 = [x for x in rep if mk["voice"] <= x[0] < mk["voice2"]]
    ok(len(v1) == 1 and 4900 <= v1[0][0] - mk["voice"] <= 6000, "Ф5: справжній голос (екран передачі) 3 с -> один звіт ~2 с після спаду (%s)" %
       [x[0] - mk["voice"] for x in v1])
    v2 = [x for x in rep if x[0] >= mk["voice2"]]
    ok(len(v2) == 0, "Ф5: повторне PTT за 1 хв -- нема (%d)" % len(v2))

    # Ф6
    tx, rx, mk, st, other = b.run("F6")
    d = dgs(other)
    ok(d.get("foreign_ack", {}).get("peer") == 2550314 and d["foreign_ack"].get("rx") == 1 and d["foreign_ack"].get("drop") == 1,
       "Ф6: ACK від чужого ID 2550314 -- у діагностиці, «відкинуто» (%s)" % d.get("foreign_ack"))
    ok(d.get("server_ack", {}).get("peer") == 255999 and d["server_ack"].get("rx") == 1 and d["server_ack"].get("drop") == 0 and d["server_ack"].get("ars") == 2,
       "Ф6: ACK від 255999 -- прийнято, зареєстр. (%s)" % d.get("server_ack"))
    ok(d.get("refused", {}).get("rx") == 2 and d.get("query", {}).get("rx") == 3 and d.get("lrrp", {}).get("rx") == 4 and d.get("other", {}).get("rx") == 5,
       "Ф6: типи відмова / Query / LRRP / інше")
    ok(d.get("paused", {}).get("drop") == 1 and d["paused"].get("rx") == 4, "Ф6: служба на паузі (AES) -- запит у діагностиці як відкинутий")

    # Ф7
    tx, rx, mk, st, other = b.run("F7")
    d = dgs(other)
    ok(d.get("tx", {}).get("tx") == 255, "Ф7: «відпр.» насичується на 255 (%s)" % d.get("tx"))
    ok(d.get("fail", {}).get("fail") == 255 and d["fail"].get("tx") == 255, "Ф7: «невдач» насичується на 255 (%s)" % d.get("fail"))

    # Ф8
    tx, rx, mk, st, other = b.run("F8")
    d = dgs(other)
    ok(not [x for x in tx if x[0] < mk["quiet"]] and d.get("voice", {}).get("why") == 2, "Ф8: у каналі чути голос -- ARS чекає, причина «голос» (%s)" % d.get("voice"))
    ok(len([x for x in tx if x[0] >= mk["quiet"] and x[1] == 4005]) == 1, "Ф8: голос стих -- ARS пішла")
    return bad


MUTANTS = [
    ("без межі відкладення ARS (лічильник повторів «замерзає»)",
     "if (((s_pend & PD_ARS) != 0U) && ((s_st & ST_ARS_SENT) == 0U) && timeReached(now, s_tArs + arsWaitMs(s_try)))",
     "if (0)"),
    ("хеш каналу з живого TS приймача",
     "h = (h * 31U) ^ ((uint32_t)currentChannelData->txColor << 4) ^ (uint32_t)codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TIMESLOT_TWO);",
     "h = (h * 31U) ^ ((uint32_t)currentChannelData->txColor << 4) ^ (uint32_t)trxGetDMRTimeSlot();"),
    ("голос = «черга даних порожня» (як R127)",
     "if (trxTransmissionEnabled && (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN))",
     "if (trxTransmissionEnabled && (dmrDataTxActive() == 0) && (dmrDataTxBusy() == 0))"),
    ("діагностика лише прийнятих",
     "s_dgRx = (uint8_t)(kind | ((((s_st & ST_ACTIVE) == 0U) || (peer != s_cfgServer)) ? DMR_POS_RX_DROPPED : 0U));",
     "if ((s_st & ST_ACTIVE) && (peer == s_cfgServer)) { s_dgRx = kind; } else { s_dgPeer = 0U; }"),
    ("без насичення лічильника передач", "if (s_dgTx < 255U) { s_dgTx++; }", "s_dgTx++;"),
    ("без насичення лічильника невдач", "if (s_dgFail < 255U) { s_dgFail++; }", "s_dgFail++;"),
    ("без затримки на чужий голос", "if ((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) != 0U)       { return DMR_POS_WHY_VOICE; }", ""),
]


def main():
    print("test_r127fix1:")
    if not base.HAVE_GCC:
        print("ПРОПУСК: нема gcc")
        FAILS.append("нема gcc")
    else:
        b = base.Build(tag="справжній", harness=HARNESS)
        check(b.ok, "гарнес R127-FIX1 зібрано (СПРАВЖНІ dmr_pos.c, dmr_pos_pdu.c)")
        if b.ok:
            try:
                scenarios(b, report=True)
            except (IndexError, KeyError, ValueError) as e:
                import traceback
                traceback.print_exc()
                check(False, "сценарій обірвався: %r" % e)
        b.close()

        pos0 = base.rd(os.path.join(base.SRC, "functions", "dmr_pos.c"))
        for name, a, z in MUTANTS:
            check(pos0.count(a) == 1, "мутант «%s»: місце знайдено" % name)
            mb = base.Build(pos_c=pos0.replace(a, z), tag=name, harness=HARNESS)
            check(mb.ok, "мутант «%s»: зібрався" % name)
            try:
                caught = mb.ok and bool(scenarios(mb, report=False))
            except (IndexError, KeyError, ValueError):
                caught = True
            mb.close()
            check(caught, "мутант dmr_pos.c «%s» ловиться" % name)

        sms0 = base.rd(os.path.join(base.SRC, "functions", "dmr_sms.c"))
        a = "	uint32_t quiet = (uint32_t)(ticksGetMillis() - s_posLastDataMs);"
        check(sms0.count(a) == 1, "мутант dmr_sms.c «тиша маяка за будь-яким data-sync burst-ом»: місце знайдено")
        r = base.run_rx_ctest(sms0.replace(a, "	uint32_t quiet = (uint32_t)(ticksGetMillis() - s_lastRxBurstMs);"))
        check(r is False, "мутант dmr_sms.c «тиша маяка за будь-яким data-sync burst-ом» ловиться test_dmr_pos_rx (%s)" % r)

    # статично: рядки діагностики в меню й мовному файлі (cp1251), ширина <= 18
    menu = base.rd(os.path.join(base.SRC, "user_interface", "menuAprsSettings.c"))
    check("AS_D_DTX, AS_D_WHY, AS_D_RX" in menu, "меню: три рядки діагностики в групі «DMR-маяк» (R127-FIX2 додав ще три після них)")
    ua = open(os.path.join(base.INC, "user_interface", "languages", "aprsmode_ua.h"), "rb").read().decode("cp1251")
    import re
    v = dict(re.findall(r'#define (DPOS_\w+)\s+"([^"]*)"', ua))
    worst = [
        v["DPOS_L_DTX"] + ":" + (v["DPOS_V_DTX_FMT"] % (255, 255)),
        v["DPOS_L_WHY"] + ":" + (v["DPOS_V_WHY_ERR_FMT"] % 15),
        v["DPOS_L_WHY"] + ":" + v["DPOS_V_WHY_TX"],
        v["DPOS_L_RX"] + ":" + (v["DPOS_V_RX_FMT"].replace("%lu", "%u") % (16777215, v["DPOS_V_RX_LRRP"], v["DPOS_V_RX_DROPPED"])),
        v["DPOS_L_RX"] + ":" + (v["DPOS_V_RX_FMT"].replace("%lu", "%u") % (16777215, v["DPOS_V_RX_OTHER"], v["DPOS_V_RX_DROPPED"])),
    ]
    check(all(len(w) <= 18 for w in worst), "рядки діагностики (найгірші) <= 18 стовпців: %s" % [(w, len(w)) for w in worst])

    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    if FAILS:
        print("ПРОВАЛ")
        sys.exit(1)
    print("OK")


if __name__ == "__main__":
    main()
