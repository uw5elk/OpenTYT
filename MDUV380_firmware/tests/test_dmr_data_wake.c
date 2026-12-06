/*
 * test_dmr_data_wake.c -- R127-FIX2: передача даних (SMS, маяк DMR, RCTL) через ретранслятор, що спить.
 * Лінкує СПРАВЖНІ functions/dmr_data.c (ключування, опитування завершення) і functions/rxPowerSaving.c (еко-режим приймача).
 * HR-C6000 -- модель: пробудження ретранслятора (WAITING -> AWAKEN за W мс або FAILED за 2,4 с), далі burst-и черги раз на 60 мс
 * (як TX_2 через слот), кінець черги -> dmrDataTxEnd() (як ISR). Живлення приймача -- модель trxPowerUpDownRxAndC6000() з ТІЄЮ САМОЮ
 * умовою відмови, що в trx.c («не вмикати, поки передаємо» -- її текст перевіряє tools/test_r127fix2.py).
 *
 * Що доводимо:
 *  Е1 (причина, СПРАВЖНІЙ rxPowerSaving.c): еко у фазі «приймач вимкнено», ключування даних БЕЗ виводу з еко (як R127-FIX1) ->
 *     еко-тік бачить передачу, але живлення не вмикається -- чипи лишаються вимкнені (пробудження й burst-и не підуть);
 *  Е2 (виправлення, СПРАВЖНІЙ dmrDataKeyTx): те саме, але через dmrDataTxLoad -- приймач увімкнено ДО ключування, пробудження й усі burst-и пішли;
 *  Е3 FAILED: опитування закінчує передачу одразу (не чекає 3 с), результат «не прокинувся», ПА знято, HR-C6000 -- у спокій;
 *  Е4 DMO -- без пробудження, як було;
 *  Е5 повільне пробудження (1,8 с) + довга черга (27 burst-ів, ~1,6 с) = 3,4 с > 3 с -- НЕ обрізається (таймаут без поступу);
 *  Е6 burst-и зупинились посеред черги -- «тайм-аут» через 3 с без поступу;
 *  Е7 лічильник результатів зростає на кожну завершену передачу.
 * R127-FIX3 (п.3, п.4):
 *  Е8  ретранслятор активний і синхронізований (HRC6000RepeaterActiveForTx) -- передача БЕЗ HRC6000ForceDMRIdleForTx і без пробудження
 *      («Downlink Activate»), перший burst -- за ~60 мс (як голосовий PTT у hang time);
 *  Е9  «активний», але старт без пробудження не стався за 300 мс -- запасний шлях: IDLE і звичайне пробудження, усі burst-и пішли;
 *  Е10 (DMR_POS) таймслот на одну передачу (dmrDataTxSetTs): під час передачі -- TS каналу, після -- TS приймача як був; одноразово.
 */
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "functions/dmr_data.h"
#include "functions/dmr_data_txr.h"
#include "functions/dmr_pos_cfg.h"   /* R127-FIX3: DMR_POS -- Е10 */
#include "functions/rxPowerSaving.h"
#include "functions/trx.h"
#include "functions/ticks.h"
#include "functions/settings.h"
#include "functions/codeplug.h"
#include "functions/sound.h"
#include "hardware/HR-C6000.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiGlobals.h"
#include "usb/usb_com.h"
#include "interfaces/clockManager.h"

static int fails = 0;
#define CHECK(c, ...) do { if (c) { printf("  ok   "); } else { printf("  FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

/* ---------------- світ ---------------- */
static uint32_t s_now = 1000;
uint32_t ticksGetMillis(void) { return s_now; }
volatile bool trxTransmissionEnabled = false;
volatile bool trxIsTransmitting = false;
uint32_t trxDMRID = 2550313;
static int s_ts, s_tsSets;
int trxGetDMRTimeSlot(void) { return s_ts; }
void trxSetDMRTimeSlot(int ts, bool resync) { (void)resync; s_ts = ts; s_tsSets++; }
static int s_mode = RADIO_MODE_DIGITAL;
int trxGetMode(void) { return s_mode; }
volatile int settingsUsbMode = USB_MODE_CPS;
static CodeplugChannel_t s_ch;
CodeplugChannel_t *currentChannelData = &s_ch;
uint8_t codeplugChannelGetFlag(CodeplugChannel_t *c, ChannelFlag_t f) { (void)c; (void)f; return 0; }
int menuSystemGetCurrentMenuNumber(void) { return UI_CHANNEL_MODE; }
volatile int16_t *melody_play = NULL;
bool voicePromptsIsPlaying(void) { return false; }
bool voxIsEnabled(void) { return false; }
bool callReplayIsPlaying(void) { return false; }
bool isCompressingAMBE = false;
bool USB_DeviceIsResetting(void) { return false; }
void clockManagerSetRunMode(uint8_t c, clockManagerSpeedSetting_t s) { (void)c; (void)s; }
Task_t hrc6000Task, beepTask;
void vTaskResume(TaskHandle_t t) { (void)t; }
void vTaskSuspend(TaskHandle_t t) { (void)t; }
void dmrRctlNoteOwnTxEnd(uint32_t ms) { (void)ms; }
void trxPostponeReadRSSIAndNoise(uint32_t ms) { (void)ms; }
uiDataGlobal_t uiDataGlobal;
settingsStruct_t nonVolatileSettings;
void ticksTimerStart(ticksTimer_t *t, uint32_t timeout) { t->start = s_now; t->timeout = timeout; }
bool ticksTimerHasExpired(ticksTimer_t *t) { return (s_now - t->start) >= t->timeout; }

/* Живлення приймача: та сама умова відмови, що в trx.c trxPowerUpDownRxAndC6000(). */
static bool s_powered = true;      /* powerUpDownState */
static int  s_powerRefused;
bool trxPowerUpDownRxAndC6000(bool powerUp, bool includeC6000, bool includeMic)
{
	(void)includeC6000; (void)includeMic;
	if ((powerUp == s_powered) || trxTransmissionEnabled || trxIsTransmitting)
	{
		if (powerUp && !s_powered) { s_powerRefused++; }
		return false;
	}
	s_powered = powerUp;
	return powerUp ? false : true;
}

/* Передача: як trx.c (trxEnableTransmission -> trxSetTX ставить прапорець; trxDisableTransmission -> прийом) */
static int s_paOn, s_disableCalls, s_forceIdleCalls;
void trxEnableTransmission(void) { trxTransmissionEnabled = true; s_paOn = 1; }
void trxDisableTransmission(void) { s_paOn = 0; s_disableCalls++; }

/* ---------------- модель HR-C6000 ---------------- */
static int      s_waking = WAKING_MODE_NONE;
static int      s_rmo = 1;            /* RMO (ретранслятор) */
static uint32_t s_wakeAfterMs = 900;  /* відповідь ретранслятора; 0 -- не відповідає (FAILED за 2,4 с) */
static uint32_t s_keyAt;              /* коли ISR побачив ключування */
static int      s_keyed;
static int      s_burstsSent;
static int      s_stallAfter = -1;    /* зупинити burst-и після N (Е6) */
static uint32_t s_lastBurstAt;
static int      s_repActive;          /* R127-FIX3: ретранслятор зараз активний і ми синхронізовані */
static int      s_idleForced;         /* HRC6000ForceDMRIdleForTx() кликали -- стан-машина в IDLE -> пробудження */
static int      s_activeNoStart;      /* Е9: «активний», але старт із RX_1 не відбувається */
static int      s_tsDuringTx = -1;    /* TS у мить першого burst-а */

int  HRC6000GetIsWakingState(void) { return s_waking; }
void HRC6000ForceDMRIdleForTx(void) { s_waking = WAKING_MODE_NONE; trxIsTransmitting = false; s_keyed = 0; s_forceIdleCalls++; s_idleForced = 1; }
bool HRC6000RepeaterActiveForTx(void) { return (s_rmo && s_repActive) ? true : false; }
void HRC6000ResetTimeSlotDetection(void) { }
void HRC6000ClearActiveDMRID(void) { }

static void isrModel(void)
{
	if (!trxTransmissionEnabled || !s_powered)
	{
		/* чипи вимкнено: TS-переривань нема; задача hrc6000 рахує тайм-аут пробудження -> FAILED за ~2,4 с */
		if (trxTransmissionEnabled && !s_powered && s_rmo)
		{
			if (!s_keyed) { s_keyed = 1; s_keyAt = s_now; s_waking = WAKING_MODE_WAITING; }
			else if ((s_now - s_keyAt) >= 2408U) { s_waking = WAKING_MODE_FAILED; }
		}
		return;
	}
	if (!s_keyed)
	{
		if (s_rmo && s_repActive && !s_idleForced && s_activeNoStart)
		{
			return;                         /* Е9: зі стану RX_1 передача не почалась (нема синхронізації слота) */
		}
		s_keyed = 1;
		s_keyAt = s_now;
		/* RMO: з IDLE (ForceDMRIdleForTx) -- пробудження; ретранслятор активний і стан не скидали -- одразу передача (case DMR_STATE_RX_1) */
		s_waking = (s_rmo && (s_idleForced || !s_repActive)) ? WAKING_MODE_WAITING : WAKING_MODE_NONE;
		s_lastBurstAt = s_now;
	}
	if (s_waking == WAKING_MODE_WAITING)
	{
		if ((s_wakeAfterMs != 0U) && ((s_now - s_keyAt) >= s_wakeAfterMs)) { s_waking = WAKING_MODE_AWAKEN; s_lastBurstAt = s_now + 150U; }
		else if ((s_wakeAfterMs == 0U) && ((s_now - s_keyAt) >= 2408U)) { s_waking = WAKING_MODE_FAILED; }
		return;
	}
	if (s_waking == WAKING_MODE_FAILED)
	{
		return;
	}
	/* AWAKEN або DMO: burst раз на 60 мс */
	if ((int32_t)(s_now - s_lastBurstAt) >= 60)
	{
		uint8_t t, pl[DMR_DATA_BURST_LEN];

		s_lastBurstAt = s_now;
		if ((s_stallAfter >= 0) && (s_burstsSent >= s_stallAfter))
		{
			return;
		}
		trxIsTransmitting = true;
		if (dmrDataTxNextBurst(&t, pl))
		{
			if (s_burstsSent == 0) { s_tsDuringTx = s_ts; }
			s_burstsSent++;
		}
		else
		{
			dmrDataTxEnd();                 /* як ISR TX_2: черга вичерпана */
			trxIsTransmitting = false;
			s_waking = WAKING_MODE_NONE;
		}
	}
}

/* ---------------- таймерні колбеки (головний цикл) ---------------- */
#define MAXCB 8
static struct { void (*fn)(void); uint32_t due; } s_cb[MAXCB];
bool addTimerCallback(void (*fn)(void), uint32_t ms, int menu, bool updateExisting)
{
	(void)menu; (void)updateExisting;
	for (int i = 0; i < MAXCB; i++)
	{
		if (s_cb[i].fn == NULL) { s_cb[i].fn = fn; s_cb[i].due = s_now + ms; return true; }
	}
	return false;
}
static void runFor(uint32_t ms)
{
	for (uint32_t k = 0; k < ms; k++)
	{
		s_now++;
		for (int i = 0; i < MAXCB; i++)
		{
			if ((s_cb[i].fn != NULL) && ((int32_t)(s_now - s_cb[i].due) >= 0))
			{
				void (*f)(void) = s_cb[i].fn;
				s_cb[i].fn = NULL;
				f();
			}
		}
		isrModel();
	}
}

static uint8_t q[40 * (1 + DMR_DATA_BURST_LEN)];
static void reset(void)
{
	memset(s_cb, 0, sizeof s_cb);
	trxTransmissionEnabled = false; trxIsTransmitting = false;
	s_waking = WAKING_MODE_NONE; s_keyed = 0; s_burstsSent = 0; s_stallAfter = -1;
	s_paOn = 0; s_disableCalls = 0; s_forceIdleCalls = 0; s_powerRefused = 0;
	s_repActive = 0; s_idleForced = 0; s_activeNoStart = 0; s_tsDuringTx = -1;
	s_now += 5000;
}
/* Одна передача: черга з n burst-ів, ключування через 100 мс (dmrDataTxLoad). Повертає мс від Load до кінця передачі. */
static uint32_t txRun(int n, uint32_t limitMs)
{
	uint32_t t0 = s_now;
	uint8_t seq0 = dmrDataTxSeq();

	memset(q, 0x30, sizeof q);
	dmrDataTxLoad(q, (uint8_t)n);
	while (((dmrDataTxSeq() == seq0) || dmrDataTxBusy()) && ((s_now - t0) < limitMs))
	{
		runFor(1);
	}
	return s_now - t0;
}

int main(void)
{
	uiEvent_t ev;
	uint16_t w;
	uint32_t dt;

	printf("test_dmr_data_wake:\n");
	memset(&ev, 0, sizeof ev);
	rxPowerSavingSetLevel(1);

	/* Е1: СПРАВЖНІЙ rxPowerSaving.c -- еко вимикає приймач; ключування без виводу з еко (поведінка до R127-FIX2) */
	{
		reset();
		rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
		for (int i = 0; i < 40 && rxPowerSavingIsRxOn(); i++) { s_now += 3000; rxPowerSavingTick(&ev, false); }
		CHECK(!rxPowerSavingIsRxOn() && !s_powered, "Е1: еко-режим вимкнув приймач (фаза RX_IS_OFF)");
		trxTransmissionEnabled = true;            /* як dmrDataKeyTx R127-FIX1: trxEnableTransmission() без rxPowerSavingSetState() */
		rxPowerSavingTick(&ev, false);
		CHECK(!s_powered && (s_powerRefused > 0), "Е1: еко-тік бачить передачу, але trxPowerUpDownRxAndC6000(true) відмовляє -- чипи ВИМКНЕНІ під час передачі (причина)");
		CHECK(rxPowerSavingIsRxOn(), "Е1: при цьому стан еко -- «неактивний» (ніхто більше не вмикає)");
		trxTransmissionEnabled = false;
		s_powered = true;                         /* привести модель до норми */
		rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
	}

	/* Е2: СПРАВЖНІЙ dmrDataKeyTx -- та сама фаза еко, але приймач вмикається ДО ключування */
	{
		reset();
		for (int i = 0; i < 40 && rxPowerSavingIsRxOn(); i++) { s_now += 3000; rxPowerSavingTick(&ev, false); }
		CHECK(!s_powered, "Е2: до передачі приймач вимкнено еко-режимом");
		s_wakeAfterMs = 900;
		dt = txRun(11, 6000);
		CHECK(s_powerRefused == 0 && s_burstsSent == 11, "Е2: приймач увімкнено до ключування, усі 11 burst-ів пішли (%d)", s_burstsSent);
		CHECK(dmrDataTxLastResult(&w) == DMR_DATA_TXR_OK && w >= 899U && w <= 910U, "Е2: результат OK, пробудження %u мс (≈900)", w);
		CHECK(s_paOn == 0, "Е2: ПА знято після кінця");
	}

	/* Е3: ретранслятор не відповідає -- FAILED, кінець одразу */
	{
		reset();
		s_wakeAfterMs = 0;
		dt = txRun(11, 6000);
		CHECK(dmrDataTxLastResult(&w) == DMR_DATA_TXR_WAKE_FAILED && w == DMR_DATA_WAKE_FAILED, "Е3: результат «не прокинувся», пробудження FAILED");
		CHECK(dt < 2700U, "Е3: передачу завершено одразу після FAILED (%u мс від постановки), а не за таймаутом 3 с", dt);
		CHECK(s_burstsSent == 0 && s_paOn == 0 && !trxTransmissionEnabled, "Е3: burst-ів не було, ПА знято, trxTransmissionEnabled скинуто");
		CHECK(s_forceIdleCalls >= 2 && s_waking == WAKING_MODE_NONE, "Е3: HR-C6000 повернуто в спокій (isWaking NONE)");
	}

	/* Е4: DMO -- без пробудження */
	{
		reset();
		s_rmo = 0;
		txRun(8, 6000);
		CHECK(dmrDataTxLastResult(&w) == DMR_DATA_TXR_OK && w == DMR_DATA_WAKE_NONE && s_burstsSent == 8, "Е4: DMO -- OK, «без пробудження», 8 burst-ів");
		s_rmo = 1;
	}

	/* Е5: повільне пробудження + довга черга > 3 с від ключування */
	{
		reset();
		s_wakeAfterMs = 1800;
		dt = txRun(27, 8000);
		CHECK(dmrDataTxLastResult(&w) == DMR_DATA_TXR_OK && s_burstsSent == 27, "Е5: пробудження 1,8 с + 27 burst-ів (%u мс) -- пішли всі (%d), не обрізано", dt, s_burstsSent);
		CHECK(dt > 3100U, "Е5: передача справді довша за 3 с (%u мс)", dt);
	}

	/* Е6: burst-и зупинились посеред черги -- «тайм-аут» без поступу */
	{
		reset();
		s_wakeAfterMs = 900;
		s_stallAfter = 5;
		dt = txRun(11, 9000);
		CHECK(dmrDataTxLastResult(&w) == DMR_DATA_TXR_TIMEOUT && s_burstsSent == 5, "Е6: після 5 burst-ів тиша -- результат «тайм-аут»");
		CHECK(dt >= 3000U && dt < 5000U && s_paOn == 0, "Е6: кінець через ~3 с без поступу (%u мс), ПА знято", dt);
	}

	/* Е7: лічильник результатів */
	{
		uint8_t s0 = dmrDataTxSeq();
		reset(); s_wakeAfterMs = 900; txRun(3, 6000);
		reset(); txRun(3, 6000);
		CHECK((uint8_t)(dmrDataTxSeq() - s0) == 2, "Е7: дві передачі -- лічильник +2");
	}

	/* Е8: ретранслятор активний (hang time, щойно передав пакет нам) -- без пробудження */
	{
		reset();
		s_repActive = 1;
		s_wakeAfterMs = 900;
		uint32_t t0 = s_now;
		uint32_t first = 0;
		memset(q, 0x30, sizeof q);
		dmrDataTxLoadDelayedEx(q, 1, 15, 1);   /* як квитанція SMS: 1 burst, ключування через 15 мс, швидкий кінець */
		while ((dmrDataTxBusy() || (s_burstsSent == 0)) && ((s_now - t0) < 4000U)) { runFor(1); if (!first && s_burstsSent) { first = s_now - t0; } }
		CHECK(s_forceIdleCalls == 0 && s_burstsSent == 1, "Е8: ретранслятор активний -- без HRC6000ForceDMRIdleForTx, burst пішов (%d)", s_burstsSent);
		runFor(50);
		CHECK(dmrDataTxLastResult(&w) == DMR_DATA_TXR_OK && w == DMR_DATA_WAKE_NONE, "Е8: результат OK, «без пробудження» (Downlink Activate не слали)");
		CHECK(first > 0 && first <= 15U + 70U, "Е8: перший burst через %u мс після постановки (<= 85 мс)", first);
	}

	/* Е9: «активний», але зі стану RX_1 старт не відбувся -- запасний шлях через 300 мс */
	{
		reset();
		s_repActive = 1;
		s_activeNoStart = 1;
		s_wakeAfterMs = 900;
		dt = txRun(4, 6000);
		CHECK(s_forceIdleCalls >= 1 && s_burstsSent == 4, "Е9: через 300 мс -- IDLE і пробудження, усі 4 burst-и пішли (%d)", s_burstsSent);
		CHECK(dmrDataTxLastResult(&w) == DMR_DATA_TXR_OK && w >= 1195U && w <= 1215U, "Е9: результат OK, пробудження %u мс від ключування (300 + 900)", w);
	}

#if defined(DMR_POS)
	/* Е10: таймслот на одну передачу */
	{
		reset();
		s_rmo = 0;
		s_ts = 0;
		dmrDataTxSetTs(1);
		txRun(3, 6000);
		CHECK(s_tsDuringTx == 1, "Е10: під час передачі -- TS2 каналу (було TS1 приймача)");
		CHECK(s_ts == 0, "Е10: після передачі -- TS приймача як був (TS1)");
		s_tsSets = 0; s_burstsSent = 0; s_tsDuringTx = -1;
		txRun(3, 6000);
		CHECK(s_tsSets == 0 && s_tsDuringTx == 0, "Е10: одноразово -- наступна передача TS не чіпає");
		dmrDataTxSetTs(0);
		s_tsSets = 0;
		txRun(3, 6000);
		CHECK(s_tsSets == 0, "Е10: TS уже той самий -- trxSetDMRTimeSlot не кличеться");
		s_rmo = 1;
	}
#endif

	printf("%s (%d FAIL)\n", fails ? "ПРОВАЛ" : "OK", fails);
	return fails ? 1 : 0;
}
