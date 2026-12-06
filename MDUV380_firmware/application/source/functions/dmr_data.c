/*
 * dmr_data.c — DMR data-path harness (Phase 2). See dmr_data.h.
 * Behind -DENABLE_DMR_DATA; empty translation unit in stock builds.
 */
#include "functions/dmr_data.h"

#if defined(ENABLE_DMR_DATA)

#if !defined(DMR_DATA_HOST_TEST)            // R127-FIX2: хостовий тест (tests/test_dmr_data_wake.c) -- без HAL і перезавантаження в DFU
#include "main.h"                       // HAL + CMSIS device (SysTick, __set_MSP, SYSCFG)
#endif
#include "functions/ticks.h"           // addTimerCallback
#include "functions/trx.h"             // trxEnableTransmission, trxTransmissionEnabled
#include "hardware/HR-C6000.h"         // HRC6000ClearIsWakingState
#include "user_interface/menuSystem.h" // MENU_ANY
#include "functions/dmr_rctl_tx.h"  // dmrRctlNoteOwnTxEnd (діагностика повороту TX->RX)
#include "functions/dmr_data_txr.h"   // R127-FIX2: результат передачі (пробудження, усі burst-и)
#include "functions/rxPowerSaving.h"  // R127-FIX2: вивести приймач з еко-режиму ПЕРЕД ключуванням (як голосовий PTT)
#include "functions/dmr_pos_cfg.h"    // R127-FIX3: DMR_POS -- таймслот передачі маяка (dmrDataTxSetTs)
#include <string.h>

#define SYS_BOOTLOADER_ADDR  0x1FFF0000U  // STM32F405 system memory (ROM DFU bootloader)

#if !defined(DMR_DATA_HOST_TEST)
/*
 * One-way jump into the STM32 ROM system bootloader. Runs from the main-task
 * timer-callback context (handleTimerCallbacks), NOT an ISR. De-init is done with
 * interrupts still enabled (HAL_*_DeInit use HAL_GetTick timeouts), then interrupts
 * are disabled, SysTick stopped, system memory mapped to 0, MSP reloaded, and we
 * branch to the bootloader's reset vector. The radio re-enumerates as USB DFU.
 */
static void dmrDataRebootToBootloader(void)
{
	HAL_RCC_DeInit();
	HAL_DeInit();

	__disable_irq();
	SysTick->CTRL = 0U;
	SysTick->LOAD = 0U;
	SysTick->VAL  = 0U;

	__HAL_RCC_SYSCFG_CLK_ENABLE();
	__HAL_SYSCFG_REMAPMEMORY_SYSTEMFLASH();

	__set_MSP(*(volatile uint32_t *)SYS_BOOTLOADER_ADDR);
	((void (*)(void))(*(volatile uint32_t *)(SYS_BOOTLOADER_ADDR + 4U)))();

	while (1) { } // unreachable
}

void dmrDataTriggerReboot(void)
{
	// Defer ~500 ms so the USB reply to the triggering CPS command is sent first.
	addTimerCallback(dmrDataRebootToBootloader, 500, MENU_ANY, false);
}
#endif /* !DMR_DATA_HOST_TEST */

/* ---- host-parameterised DMR data-frame TX (bring-up harness) ---------------- */
/* s_bursts -- у CCM, а не в .bss. Розширення з 12 до 18 байт payload'у (rate-3/4)
 * зробило б масив 40×19 = 760 байт у main RAM (вільно лише ~212 Б). CCM не обнулюється
 * стартапом, але s_bursts завжди пишеться повністю до будь-якого читання:
 * dmrDataTxLoadDelayed() заповнює [0..n-1] через memcpy, а s_dataTxActive (у .bss,
 * отже надійно нульовий) не дає ISR прочитати масив раніше.
 * Стан-машина (s_dataTxActive, s_burstCount, s_burstIndex) -- у .bss як і раніше. */
static uint8_t          s_bursts[DMR_DATA_MAX_BURSTS][1 + DMR_DATA_BURST_LEN]
                                 __attribute__((section(".ccmram")));   /* CCM-OK(заповнюється dmrDataTxLoad*() раніше, ніж s_dataTxActive=1 пускає ISR читати) */
static volatile uint8_t s_burstCount;   /* read in the HR-C6000 ISR (dmrDataTxNextBurst), so */
static volatile uint8_t s_burstIndex;   /* volatile: dmrDataTxEnd's resets must not reorder  */
static volatile uint8_t s_dataTxActive; /* past the active=0 store the ISR gates on           */
static uint16_t         s_txFinishPolls;
static volatile uint8_t s_fastEnd;      /* 1 = обірвати передачу відразу після останнього бургста */

/* R127-FIX2: результат передачі -- 9 Б скалярами (.bss). */
static uint32_t         s_txKeyMs;      /* мить ключування (dmrDataKeyTx) */
static uint16_t         s_txWakeMs;     /* від ключування до AWAKEN, або DMR_DATA_WAKE_* */
static volatile uint8_t s_txDrained;    /* ISR забрав з черги ВСІ burst-и (dmrDataTxNextBurst повернула 0 на непорожній черзі) */
static uint8_t          s_txProgIdx;    /* s_burstIndex на минулому опитуванні -- таймаут лише без поступу */
static uint8_t          s_txResult;     /* DMR_DATA_TXR_* останньої завершеної передачі; біт 7 -- у поточній передачі бачили пробудження */
static uint8_t          s_txSeq;        /* лічильник завершених передач */
/* R127-FIX3: 1 -- цю передачу почали БЕЗ HRC6000ForceDMRIdleForTx() (ретранслятор активний, HRC6000RepeaterActiveForTx): стан-машина HR-C6000
 * переходить у TX зі стану RX_1, як голосовий PTT у hang time. Якщо за DMR_DATA_NOFORCE_MAX_MS жоден burst не пішов -- запасний шлях: примусово
 * IDLE і звичайне пробудження. */
static uint8_t          s_txNoForce;
#define DMR_DATA_NOFORCE_MAX_MS  300U
#if defined(DMR_POS)
/* R127-FIX3: таймслот для наступної передачі (маяк, квитанція на пакет BM) і той, що треба повернути після неї; -1 -- нема. 2 Б. */
static int8_t           s_txTsSet = -1;
static int8_t           s_txTsRestore = -1;

void dmrDataTxSetTs(int ts)
{
	s_txTsSet = (int8_t)((ts != 0) ? 1 : 0);
}
#endif
#define TXR_SAW_WAKE    0x80U

/* cleanup1 (2026-10-05): лічильники й мітки часу нижче потрібні лише діагностиці SMS
 * (екран «Діагностика» стор. 1-2, розклад затримки квитанції) -- тільки з ENABLE_SMS_DIAG. */
#if defined(ENABLE_SMS_DIAG)
#define DATA_DG(x) do { x; } while (0)
/* Діагностика (екран «Діагностика» меню Повідомлення, 2026-09-30): де саме губиться data-TX.
 * У CCM (main RAM на межі), секція .aes_ccmram -- вона стоїть ПІСЛЯ всього .ccmram, тож
 * нічого з наявного в CCM не зсуває. Скидає dmrDataTxDiagReset(), її кличе dmrSmsInit()
 * (через runtimeReset) при старті. */
#define DMR_DATA_DIAG_CCM __attribute__((section(".aes_ccmram")))
/* CCM-INIT-FILE(dmrDataTxDiagReset) */
static volatile uint16_t s_dgRejected   DMR_DATA_DIAG_CCM;  /* чергу відкинуто: передача вже активна */
static volatile uint16_t s_dgStarted    DMR_DATA_DIAG_CCM;  /* перший burst реально пішов у чип */
static volatile uint16_t s_dgTimeout    DMR_DATA_DIAG_CCM;  /* dmrDataTxFinishPoll вийшов по таймауту */
static volatile uint16_t s_dgNoStart    DMR_DATA_DIAG_CCM;  /* ... і жоден burst так і не пішов */
static volatile uint8_t  s_dgBurstSeen  DMR_DATA_DIAG_CCM;  /* у поточній передачі burst уже брали */
/* Час (мс) першого burst-а ОСТАННЬОЇ передачі, що реально почалась (fix3): щоб SMS-модуль
 * бачив фактичну затримку квитанції, а не лише момент постановки в чергу. */
static volatile uint32_t s_dgFirstBurstMs DMR_DATA_DIAG_CCM;
/* ui1/fix4: проміжні мітки часу останньої передачі -- щоб розкласти затримку квитанції на
 * етапи: dmrDataKeyTx() (ключування) і момент, коли HR-C6000 почав стартову послідовність
 * (slotState = TX_START_1, dmrDataTxNoteSlotStart() з HR-C6000.c). */
static volatile uint32_t s_dgKeyTxMs     DMR_DATA_DIAG_CCM;
static volatile uint32_t s_dgSlotStartMs DMR_DATA_DIAG_CCM;

uint32_t dmrDataTxLastStartMs(void)
{
	return s_dgFirstBurstMs;
}

uint32_t dmrDataTxLastKeyMs(void)
{
	return s_dgKeyTxMs;
}

uint32_t dmrDataTxLastSlotStartMs(void)
{
	return s_dgSlotStartMs;
}

void dmrDataTxNoteSlotStart(void)
{
	s_dgSlotStartMs = ticksGetMillis();
}

void dmrDataTxDiag(uint16_t out[4])
{
	out[0] = s_dgRejected; out[1] = s_dgStarted; out[2] = s_dgTimeout; out[3] = s_dgNoStart;
}

void dmrDataTxDiagReset(void)
{
	s_dgRejected = s_dgStarted = s_dgTimeout = s_dgNoStart = 0;
	s_dgBurstSeen = 0;
	s_dgFirstBurstMs = 0;
	s_dgKeyTxMs = 0;
	s_dgSlotStartMs = 0;
}
#else
#define DATA_DG(x) do { } while (0)
#endif /* ENABLE_SMS_DIAG */

/*
 * Форк: період опитування 25 -> 5 мс. Причина -- квитанція RCTL: після нашої команди
 * стокова відповідає вже через ~30 мс (виміряно SDR-захватом, RCTL_COMPAT.md §5a), а
 * поки ми опитували раз на 25 мс, рація не встигала повернутись у прийом і квитанцію
 * не чула взагалі (на екрані був хрест, хоча в ефірі відповідь була).
 * Опитування дешеве (один таймерний колбек), тож 5 мс нічого не коштує.
 */
#define DMR_DATA_TX_FINISH_POLL_MS   5
/* Запобіжна стеля ~3 с. Виражена через період, щоб не зламатись при його зміні
 * (з фіксованим числом опитувань зменшення періоду тихо вкоротило б таймаут). */
#define DMR_DATA_TX_FINISH_TIMEOUT   (3000 / DMR_DATA_TX_FINISH_POLL_MS)

/*
 * Un-key the data call cleanly, mirroring a PTT release. The command path keys via
 * trxEnableTransmission() but, unlike the voice path, has no PTT-release handler to call
 * trxDisableTransmission() -- so without this the PA is left keyed (red LED stuck on) and
 * the half-keyed state hangs the radio after a few triggers. Runs in the main-loop timer
 * context, re-arming itself until the queue has drained (s_dataTxActive) AND the HR-C6000
 * TX-END sequence has returned to RX (trxIsTransmitting), bounded by a timeout so a TX that
 * never started (slot stayed busy) still cleans up instead of latching s_dataTxActive.
 */
static void dmrDataTxFinishPoll(void)
{
	/* R127-FIX2: стан пробудження ретранслятора (RMO). Дані йдуть тією самою послідовністю пробудження, що й голос (HR-C6000.c hrc6000Tick
	 * -> REPEATER_WAKE_1..3 -> AWAKEN), але WAKING_MODE_FAILED для даних раніше ніхто не перевіряв (R57 §1): рація лишалась у передачі до
	 * таймауту 3 с, а результат губився мовчки. Тепер: AWAKEN -- запам'ятати час; FAILED -- завершити одразу, результат «не прокинувся». */
	int waking = HRC6000GetIsWakingState();
	bool failed = false;

	if (waking == WAKING_MODE_WAITING)
	{
		s_txResult |= TXR_SAW_WAKE;
	}
	else if ((waking == WAKING_MODE_AWAKEN) && (s_txWakeMs == DMR_DATA_WAKE_NONE) && (s_txResult & TXR_SAW_WAKE))
	{
		uint32_t dt = ticksGetMillis() - s_txKeyMs;
		s_txWakeMs = (uint16_t)((dt >= DMR_DATA_WAKE_UNKNOWN) ? (DMR_DATA_WAKE_UNKNOWN - 1U) : ((dt == 0U) ? 1U : dt));
	}
	else if ((waking == WAKING_MODE_FAILED) && s_dataTxActive)
	{
		failed = true;
	}
	/* R127-FIX2: таймаут -- 3 с БЕЗ ПОСТУПУ (новий burst пішов -- відлік заново). Раніше 3 с від ключування: на сплячому ретрансляторі
	 * пробудження саме займає до ~1,8 с (claude/wake-measurements.md), і довга черга (SMS 144 симв. ~ 27 burst-ів ~ 1,6 с) обрізалась. */
	if (s_burstIndex != s_txProgIdx)
	{
		s_txProgIdx = s_burstIndex;
		s_txFinishPolls = 0;
	}
	/* R127-FIX3: старт без пробудження не відбувся (синхронізацію з ретранслятором втрачено, слот не підійшов) -- звичайний шлях: IDLE і пробудження. */
	if (s_txNoForce && (s_burstIndex == 0U) && s_dataTxActive && ((uint32_t)(ticksGetMillis() - s_txKeyMs) >= DMR_DATA_NOFORCE_MAX_MS))
	{
		s_txNoForce = 0;
		HRC6000ForceDMRIdleForTx();
	}
	if (!failed && (s_dataTxActive || trxIsTransmitting) && (++s_txFinishPolls < DMR_DATA_TX_FINISH_TIMEOUT))
	{
		addTimerCallback(dmrDataTxFinishPoll, DMR_DATA_TX_FINISH_POLL_MS, MENU_ANY, false);
		return;
	}
	if (s_txFinishPolls >= DMR_DATA_TX_FINISH_TIMEOUT)
	{
		DATA_DG(s_dgTimeout++);
		DATA_DG(if (!s_dgBurstSeen) { s_dgNoStart++; });   /* ключували, а слот так і не віддав жодного burst-а */
	}
	{
		uint8_t res = s_txDrained ? DMR_DATA_TXR_OK : (failed ? DMR_DATA_TXR_WAKE_FAILED : DMR_DATA_TXR_TIMEOUT);

		if (failed)
		{
			s_txWakeMs = DMR_DATA_WAKE_FAILED;
		}
		else if ((s_txResult & TXR_SAW_WAKE) && (s_txWakeMs == DMR_DATA_WAKE_NONE))
		{
			s_txWakeMs = DMR_DATA_WAKE_UNKNOWN;
		}
		s_txResult = res;
		s_txSeq++;
	}
	dmrDataTxEnd();           // ensure the queue/flags are cleared (idempotent)
	trxDisableTransmission(); // LED_RED off + trxActivateRx() -> back to RX, like PTT release
	s_txNoForce = 0;
#if defined(DMR_POS)
	if (s_txTsRestore >= 0)
	{
		trxSetDMRTimeSlot(s_txTsRestore, false);   /* R127-FIX3: таймслот приймача -- як був до пакета маяка */
		s_txTsRestore = -1;
	}
#endif
	if (failed)
	{
		/* Як після відмови голосу: стан-машину HR-C6000 -- у спокій (slotState IDLE, isWaking NONE), щоб приймач не застряг у WAKE_x/FAILED. */
		HRC6000ForceDMRIdleForTx();
	}

	// Форк: одразу привести DMR-приймач у чистий стан. Без цього машина станів лишається
	// в стані "наша передача", і перший бургст, що прилітає одразу за нами (квитанція RCTL
	// -- через ~30 мс), губиться, поки йде пересинхронізація. Та сама пара скидів, що
	// лікувала невідновлення прийому після APRS-бікона (див. aprs.c, баг #7).
	if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
		HRC6000ResetTimeSlotDetection();
		HRC6000ClearActiveDMRID();
	}

	/* Від цієї миті ми вважаємось у прийомі -- відлік для діагностики квитанції. */
	dmrRctlNoteOwnTxEnd((uint32_t)s_txFinishPolls * DMR_DATA_TX_FINISH_POLL_MS);
}

static void dmrDataKeyTx(void)
{
	DATA_DG(s_dgKeyTxMs = ticksGetMillis());   /* етап затримки «черга -> ключування» */
	/* R127-FIX2: приймач (AT1846S + HR-C6000) у еко-режимі може бути ВИМКНЕНИЙ (rxPowerSaving.c, фаза RX_IS_OFF; на STM32 HR-C6000 теж,
	 * trx.c). Голосовий PTT виводить з еко ДО ключування (applicationMain.c rxPowerSavingSetState перед UI_TX_SCREEN). Дані цього не робили:
	 * еко-тік бачив trxTransmissionEnabled і кликав trxPowerUpDownRxAndC6000(true), а та при trxTransmissionEnabled одразу повертає false --
	 * чипи лишались вимкнені, пробудження ретранслятора й burst-и не йшли (маяк за розкладом, R127-FIX1 на залізі). Тут -- як голос. */
	rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);
	s_txKeyMs = ticksGetMillis();
	s_txWakeMs = DMR_DATA_WAKE_NONE;
	s_txDrained = 0;
	s_txProgIdx = 0;
	s_txResult = 0;
	s_burstIndex = 0;
	DATA_DG(s_dgBurstSeen = 0);
	s_dataTxActive = 1;
	s_txFinishPolls = 0;
#if defined(DMR_POS)
	/* R127-FIX3: таймслот маяка (каналу), а не захоплений приймачем; повертається в dmrDataTxFinishPoll(). */
	if (s_txTsSet >= 0)
	{
		int cur = trxGetDMRTimeSlot();

		s_txTsRestore = -1;
		if (cur != s_txTsSet)
		{
			s_txTsRestore = (int8_t)cur;
			trxSetDMRTimeSlot(s_txTsSet, false);
		}
		s_txTsSet = -1;
	}
#endif
	// hrc6000Tick() starts the DMR TX only when isWaking == NONE AND slotState == IDLE.
	// Clearing isWaking alone isn't enough: on a channel with any stray/recent RX the
	// timeslot ISR keeps slotState in an RX state until END_TICK_TIMEOUT of silence, so
	// trxSetTX() keys the PA (red LED) but the TX state machine never transitions -> a
	// stuck carrier with no bursts (and on a busy slot, no RF at all). Force the slot to
	// IDLE (also clears isWaking) so the next hrc6000Tick() keys deterministically.
	// R127-FIX3: крім випадку, коли ретранслятор активний і ми синхронізовані (hang time, щойно передав пакет нам): тоді, як голосовий PTT, --
	// без пробудження, зі стану RX_1 (HRC6000RepeaterActiveForTx). Запасний шлях -- у dmrDataTxFinishPoll() через DMR_DATA_NOFORCE_MAX_MS.
	s_txNoForce = HRC6000RepeaterActiveForTx() ? 1 : 0;
	if (s_txNoForce == 0U)
	{
		HRC6000ForceDMRIdleForTx();
	}
	trxEnableTransmission(); // LEDs + trxSetTX() (sets trxTransmissionEnabled); state machine -> TX_2 sends our bursts
	// Poll for completion and un-key (the data call has no PTT release to do it).
	addTimerCallback(dmrDataTxFinishPoll, DMR_DATA_TX_FINISH_POLL_MS, MENU_ANY, false);
}

/*
 * Швидке завершення: не шлемо термінатор і не йдемо довгим шляхом TX_END, а
 * глушимо передачу одразу, як тільки черга спорожніла. Потрібно для RCTL як командир:
 * стокова відповідає вже через 30 мс після нашого останнього бургста, а хвіст із двох
 * термінаторів плюс TX_END займає ~120 мс і затуляє всю квитанцію (RCTL_COMPAT.md §5h).
 * Звичайний dmrDataTxLoad() поведінки не міняє -- SMS і решта шлють термінатор як і раніше.
 */
void dmrDataTxLoadFast(const uint8_t *bursts, uint8_t count)
{
	if (s_dataTxActive)
	{
		DATA_DG(s_dgRejected++);
		return;
	}
	s_fastEnd = 1;
	dmrDataTxLoad(bursts, count);
}

int dmrDataTxFastEnd(void)
{
	return s_fastEnd;
}

/* Як dmrDataTxLoad(), але з керованою затримкою ключування.
 *
 * Навіщо: стандартні 100 мс існують, щоб вийти з критичної секції CPS у контекст
 * головного циклу. Для КВИТАНЦІЇ (SMS/RCTL), яку кличуть уже з головного циклу, ці 100 мс --
 * чистий програш: відправник чекає відповідь у вузькому вікні (стокова TYT квитує SMS через
 * ~80 мс по кінці передачі, RCTL_COMPAT §5h -- через 30 мс). Запис з ефіру (BBD_0006) показав
 * нашу квитанцію аж через 366 мс -- стокова її вже не приймала. */
int dmrDataTxLoadDelayed(const uint8_t *bursts, uint8_t count, uint16_t delayMs)
{
	return dmrDataTxLoadDelayedEx(bursts, count, delayMs, 0);
}

/* Те саме, з вибором кінця передачі: fastEnd=1 -- без термінатора й TX_END (як
 * dmrDataTxLoadFast), але з керованою затримкою ключування (fix3: квитанція SMS). */
int dmrDataTxLoadDelayedEx(const uint8_t *bursts, uint8_t count, uint16_t delayMs, int fastEnd)
{
	if (s_dataTxActive)
	{
		DATA_DG(s_dgRejected++);
		return 0; // a data call is already keyed; ignore overlapping triggers
	}
	if (fastEnd) { s_fastEnd = 1; }   // знімає dmrDataTxEnd() наприкінці передачі
	if (count > DMR_DATA_MAX_BURSTS)
	{
		count = DMR_DATA_MAX_BURSTS;
	}
	if (delayMs < 1) { delayMs = 1; }
	memcpy(s_bursts, bursts, (size_t)count * (1 + DMR_DATA_BURST_LEN));
	s_burstCount = count;
	s_burstIndex = 0;
	addTimerCallback(dmrDataKeyTx, delayMs, MENU_ANY, false);
	return 1;
}

void dmrDataTxLoad(const uint8_t *bursts, uint8_t count)
{
	// Defer keying out of the CPS critical section into the main-loop callback context.
	dmrDataTxLoadDelayed(bursts, count, 100);
}

uint16_t dmrDataTxFinishMs(void)
{
	return (uint16_t)((uint32_t)s_txFinishPolls * DMR_DATA_TX_FINISH_POLL_MS);
}

uint8_t dmrDataTxSeq(void)
{
	return s_txSeq;
}

uint8_t dmrDataTxLastResult(uint16_t *wakeMs)
{
	if (wakeMs != NULL)
	{
		*wakeMs = s_txWakeMs;
	}
	return (uint8_t)(s_txResult & 0x7FU);
}

int dmrDataTxActive(void)
{
	return s_dataTxActive;
}

/* diag5: черга завантажена (чекає таймера ключування) АБО передача йде. dmrDataTxActive()
 * стає 1 лише в dmrDataKeyTx(), тож між Load і ключуванням він хибно казав «вільно». */
int dmrDataTxBusy(void)
{
	return (s_dataTxActive != 0) || (s_burstCount != 0);
}

int dmrDataTxNextBurst(uint8_t *dataTypeOut, uint8_t *payload12Out)
{
	if (!s_dataTxActive || (s_burstIndex >= s_burstCount))
	{
		if (s_dataTxActive && (s_burstCount != 0U) && (s_burstIndex >= s_burstCount))
		{
			s_txDrained = 1;   /* R127-FIX2: чергу вичерпано -- усі burst-и пішли */
		}
		return 0;
	}
	DATA_DG(if (!s_dgBurstSeen) { s_dgBurstSeen = 1; s_dgStarted++; s_dgFirstBurstMs = ticksGetMillis(); });   /* передача реально почалась */
	uint8_t *b = s_bursts[s_burstIndex++];
	*dataTypeOut = b[0];
	memcpy(payload12Out, b + 1, DMR_DATA_BURST_LEN);
	return 1;
}

void dmrDataTxEnd(void)
{
	s_fastEnd = 0;
	s_dataTxActive = 0;
	s_burstIndex = 0;
	s_burstCount = 0;
	trxTransmissionEnabled = false; // so hrc.transmissionEnabled clears -> state machine goes to TX_END
}

#endif // ENABLE_DMR_DATA
