#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r127fix3.py -- R127-FIX3: маяк завжди unconfirmed; ACK/NACK/SACK у відповідях; швидка квитанція на дані BM; таймслот каналу; «зайн.TS».

Справжній код, мутанти на кожен пункт:
 п.1/п.2 (dmr_sms.c, dmr_sms_pdu.c): tests/test_dmr_pos_rx.c п.8-9, 13-19 -- заголовок маяка `02 4x` при обох режимах SMS; клас Response за o9
         (еталони з заліза `00 08`, `00 48/49/4A`, SACK); «доставлено» лише на ACK з нашим N(S); NACK/SACK -> повтор 1 раз -> «не доставлено»;
         наша квитанція `01 40 04 BE D7 26 EA 29 00 08` на `43 4A 26 EA 29 04 BE D7 83 88`;
 п.3 (dmr_sms.c Idle, dmr_data.c без пробудження): test_dmr_pos_rx п.18 (Idle hang time не затримує квитанцію), tests/test_dmr_data_wake.c Е8-Е9
         (ретранслятор активний -- без HRC6000ForceDMRIdleForTx; запасний шлях через 300 мс);
 п.4 (dmr_data.c, dmr_pos.c): test_dmr_data_wake Е10 (TS на одну передачу і назад), гарнес служби Т3 (TS каналу, а не живий);
 п.5 (HR-C6000.c, dmr_pos.c): вирізана СПРАВЖНЯ hrc6000NoteTsActivity() (Idle не рахується, TS за timeCode, без синхронізації -- обидва);
         гарнес служби Т1-Т2 («зайн.TS», пауза >= 2 с, чужий TS не заважає).
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import test_r127dmrpos as base   # noqa: E402

FW = base.FW
SRC = base.SRC
INC = base.INC
TESTS = base.TESTS
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p):
    return base.rd(p)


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


FWI = ("-I{fw}/tools/hoststub -include {fw}/tools/hoststub/host_compat.h -I{fw} -I{fw}/Core/Inc -I{fw}/Drivers/CMSIS/Device/ST/STM32F4xx/Include "
       "-I{fw}/Drivers/CMSIS/Include -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc/Legacy "
       "-I{fw}/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc -I{fw}/Middlewares/ST/STM32_USB_Device_Library/Core/Inc "
       "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 -I{fw}/Middlewares/Third_Party/FreeRTOS/Source/include "
       "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F -I{fw}/USB_DEVICE/App -I{fw}/USB_DEVICE/Target "
       "-I{fw}/application/include").format(fw=FW).split()


def run_wake_ctest(data_c):
    """tests/test_dmr_data_wake.c із (мутованим) dmr_data.c, з DMR_POS (Е10) -> True пройшов / False / None не зібралось."""
    flags = ("-O2 -Wall -std=gnu11 -DENABLE_AES -DENABLE_DMR_DATA -DENABLE_CALL_REPLAY -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MDUV380 "
             "-DPLATFORM_VARIANT_UV380_PLUS_10W -DNDEBUG -DLANGUAGE_BUILD_UKRAINIAN -DDMR_DATA_HOST_TEST -DENABLE_APRS_RX -DENABLE_DMR_POS "
             "-Wno-unused-parameter -Wno-sign-compare -Wno-unused-function -Wno-unused-variable").split()
    with tempfile.TemporaryDirectory() as t:
        p = os.path.join(t, "dmr_data.c")
        with open(p, "w", encoding="utf-8") as f:
            f.write(data_c)
        exe = os.path.join(t, "x")
        r = subprocess.run(["gcc"] + flags + ["-I", INC, "-I", os.path.join(INC, "crypto")] + FWI +
                           [os.path.join(TESTS, "test_dmr_data_wake.c"), p, os.path.join(SRC, "functions", "rxPowerSaving.c"), "-o", exe],
                           capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stderr[-1500:])
            return None
        out = subprocess.run([exe], capture_output=True, text=True, timeout=120)
        return out.returncode == 0 and "Е10" in out.stdout


# ---- п.5: справжня hrc6000NoteTsActivity() з HR-C6000.c ----
NOTE_PROG = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#define SYNC_CLASS_DATA 2
#define TS_STABLE_THRESHOLD 4
#define DMR_MODE_DMO 0
#define DMR_MODE_RMO 1
static uint32_t W_now = 5000;
static uint32_t ticksGetMillis(void) { return W_now; }
static struct { int trxDMRModeRx; } W_dev = { DMR_MODE_RMO };
static struct { int trxDMRModeRx; } *currentRadioDevice = &W_dev;
static struct { volatile int timeCode; volatile int tsAgreed; } hrc = { 0, 6 };
@NOTE@
static void show(const char *tag) { printf("%s %u %u\n", tag, (unsigned)s_tsActMs0, (unsigned)s_tsActMs1); }
int main(void)
{
	W_now = 6000; hrc.timeCode = 1; hrc6000NoteTsActivity(SYNC_CLASS_DATA, 9); show("idle");          /* Idle -- не активність */
	W_now = 7000; hrc.timeCode = 1; hrc6000NoteTsActivity(1, 1); show("voice1");                     /* голос на TS2 (timeCode 1) */
	W_now = 8000; hrc.timeCode = 0; hrc6000NoteTsActivity(SYNC_CLASS_DATA, 3); show("csbk0");        /* CSBK на TS1 */
	W_now = 9000; hrc.tsAgreed = 2; hrc.timeCode = 1; hrc6000NoteTsActivity(SYNC_CLASS_DATA, 6); show("nosync"); /* без синхронізації -- обидва */
	W_now = 10000; hrc.tsAgreed = 6; W_dev.trxDMRModeRx = DMR_MODE_DMO; hrc6000NoteTsActivity(1, 1); show("dmo");  /* DMO -- обидва */
	return 0;
}
'''


def run_note(note_src):
    head = note_src[note_src.index("static volatile uint32_t s_tsActMs0;"):]
    head = head[:head.index("uint32_t HRC6000TsLastActivityMs(int ts)")]
    prog = NOTE_PROG.replace("@NOTE@", head)
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "n.c")
        with open(c, "w", encoding="utf-8") as f:
            f.write(prog)
        exe = os.path.join(t, "n")
        r = subprocess.run(["gcc", "-std=gnu11", "-w", c, "-o", exe], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stderr[-1200:])
            return None
        out = subprocess.run([exe], capture_output=True, text=True).stdout
    return {l.split()[0]: (int(l.split()[1]), int(l.split()[2])) for l in out.splitlines() if l.strip()}


def note_ok(d):
    return (d is not None and d["idle"] == (0, 0) and d["voice1"] == (0, 7000) and d["csbk0"] == (8000, 7000) and
            d["nosync"] == (9000, 9000) and d["dmo"] == (10000, 10000))


# ---- п.4/п.5: служба маяка (СПРАВЖНІ dmr_pos.c, dmr_pos_pdu.c; гарнес test_r127dmrpos) ----
MAIN = r'''
static void dg(const char *tag)
{
	uint8_t tx, fail, why, rxk; uint32_t peer;
	dmrPosDiag(&tx, &fail, &why, &rxk, &peer);
	printf("DG %s t=%u tx=%u why=%u setts=%d setn=%d\n", tag, (unsigned)W_now, tx, why & 0x0F, W_setTs, W_setTsN);
}

int main(int argc, char **argv)
{
	const char *s = (argc > 1) ? argv[1] : "";
	setvbuf(stdout, NULL, _IONBF, 0);
	W_ch.rxFreq = 43842500; W_ch.txFreq = 43082500; W_ch.txColor = 1;

	if (!strcmp(s, "T1")) {   /* чужий виклик на НАШОМУ TS (канал TS1, приймач на TS2) -- 40 с; маяк чекає, «зайн.TS»; після -- >= 2 с */
		W_ch.ts2 = 0; W_ts = 1; enable(0); W_now = 1000;
		for (int i = 0; i < 400; i++) { W_tsAct[0] = W_now; run(100); }
		dg("busy"); printf("MARK end t=%u\n", (unsigned)W_tsAct[0]); run(20000); dg("after");
	}
	else if (!strcmp(s, "T2")) {   /* чужий виклик на ІНШОМУ TS -- маяку не заважає */
		W_ch.ts2 = 0; W_ts = 1; enable(0); W_now = 1000;
		for (int i = 0; i < 400; i++) { W_tsAct[1] = W_now; run(100); }
		dg("other");
	}
	else if (!strcmp(s, "T3")) {   /* TS передачі -- з кодплага каналу (TS2), а живий TS приймача -- TS1 */
		W_ch.ts2 = 1; W_ts = 0; enable(0); W_now = 1000; run(20000); dg("ts");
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


def scenarios(b, report=True):
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)

    tx, rx, mk, st, other = b.run("T1")
    d = dgs(other)
    during = [x for x in tx if x[0] <= mk["end"]]
    ok(not during and d.get("busy", {}).get("why") == 8, "Т1: чужий виклик на TS маяка -- жодного пакета, «Причина: зайн.TS» (%s, %s)" % (len(during), d.get("busy")))
    after = [x for x in tx if x[0] > mk["end"]]
    ok(after and (after[0][0] - mk["end"]) >= 2000, "Т1: перший пакет не раніше ніж через 2 с після кінця (%s)" % ([x[0] - mk["end"] for x in after][:1]))
    tx, rx, mk, st, other = b.run("T2")
    ok(len(tx) >= 1, "Т2: чужий виклик на іншому TS -- маяк працює (%d пакетів)" % len(tx))
    tx, rx, mk, st, other = b.run("T3")
    d = dgs(other)
    ok(len(tx) >= 1 and d.get("ts", {}).get("setts") == 1 and d["ts"]["setn"] == len(tx),
       "Т3: кожен пакет -- у TS каналу (TS2), а не в живий TS приймача (%s, пакетів %d)" % (d.get("ts"), len(tx)))
    return bad


MUT_POS = [
    ("без затримки «зайн.TS»", "	if ((uint32_t)(now - HRC6000TsLastActivityMs(dmrPosChannelTs())) < DP_TS_IDLE_MS) { return DMR_POS_WHY_BUSYTS; }\n", ""),
    ("без паузи 2 с після чужої активності", "#define DP_TS_IDLE_MS       2000U", "#define DP_TS_IDLE_MS       100U"),
    ("зайнятість за живим TS приймача", "HRC6000TsLastActivityMs(dmrPosChannelTs())", "HRC6000TsLastActivityMs(trxGetDMRTimeSlot())"),
    ("TS маяка -- живий TS приймача", "	return ((currentChannelData != NULL) && (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TIMESLOT_TWO) != 0U)) ? 1 : 0;",
     "	return trxGetDMRTimeSlot();"),
    ("TS для передачі не задається", "		dmrDataTxSetTs(dmrPosChannelTs());         /* R127-FIX3: у таймслот каналу, не в захоплений приймачем; після передачі -- назад */\n", ""),
]
MUT_SMS = [
    ("маяк confirmed за «Режимом TX SMS» (як рішення 9)",
     "	int n = dmrSmsPduBuildUnconf(s_txQ, DMR_DATA_MAX_BURSTS, pt, ptLen, src, dst, 0, 0, 0);",
     "	int n = (dmrSmsTxMode() != 0) ? buildConfirmedQueue(s_txQ, dmrSmsTxMode(), pt, ptLen, src, dst, 0, 0, 0) : dmrSmsPduBuildUnconf(s_txQ, DMR_DATA_MAX_BURSTS, pt, ptLen, src, dst, 0, 0, 0);"),
    ("будь-який Response = квитанція (як до R127-FIX3)", "				if (cls == DMR_SMS_RESP_ACK)\n				{\n					if ((p[9] & 7U) == s_txLastNS)",
     "				if (1)\n				{\n					if (1)"),
    ("ACK без звірки N(S)", "					if ((p[9] & 7U) == s_txLastNS)", "					if (1)"),
    ("NACK/SACK без повтору", "			s_txRetried = 1;\n			s_txAcked = 0;\n			if (dmrSmsPduUseFastEnd(2, SMS_FAST_END())) { dmrDataTxLoadFast(s_txQ, s_txQn); }\n			else                                       { dmrDataTxLoad(s_txQ, s_txQn); }",
     "			s_txRetried = 1;"),
    ("повтор без межі", "(s_txKind == SMS_TXK_SMS) && (s_txRetried == 0U) && (s_txQn != 0U)", "(s_txKind == SMS_TXK_SMS) && (s_txQn != 0U)"),
    ("Idle тримає «тишу» (квитанція чекає кінця hang time)", "	if (rxDataType != DT_IDLE)\n	{\n		s_lastRxBurstMs = ticksGetMillis();\n	}",
     "	s_lastRxBurstMs = ticksGetMillis();"),
    ("квитанція на пакет BM не в TS каналу", "			dmrDataTxSetTs(dmrPosChannelTs());   /* R127-FIX3: квитанція на пакет BM -- у таймслот маяка (каналу), не в захоплений */\n", ""),
    ("s_ackPos не скидається (TS маяка і для SMS)", "	s_ackPos = 0;                       /* R127-FIX3: TS квитанції -- як є; для пакетів маяка гілка ARS/LRRP ставить 1 */\n", ""),
    ("«Відп.» не записується", "				s_respLast = cls;                                  /* R127-FIX3: «Відп.» -- тип останньої відповіді нам */\n", ""),
]
MUT_PDU = [
    ("NACK CRC як ACK", "		return (type == 1U) ? DMR_SMS_RESP_ACK : DMR_SMS_RESP_OTHER;", "		return DMR_SMS_RESP_ACK;"),
    ("SACK як NACK", "		return DMR_SMS_RESP_SACK;", "		return DMR_SMS_RESP_NACK_CRC;"),
]
MUT_DATA = [
    ("завжди ForceDMRIdleForTx (пробудження в hang time)", "	s_txNoForce = HRC6000RepeaterActiveForTx() ? 1 : 0;", "	s_txNoForce = 0;"),
    ("без запасного шляху (300 мс)", "		s_txNoForce = 0;\n		HRC6000ForceDMRIdleForTx();\n	}", "		s_txNoForce = 0;\n	}"),
    ("TS не повертається", "		trxSetDMRTimeSlot(s_txTsRestore, false);   /* R127-FIX3: таймслот приймача -- як був до пакета маяка */\n", ""),
    ("TS не ставиться", "			trxSetDMRTimeSlot(s_txTsSet, false);\n", ""),
    ("TS не одноразовий", "		s_txTsSet = -1;\n	}\n#endif\n	// hrc6000Tick()", "	}\n#endif\n	// hrc6000Tick()"),
]
MUT_NOTE = [
    ("Idle рахується як активність", "	if ((rxSyncClass == SYNC_CLASS_DATA) && (rxDataType == 9))", "	if (0)"),
    ("активність завжди на обох TS", "		if (hrc.timeCode == 0) { s_tsActMs0 = now; } else { s_tsActMs1 = now; }", "		s_tsActMs0 = now; s_tsActMs1 = now;"),
    ("TS навпаки", "		if (hrc.timeCode == 0) { s_tsActMs0 = now; } else { s_tsActMs1 = now; }", "		if (hrc.timeCode != 0) { s_tsActMs0 = now; } else { s_tsActMs1 = now; }"),
    ("без синхронізації -- лише за timeCode", "(hrc.timeCode >= 0) && (hrc.tsAgreed > TS_STABLE_THRESHOLD)", "(hrc.timeCode >= 0)"),
]


def run_pdu_sms(sms_c, pdu_c):
    """test_dmr_pos_rx з (мутованими) dmr_sms.c і dmr_sms_pdu.c."""
    if pdu_c is None:
        return base.run_rx_ctest(sms_c)
    real = os.path.join(SRC, "functions", "dmr_sms_pdu.c")
    orig = rd(real)
    with open(real, "w", encoding="utf-8") as f:
        f.write(pdu_c)
    try:
        return base.run_rx_ctest(sms_c)
    finally:
        with open(real, "w", encoding="utf-8") as f:
            f.write(orig)


def main():
    print("test_r127fix3:")
    hrc = rd(os.path.join(SRC, "hardware", "HR-C6000.c"))
    sms = rd(os.path.join(SRC, "functions", "dmr_sms.c"))
    pdu = rd(os.path.join(SRC, "functions", "dmr_sms_pdu.c"))
    data = rd(os.path.join(SRC, "functions", "dmr_data.c"))
    pos = rd(os.path.join(SRC, "functions", "dmr_pos.c"))

    # ---- статика ----
    udp = func(sms, "int dmrSmsSendUdp(uint32_t dst, uint16_t port, const uint8_t *payload, int len)")
    check("dmrSmsTxMode" not in udp and "buildConfirmedQueue" not in udp and "dmrSmsPduBuildUnconf" in udp and "s_txPendingDst = 0;" in udp,
          "п.1: dmrSmsSendUdp -- завжди dmrSmsPduBuildUnconf, режиму SMS не читає, квитанції не чекає")
    check("dmrPosTxAcked" not in sms and "dmrPosTxAcked" not in pos, "п.1: квитанції маяка більше нема -- dmrPosTxAcked прибрано")
    note_src = hrc[hrc.index("#if defined(DMR_POS)\n/* R127-FIX3 (п.5)"):]
    rxint = func(hrc, "static inline void hrc6000SysReceivedDataInt(void)")
    i_note = rxint.index("hrc6000NoteTsActivity(rxSyncClass, rxDataType);")
    i_filter = rxint.index("// Something is not correct")
    check(i_note < i_filter and "(hrc.transmissionEnabled == false) && hrc6000CrcIsValid() && hrc6000CheckColourCodeFilter()" in rxint[i_note - 300:i_note],
          "п.5: облік активності -- до фільтра RX-стану (TG не з групи прийому теж займає слот), не наша передача, CRC і CC")
    lc = func(hrc, "static void hrc6000HandleLCData(void)") if "static void hrc6000HandleLCData(void)" in hrc else hrc
    check("hrc6000CheckTimeSlotFilter()" in lc, "п.5: прив'язка burst-а до TS за hrc.timeCode -- так само робить стокова обробка LC (hrc6000CheckTimeSlotFilter)")
    rep = func(hrc, "bool HRC6000RepeaterActiveForTx(void)")
    rx1 = hrc[hrc.index("		case DMR_STATE_RX_1: // Start RX (first step)"):][:1200]
    check("(hrc.tsDisagreed == 0) && (hrc.tsAgreed > TS_STABLE_THRESHOLD)" in rx1 and "hrc.tsDisagreed == 0" in rep and "hrc.tsAgreed > TS_STABLE_THRESHOLD" in rep and
          "DMR_MODE_RMO" in rep and "USB_MODE_HOTSPOT" in rep,
          "п.3: HRC6000RepeaterActiveForTx -- ті самі умови, з якими case DMR_STATE_RX_1 переходить у передачу; лише RMO, не хотспот")
    key = func(data, "static void dmrDataKeyTx(void)")
    check(key.index("HRC6000RepeaterActiveForTx()") < key.index("trxEnableTransmission();"), "п.3: рішення «без пробудження» -- до ключування")
    ua = open(os.path.join(INC, "user_interface", "languages", "aprsmode_ua.h"), "rb").read().decode("cp1251")
    v = dict(re.findall(r'#define (DPOS_\w+)\s+"([^"]*)"', ua))
    worst = [v["DPOS_L_RESP"] + ":" + v[k] for k in ("DPOS_V_RESP_UNDLV", "DPOS_V_RESP_USER", "DPOS_V_RESP_FMT", "DPOS_V_RESP_SEQ")] + [v["DPOS_L_WHY"] + ":" + v["DPOS_V_WHY_BUSYTS"]]
    check(all(len(w) <= 18 for w in worst), "рядки R127-FIX3 (найгірші) <= 18 стовпців: %s" % [(w, len(w)) for w in worst])
    menu = rd(os.path.join(SRC, "user_interface", "menuAprsSettings.c"))
    check("AS_D_WAKE, AS_D_RESP, AS_D_NAM, AS_D_C9 }" in menu and "DPOS_V_WHY_TXTO, DPOS_V_WHY_BUSYTS }" in menu, "меню: «Відп.» замість «Квит.», причина «зайн.TS»")

    # ---- п.5: справжня hrc6000NoteTsActivity ----
    d0 = run_note(note_src)
    check(note_ok(d0), "п.5: hrc6000NoteTsActivity -- Idle ні; голос TS2 -> TS2; CSBK TS1 -> TS1; без синхронізації і в DMO -- обидва (%s)" % d0)
    for name, a, z in MUT_NOTE:
        check(note_src.count(a) >= 1, "мутант HR-C6000 «%s»: місце знайдено" % name)
        check(not note_ok(run_note(note_src.replace(a, z, 1))), "мутант HR-C6000 «%s» ловиться" % name)

    # ---- п.1-3: dmr_sms.c / dmr_sms_pdu.c на test_dmr_pos_rx ----
    check(base.run_rx_ctest(sms) is True, "test_dmr_pos_rx на незмінених dmr_sms.c / dmr_sms_pdu.c -- пройшов")
    for name, a, z in MUT_SMS:
        check(sms.count(a) == 1, "мутант dmr_sms.c «%s»: місце знайдено" % name)
        r = base.run_rx_ctest(sms.replace(a, z))
        check(r is False, "мутант dmr_sms.c «%s» ловиться (%s)" % (name, r))
    for name, a, z in MUT_PDU:
        check(pdu.count(a) == 1, "мутант dmr_sms_pdu.c «%s»: місце знайдено" % name)
        r = run_pdu_sms(sms, pdu.replace(a, z))
        check(r is False, "мутант dmr_sms_pdu.c «%s» ловиться (%s)" % (name, r))

    # ---- п.3/п.4: dmr_data.c на test_dmr_data_wake (з DMR_POS) ----
    check(run_wake_ctest(data) is True, "test_dmr_data_wake (з DMR_POS, Е1-Е10) на незміненому dmr_data.c -- пройшов")
    for name, a, z in MUT_DATA:
        check(data.count(a) == 1, "мутант dmr_data.c «%s»: місце знайдено" % name)
        r = run_wake_ctest(data.replace(a, z))
        check(r is False, "мутант dmr_data.c «%s» ловиться (%s)" % (name, r))

    # ---- п.4/п.5: служба маяка ----
    if base.HAVE_GCC:
        b = base.Build(tag="справжній", harness=HARNESS)
        check(b.ok, "гарнес R127-FIX3 зібрано")
        if b.ok:
            try:
                scenarios(b, report=True)
            except (IndexError, KeyError, ValueError) as e:
                check(False, "сценарій обірвався: %r" % e)
        b.close()
        for name, a, z in MUT_POS:
            check(pos.count(a) == 1, "мутант dmr_pos.c «%s»: місце знайдено" % name)
            mb = base.Build(pos_c=pos.replace(a, z), tag=name, harness=HARNESS)
            check(mb.ok, "мутант «%s»: зібрався" % name)
            try:
                caught = mb.ok and bool(scenarios(mb, report=False))
            except (IndexError, KeyError, ValueError):
                caught = True
            mb.close()
            check(caught, "мутант dmr_pos.c «%s» ловиться" % name)

    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    if FAILS:
        print("ПРОВАЛ")
        sys.exit(1)
    print("OK")


if __name__ == "__main__":
    main()
