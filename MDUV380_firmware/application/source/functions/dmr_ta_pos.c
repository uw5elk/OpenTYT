/*
 * dmr_ta_pos.c -- R128-TAPOS / R138-TAONLY: позиція в TA голосового виклику та обмеження «не частіше». Опис -- functions/dmr_ta_pos.h.
 *
 * Уся логіка -- в UI-задачі (головний цикл); переривання HR-C6000 лише читає дозвіл і ставить прапорець «вийшло в ефір».
 */
#include "functions/dmr_ta_pos.h"

#if defined(DMR_POS)
#include <string.h>
#include "functions/aprs_mode.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "crypto/dmr_aes.h"                  /* DMR_AES_MAX_KEYS */
#include "crypto/dmr_aes_hook.h"             /* dmrAesEnsureCustomDataRegion() */
#include "hardware/HR-C6000.h"

#define TA_TX_FLAGS_APRS_MASK  0x05U   /* flag1: біт 0 -- TA Tx TS1 = APRS/Обидва, біт 2 -- TS2 (TA_TX_APRS = 1, TA_TX_BOTH = 3) */

/* ---- налаштування (кеш блоку 21) ---- */
static uint8_t  s_cfgMin;             /* хвилини 1..180 або DMR_POS_MIN_OFF */
static uint8_t  s_cfgState;           /* біт 0 -- завантажено; біт 1 -- змінено */

/* ---- обмеження (лише RAM: після ввімкнення перший PTT несе позицію) ---- */
static uint32_t s_sentMs;                       /* коли востаннє позиція вийшла в ефір */
static uint8_t  s_sentValid;                    /* чи виходила після ввімкнення */
static uint8_t  s_sentLc[DMR_TA_POS_LC_LEN];    /* ... і яка */
static uint8_t  s_callLc[DMR_TA_POS_LC_LEN];    /* позиція поточного виклику */

/* Значення з блоку 21: байт [3] (1..180 -- хвилини, 255 -- «Вимк»); 0 та сміття -- не задано: старий індекс [2] (R127..R139). */
static uint8_t cfgMinOf(const uint8_t *raw, bool ok)
{
	static const uint8_t OLD_MIN[] = { 5U, 10U, 15U, 30U, 60U };

	if ((ok == false) || (raw[0] != DMR_POS_CFG_VERSION))
	{
		return DMR_POS_MIN_DEFAULT;
	}
	if (((raw[3] >= 1U) && (raw[3] <= DMR_POS_MIN_MAX)) || (raw[3] == DMR_POS_MIN_OFF))
	{
		return raw[3];
	}
	return (raw[2] < (sizeof(OLD_MIN) / sizeof(OLD_MIN[0]))) ? OLD_MIN[raw[2]] : DMR_POS_MIN_DEFAULT;
}

uint8_t dmrPosGetIntervalMin(void)
{
	if ((s_cfgState & 0x01U) == 0U)
	{
		uint8_t raw[DMR_POS_CFG_LEN];
		bool ok;

		memset(raw, 0, sizeof(raw));
		ok = codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG, raw, DMR_POS_CFG_LEN);
		s_cfgMin = cfgMinOf(raw, ok);
		s_cfgState = 0x01U;
	}
	return s_cfgMin;
}

void dmrPosSetIntervalMin(uint8_t min)
{
	if ((((min >= 1U) && (min <= DMR_POS_MIN_MAX)) || (min == DMR_POS_MIN_OFF)) && (min != dmrPosGetIntervalMin()))
	{
		s_cfgMin = min;
		s_cfgState |= 0x02U;
	}
}

/* Запис лише при зміні; у наявному блоці версії 1 міняється тільки байт [3]. */
void dmrPosCfgSave(void)
{
	uint8_t raw[DMR_POS_CFG_LEN];
	bool ok;

	if ((s_cfgState & 0x02U) == 0U)
	{
		return;
	}
	s_cfgState &= (uint8_t)~0x02U;
	memset(raw, 0, sizeof(raw));
	ok = codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG, raw, DMR_POS_CFG_LEN);
	if ((ok && (raw[0] == DMR_POS_CFG_VERSION) && (cfgMinOf(raw, ok) == s_cfgMin)) || (!ok && (s_cfgMin == DMR_POS_MIN_DEFAULT)))
	{
		return;                       /* у флеші вже те саме (або блоку нема, а значення типове) */
	}
	if (!ok || (raw[0] != DMR_POS_CFG_VERSION))
	{
		/* нового блоку: версія 1 і типові значення формату R127 (вимкнений маяк, сервер 255999) -- для прошивок до R138 */
		static const uint8_t DEF[DMR_POS_CFG_LEN] = { DMR_POS_CFG_VERSION, 0x02U, 0x02U, 0U, 0xFFU, 0xE7U, 0x03U, 0x00U };

		memcpy(raw, DEF, sizeof(raw));
	}
	raw[3] = s_cfgMin;
	dmrAesEnsureCustomDataRegion();   /* чистий регіон custom-data без магії -- інакше запис мовчки не відбудеться */
	codeplugSetOpenGD77CustomData(CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG, raw, DMR_POS_CFG_LEN);
}

void dmrTaPosTick(void)
{
	/* Суперкадр із позицією вийшов в ефір -- від цієї миті рахуємо «Не частіше» (короткий PTT таймер не «з'їдає»). */
	if (HRC6000TaPosTakeOnAir())
	{
		s_sentMs = ticksGetMillis();
		memcpy(s_sentLc, s_callLc, sizeof(s_sentLc));
		s_sentValid = 1U;
	}
	/* PTT відпущено, а голос так і не стартував (ретранслятор не прокинувся) -- дозвіл не лишається чужій передачі. */
	if (trxTransmissionEnabled == false)
	{
		HRC6000TaPosArm(false);
	}
	/* Змінене в меню, а з «Налаштувань» вийшли не через RED -- записати тут, поза сесією. */
	if (((s_cfgState & 0x02U) != 0U) && (aprsModeCfgSessionActive() == false))
	{
		dmrPosCfgSave();
	}
}

void dmrTaPosRefresh(void)
{
	int32_t latU = 0, lonU = 0;

	dmrTaPosTick();               /* забрати прапорець попереднього виклику ДО перезапису LC */
	HRC6000TaPosArm(false);

	/* Канал не просить позицію в TA -- кодплаг без потреби не читаємо. */
	if ((currentChannelData == NULL) || ((currentChannelData->flag1 & TA_TX_FLAGS_APRS_MASK) == 0U))
	{
		return;
	}
	{
		uint8_t k = codeplugChannelGetAesKeySlot(currentChannelData);   /* та сама умова, за якою шифрується голос (HR-C6000.c) */

		if ((k >= 1U) && (k < DMR_AES_MAX_KEYS))
		{
			return;                   /* рішення 5: на AES-каналі позицію не передаємо */
		}
	}
	if (dmrPosGetIntervalMin() == DMR_POS_MIN_OFF)
	{
		return;                   /* R140: DPRS «Вимк» -- позиція в голос не йде («APRS» -- без TA, «Обидва» -- лише текст) */
	}
	if (aprsModeOwnPositionAny(&latU, &lonU) == false)
	{
		return;
	}
	HRC6000SetTalkerAliasLocationMicro(latU, lonU, s_callLc);
	if ((s_sentValid != 0U) && (memcmp(s_callLc, s_sentLc, sizeof(s_sentLc)) == 0) &&
			((uint32_t)(ticksGetMillis() - s_sentMs) < ((uint32_t)dmrPosGetIntervalMin() * 60000U)))
	{
		return;                       /* та сама позиція і ще не час */
	}
	HRC6000TaPosArm(true);
}

#endif /* DMR_POS */
