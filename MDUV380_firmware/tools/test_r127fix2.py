#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r127fix2.py -- R127-FIX2: дані через сплячий ретранслятор, діагностика пробудження й квитанції, залишок відліку TOT після PTT.

1. Причина п.1 (дані з тиші не доходять) і виправлення -- tests/test_dmr_data_wake.c на СПРАВЖНІХ dmr_data.c + rxPowerSaving.c
   (Е1 причина, Е2..Е7 виправлення); тут -- його мутанти й статичні перевірки (умова відмови в trx.c, порядок у голосовому PTT і в
   dmrDataKeyTx).
2. Відповідь мережі CONFIRMED rate-1/2 і лічильники «нам» -- tests/test_dmr_pos_rx.c п.11; банер SMS «Ретранслятор не відповідає» -- п.12.
3. Служба маяка (СПРАВЖНІ dmr_pos.c, dmr_pos_pdu.c; гарнес test_r127dmrpos):
   Г1 «Відпр.» -- лише пакети, що пішли в ефір; не прокинувся -> невдача «пробудж.», «Пробудж.: FAILED», наступний пакет >= 60 с
   Г2 пішов -- «Відпр.» +1, «Пробудж.» = мс з результату
   Г3 квитанція: «-» до першого пакета, «нема» на confirmed без квитанції, «є» після link-ACK, «unconf» у режимі без підтвердження
   Г4 екран передачі ще відкритий після PTT -- пакет чекає, причина «перед.»
4. Залишок відліку TOT (п.4): isTransmittingIgnoringAPRSBeaconing (СПРАВЖНЯ, з uiUtilities.c) -- під час передачі даних «не передаємо»
   для головного екрана; статично -- що саме вона вирішує малювати (відлік TOT, шкала мікрофона замість S-метра).
Мутанти на кожен пункт.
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


FWI = ("-I{fw}/tools/hoststub -include {fw}/tools/hoststub/host_compat.h -I{fw} -I{fw}/Core/Inc -I{fw}/Drivers/CMSIS/Device/ST/STM32F4xx/Include "
       "-I{fw}/Drivers/CMSIS/Include -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc/Legacy "
       "-I{fw}/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc -I{fw}/Middlewares/ST/STM32_USB_Device_Library/Core/Inc "
       "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 -I{fw}/Middlewares/Third_Party/FreeRTOS/Source/include "
       "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F -I{fw}/USB_DEVICE/App -I{fw}/USB_DEVICE/Target "
       "-I{fw}/application/include").format(fw=FW).split()


def run_wake_ctest(data_c):
    """tests/test_dmr_data_wake.c із (мутованим) dmr_data.c -> True, якщо тест пройшов; None -- не зібралось."""
    flags = ("-O2 -Wall -std=gnu11 -DENABLE_AES -DENABLE_DMR_DATA -DENABLE_CALL_REPLAY -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MDUV380 "
             "-DPLATFORM_VARIANT_UV380_PLUS_10W -DNDEBUG -DLANGUAGE_BUILD_UKRAINIAN -DDMR_DATA_HOST_TEST -Wno-unused-parameter -Wno-sign-compare "
             "-Wno-unused-function -Wno-unused-variable").split()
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
        return subprocess.run([exe], capture_output=True, text=True, timeout=120).returncode == 0


MAIN = r'''
static void dg(const char *tag)
{
	uint8_t tx, fail, why, rxk, ack; uint32_t peer; uint16_t wk;
	dmrPosDiag(&tx, &fail, &why, &rxk, &peer);
	dmrPosDiagTx(&wk, &ack);
	printf("DG %s t=%u tx=%u fail=%u why=%u wake=%u ack=%u\n", tag, (unsigned)W_now, tx, fail, why & 0x0F, wk, ack);
}

int main(int argc, char **argv)
{
	const char *s = (argc > 1) ? argv[1] : "";
	setvbuf(stdout, NULL, _IONBF, 0);
	W_ch.rxFreq = 43842500; W_ch.txFreq = 43082500; W_ch.txColor = 1;

	if (!strcmp(s, "G1")) {
		enable(0); dg("start"); W_txRes = 2; W_wake = 0xFFFF; run(16000); dg("fail"); printf("MARK f t=%u\n", (unsigned)W_now); run(120000); dg("end");
	}
	else if (!strcmp(s, "G2")) {
		enable(0); W_txRes = 1; W_wake = 905; run(16000); dg("ok");
	}
	else if (!strcmp(s, "G3")) {
		enable(0); dg("none"); W_txMode = 2; run(16000); dg("conf"); dmrPosTxAcked(); dg("acked");
		W_txMode = 0; rx(4005, "000174"); run(15000); dg("unconf");
	}
	else if (!strcmp(s, "G4")) {
		enable(1); registered(); run(4500); rx(4001, "090B22047FFFFFFF5434319C10"); run(30000); run(15UL * 60000UL);
		printf("MARK v t=%u\n", (unsigned)W_now);
		W_menu = UI_TX_SCREEN; trxTransmissionEnabled = 1; run(3000); trxTransmissionEnabled = 0;   /* голос */
		run(8000);                                                                                     /* екран передачі ще відкритий (утримання) */
		dg("screen"); printf("MARK close t=%u\n", (unsigned)W_now); W_menu = UI_VFO_MODE; run(10000); dg("end");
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

    tx, rx, mk, st, other = b.run("G1")
    d = dgs(other)
    ok(d.get("start", {}).get("ack") == 0 and d["start"].get("wake") == 0xFFFD, "Г1: до першого пакета -- «Пробудж.: -», «Квит.: -»")
    f = d.get("fail", {})
    ok(f.get("tx") == 0 and f.get("fail", 0) >= 1 and f.get("why") == 6 and f.get("wake") == 0xFFFF,
       "Г1: ARS не пішла (не прокинувся): «Відпр.» 0, невдача, «Причина: пробудж.», «Пробудж.: FAILED» (%s)" % f)
    a = [x for x in tx if x[1] == 4005]
    ok(len(a) >= 2 and all((b2[0] - a2[0]) >= 60000 for a2, b2 in zip(a, a[1:])), "Г1: після невдачі наступний пакет не раніше 60 с (%s)" %
       [b2[0] - a2[0] for a2, b2 in zip(a, a[1:])])

    tx, rx, mk, st, other = b.run("G2")
    d = dgs(other)
    ok(d.get("ok", {}).get("tx") == 1 and d["ok"].get("wake") == 905 and d["ok"].get("fail") == 0, "Г2: пакет пішов -- «Відпр.» 1, «Пробудж.: 905 мс» (%s)" % d.get("ok"))

    tx, rx, mk, st, other = b.run("G3")
    d = dgs(other)
    ok(d.get("none", {}).get("ack") == 0, "Г3: до пакетів -- «-»")
    ok(d.get("conf", {}).get("ack") == 1, "Г3: confirmed без квитанції -- «нема» (%s)" % d.get("conf"))
    ok(d.get("acked", {}).get("ack") == 3, "Г3: після link-ACK -- «є»")
    ok(d.get("unconf", {}).get("ack") == 2, "Г3: режим без підтвердження -- «unconf» (%s)" % d.get("unconf"))

    tx, rx, mk, st, other = b.run("G4")
    d = dgs(other)
    rep = [x for x in tx if x[2].startswith("0D") and x[0] > mk["v"]]
    ok(rep and rep[0][0] >= mk["close"], "Г4: поки екран передачі відкритий -- звіт «після PTT» чекає (%s, закрито %u)" % ([x[0] for x in rep], mk["close"]))
    ok(d.get("screen", {}).get("why") == 3, "Г4: причина «перед.» (%s)" % d.get("screen"))
    return bad


MUT_POS = [
    ("«Відпр.» за постановкою в чергу (як R127-FIX1)", "		s_posTxSeq = seq;\n		s_st |= ST_OUTCOME;",
     "		s_posTxSeq = seq;\n		if (s_dgTx < 255U) { s_dgTx++; }"),
    ("без затримки на відкритий екран передачі", "	if (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN)        { return DMR_POS_WHY_TX; }   /* R127-FIX2: екран передачі ще не закрито */\n", ""),
    ("квитанцію не відмічено", "	s_dgAck = DMR_POS_ACK_YES;             /* R127-FIX2: діагностика «Квит.: є» */\n", ""),
    ("після невдачі без паузи 60 с", "		dgFail((r == DMR_DATA_TXR_WAKE_FAILED) ? DMR_POS_WHY_WAKE : DMR_POS_WHY_TXTO);\n		s_tPkt = now + DP_ERR_GAP_MS;",
     "		dgFail((r == DMR_DATA_TXR_WAKE_FAILED) ? DMR_POS_WHY_WAKE : DMR_POS_WHY_TXTO);"),
]
MUT_DATA = [
    ("без виводу з еко-режиму перед ключуванням", "	rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);\n	s_txKeyMs = ticksGetMillis();", "	s_txKeyMs = ticksGetMillis();"),
    ("FAILED для даних не перевіряється", "	else if ((waking == WAKING_MODE_FAILED) && s_dataTxActive)", "	else if (0)"),
    ("таймаут від ключування, а не без поступу", "		s_txProgIdx = s_burstIndex;\n		s_txFinishPolls = 0;", "		s_txProgIdx = s_burstIndex;"),
    ("«усі burst-и пішли» не відмічається", "			s_txDrained = 1;   /* R127-FIX2: чергу вичерпано -- усі burst-и пішли */", "			;"),
]
MUT_SMS = [
    ("confirmed rate-1/2 цілим блоком (як було)", "		else if (s_rxAckReq) { src = p + 2; blkLen = 10; }", ""),
    ("SMS: без банера при FAILED", "			uiNotificationShowShort(3000, TXERR_RPT_LINE1 \"\\n\" TXERR_RPT_LINE2, true);", ""),
    ("лічильник заголовків нам не рахує", "if ((s_rxGroup == 0U) && (s_rxDst == trxDMRID) && (s_posHdrToUs < 255U)) { s_posHdrToUs++; }", ""),
]


def ui_transmitting(src_fn, busy, txen, aprs):
    """Скомпілювати СПРАВЖНЮ isTransmittingIgnoringAPRSBeaconing (вирізану з uiUtilities.c) і повернути її результат."""
    prog = r'''
#include <stdbool.h>
#include <stdio.h>
#define ENABLE_DMR_DATA 1
volatile bool trxTransmissionEnabled = %d;
static int s_busy = %d, s_aprs = %d;
int dmrDataTxBusy(void) { return s_busy; }
bool aprsBeaconingIsTransmitting(void) { return s_aprs; }
%s
int main(void) { printf("%%d\n", isTransmittingIgnoringAPRSBeaconing() ? 1 : 0); return 0; }
''' % (txen, busy, aprs, src_fn)
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "u.c")
        with open(c, "w", encoding="utf-8") as f:
            f.write(prog)
        exe = os.path.join(t, "u")
        r = subprocess.run(["gcc", "-std=gnu11", c, "-o", exe], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stderr[-800:])
            return None
        return int(subprocess.run([exe], capture_output=True, text=True).stdout.strip())


def func(text, sig):
    a = text.index(sig + "\n{")
    b = text.index("\n}\n", a) + 3
    return text[a:b]


def main():
    print("test_r127fix2:")
    # ---- статично: причина п.1 і порядок дій ----
    trx = rd(os.path.join(SRC, "functions", "trx.c"))
    pw = func(trx, "bool trxPowerUpDownRxAndC6000(bool powerUp, bool includeC6000, bool includeMic)")
    check("if ((powerUp == powerUpDownState) || trxTransmissionEnabled || trxIsTransmitting)" in pw and pw.index("trxTransmissionEnabled") < pw.index("if (powerUp)"),
          "trx.c: trxPowerUpDownRxAndC6000 відмовляє вмикати живлення, поки trxTransmissionEnabled (саме цю умову моделює test_dmr_data_wake)")
    eco = rd(os.path.join(SRC, "functions", "rxPowerSaving.c"))
    check("trxTransmissionEnabled || trxIsTransmitting" in eco and "hrc6000IsPoweredOff = trxPowerUpDownRxAndC6000(true, hrc6000IsPoweredOff, false);// Power up" in eco,
          "rxPowerSaving.c: еко-тік вмикає приймач, коли бачить передачу (і саме тоді вмикання відмовляє)")
    am = rd(os.path.join(SRC, "applicationMain.c"))
    i1 = am.index("rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);\n\n\t\t\t\t\t\t\t\tmenuSystemPushNewMenu(UI_TX_SCREEN);")
    check(i1 > 0, "applicationMain.c: голосовий PTT виводить з еко ДО екрана передачі (зразок для даних)")
    dd = rd(os.path.join(SRC, "functions", "dmr_data.c"))
    kt = func(dd, "static void dmrDataKeyTx(void)")
    check(kt.index("rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);") < kt.index("trxEnableTransmission();"),
          "dmr_data.c dmrDataKeyTx: вихід з еко -- ДО trxEnableTransmission()")
    check(run_wake_ctest(dd) is True, "test_dmr_data_wake на незміненому dmr_data.c -- пройшов")
    for name, a, z in MUT_DATA:
        check(dd.count(a) == 1, "мутант dmr_data.c «%s»: місце знайдено" % name)
        r = run_wake_ctest(dd.replace(a, z))
        check(r is False, "мутант dmr_data.c «%s» ловиться test_dmr_data_wake (%s)" % (name, r))

    # ---- dmr_sms.c: confirmed rate-1/2, банер SMS, лічильники ----
    sms0 = rd(os.path.join(SRC, "functions", "dmr_sms.c"))
    check(base.run_rx_ctest(sms0) is True, "test_dmr_pos_rx на незміненому dmr_sms.c -- пройшов")
    for name, a, z in MUT_SMS:
        check(sms0.count(a) == 1, "мутант dmr_sms.c «%s»: місце знайдено" % name)
        r = base.run_rx_ctest(sms0.replace(a, z))
        check(r is False, "мутант dmr_sms.c «%s» ловиться test_dmr_pos_rx (%s)" % (name, r))

    # ---- служба маяка ----
    if base.HAVE_GCC:
        b = base.Build(tag="справжній", harness=HARNESS)
        check(b.ok, "гарнес R127-FIX2 зібрано")
        if b.ok:
            try:
                scenarios(b, report=True)
            except (IndexError, KeyError, ValueError) as e:
                check(False, "сценарій обірвався: %r" % e)
        b.close()
        pos0 = rd(os.path.join(SRC, "functions", "dmr_pos.c"))
        for name, a, z in MUT_POS:
            check(pos0.count(a) == 1, "мутант dmr_pos.c «%s»: місце знайдено" % name)
            mb = base.Build(pos_c=pos0.replace(a, z), tag=name, harness=HARNESS)
            check(mb.ok, "мутант «%s»: зібрався" % name)
            try:
                caught = mb.ok and bool(scenarios(mb, report=False))
            except (IndexError, KeyError, ValueError):
                caught = True
            mb.close()
            check(caught, "мутант dmr_pos.c «%s» ловиться" % name)

    # ---- п.4: залишок відліку TOT ----
    uu = rd(os.path.join(SRC, "user_interface", "uiUtilities.c"))
    fn = func(uu, "bool isTransmittingIgnoringAPRSBeaconing(void)")
    check(ui_transmitting(fn, busy=1, txen=1, aprs=0) == 0, "п.4: іде передача даних -- для головного екрана «не передаємо» (без відліку TOT і шкали мікрофона)")
    check(ui_transmitting(fn, busy=0, txen=1, aprs=0) == 1, "п.4: голосова передача -- як і раніше «передаємо»")
    check(ui_transmitting(fn, busy=0, txen=1, aprs=1) == 0, "п.4: бікон APRS -- як і раніше «не передаємо»")
    mut = fn.replace("	if (dmrDataTxBusy() != 0)\n	{\n		return false;\n	}\n", "")
    check(mut != fn and ui_transmitting(mut, busy=1, txen=1, aprs=0) == 1, "п.4: мутант «передачу даних рахувати» ловиться")
    cm = rd(os.path.join(SRC, "user_interface", "uiChannelMode.c"))
    upd = cm[cm.index("void uiChannelModeUpdateScreen(int txTimeSecs)"):]
    upd = upd[:upd.index("\n}\n")]
    check("bool isTransmitting = isTransmittingIgnoringAPRSBeaconing();" in upd and "DISPLAY_INFO_TX_TIMER" in upd,
          "п.4: головний екран малює відлік TOT саме за isTransmittingIgnoringAPRSBeaconing()")
    hdr = uu[uu.index("if (isTransmittingIgnoringAPRSBeaconing() == false)\n\t\t{\n\t\t\tif (!isVFOSweepScanning)"):][:600]
    check("uiUtilityDrawDMRMicLevelBarGraph" in hdr, "п.4: шапка малює шкалу мікрофона замість S-метра за тією самою умовою")

    # ---- меню: нові рядки, ширина ----
    ua = open(os.path.join(INC, "user_interface", "languages", "aprsmode_ua.h"), "rb").read().decode("cp1251")
    v = dict(re.findall(r'#define (DPOS_\w+)\s+"([^"]*)"', ua))
    worst = [v["DPOS_L_WAKE"] + ":" + (v["DPOS_V_WAKE_FMT"] % 65533), v["DPOS_L_WAKE"] + ":" + v["DPOS_V_WAKE_FAILED"],
             v["DPOS_L_ACK"] + ":" + v["DPOS_V_ACK_UNCONF"], v["DPOS_L_NAM"] + ":" + (v["DPOS_V_NAM_FMT"] % (255, 255)),
             v["DPOS_L_WHY"] + ":" + v["DPOS_V_WHY_WAKE"], v["DPOS_L_WHY"] + ":" + v["DPOS_V_WHY_TXTO"]]
    check(all(len(w) <= 18 for w in worst), "рядки R127-FIX2 (найгірші) <= 18 стовпців: %s" % [(w, len(w)) for w in worst])
    menu = rd(os.path.join(SRC, "user_interface", "menuAprsSettings.c"))
    check("AS_D_WAKE, AS_D_ACK, AS_D_NAM }" in menu, "меню: «Пробудж.», «Квит.», «Нам» у групі «DMR-маяк»")

    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    if FAILS:
        print("ПРОВАЛ")
        sys.exit(1)
    print("OK")


if __name__ == "__main__":
    main()
