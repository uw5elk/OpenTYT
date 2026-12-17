/*
 * satellite_ui.h -- R148-SATUI: чиста логіка нового вигляду екранів супутників (відлік, колір за макс. кутом, напрямок,
 * значок будильника, сигнал на LOS). Без залежностей від прошивки, щоб tools/test_r148satui.py перевіряв СПРАВЖНІЙ код на хості.
 * Малювання -- у menuSatelliteScreen.c під SATELLITE_UI_ENABLED.
 */
#ifndef FUNCTIONS_SATELLITE_UI_H_
#define FUNCTIONS_SATELLITE_UI_H_

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "user_interface/languages/satui_ua.h"

// Новий вигляд -- лише кольоровий екран 160x128 (MD-UV380/390, 10 і 5 Вт)
#if defined(ENABLE_SAT_UI) && defined(PLATFORM_MDUV380) && !defined(PLATFORM_VARIANT_DM1701)
#define SATELLITE_UI_ENABLED 1
#endif

#if defined(SATELLITE_UI_ENABLED)
// R148-FIX4: «Передача APRS» на панелі головного екрана (menuSatelliteScreen.c). Стоковий «APRS Tx» малювався на y = 32 і різав
// навпіл назву й відлік «до AOS»; екран під час пакета не перемальовується, тож напис мусить стати на своє місце.
void menuSatelliteAprsTxLabel(void);
// R148-FIX4: набір, з якого зараз беруться частоти й тон (satUiFreqSetFor() для поточного режиму клавіш 1/2)
int menuSatelliteFreqSet(void);
#endif

#define SAT_UI_LOS_MAX_DEFER_SECS   10U   // сигнал на LOS чекає, доки «Супутник off» озвучить, але не довше

typedef enum
{
	SAT_UI_ELEVATION_LOW = 0,    // нижче 20 градусів -- сірий
	SAT_UI_ELEVATION_MEDIUM,     // 20..39 -- жовтий
	SAT_UI_ELEVATION_HIGH        // від 40 -- зелений
} satUiElevationClass_t;

typedef struct
{
	uint32_t los;                // LOS прольоту, який триває (0 -- сигнал не чекає)
	int      satellite;          // чий він
} satUiLosSignal_t;

static inline satUiElevationClass_t satUiElevationClass(int maxElevation)
{
	return ((maxElevation >= 40) ? SAT_UI_ELEVATION_HIGH : ((maxElevation >= 20) ? SAT_UI_ELEVATION_MEDIUM : SAT_UI_ELEVATION_LOW));
}

static inline const char *satUiDirection(int azimuth)
{
	static const char * const names[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
	int az = ((azimuth % 360) + 360) % 360;

	return names[(((az * 2) + 45) / 90) % 8];
}

// R148-FIX1: набір 1 («голос») насправді APRS -- той самий прийом, що й у наборі 2, або частота 145,825 МГц (± доплер).
// Так у стартовій таблиці NO-44: набір 1 = 145,825 МГц, і екран писав «Голос». rx у Гц (як currentSatelliteResults.freqs[].rxFreq).
// R148-FIX4: екран цим більше не користується -- підпис угорі тепер режим PTT (клавіша 1 -- «Голос», 2 -- «APRS»), див. satUiFreqSetFor().
#define SAT_UI_APRS_HZ           145825000U
#define SAT_UI_APRS_TOLERANCE_HZ 5000U       // доплер на 2 м не більший за ~3,5 кГц

static inline bool satUiVoiceSetIsAprs(uint32_t voiceRx, uint32_t aprsRx)
{
	if (voiceRx == 0U)
	{
		return false;
	}

	return ((voiceRx == aprsRx) ||
			(((voiceRx > SAT_UI_APRS_HZ) ? (voiceRx - SAT_UI_APRS_HZ) : (SAT_UI_APRS_HZ - voiceRx)) <= SAT_UI_APRS_TOLERANCE_HZ));
}

// R148-FIX4: клавіші 1/2 -- режим PTT (1 -- голос FM, 2 -- пакет APRS) на БУДЬ-ЯКОМУ супутнику. Частоти беремо з набору цього режиму,
// а якщо в ньому нема передачі -- з другого набору: NO-44 (набір 1 без TX) голосом іде на 145,825, SO-50 (без набору APRS) пакетом --
// на частоту ретранслятора. -> індекс набору (0/1), звідки брати RX/TX і тон. Набори 3+ (старі кодплаги) не чіпаємо.
static inline int satUiFreqSetFor(int mode, uint32_t voiceRx, uint32_t voiceTx, uint32_t aprsRx, uint32_t aprsTx)
{
	const uint32_t rx[2] = { voiceRx, aprsRx };
	const uint32_t tx[2] = { voiceTx, aprsTx };

	if ((mode != 0) && (mode != 1))
	{
		return mode;
	}
	if (tx[mode] != 0U)
	{
		return mode;
	}
	if (tx[1 - mode] != 0U)
	{
		return (1 - mode);
	}
	return (((rx[mode] == 0U) && (rx[1 - mode] != 0U)) ? (1 - mode) : mode);
}

// Відлік словами: «за 45 с», «за 28 хв», «за 2 год 5 хв»
static inline void satUiCountdownText(char *buf, size_t len, uint32_t secs)
{
	if (secs < 60U)
	{
		snprintf(buf, len, SATUI_IN_S, (unsigned)secs);
	}
	else if (secs < 3600U)
	{
		snprintf(buf, len, SATUI_IN_M, (unsigned)(secs / 60U));
	}
	else
	{
		snprintf(buf, len, SATUI_IN_HM, (unsigned)(secs / 3600U), (unsigned)((secs / 60U) % 60U));
	}
}

// Відлік годинником: мм:сс або г:мм:сс
static inline void satUiClockText(char *buf, size_t len, uint32_t secs)
{
	if (secs < 3600U)
	{
		snprintf(buf, len, "%02u:%02u", (unsigned)(secs / 60U), (unsigned)(secs % 60U));
	}
	else
	{
		snprintf(buf, len, "%u:%02u:%02u", (unsigned)(secs / 3600U), (unsigned)((secs / 60U) % 60U), (unsigned)(secs % 60U));
	}
}

// Будильник стоїть саме на цей проліт
static inline bool satUiAlarmMatches(bool satelliteAlarm, uint32_t alarmTime, uint32_t aos, uint32_t alarmOffset)
{
	return (satelliteAlarm && (alarmTime == (aos - alarmOffset)));
}

// Один крок сигналу на LOS; true -- зараз подати сигнал (рівно один раз на проліт, який тривав на очах).
// LOS запам'ятовується, поки проліт триває: після LOS прольоти зсуваються, з масиву його вже не взяти.
// quiet -- можна сигналити (озвучка не триває і «Супутник off» уже пройшло).
static inline bool satUiLosStep(satUiLosSignal_t *state, bool active, int satellite, bool passValid, uint32_t aos, uint32_t los,
		uint32_t now, bool voiceIdle, bool satelliteStillVisible)
{
	if (!active || (state->satellite != satellite))
	{
		state->los = 0U;
	}

	if (!active)
	{
		return false;
	}

	if ((state->los != 0U) && (now > state->los))
	{
		if (voiceIdle && (!satelliteStillVisible || (now > (state->los + SAT_UI_LOS_MAX_DEFER_SECS))))
		{
			state->los = 0U;
			return true;
		}

		return false;   // чекаємо; наступний проліт цим не перекривається
	}

	if (passValid && (now >= aos) && (now <= los))
	{
		state->los = los;
		state->satellite = satellite;
	}

	return false;
}

#endif /* FUNCTIONS_SATELLITE_UI_H_ */
