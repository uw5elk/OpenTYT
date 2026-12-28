/*
 * Copyright (C) 2019-2025 Roger Clark, VK3KYY / G4KYF
 *
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
 *    in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden. This includes, without limitation,
 *    incorporation in a commercial product or incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */
#include <time.h>
#include "user_interface/uiGlobals.h"
#include "utils.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "functions/pos_cells_cfg.h"
#if defined(POS_CELLS)
#include "user_interface/menuAprsHub.h"
#endif
#include "interfaces/clockManager.h"
#include "interfaces/pit.h"
#include "functions/satellite.h"
#include "functions/satellite_ui.h"   // R148-SATUI: лише визначення й static inline; SATELLITE_UI_ENABLED -- під ENABLE_SAT_UI
#if defined(SATELLITE_UI_ENABLED)
#include "functions/sound.h"
#include "functions/voicePrompts.h"
#include <math.h>
#endif
#if defined(ENABLE_SAT_TONE_SYNC)
#include "functions/satellite_tone.h"   // R66D: тон передачі за набором 1/2/3
#endif
#include "hardware/radioHardwareInterface.h"
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#include "interfaces/batteryAndPowerManagement.h"
#endif
#if defined(USING_EXTERNAL_DEBUGGER)
#include "SeggerRTT/RTT/SEGGER_RTT.h"
#endif

#if defined(ENABLE_SAT_TONE_SYNC)
// R148-FIX1: у таблиці супутників «без тону» -- це 0. Передача тоді й так без тону (0 = немає), але шапка
// показувала «CT», бо порівнює з CODEPLUG_CSS_TONE_NONE. Зводимо 0 до «немає», щоб «CT» був лише з тоном.
static inline void satToneNoneIfZero(void)
{
	if (currentChannelData->txTone == 0U)
	{
		currentChannelData->txTone = CODEPLUG_CSS_TONE_NONE;
	}
}
#endif

#if defined(PLATFORM_RD5R)
#define NUM_PASSES_TO_DISPLAY_ON_LIST_SCREEN 2
#elif defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#if defined(PLATFORM_VARIANT_DM1701)
#define NUM_PASSES_TO_DISPLAY_ON_LIST_SCREEN 5
#else
#define NUM_PASSES_TO_DISPLAY_ON_LIST_SCREEN 6
#endif
#else
#define NUM_PASSES_TO_DISPLAY_ON_LIST_SCREEN 3
#endif


static const uint32_t ALARM_OFFSET_SECS = 60;

enum
{
	SATELLITE_SCREEN_ALL_PREDICTIONS_LIST,
	SATELLITE_SCREEN_SELECTED_SATELLITE,
	SATELLITE_SCREEN_SELECTED_SATELLITE_POLAR,
	SATELLITE_SCREEN_SELECTED_SATELLITE_PREDICTION,
	NUM_SATELLITE_SCREEN_ITEMS
};

static void handleEvent(uiEvent_t *ev);
static void updateScreen(uiEvent_t *ev, bool firstRun, bool announceVP);
static bool calculatePredictionsForSatelliteIndex(int satelliteIndex);
static void loadKeps(void);
static int menuSatelliteFindNextSatellite(void);
static void exitCallback(void *data);
static void selectSatellite(uint32_t selectedSatellite);
static void calculateActiveSatelliteData(bool forceFrequencyUpdate);

static bool hasSatelliteKeps = false;
static bool satelliteVisible = false;
static CodeplugChannel_t satelliteChannelData = { .rxFreq = 0, .sql = 10U };
static struct tm timeAndDate;
static int displayMode = SATELLITE_SCREEN_ALL_PREDICTIONS_LIST;
static uint32_t nextCalculationTime = 0;
static uint32_t menuSatelliteScreenNextUpdateTime;
#if !defined(SATELLITE_UI_ENABLED)
static char azelBuffer[SCREEN_LINE_BUFFER_SIZE];
#endif
static uint32_t numSatellitesLoaded;
static predictionStateMachineData_t currentPrediction;
#if defined(ENABLE_SAT_MIN_ELEVATION)
#define SATELLITE_MIN_PASS_ELEVATION   10              // R147: прольоти з меншим максимальним кутом не показуються (градуси)
#define SATELLITE_EMPTY_RETRY_SECS     (60 * 60)       // R147: супутник без жодного прольоту перераховується раз на годину
// R147: LOS останнього відкинутого прольоту супутника, що рахується зараз (0 -- відкинутих не було). Наступний пошук -- після нього, інакше зациклився б.
// Одна змінна, а не масив: супутник рахується до PREDICTION_RESULT_LIMIT, і лише тоді береться наступний; там і при вході на екран вона скидається.
static time_t_custom lowPassLOS = 0;
#endif
static int currentlyDisplayedListPosition = 0;
static int predictionsListNumSatellitePassesDisplayed = 0;
#if !defined(SATELLITE_UI_ENABLED)
static int rxIntPart;
static int rxDecPart;
static int txIntPart;
static int txDecPart;
#endif
static int predictionsListSelectedSatellite;
static satelliteResults_t currentSatelliteResults;
static int currentlyPredictingSatellite = 0;
static int numTotalSatellitesPredicted = 0;
static satelliteData_t *predictingSat;
static uint32_t nextAlarmBeepTime = 0;
static bool hasRecalculated;
static bool hasSelectedSatellite = false;
satelliteFreq_t currentSatelliteFreqIndex = SATELLITE_VOICE_FREQ;
#if defined(SATELLITE_UI_ENABLED)
#define SAT_FREQ_SET ((satelliteFreq_t)menuSatelliteFreqSet())   // R148-FIX4: клавіша = режим PTT, частоти -- з набору цього режиму або з другого
#else
#define SAT_FREQ_SET currentSatelliteFreqIndex
#endif

#if defined(SATELLITE_UI_ENABLED)
// R148-SATUI: новий вигляд чотирьох екранів супутників (160x128). Клавіші, порядок екранів, будильник і голосові підказки -- як без прапорця.
// Нових буферів немає: намальований кадр лежить у буфері екрана, періодичне оновлення шле на LCD лише змінені рядки.
#define SAT_UI_PANEL_RGB      0x18344CU   // залиті панелі й вибраний рядок: фіксовані темні, текст на них білий
#define SAT_UI_WHITE_RGB      0xFFFFFFU
#define SAT_UI_RADAR_X        96          // R148-FIX1: було 100 -- «E» впритул до S-метра
#define SAT_UI_RADAR_Y        64
#define SAT_UI_RADAR_R        46
#define SAT_UI_ARC_X          22          // R148-FIX1: було 8 -- ліворуч підпис «10°» пунктирної лінії
#define SAT_UI_ARC_W          129         // крива до x = 151, як і раніше
#define SAT_UI_ARC_TOP_Y      50          // верх області кривої (перемальовується щосекунди під час прольоту)
#define SAT_UI_ARC_BASE_Y     100
#define SAT_UI_ARC_H          50          // 90 градусів
#define SAT_UI_TRACK_STEP     30          // секунд між точками траєкторії
#define SAT_UI_TRACK_MAX      64          // відрізків на радарі (довший проліт -- крок більший)
#define SAT_UI_LOS_Y          109         // R148-FIX2: було 116 -- знизу тепер рядок клавіш наборів (TX закінчується на y=108)
#define SAT_UI_KEYS_X         1
#define SAT_UI_KEYS_Y         118         // рядок 15 (y 120..127) входить у satUiPush(4, 16)
#define SAT_UI_KEYS_N         2           // R148-FIX3: набору 3 («CW Rx») більше нема -- лише клавіші 1 і 2
#define SAT_UI_KEYS_W         78
#define SAT_UI_KEYS_H         10
#define SAT_UI_KEYS_GAP       2
#define SAT_UI_ARROW_AT       0.7         // стрілка: частка довжини траєкторії на екрані

typedef enum { SAT_UI_GREEN = 0, SAT_UI_YELLOW, SAT_UI_RED, SAT_UI_BLUE, SAT_UI_GREY } satUiAccent_t;

static satUiLosSignal_t satUiLos = { 0, 0 };
static uint32_t satUiDrawnKey = 0;        // що зараз намальовано (періодичне оновлення: часткове, доки не змінилось)
static bool satUiTimerRedraw = false;     // перемальовування за часом: озвучку не чіпати

int menuSatelliteFreqSet(void)
{
	return satUiFreqSetFor((int)currentSatelliteFreqIndex,
			currentSatelliteResults.freqs[SATELLITE_VOICE_FREQ].rxFreq, currentSatelliteResults.freqs[SATELLITE_VOICE_FREQ].txFreq,
			currentSatelliteResults.freqs[SATELLITE_APRS_FREQ].rxFreq, currentSatelliteResults.freqs[SATELLITE_APRS_FREQ].txFreq);
}

static const uint8_t satUiBellIcon[11] = { 0x08, 0x1C, 0x3E, 0x3E, 0x3E, 0x3E, 0x7F, 0x7F, 0x00, 0x1C, 0x08 };   // 7x11, XBM

static uint32_t satUiRgbOfNative(uint16_t native)
{
	uint16_t colour = __builtin_bswap16(native);

	return PLATFORM_COLOUR_FORMAT_TO_RGB888(colour);
}

static int satUiLuma(uint32_t rgb)        // 0..255
{
	return (int)(((((rgb >> 16) & 0xFF) * 3) + (((rgb >> 8) & 0xFF) * 6) + (rgb & 0xFF)) / 10);
}

static void satUiPlain(void)              // тло й текст теми
{
	displayThemeResetToDefault();
}

static uint16_t satUiThemeBackground(void)
{
	uint16_t fg, bg;

	displayThemeResetToDefault();
	displayGetForegroundAndBackgroundColours(&fg, &bg);

	return bg;
}

static void satUiOnPanel(uint32_t rgb)
{
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(rgb), displayConvertRGB888ToNative(SAT_UI_PANEL_RGB));
}

// Акцент: на темній панелі й темному тлі -- яскравий, на світлому тлі -- затемнений (інакше жовтий і зелений не читаються)
static void satUiAccent(satUiAccent_t accent, bool onPanel)
{
	static const uint32_t bright[] = { 0x30D060U, 0xFFC830U, 0xF04838U, 0x30C8F0U, 0x98A0A8U };
	static const uint32_t dimmed[] = { 0x108038U, 0x986000U, 0xD02818U, 0x0878A8U, 0x606870U };

	if (onPanel)
	{
		satUiOnPanel(bright[accent]);
	}
	else
	{
		uint16_t bg = satUiThemeBackground();
		uint32_t rgb = ((satUiLuma(satUiRgbOfNative(bg)) > 128) ? dimmed[accent] : bright[accent]);

		displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(rgb), bg);
	}
}

static satUiAccent_t satUiElevationAccent(int maxElevation)
{
	satUiElevationClass_t c = satUiElevationClass(maxElevation);

	return ((c == SAT_UI_ELEVATION_HIGH) ? SAT_UI_GREEN : ((c == SAT_UI_ELEVATION_MEDIUM) ? SAT_UI_YELLOW : SAT_UI_GREY));
}

static void satUiPanel(int16_t x, int16_t y, int16_t w, int16_t h)
{
	satUiOnPanel(SAT_UI_PANEL_RGB);
	displayFillRect(x, y, w, h, false);
	satUiOnPanel(SAT_UI_WHITE_RGB);
}

static void satUiPush(int16_t startRow, int16_t endRow)
{
	if (uiNotificationIsVisible())
	{
		displayRender();   // картку сповіщення не затирати
	}
	else
	{
		displayRenderRows(startRow, endRow);
	}
}

static int satUiTextWidth(const char *text, ucFont_t font)
{
	return (int)strlen(text) * ((font == FONT_SIZE_3) ? 8 : 6);
}

static void satUiLocalTime(time_t_custom utc, struct tm *out)
{
	time_t_custom t = utc + ((nonVolatileSettings.timezone & 0x80) ? ((nonVolatileSettings.timezone & 0x7F) - 64) * (15 * 60) : 0);

	gmtime_r_Custom(&t, out);
}

static void satUiHHMM(char *buf, size_t len, time_t_custom utc)
{
	struct tm t;

	satUiLocalTime(utc, &t);
	snprintf(buf, len, "%02u:%02u", t.tm_hour, t.tm_min);
}

static void satUiTrackPoint(time_t_custom t, int *azimuth, int *elevation)
{
	satelliteResults_t results;

	satelliteCalculateForDateTimeSecs(currentActiveSatellite, t, &results, SATELLITE_PREDICTION_LEVEL_TIME_EL_AND_AZ);
	*azimuth = results.azimuthAsInteger;
	*elevation = ((results.elevationAsInteger > 0) ? results.elevationAsInteger : 0);
}

static void satUiThickLine(int x0, int y0, int x1, int y1)
{
	bool steep = (abs(y1 - y0) > abs(x1 - x0));

	displayDrawLine(x0, y0, x1, y1, true);
	displayDrawLine(x0 + (steep ? 1 : 0), y0 + (steep ? 0 : 1), x1 + (steep ? 1 : 0), y1 + (steep ? 0 : 1), true);
}

// Сигнал на LOS (екрани 2-4). Викликається на кожному тіку, незалежно від перемальовування.
static void satUiLosTick(void)
{
	const satellitePass_t *pass = &currentActiveSatellite->predictions.passes[0];

	if (satUiLosStep(&satUiLos, (displayMode != SATELLITE_SCREEN_ALL_PREDICTIONS_LIST), (int)uiDataGlobal.SatelliteAndAlarmData.currentSatellite,
			(pass->valid == PREDICTION_RESULT_OK), pass->satelliteAOS, pass->satelliteLOS, uiDataGlobal.dateTimeSecs,
			(voicePromptsIsPlaying() == false), satelliteVisible))
	{
		soundSetMelody(MELODY_ACK_BEEP);
	}
}

// ---- 1. Список прольотів ------------------------------------------------------------------------------------------------------
static void satUiListHeader(const char *title, const char *clock)
{
	satUiPanel(0, 0, DISPLAY_SIZE_X, 16);

	if ((satUiTextWidth(title, FONT_SIZE_3) + satUiTextWidth(clock, FONT_SIZE_3) + 4) <= (DISPLAY_SIZE_X - 4))
	{
		displayPrintAt(2, 0, title, FONT_SIZE_3);
		displayPrintAt(DISPLAY_SIZE_X - 2 - satUiTextWidth(clock, FONT_SIZE_3), 0, clock, FONT_SIZE_3);
	}
	else
	{
		bool oneLine = ((satUiTextWidth(title, FONT_SIZE_1) + satUiTextWidth(clock, FONT_SIZE_1) + 6) <= (DISPLAY_SIZE_X - 4));

		displayPrintAt(2, (oneLine ? 4 : 0), title, FONT_SIZE_1);
		displayPrintAt(DISPLAY_SIZE_X - 2 - satUiTextWidth(clock, FONT_SIZE_1), (oneLine ? 4 : 8), clock, FONT_SIZE_1);
	}
}

static void satUiDrawList(bool announceVP)
{
	const time_t_custom now = uiDataGlobal.dateTimeSecs;
	time_t_custom passTime;
	satelliteData_t *foundSat = NULL;
	int foundPassNumber;
	uint32_t pass;
	int numSatellitesFound = 0;
	int totalPredictions = 0;
	int foundSatelliteIndex = -1;
	uint32_t key = (uint32_t)themeDaytime + 1U;
	char title[32] = { 0 };
	char clock[16];

	predictionsListNumSatellitePassesDisplayed = 0;
	predictionsListSelectedSatellite = 0;

	satUiPlain();
	displayClearBuf();

	for(int i = 0; i < numSatellitesLoaded; i++)
	{
		satelliteDataNative[i].predictions.listDisplayPassSearchStartIndex = 0;
		totalPredictions += satelliteDataNative[i].predictions.numPasses;
	}

	while((predictionsListNumSatellitePassesDisplayed < NUM_PASSES_TO_DISPLAY_ON_LIST_SCREEN) && (numSatellitesFound < totalPredictions))
	{
		foundPassNumber = -1;
		passTime = 0xFFFFFFFF;
		for(int sat = 0; sat < numSatellitesLoaded; sat++)
		{
			satelliteData_t *searchingSat = &satelliteDataNative[sat];

			pass = searchingSat->predictions.listDisplayPassSearchStartIndex;

			if ((searchingSat->predictions.passes[pass].valid == PREDICTION_RESULT_OK) && (searchingSat->predictions.passes[pass].satelliteAOS < passTime))
			{
				passTime = searchingSat->predictions.passes[pass].satelliteAOS;
				foundSat = searchingSat;
				foundSatelliteIndex = sat;
				foundPassNumber = pass;
			}
		}

		if ((foundPassNumber < 0) || (foundSat == NULL))
		{
			break;
		}

		foundSat->predictions.listDisplayPassSearchStartIndex = (foundPassNumber + 1);

		if (numSatellitesFound >= currentlyDisplayedListPosition)
		{
			const satellitePass_t *p = &foundSat->predictions.passes[foundPassNumber];
			const int row = predictionsListNumSatellitePassesDisplayed;
			const int y = 17 + (18 * row);
			const bool selected = (row == 0);
			const bool ongoing = ((now >= p->satelliteAOS) && (now <= p->satelliteLOS));
			const bool bell = satUiAlarmMatches((uiDataGlobal.SatelliteAndAlarmData.alarmType == ALARM_TYPE_SATELLITE),
					uiDataGlobal.SatelliteAndAlarmData.alarmTime, p->satelliteAOS, ALARM_OFFSET_SECS);
			const int maxElevation = (int16_t)satelliteGetMaximumElevation(foundSat, foundPassNumber);
			const satUiAccent_t accent = satUiElevationAccent(maxElevation);
			char name[10];
			char text[16];

			key = (key * 31U) + p->satelliteAOS + ((uint32_t)foundSatelliteIndex << 24) + ((uint32_t)maxElevation << 16) + (ongoing ? 2U : 0U) + (bell ? 1U : 0U);

			if (selected)
			{
				satUiPanel(0, y, DISPLAY_SIZE_X, 16);
			}

			satUiAccent(accent, selected);
			displayFillRect(2, y + 1, 3, 14, false);

			snprintf(name, (bell ? 9 : 10), "%s", foundSat->name);   // 8 символів поруч із дзвіночком, інакше 9
			if (selected)
			{
				satUiOnPanel(SAT_UI_WHITE_RGB);
			}
			else
			{
				satUiPlain();
			}
			displayPrintAt(9, y, name, FONT_SIZE_3);

			if (bell)
			{
				satUiAccent(SAT_UI_YELLOW, selected);
				displayDrawXBitmap(78, y + 2, satUiBellIcon, 7, 11, true);
			}

			if (selected)
			{
				satUiOnPanel(SAT_UI_WHITE_RGB);
			}
			else
			{
				satUiPlain();
			}

			if (ongoing)
			{
				displayThemeApply(THEME_ITEM_FG_SATELLITE_COLOUR, THEME_ITEM_BG);

				if (selected)
				{
					uint16_t fg, bg;

					displayGetForegroundAndBackgroundColours(&fg, &bg);
					// темний колір теми на темній панелі не читається -- тоді яскравий зелений
					if (satUiLuma(satUiRgbOfNative(fg)) < (satUiLuma(SAT_UI_PANEL_RGB) + 80))
					{
						satUiAccent(SAT_UI_GREEN, true);
					}
					else
					{
						displaySetForegroundAndBackgroundColours(fg, displayConvertRGB888ToNative(SAT_UI_PANEL_RGB));
					}
				}
			}

			satUiHHMM(text, sizeof(text), p->satelliteAOS);
			displayPrintAt(90, y, text, FONT_SIZE_3);

			satUiAccent(accent, selected);
			snprintf(text, sizeof(text), "%d%c", maxElevation, 176);
			displayPrintAt(159 - satUiTextWidth(text, FONT_SIZE_3), y, text, FONT_SIZE_3);
			satUiPlain();

			if (selected)
			{
				char countdown[24];

				if (ongoing)
				{
					snprintf(countdown, sizeof(countdown), "%s", SATUI_ONGOING);
				}
				else
				{
					satUiCountdownText(countdown, sizeof(countdown), ((p->satelliteAOS > now) ? (p->satelliteAOS - now) : 0U));
				}
				snprintf(title, sizeof(title), "%.9s %s", foundSat->name, countdown);

				if (!satUiTimerRedraw && (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD))
				{
					struct tm passDateTime;
					char buffer[SCREEN_LINE_BUFFER_SIZE];

					satUiLocalTime(p->satelliteAOS, &passDateTime);
					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%02u:%02u:%02u%s", passDateTime.tm_hour, passDateTime.tm_min, passDateTime.tm_sec,
							((nonVolatileSettings.timezone & 0x80) ? "" : "UTC"));

					voicePromptsInit();
					voicePromptsAppendString(foundSat->name);
					voicePromptsAppendLanguageString(currentLanguage->time);
					voicePromptsAppendString(buffer);
					voicePromptsAppendLanguageString(currentLanguage->maximum);
					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2d%c", maxElevation, 176);
					voicePromptsAppendString(buffer);
					if (announceVP)
					{
						voicePromptsPlay();
					}
				}

				foundSat->predictions.selectedPassNumber = foundPassNumber;
				predictionsListSelectedSatellite = foundSatelliteIndex;
			}

			predictionsListNumSatellitePassesDisplayed++;
		}
		numSatellitesFound++;
	}

	{
		struct tm t;

		satUiLocalTime(now, &t);
		snprintf(clock, sizeof(clock), "%02u:%02u%s", t.tm_hour, t.tm_min, ((nonVolatileSettings.timezone & 0x80) ? "" : " UTC"));
	}

	if (predictionsListNumSatellitePassesDisplayed == 0)
	{
		snprintf(title, sizeof(title), "%s", currentLanguage->satellite);
		satUiPlain();
		displayPrintCentered(56, currentLanguage->list_empty, FONT_SIZE_3);
	}

	satUiListHeader(title, clock);
	satUiPlain();

	if (satUiTimerRedraw && (key == satUiDrawnKey))
	{
		satUiPush(0, 2);    // змінився лише заголовок (відлік, час)
	}
	else
	{
		displayRender();
	}
	satUiDrawnKey = key;
}

// ---- 2. Радар ------------------------------------------------------------------------------------------------------------------
static void satUiRadarXY(int azimuth, int elevation, int *x, int *y)
{
	// double: sin/cos/round/sqrt у прошивці вже є (satellite.c), float-версії додали б ~3 КБ коду
	double az = deg2rad(azimuth);
	double r = (1.0 - (elevation / 90.0)) * SAT_UI_RADAR_R;

	*x = SAT_UI_RADAR_X + (int)round(sin(az) * r);
	*y = SAT_UI_RADAR_Y - (int)round(cos(az) * r);   // північ угорі
}

static void satUiRadarTrack(const satellitePass_t *pass, bool ongoing)
{
	const uint32_t duration = pass->satelliteLOS - pass->satelliteAOS;
	int segments = (int)((duration + SAT_UI_TRACK_STEP - 1) / SAT_UI_TRACK_STEP);
	uint32_t step = SAT_UI_TRACK_STEP;
	uint8_t px[SAT_UI_TRACK_MAX + 1], py[SAT_UI_TRACK_MAX + 1];   // коло радара вміщується в 0..255
	int x = 0, y = 0;
	int maxX = 0, maxY = 0, maxElevation = -1;
	double length = 0.0;

	if (segments > SAT_UI_TRACK_MAX)
	{
		segments = SAT_UI_TRACK_MAX;
		step = (duration + SAT_UI_TRACK_MAX - 1) / SAT_UI_TRACK_MAX;
	}

	satUiAccent(SAT_UI_BLUE, false);
	for (int i = 0; i <= segments; i++)
	{
		int az, el;
		uint32_t offset = (uint32_t)i * step;

		satUiTrackPoint(pass->satelliteAOS + ((offset < duration) ? offset : duration), &az, &el);
		satUiRadarXY(az, el, &x, &y);
		px[i] = (uint8_t)x;
		py[i] = (uint8_t)y;

		if (i > 0)
		{
			double dx = x - px[i - 1];
			double dy = y - py[i - 1];

			satUiThickLine(px[i - 1], py[i - 1], x, y);
			length += sqrt((dx * dx) + (dy * dy));
		}

		if (el > maxElevation)
		{
			maxElevation = el;
			maxX = x;
			maxY = y;
		}
	}

	// стрілка -- за довжиною, а не за часом: біля горизонту супутник "повзе", біля максимуму летить швидко
	{
		double rest = length * SAT_UI_ARROW_AT;

		for (int i = 1; i <= segments; i++)
		{
			double dx = px[i] - px[i - 1];
			double dy = py[i] - py[i - 1];
			double len = sqrt((dx * dx) + (dy * dy));

			if ((len > 0.0) && (len >= rest))
			{
				int arrowX = px[i - 1] + (int)round(dx * (rest / len));
				int arrowY = py[i - 1] + (int)round(dy * (rest / len));

				dx /= len;
				dy /= len;
				displayFillTriangle(arrowX + (int)round(dx * 5), arrowY + (int)round(dy * 5),
						arrowX + (int)round((-dx * 3) - (dy * 4)), arrowY + (int)round((-dy * 3) + (dx * 4)),
						arrowX + (int)round((-dx * 3) + (dy * 4)), arrowY + (int)round((-dy * 3) - (dx * 4)), true);
				break;
			}
			rest -= len;
		}
	}

	satUiPlain();   // мала точка в максимумі -- колір тексту теми (на темній темі біла)
	displayFillCircle(maxX, maxY, 1, true);

	satUiAccent(SAT_UI_GREEN, false);
	displayFillCircle(px[0], py[0], 3, true);
	satUiAccent(SAT_UI_RED, false);
	displayFillCircle(x, y, 3, true);

	if (ongoing)
	{
		satUiRadarXY(currentSatelliteResults.azimuthAsInteger,
				((currentSatelliteResults.elevationAsInteger > 0) ? currentSatelliteResults.elevationAsInteger : 0), &x, &y);
		displayThemeApply(THEME_ITEM_FG_SATELLITE_COLOUR, THEME_ITEM_BG);
		displayFillCircle(x, y, 4, true);
	}

	satUiPlain();
}

static void satUiDrawRadar(uiEvent_t *ev, bool announceVP)
{
	satellitePass_t *pass = &currentActiveSatellite->predictions.passes[currentActiveSatellite->predictions.selectedPassNumber];
	const time_t_custom now = uiDataGlobal.dateTimeSecs;

	if (pass->valid != PREDICTION_RESULT_OK)
	{
		char buf[SCREEN_LINE_BUFFER_SIZE];

		satUiPlain();
		displayClearBuf();
		displayPrintCentered(4, currentActiveSatellite->name, FONT_SIZE_3);
		snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%s: %s", currentLanguage->pass, currentLanguage->none);
		displayPrintCentered((DISPLAY_SIZE_Y / 2) + 4, buf, FONT_SIZE_3);

		if (announceVP)
		{
			voicePromptsAppendString(currentActiveSatellite->name);
			voicePromptsAppendPrompt(PROMPT_SILENCE);
			voicePromptsAppendLanguageString(currentLanguage->pass);
			voicePromptsAppendLanguageString(currentLanguage->none);
			voicePromptsPlay();
		}

		menuSatelliteScreenNextUpdateTime = 0;// don't update again
		displayRender();
		return;
	}

	if (hasRecalculated || announceVP || !satUiTimerRedraw)
	{
		const bool ongoing = ((now >= pass->satelliteAOS) && (now <= pass->satelliteLOS));
		const uint32_t toAOS = ((pass->satelliteAOS > now) ? (pass->satelliteAOS - now) : 0U);
		const int maxElevation = (int16_t)satelliteGetMaximumElevation(currentActiveSatellite, currentActiveSatellite->predictions.selectedPassNumber);
		char buffer[SCREEN_LINE_BUFFER_SIZE];
		char clock[16];

		satUiPlain();
		displayClearBuf();

		displayThemeApply(THEME_ITEM_FG_POLAR_DRAWING, THEME_ITEM_BG);
		displayDrawCircle(SAT_UI_RADAR_X, SAT_UI_RADAR_Y, SAT_UI_RADAR_R, true);
		displayDrawCircle(SAT_UI_RADAR_X, SAT_UI_RADAR_Y, (SAT_UI_RADAR_R * 2) / 3, true);
		displayDrawCircle(SAT_UI_RADAR_X, SAT_UI_RADAR_Y, SAT_UI_RADAR_R / 3, true);
		displayDrawFastVLine(SAT_UI_RADAR_X, SAT_UI_RADAR_Y - SAT_UI_RADAR_R, (SAT_UI_RADAR_R * 2) + 1, true);
		displayDrawFastHLine(SAT_UI_RADAR_X - SAT_UI_RADAR_R, SAT_UI_RADAR_Y, (SAT_UI_RADAR_R * 2) + 1, true);
		satUiPlain();

		// сторони світу -- поза колами; праворуч нічого не заходить за x = 151 (там S-метр, x >= 152)
		// R148-FIX1: «E» на одній висоті з «W» (було на 5 px вище); радар на 4 px лівіше, «E» закінчується до x = 151
		displayPrintAt(SAT_UI_RADAR_X - 2, SAT_UI_RADAR_Y - SAT_UI_RADAR_R - 11, "N", FONT_SIZE_1);
		displayPrintAt(SAT_UI_RADAR_X - 2, SAT_UI_RADAR_Y + SAT_UI_RADAR_R + 5, "S", FONT_SIZE_1);
		displayPrintAt(SAT_UI_RADAR_X - SAT_UI_RADAR_R - 10, SAT_UI_RADAR_Y - 4, "W", FONT_SIZE_1);   // R148-FIX1: -10/+4 -- за краєм точки AOS/LOS (радіус 3), не під нею
		displayPrintAt(SAT_UI_RADAR_X + SAT_UI_RADAR_R + 4, SAT_UI_RADAR_Y - 4, "E", FONT_SIZE_1);

		satUiRadarTrack(pass, ongoing);

		snprintf(buffer, 9, "%s", currentActiveSatellite->name);
		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		displayPrintAt(1, 3, buffer, FONT_SIZE_3);
		satUiPlain();

		if (announceVP)
		{
			voicePromptsAppendString(currentActiveSatellite->name);
		}

		if (!ongoing)
		{
			displayPrintAt(1, 27, SATUI_TO_AOS, FONT_SIZE_1);
			satUiClockText(clock, sizeof(clock), toAOS);
			// R148-FIX1: годину й більше («9:59:59») великим шрифтом налізло б на коло радара (він тепер на 4 px лівіше)
			if (strlen(clock) > 5)
			{
				displayPrintAt(1, 41, clock, FONT_SIZE_1);
			}
			else
			{
				displayPrintAt(1, 37, clock, FONT_SIZE_3);
			}
			displayPrintAt(1, 64, SATUI_MAX, FONT_SIZE_1);
			satUiAccent(satUiElevationAccent(maxElevation), false);
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d%c", maxElevation, 176);
			displayPrintAt(1, 74, buffer, FONT_SIZE_3);
			satUiPlain();

			if (announceVP)
			{
				voicePromptsAppendLanguageString(currentLanguage->inHHMMSS);

				if (toAOS >= 3600)
				{
					voicePromptsAppendInteger(toAOS / 3600);
					voicePromptsAppendLanguageString(currentLanguage->hours);

					voicePromptsAppendInteger((toAOS / 60) % 60);
					voicePromptsAppendPrompt(PROMPT_MINUTES);
				}
				else if (toAOS >= 60)
				{
					voicePromptsAppendInteger(toAOS / 60);
					voicePromptsAppendPrompt(PROMPT_MINUTES);

					voicePromptsAppendInteger(toAOS % 60);
					voicePromptsAppendPrompt(PROMPT_SECONDS);
				}
				else
				{
					voicePromptsAppendInteger(toAOS);
					voicePromptsAppendPrompt(PROMPT_SECONDS);
				}

				voicePromptsAppendLanguageString(currentLanguage->maximum);
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE,"%d%c", maxElevation, 176);
				voicePromptsAppendString(buffer);
			}
		}
		else
		{
			displayPrintAt(1, 21, "Az", FONT_SIZE_1);
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d%c", currentSatelliteResults.azimuthAsInteger, 176);
			displayPrintAt(1, 29, buffer, FONT_SIZE_3);
			displayPrintAt(1, 47, "El", FONT_SIZE_1);
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d%c", currentSatelliteResults.elevationAsInteger, 176);
			displayPrintAt(1, 55, buffer, FONT_SIZE_3);
			displayPrintAt(1, 72, SATUI_LOS_IN, FONT_SIZE_1);
			satUiClockText(clock, sizeof(clock), pass->satelliteLOS - now);
			displayPrintAt(1, 80, clock, FONT_SIZE_3);

			if (announceVP)
			{
				voicePromptsAppendLanguageString(currentLanguage->azimuth);
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%3d%c", currentSatelliteResults.azimuthAsInteger, 176);
				voicePromptsAppendString(buffer);
				voicePromptsAppendLanguageString(currentLanguage->elevation);
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2d%c", currentSatelliteResults.elevationAsInteger, 176);
				voicePromptsAppendString(buffer);
			}
		}

		satUiAccent(SAT_UI_GREEN, false);
		displayFillCircle(3, 105, 3, true);
		satUiAccent(SAT_UI_RED, false);
		displayFillCircle(3, 119, 3, true);
		satUiPlain();
		satUiHHMM(clock, sizeof(clock), pass->satelliteAOS);
		displayPrintAt(10, 98, clock, FONT_SIZE_3);
		satUiHHMM(clock, sizeof(clock), pass->satelliteLOS);
		displayPrintAt(10, 112, clock, FONT_SIZE_3);
	}

	// S-метр праворуч, як був
	{
		const uint32_t S_METER_BAR_WIDTH = 8;
		int rssi = MIN(MAX(0, trxGetRSSIdBm(RADIO_DEVICE_PRIMARY) - SMETER_S0), (SMETER_S9 - SMETER_S0));

		rssi = (rssi * DISPLAY_SIZE_Y) / (SMETER_S9 - SMETER_S0);

		displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG);
		displayFillRect(DISPLAY_SIZE_X - S_METER_BAR_WIDTH, 0                     , S_METER_BAR_WIDTH, DISPLAY_SIZE_Y - rssi  , true);
		displayFillRect(DISPLAY_SIZE_X - S_METER_BAR_WIDTH, DISPLAY_SIZE_Y - rssi , S_METER_BAR_WIDTH, rssi                   , false);
		displayThemeResetToDefault();
	}

	menuSatelliteScreenNextUpdateTime = (ev->time + 250U);

	if (announceVP)
	{
		voicePromptsPlay();
	}

	displayRender();
}

// ---- 3. Проліт -----------------------------------------------------------------------------------------------------------------
static void satUiPassBottom(const satellitePass_t *pass)
{
	const time_t_custom now = uiDataGlobal.dateTimeSecs;
	char duration[16];
	char countdown[24] = { 0 };
	ucFont_t durationFont = FONT_SIZE_3;

	satUiPlain();
	displayFillRect(0, 104, DISPLAY_SIZE_X, DISPLAY_SIZE_Y - 104, true);
	snprintf(duration, sizeof(duration), SATUI_DURATION, (unsigned)(pass->satellitePassDuration / 60), (unsigned)(pass->satellitePassDuration % 60));

	if (now < pass->satelliteAOS)
	{
		satUiCountdownText(countdown, sizeof(countdown), pass->satelliteAOS - now);
	}
	else if (now <= pass->satelliteLOS)
	{
		snprintf(countdown, sizeof(countdown), "%s", SATUI_ONGOING);
	}

	if ((satUiTextWidth(duration, FONT_SIZE_3) + satUiTextWidth(countdown, FONT_SIZE_1) + 6) > (DISPLAY_SIZE_X - 4))
	{
		durationFont = FONT_SIZE_1;   // довгий відлік («за 23 год 59 хв») поруч із великою тривалістю не вміщується
	}
	displayPrintAt(2, ((durationFont == FONT_SIZE_3) ? 108 : 112), duration, durationFont);

	if ((now >= pass->satelliteAOS) && (now <= pass->satelliteLOS))
	{
		satUiAccent(SAT_UI_GREEN, false);
	}

	if ((satUiTextWidth(duration, durationFont) + satUiTextWidth(countdown, FONT_SIZE_3) + 8) <= (DISPLAY_SIZE_X - 4))
	{
		displayPrintAt(DISPLAY_SIZE_X - 2 - satUiTextWidth(countdown, FONT_SIZE_3), 108, countdown, FONT_SIZE_3);
	}
	else
	{
		displayPrintAt(DISPLAY_SIZE_X - 2 - satUiTextWidth(countdown, FONT_SIZE_1), 112, countdown, FONT_SIZE_1);
	}
	satUiPlain();
}

// Крива прольоту: висота над горизонтом від AOS (ліворуч, зелена точка, як час AOS угорі) до LOS (праворуч, червона).
// Суцільна лінія -- горизонт (0°), пунктир -- 10° (нижче зв'язок рідко можливий), підписаний ліворуч.
// R148-FIX1: під час прольоту -- точка кольору супутника там, де він зараз (як на радарі).
static void satUiPassArc(const satellitePass_t *pass, time_t_custom now)
{
	const uint32_t duration = pass->satelliteLOS - pass->satelliteAOS;
	const int segments = (int)((duration + SAT_UI_TRACK_STEP - 1) / SAT_UI_TRACK_STEP);
	const int dashY = SAT_UI_ARC_BASE_Y - ((10 * SAT_UI_ARC_H) / 90);
	int prevX = 0, prevY = 0;
	char label[8];

	displayThemeApply(THEME_ITEM_FG_POLAR_DRAWING, THEME_ITEM_BG);
	displayDrawFastHLine(SAT_UI_ARC_X, SAT_UI_ARC_BASE_Y, SAT_UI_ARC_W + 1, true);
	for (int x = SAT_UI_ARC_X; x < (SAT_UI_ARC_X + SAT_UI_ARC_W); x += 6)
	{
		displayDrawFastHLine(x, dashY, 3, true);
	}
	snprintf(label, sizeof(label), "10%c", 176);
	displayPrintAt(1, dashY - 4, label, FONT_SIZE_1);

	satUiAccent(SAT_UI_BLUE, false);
	for (int i = 0; (duration != 0) && (i <= segments); i++)
	{
		int az, el;
		uint32_t offset = (uint32_t)i * SAT_UI_TRACK_STEP;

		if (offset > duration)
		{
			offset = duration;
		}

		satUiTrackPoint(pass->satelliteAOS + offset, &az, &el);

		int x = SAT_UI_ARC_X + (int)((offset * SAT_UI_ARC_W) / duration);
		int y = SAT_UI_ARC_BASE_Y - ((el * SAT_UI_ARC_H) / 90);

		if (i != 0)
		{
			satUiThickLine(prevX, prevY, x, y);
		}
		prevX = x;
		prevY = y;
	}

	satUiAccent(SAT_UI_GREEN, false);
	displayFillCircle(SAT_UI_ARC_X, SAT_UI_ARC_BASE_Y, 2, true);
	satUiAccent(SAT_UI_RED, false);
	displayFillCircle(SAT_UI_ARC_X + SAT_UI_ARC_W, SAT_UI_ARC_BASE_Y, 2, true);

	if ((duration != 0) && (now >= pass->satelliteAOS) && (now <= pass->satelliteLOS))
	{
		int az, el;

		satUiTrackPoint(now, &az, &el);
		displayThemeApply(THEME_ITEM_FG_SATELLITE_COLOUR, THEME_ITEM_BG);
		displayFillCircle(SAT_UI_ARC_X + (int)(((now - pass->satelliteAOS) * SAT_UI_ARC_W) / duration), SAT_UI_ARC_BASE_Y - ((el * SAT_UI_ARC_H) / 90), 3, true);
	}
	satUiPlain();
}

static void satUiDrawPass(bool announceVP)
{
	const uint32_t selected = currentActiveSatellite->predictions.selectedPassNumber;
	satellitePass_t *pass = &currentActiveSatellite->predictions.passes[selected];
	const uint32_t numPasses = currentActiveSatellite->predictions.numPasses;
	const uint32_t key = ((uint32_t)themeDaytime + 1U) + (pass->satelliteAOS * 31U) + (selected << 8) + (numPasses << 16) +
			((uint32_t)uiDataGlobal.SatelliteAndAlarmData.currentSatellite << 24) + ((uint32_t)pass->valid << 4) +
			(((uiDataGlobal.dateTimeSecs >= pass->satelliteAOS) && (uiDataGlobal.dateTimeSecs <= pass->satelliteLOS)) ? 0x80000000U : 0U);
	char buffer[SCREEN_LINE_BUFFER_SIZE];

	menuSatelliteScreenNextUpdateTime = (ticksGetMillis() + 1000U);

	if (satUiTimerRedraw && (key == satUiDrawnKey))
	{
		if (pass->valid == PREDICTION_RESULT_OK)
		{
			const time_t_custom now = uiDataGlobal.dateTimeSecs;

			if ((now >= pass->satelliteAOS) && (now <= pass->satelliteLOS))
			{
				// R148-FIX1: проліт триває -- крива з точкою супутника наново (рядки 6..12; «макс» над нею лишається в буфері)
				satUiPlain();
				displayFillRect(0, SAT_UI_ARC_TOP_Y, DISPLAY_SIZE_X, 104 - SAT_UI_ARC_TOP_Y, true);
				satUiPassArc(pass, now);
				satUiPassBottom(pass);
				satUiPush(6, 16);
			}
			else
			{
				satUiPassBottom(pass);   // траєкторію не перераховуємо: лише відлік
				satUiPush(13, 16);
			}
		}
		return;
	}
	satUiDrawnKey = key;

	satUiPlain();
	displayClearBuf();

	satUiPanel(0, 0, DISPLAY_SIZE_X, 16);
	snprintf(buffer, 9, "%s", currentActiveSatellite->name);
	displayPrintAt(2, 0, buffer, FONT_SIZE_3);

	if (!satUiTimerRedraw)
	{
		voicePromptsInit();
	}

	if (numPasses > 0)
	{
		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, SATUI_PASS_OF, (unsigned)(selected + 1), (unsigned)numPasses);
		displayPrintAt(DISPLAY_SIZE_X - 2 - satUiTextWidth(buffer, FONT_SIZE_3), 0, buffer, FONT_SIZE_3);

		if (!satUiTimerRedraw && (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD))
		{
			voicePromptsAppendString(currentActiveSatellite->name);
			voicePromptsAppendLanguageString(currentLanguage->pass);
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%u", (unsigned)(selected + 1));
			voicePromptsAppendString(buffer);
		}
	}
	satUiPlain();

	if (pass->valid == PREDICTION_RESULT_OK)
	{
		const int maxElevation = (int16_t)satelliteGetMaximumElevation(currentActiveSatellite, selected);
		struct tm passDateTime;
		char text[24];
		int az, el, x;

		satUiAccent(SAT_UI_GREEN, false);
		satUiHHMM(text, sizeof(text), pass->satelliteAOS);
		displayPrintAt(2, 20, text, FONT_SIZE_3);
		satUiAccent(SAT_UI_RED, false);
		satUiHHMM(text, sizeof(text), pass->satelliteLOS);
		displayPrintAt(DISPLAY_SIZE_X - 2 - satUiTextWidth(text, FONT_SIZE_3), 20, text, FONT_SIZE_3);
		satUiPlain();

		displayDrawFastHLine(60, 27, 34, true);
		displayFillTriangle(100, 27, 92, 23, 92, 31, true);
		if ((nonVolatileSettings.timezone & 0x80) == 0)
		{
			displayPrintCentered(30, "UTC", FONT_SIZE_1);
		}

		satUiTrackPoint(pass->satelliteAOS, &az, &el);
		snprintf(text, sizeof(text), "%s %d%c", satUiDirection(az), az, 176);
		displayPrintAt(2, 38, text, FONT_SIZE_1);
		satUiTrackPoint(pass->satelliteLOS, &az, &el);
		snprintf(text, sizeof(text), "%s %d%c", satUiDirection(az), az, 176);
		displayPrintAt(DISPLAY_SIZE_X - 2 - satUiTextWidth(text, FONT_SIZE_1), 38, text, FONT_SIZE_1);

		snprintf(text, sizeof(text), "%d%c", maxElevation, 176);
		x = (DISPLAY_SIZE_X - (satUiTextWidth(SATUI_MAX, FONT_SIZE_1) + 6 + satUiTextWidth(text, FONT_SIZE_1))) / 2;
		displayPrintAt(x, 42, SATUI_MAX, FONT_SIZE_1);
		satUiAccent(satUiElevationAccent(maxElevation), false);
		displayPrintAt(x + satUiTextWidth(SATUI_MAX, FONT_SIZE_1) + 6, 42, text, FONT_SIZE_1);
		satUiPlain();

		satUiPassArc(pass, uiDataGlobal.dateTimeSecs);
		satUiPassBottom(pass);

		if (!satUiTimerRedraw && (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD))
		{
			satUiLocalTime(pass->satelliteAOS, &passDateTime);
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%02u:%02u:%02u %s", passDateTime.tm_hour, passDateTime.tm_min, passDateTime.tm_sec,
					((nonVolatileSettings.timezone & 0x80) ? "" : "UTC"));
			voicePromptsAppendLanguageString(currentLanguage->time);
			voicePromptsAppendString(buffer);

			voicePromptsAppendLanguageString(currentLanguage->maximum);
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2d%c", maxElevation, 176);
			voicePromptsAppendString(buffer);

			voicePromptsAppendPrompt(PROMPT_DURATION);
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%u", (unsigned)(pass->satellitePassDuration / 60));
			voicePromptsAppendString(buffer);
			voicePromptsAppendLanguageString(currentLanguage->minutes);

			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%u", (unsigned)(pass->satellitePassDuration % 60));
			voicePromptsAppendString(buffer);
			voicePromptsAppendLanguageString(currentLanguage->seconds);
		}
	}

	if ((pass->valid == PREDICTION_RESULT_LIMIT) && (numPasses == 0))
	{
		displayPrintCentered((DISPLAY_SIZE_Y / 2) - 8, currentLanguage->list_empty, FONT_SIZE_3);

		if (!satUiTimerRedraw)
		{
			voicePromptsAppendString(currentActiveSatellite->name);
			voicePromptsAppendPrompt(PROMPT_SILENCE);
			voicePromptsAppendLanguageString(currentLanguage->list_empty);
		}
	}

	if (announceVP)
	{
		voicePromptsPlay();
	}

	displayRender();
}

// ---- 4. Головний екран (проліт passes[0]) ----------------------------------------------------------------------------------------
static void satUiFrequency(int y, const char *label, uint32_t hz)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];

	displayPrintAt(2, y, label, FONT_SIZE_3);
	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%3u.%05u", (unsigned)(hz / 1000000U), (unsigned)((hz % 1000000U) / 10U));
	displayPrintAt(36, y, buffer, FONT_SIZE_3);
	displayPrintAt(DISPLAY_SIZE_X - 26, y, "MHz", FONT_SIZE_3);
}

// R148-FIX2: нижній рядок -- які цифрові клавіші перемикають набори («1 Голос  2 APRS»; R148-FIX3: набір 3 прибрано); поточний -- на панелі.
// R148-FIX4: клавіша -- режим PTT (голос FM / пакет APRS) на будь-якому супутнику; сіра, лише коли в цьому режимі нема на чому передавати.
static void satUiDrawSetKeys(const char *names[])
{
	char buffer[16];

	for (int i = 0; i < SAT_UI_KEYS_N; i++)
	{
		const int16_t x = SAT_UI_KEYS_X + (i * (SAT_UI_KEYS_W + SAT_UI_KEYS_GAP));
		const bool current = ((satelliteFreq_t)i == currentSatelliteFreqIndex);
		// R148-FIX4: клавіша -- режим PTT; сіра, лише коли передавати в цьому режимі нема на чому (жоден набір без TX)
		const bool empty = (currentSatelliteResults.freqs[satUiFreqSetFor(i,
				currentSatelliteResults.freqs[SATELLITE_VOICE_FREQ].rxFreq, currentSatelliteResults.freqs[SATELLITE_VOICE_FREQ].txFreq,
				currentSatelliteResults.freqs[SATELLITE_APRS_FREQ].rxFreq, currentSatelliteResults.freqs[SATELLITE_APRS_FREQ].txFreq)].txFreq == 0U);

		snprintf(buffer, sizeof(buffer), "%d %s", (i + 1), names[i]);

		if (current)
		{
			satUiPanel(x, SAT_UI_KEYS_Y, SAT_UI_KEYS_W, SAT_UI_KEYS_H);
		}
		else
		{
			satUiPlain();
		}

		if (empty)
		{
			satUiAccent(SAT_UI_GREY, current);
		}
		displayPrintAt(x + ((SAT_UI_KEYS_W - satUiTextWidth(buffer, FONT_SIZE_1)) / 2), SAT_UI_KEYS_Y + 1, buffer, FONT_SIZE_1);
	}
	satUiPlain();
}

static void satUiDrawMain(uiEvent_t *ev, bool announceVP)
{
	const char *freqNames[] = { currentLanguage->voice_prompt_level_1, currentLanguage->APRS, "CW Rx" };// Temporary hard coded names, will eventually need new language strings
	// R148-FIX4: підпис -- режим PTT (клавіша 1 -- «Голос», 2 -- «APRS»); частоти -- з набору цього режиму або з другого (satUiFreqSetFor)
	const satelliteFreq_t nameIndex = currentSatelliteFreqIndex;
	const satelliteFreq_t freqSet = (satelliteFreq_t)menuSatelliteFreqSet();
	const satellitePass_t *pass = &currentActiveSatellite->predictions.passes[0];
	const time_t_custom now = uiDataGlobal.dateTimeSecs;
	const bool valid = (pass->valid == PREDICTION_RESULT_OK);
	const bool ongoing = (valid && (now >= pass->satelliteAOS) && (now <= pass->satelliteLOS));
	const bool full = (hasRecalculated || announceVP || !satUiTimerRedraw);

	if (full)
	{
		satUiPlain();
		displayClearBuf();
	}

	uiUtilityRenderHeader(false, false, ((ev->buttons & BUTTON_SK1) == BUTTON_SK1));

	if (full)
	{
		const uint32_t key = ((uint32_t)themeDaytime + 1U) + ((uint32_t)uiDataGlobal.SatelliteAndAlarmData.currentSatellite << 24) +
				((uint32_t)currentSatelliteFreqIndex << 16) + ((uint32_t)freqSet << 20) + (valid ? 2U : 0U) + (ongoing ? 4U : 0U);
		char buffer[32];
		char clock[16];

		satUiPlain();
		snprintf(buffer, 9, "%s", currentActiveSatellite->name);
		displayPrintAt(1, 19, buffer, FONT_SIZE_3);
		displayPrintAt(DISPLAY_SIZE_X - 1 - satUiTextWidth(freqNames[nameIndex], FONT_SIZE_3), 19, freqNames[nameIndex], FONT_SIZE_3);

		satUiPanel(0, 38, DISPLAY_SIZE_X, 33);

		if (!valid)
		{
			snprintf(buffer, sizeof(buffer), "%s: %s", currentLanguage->pass, currentLanguage->none);
			displayPrintCentered(47, buffer, FONT_SIZE_3);
		}
		else if (!ongoing)
		{
			const int maxElevation = (int16_t)satelliteGetMaximumElevation(currentActiveSatellite, 0);
			int az, el, x;
			char max[8];
			char from[16];

			satUiClockText(clock, sizeof(clock), ((pass->satelliteAOS > now) ? (pass->satelliteAOS - now) : 0U));
			snprintf(buffer, sizeof(buffer), "%s %s", SATUI_TO_AOS, clock);
			satUiOnPanel(SAT_UI_WHITE_RGB);
			displayPrintCentered(39, buffer, FONT_SIZE_3);

			satUiTrackPoint(pass->satelliteAOS, &az, &el);
			snprintf(max, sizeof(max), "%d%c", maxElevation, 176);
			snprintf(from, sizeof(from), "%s %s", SATUI_FROM, satUiDirection(az));
			x = (DISPLAY_SIZE_X - (satUiTextWidth(SATUI_MAX, FONT_SIZE_3) + 8 + satUiTextWidth(max, FONT_SIZE_3) + 16 + satUiTextWidth(from, FONT_SIZE_3))) / 2;
			displayPrintAt(x, 55, SATUI_MAX, FONT_SIZE_3);
			x += satUiTextWidth(SATUI_MAX, FONT_SIZE_3) + 8;
			satUiAccent(satUiElevationAccent(maxElevation), true);
			displayPrintAt(x, 55, max, FONT_SIZE_3);
			x += satUiTextWidth(max, FONT_SIZE_3) + 16;
			satUiOnPanel(SAT_UI_WHITE_RGB);
			displayPrintAt(x, 55, from, FONT_SIZE_3);
		}
		else
		{
			const bool rising = (now < (pass->satelliteAOS + ((pass->satelliteLOS - pass->satelliteAOS) / 2)));
			const uint32_t duration = pass->satelliteLOS - pass->satelliteAOS;
			const int filled = ((duration != 0) ? (int)(((now - pass->satelliteAOS) * 150U) / duration) : 0);

			snprintf(buffer, sizeof(buffer), "Az %d%c", currentSatelliteResults.azimuthAsInteger, 176);
			displayPrintAt(4, 40, buffer, FONT_SIZE_3);
			snprintf(buffer, sizeof(buffer), "El %d%c", currentSatelliteResults.elevationAsInteger, 176);
			displayPrintAt(76, 40, buffer, FONT_SIZE_3);

			satUiAccent((rising ? SAT_UI_GREEN : SAT_UI_RED), true);
			if (rising)
			{
				displayFillTriangle(148, 40, 142, 48, 154, 48, true);
				displayFillRect(146, 48, 5, 8, false);
			}
			else
			{
				displayFillRect(146, 40, 5, 8, false);
				displayFillTriangle(148, 56, 142, 48, 154, 48, true);
			}

			satUiOnPanel(SAT_UI_WHITE_RGB);
			displayDrawRect(4, 60, 152, 8, true);
			satUiAccent(SAT_UI_GREEN, true);
			displayFillRect(5, 61, filled, 6, false);
		}
		satUiPlain();

		if (currentSatelliteResults.freqs[freqSet].rxFreq != 0)
		{
			satUiFrequency(73, "RX", currentSatelliteResults.freqs[freqSet].rxFreq);

			if (currentSatelliteResults.freqs[freqSet].txFreq != 0)
			{
				satUiFrequency(93, "TX", currentSatelliteResults.freqs[freqSet].txFreq);
			}
		}

		if (ongoing)
		{
			satUiClockText(clock, sizeof(clock), pass->satelliteLOS - now);
			snprintf(buffer, sizeof(buffer), "%s %s", SATUI_LOS_IN, clock);
			displayPrintCentered(SAT_UI_LOS_Y, buffer, FONT_SIZE_2);
		}

		satUiDrawSetKeys(freqNames);

		if (satUiTimerRedraw && (key == satUiDrawnKey))
		{
			satUiPush(0, 2);    // шапка
			satUiPush(4, 16);   // панель, частоти, відлік; назва й режим (рядки 2..3) не мінялись
		}
		else
		{
			displayRender();
		}
		satUiDrawnKey = key;
	}
	else
	{
		satUiPush(0, 2);
	}

	if (announceVP && (menuSystemGetPreviouslyPushedMenuNumber(false) != UI_TX_SCREEN))
	{
		char vpBuffer[SCREEN_LINE_BUFFER_SIZE];

		voicePromptsInit();
		voicePromptsAppendString(currentActiveSatellite->name);

		if (nameIndex == SATELLITE_OTHER_FREQ)
		{
			voicePromptsAppendString(freqNames[nameIndex]);
		}
		else
		{
			voicePromptsAppendLanguageString(freqNames[nameIndex]);
		}

		voicePromptsAppendLanguageString(currentLanguage->azimuth);
		snprintf(vpBuffer, SCREEN_LINE_BUFFER_SIZE, "%3d%c", currentSatelliteResults.azimuthAsInteger, 176);
		voicePromptsAppendString(vpBuffer);
		voicePromptsAppendLanguageString(currentLanguage->elevation);
		snprintf(vpBuffer, SCREEN_LINE_BUFFER_SIZE, "%3d%c", currentSatelliteResults.elevationAsInteger, 176);
		voicePromptsAppendString(vpBuffer);

		voicePromptsPlay();
	}

	menuSatelliteScreenNextUpdateTime = (ev->time + 250U);
}
// R148-FIX4: «Передача APRS» -- на панелі відліку головного екрана (0..159 x 38..70), червоним. PTT діє лише на головному екрані
// (menuSatelliteIsDisplayingHeader()), а під час пакета екран не перемальовується; після передачі головний екран малюється заново.
void menuSatelliteAprsTxLabel(void)
{
	satUiPanel(0, 38, DISPLAY_SIZE_X, 33);
	satUiAccent(SAT_UI_RED, true);
	displayPrintCentered(47, SATUI_APRS_TX, FONT_SIZE_3);
	satUiPlain();
	satUiPush(4, 9);    // рядки 4..8 (y 32..71): панель цілком
}
#endif // SATELLITE_UI_ENABLED


#if defined(ENABLE_RODATA_AFTER_CODEC_LD)
#define AUDIT_FAR __attribute__((section(".sfr_test_text"), noinline))   /* аудит 2026-12-28: велика функція інтерфейсу -- за кодеком (до кодека місця майже нема) */
#else
#define AUDIT_FAR
#endif
AUDIT_FAR menuStatus_t menuSatelliteScreen(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		struct tm buildDateTime;

		predictionsListSelectedSatellite = 0;
		currentlyPredictingSatellite = 0;

		currentPrediction.state = PREDICTION_STATE_NONE;
		currentlyDisplayedListPosition = 0;
#if defined(ENABLE_SAT_MIN_ELEVATION)
		lowPassLOS = 0;
#endif
#if defined(SATELLITE_UI_ENABLED)
		// «увійшли після LOS -- тиша»; повернення з передачі входом не вважається
		if (menuSystemGetPreviouslyPushedMenuNumber(true) != UI_TX_SCREEN)
		{
			satUiLos.los = 0;
		}
#endif

		if (!hasSelectedSatellite)
		{
			if (settingsLocationIsValid() == false)
			{
#if defined(POS_CELLS)
				menuAprsHubOpenPosition();   // R137-POSMENU: позиції нема -- одразу «APRS -> Налаштування -> Позиція»
#else
				// Use the quickkeys system to enter the Radio Infos screen at a specific page
				menuSystemPopPreviousMenu();
				menuSystemPushNewMenu(MENU_RADIO_INFOS);
				ev->hasEvent = true;
				ev->function = QUICKKEY_MENUVALUE(MENU_RADIO_INFOS, RADIO_INFOS_LOCATION, 0);
				ev->events = FUNCTION_EVENT;
				menuSystemCallCurrentMenuTick(ev);
#endif
				return MENU_STATUS_SUCCESS;
			}

			memset(&buildDateTime, 0x00, sizeof(struct tm));// clear entire struct
			buildDateTime.tm_mday = BUILD_DAY;  /* day of the month, 1 to 31 */
			buildDateTime.tm_mon = BUILD_MONTH - 1;   /* months since January, 0 to 11 */
			buildDateTime.tm_year = BUILD_YEAR - 1900;  /* years since 1900 */

			time_t_custom buildYYMMDDasUtcTime = mktime_custom(&buildDateTime) - (48 * 3600);// subtract 2 days, in case of problems between build TZ and TZ of user. 2 days is conservative in case of strange TZ's

			if (uiDataGlobal.dateTimeSecs < buildYYMMDDasUtcTime)
			{
				// Use the quickkeys system to enter the Radio Infos screen at a specific page
				menuSystemPopPreviousMenu();
				menuSystemPushNewMenu(MENU_RADIO_INFOS);
				ev->hasEvent = true;
				ev->function = QUICKKEY_MENUVALUE(MENU_RADIO_INFOS, RADIO_INFOS_DATE, 0);
				ev->events = FUNCTION_EVENT;
				menuSystemCallCurrentMenuTick(ev);
				return MENU_STATUS_SUCCESS;
			}

			if (!hasSatelliteKeps)
			{
				loadKeps();
			}

			if (hasSatelliteKeps) // No Keps data, no computation
			{
				// user may have changed the location
				satelliteSetObserverLocation(settingsLocationGetLatitude(), settingsLocationGetLongitude(),
						0);// Use zero for height, as this seems to make virtually no difference to the calculations. We may however need to change this to some more average height for the ham radio population

				aprsBeaconingPrepareSatelliteConfig();
			}

			satelliteChannelData.rxFreq = 0;
			satelliteChannelData.txFreq = 0;
			satelliteChannelData.rxTone = CODEPLUG_CSS_TONE_NONE;
			satelliteChannelData.chMode = RADIO_MODE_NONE;
			codeplugChannelSetFlag(&satelliteChannelData, CHANNEL_FLAG_BW_25K, 1);
		}

		currentChannelData = &satelliteChannelData;// Now make it available to the rest of the firmware e.g the Tx screen
		trxSetModeAndBandwidth(satelliteChannelData.chMode, true);
		trxSetRxCSS(RADIO_DEVICE_PRIMARY, satelliteChannelData.rxTone);// Never any Rx CTCSS

		currentActiveSatellite = &satelliteDataNative[uiDataGlobal.SatelliteAndAlarmData.currentSatellite];
		menuSatelliteScreenNextUpdateTime = (ev->time - 1U);

		menuSystemRegisterExitCallback(exitCallback, NULL);

		calculateActiveSatelliteData(true);
		nextCalculationTime = (ev->time + 1000U); // 1000 milliseconds

		updateScreen(ev, true, true);
	}
	else
	{
		if (hasSatelliteKeps)
		{
			if (numTotalSatellitesPredicted == 0)
			{
				clockManagerSetRunMode(kAPP_PowerModeHsrun, CLOCK_MANAGER_SPEED_HS_RUN);
			}

			while (!calculatePredictionsForSatelliteIndex(currentlyPredictingSatellite))
			{
				vTaskDelay((0U / portTICK_PERIOD_MS));
			}

			predictingSat = &satelliteDataNative[currentlyPredictingSatellite];

			if (numTotalSatellitesPredicted < numSatellitesLoaded)
			{
				if (predictingSat->predictions.passes[predictingSat->predictions.numPassBeingPredicted].valid == PREDICTION_RESULT_LIMIT)
				{
					currentlyPredictingSatellite++;
					numTotalSatellitesPredicted++;

					updateScreen(ev, false, true);
					if (numTotalSatellitesPredicted == numSatellitesLoaded)
					{
						if (settingsIsOptionBitSet(BIT_SATELLITE_MANUAL_AUTO))
						{
							// need to set the current satellite to the new first satellite in the predictions list.
							int foundSatellite = menuSatelliteFindNextSatellite();
							if (foundSatellite != -1)
							{
								selectSatellite(foundSatellite);
							}
						}
						clockManagerSetRunMode(kAPP_PowerModeHsrun,CLOCK_MANAGER_SPEED_RUN);
					}
				}
			}
			else
			{
				// keep sweeping in case any of the satellites goes LOS and the predictions need to be re-run.
				currentlyPredictingSatellite = ((currentlyPredictingSatellite + 1) % numSatellitesLoaded);
			}

			if (ev->time > nextCalculationTime)
			{
				calculateActiveSatelliteData(false);
				nextCalculationTime = ev->time + 1000; // 1000 milliseconds
			}

#if defined(SATELLITE_UI_ENABLED)
			satUiLosTick();
#endif

			if ((menuSatelliteScreenNextUpdateTime != 0) && (ev->time > menuSatelliteScreenNextUpdateTime))
			{
#if defined(SATELLITE_UI_ENABLED)
				satUiTimerRedraw = true;
				updateScreen(ev, false, false);
				satUiTimerRedraw = false;
#else
				updateScreen(ev, false, false);
#endif
			}

			if ((uiDataGlobal.SatelliteAndAlarmData.alarmType == ALARM_TYPE_SATELLITE) &&
				(uiDataGlobal.dateTimeSecs >= uiDataGlobal.SatelliteAndAlarmData.alarmTime))
			{
				if (ev->time > nextAlarmBeepTime)
				{
					if  (uiDataGlobal.dateTimeSecs >= (uiDataGlobal.SatelliteAndAlarmData.alarmTime + ALARM_OFFSET_SECS))
					{
						// alarm has been beeping for ALARM_OFFSET_SECS and has not been cancelled.
						// So presume the radio is unattended, turn the alarm off, and put it back into suspend.
						uiDataGlobal.SatelliteAndAlarmData.alarmType = ALARM_TYPE_CANCELLED;
#if ! defined(PLATFORM_MD9600)
						powerOffFinalStage(true, false);
#endif
					}
					else
					{
						soundSetMelody(MELODY_QUICKKEYS_CLEAR_ACK_BEEP);
					}

					nextAlarmBeepTime = ev->time + 1000;
				}
			}
		}

		if (ev->hasEvent)
		{
			handleEvent(ev);
		}
	}
	return MENU_STATUS_SUCCESS;
}

static void updateScreen(uiEvent_t *ev, bool firstRun, bool announceVP)
{
	if (hasSatelliteKeps == false)
	{
		if (firstRun)
		{
			displayClearBuf();

			menuDisplayTitle(currentLanguage->satellite);
			displayPrintCentered((DISPLAY_SIZE_Y / 2) - 6, currentLanguage->list_empty, FONT_SIZE_2);

			voicePromptsInit();
			voicePromptsAppendLanguageString(currentLanguage->satellite);
			voicePromptsAppendLanguageString(currentLanguage->list_empty);
			voicePromptsPlay();

			displayRender();
		}

		return;
	}
	else
	{
#if !defined(SATELLITE_UI_ENABLED)
		char buffer[SCREEN_LINE_BUFFER_SIZE];
#if defined(HAS_COLOURS)
		bool dblHeight = UI_USES_DOUBLE_HEIGHT();
#else
		const bool dblHeight = false;
#endif
#endif

		// prevent all annoucements when returning from the Tx screen
		if (menuSystemGetPreviouslyPushedMenuNumber(false) == UI_TX_SCREEN)
		{
			announceVP = false;
		}

		if (firstRun
#if defined(SATELLITE_UI_ENABLED)
				&& (numTotalSatellitesPredicted != numSatellitesLoaded)
#endif
				)
		{
			displayClearBuf();

			// Do not display the menu title if a list of passes is available, as that list uses the
			// whole screen (and the screen flickers on the MD*-3x0)
			if ((displayMode == SATELLITE_SCREEN_ALL_PREDICTIONS_LIST) &&
					((numTotalSatellitesPredicted != numSatellitesLoaded) || (predictionsListNumSatellitePassesDisplayed == 0)))
			{
				menuDisplayTitle(currentLanguage->satellite);
			}

			displayRender();
		}

		if (numTotalSatellitesPredicted != numSatellitesLoaded)
		{
#if defined(SATELLITE_UI_ENABLED)
			// перерахунок після LOS: список і «Проліт» за часом прогресом не перекриваємо
			if (satUiTimerRedraw && ((displayMode == SATELLITE_SCREEN_ALL_PREDICTIONS_LIST) || (displayMode == SATELLITE_SCREEN_SELECTED_SATELLITE_PREDICTION)))
			{
				menuSatelliteScreenNextUpdateTime = (ev->time + 1000U);
				return;
			}
			satUiDrawnKey = 0;
#endif
			displayClearRows(2, 6, false);

			displayPrintCentered(16, currentLanguage->predicting, FONT_SIZE_3);
			displayDrawRect(2,
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
					(DISPLAY_SIZE_Y / 4)
#else
					(DISPLAY_SIZE_Y / 2)
#endif
					, DISPLAY_SIZE_X - 2, 12, true);
			displayFillRect(3,
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
					(DISPLAY_SIZE_Y / 4)
#else
					(DISPLAY_SIZE_Y / 2)
#endif
					, ((DISPLAY_SIZE_X - 2) * numTotalSatellitesPredicted) / numSatellitesLoaded, 12, false);
			menuSatelliteScreenNextUpdateTime = 0;// Don't do time based update

			displayRenderRows(2, 6);

			if (firstRun)
			{
				bool wasPlaying = voicePromptsIsPlaying();
				voicePromptsInit();
				if (!wasPlaying)
				{
					voicePromptsAppendLanguageString(currentLanguage->satellite);
				}
				voicePromptsAppendLanguageString(currentLanguage->predicting);
				voicePromptsPlay();
			}
			return;
		}

		// Don't stop/cut the current VP
		if (announceVP && voicePromptsIsPlaying())
		{
			announceVP = false;
		}

#if defined(SATELLITE_UI_ENABLED)
		switch(displayMode)
		{
			case SATELLITE_SCREEN_SELECTED_SATELLITE:
				satUiDrawMain(ev, announceVP);
				break;

			case SATELLITE_SCREEN_SELECTED_SATELLITE_POLAR:
				satUiDrawRadar(ev, announceVP);
				break;

			case SATELLITE_SCREEN_SELECTED_SATELLITE_PREDICTION:
				satUiDrawPass(announceVP);
				break;

			case SATELLITE_SCREEN_ALL_PREDICTIONS_LIST:
				menuSatelliteScreenNextUpdateTime = (ev->time + 1000U);
				satUiDrawList(announceVP);
				break;

			default:
				break;
		}
#else
		switch(displayMode)
		{
			case SATELLITE_SCREEN_SELECTED_SATELLITE:
			{
				const char *freqNames[] = { currentLanguage->voice_prompt_level_1, currentLanguage->APRS, "CW Rx" };// Temporary hard coded names, will eventually need new language strings

				if(hasRecalculated || announceVP)
				{
					displayClearBuf();
				}

				uiUtilityRenderHeader(false, false, ((ev->buttons & BUTTON_SK1) == BUTTON_SK1));

				if (hasRecalculated || announceVP)
				{
					// calculate these now for display later...
					snprintf(azelBuffer, SCREEN_LINE_BUFFER_SIZE, "%s:%3d%c %s:%3d%c", currentLanguage->azimuth, currentSatelliteResults.azimuthAsInteger, 176, currentLanguage->elevation, currentSatelliteResults.elevationAsInteger, 176);
					displayPrintCoreDoubleHeight(0, (DISPLAY_SIZE_Y / 4), currentActiveSatellite->name, FONT_SIZE_2, TEXT_ALIGN_LEFT, false, dblHeight);

					displayPrintCoreDoubleHeight(0, (DISPLAY_SIZE_Y / 4), freqNames[currentSatelliteFreqIndex], FONT_SIZE_2, TEXT_ALIGN_RIGHT, false, dblHeight);

					displayPrintCenteredDoubleHeight((DISPLAY_SIZE_Y / 2)
#if defined(PLATFORM_RD5R)
							- 4
#else
							- 6
#endif
							, azelBuffer, FONT_SIZE_2, dblHeight);

					if (currentSatelliteResults.freqs[currentSatelliteFreqIndex].rxFreq != 0)
					{
						rxIntPart = currentSatelliteResults.freqs[currentSatelliteFreqIndex].rxFreq / 1E6;
						rxDecPart = (currentSatelliteResults.freqs[currentSatelliteFreqIndex].rxFreq - (rxIntPart * 1E6)) / 10;
						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "R:%3d.%05u",rxIntPart,rxDecPart);
						displayPrintCenteredDoubleHeight((DISPLAY_SIZE_Y / 2) + 6 + (dblHeight ? FONT_SIZE_2_HEIGHT : 0), buffer, FONT_SIZE_2, dblHeight);

						if (currentSatelliteResults.freqs[currentSatelliteFreqIndex].txFreq != 0)
						{
							txIntPart = currentSatelliteResults.freqs[currentSatelliteFreqIndex].txFreq / 1E6;
							txDecPart = (currentSatelliteResults.freqs[currentSatelliteFreqIndex].txFreq - (txIntPart * 1E6)) / 10;

							snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "T:%3d.%05u",txIntPart,txDecPart);
							displayPrintCenteredDoubleHeight((DISPLAY_SIZE_Y / 2) + 16 + (dblHeight ? (FONT_SIZE_2_HEIGHT * 2) : 0), buffer, FONT_SIZE_2, dblHeight);
						}
					}

					displayRender();// render the whole screen;
				}
				else
				{
					displayRenderRows(0, 2);
				}

				if (announceVP || hasRecalculated)
				{
					char vpBuffer[SCREEN_LINE_BUFFER_SIZE];

					if (menuSystemGetPreviouslyPushedMenuNumber(false) != UI_TX_SCREEN)
					{
						if (announceVP)
						{
							voicePromptsInit();
							voicePromptsAppendString(currentActiveSatellite->name);

							if (currentSatelliteFreqIndex == SATELLITE_OTHER_FREQ)
							{
								voicePromptsAppendString(freqNames[currentSatelliteFreqIndex]);
							}
							else
							{
								voicePromptsAppendLanguageString(freqNames[currentSatelliteFreqIndex]);
							}

							voicePromptsAppendLanguageString(currentLanguage->azimuth);
							snprintf(vpBuffer, SCREEN_LINE_BUFFER_SIZE, "%3d%c", currentSatelliteResults.azimuthAsInteger, 176);
							voicePromptsAppendString(vpBuffer);
							voicePromptsAppendLanguageString(currentLanguage->elevation);
							snprintf(vpBuffer, SCREEN_LINE_BUFFER_SIZE, "%3d%c", currentSatelliteResults.elevationAsInteger, 176);
							voicePromptsAppendString(vpBuffer);

							voicePromptsPlay();
						}
					}
				}

				menuSatelliteScreenNextUpdateTime = (ev->time + 250U);
			}
			break;

			case SATELLITE_SCREEN_SELECTED_SATELLITE_POLAR:
			{
				satellitePass_t *displayedPredictionPass  = &currentActiveSatellite->predictions.passes[currentActiveSatellite->predictions.selectedPassNumber];
				const int DOT_RADIUS = 2;
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				const int MAX_RADIUS = 44;
#else
				const int MAX_RADIUS = ((DISPLAY_SIZE_Y / 2) - 4);
#endif
				float az, elFactor, s, c, lastX = 0, lastY = 0, x, y;
				satelliteResults_t results;
				int16_t satX = INT16_MIN, satY = INT16_MIN;
				time_t_custom displayedPassTimeDiff = displayedPredictionPass->satelliteAOS - uiDataGlobal.dateTimeSecs;

				if (displayedPredictionPass->valid == PREDICTION_RESULT_OK)
				{
					volatile uint32_t startTime;
#define POLAR_GRAPHICS_X_OFFSET  24

					if(hasRecalculated || announceVP)
					{
						struct tm dispTimeAndDate;

						 // below 1 minute displayedPassTimeDiff is used.
						if (displayedPassTimeDiff >= 60)
						{
							gmtime_r_Custom(&displayedPassTimeDiff, &dispTimeAndDate);
						}

						displayClearBuf();

						snprintf(buffer, 8, "%s", currentActiveSatellite->name);
						displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
						displayPrintAtDoubleHeight(4, (DISPLAY_SIZE_Y / 2) - 4 - (dblHeight ? (FONT_SIZE_2_HEIGHT / 2) : 0), buffer, FONT_SIZE_2, dblHeight);

						if (announceVP)
						{
							voicePromptsAppendString(currentActiveSatellite->name);
						}

						displayThemeApply(THEME_ITEM_FG_POLAR_DRAWING, THEME_ITEM_BG);
						displayDrawCircle(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2), DISPLAY_SIZE_Y / 2, MAX_RADIUS, true);
						displayDrawCircle(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2), DISPLAY_SIZE_Y / 2, (MAX_RADIUS / 3 ) * 2, true);
						displayDrawCircle(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2), DISPLAY_SIZE_Y / 2, (MAX_RADIUS / 3 ), true);

						displayDrawFastVLine(POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2),
								(DISPLAY_SIZE_Y / 2) - (MAX_RADIUS + 4), (MAX_RADIUS + 4) * 2, true);
						displayDrawFastHLine((POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2)) - (MAX_RADIUS + 4),
								(DISPLAY_SIZE_Y / 2), (MAX_RADIUS + 4) * 2, true);
						displayThemeResetToDefault();

						if ((uiDataGlobal.dateTimeSecs < displayedPredictionPass->satelliteAOS) || (uiDataGlobal.dateTimeSecs > displayedPredictionPass->satelliteLOS))
						{
							startTime = displayedPredictionPass->satelliteAOS;

							snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s:%02d%c", currentLanguage->maximum, satelliteGetMaximumElevation(currentActiveSatellite, currentActiveSatellite->predictions.selectedPassNumber), 176);
							displayPrintAtDoubleHeight(4, (DISPLAY_SIZE_Y - FONT_SIZE_3_HEIGHT) - 4 - (dblHeight ? (FONT_SIZE_3_HEIGHT) : 0) , buffer, FONT_SIZE_3, dblHeight);

							if (displayedPassTimeDiff >= 60)
							{
								if (displayedPassTimeDiff >= 3600)
								{
									snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "-%u:%02u:%02u", dispTimeAndDate.tm_hour, dispTimeAndDate.tm_min, dispTimeAndDate.tm_sec);
									displayPrintAtDoubleHeight(((dispTimeAndDate.tm_hour > 9) ? 2 : 4), 4, buffer, FONT_SIZE_2, dblHeight);
								}
								else
								{
									// between 60 and 3599 seconds
									snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "-%u:%02u", dispTimeAndDate.tm_min, dispTimeAndDate.tm_sec);
									displayPrintAtDoubleHeight(8, 4, buffer, FONT_SIZE_2, dblHeight);
								}
							}
							else
							{
								snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "-%02us", displayedPassTimeDiff);
								displayPrintAtDoubleHeight(12, 4, buffer, FONT_SIZE_3, dblHeight);
							}

							if (announceVP)
							{
								voicePromptsAppendLanguageString(currentLanguage->inHHMMSS);

								if (displayedPassTimeDiff >= 60)
								{
									if (displayedPassTimeDiff >= 3600)
									{
										voicePromptsAppendInteger(dispTimeAndDate.tm_hour);
										voicePromptsAppendLanguageString(currentLanguage->hours);

										voicePromptsAppendInteger(dispTimeAndDate.tm_min);
										voicePromptsAppendPrompt(PROMPT_MINUTES);
									}
									else
									{
										// between 60 and 3599 seconds
										voicePromptsAppendInteger(dispTimeAndDate.tm_min);
										voicePromptsAppendPrompt(PROMPT_MINUTES);

										voicePromptsAppendInteger(dispTimeAndDate.tm_sec);
										voicePromptsAppendPrompt(PROMPT_SECONDS);
									}
								}
								else
								{
									voicePromptsAppendInteger(displayedPassTimeDiff);
									voicePromptsAppendPrompt(PROMPT_SECONDS);
								}

								voicePromptsAppendLanguageString(currentLanguage->maximum);
								snprintf(buffer, SCREEN_LINE_BUFFER_SIZE,"%d%c", satelliteGetMaximumElevation(currentActiveSatellite, currentActiveSatellite->predictions.selectedPassNumber), 176);
								voicePromptsAppendString(buffer);
							}
						}
						else
						{
							startTime = uiDataGlobal.dateTimeSecs;
							snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s:%03d%c", currentLanguage->azimuth, currentSatelliteResults.azimuthAsInteger, 176);
							displayPrintAtDoubleHeight(4, 6, buffer, FONT_SIZE_3, dblHeight);

							if (announceVP)
							{
								voicePromptsAppendLanguageString(currentLanguage->azimuth);
								snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%3d%c", currentSatelliteResults.azimuthAsInteger, 176);
								voicePromptsAppendString(buffer);
							}

							snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s:%02u%c", currentLanguage->elevation, currentSatelliteResults.elevationAsInteger, 176);
							displayPrintAtDoubleHeight(4, (DISPLAY_SIZE_Y - FONT_SIZE_3_HEIGHT) - 4 - (dblHeight ? (FONT_SIZE_3_HEIGHT) : 0), buffer, FONT_SIZE_3, dblHeight);

							if (announceVP)
							{
								voicePromptsAppendLanguageString(currentLanguage->elevation);
								snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2d%c", currentSatelliteResults.elevationAsInteger, 176);
								voicePromptsAppendString(buffer);
							}
						}

						for(uint32_t t = startTime; t < displayedPredictionPass->satelliteLOS; t += 30)
						{
							satelliteCalculateForDateTimeSecs(currentActiveSatellite, t, &results, SATELLITE_PREDICTION_LEVEL_TIME_EL_AND_AZ);
							az = deg2rad(results.azimuthAsInteger);
							elFactor = (1 - (fabs(results.elevationAsInteger) / 90)) * MAX_RADIUS;
							s = sin(az);
							c = cos(az);
							x = POLAR_GRAPHICS_X_OFFSET + (DISPLAY_SIZE_X / 2) + (s * elFactor);
							y = (DISPLAY_SIZE_Y / 2) - (c * elFactor);// NOTE... Subtract value from Y center - for North at top of screen

							if (t == startTime)
							{
								// Postpone satellite spot drawing, to avoid the path drawn on top of it
								satX = (int16_t)x;
								satY = (int16_t)y;
							}
							else
							{
								displayDrawLine((int16_t)lastX, (int16_t)lastY, (int16_t)x, (int16_t)y, true);
							}

							lastX = x;
							lastY = y;
						}

						if ((satX != INT16_MIN) && (satY != INT16_MIN))
						{
							displayThemeApply(THEME_ITEM_FG_SATELLITE_COLOUR, THEME_ITEM_BG);
							displayFillCircle(satX, satY, (DOT_RADIUS + 1), true);
							displayThemeResetToDefault();
						}
					}

					const uint32_t S_METER_BAR_WIDTH = 8;
					// draw S meter with range S0 to S9.
					int rssi = MIN(MAX(0, trxGetRSSIdBm(RADIO_DEVICE_PRIMARY) - SMETER_S0), (SMETER_S9 - SMETER_S0));

					rssi = (rssi * DISPLAY_SIZE_Y) / (SMETER_S9 - SMETER_S0);

					displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG);
					displayFillRect(DISPLAY_SIZE_X - S_METER_BAR_WIDTH, 0                     , S_METER_BAR_WIDTH, DISPLAY_SIZE_Y - rssi  , true);
					displayFillRect(DISPLAY_SIZE_X - S_METER_BAR_WIDTH, DISPLAY_SIZE_Y - rssi , S_METER_BAR_WIDTH, rssi                   , false);
					displayThemeResetToDefault();

					menuSatelliteScreenNextUpdateTime = (ev->time + 250U);
				}
				else
				{
					char buf[SCREEN_LINE_BUFFER_SIZE];

					displayClearBuf();
					displayPrintCentered(4, currentActiveSatellite->name, FONT_SIZE_3);
					snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%s: %s", currentLanguage->pass, currentLanguage->none);
					displayPrintCenteredDoubleHeight((DISPLAY_SIZE_Y / 2) + 4, buf, FONT_SIZE_3, dblHeight);

					if (announceVP)
					{
						voicePromptsAppendString(currentActiveSatellite->name);
						voicePromptsAppendPrompt(PROMPT_SILENCE);
						voicePromptsAppendLanguageString(currentLanguage->pass);
						voicePromptsAppendLanguageString(currentLanguage->none);
					}

					menuSatelliteScreenNextUpdateTime = 0;// don't update again
				}

				if (announceVP)
				{
					voicePromptsPlay();
				}

				displayRender();
			}
			break;

			case SATELLITE_SCREEN_SELECTED_SATELLITE_PREDICTION:
			{
				satellitePass_t *displayedPredictionPass  = &currentActiveSatellite->predictions.passes[currentActiveSatellite->predictions.selectedPassNumber];

				displayClearBuf();
				voicePromptsInit();

				displayPrintCenteredDoubleHeight(4, currentActiveSatellite->name, FONT_SIZE_3, dblHeight);

				if (currentActiveSatellite->predictions.numPasses > 0)
				{
					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s %u / %u", currentLanguage->pass, (currentActiveSatellite->predictions.selectedPassNumber + 1), currentActiveSatellite->predictions.numPasses);
					displayPrintCenteredDoubleHeight((DISPLAY_SIZE_Y / 4) + 4 + (dblHeight ? (FONT_SIZE_3_HEIGHT / 3) : 0), buffer, FONT_SIZE_2, dblHeight);

					if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
					{
						voicePromptsAppendString(currentActiveSatellite->name);
						voicePromptsAppendLanguageString(currentLanguage->pass);
						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%u", (currentActiveSatellite->predictions.selectedPassNumber + 1));
						voicePromptsAppendString(buffer);
					}
				}

				if (displayedPredictionPass->valid == PREDICTION_RESULT_OK)
				{
					time_t_custom AOS =  displayedPredictionPass->satelliteAOS + ((nonVolatileSettings.timezone & 0x80) ? ((nonVolatileSettings.timezone & 0x7F) - 64) * (15 * 60) : 0);

					struct tm passDateTime;
					gmtime_r_Custom(&AOS, &passDateTime);
					char buffer[SCREEN_LINE_BUFFER_SIZE];

					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%02u:%02u:%02u %s", passDateTime.tm_hour, passDateTime.tm_min, passDateTime.tm_sec, ((nonVolatileSettings.timezone & 0x80) ? "" : "UTC"));
					displayPrintCenteredDoubleHeight((DISPLAY_SIZE_Y / 2) + 4, buffer, FONT_SIZE_2, dblHeight);

					if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
					{
						voicePromptsAppendLanguageString(currentLanguage->time);
						voicePromptsAppendString(buffer);
					}

					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s:%2d%c %3u:%02us", currentLanguage->elevation, satelliteGetMaximumElevation(currentActiveSatellite, currentActiveSatellite->predictions.selectedPassNumber), 176,
							( displayedPredictionPass->satellitePassDuration / 60), (displayedPredictionPass->satellitePassDuration % 60)) ;
					displayPrintCenteredDoubleHeight(((DISPLAY_SIZE_Y * 3) / 4), buffer, FONT_SIZE_2, dblHeight);

					if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
					{
						voicePromptsAppendLanguageString(currentLanguage->maximum);

						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2d%c",  satelliteGetMaximumElevation(currentActiveSatellite, currentActiveSatellite->predictions.selectedPassNumber), 176);
						voicePromptsAppendString(buffer);

						voicePromptsAppendPrompt(PROMPT_DURATION);
						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%u", ( displayedPredictionPass->satellitePassDuration / 60)) ;
						voicePromptsAppendString(buffer);
						voicePromptsAppendLanguageString(currentLanguage->minutes);

						snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%u", (displayedPredictionPass->satellitePassDuration % 60)) ;
						voicePromptsAppendString(buffer);
						voicePromptsAppendLanguageString(currentLanguage->seconds);

					}
				}

				if ((displayedPredictionPass->valid == PREDICTION_RESULT_LIMIT) && (currentActiveSatellite->predictions.numPasses == 0))
				{
					displayPrintCenteredDoubleHeight((DISPLAY_SIZE_Y / 2) + 4 - (dblHeight ? (FONT_SIZE_3_HEIGHT / 2) : 0), currentLanguage->list_empty, FONT_SIZE_3, dblHeight);

					voicePromptsAppendString(currentActiveSatellite->name);
					voicePromptsAppendPrompt(PROMPT_SILENCE);
					voicePromptsAppendLanguageString(currentLanguage->list_empty);
				}

				if (announceVP)
				{
					voicePromptsPlay();
				}

				menuSatelliteScreenNextUpdateTime = 0;// Don't do time based update
				displayRender();
			}
			break;

			case SATELLITE_SCREEN_ALL_PREDICTIONS_LIST:
				{
					time_t_custom passTime;
					satelliteData_t *foundSat = NULL;
					int foundPassNumber;
					satelliteData_t *seatchingSat;
					time_t_custom AOS;
					uint32_t pass;
					int numSatellitesFound = 0;
					int totalPredictions = 0;
					int foundSatelliteIndex = -1;

					predictionsListNumSatellitePassesDisplayed = 0;
					predictionsListSelectedSatellite = 0;

					displayClearBuf();

					for(int i = 0; i< numSatellitesLoaded; i++)
					{
						satelliteDataNative[i].predictions.listDisplayPassSearchStartIndex = 0;
						totalPredictions += satelliteDataNative[i].predictions.numPasses;
					}

					while((predictionsListNumSatellitePassesDisplayed < NUM_PASSES_TO_DISPLAY_ON_LIST_SCREEN) && (numSatellitesFound < totalPredictions))
					{
						foundPassNumber = -1;
						passTime = 0xFFFFFFFF;// highest possible number
						for(int sat = 0; sat < numSatellitesLoaded; sat++)
						{
							seatchingSat = &satelliteDataNative[sat];

							pass = seatchingSat->predictions.listDisplayPassSearchStartIndex;

							if(seatchingSat->predictions.passes[pass].valid == PREDICTION_RESULT_OK)
							{
								AOS = seatchingSat->predictions.passes[pass].satelliteAOS;
								if (AOS < passTime)
								{
									passTime = AOS;
									foundSat = seatchingSat;
									foundSatelliteIndex = sat;
									foundPassNumber = pass;
								}
							}
						}
						if ((foundPassNumber >= 0) && (foundSat != NULL))
						{
							foundSat->predictions.listDisplayPassSearchStartIndex = (foundPassNumber + 1);// last foundPass must be for the foundSatellite

							if (numSatellitesFound >= currentlyDisplayedListPosition)
							{
								char passTimeBuffer[SCREEN_LINE_BUFFER_SIZE];

								AOS = foundSat->predictions.passes[foundPassNumber].satelliteAOS +  ((nonVolatileSettings.timezone & 0x80) ? ((nonVolatileSettings.timezone & 0x7F) - 64) * (15 * 60) : 0);
								struct tm passDateTime;
								gmtime_r_Custom(&AOS, &passDateTime);

								displayPrintCentered(6 + (20 * predictionsListNumSatellitePassesDisplayed), foundSat->name, FONT_SIZE_2);

								snprintf(passTimeBuffer, SCREEN_LINE_BUFFER_SIZE, "%02u:%02u:%02u%s", passDateTime.tm_hour, passDateTime.tm_min, passDateTime.tm_sec, ((nonVolatileSettings.timezone & 0x80) ? "" : "UTC"));
								snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s %02d%c", passTimeBuffer, satelliteGetMaximumElevation(foundSat, foundPassNumber), 176);
								displayPrintCentered(6 + (20 * predictionsListNumSatellitePassesDisplayed) + 8, buffer, FONT_SIZE_2);

								if ((foundPassNumber == 0) && foundSat->predictions.isVisible)
								{
									uint32_t yPos = 6 + (20 * predictionsListNumSatellitePassesDisplayed);
									displayThemeApply(THEME_ITEM_FG_SATELLITE_COLOUR, THEME_ITEM_BG);
									displayFillRect((DISPLAY_SIZE_X - (DISPLAY_X_POS_MENU_OFFSET * 2) - 6), yPos, 4, 16, false);
									displayThemeResetToDefault();
								}

								if (predictionsListNumSatellitePassesDisplayed == 0)
								{
									displayDrawRect(2 + DISPLAY_X_POS_MENU_OFFSET, 4, (DISPLAY_SIZE_X - (DISPLAY_X_POS_MENU_OFFSET * 2) - 4), 20, true);

									if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
									{
										voicePromptsInit();
										voicePromptsAppendString(foundSat->name);
										voicePromptsAppendLanguageString(currentLanguage->time);
										voicePromptsAppendString(passTimeBuffer);
										voicePromptsAppendLanguageString(currentLanguage->maximum);
										snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2d%c", satelliteGetMaximumElevation(foundSat, foundPassNumber), 176);
										voicePromptsAppendString(buffer);
										if (announceVP)
										{
											voicePromptsPlay();
										}
									}

									foundSat->predictions.selectedPassNumber = foundPassNumber;
									predictionsListSelectedSatellite = foundSatelliteIndex;
									//selectSatellite(predictionsListSelectedSatellite);
								}

								predictionsListNumSatellitePassesDisplayed++;
							}
							numSatellitesFound++;
						}
					}
					menuSatelliteScreenNextUpdateTime = 0;// Don't do time based update
					displayRender();
				}
				break;

			default:
				break;
		}
#endif

		hasRecalculated = false;
	}
}

static void handleEvent(uiEvent_t *ev)
{
	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		hasRecalculated = true; // Force full redraw
		updateScreen(ev, false, false);
		return;
	}

	if (displayMode == SATELLITE_SCREEN_SELECTED_SATELLITE)
	{
		bool needsUpdate = false;

		if (KEYCHECK_SHORTUP(ev->keys, KEY_1))
		{
			currentSatelliteFreqIndex = SATELLITE_VOICE_FREQ;
			needsUpdate = true;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_2))
		{
			currentSatelliteFreqIndex = SATELLITE_APRS_FREQ;
			needsUpdate = true;
		}
#if !defined(SATELLITE_UI_ENABLED)
		// R148-FIX3: з новим екраном набору 3 («CW Rx») нема -- клавіша 3 нічого не перемикає (дані набору в кодплузі просто не використовуються)
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_3))
		{
			currentSatelliteFreqIndex = SATELLITE_OTHER_FREQ;
			needsUpdate = true;
		}
#endif

		if (needsUpdate)
		{
#if defined(ENABLE_SAT_TONE_SYNC)
			// R66D: набір змінено -- тон передачі за новим набором (раніше лишався від набору на момент вибору супутника)
			currentChannelData->txTone = satelliteTxToneFor(currentActiveSatellite, SAT_FREQ_SET);
			satToneNoneIfZero();
#endif
			hasRecalculated = true; // Need to set this otherwise the SATELLITE_SCREEN_SELECTED_SATELLITE does not immediately redraw
			nextCalculationTime = 0U; // Need to re-calculate immediately, as QRG has changed.
			updateScreen(ev, false, true);
			return;
		}
	}

	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		if (displayMode == SATELLITE_SCREEN_ALL_PREDICTIONS_LIST)
		{
			menuSystemPopPreviousMenu();
		}
		else
		{
			displayMode = SATELLITE_SCREEN_ALL_PREDICTIONS_LIST;
			voicePromptsInit();
			updateScreen(ev, false, true);
		}
	}

	if (!hasSatelliteKeps)
	{
		return;
	}

	if (ev->keys.event & KEY_MOD_PRESS)
	{
		// Cancels currently beeping alarm
		if ((uiDataGlobal.SatelliteAndAlarmData.alarmType == ALARM_TYPE_SATELLITE) &&
				(uiDataGlobal.dateTimeSecs >= uiDataGlobal.SatelliteAndAlarmData.alarmTime))
		{
			uiDataGlobal.SatelliteAndAlarmData.alarmType = ALARM_TYPE_NONE;
		}
	}

	if (ev->keys.event & KEY_MOD_PRESS)
	{
		switch(ev->keys.key)
		{
			case KEY_GREEN:
			{
				uint32_t alarmTime;

				// Cancels ongoing alarm
				if ((uiDataGlobal.SatelliteAndAlarmData.alarmType == ALARM_TYPE_SATELLITE) &&
						(uiDataGlobal.dateTimeSecs < uiDataGlobal.SatelliteAndAlarmData.alarmTime))
				{
					uiDataGlobal.SatelliteAndAlarmData.alarmType = ALARM_TYPE_NONE;
					nextKeyBeepMelody = (int16_t *)MELODY_QUICKKEYS_CLEAR_ACK_BEEP;
					return;
				}

				if (displayMode == SATELLITE_SCREEN_ALL_PREDICTIONS_LIST)
				{
					selectSatellite(predictionsListSelectedSatellite);

					alarmTime = currentActiveSatellite->predictions.passes[currentActiveSatellite->predictions.selectedPassNumber].satelliteAOS - ALARM_OFFSET_SECS;

					if (!(BUTTONCHECK_DOWN(ev, BUTTON_SK2) && (currentActiveSatellite->predictions.isVisible || uiDataGlobal.dateTimeSecs >= alarmTime)))
					{
						displayMode = SATELLITE_SCREEN_SELECTED_SATELLITE_POLAR;//SATELLITE_SCREEN_SELECTED_SATELLITE;
						updateScreen(ev, true, true);
					}
				}

				if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
				{
					alarmTime = currentActiveSatellite->predictions.passes[currentActiveSatellite->predictions.selectedPassNumber].satelliteAOS - ALARM_OFFSET_SECS;

					if (!(currentActiveSatellite->predictions.isVisible || uiDataGlobal.dateTimeSecs >= alarmTime))
					{
						uiDataGlobal.SatelliteAndAlarmData.alarmTime = currentActiveSatellite->predictions.passes[currentActiveSatellite->predictions.selectedPassNumber].satelliteAOS - ALARM_OFFSET_SECS;
						uiDataGlobal.SatelliteAndAlarmData.alarmType = ALARM_TYPE_SATELLITE;
#if defined(PLATFORM_MD9600)
						nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;
#else
						powerOffFinalStage(true, false);
#endif
					}
					else
					{
						nextKeyBeepMelody = (int16_t *)MELODY_ERROR_BEEP;
					}
				}
				break;
			}

			case KEY_RIGHT:
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
			case KEY_ROTARY_INCREMENT:
#endif
				if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
				{
					if (increasePowerLevel(false))
					{
						headerRowIsDirty = true;
					}
					uiNotificationShow(NOTIFICATION_TYPE_POWER, NOTIFICATION_ID_POWER, 1000, NULL, true);
				}
				else
				{
					switch(displayMode)
					{
						case SATELLITE_SCREEN_SELECTED_SATELLITE_PREDICTION:
							if ((currentActiveSatellite->predictions.numPasses > 0) &&
									(currentActiveSatellite->predictions.selectedPassNumber < (currentActiveSatellite->predictions.numPasses - 1)))
							{
								currentActiveSatellite->predictions.selectedPassNumber++;
								updateScreen(ev, true, true);
							}
							break;
						default:
							// more squelch
							if(currentChannelData->sql == 0) //If we were using default squelch level
							{
								currentChannelData->sql = nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]];//start the adjustment from that point.
							}

							if (currentChannelData->sql < CODEPLUG_MAX_VARIABLE_SQUELCH)
							{
								currentChannelData->sql++;
							}

							announceItem(PROMPT_SQUENCE_SQUELCH, PROMPT_THRESHOLD_3);

							uiNotificationShow(NOTIFICATION_TYPE_SQUELCH, NOTIFICATION_ID_SQUELCH, 1000, NULL, true);
						break;
					}
				}
				break;

			case KEY_LEFT:
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
			case KEY_ROTARY_DECREMENT:
#endif
				if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
				{
					if (decreasePowerLevel())
					{
						headerRowIsDirty = true;
					}
					uiNotificationShow(NOTIFICATION_TYPE_POWER, NOTIFICATION_ID_POWER, 1000, NULL, true);
				}
				else
				{
					switch(displayMode)
					{
					case SATELLITE_SCREEN_SELECTED_SATELLITE_PREDICTION:
						if (currentActiveSatellite->predictions.selectedPassNumber > 0)
						{
							currentActiveSatellite->predictions.selectedPassNumber--;
							updateScreen(ev, false, true);
						}
						break;
					default:
						// less squelch
						if(currentChannelData->sql == 0) //If we were using default squelch level
						{
							currentChannelData->sql = nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]];//start the adjustment from that point.
						}

						if (currentChannelData->sql > CODEPLUG_MIN_VARIABLE_SQUELCH)
						{
							currentChannelData->sql--;
						}

						announceItem(PROMPT_SQUENCE_SQUELCH,PROMPT_THRESHOLD_3);

						uiNotificationShow(NOTIFICATION_TYPE_SQUELCH, NOTIFICATION_ID_SQUELCH, 1000, NULL, true);
						break;
					}
				}
				break;

			case KEY_UP:
				if (displayMode == SATELLITE_SCREEN_ALL_PREDICTIONS_LIST)
				{
					if (currentlyDisplayedListPosition > 0)
					{
						currentlyDisplayedListPosition--;
						updateScreen(ev, true, true);
					}
				}
				else
				{
					if (!BUTTONCHECK_DOWN(ev, BUTTON_SK2))
					{
						displayMode--;
						if (displayMode == SATELLITE_SCREEN_ALL_PREDICTIONS_LIST)
						{
							displayMode = NUM_SATELLITE_SCREEN_ITEMS - 1;
						}
						voicePromptsInit();
					}
					else
					{
						uint32_t newSatIndex = uiDataGlobal.SatelliteAndAlarmData.currentSatellite - 1;
						newSatIndex %= numSatellitesLoaded;
						selectSatellite(newSatIndex);
					}

					nextCalculationTime = (ev->time - 1);// force recalculation
					updateScreen(ev, false, true);
				}
				break;

			case KEY_DOWN:
				if (displayMode ==SATELLITE_SCREEN_ALL_PREDICTIONS_LIST)
				{
					if (predictionsListNumSatellitePassesDisplayed > 1)
					{
						currentlyDisplayedListPosition++;
						updateScreen(ev, true, true);
					}
				}
				else
				{
					if (!BUTTONCHECK_DOWN(ev, BUTTON_SK2))
					{
						displayMode++;
						if (displayMode == NUM_SATELLITE_SCREEN_ITEMS)
						{
							displayMode = SATELLITE_SCREEN_SELECTED_SATELLITE;
						}
						voicePromptsInit();
					}
					else
					{
						uint32_t newSatIndex = uiDataGlobal.SatelliteAndAlarmData.currentSatellite + 1;
						newSatIndex %= numSatellitesLoaded;
						selectSatellite(newSatIndex);
					}
					nextCalculationTime = (ev->time - 1);// force recalculation
					updateScreen(ev, false, true);
				}

				break;

			case KEY_HASH:
			{
				satellitePass_t *pass;
				uint32_t newSatIndex = uiDataGlobal.SatelliteAndAlarmData.currentSatellite;

				for(int i = 0; i < (numSatellitesLoaded - 1); i++)
				{
					newSatIndex++;
					newSatIndex %= numSatellitesLoaded;

					pass = &satelliteDataNative[newSatIndex].predictions.passes[0];
					if ((pass->valid == PREDICTION_RESULT_OK) &&
						(pass->satelliteAOS  <= uiDataGlobal.dateTimeSecs) &&
						(pass->satelliteLOS  >= uiDataGlobal.dateTimeSecs))
					{
						selectSatellite(newSatIndex);
						updateScreen(ev, true, true);
						break;
					}
				}
			}
				break;
				/*
				 * Testing only. Move time forward 30 minutes
			case KEY_STAR:
				uiDataGlobal.dateTimeSecs += 1800;
				break;
				*/
		}
	}
#if ! (defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380))
	// set as KEY_RIGHT on some platforms (but longdown is not possible on MD380/MD-UV380)
	else if (KEYCHECK_LONGDOWN(ev->keys, KEY_INCREASE)
			&& BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		// Long press allows the 5W+ power setting to be selected immediately
		if (increasePowerLevel(true))
		{
			headerRowIsDirty = true;
		}
	}
#endif

	if (ev->events & FUNCTION_EVENT)
	{
		if (QUICKKEY_TYPE(ev->function) == QUICKKEY_MENU)
		{
			displayMode = QUICKKEY_ENTRYID(ev->function);

			updateScreen(ev, true, true);
			return;
		}
		else if (ev->function == FUNC_REDRAW)
		{
			updateScreen(ev, false, false);
		}
	}

	if (ev->events & BUTTON_EVENT)
	{
		if (BUTTONCHECK_DOWN(ev, BUTTON_SK1))
		{
			if (voicePromptsIsPlaying())
			{
				voicePromptsTerminate();
			}
			else
			{
				if ((displayMode == SATELLITE_SCREEN_SELECTED_SATELLITE) || (displayMode ==  SATELLITE_SCREEN_SELECTED_SATELLITE_POLAR))
				{
					voicePromptsInit();
					updateScreen(ev, true, true);
					return;
				}
				else
				{
					voicePromptsPlay();
				}
			}
		}
	}

	if (KEYCHECK_SHORTUP_NUMBER(ev->keys) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2)))
	{
		saveQuickkeyMenuIndex(ev->keys.key, menuSystemGetCurrentMenuNumber(), displayMode, 0);
	}
}

static bool findSelectedPass = false;
static uint32_t selectedPassAOS = 0;
static bool calculatePredictionsForSatelliteIndex(int satelliteIndex)
{
	satelliteResults_t results;
	satelliteData_t * satellite = &satelliteDataNative[satelliteIndex];

	if ((uiDataGlobal.dateTimeSecs >= satellite->predictions.passes[0].satelliteAOS) && (uiDataGlobal.dateTimeSecs <= satellite->predictions.passes[0].satelliteLOS))
	{
		if ((displayMode == SATELLITE_SCREEN_ALL_PREDICTIONS_LIST) && (satellite->predictions.isVisible == false))
		{
			menuSatelliteScreenNextUpdateTime = 1U;
		}
		satellite->predictions.isVisible = true;
	}
	else
	{
		if ((displayMode == SATELLITE_SCREEN_ALL_PREDICTIONS_LIST) && satellite->predictions.isVisible)
		{
			menuSatelliteScreenNextUpdateTime = 1U;
		}
		satellite->predictions.isVisible = false;
	}

#if defined(ENABLE_SAT_MIN_ELEVATION)
	// R147: у супутника не було жодного прольоту від 10° -- перебудова нижче (лише при numPasses > 0) його не візьме, тож пробуємо знову за годину.
	// Лише у фоновому обході (усі вже пораховані) і лише для завантажених. Час повтору лежить у satellitePassDuration (AOS і LOS нульові: «не видно»).
	if ((numTotalSatellitesPredicted == numSatellitesLoaded) && (satelliteIndex < numSatellitesLoaded) && (satellite->predictions.numPasses == 0) &&
			(satellite->predictions.passes[0].valid == PREDICTION_RESULT_LIMIT) && (uiDataGlobal.dateTimeSecs > satellite->predictions.passes[0].satellitePassDuration))
	{
		memset(&satellite->predictions.passes[0], 0x00, sizeof(satellitePass_t));
		satellite->predictions.isPredicting = true;
		numTotalSatellitesPredicted--;
		currentlyDisplayedListPosition = 0;
		lowPassLOS = 0;
	}
#endif

	// Force rebuilding of the prediction if the the time is after the LOS of the first predicted pass
	if ((satellite->predictions.numPasses > 0) && (uiDataGlobal.dateTimeSecs > satellite->predictions.passes[0].satelliteLOS) && !satellite->predictions.isPredicting)
	{
		findSelectedPass = false;
		if (satellite->predictions.selectedPassNumber != 0)
		{
			selectedPassAOS = satellite->predictions.passes[satellite->predictions.selectedPassNumber].satelliteAOS;
			if (selectedPassAOS >= uiDataGlobal.dateTimeSecs)
			{
				findSelectedPass = true;
			}
		}

		// find passes which are in the past
		int passNum;
		for(passNum=0; passNum<satellite->predictions.numPasses; passNum++)
		{
			if (!(uiDataGlobal.dateTimeSecs > satellite->predictions.passes[passNum].satelliteLOS))
			{
				break;
			}
		}
		int numPassesToMove = satellite->predictions.numPasses - passNum;
		memcpy(&satellite->predictions.passes[0], &satellite->predictions.passes[passNum],  numPassesToMove * sizeof(satellitePass_t));

		int numPassesToClear = NUM_SATELLITE_PREDICTIONS - numPassesToMove;
		memset(&satellite->predictions.passes[numPassesToMove], 0x00, (numPassesToClear) * sizeof(satellitePass_t));// clear all predictions for this satellite

		satellite->predictions.numPasses = numPassesToMove;
		satellite->predictions.numPassBeingPredicted = numPassesToMove;
		satellite->predictions.listDisplayPassSearchStartIndex = 0;
		satellite->predictions.selectedPassNumber = 0;
		satellite->predictions.isPredicting = true;
		satellite->predictions.isVisible = false;


		//memset(&satellite->predictions, 0x00, sizeof(satellitePredictions_t));// clear all predictions for this satellite
		//satellite->predictions.numPassBeingPredicted = 0;
		satellite->predictions.isPredicting = true;
		numTotalSatellitesPredicted--;
		currentlyDisplayedListPosition = 0;// Reset the list position, as there may be less satellites after the passes for this satellite are re-calculated
#if defined(ENABLE_SAT_MIN_ELEVATION)
		lowPassLOS = 0;// R147: перебудова цього супутника починається з чистого стану
#endif
	}

	if (satellite->predictions.passes[satellite->predictions.numPassBeingPredicted].valid == PREDICTION_RESULT_NONE)
	{
		time_t_custom predictionStartTime;

		if ((satellite->predictions.numPassBeingPredicted == 0) && (currentPrediction.state == PREDICTION_STATE_NONE))
		{
			satelliteCalculateForDateTimeSecs(satellite, uiDataGlobal.dateTimeSecs, &results, SATELLITE_PREDICTION_LEVEL_TIME_AND_ELEVATION_ONLY);

			if (results.elevation < 0)
			{
				predictionStartTime = uiDataGlobal.dateTimeSecs;
			}
			else
			{
				predictionStartTime = uiDataGlobal.dateTimeSecs - (30 * 60);// If satellite is currently visible. Change prediction start back  30 mins
			}
		}
		else
		{
			predictionStartTime = satellite->predictions.passes[satellite->predictions.numPassBeingPredicted - 1].satelliteAOS +
				satellite->predictions.passes[satellite->predictions.numPassBeingPredicted - 1].satellitePassDuration + 30 * 60;// 30 minutes after the last pass
		}

#if defined(ENABLE_SAT_MIN_ELEVATION)
		if ((lowPassLOS != 0) && (predictionStartTime < (lowPassLOS + 30 * 60)))
		{
			predictionStartTime = lowPassLOS + 30 * 60;// R147: відкинутий проліт не збережено -- шукати після нього
		}
#endif

		if ((currentPrediction.state == PREDICTION_STATE_NONE))
		{
			currentPrediction.state = PREDICTION_STATE_INIT_AOS;// Start the prediction
		}

		if (!satellitePredictNextPassFromDateTimeSecs(&currentPrediction, satellite, predictionStartTime, (uiDataGlobal.dateTimeSecs + (24 * 60 * 60)), 500,  &satellite->predictions.passes[satellite->predictions.numPassBeingPredicted]))
		{
			satellite->predictions.passes[satellite->predictions.numPassBeingPredicted].valid = PREDICTION_RESULT_NONE;
		}

		switch(currentPrediction.state)
		{
			case PREDICTION_STATE_COMPLETE:
				if (satellite->predictions.passes[satellite->predictions.numPassBeingPredicted].satelliteAOS != 0)
				{
#if defined(ENABLE_SAT_MIN_ELEVATION)
					// R147: низький проліт не зберігається (numPasses і numPassBeingPredicted не міняються, valid = NONE)
					if ((int16_t)satelliteGetMaximumElevation(satellite, satellite->predictions.numPassBeingPredicted) < SATELLITE_MIN_PASS_ELEVATION)
					{
						lowPassLOS = satellite->predictions.passes[satellite->predictions.numPassBeingPredicted].satelliteLOS;
						memset(&satellite->predictions.passes[satellite->predictions.numPassBeingPredicted], 0x00, sizeof(satellitePass_t));
						currentPrediction.state = PREDICTION_STATE_NONE;
						break;
					}
#endif

					satellite->predictions.passes[satellite->predictions.numPassBeingPredicted].valid = PREDICTION_RESULT_OK;
					satellite->predictions.numPasses++;
					if (satellite->predictions.numPasses < (NUM_SATELLITE_PREDICTIONS - 1))
					{
						if (findSelectedPass && (selectedPassAOS == satellite->predictions.passes[satellite->predictions.numPassBeingPredicted].satelliteAOS))
						{
							satellite->predictions.selectedPassNumber = satellite->predictions.numPassBeingPredicted;
							findSelectedPass = false;
						}
						satellite->predictions.numPassBeingPredicted++;
					}
					else
					{
						satellite->predictions.numPasses--;// hack
						satellite->predictions.passes[satellite->predictions.numPassBeingPredicted].valid = PREDICTION_RESULT_LIMIT;
						currentPrediction.state = PREDICTION_STATE_NONE;// Start the prediction
						satellite->predictions.isPredicting = false;
#if defined(ENABLE_SAT_MIN_ELEVATION)
						lowPassLOS = 0;
#endif
					}
				}
				currentPrediction.state = PREDICTION_STATE_NONE;// Start the prediction
				break;

			case PREDICTION_STATE_ITERATION_LIMIT:
				// Do something. There has been a problem while computing the predictions
			case PREDICTION_STATE_LIMIT:
				satellite->predictions.passes[satellite->predictions.numPassBeingPredicted].valid = PREDICTION_RESULT_LIMIT;
				currentPrediction.state = PREDICTION_STATE_NONE;// Start the prediction
				satellite->predictions.isPredicting = false;
#if defined(ENABLE_SAT_MIN_ELEVATION)
				lowPassLOS = 0;// R147: супутник пораховано
				if (satellite->predictions.numPasses == 0)
				{
					satellite->predictions.passes[0].satelliteAOS = 0;
					satellite->predictions.passes[0].satelliteLOS = 0;
					satellite->predictions.passes[0].satellitePassDuration = uiDataGlobal.dateTimeSecs + SATELLITE_EMPTY_RETRY_SECS;
				}
#endif
				//clockManagerSetRunMode(kAPP_PowerModeRun, CLOCK_MANAGER_SPEED_RUN);
				findSelectedPass = false;
				return true;
				break;
			case PREDICTION_STATE_NONE:
			case PREDICTION_STATE_INIT_AOS:
			case PREDICTION_STATE_FIND_AOS:
			case PREDICTION_STATE_INIT_LOS:
			case PREDICTION_STATE_FIND_LOS:
				satellite->predictions.passes[satellite->predictions.numPassBeingPredicted].valid = PREDICTION_RESULT_NONE;// move on to next pass
				return false;
				break;
		}
	}
	return true;
}

static void loadKeps(void)
{
	codeplugSatelliteCuctsomDataUnion_t codeplugKepsData;

	//volatile int s = sizeof(codeplugSatelliteData_t);

	// Обмежене читання: codeplugKepsData -- 2520 байт НА СТЕКУ, а довжину диктує заголовок
	// блока у флеші (codeplug.c:1439). Кодплаг із задовгим блоком TLE трощив би стек.
	hasSatelliteKeps = codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_SATELLITE_TLE,
			(uint8_t *)&codeplugKepsData.data, (int)sizeof codeplugKepsData);
	if (hasSatelliteKeps)
	{
		for(numSatellitesLoaded = 0; numSatellitesLoaded < NUM_SATELLITES; numSatellitesLoaded++)
		{
			if (codeplugKepsData.data[numSatellitesLoaded].TLE_Name[0] != 0)
			{
				satelliteTLE2Native(
						codeplugKepsData.data[numSatellitesLoaded].TLE_Name,
						codeplugKepsData.data[numSatellitesLoaded].TLE_Line1,
						codeplugKepsData.data[numSatellitesLoaded].TLE_Line2, &satelliteDataNative[numSatellitesLoaded]) ;

						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_VOICE_FREQ].rxFreq = codeplugKepsData.data[numSatellitesLoaded].rxFreq1;
						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_VOICE_FREQ].txFreq = codeplugKepsData.data[numSatellitesLoaded].txFreq1;
						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_VOICE_FREQ].txCTCSS = codeplugKepsData.data[numSatellitesLoaded].txCTCSS1;
						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_VOICE_FREQ].armCTCSS = codeplugKepsData.data[numSatellitesLoaded].armCTCSS1;

						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_APRS_FREQ].rxFreq = codeplugKepsData.data[numSatellitesLoaded].rxFreq2;
						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_APRS_FREQ].txFreq = codeplugKepsData.data[numSatellitesLoaded].txFreq2;
						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_APRS_FREQ].txCTCSS = 0;//codeplugKepsData.data[numSatellitesLoaded].txCTCSS1;
						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_APRS_FREQ].armCTCSS = 0;//codeplugKepsData.data[numSatellitesLoaded].armCTCSS1;

						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_OTHER_FREQ].rxFreq = codeplugKepsData.data[numSatellitesLoaded].rxFreq3;
						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_OTHER_FREQ].txFreq = codeplugKepsData.data[numSatellitesLoaded].txFreq3;
						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_OTHER_FREQ].txCTCSS = 0;//codeplugKepsData.data[numSatellitesLoaded].txCTCSS1;
						satelliteDataNative[numSatellitesLoaded].freqs[SATELLITE_OTHER_FREQ].armCTCSS = 0;//codeplugKepsData.data[numSatellitesLoaded].armCTCSS1;
						memcpy(satelliteDataNative[numSatellitesLoaded].AdditionalData, codeplugKepsData.data[numSatellitesLoaded].AdditionalData, ADDITION_DATA_SIZE);

						memset(&satelliteDataNative[numSatellitesLoaded].predictions, 0x00, sizeof(satellitePredictions_t));
			}
			else
			{
				break;
			}
		}
	}
}

void menuSatelliteScreenClearPredictions(bool reloadKeps)
{
	numTotalSatellitesPredicted = 0;
	currentlyDisplayedListPosition = 0; //reset the list display position if the predictions have been cleared.
#if defined(ENABLE_SAT_MIN_ELEVATION)
	lowPassLOS = 0;
#endif

	for(int s = 0; s < NUM_SATELLITES; s++)
	{
		memset(&satelliteDataNative[s].predictions, 0x00, sizeof(satellitePredictions_t));
	}

	if (reloadKeps)
	{
		loadKeps();
	}

	currentActiveSatellite = &satelliteDataNative[0];

	uiDataGlobal.SatelliteAndAlarmData.alarmType = ALARM_TYPE_NONE;
}

static int menuSatelliteFindNextSatellite(void)
{
	uint32_t AOS;
	int foundSatelliteIndex =-1;
	uint32_t passTime = 0xFFFFFFFF;// highest possible number
	satelliteData_t *seatchingSat;

	for(int sat = 0; sat < numSatellitesLoaded; sat++)
	{
		seatchingSat = &satelliteDataNative[sat];

		if(seatchingSat->predictions.passes[0].valid == PREDICTION_RESULT_OK)
		{
			AOS = seatchingSat->predictions.passes[0].satelliteAOS;
			if (AOS < passTime)
			{
				passTime = AOS;
				foundSatelliteIndex = sat;
			}
		}
	}
	return foundSatelliteIndex;
}

static void selectSatellite(uint32_t selectedSatellite)
{
		uiDataGlobal.SatelliteAndAlarmData.currentSatellite = selectedSatellite;
		currentActiveSatellite = &satelliteDataNative[uiDataGlobal.SatelliteAndAlarmData.currentSatellite];
		satelliteVisible = false;// presume initially the new satellite has not been acquired

		calculateActiveSatelliteData(true);

		currentChannelData->txTone = currentActiveSatellite->freqs[currentSatelliteFreqIndex].txCTCSS;
#if defined(ENABLE_SAT_TONE_SYNC)
		satToneNoneIfZero();
#endif
#if defined(SATELLITE_UI_ENABLED)
		// R148-FIX4: тон -- з набору, на якому передача (у режимі клавіші це може бути другий набір)
		currentChannelData->txTone = currentActiveSatellite->freqs[SAT_FREQ_SET].txCTCSS;
#if defined(ENABLE_SAT_TONE_SYNC)
		satToneNoneIfZero();
#endif
#endif

		if (currentChannelData->chMode == RADIO_MODE_NONE)
		{
			currentChannelData->chMode = RADIO_MODE_ANALOG;
			trxSetModeAndBandwidth(currentChannelData->chMode, true);
		}
		hasSelectedSatellite = true;

		aprsBeaconingPrepareSatelliteConfig();

		voicePromptsInit();
}

bool menuSatelliteIsDisplayingHeader(void)
{
	return (displayMode == SATELLITE_SCREEN_SELECTED_SATELLITE);
}

void menuSatelliteTxScreen(uint32_t txTimeSecs)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];

	displayClearBuf();
	uiUtilityRenderHeader(false, false, false);

	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, " %d ", txTimeSecs);
	uiUtilityDisplayInformation(buffer, DISPLAY_INFO_TX_TIMER, -1);

	satelliteCalculateForDateTimeSecs(currentActiveSatellite, uiDataGlobal.dateTimeSecs, &currentSatelliteResults, SATELLITE_PREDICTION_LEVEL_FULL);

	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s:%3d%c %s:%3d%c", currentLanguage->azimuth, currentSatelliteResults.azimuthAsInteger, 176, currentLanguage->elevation, currentSatelliteResults.elevationAsInteger, 176);
	displayPrintCentered(DISPLAY_Y_POS_RX_FREQ + 1, buffer, FONT_SIZE_3);

	int val_before_dp = currentChannelData->txFreq / 100000;
	int val_after_dp = currentChannelData->txFreq - val_before_dp * 100000;
	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE,  "%d.%05d MHz", val_before_dp, val_after_dp);
	displayPrintCentered(DISPLAY_Y_POS_TX_FREQ, buffer, FONT_SIZE_3);

	displayRender();
}

void menuSatelliteSetFullReload(void)
{
	displayMode = SATELLITE_SCREEN_ALL_PREDICTIONS_LIST;
	hasSelectedSatellite = false;
	hasSatelliteKeps = false;
}

static void exitCallback(void *data)
{
	if (displayMode == SATELLITE_SCREEN_ALL_PREDICTIONS_LIST)
	{
		clockManagerSetRunMode(kAPP_PowerModeRun, CLOCK_MANAGER_SPEED_RUN);
	}

	if (menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE)
	{
		currentChannelData = &channelScreenChannelData;
		uiChannelModeLoadChannelData(true, false);
	}
	else
	{
		currentChannelData = &settingsVFOChannel[nonVolatileSettings.currentVFONumber];
		uiVFOModeLoadChannelData(false);
	}

	aprsBeaconingResetTimers();
	displayMode = SATELLITE_SCREEN_ALL_PREDICTIONS_LIST;
}

static void calculateActiveSatelliteData(bool forceFrequencyUpdate)
{
	gmtime_r_Custom(&uiDataGlobal.dateTimeSecs, &timeAndDate);

	satelliteCalculateForDateTimeSecs(currentActiveSatellite, uiDataGlobal.dateTimeSecs, &currentSatelliteResults, SATELLITE_PREDICTION_LEVEL_FULL);

	uint32_t rxF = currentSatelliteResults.freqs[SAT_FREQ_SET].rxFreq / 10;
	uint32_t txF = currentSatelliteResults.freqs[SAT_FREQ_SET].txFreq / 10;
	currentChannelData->txFreq = txF;// Tx freq can be updated immediately
#if defined(ENABLE_SAT_TONE_SYNC)
	currentChannelData->txTone = satelliteTxToneFor(currentActiveSatellite, SAT_FREQ_SET);   // R66D: тон завжди за поточним набором (тік, вибір супутника, клавіші 1/2/3)
	satToneNoneIfZero();
#endif
	// Only update the Rx freq is its off by more than 500Hz,
	// to prevent constant dropout in the Rx caused by the process of changing the frequency of the AT1846S
	// Note value is stored in the channel data a 10Hz resolution hence the / 10
	if (forceFrequencyUpdate || (abs(currentChannelData->rxFreq - rxF) > (500 / 10)))
	{
		currentChannelData->rxFreq = rxF;

		trxSetFrequency(currentChannelData->rxFreq, currentChannelData->txFreq, DMR_MODE_AUTO);

		trxPostponeReadRSSIAndNoise(100);
	}

	// Handle VP for AOS and LOS
	if (currentSatelliteResults.elevation > 0)
	{
		if (!satelliteVisible)
		{
			satelliteVisible = true;// satellite acquired

			voicePromptsInitWithOverride();
			voicePromptsAppendLanguageString(currentLanguage->satellite);
			voicePromptsAppendString(currentActiveSatellite->name);
			voicePromptsAppendLanguageString(currentLanguage->azimuth);

			char buf[16];
			snprintf(buf, 16, "%03d%c", currentSatelliteResults.azimuthAsInteger, 176);
			voicePromptsAppendString(buf);
			voicePromptsPlay();
		}
	}
	else
	{
		if (satelliteVisible)
		{
			satelliteVisible = false;// satellite lost
			voicePromptsInitWithOverride();
			voicePromptsAppendLanguageString(currentLanguage->satellite);
			voicePromptsAppendLanguageString(currentLanguage->off);
			voicePromptsPlay();
		}
	}
	hasRecalculated = true;
}
