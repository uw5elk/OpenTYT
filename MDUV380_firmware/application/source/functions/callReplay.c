/*
 * Форк (2026-09-19). Реалізація "Переслухати" -- дивись великий коментар у
 * callReplay.h. Тут лише ЧИСТА кільцева логіка -- захоплення, обгортання,
 * межі "заходів" (over) -- БЕЗ жодної апаратної залежності (codec/sound/trx/
 * FreeRTOS), щоб хостовий тест (tests/test_call_replay.c) міг лінкувати рівно
 * цей файл без заглушок апаратури. Апаратний рушій відтворення -- окремий
 * functions/callReplayPlayback.c, дивись великий коментар у callReplay.h
 * біля callReplayOldestPhysIndex()/callReplayRawGroupAt() -- це єдиний шов
 * між двома файлами.
 *
 * Увесь файл під ENABLE_CALL_REPLAY (типово вимкнено), як і
 * crypto/dmr_aes_hook.c під ENABLE_AES -- на типову збірку не
 * впливає жодним байтом (порожній translation unit).
 */
#ifdef ENABLE_CALL_REPLAY

#include <string.h>
#include "functions/callReplay.h"

/* Розрив між захопленими групами довший за це -- нова радіопередача (over), а
 * не продовження попередньої. Евристика: звичайний темп -- 60 мс/група; жоден
 * реальний DMR-кадр не запізниться на 500 мс сам собою, а пауза між двома
 * різними натисканнями PTT на практиці помітно довша за це. НЕ перевірено на
 * залізі -- якщо в полі виявиться, що короткі паузи всередині ОДНІЄЇ розмови
 * (наприклад, late entry) хибно рвуть її на "різні" заходи, поріг варто
 * підняти; дивись TESTING.md, блок I. */
#define CALL_REPLAY_OVER_GAP_MS         500U

typedef struct
{
	uint16_t writeIdx;      // куди писати НАСТУПНУ групу (фізичний індекс кільця)
	uint16_t count;         // скільки груп зараз дійсні (0..CALL_REPLAY_GROUPS)
	uint32_t lastCaptureMs; // ticksGetMillis() останнього ДІЙСНО записаного кадру
	bool     hasCaptured;   // false до першого кадру після callReplayInit()
} callReplayCaptureState_t;

/* Усе -- у CCM (той самий буфер, що звільнила a2211ac/docs/notification-buffer.md):
 * основної RAM вільно лише ~212 Б (docs/recording-feasibility.md), туди не влазить
 * навіть службовий стан, не кажучи вже про сам кільцевий буфер. */
#if defined(ENABLE_APRS_RX)
/* R10-fix: кільце позичає «Режим APRS» під aprsModeMem_t (u32/double/структурні копії -> LDM/STM/LDRD, які на
 * НЕвирівняній адресі дають UsageFault, а обробник -- while(1)). Без вирівнювання лінкер ставив кільце на 0x1000ab5f
 * (виміряно nm у збірці R10). Без ENABLE_APRS_RX атрибута нема -- збірка без змін. */
static __attribute__((section(".ccmram"), aligned(8))) uint8_t callReplayRing[CALL_REPLAY_GROUPS][CALL_REPLAY_GROUP_BYTES];   /* CCM-OK(вміст дійсний лише в межах callReplayCap.count, який скидає callReplayInit()) */
#else
static __attribute__((section(".ccmram"))) uint8_t callReplayRing[CALL_REPLAY_GROUPS][CALL_REPLAY_GROUP_BYTES];   /* CCM-OK(вміст дійсний лише в межах callReplayCap.count, який скидає callReplayInit()) */
#endif
#if defined(ENABLE_APRS_RX)
/* R11-fix2: постійний блок повідомлень APRS (aprsMsgBox_t) -- частина колишнього буфера, яку «Режим APRS» не позичає. */
static __attribute__((section(".ccmram"), aligned(8))) uint8_t callReplayAprsReserve[CALL_REPLAY_APRS_RESERVE_BYTES];   /* CCM-INIT(callReplayBorrowReset) */
_Static_assert(((CALL_REPLAY_GROUPS * CALL_REPLAY_GROUP_BYTES) + CALL_REPLAY_APRS_RESERVE_BYTES) <= 13500U, "call replay ring + APRS reserve exceed the old 13500 B CCM budget");
#endif
/* Один біт на групу: чи ця група -- перша в новому "заході". (CALL_REPLAY_GROUPS+7)/8 = 63 Б. */
/* CCM-INIT-FILE(callReplayInit, callReplayBorrowReset) -- applicationMain.c викликає їх на старті */
static __attribute__((section(".ccmram"))) uint8_t callReplayOverBit[(CALL_REPLAY_GROUPS + 7U) / 8U];
static __attribute__((section(".ccmram"))) callReplayCaptureState_t callReplayCap;
#if defined(YSF_VW_ENABLED)
/* VW (2026-12-26): група з двох кадрів IMBE (YSF повної швидкості) замість трьох AMBE -- позначка на групу, як «over» */
static __attribute__((section(".ccmram"))) uint8_t callReplayVwBit[(CALL_REPLAY_GROUPS + 7U) / 8U];   /* CCM-INIT(callReplayInit) */
static bool callReplayNextVw;
#endif
/* Перемикач "Запис RX" -- окремо від callReplayCap вище: callReplayInit() обнуляє
 * КІЛЬЦЕ, але НЕ цей прапорець (він переживає повторні callReplayInit()-виклики
 * з callReplaySetRecordingEnabled(false), дивись callReplay.h). Значення одразу
 * після callReplayInit() -- true (Увімкнено); реальне персистентне значення
 * (custom-data блок, callReplayConfigLoad() у callReplayPlayback.c -- обґрунтування
 * вибору цього сховища замість біта в nonVolatileSettings -- callReplay.h/settings.h)
 * синхронізує викликач (applicationMain.c) одразу після callReplayInit(). */
static __attribute__((section(".ccmram"))) bool callReplayRecordingEnabled;

#if defined(ENABLE_APRS_RX)
/* R10: «Режим APRS» позичає це кільце (13500 Б) під свій стан. Поки позичено: захоплення мовчить, кільце порожнє
 * (count == 0), тож відтворення нічого не бачить. Два байти стану -- теж у CCM. */
static __attribute__((section(".ccmram"))) bool callReplayBorrowed;
static __attribute__((section(".ccmram"))) bool callReplayBorrowSavedRec;
#endif

static inline void callReplayBitSet(uint8_t *bits, uint16_t idx)
{
	bits[idx >> 3] = (uint8_t)(bits[idx >> 3] | (uint8_t)(1U << (idx & 7U)));
}

static inline void callReplayBitClear(uint8_t *bits, uint16_t idx)
{
	bits[idx >> 3] = (uint8_t)(bits[idx >> 3] & (uint8_t)~(1U << (idx & 7U)));
}

static inline bool callReplayBitGet(const uint8_t *bits, uint16_t idx)
{
	return ((bits[idx >> 3] & (uint8_t)(1U << (idx & 7U))) != 0U);
}

void callReplayInit(void)
{
	callReplayCap.writeIdx = 0U;
	callReplayCap.count = 0U;
	callReplayCap.lastCaptureMs = 0U;
	callReplayCap.hasCaptured = false;
	memset(callReplayOverBit, 0, sizeof(callReplayOverBit));
#if defined(YSF_VW_ENABLED)
	memset(callReplayVwBit, 0, sizeof(callReplayVwBit));
#endif
	callReplayRecordingEnabled = true; // типове значення; applicationMain.c одразу
	                                    // після цього синхронізує реальне (флеш)
}

#if defined(ENABLE_APRS_RX)
/* R12: стан позики теж у CCM, тож на старті там сміття. Раніше callReplayBorrowed ніхто не обнуляв: випадкове "true"
 * мовчки глушило запис «Переслухати» (callReplayCaptureTick() виходив одразу), а callReplayBorrowSavedRec ставав
 * "справжнім" перемикачем після першого виходу з «Режиму APRS». НЕ частина callReplayInit(): ту кличуть і самі
 * callReplayBorrow()/Release(), і callReplaySetRecordingEnabled(false) -- вони не мають скидати позику. */
void callReplayBorrowReset(void)
{
	callReplayBorrowed = false;
	callReplayBorrowSavedRec = true;
	memset(callReplayAprsReserve, 0, sizeof(callReplayAprsReserve));   // R11-fix2: далі aprsMsgBgInit() наповнює його
}

void *callReplayReserved(size_t *size)
{
	if (size != NULL)
	{
		*size = sizeof(callReplayAprsReserve);
	}
	return (void *)callReplayAprsReserve;
}
#endif

bool callReplayIsRecordingEnabled(void)
{
	return callReplayRecordingEnabled;
}

void callReplaySetRecordingEnabled(bool enabled)
{
	callReplayRecordingEnabled = enabled;

	if (!enabled)
	{
		// Спорожнити буфер ОДРАЗУ -- не лишати старий запис у RAM після вимкнення
		// (задача, п.5). callReplayInit() також обнуляє callReplayRecordingEnabled
		// до true -- відновлюємо false одразу після, порядок важливий.
		callReplayInit();
		callReplayRecordingEnabled = false;
	}
}

void callReplayCaptureTick(const uint8_t group[CALL_REPLAY_GROUP_BYTES], bool aesActive, uint32_t nowMs)
{
	uint16_t idx;
	bool isNewOver;

#if defined(ENABLE_APRS_RX)
	if (callReplayBorrowed)
	{
		return;   // R10: кільце позичене «Режимом APRS» -- у нього писати не можна
	}
#endif

	if (callReplayRecordingEnabled == false)
	{
		// Запис вимкнено -- НІЧОГО не пишемо (задача, п.5). Буфер уже порожній
		// (спорожнений у callReplaySetRecordingEnabled() у момент вимкнення).
		return;
	}

	if (aesActive)
	{
		// Активне дешифрування ЦЬОГО виклику -- у буфер не потрапляє нічого: ні
		// шифротекст, ні розшифрований голос (обґрунтування -- callReplay.h).
		// lastCaptureMs свідомо НЕ чіпаємо: якщо після AES-виклику піде звичайний,
		// розрив у часі (>CALL_REPLAY_OVER_GAP_MS) сам позначить його як новий захід.
		return;
	}

	isNewOver = ((callReplayCap.hasCaptured == false) ||
			((nowMs - callReplayCap.lastCaptureMs) > CALL_REPLAY_OVER_GAP_MS));

	idx = callReplayCap.writeIdx;
	memcpy(callReplayRing[idx], group, CALL_REPLAY_GROUP_BYTES);

	if (isNewOver)
	{
		callReplayBitSet(callReplayOverBit, idx);
	}
	else
	{
		callReplayBitClear(callReplayOverBit, idx);
	}
#if defined(YSF_VW_ENABLED)
	if (callReplayNextVw)
	{
		callReplayBitSet(callReplayVwBit, idx);
	}
	else
	{
		callReplayBitClear(callReplayVwBit, idx);
	}
#endif

	callReplayCap.writeIdx = (uint16_t)((idx + 1U) % CALL_REPLAY_GROUPS);
	if (callReplayCap.count < CALL_REPLAY_GROUPS)
	{
		callReplayCap.count++;
	}
	callReplayCap.lastCaptureMs = nowMs;
	callReplayCap.hasCaptured = true;
}

uint32_t callReplayGroupCount(void)
{
	return callReplayCap.count;
}

bool callReplayIsEmpty(void)
{
	return (callReplayCap.count == 0U);
}

uint32_t callReplayAvailableMs(void)
{
	return (callReplayCap.count * 60U);
}

bool callReplayPlaybackGroup(uint32_t playIndex, const uint8_t **outGroup, bool *outIsOverStart)
{
	uint16_t start;
	uint16_t phys;

	if (playIndex >= callReplayCap.count)
	{
		return false;
	}

	// Найстаріша ЖИВА група -- завжди (writeIdx - count) за модулем розміру кільця,
	// і для випадку "кільце ще не заповнилось" (count < GROUPS, writeIdx == count)
	// це коректно дає 0 -- запис справді почався з фізичного нуля.
	start = (uint16_t)((callReplayCap.writeIdx + CALL_REPLAY_GROUPS - callReplayCap.count) % CALL_REPLAY_GROUPS);
	phys = (uint16_t)((start + playIndex) % CALL_REPLAY_GROUPS);

	*outGroup = callReplayRing[phys];
	*outIsOverStart = callReplayBitGet(callReplayOverBit, phys);
	return true;
}

uint16_t callReplayOldestPhysIndex(void)
{
	// Той самий вираз, що "start" вище -- окрема функція лише тому, що рушію
	// відтворення (callReplayPlayback.c) потрібно взяти це значення ОДИН РАЗ на
	// старті, а не перераховувати відносно живого стану на кожному кадрі
	// (дивись великий коментар у callReplay.h біля цієї функції).
	return (uint16_t)((callReplayCap.writeIdx + CALL_REPLAY_GROUPS - callReplayCap.count) % CALL_REPLAY_GROUPS);
}

void callReplayRawGroupAt(uint16_t physIdx, const uint8_t **outGroup, bool *outIsOverStart)
{
	uint16_t phys = (uint16_t)(physIdx % CALL_REPLAY_GROUPS);

	*outGroup = callReplayRing[phys];
	*outIsOverStart = callReplayBitGet(callReplayOverBit, phys);
}

uint32_t callReplayFindLastOverStart(void)
{
	// Режим "Останній виклик" (задача 2026-09-20): треба playIndex, з якого
	// почався НАЙНОВІШИЙ (найближчий до кінця) захід у ПОТОЧНОМУ живому вікні
	// (0..count-1, від найстарішого до найновішого -- той самий порядок, що
	// callReplayPlaybackGroup() вище). Шукаємо з КІНЦЯ (від найновішої групи
	// до найстарішої), перша знайдена group з isOverStart==true -- то й є
	// початок останнього заходу.
	//
	// Якщо isOverStart==true НЕ знайдено НІДЕ в живому вікні -- це означає, що
	// єдиний (і водночас останній) захід у вікні довший за саме кільце, а його
	// СПРАВЖНІЙ початок уже витіснено новими записами (перезаписана фізична
	// позиція давно отримала НОВИЙ isOverStart-статус для НОВІШОЇ групи, що
	// туди лягла). У такому разі playIndex 0 (найстаріша ЖИВА група) -- це й
	// є "усе, що лишилось" від того заходу -- рівно поведінка, якої вимагає
	// задача ("грати все, що є, від найстарішого"). Порожній буфер (count==0)
	// -- окремо, повертаємо 0 (викликач зобов'язаний спершу перевірити
	// callReplayIsEmpty(), як і для звичайного старту).
	uint32_t count = callReplayCap.count;

	if (count == 0U)
	{
		return 0U;
	}

	for (uint32_t i = count; i > 0U; i--)
	{
		uint32_t playIndex = i - 1U;
		const uint8_t *group;
		bool isOverStart;

		// playIndex < count завжди тут -- callReplayPlaybackGroup() не може
		// повернути false у цьому циклі.
		(void)callReplayPlaybackGroup(playIndex, &group, &isOverStart);

		if (isOverStart)
		{
			return playIndex;
		}
	}

	return 0U; // жодного початку заходу в живому вікні -- дивись коментар вище
}

#if defined(ENABLE_APRS_RX)
void *callReplayBorrow(size_t *size)
{
	if (callReplayBorrowed == false)
	{
		callReplayBorrowSavedRec = callReplayRecordingEnabled;
		callReplayInit();   // запис у кільці -- недійсний: ЯВНО інвалідуємо (count = 0, біти «заходів» нуль)
		callReplayBorrowed = true;
	}
	if (size != NULL)
	{
		*size = sizeof(callReplayRing);
	}
	return (void *)callReplayRing;
}

void callReplayRelease(void)
{
	if (callReplayBorrowed)
	{
		callReplayInit();                                   // кільце порожнє: у ньому лишилося сміття режиму
		callReplayRecordingEnabled = callReplayBorrowSavedRec;   // callReplayInit() ставить «Увімкнено» -- повертаємо справжнє
		callReplayBorrowed = false;
	}
}

bool callReplayIsBorrowed(void)
{
	return callReplayBorrowed;
}
#endif

#if defined(YSF_VW_ENABLED)
void callReplayCaptureTickVw(const uint8_t group[CALL_REPLAY_GROUP_BYTES], uint32_t nowMs)
{
	callReplayNextVw = true;
	callReplayCaptureTick(group, false, nowMs);
	callReplayNextVw = false;
}

bool callReplayRawGroupIsVw(uint16_t physIdx)
{
	return (physIdx < CALL_REPLAY_GROUPS) && callReplayBitGet(callReplayVwBit, physIdx);
}
#endif

#endif // ENABLE_CALL_REPLAY
