/*
 * test_dmr_pos_rx.c -- R127-DMRPOS: шлях прийому SMS (СПРАВЖНІЙ functions/dmr_sms.c з DMR_POS) розрізняє службові датаграми MOTOTRBO.
 *  - ARS (UDP 4005) і LRRP (UDP 4001), приватно нам від сервера: у dmrPosRxUdp() (тут -- запис викликів), НЕ у сховище SMS, без банера;
 *    CONFIRMED -- link-ACK іде (BM чекає квитанцію);
 *  - вони не чіпають дедуплікацію SMS (повтор того самого SMS після ARS лишається дублікатом);
 *  - SMS на 4007 -- як і раніше (запис, текст, банер); шифрований PDU на 4001 -- не розбирається як ARS/LRRP;
 *  - «Подвійний прийом», рація на картці B: запит не квитується і не передається службі;
 *  - TX: пакет маяка (dmrSmsSendUdp) -- R127-FIX3 (рішення 14) ЗАВЖДИ unconfirmed rate-1/2, квитанції не чекає, «SMS доставлено» не чіпає.
 * R127-FIX3 (п.13-19): розбір Response за o9 (ACK / NACK / SACK, еталони з заліза), «доставлено» лише на ACK з нашим N(S), NACK/SACK ->
 * повтор SMS 1 раз -> «не доставлено»; наша квитанція на пакет BM `43 4A 26 EA 29 04 BE D7 83 88` -> `01 40 04 BE D7 26 EA 29 00 08`, у TS каналу;
 * Idle-burst-и ретранслятора (hang time) квитанцію не затримують.
 * Пакети -- справжні: черга, яку будує dmrSmsSendUdp()/dmrSmsPduBuildUnconf() «відправника», подається в dmrSmsRxBurst() (петля TX -> RX).
 * Заглушки заліза -- як у test_dmr_sms_peerb.c.
 */
#include <string.h>
#include "functions/dmr_sms.h"
#include "functions/dmr_sms_pdu.h"
#include "functions/dmr_data.h"
#include "functions/dmr_pos.h"
#include "functions/dmr_pos_pdu.h"
#include "functions/settings.h"
#include "functions/codeplug.h"
#include "functions/trx.h"
#include "functions/sound.h"
#include "functions/ticks.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiGlobals.h"
#include "crypto/dmr_aes.h"
#include "crypto/dmr_aes_hook.h"

#if !defined(DMR_POS)
#error "test_dmr_pos_rx: потрібен DMR_POS (-DENABLE_DMR_POS -DENABLE_APRS_RX -DLANGUAGE_BUILD_UKRAINIAN)"
#endif

static int s_onB;
bool uiChannelModeDualOnCardB(void) { return s_onB != 0; }

/* ---- служба маяка: лише записуємо, що їй віддав шлях SMS ---- */
static int      s_posCalls;
static uint32_t s_posPeer;
static uint16_t s_posPort;
static uint8_t  s_posBuf[128];
static int      s_posLen;
void dmrPosRxUdp(uint32_t peer, uint16_t port, const uint8_t *p, int len)
{
	s_posCalls++; s_posPeer = peer; s_posPort = port; s_posLen = len;
	memcpy(s_posBuf, p, (size_t)((len < (int)sizeof s_posBuf) ? len : (int)sizeof s_posBuf));
}
/* R127-FIX3: таймслот каналу маяка і «таймслот на одну передачу» (dmr_data) -- модель */
static int s_chanTs = 1, s_setTs = -1, s_setTsCalls;
int  dmrPosChannelTs(void) { return s_chanTs; }
void dmrDataTxSetTs(int ts) { s_setTs = ts; s_setTsCalls++; }

/* ============================ заглушки заліза ============================ */
static uint32_t s_now = 1000;
uint32_t ticksGetMillis(void) { return s_now; }

uint32_t trxDMRID = 0x26EA0F;                 /* форк */
uint32_t trxTalkGroupOrPcId = 9;
volatile bool trxIsTransmitting = false;
volatile int  settingsUsbMode = 0;   // R135-HOTSPOT: dmr_sms.c перевіряє режим Hotspot
static CodeplugChannel_t s_chan;
CodeplugChannel_t *currentChannelData = &s_chan;
CodeplugRxGroup_t currentRxGroupData;
const int16_t MELODY_ACK_BEEP[1] = { 0 };
const int16_t MELODY_SMS_RECEIVED_BEEP[1] = { 0 };

bool settingsIsOptionBitSet(bitfieldOptions_t bit) { (void)bit; return false; }
uint8_t codeplugChannelGetFlag(CodeplugChannel_t *c, ChannelFlag_t f) { (void)c; (void)f; return 0; }
/* ui2: блок режиму TX SMS (1 байт) моделюємо окремо; -1 -- блоку ще немає (нова установка). */
static int s_txModeStored = -1;
static uint8_t s_flash[1352];
static int     s_flashValid;
bool codeplugGetOpenGD77CustomDataBounded(CodeplugCustomDataType_t t, uint8_t *b, int m)
{
	if ((t == CODEPLUG_CUSTOM_DATA_TYPE_SMS_TX_MODE) && (s_txModeStored >= 0) && (m >= 1)) { b[0] = (uint8_t)s_txModeStored; return true; }
	if ((t == CODEPLUG_CUSTOM_DATA_TYPE_MESSAGES) && s_flashValid) { memcpy(b, s_flash, (size_t)((m < 1352) ? m : 1352)); return true; }
	return false;
}
/* Запис у флеш на рації блокує головний цикл на сотні мс. Рахуємо, скільки записів припало
 * на вікно «квитанція в черзі -> ключування/передача» (diag5: саме вони давали етап 2 = 228 мс). */
static int      s_txLoads;
static uint32_t s_txLoadMs;
#define TX_BUSY_MS 150   /* модель: 15 мс до ключування + ~135 мс передачі квитанції */
static int s_flashWrites, s_flashInTxWindow;
bool codeplugSetOpenGD77CustomData(CodeplugCustomDataType_t t, uint8_t *b, int l)
{
	if (t == CODEPLUG_CUSTOM_DATA_TYPE_SMS_TX_MODE) { s_txModeStored = b[0]; return true; }
	if (t == CODEPLUG_CUSTOM_DATA_TYPE_MESSAGES) { memcpy(s_flash, b, (size_t)((l < 1352) ? l : 1352)); s_flashValid = 1; }
	s_flashWrites++;
	if ((s_txLoads > 0) && ((s_now - s_txLoadMs) < TX_BUSY_MS)) { s_flashInTxWindow++; }
	return true;
}
void displayLightTrigger(bool k) { (void)k; }
static int s_notes;
void uiNotificationShow(uiNotificationType_t t, uiNotificationID_t i, uint32_t ms, const char *m, bool r)
{ (void)t; (void)i; (void)ms; (void)m; (void)r; s_notes++; }
void soundSetMelody(const int16_t *m) { (void)m; }
int dmrAesEnsureCustomDataRegion(void) { return 1; }
void dmrAesLoadKeys(void) { }
uint8_t dmrAesTxKeyId(void) { return 0; }
/* ui6: час запису SMS -- годинник рації (секунди UTC). */
static time_t_custom s_rtc = 1791235800U;   /* 2026-10-05 21:30:00 UTC */
time_t_custom getRtcTime_custom(void) { return s_rtc; }

/* data-TX: лише фіксуємо, коли й що поставлено в ефір (квитанція). */
static uint8_t  s_txQ[64];
/* Модель dmr_data: після Load черга «зайнята» (Busy) ще до ключування; Active -- з 15-ї мс. */
static int txWindow(uint32_t from) { return (s_txLoads > 0) && ((s_now - s_txLoadMs) >= from) && ((s_now - s_txLoadMs) < TX_BUSY_MS); }
int  dmrDataTxActive(void) { return txWindow(15); }
int  dmrDataTxBusy(void)   { return txWindow(0); }
void dmrDataTxDiag(uint16_t out[4]) { memset(out, 0, 4 * sizeof out[0]); }
void dmrDataTxDiagReset(void) { }
uint32_t dmrDataTxLastKeyMs(void) { return 0; }
uint32_t dmrDataTxLastSlotStartMs(void) { return 0; }
uint32_t dmrDataTxLastStartMs(void) { return ((s_txLoads > 0) && ((s_now - s_txLoadMs) >= 20)) ? (s_txLoadMs + 20) : 0; }
/* R127-FIX2: результат передачі (functions/dmr_data_txr.h) -- модель: тест сам керує лічильником і результатом (типово OK) */
static uint8_t  s_txrSeq, s_txrRes = 1;
static uint16_t s_txrWake;
uint8_t dmrDataTxSeq(void) { return s_txrSeq; }
uint8_t dmrDataTxLastResult(uint16_t *w) { if (w != NULL) { *w = s_txrWake; } return s_txrRes; }
const int16_t MELODY_ERROR_BEEP[1] = { 0 };
/* ui2: наше SMS -- яку чергу побудовано (перший data-заголовок) і чи швидкий кінець. */
static uint8_t s_sendHdr0;
static int     s_sendFast = -1;
static uint8_t s_cap[DMR_DATA_MAX_BURSTS * BURST_STRIDE];   /* R127: остання поставлена черга -- для петлі TX -> RX */
static int     s_capN;
static void noteSend(const uint8_t *b, uint8_t n, int fast)
{
	s_capN = n;
	memcpy(s_cap, b, (size_t)n * BURST_STRIDE);
	s_sendFast = fast;
	s_sendHdr0 = 0;
	for (int i = 0; i < n; i++) { if (b[i * BURST_STRIDE] == DTB_DATA_HEADER) { s_sendHdr0 = b[i * BURST_STRIDE + 1]; break; } }
}
void dmrDataTxLoad(const uint8_t *b, uint8_t n) { noteSend(b, n, 0); }
void dmrDataTxLoadFast(const uint8_t *b, uint8_t n) { noteSend(b, n, 1); }
int  dmrDataTxLoadDelayedEx(const uint8_t *b, uint8_t n, uint16_t d, int f)
{
	(void)d; (void)f;
	s_txLoads++; s_txLoadMs = s_now;
	memcpy(s_txQ, b, (n * BURST_STRIDE) < (int)sizeof s_txQ ? (size_t)(n * BURST_STRIDE) : sizeof s_txQ);
	return 1;
}


/* ============================ запис BBD_0004 ============================= */
static const uint8_t HDR[12] = { 0x43,0x4c,0x26,0xea,0x0f,0x26,0xea,0x29,0x84,0x08,0xa8,0x51 };
static const uint8_t BLK[4][18] = {
	{ 0x01,0xee,0x45,0x00,0x00,0x30,0x00,0x00,0x00,0x00,0x40,0x11,0x8e,0x38,0x0c,0x26,0xea,0x29 },
	{ 0x02,0x3a,0x0c,0x26,0xea,0x0f,0x0f,0xa7,0x0f,0xa7,0x00,0x1c,0x6f,0xc9,0x00,0x12,0xe0,0x00 },
	{ 0x05,0x7a,0x99,0x04,0x0d,0x00,0x0a,0x00,0x48,0x00,0x65,0x00,0x6c,0x00,0x6c,0x00,0x6f,0x00 },
	{ 0x07,0xb2,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xec,0xfc,0x3c,0xeb },
};
#define SLOT_MS 60   /* DMO: один burst відправника раз на 60 мс */

static void mainLoopFor(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t++) { s_now++; dmrSmsRxTick(); }
}

/* Одна спроба стокової: 14 CSBK-преамбул, заголовок, 4 блоки rate-3/4, TERM_LC.
 * blk -- які блоки слати (diag6: зіпсовані/переставлені), hwOk -- біт i: HW CRC блока i «валідний». */
static void attemptEx(const uint8_t (*blk)[18], uint8_t hwOk)
{
	uint8_t csbk[12] = { 0xbd,0x00,0x80,0x00,0x26,0xea,0x0f,0x26,0xea,0x29,0,0 };
	for (int i = 0; i < 14; i++)
	{
		dmrSmsRxDiagBurst(3, 1);              /* CSBK у SMS-збирач не йде, лише лічильник/тиша */
		(void)csbk;
		mainLoopFor(SLOT_MS);
	}
	dmrSmsRxDiagBurst(6, 1);
	if (dmrSmsRxHdrAccept(1, HDR)) { dmrSmsRxBurst(6, HDR); }
	mainLoopFor(SLOT_MS);
	for (int b = 0; b < 4; b++)
	{
		dmrSmsRxDiagBurst(8, (hwOk >> b) & 1); /* rate-3/4: HW CRC зазвичай «поганий» -- як у полі */
		dmrSmsRxBurst(8, blk[b]);
		mainLoopFor(SLOT_MS);
	}
	/* CRC-валідний TERM_LC: гілка термінатора в ISR -> dmrSmsRxReset() і вихід ДО SMS-хука. */
	dmrSmsRxReset();
	mainLoopFor(SLOT_MS);
}
static void attempt(void) { attemptEx(BLK, 0); }



static int fails = 0;
#define CHECK(c, ...) do { if (c) { printf("  ok   "); } else { printf("  FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* ---- «сира» перевірка флеш-образу: [0..3]="MSGV", [4]=версія, [6..7]=used, [8..9]=nextSeq, далі записи v3: [0]=flags [1]=textLen [2..3]=seq [4..7]=peer [8..11]=час [12..]=текст */
#define HDR_BLK 10
static uint16_t rawUsed(void) { return (uint16_t)(s_flash[6] | (s_flash[7] << 8)); }
static int rawCount(void)
{
	int n = 0;
	for (int o = 0; o < rawUsed(); o += 12 + s_flash[HDR_BLK + o + 1]) { n++; }
	return n;
}
static uint32_t rawPeer(int k)
{
	int o = 0;
	for (int i = 0; i < k; i++) { o += 12 + s_flash[HDR_BLK + o + 1]; }
	const uint8_t *e = s_flash + HDR_BLK + o;
	return (uint32_t)e[4] | ((uint32_t)e[5] << 8) | ((uint32_t)e[6] << 16) | ((uint32_t)e[7] << 24);
}
static uint8_t rawFlags(int k)
{
	int o = 0;
	for (int i = 0; i < k; i++) { o += 12 + s_flash[HDR_BLK + o + 1]; }
	return s_flash[HDR_BLK + o];
}


#define US      0x26EA0Fu       /* наш ID (trxDMRID) */
#define SERVER  255999u
#define BBD_SRC 0x26EA29u

/* Подати чергу burst-ів «відправника» в приймач, як їх дає чип: CSBK -- лише тиша; заголовки й блоки -- у збирач. */
static void feed(const uint8_t *q, int n)
{
	for (int i = 0; i < n; i++)
	{
		const uint8_t *b = &q[i * BURST_STRIDE];
		const uint8_t *p = b + 1;

		switch (b[0] & 0xF0)
		{
			case DTB_CSBK:        dmrSmsRxDiagBurst(3, 1); break;
			case DTB_DATA_HEADER: dmrSmsRxDiagBurst(6, 1); if (dmrSmsRxHdrAccept(1, p)) { dmrSmsRxBurst(6, p); } break;
			case DTB_RATE12_DATA: dmrSmsRxDiagBurst(7, 1); dmrSmsRxBurst(7, p); break;
			default:              dmrSmsRxDiagBurst(8, 0); dmrSmsRxBurst(8, p); break;
		}
		mainLoopFor(SLOT_MS);
	}
	dmrSmsRxReset();   /* термінатор */
	mainLoopFor(SLOT_MS);
}

/* R127-FIX3: CONFIRMED rate-1/2 від мережі (так шле BM: `43 4x <ми> <BM> 8N 88`): заголовок DPF=3 + блоки [DBSN+CRC9] + 10 Б, останній -- 6 Б + CRC32. */
static int buildConfR12(uint8_t *q, uint32_t src, uint32_t dst, uint16_t port, const uint8_t *pl, int len, uint8_t o9)
{
	uint8_t pt[96], pdu[96], h[10], p12[12];
	int n = 0, ptl = dmrSmsPduBuildIpUdp(pl, len, src, dst, 0, port, 91, pt);
	int nNormal = (ptl > 6) ? ((ptl - 6 + 9) / 10) : 0, ctPad = nNormal * 10 + 6;

	memset(pdu, 0, sizeof pdu);
	memcpy(pdu, pt, (size_t)ptl);
	uint32_t crc = dmrSmsPduCrc32(pdu, ctPad + 4);
	pdu[ctPad] = (uint8_t)(crc >> 24); pdu[ctPad + 1] = (uint8_t)(crc >> 16); pdu[ctPad + 2] = (uint8_t)(crc >> 8); pdu[ctPad + 3] = (uint8_t)crc;
	h[0] = 0x43; h[1] = (uint8_t)((4 << 4) | ((ctPad - ptl) & 0x0F));
	h[2] = (uint8_t)(dst >> 16); h[3] = (uint8_t)(dst >> 8); h[4] = (uint8_t)dst;
	h[5] = (uint8_t)(src >> 16); h[6] = (uint8_t)(src >> 8); h[7] = (uint8_t)src;
	h[8] = (uint8_t)(0x80 | (nNormal + 1)); h[9] = o9;
	memcpy(p12, h, 10); dmrSmsPduHdrCrc(h, 10, 0xCCCC, p12 + 10);
	n = dmrSmsPduAppendBurst(q, n, DTB_DATA_HEADER, p12, 12);
	for (int b = 0; b <= nNormal; b++)
	{
		p12[0] = (uint8_t)(b << 1); p12[1] = 0x5A;   /* DBSN + CRC9 (приймач CRC9 не перевіряє) */
		memcpy(p12 + 2, pdu + b * 10, 10);
		n = dmrSmsPduAppendBurst(q, n, DTB_RATE12_DATA, p12, 12);
	}
	return n;
}

/* Датаграма від src нам: mode 0 -- черга справжньої dmrSmsSendUdp() рації src (unconfirmed); mode 2 -- CONFIRMED rate-1/2, як шле BM
 * (R127-FIX3: наш dmrSmsSendUdp confirmed більше не будує). */
static int s_capFrom;
static void datagramFrom(uint32_t src, uint16_t port, const uint8_t *pl, int len, int mode)
{
	uint8_t q[DMR_DATA_MAX_BURSTS * BURST_STRIDE];
	int n, saveMode = s_txModeStored;

	s_txModeStored = mode;
	trxDMRID = src;
	s_capN = 0;
	s_now += 1000;                                         /* модель dmr_data: попередня передача давно скінчилась */
	if (mode == 0)
	{
		CHECK(dmrSmsSendUdp(US, port, pl, len) == 0, "  (відправник %u: dmrSmsSendUdp на порт %u поставлено)", (unsigned)src, (unsigned)port);
		n = s_capN;
		memcpy(q, s_cap, (size_t)n * BURST_STRIDE);
	}
	else
	{
		n = buildConfR12(q, src, US, port, pl, len, 0x88);
	}
	trxDMRID = US;
	s_txModeStored = saveMode;
	/* стан TX «відправника» (той самий модуль: s_txPendingDst = US, s_txKind) прийому не заважає; dmrSmsInit() тут НЕ кличемо -- він скидає дедуплікацію */
	s_capFrom = n;
	feed(q, n);
	mainLoopFor(3000);
}

static const uint8_t LRRP_REQ[] = { 0x09,0x0C,0x22,0x04,0x7F,0xFF,0xFF,0xFF,0x54,0x62,0x57,0x34,0x31,0x3C };
static const uint8_t ARS_ACK[]  = { 0x00,0x02,0xBF,0x01 };

int main(void)
{
	printf("test_dmr_pos_rx:\n");
	s_flashValid = 0; memset(s_flash, 0, sizeof s_flash);
	dmrSmsInit();

	/* 1. LRRP-запит BM (4001), без підтвердження: службі, не в SMS */
	{
		int notes = s_notes;
		s_posCalls = 0;
		datagramFrom(SERVER, DMR_SMS_PORT_LRRP, LRRP_REQ, sizeof LRRP_REQ, 0);
		CHECK(s_posCalls == 1 && s_posPort == 4001 && s_posPeer == SERVER && s_posLen == (int)sizeof LRRP_REQ &&
				memcmp(s_posBuf, LRRP_REQ, sizeof LRRP_REQ) == 0, "1: LRRP 4001 -> dmrPosRxUdp(255999, 4001, 14 Б як надіслано) (викликів %d, довжина %d)", s_posCalls, s_posLen);
		CHECK(dmrSmsCount(0) == 0 && rawCount() == 0, "1: у сховищі SMS нічого (вхідних %d)", dmrSmsCount(0));
		CHECK(s_notes == notes, "1: банера «нове SMS» нема");
	}
	/* 2. Те саме з підтвердженням (так шле BM): link-ACK поставлено */
	{
		int loads = s_txLoads;
		s_posCalls = 0;
		datagramFrom(SERVER, DMR_SMS_PORT_LRRP, LRRP_REQ, sizeof LRRP_REQ, 2);
		CHECK(s_posCalls == 1 && s_posPort == 4001, "2: CONFIRMED LRRP -> службі");
		CHECK(s_txLoads == loads + 1, "2: квитанцію (link-ACK) поставлено в ефір (%d)", s_txLoads - loads);
		CHECK(dmrSmsCount(0) == 0, "2: у сховищі SMS нічого");
	}
	/* 3. ARS-відповідь (4005), CONFIRMED -- службі + квитанція */
	{
		int loads = s_txLoads;
		s_posCalls = 0;
		datagramFrom(SERVER, DMR_SMS_PORT_ARS, ARS_ACK, sizeof ARS_ACK, 2);
		CHECK(s_posCalls == 1 && s_posPort == 4005 && s_posLen == 4, "3: ARS 4005 -> службі (4 Б)");
		CHECK(s_txLoads == loads + 1, "3: квитанція на ARS-відповідь поставлена");
		CHECK(dmrSmsCount(0) == 0, "3: у сховищі SMS нічого");
	}
	/* 4. SMS 4007 (запис стокової BBD_0004) -- як і раніше; повтор того самого після ARS -- дублікат (ARS дедуплікацію не чіпає) */
	{
		int notes = s_notes;
		s_posCalls = 0;
		attempt(); mainLoopFor(3000);
		CHECK(dmrSmsCount(0) == 1 && rawCount() == 1, "4: SMS 4007 збережено (вхідних %d)", dmrSmsCount(0));
		CHECK(dmrSmsCount(0) == 1 && strcmp(dmrSmsGet(0, 0)->text, "Hello") == 0, "4: текст «Hello»");
		CHECK(s_notes == notes + 1 && s_posCalls == 0, "4: банер є, службі маяка не віддано");
		datagramFrom(SERVER, DMR_SMS_PORT_ARS, ARS_ACK, sizeof ARS_ACK, 0);
		CHECK(s_posCalls == 1, "4: між ними -- ARS службі");
		s_now += 1000;
		attempt(); mainLoopFor(3000);
		CHECK(dmrSmsCount(0) == 1, "4: повтор того самого SMS після ARS -- дублікат, не записано вдруге (вхідних %d)", dmrSmsCount(0));
	}
	/* 5. Шифрований PDU на 4001: не розбирається як ARS/LRRP (і не SMS -- ключів нема) */
	{
		uint8_t pt[28 + sizeof LRRP_REQ];
		uint8_t q[DMR_DATA_MAX_BURSTS * BURST_STRIDE];
		int pl = dmrSmsPduBuildIpUdp(LRRP_REQ, sizeof LRRP_REQ, SERVER, US, 0, 4001, 77, pt);
		int n = dmrSmsPduBuildUnconf(q, DMR_DATA_MAX_BURSTS, pt, pl, SERVER, US, 0, 1, 1);   /* ENC-заголовок, байти -- відкриті */
		s_posCalls = 0;
		CHECK(n > 0, "5: шифрована черга зібрана (%d burst-ів)", n);
		feed(q, n); mainLoopFor(3000);
		CHECK(s_posCalls == 0 && dmrSmsCount(0) == 1, "5: шифрований на 4001 -- службі не віддано, SMS не додано");
	}
	/* 6. Від іншої рації, груповий -- службі не віддаємо (лише приватно нам); чужий адресат відсіюється ще раніше */
	{
		uint8_t pt[28 + sizeof LRRP_REQ];
		uint8_t q[DMR_DATA_MAX_BURSTS * BURST_STRIDE];
		int pl = dmrSmsPduBuildIpUdp(LRRP_REQ, sizeof LRRP_REQ, SERVER, 91, 1, 4001, 78, pt);
		int n = dmrSmsPduBuildUnconf(q, DMR_DATA_MAX_BURSTS, pt, pl, SERVER, 91, 1, 0, 0);
		s_posCalls = 0;
		feed(q, n); mainLoopFor(3000);
		CHECK(s_posCalls == 0 && dmrSmsCount(0) == 1, "6: груповий LRRP (TG 91) -- службі не віддано, SMS не додано");
	}
	/* 7. «Подвійний прийом», рація на B: запит не квитується і службі не йде */
	{
		int loads = s_txLoads;
		s_onB = 1;
		s_posCalls = 0;
		datagramFrom(SERVER, DMR_SMS_PORT_LRRP, LRRP_REQ, sizeof LRRP_REQ, 2);
		CHECK(s_posCalls == 0 && s_txLoads == loads, "7: картка B -- без квитанції (%d) і без служби (%d)", s_txLoads - loads, s_posCalls);
		CHECK(dmrSmsCount(0) == 1, "7: SMS не додано");
		s_onB = 0;
	}
	/* 8. TX (R127-FIX3, рішення 14): пакет маяка ЗАВЖДИ unconfirmed -- і при «З підтв.»; відповідь сервера «доставлено» SMS не робить; SMS -- як раніше */
	{
		uint8_t ars[16];
		uint8_t ack[12];
		int an = dmrPosArsBuildReg(US, DMR_POS_ARS_EVENT_INITIAL, ars);
		int notes;

		s_txModeStored = 2;
		s_now += 1000;
		CHECK(dmrSmsSendUdp(SERVER, DMR_SMS_PORT_ARS, ars, an) == 0, "8: ARS поставлено");
		CHECK(s_sendHdr0 == 0x02 && s_sendFast == 0, "8: «Режим TX SMS = З підтв.», а заголовок маяка 0x%02X (unconfirmed 0x02), звичайний кінець", s_sendHdr0);
		notes = s_notes;
		mainLoopFor(500);
		dmrSmsPduAckHeader(US, SERVER, 0, ack);
		dmrSmsRxDiagBurst(6, 1);
		dmrSmsRxBurst(6, ack);
		mainLoopFor(500);
		CHECK(s_notes == notes, "8: банера «доставлено» нема");
		CHECK(dmrSmsCount(1) == 0, "8: у «Надісланих» нічого (маяк туди не пишеться)");

		s_now += 1000;
		CHECK(dmrSmsSend("Hi", BBD_SRC, 0, 0) == 0, "8: SMS поставлено");
		mainLoopFor(500);
		dmrSmsPduAckHeader(US, BBD_SRC, (uint8_t)((s_cap[BURST_STRIDE * 6 + 1 + 9] >> 4) & 7), ack);   /* ACK з N(S) нашого SMS (заголовок -- після 6 преамбул) */
		dmrSmsRxDiagBurst(6, 1);
		dmrSmsRxBurst(6, ack);
		mainLoopFor(3000);
		CHECK(s_notes == notes + 1, "8: банер «доставлено» на SMS -- як раніше");
		CHECK(dmrSmsCount(1) == 1 && (dmrSmsGet(1, 0)->flags & DMR_SMS_FLAG_DELIVERED), "8: SMS у «Надісланих» позначено «доставлено»");
	}
	/* 9. Режим 0 -- так само unconfirmed (побайтно та сама форма заголовка) */
	{
		uint8_t ars[16];
		int an = dmrPosArsBuildReg(US, DMR_POS_ARS_EVENT_INITIAL, ars);
		uint8_t h2[12];

		s_txModeStored = 2; s_now += 1000;
		dmrSmsSendUdp(SERVER, DMR_SMS_PORT_ARS, ars, an);
		for (int i = 0; i < s_capN; i++) { if (s_cap[i * BURST_STRIDE] == DTB_DATA_HEADER) { memcpy(h2, s_cap + i * BURST_STRIDE + 1, 12); break; } }
		s_txModeStored = 0; s_now += 1000;
		CHECK(dmrSmsSendUdp(SERVER, DMR_SMS_PORT_ARS, ars, an) == 0 && s_sendFast == 0, "9: режим 0 -- unconfirmed, звичайний кінець");
		{
			const uint8_t *h0 = NULL;
			for (int i = 0; i < s_capN; i++) { if (s_cap[i * BURST_STRIDE] == DTB_DATA_HEADER) { h0 = s_cap + i * BURST_STRIDE + 1; break; } }
			CHECK(h0 != NULL && memcmp(h0, h2, 12) == 0 && h0[0] == 0x02 && (h0[1] & 0xF0) == 0x40,
					"9: заголовок маяка однаковий при обох режимах SMS (02 4x ..., SAP 4 IP)");
		}
	}

	/* 10. R127-FIX1: тиша для маяка -- лише за блоками даних. Burst-и Idle (тип 9), CSBK, заголовки голосу ретранслятора, що йдуть кожні 60 мс,
	 * маяк не блокують; блок даних (заголовок / rate-1/2 / rate-3/4) -- блокує на 1,5 с. */
	{
		int busyIdle = 0;
		mainLoopFor(3000);
		for (int i = 0; i < 100; i++)
		{
			dmrSmsRxDiagBurst((i & 1) ? 9 : 3, 1);     /* Idle / CSBK вільного таймслота ретранслятора */
			mainLoopFor(SLOT_MS);
			busyIdle |= dmrSmsPosBusy(1500);
		}
		CHECK(busyIdle == 0, "10: 6 с burst-ів Idle/CSBK ретранслятора -- для маяка канал вільний");
		dmrSmsRxDiagBurst(7, 1);
		dmrSmsRxBurst(7, BLK[0]);
		dmrSmsRxReset();
		mainLoopFor(100);
		CHECK(dmrSmsPosBusy(1500) == 1, "10: блок даних у каналі -- зайнято");
		mainLoopFor(1500);
		CHECK(dmrSmsPosBusy(1500) == 0, "10: через 1,5 с після блоку даних -- знову вільно");
	}

	/* 11. R127-FIX2: відповідь мережі CONFIRMED rate-1/2 (тип 7, [DBSN+CRC9] + 10 Б) на 4005 -- складається й доходить до служби;
	 * лічильники «заголовків нам» і «квитанцій нам» ростуть. */
	{
		uint8_t pt[64], pdu[64], q[12 * BURST_STRIDE];
		int n = 0, pl = dmrSmsPduBuildIpUdp(ARS_ACK, sizeof ARS_ACK, SERVER, US, 0, 4005, 91, pt);
		int nNormal = (pl - 6 + 9) / 10, ctPad = nNormal * 10 + 6;
		uint8_t hdr0, resp0, hdr1, resp1, h[10], p12[12];

		memset(pdu, 0, sizeof pdu);
		memcpy(pdu, pt, (size_t)pl);
		uint32_t crc = dmrSmsPduCrc32(pdu, ctPad + 4);
		pdu[ctPad] = (uint8_t)(crc >> 24); pdu[ctPad + 1] = (uint8_t)(crc >> 16); pdu[ctPad + 2] = (uint8_t)(crc >> 8); pdu[ctPad + 3] = (uint8_t)crc;
		h[0] = 0x43; h[1] = (uint8_t)((4 << 4) | ((ctPad - pl) & 0x0F));
		h[2] = (uint8_t)(US >> 16); h[3] = (uint8_t)(US >> 8); h[4] = (uint8_t)US;
		h[5] = (uint8_t)(SERVER >> 16); h[6] = (uint8_t)(SERVER >> 8); h[7] = (uint8_t)SERVER;
		h[8] = (uint8_t)(0x80 | (nNormal + 1)); h[9] = 0x88;
		memcpy(p12, h, 10); dmrSmsPduHdrCrc(h, 10, 0xCCCC, p12 + 10);
		n = dmrSmsPduAppendBurst(q, n, DTB_DATA_HEADER, p12, 12);
		for (int b = 0; b <= nNormal; b++)
		{
			p12[0] = (uint8_t)(b << 1); p12[1] = 0x5A;   /* DBSN + CRC9 (приймач CRC9 не перевіряє) */
			memcpy(p12 + 2, pdu + b * 10, 10);
			n = dmrSmsPduAppendBurst(q, n, DTB_RATE12_DATA, p12, 12);
		}
		dmrSmsPosRxCounts(&hdr0, &resp0);
		s_posCalls = 0;
		s_now += 2000;
		feed(q, n); mainLoopFor(3000);
		dmrSmsPosRxCounts(&hdr1, &resp1);
		CHECK(s_posCalls == 1 && s_posPort == 4005 && s_posLen == (int)sizeof ARS_ACK && memcmp(s_posBuf, ARS_ACK, sizeof ARS_ACK) == 0,
				"11: CONFIRMED rate-1/2 від мережі на 4005 -- складено, службі (викликів %d)", s_posCalls);
		CHECK(hdr1 == (uint8_t)(hdr0 + 1), "11: «заголовків нам» +1 (%u -> %u)", hdr0, hdr1);
		{
			uint8_t ack[12];
			dmrSmsPduAckHeader(US, 2550399u, 0, ack);   /* квитанція нам від будь-кого */
			dmrSmsRxDiagBurst(6, 1); dmrSmsRxBurst(6, ack); mainLoopFor(200);
			dmrSmsPosRxCounts(&hdr1, &resp1);
			CHECK(resp1 == (uint8_t)(resp0 + 1), "11: «квитанцій нам» +1 (навіть не від нашого адресата)");
		}
	}

	/* 12. R127-FIX2: наше SMS, ретранслятор не прокинувся -- «Ретранслятор не відповідає» (банер) замість тиші; успіх -- без банера */
	{
		int notes;
		s_txModeStored = 2;
		s_now += 2000; mainLoopFor(10);
		notes = s_notes;
		s_txrRes = 2;   /* DMR_DATA_TXR_WAKE_FAILED */
		CHECK(dmrSmsSend("Hi", BBD_SRC, 0, 0) == 0, "12: SMS поставлено");
		mainLoopFor(300);
		CHECK(s_notes == notes, "12: поки передача не скінчилась -- банера нема");
		s_txrSeq++;
		mainLoopFor(300);
		CHECK(s_notes == notes + 1, "12: пробудження не вдалось -- банер «Ретранслятор не відповідає»");
		s_txrRes = 1; s_now += 2000; mainLoopFor(10);
		notes = s_notes;
		CHECK(dmrSmsSend("Hi", BBD_SRC, 0, 0) == 0, "12: друге SMS поставлено");
		s_txrSeq++; mainLoopFor(300);
		CHECK(s_notes == notes, "12: успішна передача -- банера нема");
	}

	/* 13. R127-FIX3: клас Response за o9 -- еталони з заліза (MMDVMHost FileLevel=1) */
	{
		CHECK(dmrSmsPduRespClass(0x08) == DMR_SMS_RESP_ACK, "13: `00 08` -- ACK, N(S)=0");
		CHECK(dmrSmsPduRespClass(0x0B) == DMR_SMS_RESP_ACK && (0x0B & 7) == 3, "13: `00 0B` -- ACK, N(S)=3");
		CHECK(dmrSmsPduRespClass(0x48) == DMR_SMS_RESP_NACK_CRC && dmrSmsPduRespClass(0x49) == DMR_SMS_RESP_NACK_CRC &&
				dmrSmsPduRespClass(0x4A) == DMR_SMS_RESP_NACK_CRC, "13: `00 48`/`00 49`/`00 4A` -- NACK «CRC пакета» N(S)=0/1/2 (BM на наш confirmed rate-3/4)");
		CHECK(dmrSmsPduRespClass(0x40) == DMR_SMS_RESP_NACK_FMT && dmrSmsPduRespClass(0x50) == DMR_SMS_RESP_NACK_MEM &&
				dmrSmsPduRespClass(0x58) == DMR_SMS_RESP_NACK_FSN && dmrSmsPduRespClass(0x60) == DMR_SMS_RESP_NACK_UNDLV &&
				dmrSmsPduRespClass(0x68) == DMR_SMS_RESP_NACK_SEQ && dmrSmsPduRespClass(0x70) == DMR_SMS_RESP_NACK_USER, "13: NACK -- формат/пам'ять/FSN/недоставка/послідовність/користувач");
		CHECK(dmrSmsPduRespClass(0x80) == DMR_SMS_RESP_SACK && dmrSmsPduRespClass(0x8A) == DMR_SMS_RESP_SACK, "13: Class 10 -- SACK");
		CHECK(dmrSmsPduRespClass(0x00) == DMR_SMS_RESP_OTHER && dmrSmsPduRespClass(0x78) == DMR_SMS_RESP_OTHER && dmrSmsPduRespClass(0xC8) == DMR_SMS_RESP_OTHER,
				"13: Class 00 / Type != 001, NACK Type 111, Class 11 -- «інше»");
	}

	/* 14-16. SMS «З підтв.»: «доставлено» лише на ACK з НАШИМ N(S); NACK -> повтор того самого пакета 1 раз -> вдруге «не доставлено»; SACK -- так само */
	{
		uint8_t r[12], first[DMR_DATA_MAX_BURSTS * BURST_STRIDE];
		int firstN, notes, cnt0;
		uint8_t ns;

		s_txModeStored = 2;
		s_now += 3000; mainLoopFor(10);
		cnt0 = dmrSmsCount(1);
		notes = s_notes;
		CHECK(dmrSmsSend("Test", BBD_SRC, 0, 0) == 0, "14: SMS поставлено");
		firstN = s_capN; memcpy(first, s_cap, (size_t)firstN * BURST_STRIDE);
		ns = (uint8_t)((s_cap[BURST_STRIDE * 6 + 1 + 9] >> 4) & 7);
		mainLoopFor(500);
		dmrSmsPduAckHeader(US, BBD_SRC, (uint8_t)((ns + 1) & 7), r);   /* ACK, але з чужим N(S) */
		dmrSmsRxDiagBurst(6, 1); dmrSmsRxBurst(6, r); mainLoopFor(500);
		CHECK(s_notes == notes, "14: ACK з чужим N(S) -- не «доставлено»");
		CHECK(dmrSmsLastResp() == DMR_SMS_RESP_ACK, "14: «Відп.» -- ACK");

		/* NACK CRC з нашим N(S): повтор */
		s_capN = 0;
		dmrSmsPduAckHeader(US, BBD_SRC, ns, r); r[9] = (uint8_t)(0x48 | ns); dmrSmsPduHdrCrc(r, 10, 0xCCCC, r + 10);
		dmrSmsRxDiagBurst(6, 1); dmrSmsRxBurst(6, r); mainLoopFor(500);
		CHECK(dmrSmsLastResp() == DMR_SMS_RESP_NACK_CRC, "15: «Відп.» -- NACK:CRC");
		CHECK(s_capN == firstN && memcmp(s_cap, first, (size_t)firstN * BURST_STRIDE) == 0, "15: NACK -- той самий пакет (той самий N(S)) поставлено ще раз (%d burst-ів)", s_capN);
		CHECK(s_notes == notes, "15: «доставлено» нема");
		/* другий NACK -- більше не повторюємо, «не доставлено»; пізній ACK уже не наш */
		s_capN = 0;
		dmrSmsRxDiagBurst(6, 1); dmrSmsRxBurst(6, r); mainLoopFor(500);
		CHECK(s_capN == 0, "15: другий NACK -- повтору нема");
		dmrSmsPduAckHeader(US, BBD_SRC, ns, r);
		dmrSmsRxDiagBurst(6, 1); dmrSmsRxBurst(6, r); mainLoopFor(500);
		CHECK(s_notes == notes && dmrSmsCount(1) == cnt0 + 1 && !(dmrSmsGet(1, 0)->flags & DMR_SMS_FLAG_DELIVERED),
				"16: після двох NACK -- «не доставлено» (пізній ACK не позначає)");

		/* SACK (Class 10) + блок карти: повтор; блок карти не домішується до вхідного PDU */
		s_now += 3000; mainLoopFor(10);
		CHECK(dmrSmsSend("Sack", BBD_SRC, 0, 0) == 0, "16: друге SMS поставлено");
		firstN = s_capN; memcpy(first, s_cap, (size_t)firstN * BURST_STRIDE);
		ns = (uint8_t)((s_cap[BURST_STRIDE * 6 + 1 + 9] >> 4) & 7);
		mainLoopFor(300);
		s_capN = 0;
		dmrSmsPduAckHeader(US, BBD_SRC, ns, r); r[8] = 0x01; r[9] = (uint8_t)(0x80 | ns); dmrSmsPduHdrCrc(r, 10, 0xCCCC, r + 10);
		dmrSmsRxDiagBurst(6, 1); dmrSmsRxBurst(6, r);
		{
			uint8_t map[12] = { 0xFE, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
			dmrSmsRxDiagBurst(7, 1); dmrSmsRxBurst(7, map);
		}
		mainLoopFor(500);
		CHECK(dmrSmsLastResp() == DMR_SMS_RESP_SACK && s_capN == firstN && memcmp(s_cap, first, (size_t)firstN * BURST_STRIDE) == 0,
				"16: SACK -- «Відп.: SACK», пакет повторено");
		dmrSmsPduAckHeader(US, BBD_SRC, ns, r);
		dmrSmsRxDiagBurst(6, 1); dmrSmsRxBurst(6, r); mainLoopFor(3000);
		CHECK(s_notes == notes + 1 && (dmrSmsGet(1, 0)->flags & DMR_SMS_FLAG_DELIVERED), "16: після повтору ACK з нашим N(S) -- «доставлено»");
	}

	/* 17. Наша квитанція на пакет BM (еталон з заліза): `43 4A 26 EA 29 04 BE D7 83 88` -> `01 40 04 BE D7 26 EA 29 00 08`; у таймслот каналу маяка */
	{
		uint8_t q[16 * BURST_STRIDE];
		uint32_t bm = 0x04BED7u, me = 0x26EA29u;
		int n, loads;

		trxDMRID = me;
		n = buildConfR12(q, bm, me, DMR_SMS_PORT_ARS, ARS_ACK, sizeof ARS_ACK, 0x88);
		CHECK(q[1] == 0x43 && q[3] == 0x26 && q[4] == 0xEA && q[5] == 0x29 && q[6] == 0x04 && q[7] == 0xBE && q[8] == 0xD7 && q[10] == 0x88,
				"17: заголовок BM `43 4x 26 EA 29 04 BE D7 8N 88`");
		loads = s_txLoads; s_setTsCalls = 0; s_setTs = -1; s_chanTs = 0;
		s_now += 3000;
		feed(q, n);
		CHECK(s_txLoads == loads + 1, "17: квитанцію поставлено");
		CHECK(s_txQ[0] == DTB_DATA_HEADER && s_txQ[1] == 0x01 && s_txQ[2] == 0x40 && s_txQ[3] == 0x04 && s_txQ[4] == 0xBE && s_txQ[5] == 0xD7 &&
				s_txQ[6] == 0x26 && s_txQ[7] == 0xEA && s_txQ[8] == 0x29 && s_txQ[9] == 0x00 && s_txQ[10] == 0x08 && dmrSmsPduHdrCrcOk(s_txQ + 1, 0xCCCC),
				"17: квитанція побайтно `01 40 04 BE D7 26 EA 29 00 08` + CRC");
		CHECK(s_setTsCalls == 1 && s_setTs == 0, "17: квитанція на пакет BM -- у таймслот каналу маяка (dmrDataTxSetTs(%d))", s_setTs);
		trxDMRID = US;
	}

	/* 18. Квитанція не чекає кінця hang time: після пакета BM ретранслятор шле Idle (тип 9) кожні 60 мс -- квитанція однаково за ~80 мс.
	 * SMS у DMO (без Idle) -- та сама пауза, що й раніше (тиша від останнього burst-а відправника). */
	{
		uint8_t q[16 * BURST_STRIDE];
		int n = buildConfR12(q, SERVER, US, DMR_SMS_PORT_LRRP, LRRP_REQ, sizeof LRRP_REQ, 0x98);
		int loads = s_txLoads;
		uint32_t tEnd, tAck = 0;

		s_now += 3000; mainLoopFor(10);
		for (int i = 0; i < n; i++)
		{
			const uint8_t *b = &q[i * BURST_STRIDE];
			if ((b[0] & 0xF0) == DTB_DATA_HEADER) { dmrSmsRxDiagBurst(6, 1); dmrSmsRxBurst(6, b + 1); }
			else { dmrSmsRxDiagBurst(7, 1); dmrSmsRxBurst(7, b + 1); }
			mainLoopFor(SLOT_MS);
		}
		tEnd = s_now - SLOT_MS;
		for (int i = 0; (i < 50) && (tAck == 0); i++)   /* 3 с hang time: Idle на цьому TS */
		{
			if (s_txLoads != loads) { tAck = s_now; break; }
			dmrSmsRxDiagBurst(9, 1);          /* Idle кожні 60 мс одразу за останнім блоком */
			for (int k = 0; (k < SLOT_MS) && (tAck == 0); k++) { mainLoopFor(1); if (s_txLoads != loads) { tAck = s_now; } }
		}
		CHECK(tAck != 0 && (tAck - tEnd) <= 200U, "18: Idle-burst-и hang time -- квитанція через %u мс після останнього блока (<= 200)", (unsigned)(tAck - tEnd));
	}

	/* 19. Квитанція на звичайне SMS (не пакет маяка) -- TS не чіпається, навіть одразу після квитанції BM (s_ackPos скидається) */
	{
		int loads = s_txLoads;
		s_setTsCalls = 0;
		s_now += 3000;
		attempt(); mainLoopFor(3000);
		CHECK(s_txLoads == loads + 1 && s_setTsCalls == 0, "19: квитанція на SMS стокової -- без dmrDataTxSetTs (TS як є) (%d)", s_setTsCalls);
	}

	printf("%s (%d FAIL)\n", fails ? "ПРОВАЛ" : "OK", fails);
	return fails ? 1 : 0;
}
