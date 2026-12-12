#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r127sms.py -- те, що лишилось від test_r127dmrpos / fix1 / fix2 / fix3 після R138-TAONLY (службу DMR-маяка прибрано):
  * шлях SMS (СПРАВЖНІЙ functions/dmr_sms.c, tests/test_dmr_pos_rx.c): ARS/LRRP тихо (лише квитанція), ACK/NACK/SACK, квитанція BM у TS каналу;
  * передача даних (СПРАВЖНІЙ functions/dmr_data.c, tests/test_dmr_data_wake.c): вихід з еко, пробудження, TS на одну передачу;
  * статика R127-FIX2/FIX3: еко-режим, «без пробудження» на живому ретрансляторі, відлік TOT під час передачі даних.
Мутанти на dmr_sms.c, dmr_sms_pdu.c, dmr_data.c, uiUtilities.c.
"""
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
APP = os.path.join(FW, "application")
SRC = os.path.join(APP, "source")
INC = os.path.join(APP, "include")
TESTS = os.path.join(FW, "tests")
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
    a = text.index(sig)
    i = text.index("{", a)
    d = 0
    for k in range(i, len(text)):
        d += (text[k] == "{") - (text[k] == "}")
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
def run_rx_ctest(sms_c, pdu_c=None):
    """tests/test_dmr_pos_rx.c зі (мутованими) dmr_sms.c / dmr_sms_pdu.c -> True пройшов / False / None не зібралось."""
    flags = ("-O2 -Wall -Wextra -std=gnu11 -DENABLE_AES -DENABLE_DMR_DATA -DENABLE_CALL_REPLAY -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MDUV380 "
             "-DPLATFORM_VARIANT_UV380_PLUS_10W -DNDEBUG -DLANGUAGE_BUILD_UKRAINIAN -DENABLE_DUAL_CHANNEL -DENABLE_APRS_RX -DENABLE_DMR_POS "
             "-Wno-unused-parameter -Wno-sign-compare -Wno-unused-function -Wno-unused-variable").split()
    with tempfile.TemporaryDirectory() as t:
        files = {}
        for name, txt in (("dmr_sms.c", sms_c), ("dmr_sms_pdu.c", pdu_c)):
            p = os.path.join(t, name)
            with open(p, "w", encoding="utf-8") as f:
                f.write(txt if txt is not None else rd(os.path.join(SRC, "functions", name)))
            files[name] = p
        exe = os.path.join(t, "x")
        srcs = [os.path.join(TESTS, "test_dmr_pos_rx.c"), files["dmr_sms.c"], files["dmr_sms_pdu.c"]] + [os.path.join(SRC, x) for x in (
            "functions/dmr_sms_fix.c", "crypto/dmr_aes.c", "functions/dmr_sms_text.c")]
        r = subprocess.run(["gcc"] + flags + ["-I", INC, "-I", os.path.join(INC, "crypto")] + FWI + srcs + ["-o", exe, "-lm"], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stderr[-2000:])
            return None
        return subprocess.run([exe], capture_output=True, text=True, timeout=120).returncode == 0


MUT_SMS = [
    ("confirmed rate-1/2 цілим блоком", "		else if (s_rxAckReq) { src = p + 2; blkLen = 10; }", ""),
    ("SMS: без банера при FAILED", '			uiNotificationShowShort(3000, TXERR_RPT_LINE1 "\\n" TXERR_RPT_LINE2, true);', ""),
    ("ARS/LRRP потрапляють у SMS", "		if ((dport == DMR_SMS_PORT_ARS) || (dport == DMR_SMS_PORT_LRRP))", "		if (0)"),
    ("CONFIRMED ARS/LRRP без квитанції", "				queueSmsAck(peer);\n#if defined(DMR_POS)\n				s_ackPos = 1;", "#if defined(DMR_POS)\n				s_ackPos = 1;"),
    ("квитанція і на unconfirmed ARS/LRRP", "			if (ackReq && forUs && !group && !onB)\n			{\n				queueSmsAck(peer);\n#if defined(DMR_POS)",
     "			if (forUs && !group && !onB)\n			{\n				queueSmsAck(peer);\n#if defined(DMR_POS)"),
    ("картка B квитується", "			if (ackReq && forUs && !group && !onB)\n			{\n				queueSmsAck(peer);\n#if defined(DMR_POS)",
     "			if (ackReq && forUs && !group)\n			{\n				queueSmsAck(peer);\n#if defined(DMR_POS)"),
    ("будь-який Response = квитанція (як до R127-FIX3)",
     "				if (cls == DMR_SMS_RESP_ACK)\n				{\n					if ((p[9] & 7U) == s_txLastNS)",
     "				if (1)\n				{\n					if (1)"),
    ("ACK без звірки N(S)", "					if ((p[9] & 7U) == s_txLastNS)", "					if (1)"),
    ("NACK/SACK без повтору",
     "			s_txRetried = 1;\n			s_txAcked = 0;\n			if (dmrSmsPduUseFastEnd(2, SMS_FAST_END())) { dmrDataTxLoadFast(s_txQ, s_txQn); }\n			else                                       { dmrDataTxLoad(s_txQ, s_txQn); }",
     "			s_txRetried = 1;"),
    ("повтор без межі", "(s_txRetried == 0U) && (s_txQn != 0U)", "(s_txQn != 0U)"),
    ("Idle тримає «тишу» (квитанція чекає кінця hang time)",
     "	if (rxDataType != DT_IDLE)\n	{\n		s_lastRxBurstMs = ticksGetMillis();\n	}", "	s_lastRxBurstMs = ticksGetMillis();"),
    ("квитанція на пакет BM не в TS каналу",
     "			dmrDataTxSetTs((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TIMESLOT_TWO) != 0U) ? 1 : 0);\n", ""),
    ("s_ackPos не скидається (TS каналу і для SMS)", "	s_ackPos = 0;                       /* R127-FIX3: TS квитанції -- як є;", "	/* R127-FIX3: TS квитанції -- як є;"),
]
MUT_PDU = [
    ("NACK CRC як ACK", "		return (type == 1U) ? DMR_SMS_RESP_ACK : DMR_SMS_RESP_OTHER;", "		return DMR_SMS_RESP_ACK;"),
    ("SACK як NACK", "		return DMR_SMS_RESP_SACK;", "		return DMR_SMS_RESP_NACK_CRC;"),
]
MUT_DATA = [
    ("без виводу з еко-режиму перед ключуванням", "	rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);\n	s_txKeyMs = ticksGetMillis();", "	s_txKeyMs = ticksGetMillis();"),
    ("FAILED для даних не перевіряється", "	else if ((waking == WAKING_MODE_FAILED) && s_dataTxActive)", "	else if (0)"),
    ("таймаут від ключування, а не без поступу", "		s_txProgIdx = s_burstIndex;\n		s_txFinishPolls = 0;", "		s_txProgIdx = s_burstIndex;"),
    ("«усі burst-и пішли» не відмічається", "			s_txDrained = 1;   /* R127-FIX2: чергу вичерпано -- усі burst-и пішли */", "			;"),
    ("завжди ForceDMRIdleForTx (пробудження в hang time)", "	s_txNoForce = HRC6000RepeaterActiveForTx() ? 1 : 0;", "	s_txNoForce = 0;"),
    ("без запасного шляху (300 мс)", "		s_txNoForce = 0;\n		HRC6000ForceDMRIdleForTx();\n	}", "		s_txNoForce = 0;\n	}"),
    ("TS не повертається", "		trxSetDMRTimeSlot(s_txTsRestore, false);   /* R127-FIX3: таймслот приймача -- як був до нашої передачі */\n", ""),
    ("TS не ставиться", "			trxSetDMRTimeSlot(s_txTsSet, false);\n", ""),
    ("TS не одноразовий", "		s_txTsSet = -1;\n	}\n#endif\n	// hrc6000Tick()", "	}\n#endif\n	// hrc6000Tick()"),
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


def main():
    print("test_r127sms:")
    sms = rd(os.path.join(SRC, "functions", "dmr_sms.c"))
    pdu = rd(os.path.join(SRC, "functions", "dmr_sms_pdu.c"))
    data = rd(os.path.join(SRC, "functions", "dmr_data.c"))

    # ---- статика ----
    trx = rd(os.path.join(SRC, "functions", "trx.c"))
    pw = func(trx, "bool trxPowerUpDownRxAndC6000(bool powerUp, bool includeC6000, bool includeMic)")
    check("if ((powerUp == powerUpDownState) || trxTransmissionEnabled || trxIsTransmitting)" in pw and pw.index("trxTransmissionEnabled") < pw.index("if (powerUp)"),
          "trx.c: trxPowerUpDownRxAndC6000 відмовляє вмикати живлення, поки trxTransmissionEnabled (саме цю умову моделює test_dmr_data_wake)")
    eco = rd(os.path.join(SRC, "functions", "rxPowerSaving.c"))
    check("trxTransmissionEnabled || trxIsTransmitting" in eco and "hrc6000IsPoweredOff = trxPowerUpDownRxAndC6000(true, hrc6000IsPoweredOff, false);// Power up" in eco,
          "rxPowerSaving.c: еко-тік вмикає приймач, коли бачить передачу (і саме тоді вмикання відмовляє)")
    am = rd(os.path.join(SRC, "applicationMain.c"))
    check("rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);\n\n\t\t\t\t\t\t\t\tmenuSystemPushNewMenu(UI_TX_SCREEN);" in am,
          "applicationMain.c: голосовий PTT виводить з еко ДО екрана передачі (зразок для даних)")
    key = func(data, "static void dmrDataKeyTx(void)")
    check(key.index("rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);") < key.index("trxEnableTransmission();"), "dmr_data.c: вихід з еко -- ДО ключування")
    check(key.index("HRC6000RepeaterActiveForTx()") < key.index("trxEnableTransmission();"), "dmr_data.c: рішення «без пробудження» -- до ключування")
    hrc = rd(os.path.join(SRC, "hardware", "HR-C6000.c"))
    rep = func(hrc, "bool HRC6000RepeaterActiveForTx(void)")
    rx1 = hrc[hrc.index("		case DMR_STATE_RX_1: // Start RX (first step)"):][:1200]
    check("(hrc.tsDisagreed == 0) && (hrc.tsAgreed > TS_STABLE_THRESHOLD)" in rx1 and "hrc.tsDisagreed == 0" in rep and "hrc.tsAgreed > TS_STABLE_THRESHOLD" in rep and
          "DMR_MODE_RMO" in rep and "USB_MODE_HOTSPOT" in rep,
          "HRC6000RepeaterActiveForTx -- ті самі умови, з якими case DMR_STATE_RX_1 переходить у передачу; лише RMO, не хотспот")
    check("hrc6000NoteTsActivity" not in hrc, "HR-C6000.c: облік активності слотів (лише для маяка) прибрано")

    uu = rd(os.path.join(SRC, "user_interface", "uiUtilities.c"))
    fn = func(uu, "bool isTransmittingIgnoringAPRSBeaconing(void)")
    check(ui_transmitting(fn, busy=1, txen=1, aprs=0) == 0, "іде передача даних -- для головного екрана «не передаємо» (без відліку TOT і шкали мікрофона)")
    check(ui_transmitting(fn, busy=0, txen=1, aprs=0) == 1, "голосова передача -- «передаємо»")
    check(ui_transmitting(fn, busy=0, txen=1, aprs=1) == 0, "бікон APRS -- «не передаємо»")
    mut = fn.replace("	if (dmrDataTxBusy() != 0)\n	{\n		return false;\n	}\n", "")
    check(mut != fn and ui_transmitting(mut, busy=1, txen=1, aprs=0) == 1, "мутант «передачу даних рахувати» ловиться")

    if shutil.which("gcc") is None:
        check(False, "ПРОПУСК: gcc нема")
    else:
        check(run_rx_ctest(sms) is True, "test_dmr_pos_rx на незмінених dmr_sms.c / dmr_sms_pdu.c -- пройшов")
        for name, a, z in MUT_SMS:
            check(sms.count(a) == 1, "мутант dmr_sms.c «%s»: місце знайдено" % name)
            r = run_rx_ctest(sms.replace(a, z))
            check(r is False, "мутант dmr_sms.c «%s» ловиться (%s)" % (name, r))
        for name, a, z in MUT_PDU:
            check(pdu.count(a) == 1, "мутант dmr_sms_pdu.c «%s»: місце знайдено" % name)
            r = run_rx_ctest(sms, pdu.replace(a, z))
            check(r is False, "мутант dmr_sms_pdu.c «%s» ловиться (%s)" % (name, r))
        check(run_wake_ctest(data) is True, "test_dmr_data_wake (з DMR_POS, Е1-Е10) на незміненому dmr_data.c -- пройшов")
        for name, a, z in MUT_DATA:
            check(data.count(a) == 1, "мутант dmr_data.c «%s»: місце знайдено" % name)
            r = run_wake_ctest(data.replace(a, z))
            check(r is False, "мутант dmr_data.c «%s» ловиться (%s)" % (name, r))

    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    if FAILS:
        print("ПРОВАЛ")
        sys.exit(1)
    print("OK")


if __name__ == "__main__":
    main()
