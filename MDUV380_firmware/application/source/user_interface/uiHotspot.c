/*
 * Copyright (C) 2019-2025 Roger Clark, VK3KYY / G4KYF
 *                         Daniel Caujolle-Bert, F1RMB
 *
 * Using information from the MMDVM_HS source code by Andy CA6JAU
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

#include "functions/calibration.h"
#include "functions/hotspot.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "hardware/HR-C6000.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "usb/usb_com.h"
#include "functions/rxPowerSaving.h"
#include "user_interface/uiHotspot.h"
#include "interfaces/gps.h"
#if defined(HOTSPOT_YSF_ENABLED)
#include "functions/ysf_modem.h"
#include "functions/ysf_frame.h"
#endif
// R135-HOTSPOT: новий екран і зміна потужності -- лише українська збірка з кольоровим екраном
#if defined(LANGUAGE_BUILD_UKRAINIAN) && defined(HAS_COLOURS)
#define HOTSPOT_UI_R135
#include "user_interface/languages/hotspot_ua.h"
#endif

// Uncomment the following to enable demo screen, access it with function events
//#define DEMO_SCREEN

/*
                                Problems with MD-390 on the same frequency
                                ------------------------------------------

 Using a Dual Hat:
M: 2020-01-07 08:46:23.337 DMR Slot 2, received RF voice header from F1RMB to 5000
M: 2020-01-07 08:46:24.143 DMR Slot 2, received RF end of voice transmission from F1RMB to 5000, 0.7 seconds, BER: 0.4%
M: 2020-01-07 08:46:24.644 DMR Slot 2, RF user 12935424 rejected

 Using OpenHD77 HS
 PC 5000 sent from a GD-77
M: 2020-01-07 09:51:55.467 DMR Slot 2, received RF voice header from F1RMB to 5000
M: 2020-01-07 09:51:56.727 DMR Slot 2, received RF end of voice transmission from F1RMB to 5000, 1.1 seconds, BER: 0.3%
M: 2020-01-07 09:52:00.068 DMR Slot 2, received network voice header from 5000 to TG 9
M: 2020-01-07 09:52:03.428 DMR Slot 2, received network end of voice transmission from 5000 to TG 9, 3.5 seconds, 0% packet loss, BER: 0.0%

 Its echo (data sent from the MD-390, by itself):
M: 2020-01-07 09:52:07.300 DMR Slot 2, received RF voice header from F1RMB to 5000
M: 2020-01-07 09:52:09.312 DMR Slot 2, RF voice transmission lost from F1RMB to 5000, 0.0 seconds, BER: 0.0%
M: 2020-01-07 09:52:11.856 DMR Slot 2, received network voice header from 5000 to TG 9
M: 2020-01-07 09:52:15.246 DMR Slot 2, received network end of voice transmission from 5000 to TG 9, 3.5 seconds, 0% packet loss, BER: 0.0%


	 There is a problem if you have a MD-390, GPS enabled, listening on the same frequency (even without different DMRId, I checked !).
	 It send invalid data from time to time (that's not critical, it's simply rejected), but once it heard a PC or TG call (from other
	 transceiver), it will keep repeating that, instead of invalid data.

	 After investigations, it's turns out if you enable 'GPS System' (even with correct configuration, like
	 GC xxx999 for BM), it will send such weird or echo data each GPS interval.

 ** Long story short: turn off GPS stuff on your MD-390 if it's listening local transmissions from other transceivers. **

 */

typedef struct
{
	uint32_t savedTGorPC;
	uint32_t batteryUpdateTimeout;
#if defined(HAS_GPS)
	gpsMode_t previousGPSState;
#endif
	uint16_t batteryAverageMillivolts;
	uint8_t savedDMRDestinationFilter; // 0xFF value means unset
	uint8_t savedDMRCcTsFilter; // 0xFF value means unset
	uint8_t savedLibreDMR_Power;
	bool displayFWVersion;
#if ! defined(HAS_COLOURS)
	const bool doubleHeight;
#else
	bool doubleHeight;
#endif
#if defined(HOTSPOT_UI_R135)
	uint32_t lastSrcId;    // останній виклик цієї сесії Hotspot (0 -- ще не було)
	uint32_t lastTgOrPcId; // його група / ID приватного виклику з прапорцем у старшому байті
	uint8_t shownPower;    // рівень потужності, намальований на екрані
#endif
#if defined(HOTSPOT_YSF_ENABLED)
	char lastYsfCall[11]; // останній виклик YSF ("" -- був DMR або ще не було)
	uint8_t ysfSeq;       // ysfModemHsCall()->seq, намальований на екрані
	uint8_t ysfDir;       // напрям виклику YSF, намальований на екрані
#endif
} hostpotData_t;

static hostpotData_t hotspotData =
{
		.savedTGorPC = 0U,
		.batteryUpdateTimeout = 0U,
#if defined(HAS_GPS)
		.previousGPSState = GPS_NOT_DETECTED,
#endif
		.batteryAverageMillivolts = 0U,
		.savedDMRDestinationFilter = 0xFF, // 0xFF value means unset
		.savedDMRCcTsFilter = 0xFF, // 0xFF value means unset
		.savedLibreDMR_Power = 0U,
		.displayFWVersion = false,
		.doubleHeight = false
};

#if defined(PLATFORM_VARIANT_DM1701)
#define DOUBLE_SIZE_MULT 1.8
#else
#define DOUBLE_SIZE_MULT 2.0
#endif

#if defined(HAS_COLOURS)
#define GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(x) ((uint16_t)((x) * (hotspotData.doubleHeight ? DOUBLE_SIZE_MULT : 1)))
#else
#define GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(x) (x)
#endif

static bool handleEvent(uiEvent_t *ev);
static uint16_t getBatteryAverageInMillivolts(void);
#if defined(HOTSPOT_UI_R135)
static void hsuiStartScreen(void);
static void hsuiPowerChanged(void);
#endif

#if defined(DEMO_SCREEN)
bool demoScreen = false;
#endif

menuStatus_t menuHotspotMode(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
#if defined(HAS_GPS)
		if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) >= GPS_MODE_ON)
		{
			hotspotData.previousGPSState = SETTINGS_GPS_MODE_GET(nonVolatileSettings);
#if defined(LOG_GPS_DATA)
			gpsLoggingStop();
#endif
			gpsOff();
			nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, GPS_MODE_OFF);
		}
#endif

		rxPowerSavingSetLevel(0);// disable power saving

		// DMR filter level isn't saved yet (cycling power OFF/ON quickly can corrupt
		// this value otherwise, as menuHotspotMode(true) could be called twice.
		if (hotspotData.savedDMRDestinationFilter == 0xFF)
		{
			// Override DMR filtering
			hotspotData.savedDMRDestinationFilter = nonVolatileSettings.dmrDestinationFilter;
			hotspotData.savedDMRCcTsFilter = nonVolatileSettings.dmrCcTsFilter;

			nonVolatileSettings.dmrDestinationFilter = DMR_DESTINATION_FILTER_NONE;
			nonVolatileSettings.dmrCcTsFilter = DMR_CCTS_FILTER_CC_TS;
		}

		// Do not user per channel power settings
		hotspotData.savedLibreDMR_Power = currentChannelData->libreDMR_Power;
		currentChannelData->libreDMR_Power = 0;

		hotspotData.savedTGorPC = trxTalkGroupOrPcId;// Save the current TG or PC

		hotspotData.displayFWVersion = false;
#if defined(HAS_COLOURS)
		hotspotData.doubleHeight = UI_USES_DOUBLE_HEIGHT();
#endif

#if defined(HOTSPOT_UI_R135)
		hotspotData.lastSrcId = 0;
		hotspotData.lastTgOrPcId = 0;
#if defined(HOTSPOT_YSF_ENABLED)
		hotspotData.lastYsfCall[0] = 0;
		hotspotData.ysfDir = YSF_HS_DIR_NONE;
#endif
		hsuiStartScreen();
#else
		displayClearBuf();
		displayPrintCenteredDoubleHeight(0, "Hotspot", FONT_SIZE_3, hotspotData.doubleHeight);
		displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(32), "Waiting for", FONT_SIZE_3, hotspotData.doubleHeight);
		displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(48), "Pi-Star", FONT_SIZE_3, hotspotData.doubleHeight);
		displayRender();
#endif

		hotspotInit();

		displayLightTrigger(false);
	}
	else
	{

		if (ev->hasEvent)
		{
			if (handleEvent(ev) == false)
			{
				return MENU_STATUS_SUCCESS;
			}
		}
	}

#if defined(DEMO_SCREEN)
	if (! demoScreen)
	{
#endif
		processUSBDataQueue();
		if (comRecvMMDVMFrameCount > 0)
		{
			handleHotspotRequest();
		}
		hotspotStateMachine();
#if defined(HOTSPOT_YSF_ENABLED)
		hotspotYsfTick();
		{
			const ysfHsCall_t *yc = ysfModemHsCall();

			if (yc->seq != hotspotData.ysfSeq)
			{
				hotspotData.ysfSeq = yc->seq;
				if ((yc->dir == YSF_HS_DIR_NONE) && (hotspotData.ysfDir != YSF_HS_DIR_NONE) && (yc->call[0] != 0))
				{
					memcpy(hotspotData.lastYsfCall, yc->call, sizeof(hotspotData.lastYsfCall));   /* «Останній» -- цей виклик YSF */
					hotspotData.lastSrcId = 0;
				}
				hotspotData.ysfDir = yc->dir;
				uiHotspotUpdateScreen(hotspotCurrentRxCommandState);
			}
		}
#endif

		// CW beaconing
		if (hotspotCwKeying)
		{
			if (hotspotCwpoLen > 0)
			{
				cwProcess();
			}
		}
#if defined(DEMO_SCREEN)
	}
#endif

	// Battery level has changed in the last 5 minutes, but screen wasn't redrawn yet
	if ((hotspotData.batteryAverageMillivolts != getBatteryAverageInMillivolts()) &&
			((ticksGetMillis() - hotspotData.batteryUpdateTimeout) > 300000U))
	{
		uiHotspotUpdateScreen(hotspotCurrentRxCommandState);
	}

#if defined(HOTSPOT_UI_R135)
	// MMDVMHost / BlueDV може задати потужність уже після перемальовування (SET_FREQ) -- показуємо актуальну
	if (hotspotMmdvmHostIsConnected && (trxTransmissionEnabled == false) && (hotspotData.shownPower != trxGetPowerLevel()))
	{
		uiHotspotUpdateScreen(hotspotCurrentRxCommandState);
	}
#endif

	return MENU_STATUS_SUCCESS;
}

void menuHotspotRestoreSettings(void)
{
	if (hotspotData.savedDMRDestinationFilter != 0xFF)
	{
		nonVolatileSettings.dmrDestinationFilter = hotspotData.savedDMRDestinationFilter;
		hotspotData.savedDMRDestinationFilter = 0xFF; // Unset saved DMR destination filter level

		nonVolatileSettings.dmrCcTsFilter = hotspotData.savedDMRCcTsFilter;
		hotspotData.savedDMRCcTsFilter = 0xFF; // Unset saved CC TS filter level

		HRC6000ResetTimeSlotDetection();
	}

#if defined(HAS_GPS)
	// restore GPS state if needed
	if (hotspotData.previousGPSState >= GPS_MODE_ON)
	{
		nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, hotspotData.previousGPSState);
		gpsOn();
#if defined(LOG_GPS_DATA)
		gpsLoggingStart();
#endif
	}
#endif
}

#if defined(HOTSPOT_UI_R135)
/*
 * R135-HOTSPOT: макет «A, кольорова смуга» для екрана 160x128. Кольори -- лише з теми рації (нових елементів теми нема).
 * Ширини символів: FONT_SIZE_1 -- 6, FONT_SIZE_3 -- 8, FONT_SIZE_4 -- 16 px.
 */
#define HSUI_W1                  6
#define HSUI_W3                  8
#define HSUI_W4                  16
#define HSUI_TEXT_LEN            21 // 20 символів FONT_SIZE_3 (ширина екрана) + NUL
#if defined(STM32F405xx)
#define HS_UI_FAR __attribute__((section(".sfr_test_text"), noinline))   // код за кодеком
#else
#define HS_UI_FAR
#endif

static void hsuiColour(themeItem_t item)
{
	displayThemeApply(item, THEME_ITEM_COLOUR_NONE);
}

static void hsuiPrint(int16_t x, int16_t y, const char *text, ucFont_t font, themeItem_t colour)
{
	hsuiColour(colour);
	displayPrintCore(x, y, text, font, TEXT_ALIGN_LEFT, false);
}

static void hsuiPrintCentred(int16_t y, const char *text, ucFont_t font, themeItem_t colour)
{
	hsuiColour(colour);
	displayPrintCore(0, y, text, font, TEXT_ALIGN_CENTER, false);
}

// Текст, що закінчується перед xEnd.
static void hsuiPrintRight(int16_t xEnd, int16_t y, const char *text, int16_t charWidth, ucFont_t font, themeItem_t colour)
{
	hsuiPrint(xEnd - ((int16_t)strlen(text) * charWidth), y, text, font, colour);
}

// Смуга стану: назва ліворуч, батарея праворуч.
static void hsuiHeader(const char *title, themeItem_t barColour, themeItem_t textColour)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];

	hsuiColour(barColour);
	displayFillRect(0, 0, DISPLAY_SIZE_X, 18, false);
	hsuiPrint(4, 1, title, FONT_SIZE_3, textColour);

	if (settingsIsOptionBitSet(BIT_BATTERY_VOLTAGE_IN_HEADER))
	{
		int volts, mvolts;
		const int16_t xV = 156 - ((4 * HSUI_W1) + 3);

		getBatteryVoltage(&volts, &mvolts);

		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2d", volts);
		hsuiPrint(xV, 5, buffer, FONT_SIZE_1, textColour);
		displayDrawRect(xV + (2 * HSUI_W1), 5 + 5, 2, 2, true);
		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%1dV", mvolts);
		hsuiPrint(xV + (2 * HSUI_W1) + 3, 5, buffer, FONT_SIZE_1, textColour);
	}
	else
	{
		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d%%", getBatteryPercentage());
		hsuiPrintRight(156, 5, buffer, HSUI_W1, FONT_SIZE_1, textColour);
	}

	hotspotData.batteryUpdateTimeout = ticksGetMillis();
	hotspotData.batteryAverageMillivolts = getBatteryAverageInMillivolts();
}

// SK1: версія прошивки хотспота -- під смугою стану.
static void hsuiVersionLine(void)
{
	char buffer[22];

	snprintf(buffer, sizeof(buffer), "%s", &HOTSPOT_VERSION_STRING[12]);
	hsuiPrintCentred(25, buffer, FONT_SIZE_1, THEME_ITEM_FG_DEFAULT);
}

/*
 * Позивний та ім'я абонента одним рядком «CALL Ім'я» -- той самий вибір, що в updateContactLine(): пріоритет «контакт кодплагу /
 * база DMR ID / Talker Alias». Коли в голові списку почутих інший абонент -- лише база DMR ID. Невідомий -- "ID:...".
 */
static void hsuiContactText(uint32_t srcId, char *out, size_t outLen)
{
	if ((LinkHead->id == srcId) && (LinkHead->contact[0] != 0))
	{
		const char *text = LinkHead->contact;

		if ((LinkHead->talkGroupOrPcId >> 24) != PC_CALL_FLAG)
		{
			switch (nonVolatileSettings.contactDisplayPriority)
			{
				case CONTACT_DISPLAY_PRIO_CC_DB_TA:
				case CONTACT_DISPLAY_PRIO_DB_CC_TA:
					if ((strncmp(LinkHead->contact, "ID:", 3) == 0) && (LinkHead->talkerAlias[0] != 0))
					{
						text = LinkHead->talkerAlias;
					}
					break;

				case CONTACT_DISPLAY_PRIO_TA_CC_DB:
				case CONTACT_DISPLAY_PRIO_TA_DB_CC:
					if (LinkHead->talkerAlias[0] != 0)
					{
						text = LinkHead->talkerAlias;
					}
					break;
			}
		}

		snprintf(out, outLen, "%s", text);
	}
	else
	{
		dmrIdDataStruct_t currentRec;

		if (dmrIDLookup(srcId, &currentRec))
		{
			snprintf(out, outLen, "%s", currentRec.text);
		}
		else
		{
			snprintf(out, outLen, "ID:%u", (unsigned int)srcId);
		}
	}
}

// Розбір на позивний (до першого пробілу) та ім'я. Обидва буфери -- HSUI_TEXT_LEN.
static void hsuiCaller(uint32_t srcId, char *call, char *name)
{
	char text[MAX_DMR_ID_CONTACT_TEXT_LENGTH];
	char *p = text;

	call[0] = 0;
	name[0] = 0;
	hsuiContactText(srcId, text, sizeof(text));

	if (strncmp(text, "ID:", 3) == 0)
	{
		snprintf(call, HSUI_TEXT_LEN, "ID %u", (unsigned int)srcId);
		return;
	}

	while (*p == ' ')
	{
		p++;
	}

	char *space = strchr(p, ' ');

	if (space != NULL)
	{
		*space++ = 0;
		while (*space == ' ')
		{
			space++;
		}
		snprintf(name, HSUI_TEXT_LEN, "%.20s", space);
		chomp(name);
	}

	snprintf(call, HSUI_TEXT_LEN, "%.20s", p);
}

// «TG 91» / «PC 123»; група 0 -- порожній рядок (як у стоковому: «TG 0» не показуємо).
static void hsuiDestination(uint32_t tgOrPcId, char *out, size_t outLen)
{
	uint32_t id = tgOrPcId & 0x00FFFFFF;

	out[0] = 0;

	if (id != 0)
	{
		snprintf(out, outLen, "%.10s %u", (((tgOrPcId >> 24) == PC_CALL_FLAG) ? currentLanguage->pc : currentLanguage->tg), (unsigned int)id);
	}
}

static void hsuiPowerAndCC(char *out, size_t outLen, const char *prefix, const char *gap)
{
	uint8_t power = trxGetPowerLevel(); // та, з якою рація справді передаватиме

	hotspotData.shownPower = power;

#if defined(HOTSPOT_YSF_ENABLED)
	// Pi-Star увімкнув YSF: замість колірного коду -- «YSF» (лише YSF) або «CC 1+YSF» (обидва режими)
	if (hotspotModesEnabled() & 0x04)
	{
		if (hotspotModesEnabled() & 0x02)
		{
			snprintf(out, outLen, "%sCC%u+YSF %s%s", prefix, trxGetDMRColourCode(), getPowerLevel(power), getPowerLevelUnit(power));   // інакше не вміщується
		}
		else
		{
			snprintf(out, outLen, "%sYSF%s%s%s", prefix, gap, getPowerLevel(power), getPowerLevelUnit(power));
		}
		return;
	}
#endif
	snprintf(out, outLen, "%sCC%s%u%s%s%s", prefix, ((prefix[0] != 0) ? " " : ""), trxGetDMRColourCode(), gap, getPowerLevel(power), getPowerLevelUnit(power));
}

// Очікування виклику.
static void hsuiIdleScreen(void)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	char right[HSUI_TEXT_LEN];

	hsuiHeader(HSUI_TITLE_IDLE, THEME_ITEM_BG_MENU_NAME, THEME_ITEM_FG_MENU_NAME);

	if (hotspotData.displayFWVersion)
	{
		hsuiVersionLine();
	}
	else
	{
		hsuiPrintCentred(21, ((hotspotModemState == STATE_POCSAG) ? "<POCSAG>" : HSUI_WAIT_CALL), FONT_SIZE_3, THEME_ITEM_FG_ZONE_NAME);
	}

	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%u.%05u", (unsigned int)(hotspotFreqRx / 100000), (unsigned int)(hotspotFreqRx % 100000));
	hsuiPrintCentred(40, buffer, FONT_SIZE_4, THEME_ITEM_FG_RX_FREQ);

	hsuiPowerAndCC(buffer, SCREEN_LINE_BUFFER_SIZE, HSUI_MHZ "  ", "  ");
	hsuiPrintCentred(73, buffer, FONT_SIZE_3, THEME_ITEM_FG_ZONE_NAME);

	// Рамка «останній виклик»
	hsuiColour(THEME_ITEM_FG_DECORATION);
	displayDrawRect(4, 93, 152, 31, true);

	const char *label = ((hotspotMmdvmQSOInfoIP[0] != 0) ? hotspotMmdvmQSOInfoIP : HSUI_LAST_CALL);
	const char *host = ((nonVolatileSettings.hotspotType == HOTSPOT_TYPE_BLUEDV) ? "BlueDV" : "MMDVM");

	hsuiPrint(9, 95, label, FONT_SIZE_1, THEME_ITEM_FG_ZONE_NAME);

	// довга IP-адреса важливіша за назву програми
	if ((9 + (((int)strlen(label) + 1) * HSUI_W1)) <= (151 - ((int)strlen(host) * HSUI_W1)))
	{
		hsuiPrintRight(151, 95, host, HSUI_W1, FONT_SIZE_1, THEME_ITEM_FG_CHANNEL_CONTACT);
	}

#if defined(HOTSPOT_YSF_ENABLED)
	if ((hotspotData.lastSrcId == 0) && (hotspotData.lastYsfCall[0] != 0))
	{
		hsuiPrint(9, 106, hotspotData.lastYsfCall, FONT_SIZE_3, THEME_ITEM_FG_DEFAULT);
		hsuiPrintRight(151, 106, "YSF", HSUI_W3, FONT_SIZE_3, THEME_ITEM_FG_CHANNEL_CONTACT);
	}
#endif
	if (hotspotData.lastSrcId != 0)
	{
		char call[HSUI_TEXT_LEN];
		char name[HSUI_TEXT_LEN];
		ucFont_t callFont = FONT_SIZE_3;
		ucFont_t rightFont = FONT_SIZE_3;
		int callWidth = HSUI_W3;
		int rightWidth = HSUI_W3;

		hsuiCaller(hotspotData.lastSrcId, call, name);
		hsuiDestination(hotspotData.lastTgOrPcId, right, sizeof(right));

		// не вміщуються поруч -- спершу меншим шрифтом група, потім і позивний
		if ((int)((strlen(call) * callWidth) + (strlen(right) * rightWidth) + HSUI_W1) > (151 - 9))
		{
			rightFont = FONT_SIZE_1;
			rightWidth = HSUI_W1;

			if ((int)((strlen(call) * callWidth) + (strlen(right) * rightWidth) + HSUI_W1) > (151 - 9))
			{
				callFont = FONT_SIZE_1;
				callWidth = HSUI_W1;
				call[(151 - 9 - HSUI_W1 - ((int)strlen(right) * rightWidth)) / HSUI_W1] = 0;
			}
		}

		hsuiPrint(9, ((callFont == FONT_SIZE_3) ? 106 : 110), call, callFont, THEME_ITEM_FG_DEFAULT);
		hsuiPrintRight(151, ((rightFont == FONT_SIZE_3) ? 106 : 110), right, rightWidth, rightFont, THEME_ITEM_FG_CHANNEL_CONTACT);
	}
}

/*
 * Виклик: fromRadio == false -- мережа -> ефір, true -- передає рація (ми приймаємо й віддаємо в мережу).
 * srcId == 0 -- абонент ще невідомий; cwId -- передається CW ID.
 */
static void hsuiCallScreen(bool fromRadio, uint32_t srcId, uint32_t tgOrPcId, bool cwId)
{
	const themeItem_t stateColour = (fromRadio ? THEME_ITEM_FG_RSSI_BAR : THEME_ITEM_FG_WARNING_NOTIFICATION);
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	char right[HSUI_TEXT_LEN];
	char call[HSUI_TEXT_LEN];
	char name[HSUI_TEXT_LEN];
	uint32_t freq = (fromRadio ? hotspotFreqRx : hotspotFreqTx);

	call[0] = 0;
	name[0] = 0;

	hsuiHeader((fromRadio ? HSUI_TITLE_RF : HSUI_TITLE_NET), stateColour, THEME_ITEM_BG);

	if ((cwId == false) && (srcId != 0))
	{
		hsuiCaller(srcId, call, name);

		if (hotspotData.displayFWVersion == false)
		{
			if ((strlen(call) * HSUI_W4) <= DISPLAY_SIZE_X)
			{
				hsuiPrintCentred(21, call, FONT_SIZE_4, THEME_ITEM_FG_DEFAULT);
			}
			else
			{
				hsuiPrintCentred(29, call, FONT_SIZE_3, THEME_ITEM_FG_DEFAULT);
			}
		}

		if (name[0] != 0)
		{
			char idText[12];

			snprintf(idText, sizeof(idText), "%u", (unsigned int)srcId);

			int nameWidth = (int)strlen(name) * HSUI_W3;
			int width = nameWidth + HSUI_W1 + ((int)strlen(idText) * HSUI_W1);

			if (width <= DISPLAY_SIZE_X) // коротке ім'я -- поруч ще й ID
			{
				int16_t x = (DISPLAY_SIZE_X - width) / 2;

				hsuiPrint(x, 53, name, FONT_SIZE_3, THEME_ITEM_FG_ZONE_NAME);
				hsuiPrint(x + nameWidth + HSUI_W1, 59, idText, FONT_SIZE_1, THEME_ITEM_FG_ZONE_NAME);
			}
			else
			{
				hsuiPrintCentred(53, name, FONT_SIZE_3, THEME_ITEM_FG_ZONE_NAME);
			}
		}
	}

	if (hotspotData.displayFWVersion)
	{
		hsuiVersionLine();
	}
	else if (cwId)
	{
		hsuiPrintCentred(29, "<Tx CW ID>", FONT_SIZE_3, THEME_ITEM_FG_DEFAULT);
	}

	// Рамка з групою чи приватним викликом
	hsuiColour(THEME_ITEM_FG_DECORATION);
	displayDrawRect(4, 72, 152, 34, true);

	hsuiDestination((cwId ? 0 : tgOrPcId), right, sizeof(right));

	if (right[0] != 0)
	{
		if ((strlen(right) * HSUI_W4) <= 150)
		{
			hsuiPrintCentred(73, right, FONT_SIZE_4, stateColour);
		}
		else
		{
			hsuiPrintCentred(81, right, FONT_SIZE_3, stateColour);
		}
	}

	// Низ: частота (T -- наша передача, R -- наш прийом), колірний код і потужність
	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%c %u.%03u", (fromRadio ? 'R' : 'T'), (unsigned int)(freq / 100000), (unsigned int)((freq % 100000) / 100));
	hsuiPrint(4, 110, buffer, FONT_SIZE_3, THEME_ITEM_FG_DEFAULT);

	int leftEnd = 4 + ((int)strlen(buffer) * HSUI_W3) + 4; // щонайменше 4 px між частинами

	hsuiPowerAndCC(right, sizeof(right), "", "  ");

	if ((156 - ((int)strlen(right) * HSUI_W3)) < leftEnd)
	{
		hsuiPowerAndCC(right, sizeof(right), "", " ");
	}

	if ((156 - ((int)strlen(right) * HSUI_W3)) < leftEnd)
	{
		hsuiPrintRight(156, 114, right, HSUI_W1, FONT_SIZE_1, THEME_ITEM_FG_ZONE_NAME);
	}
	else
	{
		hsuiPrintRight(156, 110, right, HSUI_W3, FONT_SIZE_3, THEME_ITEM_FG_ZONE_NAME);
	}
}

#if defined(HOTSPOT_YSF_ENABLED)
/* Виклик YSF: позивний великим, у рамці -- «YSF DN» / «YSF VW», унизу частота й потужність (як у DMR, лише без колірного коду). */
static HS_UI_FAR void hsuiYsfCallScreen(const ysfHsCall_t *yc)
{
	const bool fromRadio = (yc->dir == YSF_HS_DIR_RF);
	const themeItem_t stateColour = (fromRadio ? THEME_ITEM_FG_RSSI_BAR : THEME_ITEM_FG_WARNING_NOTIFICATION);
	const uint32_t freq = (fromRadio ? hotspotFreqRx : hotspotFreqTx);
	const uint8_t power = trxGetPowerLevel();
	char buffer[SCREEN_LINE_BUFFER_SIZE];

	hotspotData.shownPower = power;
	hsuiHeader((fromRadio ? HSUI_TITLE_RF : HSUI_TITLE_NET), stateColour, THEME_ITEM_BG);

	if (hotspotData.displayFWVersion)
	{
		hsuiVersionLine();
	}
	else if (yc->call[0] != 0)
	{
		if ((strlen(yc->call) * HSUI_W4) <= DISPLAY_SIZE_X)
		{
			hsuiPrintCentred(29, yc->call, FONT_SIZE_4, THEME_ITEM_FG_DEFAULT);
		}
		else
		{
			hsuiPrintCentred(37, yc->call, FONT_SIZE_3, THEME_ITEM_FG_DEFAULT);
		}
	}

	hsuiColour(THEME_ITEM_FG_DECORATION);
	displayDrawRect(4, 72, 152, 34, true);
	hsuiPrintCentred(73, ((yc->dt == YSF_DT_VOICE_FR) ? "YSF VW" : ((yc->dt == YSF_DT_DATA_FR) ? "YSF DATA" : "YSF DN")), FONT_SIZE_4, stateColour);

	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%c %u.%03u", (fromRadio ? 'R' : 'T'), (unsigned int)(freq / 100000), (unsigned int)((freq % 100000) / 100));
	hsuiPrint(4, 110, buffer, FONT_SIZE_3, THEME_ITEM_FG_DEFAULT);
	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s%s", getPowerLevel(power), getPowerLevelUnit(power));
	hsuiPrintRight(156, 110, buffer, HSUI_W3, FONT_SIZE_3, THEME_ITEM_FG_ZONE_NAME);
}
#endif

// Перший екран режиму: від MMDVMHost / BlueDV ще нічого не прийшло.
static void hsuiStartScreen(void)
{
	displayClearBuf();
	hsuiHeader(HSUI_TITLE_IDLE, THEME_ITEM_BG_MENU_NAME, THEME_ITEM_FG_MENU_NAME);
	hsuiPrintCentred(40, HSUI_WAIT_LINK, FONT_SIZE_3, THEME_ITEM_FG_ZONE_NAME);
	hsuiPrintCentred(64, ((nonVolatileSettings.hotspotType == HOTSPOT_TYPE_BLUEDV) ? "BlueDV" : "Pi-Star"), FONT_SIZE_4, THEME_ITEM_FG_DEFAULT);
	displayThemeResetToDefault();
	displayRender();
}

void uiHotspotUpdateScreen(uint8_t rxCommandState)
{
	const bool rfCall = ((rxCommandState == HOTSPOT_RX_START) || (rxCommandState == HOTSPOT_RX_START_LATE));

	hotspotCurrentRxCommandState = rxCommandState;

	displayClearBuf();

#if defined(HOTSPOT_YSF_ENABLED)
	if ((ysfModemHsCall()->dir != YSF_HS_DIR_NONE) && (hotspotCwKeying == false))
	{
		hsuiYsfCallScreen(ysfModemHsCall());
		displayThemeResetToDefault();
		displayRender();
		displayLightTrigger(false);
		return;
	}
#endif

	if (trxTransmissionEnabled)
	{
		uint32_t srcId = trxDMRID;

		// Заголовка виклику ще не було: trxDMRID -- наш власний ID, групи нема -- абонента не показуємо
		if (((trxTalkGroupOrPcId & 0x00FFFFFF) == 0) && (LinkHead->id != srcId))
		{
			srcId = 0;
		}

		if ((hotspotCwKeying == false) && (srcId != 0) && ((trxTalkGroupOrPcId & 0x00FFFFFF) != 0))
		{
			hotspotData.lastSrcId = srcId;
			hotspotData.lastTgOrPcId = trxTalkGroupOrPcId;
		}

		hsuiCallScreen(false, srcId, trxTalkGroupOrPcId, hotspotCwKeying);
	}
	else if (rfCall)
	{
		uint32_t tgOrPcId = (hotspotRxedDMR_LC.dstId & 0x00FFFFFF) | ((uint32_t)((hotspotRxedDMR_LC.FLCO == 0) ? TG_CALL_FLAG : PC_CALL_FLAG) << 24);

		if ((hotspotRxedDMR_LC.srcId != 0) && (hotspotRxedDMR_LC.dstId != 0))
		{
			hotspotData.lastSrcId = hotspotRxedDMR_LC.srcId;
			hotspotData.lastTgOrPcId = tgOrPcId;
		}

		hsuiCallScreen(true, hotspotRxedDMR_LC.srcId, tgOrPcId, false);
	}
	else
	{
		hsuiIdleScreen();
	}

	displayThemeResetToDefault();
	displayRender();

	if ((trxTransmissionEnabled && (hotspotCwKeying == false)) || rfCall)
	{
		displayLightTrigger(false);
	}
}

// SK2 + вгору/вниз: загальна потужність рації, як на екрані каналу (у Hotspot потужність каналу не діє).
static void hsuiPowerChanged(void)
{
	hotspotPowerLevel = trxGetPowerLevel();

	// hotspotExit() повертає збережений рівень -- це має бути НОВЕ значення
	if (hotspotSavedPowerLevel != POWER_UNSET)
	{
		hotspotSavedPowerLevel = nonVolatileSettings.txPowerLevel;
	}

	uiHotspotUpdateScreen(hotspotCurrentRxCommandState);
}
#else
static void displayContactInfo(uint8_t y, char *text, size_t maxLen)
{
	// Max for TalkerAlias is 37: TA 27 (in 7bit format) + ' [' + 6 (Maidenhead)  + ']' + NULL
	// Max for DMRID Database is MAX_DMR_ID_CONTACT_TEXT_LENGTH (50 + NULL)
	char buffer[MAX_DMR_ID_CONTACT_TEXT_LENGTH];

	if (strlen(text) >= 5)
	{
		int32_t  cpos;

		if ((cpos = getFirstSpacePos(text)) != -1)
		{
			// Callsign found
			memcpy(buffer, text, cpos);
			buffer[cpos] = 0;
			displayPrintCenteredDoubleHeight(y, chomp(buffer), FONT_SIZE_3, hotspotData.doubleHeight);
		}
		else
		{
			// No space found, use a chainsaw
			memcpy(buffer, text, 16);
			buffer[16] = 0;

			displayPrintCenteredDoubleHeight(y, chomp(buffer), FONT_SIZE_3, hotspotData.doubleHeight);
		}
	}
	else
	{
		memcpy(buffer, text, strlen(text));
		buffer[strlen(text)] = 0;
		displayPrintCenteredDoubleHeight(y, chomp(buffer), FONT_SIZE_3, hotspotData.doubleHeight);
	}
}

static void updateContactLine(uint8_t y)
{
	if ((LinkHead->talkGroupOrPcId >> 24) == PC_CALL_FLAG) // Its a Private call
	{
		displayPrintCentered(y, LinkHead->contact, FONT_SIZE_3);
	}
	else // Group call
	{
		switch (nonVolatileSettings.contactDisplayPriority)
		{
			case CONTACT_DISPLAY_PRIO_CC_DB_TA:
			case CONTACT_DISPLAY_PRIO_DB_CC_TA:
				// No contact found is codeplug and DMRIDs, use TA as fallback, if any.
				if ((strncmp(LinkHead->contact, "ID:", 3) == 0) && (LinkHead->talkerAlias[0] != 0x00))
				{
					displayContactInfo(y, LinkHead->talkerAlias, sizeof(LinkHead->talkerAlias));
				}
				else
				{
					displayContactInfo(y, LinkHead->contact, sizeof(LinkHead->contact));
				}
				break;

			case CONTACT_DISPLAY_PRIO_TA_CC_DB:
			case CONTACT_DISPLAY_PRIO_TA_DB_CC:
				// Talker Alias have the priority here
				if (LinkHead->talkerAlias[0] != 0x00)
				{
					displayContactInfo(y, LinkHead->talkerAlias, sizeof(LinkHead->talkerAlias));
				}
				else // No TA, then use the one extracted from Codeplug or DMRIdDB
				{
					displayContactInfo(y, LinkHead->contact, sizeof(LinkHead->contact));
				}
				break;
		}
	}
}

void uiHotspotUpdateScreen(uint8_t rxCommandState)
{
	int val_before_dp;
	int val_after_dp;
	char buffer[22]; // set to 22 due to FW info

	hotspotCurrentRxCommandState = rxCommandState;

	displayClearBuf();
	displayPrintAt(4, 4, "DMR", FONT_SIZE_1);
	displayPrintCentered(0, "Hotspot", FONT_SIZE_3);

	// Display battery percentage/voltage
	if (settingsIsOptionBitSet(BIT_BATTERY_VOLTAGE_IN_HEADER))
	{
		int volts, mvolts;
		int16_t xV = (DISPLAY_SIZE_X - ((4 * 6) + 6));

		getBatteryVoltage(&volts, &mvolts);

		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2d", volts);
		displayPrintCore(xV, 4, buffer, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);

		displayDrawRect(xV + (6 * 2), 4 + 5, 2, 2, true);

		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%1dV", mvolts);
		displayPrintCore(xV + (6 * 2) + 3, 4, buffer, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
	}
	else
	{
		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d%%", getBatteryPercentage());
		displayPrintAt(DISPLAY_SIZE_X - (strlen(buffer) * 6) - 4, 4, buffer, FONT_SIZE_1);
	}

	hotspotData.batteryUpdateTimeout = ticksGetMillis();
	hotspotData.batteryAverageMillivolts = getBatteryAverageInMillivolts();

	if (trxTransmissionEnabled)
	{
		if (hotspotData.displayFWVersion)
		{
			snprintf(buffer, 22, "%s", &HOTSPOT_VERSION_STRING[12]);
			displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(16) + 4, buffer, FONT_SIZE_1, hotspotData.doubleHeight);
		}
		else
		{
			if (hotspotCwKeying)
			{
				sprintf(buffer, "%s", "<Tx CW ID>");
				displayPrintCentered(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(16), buffer, FONT_SIZE_3);
			}
			else
			{
				updateContactLine(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(16));
			}
		}

		if (hotspotCwKeying)
		{
			buffer[0] = 0;
		}
		else
		{
			if ((trxTalkGroupOrPcId >> 24) == PC_CALL_FLAG)
			{
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s %u", currentLanguage->pc, trxTalkGroupOrPcId & 0x00FFFFFF);
			}
			else
			{
				uint32_t id = (trxTalkGroupOrPcId & 0x00FFFFFF);

				if (id == 0)
				{
					buffer[0] = 0; // Do not display "TG 0"
				}
				else
				{
					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s %u", currentLanguage->tg, id);
				}
			}
		}

		displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(32), buffer, FONT_SIZE_3, hotspotData.doubleHeight);

		val_before_dp = hotspotFreqTx / 100000;
		val_after_dp = hotspotFreqTx - val_before_dp * 100000;
		sprintf(buffer, "T %d.%05d MHz", val_before_dp, val_after_dp);
	}
	else
	{
		if (rxCommandState == HOTSPOT_RX_START  || rxCommandState == HOTSPOT_RX_START_LATE)
		{
			dmrIdDataStruct_t currentRec;

			if (hotspotData.displayFWVersion)
			{
				snprintf(buffer, 22, "%s", &HOTSPOT_VERSION_STRING[12]);
			}
			else
			{
				if (dmrIDLookup(hotspotRxedDMR_LC.srcId, &currentRec))
				{
					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s", currentRec.text);
				}
				else
				{
					snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "ID: %u", hotspotRxedDMR_LC.srcId);
				}
			}

			displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(16) + (hotspotData.displayFWVersion ? 4 : 0), buffer, (hotspotData.displayFWVersion ? FONT_SIZE_1 : FONT_SIZE_3), hotspotData.doubleHeight);

			if (hotspotRxedDMR_LC.FLCO == 0)
			{
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s %u", currentLanguage->tg, hotspotRxedDMR_LC.dstId);
			}
			else
			{
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s %u", currentLanguage->pc, hotspotRxedDMR_LC.dstId);
			}

			displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(32), buffer, FONT_SIZE_3, hotspotData.doubleHeight);
		}
		else
		{

			if (hotspotData.displayFWVersion)
			{
				snprintf(buffer, 22, "%s", &HOTSPOT_VERSION_STRING[12]);
				displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(16) + 4, buffer, FONT_SIZE_1, hotspotData.doubleHeight);
			}
			else
			{
				if (hotspotModemState == STATE_POCSAG)
				{
					displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(16), "<POCSAG>", FONT_SIZE_3, hotspotData.doubleHeight);
				}
				else
				{
					if (strlen(hotspotMmdvmQSOInfoIP))
					{
						displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(16) + 4, hotspotMmdvmQSOInfoIP, FONT_SIZE_1, hotspotData.doubleHeight);
					}
				}
			}

			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "CC:%u", trxGetDMRColourCode());//, trxGetDMRTimeSlot()+1) ;

			displayPrintCoreDoubleHeight(0, GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(32), buffer, FONT_SIZE_3, TEXT_ALIGN_LEFT, false, hotspotData.doubleHeight);

			sprintf(buffer, "%s%s", getPowerLevel(hotspotPowerLevel), getPowerLevelUnit(hotspotPowerLevel));
			displayPrintCoreDoubleHeight(0, GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(32), buffer, FONT_SIZE_3, TEXT_ALIGN_RIGHT, false, hotspotData.doubleHeight);
		}
		val_before_dp = hotspotFreqRx / 100000;
		val_after_dp = hotspotFreqRx - val_before_dp * 100000;
		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "R %d.%05d MHz", val_before_dp, val_after_dp);
	}

	displayPrintCenteredDoubleHeight(GET_Y_POS_WHEN_DOUBLE_HEIGHT_ENABLED(48), buffer, FONT_SIZE_3, hotspotData.doubleHeight);
	displayRender();

	if ((trxTransmissionEnabled && (hotspotCwKeying == false)) || ((rxCommandState == HOTSPOT_RX_START) || (rxCommandState == HOTSPOT_RX_START_LATE)))
	{
		displayLightTrigger(false);
	}
}
#endif // HOTSPOT_UI_R135

static bool handleEvent(uiEvent_t *ev)
{
	displayLightTrigger(ev->hasEvent);

#if defined(DEMO_SCREEN)
	if (ev->events & FUNCTION_EVENT)
	{
		demoScreen = ((ev->function >= 90) && (ev->function < 100));

		switch (ev->function)
		{
			case 90:
				sprintf(hotspotMmdvmQSOInfoIP, "%s", "192.168.100.10");
				settingsUsbMode = USB_MODE_CPS;
				break;
			case 91:
				trxTalkGroupOrPcId = 98977;
				LinkHead->talkGroupOrPcId = 0;
				sprintf(LinkHead->contact, "%s", "VK3KYY");
				trxTransmissionEnabled = true;
				uiHotspotUpdateScreen(HOTSPOT_STATE_TX_START_BUFFERING);
				break;
			case 92:
				hotspotRxedDMR_LC.FLCO = 0;
				hotspotRxedDMR_LC.srcId = 5053238;
				hotspotRxedDMR_LC.dstId = 91;
				trxTransmissionEnabled = false;
				uiHotspotUpdateScreen(HOTSPOT_RX_START);
				break;
			case 93:
				hotspotModemState = STATE_POCSAG;
				trxTransmissionEnabled = false;
				uiHotspotUpdateScreen(HOTSPOT_RX_IDLE);
				break;
		}
	}
#endif

	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED)
#if defined(PLATFORM_GD77S)
			// There is no RED key on the GD-77S, use Orange button to exit the hotspot mode
			|| ((ev->events & BUTTON_EVENT) && (ev->buttons & BUTTON_ORANGE))
#endif
	)
	{
		// Do not permit to leave HS in MMDVMHost mode, otherwise that will mess up the communication
		// and MMDVMHost won't recover from that, sometimes.
		// Anyway, in MMDVMHost mode, there is a timeout after MMDVMHost stop responding (or went to shutdown).
		if (nonVolatileSettings.hotspotType == HOTSPOT_TYPE_BLUEDV)
		{
			hotspotExit();
			return false;
		}
	}

	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		uint8_t prevRxCmd = hotspotCurrentRxCommandState;
		uiHotspotUpdateScreen(hotspotCurrentRxCommandState);
		hotspotCurrentRxCommandState = prevRxCmd;
		return true;
	}

#if defined(HOTSPOT_UI_R135)
	if ((ev->events & KEY_EVENT) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		bool powerChanged = false;

		if (KEYCHECK_LONGDOWN(ev->keys, KEY_INCREASE))
		{
			powerChanged = increasePowerLevel(true); // довге натискання доходить і до «+W», як на екрані каналу
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_INCREASE))
		{
			powerChanged = increasePowerLevel(false);
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_DECREASE))
		{
			powerChanged = decreasePowerLevel();
		}

		if (powerChanged)
		{
			hsuiPowerChanged();
			return true;
		}
	}
#endif

	if (ev->events & BUTTON_EVENT)
	{
		// Display HS FW version
		if ((hotspotData.displayFWVersion == false) && (ev->buttons == BUTTON_SK1))
		{
			uint8_t prevRxCmd = hotspotCurrentRxCommandState;

			hotspotData.displayFWVersion = true;
			uiHotspotUpdateScreen(hotspotCurrentRxCommandState);
			hotspotCurrentRxCommandState = prevRxCmd;
			return true;
		}
		else if (hotspotData.displayFWVersion && ((ev->buttons & BUTTON_SK1) == 0))
		{
			hotspotData.displayFWVersion = false;
			uiHotspotUpdateScreen(hotspotCurrentRxCommandState);
			return true;
		}
	}

	return true;
}

void hotspotExit(void)
{
	trxDisableTransmission();
	if (trxTransmissionEnabled)
	{
		trxTransmissionEnabled = false;
		//trxSetRX();

		LedWrite(LED_GREEN, 0);

		if (hotspotCwKeying)
		{
			cwReset();
			hotspotCwKeying = false;
		}
	}

	currentChannelData->libreDMR_Power = hotspotData.savedLibreDMR_Power;

	trxTalkGroupOrPcId = hotspotData.savedTGorPC;// restore the current TG or PC
	if (hotspotSavedPowerLevel != POWER_UNSET)
	{
		trxSetPowerFromLevel(hotspotSavedPowerLevel);
	}

	trxDMRID = codeplugGetUserDMRID();
#if defined(HOTSPOT_YSF_ENABLED)
	ysfModemHotspot(YSF_HS_OFF);
#endif
	settingsUsbMode = USB_MODE_CPS;
	hotspotMmdvmHostIsConnected = false;

	rxPowerSavingSetLevel(nonVolatileSettings.ecoLevel);

	menuHotspotRestoreSettings();
	menuSystemPopAllAndDisplayRootMenu();
}

static uint16_t getBatteryAverageInMillivolts(void)
{
	int volts, mvolts;

	getBatteryVoltage(&volts, &mvolts);
	return ((volts * 1000) + (mvolts * 100));
}
