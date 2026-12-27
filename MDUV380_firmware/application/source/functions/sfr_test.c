/*
 * sfr_test.c -- SFR-TEST (етапи 1-3), розклад проб і лічильники. Порожній translation unit без -DSFR_TEST.
 * Опис, межі й порядок полів -- у sfr_test.h.
 */
#include "functions/sfr_test.h"

#if defined(SFR_ENABLED)

#include <string.h>
#include "main.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "hardware/radioHardwareInterface.h"
#include "functions/settings.h"
#include "functions/codeplug.h"
#include "functions/dual_channel.h"
#include "user_interface/uiGlobals.h"
#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
#include "functions/dmr_rctl_cfg.h"
#endif
#if defined(YSF_ENABLED)
#include "functions/ysf.h"
#endif

#if defined(SFR_BENCH)
volatile sfrTestCounters_t sfrTestCounters;
#endif
volatile sfrTestConfig_t   sfrTestConfig;
volatile bool              sfrTestBurstPending;
volatile bool              sfrTestBurstActive;
volatile bool              sfrTestRiseExpected;

static uint32_t s_lastBurstMs;
static int      s_lastSeq = -1;
static bool     s_inCall;

// Розклад проб
static uint32_t s_freeIdx;            // лічильник вільних слотів (для «кожен N-й»)
static bool     s_cycleAct;           // проба в циклі, що закінчиться наступним прийомним слотом
static uint8_t  s_rxGroup;            // група поточного прийомного слота
static uint32_t s_rxSlotStartCyc;     // DWT на початку поточного прийомного слота
static bool     s_rxSlotValid;        // s_rxSlotStartCyc задано і пакет цього слота ще не оброблено
static uint32_t s_tentSlots[2];       // прийомні слоти, ще не підтверджені пакетом того самого виклику
static uint32_t s_txCallIdx;          // SFRTX: викликів рації Б від моменту налаштування
static uint8_t  s_callGroup;          // RXPARITY: група поточного виклику (0 -- 1-й, 3-й ..., 1 -- 2-й, 4-й ...)
static volatile bool s_userMode;      // SFR-UI: повтор увімкнено з меню (не тестом по USB) -- без строку дії й без межі 250 мВт
static volatile bool s_userSuspended; // SFR-UI: власна передача (PTT, маяк, ...) -- повтор і всі гачки тесту відступили, як без SFR
static volatile bool s_userGateOk;
static bool          s_userDacReady;  // SFR-UI: ЦАП потужності пораховано для поточної частоти/потужності (sfrUserTick)    // SFR-UI: sfrUserRepeatAllowed(), пораховано в головному циклі (sfrUserTick) -- переривання лише читає

void sfrTestReset(void)
{
#if defined(SFR_BENCH)
	memset((void *)&sfrTestCounters, 0, sizeof(sfrTestCounters));
	SFR_CNT(sfrTestCounters.g[0].rxDelayUsMin = 0xFFFFFFFFU);
	SFR_CNT(sfrTestCounters.g[1].rxDelayUsMin = 0xFFFFFFFFU);
	SFR_CNT(sfrTestCounters.riseUsMin = 0xFFFFFFFFU);
#endif
	s_lastSeq = -1;
	s_inCall = false;
	s_lastBurstMs = 0;
	s_freeIdx = 0;
	s_cycleAct = false;
	s_rxGroup = 0;
	s_rxSlotValid = false;
	s_tentSlots[0] = s_tentSlots[1] = 0;
	s_callGroup = 0;
	s_txCallIdx = 0;
}

uint32_t sfrTestCycToUs(uint32_t cycles)
{
	return cycles / (SystemCoreClock / 1000000U);
}

bool sfrTestProbeRadiates(uint8_t probe)
{
	return (probe == SFR_PROBE_TX) || (probe == SFR_PROBE_CARRIER) || (probe == SFR_PROBE_FASTTX) || (probe == SFR_PROBE_REPEAT);
}

bool sfrTestProbeUsesC6kTx(uint8_t probe)
{
	return (probe == SFR_PROBE_TX) || (probe == SFR_PROBE_C6K) || (probe == SFR_PROBE_FASTTX) || (probe == SFR_PROBE_REPEAT);
}

bool sfrTestRepeatOn(void)
{
	if ((SFR_CFG_PROBE != SFR_PROBE_REPEAT) || (sfrTestActiveNow() == false))
	{
		return false;
	}
	return (s_userMode == false) || s_userGateOk;
}

// ---- SFR-UI: робочий режим, вмикається плиткою «SFR ретранслятор» ------------------------------------------------
// Налаштування -- те, що довели прогони 21-22.12: повтор на тій самій частоті (швидке перемикання AT1846S), звук
// копіюється й пишеться перед передачею (COPY, П1д), справжнє LC, CC каналу, кожен вільний слот.
SFR_TEST_FAR void sfrUserSet(bool on)
{
	if (on)
	{
		sfrTestReset();
		sfrTestConfigure(true, SFR_PROBE_REPEAT, SFR_TEST_MAX_MINUTES, 1, SFR_OPT_COPY, 0);
		s_userMode = true;                         // після sfrTestConfigure (вона скидає)
	}
	else if (s_userMode)
	{
		sfrTestConfigure(false, SFR_PROBE_NONE, 0, 1, 0, 0);
	}
	s_userSuspended = false;
	s_userDacReady = false;
}

SFR_TEST_FAR bool sfrUserIsOn(void)
{
	return s_userMode;
}

// Напис «SFR» у шапці: увімкнено й саме тут повтор дозволено (на дуплексному каналі, FM, з «Заборона TX» тощо -- «DMR»)
SFR_TEST_FAR bool sfrUserShowLabel(void)
{
	return s_userMode && (s_userSuspended || s_userGateOk);
}

SFR_TEST_FAR bool sfrUserMode(void)
{
	return s_userMode;
}

// Чи можна зараз повторювати (головний цикл, див. sfrUserTick). Повтор -- це передача, тож ті самі
// заборони, що й для PTT: канал «лише прийом», «Заборона TX», межі діапазону, блокування RCTL. Плюс: лише цифровий
// симплексний канал (DMO, RX = TX), не в Hotspot і не під час сканування.
SFR_TEST_FAR bool sfrUserRepeatAllowed(void)
{
	if ((trxGetMode() != RADIO_MODE_DIGITAL) || (settingsUsbMode == USB_MODE_HOTSPOT) || uiDataGlobal.Scan.active || uiDataGlobal.Scan.toneActive)
	{
		return false;
	}
#if defined(DUAL_CHANNEL_ENABLED)
	if (dcIsEnabled())
	{
		return false;   // «Подвійний прийом» перемикає канали -- повтор ключував би то один, то інший (як у Parrot і «Тон-відгуку»)
	}
#endif
#if defined(YSF_ENABLED)
	if (ysfIsCurrent())
	{
		return false;   // канал YSF теж цифровий, але SFR повторює DMR; без цього в шапці YSF стояв би напис «SFR»
	}
#endif
	if ((currentChannelData == NULL) || (currentChannelData->rxFreq != currentChannelData->txFreq))
	{
		return false;
	}
	if ((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY) != 0) || settingsIsOptionBitSet(BIT_TX_INHIBIT))
	{
		return false;
	}
	if ((nonVolatileSettings.txFreqLimited != BAND_LIMITS_NONE) && (trxCheckFrequencyInAmateurBand(currentChannelData->txFreq) == false))
	{
		return false;
	}
#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
	if (dmrRctlIsInhibited())
	{
		return false;
	}
#endif
	return true;
}

// Головний цикл (applicationMain.c): перерахувати дозвіл повтору. Не з переривання: dmrRctlIsInhibited() першого разу читає флеш.
SFR_TEST_FAR void sfrUserTick(void)
{
	static bool booted = false;

	if (booted == false)
	{
		// Перший прохід головного циклу (налаштування вже прочитано, переривання налаштовано): відновити збережений стан SFR
		booted = true;
#if defined(STM32F405xx)
		if (settingsIsOptionBitSet(BIT_SFR_ENABLED))
		{
			sfrUserSet(true);
		}
#endif
	}

	if (s_userMode && (s_userSuspended == false) && (trxTransmissionEnabled == false) && (trxIsTransmitting == false) &&
			((s_userDacReady == false) || (currentRadioDevice->lastSetTxFrequency != currentRadioDevice->currentTxFrequency) ||
			 (currentRadioDevice->lastSetTxPowerLevel != currentRadioDevice->txPowerLevel)))
	{
		// Розбір 22.12: повтор працював лише після першого PTT -- ЦАП потужності (txDACDrivePower) і діапазон PA рахує лише trxSetTX().
		// До першої передачі після вмикання (і після зміни каналу чи потужності) пакети повтору йшли з нульовим або старим ЦАП.
		// Тепер рахуємо самі -- так само, як trxSetTX(), без передачі.
		trxConfigurePA_DAC_ForFrequencyBand();
		s_userDacReady = true;
	}

	if (s_userSuspended && (trxTransmissionEnabled == false) && (trxIsTransmitting == false) && (trxIsTransmittingDMR == false))
	{
		// Власна передача скінчилась -- повтор знову чергує
		s_userSuspended = false;
		if (s_userMode)
		{
			EXTI->RTSR |= RF_TX_INTER_Pin;
			sfrTestConfig.enabled = true;
		}
	}
	s_userGateOk = s_userMode && (s_userSuspended == false) && sfrUserRepeatAllowed();
}

// trxSetTX() (до trxTransmissionEnabled = true): своя передача має йти точно так, як без SFR. Тест по USB не чіпаємо.
// Вимикаємо режим, задній фронт RF_TX (EXTI на обидва фронти лише для пакетів повтору) і прапорці замовленого пакета;
// пакет повтору, що вже йде, закінчить таймслот-переривання (sfrTestBurstActive лишається).
SFR_TEST_FAR void sfrStopForTx(void)
{
	if ((s_userMode == false) || s_userSuspended)
	{
		return;
	}
	__disable_irq();
	s_userSuspended = true;
	s_userGateOk = false;
	sfrTestConfig.enabled = false;
	EXTI->RTSR &= ~((uint32_t)RF_TX_INTER_Pin);
	sfrTestRiseExpected = false;
	sfrTestBurstPending = false;
	__enable_irq();
}

// Межа 250 мВт -- лише для стендових тестів по USB; у робочому режимі потужність каналу
SFR_TEST_FAR bool sfrRptPowerTooHigh(void)
{
	return (s_userMode == false) && (trxGetPowerLevel() > SFR_TEST_MAX_POWER_LEVEL);
}

uint8_t sfrTestRestoreModeFor(uint8_t probe)
{
	if ((probe == SFR_PROBE_FASTDRY) || (probe == SFR_PROBE_FASTTX) || (probe == SFR_PROBE_REPEAT))
	{
		return SFR_TEST_RESTORE_FAST;
	}
	return (SFR_CFG_OPTS & SFR_OPT_LEAN) ? SFR_TEST_RESTORE_LEAN : SFR_TEST_RESTORE_FULL;
}

// txccReq: 0 -- повтор із CC каналу, 1..16 -- CC 0..15 (П1г)
void sfrTestConfigure(bool enable, uint8_t probe, uint8_t minutes, uint8_t everyN, uint8_t opts, uint8_t txccReq)
{
	if (minutes == 0)
	{
		minutes = SFR_TEST_DEFAULT_MINUTES;
	}
	if (minutes > SFR_TEST_MAX_MINUTES)
	{
		minutes = SFR_TEST_MAX_MINUTES;
	}
	if (everyN == 0)
	{
		everyN = 1;
	}
	if (everyN > SFR_TEST_MAX_EVERY_N)
	{
		everyN = SFR_TEST_MAX_EVERY_N;
	}
	if (probe >= SFR_PROBE_COUNT)
	{
		probe = SFR_PROBE_NONE;
	}

	// Цикловий лічильник для замірів часу (той самий, що вже вмикає i2s.c)
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

	sfrTestConfig.enabled = false;   // спершу вимкнути, щоб переривання не бачили напівзмінену конфігурацію
	s_userMode = false;              // SFR-UI: будь-яке налаштування тестом по USB скасовує режим з меню
	sfrTestConfig.probe = probe;
	sfrTestConfig.opts = opts & SFR_OPT_MASK;
	sfrTestConfig.everyN = everyN;
	sfrTestConfig.txcc = ((txccReq >= 1) && (txccReq <= 16)) ? (uint8_t)(txccReq - 1) : SFR_TXCC_OFF;
	sfrTestConfig.expiresAtMs = ticksGetMillis() + ((uint32_t)minutes * 60U * 1000U);
	s_freeIdx = 0;
	s_cycleAct = false;
	s_txCallIdx = 0;

	// Задній фронт RF_TX (лінія EXTI2) ловимо лише для проб, де HR-C6000 справді передає
	if (enable && sfrTestProbeUsesC6kTx(probe))
	{
		EXTI->RTSR |= RF_TX_INTER_Pin;
	}
	else
	{
		EXTI->RTSR &= ~((uint32_t)RF_TX_INTER_Pin);
		sfrTestRiseExpected = false;
	}

	sfrTestConfig.enabled = enable;
}

bool sfrTestActiveNow(void)
{
	if (sfrTestConfig.enabled == false)
	{
		return false;
	}

	if ((s_userMode == false) && ((int32_t)(ticksGetMillis() - sfrTestConfig.expiresAtMs) >= 0))
	{
		sfrTestConfig.enabled = false;   // час вийшов -- вимикаємося самі
		EXTI->RTSR &= ~((uint32_t)RF_TX_INTER_Pin);
		return false;
	}

	return true;
}

void sfrTestRxSlotStart(uint32_t slotStartCyc)
{
	if ((SFR_CFG_PROBE == SFR_PROBE_RXPARITY) || (SFR_CFG_PROBE == SFR_PROBE_SFRTX) ||
			(SFR_CFG_PROBE == SFR_PROBE_REPEAT))
	{
		// Етап 3 і REPEAT: розклад проб тут не потрібен (REPEAT вирішує сам у HR-C6000.c)
		// Етап 3: у вільному слоті нічого не робимо; група -- за парністю виклику
		s_rxGroup = (SFR_CFG_PROBE == SFR_PROBE_RXPARITY) ? s_callGroup : 0;
		s_rxSlotStartCyc = slotStartCyc;
		s_rxSlotValid = true;
		s_tentSlots[s_rxGroup]++;
		s_cycleAct = false;
		return;
	}

	s_rxGroup = s_cycleAct ? 1 : 0;
	s_rxSlotStartCyc = slotStartCyc;
	s_rxSlotValid = true;
	s_tentSlots[s_rxGroup]++;

	// Рішення для наступного вільного слота
	bool act = false;
	if ((SFR_CFG_PROBE != SFR_PROBE_NONE) && sfrTestActiveNow())
	{
		act = ((s_freeIdx % sfrTestConfig.everyN) == 0);
		s_freeIdx++;
	}
	s_cycleAct = act;
}

int sfrTestTxCallStart(void)
{
	if ((SFR_CFG_PROBE != SFR_PROBE_SFRTX) || (sfrTestActiveNow() == false))
	{
		return -1;
	}

	int grp = (SFR_CFG_OPTS & SFR_OPT_ALT) ? (int)(s_txCallIdx & 1U) : 1;
	s_txCallIdx++;
	SFR_CNT(sfrTestCounters.txCalls[grp]++);
	return grp;
}

bool sfrTestCycleAct(void)
{
	return s_cycleAct;
}

// Пробу в наступному вільному слоті не зроблено (потужність, попередня ще йде): слот рахуємо як «чистий»
void sfrTestCancelNextAct(void)
{
	s_cycleAct = false;
}

#if defined(SFR_BENCH)   // CLEAN-7: заміри й відповідь USB 0xB8 -- лише стенд
void sfrTestOnVoiceBurst(const uint8_t *ambe27, int sequenceNumber, uint32_t nowMs)
{
	volatile sfrTestCounters_t *c = &sfrTestCounters;
	uint32_t nowCyc = DWT->CYCCNT;
	bool newCall = false;

	if ((s_inCall == false) || ((nowMs - s_lastBurstMs) > SFR_TEST_CALL_GAP_MS))
	{
		c->calls++;
		s_inCall = true;
		s_lastSeq = -1;
		newCall = true;
		if (sfrTestConfig.probe == SFR_PROBE_RXPARITY)
		{
			s_callGroup = (uint8_t)((c->calls - 1U) & 1U);
			s_rxGroup = s_callGroup;   // слот, у якому прийшов перший пакет, належить уже новому виклику
		}
	}
	else
	{
		uint32_t dt = nowMs - s_lastBurstMs;

		if (dt >= 90)
		{
			c->missedByTime += ((dt + 30) / 60) - 1;
		}

		if (s_lastSeq >= 1)
		{
			// Номери 1..6 (A..F) по колу
			int gap = (sequenceNumber - s_lastSeq - 1 + 6) % 6;
			c->missedBySeq += gap;
		}

		c->callMs += dt;   // тривалість виклику накопичується по кроках між сусідніми пакетами
	}

	s_lastBurstMs = nowMs;
	s_lastSeq = sequenceNumber;

	// Прийомні слоти: підтверджуємо ті, що були в цьому виклику до цього пакета (включно з його власним).
	// Слоти після останнього пакета виклику (хвіст) так і лишаються непідтвердженими.
	if (newCall)
	{
		s_tentSlots[0] = s_tentSlots[1] = 0;
		if (s_rxSlotValid)
		{
			s_tentSlots[s_rxGroup] = 1;
		}
	}
	c->g[0].rxSlots += s_tentSlots[0];
	c->g[1].rxSlots += s_tentSlots[1];
	s_tentSlots[0] = s_tentSlots[1] = 0;

	volatile sfrTestGroup_t *g = &c->g[s_rxGroup];
	g->bursts++;

	if (s_rxSlotValid)
	{
		uint32_t us = sfrTestCycToUs(nowCyc - s_rxSlotStartCyc);

		if (us < 100000U)
		{
			g->rxDelayUsSum += us;
			g->rxDelayCount++;
			if (us < g->rxDelayUsMin)
			{
				g->rxDelayUsMin = us;
			}
			if (us > g->rxDelayUsMax)
			{
				g->rxDelayUsMax = us;
			}
		}
		s_rxSlotValid = false;
	}

	for (int f = 0; f < 3; f++)
	{
		uint8_t e0 = 0, e1 = 0;

		codecAmbeFrameErrors(ambe27 + (f * 9), &e0, &e1);
		g->frames++;
		g->errC0 += e0;
		g->errC1 += e1;

		switch (f)
		{
			case 0:  g->errF0 += (e0 + e1); break;
			case 1:  g->errF1 += (e0 + e1); break;
			default: g->errF2 += (e0 + e1); break;
		}

		if ((e0 + e1) == 0)
		{
			g->zero++;
		}
		if (((e0 + e1) >= 4) || (e0 == 3))
		{
			g->bad++;
		}
	}
}

void sfrTestNoteRestore(uint32_t us)
{
	sfrTestCounters.restoreCount++;
	sfrTestCounters.restoreUsSum += us;
	if (us > sfrTestCounters.restoreUsMax)
	{
		sfrTestCounters.restoreUsMax = us;
	}
}

void sfrTestNoteTxIsr(uint32_t delayUs, uint32_t activateUs)
{
	volatile sfrTestCounters_t *c = &sfrTestCounters;

	c->txIsrCount++;
	c->txIsrDelayUsSum += delayUs;
	if (delayUs > c->txIsrDelayUsMax)
	{
		c->txIsrDelayUsMax = delayUs;
	}
	c->activateUsSum += activateUs;
	if (activateUs > c->activateUsMax)
	{
		c->activateUsMax = activateUs;
	}
}

void sfrTestNoteRise(uint32_t widthUs)
{
	volatile sfrTestCounters_t *c = &sfrTestCounters;

	c->riseCount++;
	c->riseUsSum += widthUs;
	if (widthUs < c->riseUsMin)
	{
		c->riseUsMin = widthUs;
	}
	if (widthUs > c->riseUsMax)
	{
		c->riseUsMax = widthUs;
	}

	if (widthUs < 1000U)
	{
		c->riseShort++;
	}
	else if (widthUs < 20000U)
	{
		c->riseMid++;
	}
	else if (widthUs < 29000U)
	{
		c->riseLong++;
	}
	else
	{
		c->riseOver++;
	}
}

void sfrTestNoteRiseToTs(uint32_t us)
{
	sfrTestCounters.riseToTsCount++;
	sfrTestCounters.riseToTsUsSum += us;
}

void sfrTestNoteSwap(bool toTx, uint32_t us)
{
	volatile sfrTestCounters_t *c = &sfrTestCounters;

	if (toTx)
	{
		c->swapTxCount++;
		c->swapTxUsSum += us;
		if (us > c->swapTxUsMax)
		{
			c->swapTxUsMax = us;
		}
	}
	else
	{
		c->swapRxCount++;
		c->swapRxUsSum += us;
		if (us > c->swapRxUsMax)
		{
			c->swapRxUsMax = us;
		}
	}
}

// Відповідь: ver, enabled, probe, opts, everyN, 0, хвилин до вимкнення u16 LE, кількість полів u16 LE, поля uint32 LE
int sfrTestDump(uint8_t *out, int maxLen)
{
	const int hdr = 10;
	const int nFields = (int)(sizeof(sfrTestCounters_t) / sizeof(uint32_t));
	int need = hdr + (nFields * 4);
	uint32_t minutesLeft = 0;
	bool on = sfrTestActiveNow();

	if (maxLen < need)
	{
		return 0;
	}

	if (on)
	{
		minutesLeft = ((sfrTestConfig.expiresAtMs - ticksGetMillis()) + 59999U) / 60000U;
	}

	out[0] = SFR_TEST_FORMAT_VERSION;
	out[1] = on ? 1 : 0;
	out[2] = sfrTestConfig.probe;
	out[3] = sfrTestConfig.opts;
	out[4] = sfrTestConfig.everyN;
	out[5] = (sfrTestConfig.txcc == SFR_TXCC_OFF) ? 0 : (uint8_t)(sfrTestConfig.txcc + 1);
	out[6] = (uint8_t)(minutesLeft & 0xFF);
	out[7] = (uint8_t)((minutesLeft >> 8) & 0xFF);
	out[8] = (uint8_t)(nFields & 0xFF);
	out[9] = (uint8_t)((nFields >> 8) & 0xFF);

	const volatile uint32_t *p = (const volatile uint32_t *)&sfrTestCounters;
	for (int i = 0; i < nFields; i++)
	{
		uint32_t v = p[i];
		out[hdr + (i * 4) + 0] = (uint8_t)(v);
		out[hdr + (i * 4) + 1] = (uint8_t)(v >> 8);
		out[hdr + (i * 4) + 2] = (uint8_t)(v >> 16);
		out[hdr + (i * 4) + 3] = (uint8_t)(v >> 24);
	}

	return need;
}

#endif // SFR_BENCH

#endif // SFR_ENABLED
