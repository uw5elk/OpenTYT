#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r127dmrpos.py -- R127-DMRPOS: DMR-маяк позиції (Motorola ARS + LRRP на BrandMeister).

СПРАВЖНІ functions/dmr_pos.c і dmr_pos_pdu.c збираються хостовим gcc зі стабами заголовків заліза (модель часу 100 мс на тік,
модель каналу, «відправка» -- запис у журнал). Сценарії:
  С1  старт: ARS через 5-15 с; повтори 30 с, 1, 2, 4, 8 хв; «нема відповіді»; далі ОДИН запасний звіт (R130-EVBCN: розкладу нема)
  С2  BM: ACK ARS, Triggered 60 с -> відповідь 0B..38 з echo request-id, ОДИН звіт з id BM (після зміни каналу / старту), далі без PTT -- нічого
  С3  R130-EVBCN: сервер просить 900 с -> лише діагностика; один звіт після реєстрації, за 50 хв без PTT -- більше жодного
  С4  оновлення реєстрації 30 хв (F0 40), тригер лишається; ACK «BF 02» -> 60 хв
  С5  ARS Query 00 01 74 -> реєстрація одразу (з правилом 10 с)
  С6  Immediate 05 -> звіт 07 одразу; без позиції -> 07 .. 37 10
  С7  запасний: ARS прийнято, запиту 60 с нема -> 0D з id 00000001 (не раніше 60 с), далі запит BM -> id BM
  С8  після PTT: один звіт, якщо минуло >= інтервалу меню; повторне PTT в межах -- нема; «Після PTT: Ні» -- нема
  С9  тиша: AES-канал, аналог, скан/спектр, «Режим APRS», хотспот, CPS, «Подвійний прийом», RX-only, вимкнено -- ні ARS, ні звітів,
      ні відповідей; повернення -> ARS через ~5 с; низький заряд і зайнятий шлях даних -- відкладено, не скинуто
  С10 зміна каналу -> ARS через 5 с; ручка VFO (10 змін за 10 с) -> одна реєстрація
  С11 блок 21: нема / інша версія / поза межами -> типові; запис лише при зміні; авто-запис поза сесією «Налаштувань»
  С12 не частіше одного пакета на 10 с; після помилки постановки -- 60 с
  С13 request-id 9 Б -> 0B 02 37 0A; одноразовий / тривога -> 37 0A з id; Stop -> 11..38; без PTT далі звітів нема (R130-EVBCN)
  С14 відмова ARS -> тиша до зміни каналу, без запасного
  С15 лише від сервера: запит від іншого ID -- без відповіді
Статично: розгалуження в dmr_sms.c до дедуплікації, порт у dmr_aes.c, блок 21 у codeplug.h і custom_region.py, меню, Makefile/CI.
Мутанти (сценарії мусять їх ловити): довжина ARS з полем; широта без знака; request-id не echo; запасний без 60 с;
AES не глушить; розгалуження SMS після дедуплікації; s_txKind ігнорується (два останні -- через tests/test_dmr_pos_rx.c).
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
APP = os.path.join(FW, "application")
SRC = os.path.join(APP, "source")
INC = os.path.join(APP, "include")
TESTS = os.path.join(FW, "tests")
FAILS = []
N = [0]
HAVE_GCC = shutil.which("gcc") is not None


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p, enc="utf-8"):
    with open(p, encoding=enc) as f:
        return f.read()


SMS_H = rd(os.path.join(INC, "functions", "dmr_sms.h"))
PORT_DEFS = "\n".join(l for l in SMS_H.splitlines() if re.match(r"#define DMR_SMS_(PORT_\w+|UDP_PAYLOAD_MAX)\s", l))

STUBS = {
    "functions/dmr_sms.h": "#include <stdint.h>\n" + PORT_DEFS + """
int dmrSmsSendUdp(uint32_t dst, uint16_t port, const uint8_t *payload, int len);
int dmrSmsPosBusy(uint32_t idleMs);
int dmrSmsTxMode(void);
""",
    "functions/dmr_data.h": "int dmrDataTxActive(void);\nint dmrDataTxBusy(void);\n",
    "functions/trx.h": """#include <stdint.h>
#include <stdbool.h>
enum RADIO_MODE { RADIO_MODE_NONE, RADIO_MODE_ANALOG, RADIO_MODE_DIGITAL };
extern uint32_t trxDMRID;
extern uint32_t trxTalkGroupOrPcId;   /* R130-EVBCN: зміна TG = подія */
extern volatile bool trxTransmissionEnabled;
extern volatile bool trxIsTransmitting;
int trxGetMode(void);
uint32_t trxGetFrequency(void);
uint8_t trxGetDMRColourCode(void);
int trxGetDMRTimeSlot(void);
""",
    "functions/ticks.h": "#include <stdint.h>\nuint32_t ticksGetMillis(void);\n",
    "functions/codeplug.h": """#include <stdint.h>
#include <stdbool.h>
typedef enum { CODEPLUG_CUSTOM_DATA_TYPE_APRS_MODE_CFG = 13, CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG = 21 } CodeplugCustomDataType_t;
typedef enum { CHANNEL_FLAG_RX_ONLY = 1, CHANNEL_FLAG_TIMESLOT_TWO = 2 } ChannelFlag_t;
typedef struct { uint8_t aes; uint8_t rxOnly; uint32_t rxFreq; uint32_t txFreq; uint8_t txColor; uint8_t ts2; } CodeplugChannel_t;
uint8_t codeplugChannelGetFlag(CodeplugChannel_t *c, ChannelFlag_t f);
uint8_t codeplugChannelGetAesKeySlot(CodeplugChannel_t *c);
bool codeplugGetOpenGD77CustomDataBounded(CodeplugCustomDataType_t t, uint8_t *b, int maxLen);
bool codeplugSetOpenGD77CustomData(CodeplugCustomDataType_t t, uint8_t *b, int len);
""",
    "functions/settings.h": """#include "functions/codeplug.h"
enum USB_MODE { USB_MODE_CPS, USB_MODE_HOTSPOT, USB_MODE_DEBUG };
extern volatile int settingsUsbMode;
extern CodeplugChannel_t *currentChannelData;
""",
    "functions/aprs_mode.h": """#include <stdbool.h>
#include <stdint.h>
bool aprsModeIsActive(void);
bool aprsModeOwnPositionAny(int32_t *latU, int32_t *lonU);
bool aprsModeCfgSessionActive(void);
""",
    "functions/dual_channel.h": "#include <stdbool.h>\n#define DUAL_CHANNEL_ENABLED 1\nbool dcIsEnabled(void);\n",
    "crypto/dmr_aes.h": "#define DMR_AES_MAX_KEYS 16\n",
    "crypto/dmr_aes_hook.h": "int dmrAesEnsureCustomDataRegion(void);\n",
    "user_interface/menuSystem.h": "enum { UI_VFO_MODE = 1, UI_CPS = 7, UI_TX_SCREEN = 9 };\nint menuSystemGetCurrentMenuNumber(void);\n",
    "user_interface/uiGlobals.h": "#include <stdbool.h>\ntypedef struct { struct { bool active; } Scan; } uiDataGlobal_t;\nextern uiDataGlobal_t uiDataGlobal;\n",
    "user_interface/uiUtilities.h": "#include <stdint.h>\ntypedef uint32_t time_t_custom;\ntime_t_custom getRtcTime_custom(void);\n",
    "functions/sound.h": "#include <stdint.h>\n#define AUDIO_AMP_CHANNEL_RF (1 << 1)\nuint8_t audioAmpGetStatus(void);\n",
    "interfaces/batteryAndPowerManagement.h": "#include <stdbool.h>\nbool batteryIsLowCriticalVoltage(void);\n",
}

HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "functions/dmr_pos.h"
#include "functions/dmr_pos_pdu.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/trx.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "functions/aprs_mode.h"
#include "functions/dual_channel.h"
#include "functions/dmr_data.h"
#include "functions/dmr_sms.h"
#include "interfaces/batteryAndPowerManagement.h"
#include "crypto/dmr_aes_hook.h"
#include "functions/sound.h"

/* ---- світ ---- */
static uint32_t W_now = 1000;
static int W_mode = RADIO_MODE_DIGITAL, W_aprs, W_dc, W_menu = UI_VFO_MODE, W_lowBat, W_busy, W_session, W_sendRet;
static uint32_t W_freq = 43842500, W_cc = 1, W_ts = 1;
static int W_havePos = 1;
static int32_t W_lat = 50450100, W_lon = 30523400;
static uint32_t W_rtc = 1796481000U;
static CodeplugChannel_t W_ch;
static uint8_t W_blk[8]; static int W_blkValid, W_writes;
uint32_t trxDMRID = 2550313;
uint32_t trxTalkGroupOrPcId = 2551;   /* R130-EVBCN: TG передачі (груповий) */
volatile bool trxTransmissionEnabled, trxIsTransmitting;
volatile int settingsUsbMode = USB_MODE_CPS;
CodeplugChannel_t *currentChannelData = &W_ch;
uiDataGlobal_t uiDataGlobal;
static int W_dataTx;

uint32_t ticksGetMillis(void) { return W_now; }
int trxGetMode(void) { return W_mode; }
uint32_t trxGetFrequency(void) { return trxTransmissionEnabled ? (W_freq + 7600000U) : W_freq; }   /* як trx.c: під час передачі -- частота TX */
uint8_t trxGetDMRColourCode(void) { return (uint8_t)W_cc; }
int trxGetDMRTimeSlot(void) { return (int)W_ts; }
uint8_t codeplugChannelGetFlag(CodeplugChannel_t *c, ChannelFlag_t f) { return (f == CHANNEL_FLAG_RX_ONLY) ? c->rxOnly : ((f == CHANNEL_FLAG_TIMESLOT_TWO) ? c->ts2 : 0); }
static int W_amp;
uint8_t audioAmpGetStatus(void) { return W_amp ? AUDIO_AMP_CHANNEL_RF : 0; }
uint8_t codeplugChannelGetAesKeySlot(CodeplugChannel_t *c) { return c->aes; }
bool codeplugGetOpenGD77CustomDataBounded(CodeplugCustomDataType_t t, uint8_t *b, int m)
{ if ((t != CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG) || !W_blkValid) return false; memcpy(b, W_blk, (size_t)((m < 8) ? m : 8)); return true; }
bool codeplugSetOpenGD77CustomData(CodeplugCustomDataType_t t, uint8_t *b, int l)
{ if (t == CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG && l == 8) { memcpy(W_blk, b, 8); W_blkValid = 1; W_writes++; } return true; }
int dmrAesEnsureCustomDataRegion(void) { return 1; }
int menuSystemGetCurrentMenuNumber(void) { return W_menu; }
bool aprsModeIsActive(void) { return W_aprs != 0; }
bool aprsModeCfgSessionActive(void) { return W_session != 0; }
bool aprsModeOwnPositionAny(int32_t *la, int32_t *lo) { if (!W_havePos) return false; *la = W_lat; *lo = W_lon; return true; }
bool dcIsEnabled(void) { return W_dc != 0; }
bool batteryIsLowCriticalVoltage(void) { return W_lowBat != 0; }
time_t_custom getRtcTime_custom(void) { return W_rtc; }
int dmrDataTxActive(void) { return W_dataTx; }
int dmrDataTxBusy(void) { return W_dataTx; }
int dmrSmsPosBusy(uint32_t idleMs) { (void)idleMs; return W_busy; }

static int nTx;
/* R127-FIX2: модель результату передачі (dmr_data_txr.h): пакет «пішов» одразу; W_txRes -- OK / не прокинувся / тайм-аут */
static uint8_t  W_txSeq, W_txRes = 1, W_txMode = 2;
static uint16_t W_wake;
uint8_t dmrDataTxSeq(void) { return W_txSeq; }
uint8_t dmrDataTxLastResult(uint16_t *w) { if (w) { *w = W_wake; } return W_txRes; }
int dmrSmsTxMode(void) { return W_txMode; }
/* R127-FIX3: таймслот передачі маяка (dmr_data) і чужа активність на таймслотах (HR-C6000) -- модель */
static int W_setTs = -1, W_setTsN;
void dmrDataTxSetTs(int ts) { W_setTs = ts; W_setTsN++; }
static uint32_t W_tsAct[2];
uint32_t HRC6000TsLastActivityMs(int ts) { return W_tsAct[ts & 1]; }
int dmrSmsSendUdp(uint32_t dst, uint16_t port, const uint8_t *p, int len)
{
	if (W_sendRet != 0) { printf("TXERR t=%u\n", (unsigned)W_now); return W_sendRet; }
	W_txSeq++;
	printf("TX t=%u dst=%u port=%u ", (unsigned)W_now, (unsigned)dst, (unsigned)port);
	for (int i = 0; i < len; i++) printf("%02X", p[i]);
	printf("\n");
	nTx++;
	return 0;
}

static void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 100) { W_now += 100; dmrPosTick(); } }
static void rxFrom(uint32_t peer, uint16_t port, const char *hex)
{
	uint8_t b[64]; int n = 0;
	for (const char *h = hex; h[0] && h[1]; h += 2) { unsigned v; sscanf(h, "%2x", &v); b[n++] = (uint8_t)v; }
	printf("RX t=%u port=%u %s\n", (unsigned)W_now, (unsigned)port, hex);
	dmrPosRxUdp(peer, port, b, n);
}
static void rx(uint16_t port, const char *hex) { rxFrom(255999U, port, hex); }
static void st(const char *tag) { printf("ST %s t=%u ars=%u req=%u srv=%u\n", tag, (unsigned)W_now, dmrPosArsState(), dmrPosReqState(), dmrPosServerIntervalS()); }
static void enable(uint8_t intIdx)
{
	uint8_t raw[8];
	dmrPosCfgBuild(raw, DMR_POS_CFG_F_ENABLED | DMR_POS_CFG_F_AFTER_PTT, intIdx, 255999U);
	memcpy(W_blk, raw, 8); W_blkValid = 1;
}
/* зареєструватися: чекати першу ARS, через 4 с -- ACK */
static void registered(void)
{
	int n0 = nTx;
	for (int i = 0; i < 300 && nTx == n0; i++) run(100);
	run(4000);
	rx(4005, "0002BF01");
}
static void voice(uint32_t ms) { int m = W_menu; W_menu = UI_TX_SCREEN; trxTransmissionEnabled = 1; run(ms); trxTransmissionEnabled = 0; W_menu = m; }   /* голос -- з екраном передачі (R127-FIX1) */

int main(int argc, char **argv)
{
	const char *s = (argc > 1) ? argv[1] : "";
	setvbuf(stdout, NULL, _IONBF, 0);

	if (!strcmp(s, "S1")) { enable(1); W_now = 1000; run(30UL * 60000UL); st("end"); }
	else if (!strcmp(s, "S2")) { enable(1); registered(); run(4500); rx(4001, "090C22047FFFFFFF54625734313C"); st("req"); run(25UL * 60000UL); st("end"); }
	else if (!strcmp(s, "S3")) { enable(0); registered(); run(4500); rx(4001, "090D22047FFFFFFF54625734318704"); run(50UL * 60000UL); st("end"); }   /* 31 87 04 = 900 с */
	else if (!strcmp(s, "S4")) { enable(1); registered(); run(4500); rx(4001, "090C22047FFFFFFF54625734313C"); run(31UL * 60000UL); st("refresh"); run(5000); rx(4005, "0002BF02"); run(61UL * 60000UL); st("end"); }
	else if (!strcmp(s, "S5")) { enable(1); registered(); run(30000); rx(4005, "000174"); run(30000); st("end"); }
	else if (!strcmp(s, "S6")) { enable(1); registered(); run(20000); rx(4001, "050822047FFFFFFF5152"); run(20000); W_havePos = 0; rx(4001, "0506220400000042"); run(20000); st("end"); }
	else if (!strcmp(s, "S7")) { enable(1); registered(); run(65000); st("fb"); run(5000); rx(4001, "090C22047FFFFFFF54625734313C"); run(30000); st("end"); }
	else if (!strcmp(s, "S8")) {
		enable(1); registered(); run(4500); rx(4001, "090B22047FFFFFFF5434319C10"); /* сервер 3600 с: 31 9C 10 */
		run(30000); run(15UL * 60000UL); printf("MARK ptt1 t=%u\n", (unsigned)W_now); voice(5000); run(10000);
		printf("MARK ptt2 t=%u\n", (unsigned)W_now); run(3UL * 60000UL); voice(5000); run(10000);
		{ uint8_t f = dmrPosGetFlags(); dmrPosSetFlags((uint8_t)(f & ~DMR_POS_CFG_F_AFTER_PTT)); }
		run(15UL * 60000UL); printf("MARK ptt3 t=%u\n", (unsigned)W_now); voice(5000); run(10000); st("end");
	}
	else if (!strncmp(s, "Q_", 2)) {
		/* тиша: зареєстровано, тоді умова; запит сервера під час неї -- без відповіді; повернення -> ARS через ~5 с */
		const char *q = s + 2;
		enable(1); registered(); run(4500); rx(4001, "090C22047FFFFFFF54625734313C"); run(40000);
		printf("MARK quiet t=%u\n", (unsigned)W_now);
		if (!strcmp(q, "AES")) W_ch.aes = 3; else if (!strcmp(q, "ANALOG")) W_mode = RADIO_MODE_ANALOG; else if (!strcmp(q, "SCAN")) uiDataGlobal.Scan.active = 1;
		else if (!strcmp(q, "APRS")) W_aprs = 1; else if (!strcmp(q, "HOTSPOT")) settingsUsbMode = USB_MODE_HOTSPOT; else if (!strcmp(q, "CPS")) W_menu = UI_CPS;
		else if (!strcmp(q, "DW")) W_dc = 1; else if (!strcmp(q, "RXONLY")) W_ch.rxOnly = 1; else if (!strcmp(q, "OFF")) dmrPosSetFlags(0);
		run(1000); st("quiet");
		rx(4001, "050822047FFFFFFF5152"); rx(4005, "000174");
		run(30UL * 60000UL);
		printf("MARK back t=%u\n", (unsigned)W_now);
		W_ch.aes = 0; W_mode = RADIO_MODE_DIGITAL; uiDataGlobal.Scan.active = 0; W_aprs = 0; settingsUsbMode = USB_MODE_CPS; W_menu = UI_VFO_MODE; W_dc = 0; W_ch.rxOnly = 0;
		if (!strcmp(q, "OFF")) dmrPosSetFlags(DMR_POS_CFG_F_ENABLED | DMR_POS_CFG_F_AFTER_PTT);
		run(20000); st("end");
	}
	else if (!strcmp(s, "HOLD")) {
		/* ARS чекає: шлях даних зайнятий (60 с) -> одразу після; повтор (30 с) під низьким зарядом -> одразу після; повтор (1 хв) під час передачі -> одразу після */
		enable(1); W_busy = 1; printf("MARK busy t=%u\n", (unsigned)W_now); run(60000); printf("MARK busy_off t=%u\n", (unsigned)W_now); W_busy = 0; run(1000);
		W_lowBat = 1; printf("MARK lowbat t=%u\n", (unsigned)W_now); run(60000); printf("MARK lowbat_off t=%u\n", (unsigned)W_now); W_lowBat = 0; run(1000);
		printf("MARK tx t=%u\n", (unsigned)W_now); trxTransmissionEnabled = 1; W_dataTx = 1; run(120000); trxTransmissionEnabled = 0; W_dataTx = 0;
		printf("MARK tx_off t=%u\n", (unsigned)W_now); run(10000); st("end");
	}
	else if (!strcmp(s, "S10")) {
		enable(1); registered(); run(4500); rx(4001, "090C22047FFFFFFF54625734313C"); run(60000);
		printf("MARK ch t=%u\n", (unsigned)W_now); W_ch.rxFreq = W_ch.txFreq = 43850000; run(20000); st("ch");
		rx(4005, "0002BF01"); run(30000);
		printf("MARK knob t=%u\n", (unsigned)W_now);
		for (int i = 0; i < 10; i++) { W_ch.rxFreq += 12500; W_ch.txFreq += 12500; run(1000); }
		printf("MARK knob_end t=%u\n", (unsigned)W_now); run(30000);
		printf("MARK ts t=%u\n", (unsigned)W_now); W_ch.ts2 = 1; run(20000);
		printf("MARK cc t=%u\n", (unsigned)W_now); W_ch.txColor = 7; run(20000); st("end");
	}
	else if (!strcmp(s, "S11")) {
		uint8_t f, i; uint32_t sv;
		uint8_t v2[8] = { 2, 3, 2, 0, 1, 0, 0, 0 };
		uint8_t bad[8] = { 1, 0xFF, 7, 0, 0, 0, 0, 0 };
		uint8_t big[8] = { 1, 1, 4, 0, 0, 0, 0, 2 };
		uint8_t ok[8] = { 1, 1, 3, 0, 0x2B, 0x96, 0x26, 0 };
		dmrPosCfgParse(NULL, 0, &f, &i, &sv); printf("CFG none %u %u %u\n", f, i, (unsigned)sv);
		dmrPosCfgParse(v2, 1, &f, &i, &sv); printf("CFG v2 %u %u %u\n", f, i, (unsigned)sv);
		dmrPosCfgParse(bad, 1, &f, &i, &sv); printf("CFG bad %u %u %u\n", f, i, (unsigned)sv);
		dmrPosCfgParse(big, 1, &f, &i, &sv); printf("CFG big %u %u %u\n", f, i, (unsigned)sv);
		dmrPosCfgParse(ok, 1, &f, &i, &sv); printf("CFG ok %u %u %u\n", f, i, (unsigned)sv);
		/* запис лише при зміні */
		W_blkValid = 0; W_writes = 0; W_session = 1;
		printf("GET %u %u %u\n", dmrPosGetFlags(), dmrPosGetIntervalIdx(), (unsigned)dmrPosGetServer());
		dmrPosSetIntervalIdx(2); dmrPosSetFlags(DMR_POS_CFG_F_AFTER_PTT); dmrPosCfgSave(); printf("W same-defaults %d\n", W_writes);   /* R130-EVBCN: типовий -- 2 (15 хв) */
		dmrPosSetIntervalIdx(1); dmrPosCfgSave(); printf("W change %d\n", W_writes);
		dmrPosCfgSave(); printf("W again %d\n", W_writes);
		dmrPosSetIntervalIdx(3); dmrPosSetIntervalIdx(1); dmrPosCfgSave(); printf("W back %d\n", W_writes);
		dmrPosSetServer(0); dmrPosSetServer(16777216); printf("SRV %u\n", (unsigned)dmrPosGetServer());
		dmrPosSetServer(3102); run(1000); printf("W in-session %d\n", W_writes); W_session = 0; run(1000); printf("W out-session %d\n", W_writes);
		printf("BLK"); for (int k = 0; k < 8; k++) printf(" %02X", W_blk[k]); printf("\n");
	}
	else if (!strcmp(s, "S12")) {
		enable(1); registered(); rx(4001, "050822047FFFFFFF5152"); run(30000);
		printf("MARK err t=%u\n", (unsigned)W_now); W_sendRet = -2; rx(4001, "050822047FFFFFFF5152"); run(15000); W_sendRet = 0; run(70000); st("end");
	}
	else if (!strcmp(s, "S13")) {
		enable(1); registered(); run(4500);
		rx(4001, "090E2209010203040506070809343131"); run(15000);
		rx(4001, "0909220412345678333132"); run(15000);
		rx(4001, "090C22047FFFFFFF54625734313C"); run(15UL * 60000UL);
		printf("MARK stop t=%u\n", (unsigned)W_now); rx(4001, "0F0622047FFFFFFF"); run(25UL * 60000UL); st("end");
	}
	else if (!strcmp(s, "S14")) { enable(1); registered(); run(20000); rx(4005, "0002FF00"); run(40UL * 60000UL); st("ref"); printf("MARK ch t=%u\n", (unsigned)W_now); W_ch.rxFreq += 25000; W_ch.txFreq += 25000; run(20000); st("end"); }
	else if (!strcmp(s, "S15")) { enable(1); registered(); run(20000); rxFrom(2550314U, 4001, "050822047FFFFFFF5152"); rxFrom(2550314U, 4005, "000174"); run(30000); st("end"); }
	return 0;
}
'''


def parse(out):
    tx, rxs, marks, sts, other = [], [], {}, {}, []
    for l in out.splitlines():
        p = l.split()
        if not p:
            continue
        if p[0] == "TX":
            tx.append((int(p[1][2:]), int(p[3][5:]), p[4]))
        elif p[0] == "RX":
            rxs.append((int(p[1][2:]), int(p[2][5:]), p[3]))
        elif p[0] == "MARK":
            marks[p[1]] = int(p[2][2:])
        elif p[0] == "ST":
            sts[p[1]] = {kv.split("=")[0]: int(kv.split("=")[1]) for kv in p[2:]}
        else:
            other.append(l)
    return tx, rxs, marks, sts, other


class Build:
    def __init__(self, pos_c=None, pdu_c=None, tag="", harness=None):
        self.ok = False
        self.t = tempfile.mkdtemp(prefix="r127_")
        st = os.path.join(self.t, "stub")
        for k, v in STUBS.items():
            p = os.path.join(st, k)
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "w") as f:
                f.write("#pragma once\n" + v)
        pos = os.path.join(self.t, "dmr_pos.c")
        pdu = os.path.join(self.t, "dmr_pos_pdu.c")
        with open(pos, "w", encoding="utf-8") as f:
            f.write(pos_c if pos_c is not None else rd(os.path.join(SRC, "functions", "dmr_pos.c")))
        with open(pdu, "w", encoding="utf-8") as f:
            f.write(pdu_c if pdu_c is not None else rd(os.path.join(SRC, "functions", "dmr_pos_pdu.c")))
        h = os.path.join(self.t, "h.c")
        with open(h, "w", encoding="utf-8") as f:
            f.write(harness if harness is not None else HARNESS)
        self.exe = os.path.join(self.t, "h")
        cmd = ["gcc", "-std=gnu11", "-O1", "-Wall", "-Wno-unused-function", "-I", st, "-I", INC,
               "-DENABLE_DMR_POS", "-DENABLE_DMR_DATA", "-DENABLE_AES", "-DENABLE_APRS_RX", "-DLANGUAGE_BUILD_UKRAINIAN",
               "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined", h, pos, pdu, "-o", self.exe]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            print("ЗБІРКА ГАРНЕСА ВПАЛА %s:\n%s" % (tag, r.stderr[-3000:]))
            return
        self.warn = r.stderr
        self.ok = True

    def run(self, sc):
        r = subprocess.run([self.exe, sc], capture_output=True, text=True, timeout=120)
        if r.returncode != 0:
            print("сценарій %s впав: %s" % (sc, r.stderr[-1500:]))
        return parse(r.stdout)

    def close(self):
        shutil.rmtree(self.t, ignore_errors=True)


ARS_INIT = "000CF020073235353033313300 00".replace(" ", "")
ARS_REFR = "000CF040073235353033313300 00".replace(" ", "")
KYIV_LATLON = "47C0522315B49D8B0A00"


def ports(tx, p):
    return [x for x in tx if x[1] == p]


def lrrp(tx, prefix):
    return [x for x in tx if x[1] == 4001 and x[2].startswith(prefix)]


def scenarios(b, report=True):
    """Усі сценарії; повертає список провалених міток (для мутантів)."""
    bad = []

    def ok(c, m):
        if report:
            check(c, m)
        if not c:
            bad.append(m)

    # С1
    tx, rx, mk, st, _ = b.run("S1")
    a = ports(tx, 4005)
    t0 = 1100   # перший тік
    ok(len(a) >= 1 and 5000 <= a[0][0] - t0 <= 15100, "С1: перша ARS через 5-15 с після старту (%s)" % ([x[0] - t0 for x in a[:1]],))
    ok(all(x[2] == ARS_INIT for x in a), "С1: ARS = 00 0C F0 20 07 '2550313' 00 00 (Initial), на 255999")
    ok(all(x[0] != 0 for x in a) and len({x for x in tx if True}) == len(tx), "С1: журнал")
    gaps = [round((a[i + 1][0] - a[i][0]) / 1000) for i in range(len(a) - 1)]
    ok(gaps == [30, 60, 120, 240, 480], "С1: повтори через 30 с, 1, 2, 4, 8 хв, потім тиша (%s)" % gaps)
    ok(st.get("end", {}).get("ars") == 3, "С1: стан «нема відповіді» (%s)" % st.get("end"))
    fb = lrrp(tx, "0D17220400000001")
    ok(len(fb) >= 1 and fb[0][0] > a[-1][0] + 59000, "С1: після «нема відповіді» -- запасний звіт 0D з id 00000001 (%s)" % [x[0] for x in fb])
    ok(all(KYIV_LATLON in x[2] for x in fb), "С1: запасний звіт -- позиція Києва, радіус 10 м")
    ok(len(fb) == 1, "С1: запасний -- один (зміна каналу/старт), за інтервалом меню -- нема (R130-EVBCN) (%s)" % [x[0] for x in fb])

    # С2
    tx, rx, mk, st, _ = b.run("S2")
    a = ports(tx, 4005)
    req_t = [x[0] for x in rx if x[1] == 4001][0]
    ans = lrrp(tx, "0B0722047FFFFFFF38")
    ok(len(a) == 1, "С2: ARS одна (відповідь прийшла -- повторів нема): %d" % len(a))
    ok(len(ans) == 1 and req_t < ans[0][0] <= a[0][0] + 10100 + 1000, "С2: відповідь 0B 07 22 04 7FFFFFFF 38 на запит, з правилом 10 с (%s)" %
       [x[0] - a[0][0] for x in ans])
    rep = lrrp(tx, "0D1722047FFFFFFF34")
    ok(len(rep) >= 1 and rep[0][0] - ans[0][0] >= 10000 and rep[0][0] - ans[0][0] <= 10200, "С2: перший звіт з id BM ~10 с після відповіді (%s)" %
       [x[0] - ans[0][0] for x in rep[:1]])
    ok(len(rep) >= 1 and rep[0][2].endswith(KYIV_LATLON) and rep[0][2][18:28] == "1FAB0AE780", "С2: звіт = 0D 17 .. 34 <час 2026-12-05 14:30> 51 Київ 0A 00")
    gaps = [x[0] - y[0] for x, y in zip(rep[1:], rep)]
    ok(len(rep) == 1, "С2: R130-EVBCN -- за 25 хв без PTT лише один звіт (після реєстрації), за запитом сервера звітів нема (%s)" % gaps)
    ok(st.get("req", {}).get("ars") == 2 and st["req"].get("req") == 1 and st["req"].get("srv") == 60, "С2: стан «зареєстр., запит BM: є (60 с)» (%s)" % st.get("req"))
    ok(not lrrp(tx, "0D172204000000"), "С2: запасного нема, поки є запит")

    # С3
    tx, rx, mk, st, _ = b.run("S3")
    rep = lrrp(tx, "0D1722047FFFFFFF")
    gaps = [x[0] - y[0] for x, y in zip(rep[1:], rep)]
    ok(st.get("end", {}).get("srv") == 900, "С3: сервер просить 900 с (31 87 04) (%s)" % st.get("end"))
    ok(len(rep) == 1, "С3: R130-EVBCN -- сервер 15 хв, меню 5 хв: за 50 хв без PTT лише один звіт (після реєстрації) (%s)" % gaps)

    # С4
    tx, rx, mk, st, _ = b.run("S4")
    a = ports(tx, 4005)
    ok(len(a) >= 2 and a[1][2] == ARS_REFR and 1799000 <= a[1][0] - [x[0] for x in rx if x[1] == 4005][0] <= 1801000,
       "С4: через 30 хв після ACK -- ARS Refresh (F0 40) (%s)" % [(x[0], x[2][4:8]) for x in a])
    ok(st.get("refresh", {}).get("req") == 1, "С4: під час оновлення тригер лишається")
    ack2 = [x[0] for x in rx if x[1] == 4005][1]
    later = [x for x in a if x[0] > ack2]
    ok(len(later) >= 1 and 3599000 <= later[0][0] - ack2 <= 3601000 and later[0][2] == ARS_REFR, "С4: ACK BF 02 -> наступне оновлення через 60 хв (%s)" %
       [x[0] - ack2 for x in later])
    ok(len([x for x in a if a[1][0] < x[0] < ack2]) >= 1, "С4: оновлення без відповіді -- повтор через 30 с")

    # С5
    tx, rx, mk, st, _ = b.run("S5")
    a = ports(tx, 4005)
    q = [x[0] for x in rx if x[2] == "000174"][0]
    ok(len(a) == 2 and q <= a[1][0] <= q + 500 and a[1][2] == ARS_INIT, "С5: Query 74 -> реєстрація (Initial) одразу (%s)" % [x[0] - q for x in a[1:]])

    # С6
    tx, rx, mk, st, _ = b.run("S6")
    im = lrrp(tx, "07")
    q = [x[0] for x in rx if x[2].startswith("05")]
    ok(len(im) == 2 and q[0] <= im[0][0] <= q[0] + 500 and im[0][2].startswith("071722047FFFFFFF34") and im[0][2].endswith(KYIV_LATLON),
       "С6: Immediate -> звіт 07 з id запиту одразу (%s)" % [x[2] for x in im])
    ok(len(im) == 2 and im[1][2] == "0708220400000042" + "3710", "С6: без позиції -> 07 08 22 04 00000042 37 10 (нема фіксу)")

    # С7
    tx, rx, mk, st, _ = b.run("S7")
    ackt = [x[0] for x in rx if x[1] == 4005][0]
    fb = lrrp(tx, "0D17220400000001")
    ok(len(fb) >= 1 and 60000 <= fb[0][0] - ackt <= 60200, "С7: запасний 0D id 00000001 через 60 с після ACK ARS (%s)" % [x[0] - ackt for x in fb])
    ok(st.get("fb", {}).get("req") == 2, "С7: стан «запасний» (%s)" % st.get("fb"))
    ok(lrrp(tx, "0B0722047FFFFFFF38") and st.get("end", {}).get("req") == 1, "С7: запит BM -> відповідь і стан «є»")
    ok(len(fb) == 1, "С7: після запиту BM запасних більше нема (%d)" % len(fb))

    # С8
    tx, rx, mk, st, _ = b.run("S8")
    rep = lrrp(tx, "0D")
    def between(a_, b_):
        return [x for x in rep if a_ <= x[0] < b_]
    p1 = between(mk["ptt1"], mk["ptt2"])
    ok(len(p1) == 1 and 6900 <= p1[0][0] - mk["ptt1"] <= 8000, "С8: після PTT (15 хв від звіту, інтервал меню 10 хв) -- один звіт ~2 с після спаду (%s)" %
       [x[0] - mk["ptt1"] for x in p1])
    p2 = between(mk["ptt2"], mk["ptt2"] + 3 * 60000 + 16000)
    ok(len(p2) == 0, "С8: повторне PTT за 3 хв -- нема (%d)" % len(p2))
    p3 = between(mk["ptt3"], mk["ptt3"] + 16000)
    ok(len(p3) == 0, "С8: «Після PTT: Ні» -- нема (%d)" % len(p3))
    ok(st.get("end", {}).get("srv") == 3600, "С8: сервер 3600 с (31 9C 10)")

    # С9
    for q in ("AES", "ANALOG", "SCAN", "APRS", "HOTSPOT", "CPS", "DW", "RXONLY", "OFF"):
        tx, rx, mk, st, _ = b.run("Q_" + q)
        quiet = [x for x in tx if mk["quiet"] < x[0] < mk["back"]]
        ok(len(quiet) == 0, "С9 %s: ні ARS, ні звітів, ні відповідей (%d пакетів)" % (q, len(quiet)))
        ok(st.get("quiet", {}).get("ars") == 0, "С9 %s: стан «вимк» (%s)" % (q, st.get("quiet")))
        back = [x for x in tx if x[0] >= mk["back"]]
        ok(len(back) >= 1 and back[0][1] == 4005 and 5000 <= back[0][0] - mk["back"] <= 5200 and back[0][2] == ARS_INIT,
           "С9 %s: повернення -> ARS Initial через ~5 с (%s)" % (q, [(x[0] - mk["back"], x[1]) for x in back[:1]]))
    tx, rx, mk, st, _ = b.run("HOLD")
    for k, what in (("busy", "шлях даних зайнятий (прийом / квитанція / запис)"), ("lowbat", "низький заряд"), ("tx", "іде передача")):
        during = [x for x in tx if mk[k] < x[0] < mk[k + "_off"]]
        right = [x for x in tx if mk[k + "_off"] <= x[0] <= mk[k + "_off"] + 200]
        ok(len(during) == 0 and len(right) == 1 and right[0][1] == 4005, "С9: %s -- ARS відкладено, не скинуто, одразу після (%d / %d)" % (what, len(during), len(right)))

    # С10
    tx, rx, mk, st, _ = b.run("S10")
    a = ports(tx, 4005)
    ch = [x for x in a if x[0] >= mk["ch"] and x[0] < mk["knob"]]
    ok(len(ch) == 1 and 5000 <= ch[0][0] - mk["ch"] <= 5200 and ch[0][2] == ARS_INIT, "С10: зміна каналу -> ARS через 5 с (%s)" % [x[0] - mk["ch"] for x in ch])
    ok(st.get("ch", {}).get("req") == 0, "С10: тригер старого каналу знято")
    kn = [x for x in a if mk["knob"] <= x[0] < mk["ts"]]
    ok(len(kn) == 1 and 5000 <= kn[0][0] - mk["knob_end"] + 1000 <= 5300, "С10: ручка VFO, 10 змін за 10 с -> одна ARS, 5 с після останньої (%s)" %
       [x[0] - mk["knob_end"] for x in kn])
    ok(len([x for x in a if mk["ts"] <= x[0] < mk["cc"]]) == 1 and len([x for x in a if x[0] >= mk["cc"]]) == 1, "С10: зміна TS і CC -- теж реєстрація")

    # С11
    tx, rx, mk, st, other = b.run("S11")
    o = {}
    for l in other:
        p = l.split()
        o[" ".join(p[:2]) if p[0] in ("CFG", "W") else p[0]] = p[1:] if p[0] not in ("CFG", "W") else p[2:]
    ok(o.get("CFG none") == ["2", "2", "255999"], "С11: блоку нема -> вимк., після PTT -- так, 15 хв (R130-EVBCN), 255999 (%s)" % o.get("CFG none"))
    ok(o.get("CFG v2") == ["2", "2", "255999"], "С11: інша версія -> типові")
    ok(o.get("CFG bad") == ["3", "2", "255999"], "С11: індекс 7 -> типовий; сервер 0 -> типовий; зайві біти прапорців відкинуто (%s)" % o.get("CFG bad"))
    ok(o.get("CFG big") == ["1", "4", "255999"], "С11: сервер > 16777215 -> типовий (%s)" % o.get("CFG big"))
    ok(o.get("CFG ok") == ["1", "3", "2528811"], "С11: чинний блок читається (%s)" % o.get("CFG ok"))
    ok(o.get("W same-defaults") == ["0"], "С11: типові значення без блока -- не пишемо (%s)" % o.get("W same-defaults"))
    ok(o.get("W change") == ["1"] and o.get("W again") == ["1"] and o.get("W back") == ["1"], "С11: запис лише при зміні (%s %s %s)" %
       (o.get("W change"), o.get("W again"), o.get("W back")))
    ok(o.get("SRV") == ["255999"], "С11: сервер 0 / 16777216 не приймається")
    ok(o.get("W in-session") == ["1"] and o.get("W out-session") == ["2"], "С11: змінене -- записано, коли сесія «Налаштувань» закрилась (%s %s)" %
       (o.get("W in-session"), o.get("W out-session")))
    ok(o.get("BLK") == ["01", "02", "01", "00", "1E", "0C", "00", "00"], "С11: блок 21 = 01 02 01 00 1E0C0000 (3102 LE) (%s)" % o.get("BLK"))

    # С12
    tx, rx, mk, st, _ = b.run("S12")
    tt = sorted(x[0] for x in tx)
    ok(all((b_ - a_) >= 10000 for a_, b_ in zip(tt, tt[1:])), "С12: між пакетами >= 10 с (%s)" % [b_ - a_ for a_, b_ in zip(tt, tt[1:])][:6])
    after = [x for x in tx if x[0] > mk["err"]]
    ok(len(after) >= 1 and after[0][0] - mk["err"] >= 60000, "С12: після помилки постановки -- наступний пакет не раніше 60 с (%s)" %
       [x[0] - mk["err"] for x in after[:1]])

    # С13
    tx, rx, mk, st, _ = b.run("S13")
    ok(len(lrrp(tx, "0B02370A")) == 1, "С13: request-id 9 Б -> 0B 02 37 0A (без id)")
    ok(len(lrrp(tx, "0B0822041234567837 0A".replace(" ", ""))) == 1, "С13: одноразовий (33) -> 0B .. 37 0A з id")
    stop = lrrp(tx, "110722047FFFFFFF38")
    ok(len(stop) == 1, "С13: Stop -> 11 07 22 04 7FFFFFFF 38")
    trig_after = [x for x in lrrp(tx, "0D1722047FFFFFFF") if x[0] > mk["stop"]]
    ok(len(trig_after) == 0, "С13: після Stop звітів з id BM нема (%d)" % len(trig_after))
    ok(len([x for x in lrrp(tx, "0D") if x[0] > mk["stop"]]) == 0, "С13: після Stop без PTT -- жодного звіту, і запасного теж (R130-EVBCN)")

    # С14
    tx, rx, mk, st, _ = b.run("S14")
    ref = [x[0] for x in rx if x[2] == "0002FF00"][0]
    ok(not [x for x in tx if ref < x[0] < mk["ch"]], "С14: відмова -> тиша (ні ARS, ні запасного)")
    ok(st.get("ref", {}).get("ars") == 4, "С14: стан «відмова»")
    ok(len([x for x in tx if x[0] >= mk["ch"] and x[1] == 4005]) == 1, "С14: зміна каналу -> реєстрація знову")

    # С15
    tx, rx, mk, st, _ = b.run("S15")
    rxt = [x[0] for x in rx if x[1] == 4001][0]
    ok(not [x for x in tx if x[0] > rxt and (x[2].startswith("07") or x[1] == 4005)], "С15: запит / Query від іншої рації -- без відповіді")
    return bad


def static_checks():
    sms = rd(os.path.join(SRC, "functions", "dmr_sms.c"))
    tick = sms[sms.index("void dmrSmsRxTick(void)"):]
    i_disp = tick.index("dport == DMR_SMS_PORT_ARS")
    i_crc = tick.index("dmrSmsPduCrc32(pdu, pduLen)")
    i_dedup = tick.index("int isDuplicate = 0;")
    i_text = tick.index("dmr_sms_text_from_plaintext(")
    check(i_crc < i_disp < i_dedup < i_text, "Ст1: розгалуження ARS/LRRP -- після CRC32, до дедуплікації й розбору тексту")
    check("if ((enc == 0U) && (pduLen >= 28)" in tick, "Ст2: шифровані на 4001/4005 не розбираються")
    aes = rd(os.path.join(SRC, "crypto", "dmr_aes.c"))
    f = aes[aes.index("int dmr_sms_text_from_plaintext("):]
    f = f[:f.index("\n}\n")]
    check("(dport != 4007U) && (dport != 5016U)" in f and f.index("dport") < f.index("for (i = 38"), "Ст3: текст SMS -- лише з порту 4007 (і 5016, як було)")
    cp = rd(os.path.join(INC, "functions", "codeplug.h"))
    check("CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG = 21" in cp, "Ст4: codeplug.h -- блок 21")
    sys.path.insert(0, HERE)
    import custom_region as cr
    check(cr.BLOCK_TYPES.get(21, (None,))[0] == "DMR_POS_CFG" and cr.BLOCK_TYPES[21][4] == "setting", "Ст5: custom_region.py -- 21 DMR_POS_CFG")
    mk = rd(os.path.join(FW, "Makefile"))
    check("ifeq ($(ENABLE_DMR_POS),1)\nDEFS += -DENABLE_DMR_POS\nendif" in mk, "Ст6: Makefile ENABLE_DMR_POS")
    yml = rd(os.path.join(ROOT, ".github", "workflows", "build.yml"))
    lines = [l for l in yml.splitlines() if "ENABLE_DMR_POS" in l]
    check(len(lines) == 1 and "LANGUAGE_UKRAINIAN=1" in lines[0] and "ENABLE_APRS_RX=1" in lines[0], "Ст7: ENABLE_DMR_POS=1 лише в build-ukrainian (%d рядків)" % len(lines))
    sc = rd(os.path.join(HERE, "syntax_check.sh"))
    check(re.search(r"^CONFIGS=\(.* DMRPOS DMRPOSEN DMRPOSBARE[ )]", sc, re.M) is not None, "Ст8: syntax_check -- DMRPOS/DMRPOSEN/DMRPOSBARE")
    menu = rd(os.path.join(SRC, "user_interface", "menuAprsSettings.c"))
    # R132-POSCELLS: перед AS_D_ON під POS_CELLS стоїть рядок лише для читання «Позиції нема!» (R137: видно лише без позиції); решту переліку не зачеплено
    m132 = re.search(r"asRowsDmrPos\[\] = \{\s*#if defined\(POS_CELLS\)\s*AS_S_NOPOS,[^\n]*\n#endif\s*AS_D_ON,", menu)
    check(m132 is not None, "Ст9а (R132): у «DMR-маяк» перший рядок -- «Позиції нема!» (AS_S_NOPOS) лише під POS_CELLS")
    menu = re.sub(r"asRowsDmrPos\[\] = \{\s*#if defined\(POS_CELLS\)\s*AS_S_NOPOS,[^\n]*\n#endif\s*AS_D_ON,", "asRowsDmrPos[] = { AS_D_ON,", menu)
    check("asRowsDmrPos[] = { AS_D_ON, AS_D_INT, AS_D_PTT, AS_D_SRV, AS_D_ARS, AS_D_REQ, AS_D_EVT, AS_D_DTX, AS_D_WHY, AS_D_RX, AS_D_WAKE, AS_D_RESP, AS_D_NAM, AS_D_C9 }" in menu,   # R129-CRC: + «CRC9»
          "Ст9: меню -- 6 рядків «DMR-маяк» (без формату й типу виклику) + «Звіт» R130-EVBCN + 3 рядки діагностики R127-FIX1 + 3 R127-FIX2 (R127-FIX3: «Квит.» -> «Відп.»)")
    check(menu.count("dmrPosCfgSave();") >= 2, "Ст10: блок 21 пишеться при виході з групи й з «Налаштувань»")
    am = rd(os.path.join(SRC, "applicationMain.c"))
    i_rx = am.index("dmrSmsRxTick();")
    i_pos = am.index("dmrPosTick();")
    check(i_rx < i_pos, "Ст11: dmrPosTick() після dmrSmsRxTick()")
    ua = open(os.path.join(INC, "user_interface", "languages", "aprsmode_ua.h"), "rb").read().decode("cp1251")
    check('#define DPOS_G_TITLE         "DMR-маяк"' in ua, "Ст12: aprsmode_ua.h (cp1251) -- «DMR-маяк»")
    pos = rd(os.path.join(SRC, "functions", "dmr_pos.c"))
    arr = re.findall(r"^static\s+(?:const\s+)?\w+\s+\w+\[[^\]]+\]", pos, re.M)
    check(arr == ["static uint8_t  s_rid[DMR_POS_RID_MAX]", "static const uint16_t ARS_RETRY_S[5]"] or
          sorted(arr) == sorted(["static uint8_t  s_rid[DMR_POS_RID_MAX]", "static const uint16_t ARS_RETRY_S[5]"]),
          "Ст13: у RAM службі -- лише масив request-id[8] (решта -- константи у флеші): %s" % arr)
    check("DMR_AES_CCM" not in pos, "Ст14: служба нічого не кладе в CCM")


MUTANTS_POS = [
    ("request-id не echo (відповідь з id запасного)",
     "int n = dmrPosLrrpBuildAnswer((s_pend & PD_STOP_ANS) ? DMR_POS_DOC_STOP_ANSWER : DMR_POS_DOC_START_ANSWER, s_rid, s_ridLen, DMR_POS_RES_OK, out);",
     "static const uint8_t X1[4] = { 0, 0, 0, 1 }; int n = dmrPosLrrpBuildAnswer((s_pend & PD_STOP_ANS) ? DMR_POS_DOC_STOP_ANSWER : DMR_POS_DOC_START_ANSWER, X1, 4, DMR_POS_RES_OK, out);"),
    ("запасний без перевірки 60 с",
     "return ((s_ars == DMR_POS_ARS_REG) && timeReached(now, s_tReg + DP_FALLBACK_MS)) ? 1 : 0;",
     "return (s_ars == DMR_POS_ARS_REG) ? 1 : 0;"),
    ("AES-канал не глушить",
     "if ((k >= 1U) && (k < DMR_AES_MAX_KEYS))                  { return 1; }",
     "if ((k >= 1U) && (k < 1U))                  { return 1; }"),
    ("повтори ARS без подвоєння (усі по 30 с)",
     "return (tries < 5U) ? ((uint32_t)ARS_RETRY_S[tries] * 1000U) : DP_ARS_LAST_WAIT_MS;",
     "return (tries < 5U) ? 30000U : DP_ARS_LAST_WAIT_MS;"),
    ("без правила 10 с",
     "s_tPkt = now + ((r == 0) ? DP_PKT_GAP_MS : DP_ERR_GAP_MS);",
     "s_tPkt = now + ((r == 0) ? 100U : DP_ERR_GAP_MS);"),
    ("ручка VFO: затримка не відсувається (шквал)",
     "			s_chHash = h;\n			resetSession();\n			s_tArs = now + delay;",
     "			if (s_chHash == 0U || (s_st & ST_ARS_SENT)) { resetSession(); s_tArs = now + delay; }\n			s_chHash = h;"),
    ("після PTT без перевірки інтервалу меню",
     "if (ready && (((s_st & (ST_EVENT | ST_REPORTED)) != ST_REPORTED) || timeReached(now, s_tRep + menuIntMs())))",
     "if (ready)"),
    ("запит від будь-кого",
     "|| (peer != s_cfgServer) ||", "||"),
]
MUTANTS_PDU = [
    ("довжина ARS разом із полем", "out[1] = (uint8_t)((n - 2) & 0xFF);", "out[1] = (uint8_t)(n & 0xFF);"),
    ("широта без знакового біта", "raw |= 0x80000000U;                           /* південь */", "raw = 0U - raw;"),
    ("час: місяць не з того біта", "((uint64_t)m << 22)", "((uint64_t)m << 21)"),
]


def run_pdu_ctest(pdu_c):
    """tests/test_dmr_pos_pdu.c з (мутованим) dmr_pos_pdu.c -> True, якщо тест пройшов."""
    with tempfile.TemporaryDirectory() as t:
        p = os.path.join(t, "dmr_pos_pdu.c")
        with open(p, "w", encoding="utf-8") as f:
            f.write(pdu_c)
        exe = os.path.join(t, "x")
        r = subprocess.run(["gcc", "-std=gnu11", "-O2", "-I", INC, "-I", os.path.join(INC, "crypto"), "-DENABLE_AES", "-DENABLE_DMR_DATA", "-DDMR_POS_HOST_TEST",
                            os.path.join(TESTS, "test_dmr_pos_pdu.c"), p, os.path.join(SRC, "functions", "dmr_sms_pdu.c"),
                            os.path.join(SRC, "functions", "dmr_sms_text.c"), "-o", exe], capture_output=True, text=True)
        if r.returncode != 0:
            return None
        return subprocess.run([exe], capture_output=True, text=True).returncode == 0


def run_rx_ctest(sms_c):
    """tests/test_dmr_pos_rx.c зі (мутованим) dmr_sms.c -> True, якщо тест пройшов. Прапорці -- як у run_tests.sh."""
    fwi = ("-I{fw}/tools/hoststub -include {fw}/tools/hoststub/host_compat.h -I{fw} -I{fw}/Core/Inc -I{fw}/Drivers/CMSIS/Device/ST/STM32F4xx/Include "
           "-I{fw}/Drivers/CMSIS/Include -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc/Legacy "
           "-I{fw}/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc -I{fw}/Middlewares/ST/STM32_USB_Device_Library/Core/Inc "
           "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 -I{fw}/Middlewares/Third_Party/FreeRTOS/Source/include "
           "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F -I{fw}/USB_DEVICE/App -I{fw}/USB_DEVICE/Target "
           "-I{fw}/application/include").format(fw=FW).split()
    flags = ("-O2 -Wall -Wextra -std=gnu11 -DENABLE_AES -DENABLE_DMR_DATA -DENABLE_CALL_REPLAY -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MDUV380 "
             "-DPLATFORM_VARIANT_UV380_PLUS_10W -DNDEBUG -DLANGUAGE_BUILD_UKRAINIAN -DENABLE_DUAL_CHANNEL -DENABLE_APRS_RX -DENABLE_DMR_POS "
             "-Wno-unused-parameter -Wno-sign-compare -Wno-unused-function -Wno-unused-variable").split()
    with tempfile.TemporaryDirectory() as t:
        p = os.path.join(t, "dmr_sms.c")
        with open(p, "w", encoding="utf-8") as f:
            f.write(sms_c)
        exe = os.path.join(t, "x")
        srcs = [os.path.join(TESTS, "test_dmr_pos_rx.c"), p] + [os.path.join(SRC, x) for x in (
            "functions/dmr_pos_pdu.c", "functions/dmr_sms_fix.c", "functions/dmr_sms_pdu.c", "crypto/dmr_aes.c", "functions/dmr_sms_text.c")]
        r = subprocess.run(["gcc"] + flags + ["-I", INC, "-I", os.path.join(INC, "crypto")] + fwi + srcs + ["-o", exe, "-lm"], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stderr[-2000:])
            return None
        return subprocess.run([exe], capture_output=True, text=True, timeout=120).returncode == 0


MUTANTS_SMS = [
    ("розгалуження SMS після дедуплікації",
     None),   # особлива обробка: блок переносимо за дедуплікацію
    ("маяк confirmed за «Режимом TX SMS» (як до R127-FIX3)",
     ("	int n = dmrSmsPduBuildUnconf(s_txQ, DMR_DATA_MAX_BURSTS, pt, ptLen, src, dst, 0, 0, 0);",
      "	int n = (dmrSmsTxMode() != 0) ? buildConfirmedQueue(s_txQ, dmrSmsTxMode(), pt, ptLen, src, dst, 0, 0, 0) : dmrSmsPduBuildUnconf(s_txQ, DMR_DATA_MAX_BURSTS, pt, ptLen, src, dst, 0, 0, 0);")),
    ("шифровані на 4001 теж у службу", ("if ((enc == 0U) && (pduLen >= 28)", "if ((pduLen >= 28)")),
    ("картка B квитується", ("if (ackReq && forUs && !group && !onB)", "if (ackReq && forUs && !group)")),
]


def main():
    print("test_r127dmrpos:")
    static_checks()
    if not HAVE_GCC:
        print("ПРОПУСК: нема gcc -- сценарії й мутанти не запускались")
        FAILS.append("нема gcc")
    else:
        b = Build(tag="справжній")
        check(b.ok, "гарнес служби зібрано (СПРАВЖНІ dmr_pos.c, dmr_pos_pdu.c)")
        if b.ok:
            check("warning" not in b.warn, "гарнес без попереджень: %s" % b.warn[:500])
            try:
                scenarios(b, report=True)
            except (IndexError, KeyError, ValueError) as e:
                import traceback
                traceback.print_exc()
                check(False, "сценарій обірвався: %r" % e)
        b.close()

        pos0 = rd(os.path.join(SRC, "functions", "dmr_pos.c"))
        pdu0 = rd(os.path.join(SRC, "functions", "dmr_pos_pdu.c"))
        for name, a, z in MUTANTS_POS:
            check(pos0.count(a) == 1, "мутант «%s»: місце знайдено" % name)
            mb = Build(pos_c=pos0.replace(a, z), tag=name)
            check(mb.ok, "мутант «%s»: зібрався (ловиться поведінкою, а не помилкою збірки)" % name)
            try:
                caught = mb.ok and bool(scenarios(mb, report=False))
            except (IndexError, KeyError, ValueError):
                caught = True   # сценарій не знайшов очікуваного пакета -- теж «спіймано»
            mb.close()
            check(caught, "мутант dmr_pos.c «%s» ловиться" % name)
        for name, a, z in MUTANTS_PDU:
            check(pdu0.count(a) == 1, "мутант «%s»: місце знайдено" % name)
            r = run_pdu_ctest(pdu0.replace(a, z))
            check(r is False, "мутант dmr_pos_pdu.c «%s» ловиться test_dmr_pos_pdu (%s)" % (name, r))
        check(run_pdu_ctest(pdu0) is True, "test_dmr_pos_pdu на незміненому коді -- пройшов")

        sms0 = rd(os.path.join(SRC, "functions", "dmr_sms.c"))
        check(run_rx_ctest(sms0) is True, "test_dmr_pos_rx на незміненому dmr_sms.c -- пройшов")
        for name, rep in MUTANTS_SMS:
            if rep is None:
                a = sms0.index("	/* R127-DMRPOS: службові датаграми MOTOTRBO")
                z = sms0.index("	/* Дедуплікація (Task #34)")
                blk = sms0[a:z]
                rest = sms0[:a] + sms0[z:]
                k = rest.index("	/* Link-layer квитанція: блоки прийнято цілими")
                mut = rest[:k] + blk + rest[k:]
            else:
                check(sms0.count(rep[0]) == 1, "мутант «%s»: місце знайдено" % name)
                mut = sms0.replace(rep[0], rep[1])
            r = run_rx_ctest(mut)
            check(r is False, "мутант dmr_sms.c «%s» ловиться test_dmr_pos_rx (%s)" % (name, r))

    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    if FAILS:
        print("ПРОВАЛ")
        sys.exit(1)
    print("OK")


if __name__ == "__main__":
    main()
