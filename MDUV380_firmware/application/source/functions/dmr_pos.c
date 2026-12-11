/*
 * dmr_pos.c -- R127-DMRPOS: служба DMR-маяка позиції (Motorola ARS + LRRP на BrandMeister). Опис -- functions/dmr_pos.h,
 * станова машина -- claude/r126b-lrrp-recon.md §8, взаємодія -- §9, рішення -- claude/dmr-aprs-decisions.md.
 *
 * Стан -- скаляри в RAM (.bss) і один масив request-id[8]; CCM -- 0. Пакети йдуть тим самим шляхом, що SMS (dmrSmsSendUdp,
 * спільна черга burst-ів у CCM), тож нових буферів TX нема. Розбір і пакування -- functions/dmr_pos_pdu.c (чисті, хостові тести).
 *
 * Часові правила:
 *  - реєстрація ARS: через 5-15 с після старту (розкид за ID); після зміни каналу/частоти/TS/CC/ID -- коли канал простояв 5 с
 *    (ручка VFO не дає шквалу); повернення з паузи (аналог, AES, скан, спектр, «Режим APRS», хотспот, CPS, «Подвійний прийом») -- так само;
 *  - без відповіді: повтори через 30 с, 1, 2, 4, 8 хв, далі «нема відповіді» до зміни каналу; відмова -- те саме одразу;
 *  - оновлення реєстрації -- за часом із відповіді (типово 30 хв, подія Refresh); Query від сервера -- реєстрація одразу;
 *  - R130-EVBCN (рішення 15, 20): звіти позиції -- ЛИШЕ за подією, розкладу нема (ні за запитом сервера, ні запасних за інтервалом):
 *    * «після PTT» -- один звіт через ~2 с після спаду голосового PTT, якщо від попереднього звіту минуло не менше інтервалу меню
 *      («Не частіше», типово 15 хв) АБО після нього змінився канал чи TG (прапорець ST_EVENT);
 *    * зміна каналу -- один звіт без PTT (PD_CHG), коли після реєстрації ARS є запит сервера (його request-id) або запиту 60 с нема
 *      (запасний id 00000001, рішення 7), або ARS «нема відповіді» (запасний одразу);
 *    * Immediate від сервера -- одразу; Triggered Start/Stop -- лише відповідь (0B/11), request-id запам'ятовуємо для звітів вище;
 *    * зміна TG (tg_watch.h, стабільна 2 с, не під час передачі) -- лише ST_EVENT: без нової ARS, не входить у channelHash;
 *    без PTT тепер ідуть лише: оновлення ARS (Refresh, за часом з відповіді, типово 30 хв), відповіді на запити сервера і звіт після
 *    зміни каналу;
 *  - не частіше одного пакета на 10 с, після помилки постановки -- на 60 с; лише коли шлях даних вільний (квитанція на запит
 *    сервера іде раніше за нашу відповідь) і ми не передаємо.
 */
#include "functions/dmr_pos.h"

#if defined(DMR_POS)

#include <string.h>
#include "functions/tg_watch.h"           /* R130-EVBCN: зміна TG = подія */
#include "functions/dmr_pos_pdu.h"
#include "functions/dmr_sms.h"
#include "functions/sound.h"              /* R127-FIX1: audioAmpGetStatus() -- у каналі чути чужий голос */
#include "functions/dmr_data.h"              /* R127-FIX2: dmrDataTxBusy() -- передача ще йде */
#include "functions/dmr_data_txr.h"          /* R127-FIX2: чим закінчилась наша передача (пробудження, усі burst-и) */
#include "functions/trx.h"
#include "functions/ticks.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/aprs_mode.h"
#include "functions/sms_format.h"            /* SMS_TIME_VALID_MIN -- годинник не виставлено */
#include "functions/dual_channel.h"
#include "crypto/dmr_aes.h"                  /* DMR_AES_MAX_KEYS */
#include "crypto/dmr_aes_hook.h"             /* dmrAesEnsureCustomDataRegion() */
#include "user_interface/menuSystem.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/uiUtilities.h"      /* getRtcTime_custom() */
#include "interfaces/batteryAndPowerManagement.h"

#define DP_SETTLE_MS        5000U     /* канал простояв -- реєструємось */
#define DP_FALLBACK_MS      60000U    /* ARS прийнято, запиту нема -- звіт після зміни каналу з запасним id */
#define DP_PKT_GAP_MS       10000U    /* не частіше одного пакета ARS/LRRP */
#define DP_ERR_GAP_MS       60000U    /* після помилки постановки */
#define DP_PTT_DELAY_MS     2000U     /* звіт після PTT */
#define DP_RX_IDLE_MS       1500U     /* data-burst-ів не було -- канал вільний */
#define DP_TS_IDLE_MS       2000U     /* R127-FIX3: після чужої активності на таймслоті маяка -- пауза */
#define DP_ARS_LAST_WAIT_MS 60000U    /* після 5-го повтору -- скільки ще чекати відповіді */
#define DP_SRV_INT_MIN_S    30U       /* інтервал сервера: межі, як у RadioFoundry */

/* Прапорці s_pend -- що чекає на передачу */
#define PD_ARS              0x01U     /* реєстрація (час -- s_tArs) */
#define PD_START_ANS        0x02U     /* 0B ... 38 */
#define PD_STOP_ANS         0x04U     /* 11 ... 38 */
#define PD_IMM              0x08U     /* 07 звіт */
#define PD_REJ              0x10U     /* відповідь 37 0A (s_rejDoc) */
#define PD_PTT              0x20U     /* звіт після PTT */
#define PD_ARS_REFRESH      0x40U     /* подія реєстрації -- Refresh (інакше Initial) */
#define PD_CHG              0x80U     /* R130-EVBCN: один звіт після зміни каналу (коли ARS прийнято / «нема відп.») */
#define REJ_WITH_RID        0x80U     /* у s_rejDoc: відповідь 37 0A з request-id із s_rid */

/* Прапорці s_st */
#define ST_TRIG             0x01U     /* Triggered від сервера діє (s_rid) */
#define ST_REPORTED         0x02U     /* звіт уже був (s_tRep чинний) */
#define ST_STARTED          0x04U     /* перший тік пройшов (затримка старту вже призначена) */
#define ST_ACTIVE           0x08U     /* служба не на паузі */
#define ST_EVENT            0x10U     /* R130-EVBCN: після останнього звіту змінився канал або TG -- наступний PTT дає звіт одразу */
#define ST_ARS_SENT         0x20U     /* ARS у дорозі -- чекаємо відповідь до s_tArs */
#define ST_VOICE_TX         0x40U     /* іде наша голосова передача (спад -> dmrPosPttReleased) */
#define ST_OUTCOME          0x80U     /* R127-FIX2: чекаємо результат передачі нашого пакета (dmrDataTxSeq) */

/* ---- налаштування (кеш блоку 21) ---- */
static uint8_t  s_cfgFlags;
static uint8_t  s_cfgInt;
static uint8_t  s_cfgState;           /* біт 0 -- завантажено; біт 1 -- змінено (dmrPosCfgSave пише) */
static uint32_t s_cfgServer;

/* ---- стан служби ---- */
static uint8_t  s_ars;                /* DMR_POS_ARS_* */
static uint8_t  s_try;                /* скільки ARS надіслано без відповіді */
static uint8_t  s_pend;               /* PD_* */
static uint8_t  s_st;                 /* ST_* */
static uint8_t  s_ridLen;
static uint8_t  s_rejDoc;
static uint8_t  s_rid[DMR_POS_RID_MAX];
static uint16_t s_srvIntS;            /* інтервал, що просить сервер (0 -- нема) */
static uint32_t s_chHash;             /* частота + TS + CC + ID: зміна = нова реєстрація */
static uint32_t s_tArs;               /* коли слати ARS / до коли чекати відповідь / коли оновлювати */
static uint32_t s_tReg;               /* коли прийнято ARS (запасний -- через 60 с без запиту) */
static uint32_t s_tRep;               /* коли пішов останній звіт */
static uint32_t s_tPkt;               /* раніше цього -- пакетів не ставимо (10 с / 60 с після помилки / 2 с після PTT) */
static tgWatch_t s_tgw;               /* R130-EVBCN: зміна TG передачі -- подія (12 Б) */

/* R127-FIX1 (рішення 10): постійна діагностика в групі «DMR-маяк» -- 8 Б скалярами, лічильники насичувальні */
static uint8_t  s_dgTx;               /* пакетів ARS + LRRP поставлено в ефір */
static uint8_t  s_dgFail;             /* невдач: помилка постановки або ARS не вдалося відправити за вікно спроби */
static uint8_t  s_dgWhy;              /* остання причина затримки/невдачі: біти 0-3 DMR_POS_WHY_*, біти 4-7 -- код помилки dmrSmsSendUdp (модуль) */
static uint8_t  s_dgRx;               /* остання відповідь на 4005/4001 нам: DMR_POS_RX_*, біт 7 -- відкинуто */
static uint32_t s_dgPeer;             /* ... і від кого */
/* R127-FIX2: результат останньої передачі пакета маяка -- 4 Б */
static uint16_t s_dgWake;             /* DMR_DATA_WAKE_NONE «без пробудж.», мс до AWAKEN, DMR_DATA_WAKE_FAILED / _UNKNOWN */
static uint8_t  s_dgAck;              /* DMR_POS_ACK_NOTYET -- пакетів ще не було; R127-FIX3: далі завжди DMR_POS_ACK_UNCONF */
static uint8_t  s_posTxSeq;           /* dmrDataTxSeq() на момент постановки пакета */

#define WHY_GAP             0xFFU     /* лише пауза між власними пакетами -- не причина для показу */

/* Повтори ARS без відповіді: 30 с, 1, 2, 4, 8 хв (між спробами) */
static const uint16_t ARS_RETRY_S[5] = { 30U, 60U, 120U, 240U, 480U };

/* Вікно спроби ARS: скільки чекати відповідь після спроби tries (і скільки дозволено відкладати саму спробу, R127-FIX1). */
static uint32_t arsWaitMs(uint8_t tries)
{
	return (tries < 5U) ? ((uint32_t)ARS_RETRY_S[tries] * 1000U) : DP_ARS_LAST_WAIT_MS;
}

static inline int timeReached(uint32_t now, uint32_t t)
{
	return ((int32_t)(now - t) >= 0) ? 1 : 0;
}

/* ---------------- налаштування ---------------- */

static void cfgEnsure(void)
{
	uint8_t raw[DMR_POS_CFG_LEN];
	bool ok;

	if (s_cfgState & 0x01U)
	{
		return;
	}
	memset(raw, 0, sizeof(raw));
	ok = codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG, raw, DMR_POS_CFG_LEN);
	dmrPosCfgParse(raw, ok ? 1 : 0, &s_cfgFlags, &s_cfgInt, &s_cfgServer);
	s_cfgState = 0x01U;
}

uint8_t dmrPosGetFlags(void)        { cfgEnsure(); return s_cfgFlags; }
uint8_t dmrPosGetIntervalIdx(void)  { cfgEnsure(); return s_cfgInt; }
uint32_t dmrPosGetServer(void)      { cfgEnsure(); return s_cfgServer; }

void dmrPosSetFlags(uint8_t flags)
{
	cfgEnsure();
	flags &= (uint8_t)(DMR_POS_CFG_F_ENABLED | DMR_POS_CFG_F_AFTER_PTT);
	if (flags != s_cfgFlags) { s_cfgFlags = flags; s_cfgState |= 0x02U; }
}

void dmrPosSetIntervalIdx(uint8_t idx)
{
	cfgEnsure();
	if ((idx < DMR_POS_INT_NUM) && (idx != s_cfgInt)) { s_cfgInt = idx; s_cfgState |= 0x02U; }
}

void dmrPosSetServer(uint32_t id)
{
	cfgEnsure();
	if ((id != 0U) && (id <= DMR_POS_SERVER_MAX) && (id != s_cfgServer))
	{
		s_cfgServer = id;
		s_cfgState |= 0x02U;
		s_chHash = 0U;                /* інший сервер -- реєстрація заново (як зміна каналу) */
	}
}

/* Запис лише при зміні: і прапорець «змінено», і порівняння з блоком у флеші (нема блока -- з типовими). */
void dmrPosCfgSave(void)
{
	uint8_t raw[DMR_POS_CFG_LEN];
	uint8_t old[DMR_POS_CFG_LEN];
	uint8_t of, oi;
	uint32_t os;
	bool ok;

	cfgEnsure();
	if ((s_cfgState & 0x02U) == 0U)
	{
		return;
	}
	s_cfgState &= (uint8_t)~0x02U;
	dmrPosCfgBuild(raw, s_cfgFlags, s_cfgInt, s_cfgServer);
	ok = codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG, old, DMR_POS_CFG_LEN);
	dmrPosCfgParse(old, ok ? 1 : 0, &of, &oi, &os);
	dmrPosCfgBuild(old, of, oi, os);
	if (ok && (memcmp(old, raw, DMR_POS_CFG_LEN) == 0))
	{
		return;                       /* у флеші вже те саме */
	}
	if (!ok && (memcmp(old, raw, DMR_POS_CFG_LEN) == 0))
	{
		return;                       /* блоку нема, а значення типові -- нічого не пишемо */
	}
	dmrAesEnsureCustomDataRegion();   /* чистий регіон custom-data без магії -- інакше запис мовчки не відбудеться */
	codeplugSetOpenGD77CustomData(CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG, raw, DMR_POS_CFG_LEN);
}

void dmrPosDiag(uint8_t *tx, uint8_t *fail, uint8_t *why, uint8_t *rx, uint32_t *peer)
{
	*tx = s_dgTx;
	*fail = s_dgFail;
	*why = s_dgWhy;
	*rx = s_dgRx;
	*peer = s_dgPeer;
}

void dmrPosDiagTx(uint16_t *wakeMs, uint8_t *ack)
{
	*wakeMs = (s_dgAck == DMR_POS_ACK_NOTYET) ? DMR_POS_WAKE_NOTYET : s_dgWake;
	*ack = s_dgAck;
}

uint8_t dmrPosArsState(void)       { return (s_st & ST_ACTIVE) ? s_ars : DMR_POS_ARS_OFF; }

/* R130-EVBCN: рядок «Звіт» групи «DMR-маяк» -- чого чекає звіт за подією (dmr_pos.h DMR_POS_EVT_*). */
uint8_t dmrPosEvtState(uint8_t *minLeft)
{
	uint32_t now = ticksGetMillis();
	uint32_t intMs;
	uint32_t left;

	*minLeft = 0U;
	cfgEnsure();
	if ((s_st & ST_ACTIVE) == 0U)                               { return DMR_POS_EVT_OFF; }
	if (s_pend & PD_CHG)                                        { return DMR_POS_EVT_CHG; }
	if ((s_cfgFlags & DMR_POS_CFG_F_AFTER_PTT) == 0U)           { return DMR_POS_EVT_NOPTT; }
	if (s_st & ST_EVENT)                                        { return DMR_POS_EVT_EVENT; }
	intMs = (uint32_t)dmrPosIntervalMin(s_cfgInt) * 60000U;
	if (((s_st & ST_REPORTED) == 0U) || timeReached(now, s_tRep + intMs)) { return DMR_POS_EVT_READY; }
	left = (s_tRep + intMs) - now;
	*minLeft = (uint8_t)((left + 59999U) / 60000U);              /* <= 60 */
	return DMR_POS_EVT_WAIT;
}
uint16_t dmrPosServerIntervalS(void) { return (s_st & ST_TRIG) ? s_srvIntS : 0U; }

static int fallbackActive(uint32_t now)
{
	if (s_st & ST_TRIG)
	{
		return 0;
	}
	if (s_ars == DMR_POS_ARS_NORESP)
	{
		return 1;                     /* RadioFoundry: BM публікує звіт і без ARS */
	}
	return ((s_ars == DMR_POS_ARS_REG) && timeReached(now, s_tReg + DP_FALLBACK_MS)) ? 1 : 0;
}

uint8_t dmrPosReqState(void)
{
	if ((s_st & ST_ACTIVE) == 0U)
	{
		return DMR_POS_REQ_NONE;
	}
	if (s_st & ST_TRIG)
	{
		return DMR_POS_REQ_ACTIVE;
	}
	return fallbackActive(ticksGetMillis()) ? DMR_POS_REQ_FALLBACK : DMR_POS_REQ_NONE;
}

/* ---------------- коли служба мовчить ---------------- */

/* Пауза: стан скидається, повернення = зміна каналу. */
static int paused(void)
{
	cfgEnsure();
	if ((s_cfgFlags & DMR_POS_CFG_F_ENABLED) == 0U)              { return 1; }
	if (currentChannelData == NULL)                               { return 1; }
	if (trxGetMode() != RADIO_MODE_DIGITAL)                       { return 1; }   /* аналоговий канал */
	{
		uint8_t k = codeplugChannelGetAesKeySlot(currentChannelData);
		if ((k >= 1U) && (k < DMR_AES_MAX_KEYS))                  { return 1; }   /* рішення 5: AES-канал -- повна пауза */
	}
	if (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY) != 0U) { return 1; }
	if (uiDataGlobal.Scan.active)                                 { return 1; }   /* скан і огляд спектра */
	if (aprsModeIsActive())                                       { return 1; }
	if (settingsUsbMode == USB_MODE_HOTSPOT)                      { return 1; }
	if (menuSystemGetCurrentMenuNumber() == UI_CPS)               { return 1; }
#if defined(DUAL_CHANNEL_ENABLED)
	if (dcIsEnabled())                                            { return 1; }   /* «Подвійний прийом»: див. STATUS.md R127 */
#endif
	return 0;
}

/* Затримка: стан лишається, просто не зараз. 0 -- можна слати; інакше причина (DMR_POS_WHY_* або WHY_GAP). */
static uint8_t holdNow(uint32_t now)
{
	if (!timeReached(now, s_tPkt))                                { return WHY_GAP; }
	if (trxTransmissionEnabled || trxIsTransmitting)              { return DMR_POS_WHY_TX; }
	if (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN)        { return DMR_POS_WHY_TX; }   /* R127-FIX2: екран передачі ще не закрито */
	if (batteryIsLowCriticalVoltage())                            { return DMR_POS_WHY_BAT; }
	if ((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) != 0U)       { return DMR_POS_WHY_VOICE; }   /* R127-FIX1: не говоримо поверх чужого голосу */
	/* R127-FIX3: чужа активність на НАШОМУ таймслоті (голос будь-якої TG/ID, дані, CSBK) -- і коли звук закритий (TG не з групи прийому); пауза 2 с
	 * після кінця. На залізі 17:30 UTC маяк пішов поверх чужого мережевого виклику (TG 25504). Квитанція на пакет BM цей гейт не проходить -- вона одразу. */
	if ((uint32_t)(now - HRC6000TsLastActivityMs(dmrPosChannelTs())) < DP_TS_IDLE_MS) { return DMR_POS_WHY_BUSYTS; }
	if (dmrSmsPosBusy(DP_RX_IDLE_MS))                             { return DMR_POS_WHY_BUSY; }
	return 0U;
}

/* R127-FIX1: ідентичність каналу -- з НАЛАШТУВАНЬ каналу (частоти RX/TX, CC, TS з кодплага / VFO), а не з живого стану приймача. На ретрансляторі
 * приймач сам перемикає TS (захоплення TS чужого виклику при вимкненому фільтрі TS, dmrMonitorCapturedTS, uiChannelMode.c) і CC (проба CC при
 * вимкненому фільтрі CC, HR-C6000.c hrc6000SysInterruptHandler) -- кожна така зміна раніше скидала сесію (resetSession) і лічильник повторів ARS. */
static uint32_t channelHash(void)
{
	uint32_t h = currentChannelData->rxFreq;

	h = (h * 31U) ^ currentChannelData->txFreq;
	h = (h * 31U) ^ ((uint32_t)currentChannelData->txColor << 4) ^ (uint32_t)codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TIMESLOT_TWO);
	h = (h * 31U) ^ trxDMRID;
	h = (h * 31U) ^ s_cfgServer;
	return (h != 0U) ? h : 1U;
}

/* R127-FIX3: таймслот маяка -- з налаштувань каналу / VFO (той самий біт, що в channelHash), а не trxGetDMRTimeSlot(): живий TS змінюють і
 * захоплення чужого виклику кнопкою (uiChannelMode.c tsSetManualOverride), і перемикання TS. BM відповідає нам у той TS, звідки пакет. */
int dmrPosChannelTs(void)
{
	return ((currentChannelData != NULL) && (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_TIMESLOT_TWO) != 0U)) ? 1 : 0;
}

static void dgFail(uint8_t why)
{
	if (s_dgFail < 255U) { s_dgFail++; }
	s_dgWhy = why;
}

static void resetSession(void)
{
	s_ars = DMR_POS_ARS_WAIT;
	s_try = 0U;
	s_pend = (uint8_t)(PD_ARS | PD_CHG);   /* R130-EVBCN: після реєстрації -- один звіт без PTT */
	s_st &= (uint8_t)~(ST_TRIG | ST_ARS_SENT);
	s_st |= ST_EVENT;                      /* R130-EVBCN: і наступний PTT -- одразу, якщо звіт після зміни ще не пішов */
	s_srvIntS = 0U;
	s_ridLen = 0U;
}

/* ---------------- передача ---------------- */

static int sendUdp(uint32_t now, uint16_t port, const uint8_t *p, int len)
{
	uint8_t seq = dmrDataTxSeq();
	int r = (len > 0) ? dmrSmsSendUdp(s_cfgServer, port, p, len) : -1;

	s_tPkt = now + ((r == 0) ? DP_PKT_GAP_MS : DP_ERR_GAP_MS);
	if (r == 0)
	{
		/* R127-FIX2: «Відпр.» -- лише коли пакет справді пішов в ефір (результат передачі, posTxOutcome), а не коли його поставлено в чергу */
		s_posTxSeq = seq;
		s_st |= ST_OUTCOME;
		s_dgAck = DMR_POS_ACK_UNCONF;              /* R127-FIX3 (рішення 14): маяк завжди unconfirmed */
		dmrDataTxSetTs(dmrPosChannelTs());         /* R127-FIX3: у таймслот каналу, не в захоплений приймачем; після передачі -- назад */
	}
	else
	{
		dgFail((uint8_t)(DMR_POS_WHY_ERR | ((uint8_t)((-r) & 0x0F) << 4)));
	}
	return (r == 0) ? 1 : 0;
}

static int sendReport(uint32_t now, uint8_t doc, const uint8_t *rid, int ridLen)
{
	uint8_t out[DMR_POS_LRRP_MAX];
	int32_t la = 0, lo = 0;
	int have = aprsModeOwnPositionAny(&la, &lo) ? 1 : 0;
	uint32_t utc = (uint32_t)getRtcTime_custom();
	int n;

	if (!have && (doc != DMR_POS_DOC_IMM_REPORT))
	{
		s_tRep = now;                 /* позиції нема -- звіт за подією не шлемо, подію знято, наступна спроба -- PTT через інтервал */
		s_st = (uint8_t)((s_st | ST_REPORTED) & ~ST_EVENT);
		s_pend &= (uint8_t)~PD_CHG;
		return 0;
	}
	n = dmrPosLrrpBuildReport(doc, rid, ridLen, have, la, lo, (utc >= SMS_TIME_VALID_MIN) ? utc : 0U, out);
	if (sendUdp(now, DMR_SMS_PORT_LRRP, out, n))
	{
		if (have)
		{
			/* R130-EVBCN: будь-який звіт з позицією (PTT, зміна каналу, Immediate) -- новий відлік «Не частіше», подія і звіт після зміни виконані */
			s_tRep = now;
			s_st = (uint8_t)((s_st | ST_REPORTED) & ~ST_EVENT);
			s_pend &= (uint8_t)~PD_CHG;
		}
		return 1;
	}
	return 0;
}

static void sendArs(uint32_t now)
{
	uint8_t out[DMR_POS_ARS_MAX];
	int n = dmrPosArsBuildReg(trxDMRID, (s_pend & PD_ARS_REFRESH) ? DMR_POS_ARS_EVENT_REFRESH : DMR_POS_ARS_EVENT_INITIAL, out);

	if (!sendUdp(now, DMR_SMS_PORT_ARS, out, n))
	{
		return;                       /* лишається PD_ARS -- спробуємо після паузи помилки */
	}
	s_pend &= (uint8_t)~(PD_ARS | PD_ARS_REFRESH);
	s_st |= ST_ARS_SENT;
	if (s_ars != DMR_POS_ARS_REG)
	{
		s_ars = DMR_POS_ARS_WAIT;
	}
	s_tArs = now + arsWaitMs(s_try);
	if (s_try < 255U)
	{
		s_try++;
	}
}

static uint32_t menuIntMs(void)
{
	return (uint32_t)dmrPosIntervalMin(s_cfgInt) * 60000U;
}

/* R130-EVBCN (рішення 15): розкладу звітів нема -- ні за запитом сервера (Triggered, раніше max(меню, сервер), рішення 1), ні запасних 0x0D за
 * інтервалом меню (рішення 7). Прибрано reportIntMs() і гілку «настав інтервал» у somethingDue()/sendDue(). Інтервал меню тепер -- лише
 * «не частіше» для звіту після PTT. Звіт можна слати, коли є кому: діє запит сервера (його request-id) або запасний (fallbackActive:
 * ARS прийнято 60 с без запиту / «нема відп.», id 00000001). */
static int reportReady(uint32_t now)
{
	return ((s_st & ST_TRIG) != 0U) || fallbackActive(now);
}

/* Чи є що слати зараз (без урахування затримок) -- щоб причину затримки записувати лише тоді, коли вона справді щось затримує. */
static int somethingDue(uint32_t now)
{
	if ((s_pend & (PD_REJ | PD_START_ANS | PD_STOP_ANS | PD_IMM | PD_PTT)) != 0U)
	{
		return 1;
	}
	if (((s_pend & PD_ARS) != 0U) && timeReached(now, s_tArs))
	{
		return 1;
	}
	return (((s_pend & PD_CHG) != 0U) && reportReady(now)) ? 1 : 0;
}

/* Одна передача за тік; порядок: відповіді на запити -> реєстрація -> звіти за подією. */
static void sendDue(uint32_t now)
{
	if (s_pend & PD_REJ)
	{
		uint8_t out[DMR_POS_LRRP_MAX];
		int withRid = (s_rejDoc & REJ_WITH_RID) ? 1 : 0;   /* задовгий id не збережено -- відповідь без нього */
		int n = dmrPosLrrpBuildAnswer((uint8_t)(s_rejDoc & 0x7FU), withRid ? s_rid : NULL, withRid ? s_ridLen : 0, DMR_POS_RES_BAD, out);

		if (sendUdp(now, DMR_SMS_PORT_LRRP, out, n)) { s_pend &= (uint8_t)~PD_REJ; }
		return;
	}
	if (s_pend & (PD_START_ANS | PD_STOP_ANS))
	{
		uint8_t out[DMR_POS_LRRP_MAX];
		int n = dmrPosLrrpBuildAnswer((s_pend & PD_STOP_ANS) ? DMR_POS_DOC_STOP_ANSWER : DMR_POS_DOC_START_ANSWER, s_rid, s_ridLen, DMR_POS_RES_OK, out);

		if (sendUdp(now, DMR_SMS_PORT_LRRP, out, n)) { s_pend &= (uint8_t)~(PD_START_ANS | PD_STOP_ANS); }
		return;
	}
	if (s_pend & PD_IMM)
	{
		if (sendReport(now, DMR_POS_DOC_IMM_REPORT, s_rid, s_ridLen)) { s_pend &= (uint8_t)~PD_IMM; }
		return;
	}
	if ((s_pend & PD_ARS) && timeReached(now, s_tArs))
	{
		sendArs(now);
		return;
	}

	/* Звіти за подією: після PTT -- один, якщо минуло >= «Не частіше» або була подія (канал / TG); після зміни каналу -- один. */
	{
		int trig = (s_st & ST_TRIG) ? 1 : 0;
		int ready = reportReady(now);
		static const uint8_t RID_FALLBACK[4] = { 0x00U, 0x00U, 0x00U, 0x01U };

		if (s_pend & PD_PTT)
		{
			s_pend &= (uint8_t)~PD_PTT;
			if (ready && (((s_st & (ST_EVENT | ST_REPORTED)) != ST_REPORTED) || timeReached(now, s_tRep + menuIntMs())))
			{
				sendReport(now, DMR_POS_DOC_TRIG_REPORT, trig ? s_rid : RID_FALLBACK, trig ? s_ridLen : 4);
				return;
			}
		}
		if ((s_pend & PD_CHG) && ready)
		{
			sendReport(now, DMR_POS_DOC_TRIG_REPORT, trig ? s_rid : RID_FALLBACK, trig ? s_ridLen : 4);   /* невдача постановки -- PD_CHG лишається */
		}
	}
}

/* R127-FIX2: результат передачі нашого пакета. Пішли всі burst-и -- «Відпр.» +1; ретранслятор не прокинувся / передача обірвалась --
 * невдача («Причина: пробудж.» / «тайм-аут»), наступний пакет не раніше ніж за 60 с (як після помилки постановки). */
static void posTxOutcome(uint32_t now)
{
	uint16_t w;
	uint8_t r;

	if (((s_st & ST_OUTCOME) == 0U) || (dmrDataTxSeq() == s_posTxSeq) || (dmrDataTxBusy() != 0))
	{
		return;
	}
	s_st &= (uint8_t)~ST_OUTCOME;
	r = dmrDataTxLastResult(&w);
	s_dgWake = w;
	if (r == DMR_DATA_TXR_OK)
	{
		if (s_dgTx < 255U) { s_dgTx++; }
	}
	else
	{
		dgFail((r == DMR_DATA_TXR_WAKE_FAILED) ? DMR_POS_WHY_WAKE : DMR_POS_WHY_TXTO);
		s_tPkt = now + DP_ERR_GAP_MS;
	}
}

/* ---------------- головний цикл ---------------- */

void dmrPosTick(void)
{
	uint32_t now = ticksGetMillis();

	posTxOutcome(now);

	/* Змінене в меню, а з «Налаштувань» вийшли не через RED (зміна екрана, вимкнення сесії) -- записати тут, поза сесією. */
	if (((s_cfgState & 0x02U) != 0U) && (aprsModeCfgSessionActive() == false))
	{
		dmrPosCfgSave();
	}

	if (paused())
	{
		if (s_st & ST_ACTIVE)
		{
			s_st &= (uint8_t)~(ST_ACTIVE | ST_TRIG | ST_ARS_SENT);
			s_pend = 0U;
			s_ars = DMR_POS_ARS_OFF;
			s_chHash = 0U;            /* повернення = зміна каналу */
		}
		return;
	}
	s_st |= ST_ACTIVE;

	/* Спад PTT голосової передачі. R127-FIX1: голос -- це передача з ВІДКРИТИМ екраном передачі (uiTxScreen: PTT/VOX голосу). Передача даних
	 * (SMS, маяк, квитанція, dmr_data.c) теж ставить trxTransmissionEnabled, але екрана передачі не відкриває; ознака R127 «черга даних
	 * порожня» хибно спрацьовувала: dmrDataTxEnd() у перериванні гасить s_dataTxActive раніше за trxTransmissionEnabled. */
	if (trxTransmissionEnabled && (menuSystemGetCurrentMenuNumber() == UI_TX_SCREEN))
	{
		s_st |= ST_VOICE_TX;
	}
	else if (((s_st & ST_VOICE_TX) != 0U) && (trxTransmissionEnabled == false))
	{
		s_st &= (uint8_t)~ST_VOICE_TX;
		dmrPosPttReleased();
	}

	/* Канал: перший тік -- старт через 5-15 с; зміна -- реєстрація, коли простоїть 5 с (кожна нова зміна відсуває).
	 * Під час передачі не дивимось: trxGetFrequency() тоді дає частоту TX (рознос ретранслятора) -- це не зміна каналу. */
	if (trxTransmissionEnabled == false)
	{
		uint32_t h = channelHash();

		if (h != s_chHash)
		{
			uint32_t delay = DP_SETTLE_MS;

			if ((s_st & ST_STARTED) == 0U)
			{
				delay = 5000U + ((trxDMRID % 11U) * 1000U);   /* 5..15 с, розкид за ID */
				s_st |= ST_STARTED;
			}
			s_chHash = h;
			resetSession();
			s_tArs = now + delay;
			tgWatchRebase(&s_tgw, trxTalkGroupOrPcId);   /* R130-EVBCN: TG нового каналу -- не окрема подія (зміна каналу вже подія) */
			return;
		}
	}

	/* R130-EVBCN (рішення 20): ручна зміна TG передачі = подія: наступний PTT дає звіт одразу. Без нової ARS і не в channelHash: для BM реєстрація
	 * прив'язана до ID/ретранслятора, а не до TG. Подія -- лише коли новий TG простояв 2 с і ми не передаємо (tg_watch.h). */
	if (tgWatchStep(&s_tgw, trxTalkGroupOrPcId, trxTransmissionEnabled ? 1 : 0, now))
	{
		s_st |= ST_EVENT;
	}

	/* ARS у дорозі без відповіді -- повтор або «нема відповіді». */
	if ((s_st & ST_ARS_SENT) && timeReached(now, s_tArs))
	{
		s_st &= (uint8_t)~ST_ARS_SENT;
		if (s_try > 5U)
		{
			s_ars = DMR_POS_ARS_NORESP;   /* тиша до зміни каналу; запасний звіт -- так (RadioFoundry) */
		}
		else
		{
			s_pend |= PD_ARS;
			s_tArs = now;
		}
	}
	/* Оновлення реєстрації за часом із відповіді. */
	if ((s_ars == DMR_POS_ARS_REG) && ((s_st & ST_ARS_SENT) == 0U) && ((s_pend & PD_ARS) == 0U) && (s_tArs != 0U) && timeReached(now, s_tArs))
	{
		s_pend |= (uint8_t)(PD_ARS | PD_ARS_REFRESH);
		s_try = 0U;
	}

	/* R127-FIX1: ARS, яку за вікно спроби так і не вдалося відправити (затримки, помилки постановки), рахується як спроба без відповіді. Інакше
	 * постійне відкладення «заморожувало» лічильник повторів: «ARS: чекає» назавжди, ні «нема відп.», ні запасного звіту (Г1, R127 на залізі). */
	if (((s_pend & PD_ARS) != 0U) && ((s_st & ST_ARS_SENT) == 0U) && timeReached(now, s_tArs + arsWaitMs(s_try)))
	{
		dgFail((s_dgWhy != DMR_POS_WHY_NONE) ? s_dgWhy : DMR_POS_WHY_BUSY);
		if (s_try < 255U)
		{
			s_try++;
		}
		if (s_try > 5U)
		{
			s_pend &= (uint8_t)~(PD_ARS | PD_ARS_REFRESH);
			s_ars = DMR_POS_ARS_NORESP;   /* далі -- запасний звіт, як після 5 повторів без відповіді */
		}
		else
		{
			s_tArs = now;                 /* нова спроба одразу, нове вікно */
		}
	}

	if (!somethingDue(now))
	{
		return;
	}
	{
		uint8_t why = holdNow(now);

		if (why != 0U)
		{
			if (why != WHY_GAP)
			{
				s_dgWhy = why;
			}
			return;
		}
	}
	sendDue(now);
}

void dmrPosPttReleased(void)
{
	uint32_t now = ticksGetMillis();

	cfgEnsure();
	if (((s_st & ST_ACTIVE) == 0U) || ((s_cfgFlags & DMR_POS_CFG_F_AFTER_PTT) == 0U))
	{
		return;
	}
	s_pend |= PD_PTT;
	if (!timeReached(s_tPkt, now + DP_PTT_DELAY_MS))
	{
		s_tPkt = now + DP_PTT_DELAY_MS;   /* ~2 с після спаду PTT (рішення 1) */
	}
}

/* ---------------- прийом ---------------- */

static void takeRid(const dmrPosLrrpReq_t *q)
{
	if ((q->ridLen != s_ridLen) || (memcmp(q->rid, s_rid, q->ridLen) != 0))
	{
		/* Інший request-id: місце одне (request-id[8]) -- попередній тригер і відповіді на нього знімаються. Діючий тригер
		 * сервер відновить своїм запитом на наступній реєстрації, а до того -- запасний звіт. */
		s_st &= (uint8_t)~ST_TRIG;
		s_pend &= (uint8_t)~(PD_START_ANS | PD_STOP_ANS | PD_IMM);
		memcpy(s_rid, q->rid, q->ridLen);
		s_ridLen = q->ridLen;
	}
}

void dmrPosRxUdp(uint32_t peer, uint16_t port, const uint8_t *p, int len)
{
	uint32_t now = ticksGetMillis();

	cfgEnsure();
	/* R127-FIX1 (рішення 10): остання відповідь нам на 4005/4001 -- від кого й що, навіть якщо далі відкинемо. */
	{
		uint8_t kind = DMR_POS_RX_OTHER;

		if ((p != NULL) && (len > 0))
		{
			if (port == DMR_SMS_PORT_ARS)
			{
				uint8_t t, rf;
				uint16_t m;

				if (dmrPosArsParse(p, len, &t, &rf, &m))
				{
					kind = (t == DMR_POS_ARS_T_ACK) ? (rf ? DMR_POS_RX_REFUSED : DMR_POS_RX_ACK) : ((t == DMR_POS_ARS_T_QUERY) ? DMR_POS_RX_QUERY : DMR_POS_RX_OTHER);
				}
			}
			else
			{
				dmrPosLrrpReq_t q;

				if (dmrPosLrrpParseRequest(p, len, &q))
				{
					kind = DMR_POS_RX_LRRP;
				}
			}
		}
		s_dgPeer = peer;
		s_dgRx = (uint8_t)(kind | ((((s_st & ST_ACTIVE) == 0U) || (peer != s_cfgServer)) ? DMR_POS_RX_DROPPED : 0U));
	}
	/* Лише від нашого сервера і лише коли служба працює (AES-канал, «Подвійний прийом» та ін. -- link-ACK уже поставлено, решта -- ні). */
	if (((s_st & ST_ACTIVE) == 0U) || (peer != s_cfgServer) || (p == NULL) || (len <= 0))
	{
		return;
	}

	if (port == DMR_SMS_PORT_ARS)
	{
		uint8_t type, refused;
		uint16_t refreshMin;

		if (!dmrPosArsParse(p, len, &type, &refused, &refreshMin))
		{
			return;
		}
		if (type == DMR_POS_ARS_T_QUERY)
		{
			s_pend |= PD_ARS;                  /* «зареєструйся» -- одразу (з правилом 10 с) */
			s_pend &= (uint8_t)~PD_ARS_REFRESH;
			s_st &= (uint8_t)~ST_ARS_SENT;
			s_try = 0U;
			s_tArs = now;
			if (s_ars != DMR_POS_ARS_REG)
			{
				s_ars = DMR_POS_ARS_WAIT;
			}
		}
		else if (type == DMR_POS_ARS_T_ACK)
		{
			s_st &= (uint8_t)~ST_ARS_SENT;
			s_pend &= (uint8_t)~(PD_ARS | PD_ARS_REFRESH);
			s_try = 0U;
			if (refused)
			{
				s_ars = DMR_POS_ARS_REFUSED;
				s_st &= (uint8_t)~ST_TRIG;
				s_pend &= (uint8_t)~PD_CHG;    /* R130-EVBCN: відмова -- звіту після зміни каналу не буде */
				s_tArs = 0U;
			}
			else
			{
				s_ars = DMR_POS_ARS_REG;
				s_tReg = now;
				s_tArs = (refreshMin != 0U) ? (now + (uint32_t)refreshMin * 60000U) : 0U;   /* 0 -- не оновлювати */
				if ((s_tArs == 0U) && (refreshMin != 0U)) { s_tArs = 1U; }   /* 0 -- «не оновлювати»: збіг з переповненням відсуваємо на 1 мс */
			}
		}
		return;
	}

	if (port == DMR_SMS_PORT_LRRP)
	{
		dmrPosLrrpReq_t q;

		if (!dmrPosLrrpParseRequest(p, len, &q))
		{
			return;
		}
		if (q.flags & DMR_POS_REQF_RID_LONG)
		{
			if (q.kind != DMR_POS_REQ_PROTOCOL)
			{
				s_rejDoc = (q.kind == DMR_POS_REQ_STOP) ? DMR_POS_DOC_STOP_ANSWER :
						((q.kind == DMR_POS_REQ_IMMEDIATE) ? DMR_POS_DOC_IMM_REPORT : DMR_POS_DOC_START_ANSWER);
				s_pend |= PD_REJ;
			}
			return;
		}
		switch (q.kind)
		{
			case DMR_POS_REQ_IMMEDIATE:
				takeRid(&q);
				s_pend |= PD_IMM;
				break;
			case DMR_POS_REQ_START:
				if (((q.flags & DMR_POS_REQF_PERIODIC) == 0U) || (q.flags & DMR_POS_REQF_EMERGENCY))
				{
					/* Тривога / одноразовий / лише дистанція: таких тригерів у нас нема -- 0x0A (як RadioFoundry) */
					takeRid(&q);
					s_rejDoc = (uint8_t)(DMR_POS_DOC_START_ANSWER | REJ_WITH_RID);
					s_pend |= PD_REJ;
					break;
				}
				takeRid(&q);
				s_st |= ST_TRIG;
				s_srvIntS = (uint16_t)((q.intervalS > 65535U) ? 65535U : ((q.intervalS < DP_SRV_INT_MIN_S) ? DP_SRV_INT_MIN_S : q.intervalS));
				s_pend |= PD_START_ANS;
				break;
			case DMR_POS_REQ_STOP:
				takeRid(&q);
				s_st &= (uint8_t)~ST_TRIG;
				s_srvIntS = 0U;
				s_pend |= PD_STOP_ANS;
				break;
			default:
				break;                         /* Protocol -- не відповідаємо (як RadioFoundry) */
		}
	}
}

#endif /* DMR_POS */
