/*
 * Copyright (C) 2019-2025 Roger Clark, VK3KYY / G4KYF
 *                         Daniel Caujolle-Bert, F1RMB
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
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/menu_grid.h"

#if defined(ENABLE_ROAM_RETRY)
#include "user_interface/roam_ui.h"   // R59: назва пункту «Роумінг» (ROAM_MENU_NAME) -- не з stringsTable_t
#endif
#if defined(TONE_REPLY_ENABLED)
#include "user_interface/languages/tonereply_ua.h"   // R100: назва пункту «Тон-відгук» (TONEREPLY_MAIN) -- не з stringsTable_t
#endif

#if defined(MENU_GRID_ENABLED)
#include "user_interface/menu_grid_icons.h"

static void updateGridScreen(bool isFirstRun);
static void refreshGridStatus(bool force);
#endif

#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
#include "functions/dmr_rctl_cfg.h"
/* Копія списку Опцій без схованих пунктів. Поля menuItemNewData_t оголошені const, тож
 * пишемо в дзеркальний тип тієї самої розкладки (два int) і віддаємо його як const --
 * так ми не пишемо крізь const і не тягнемо const_cast-подібних трюків.
 * Розмір з запасом: сама таблиця const і її довжина відома лише в menuSystem.c. */
typedef struct { int stringOffset; int menuNum; } menuItemWritable_t;
static menuItemWritable_t s_filteredItems[32];
#endif

static void updateScreen(bool isFirstRun);
static void handleEvent(uiEvent_t *ev);

static menuStatus_t menuDisplayListExitCode = MENU_STATUS_SUCCESS;

menuStatus_t menuDisplayMenuList(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		const char *menuName = NULL;
		int currentMenuNumber = menuSystemGetCurrentMenuNumber();

		menuDataGlobal.currentMenuList = (menuItemNewData_t *)menuDataGlobal.data[currentMenuNumber]->items;
		menuDataGlobal.numItems = menuDataGlobal.data[currentMenuNumber]->numItems;

#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
		/* Форк: пункт «Доступ RCTL» можна сховати з ПК (прошивальник -> «Віддалене
		 * керування»), щоб у полі боєць не вимкнув собі приймання команд. Таблиця меню --
		 * const і рахується на етапі компіляції, тож фільтруємо як порожні зони: робимо
		 * копію без цього пункту й показуємо її. Гейт дозволів від видимості НЕ залежить. */
		if ((currentMenuNumber == MENU_OPTIONS) && dmrRctlMenuHidden())
		{
			int n = 0;
			for (int i = 0; i < menuDataGlobal.numItems; i++)
			{
				if (menuDataGlobal.currentMenuList[i].menuNum == MENU_RCTL_CONFIG) { continue; }
				if (n < (int)(sizeof s_filteredItems / sizeof s_filteredItems[0]))
				{
					s_filteredItems[n].stringOffset = menuDataGlobal.currentMenuList[i].stringOffset;
					s_filteredItems[n].menuNum      = menuDataGlobal.currentMenuList[i].menuNum;
					n++;
				}
			}
			menuDataGlobal.currentMenuList = (menuItemNewData_t *)s_filteredItems;
			menuDataGlobal.numItems = n;
		}
#endif

		if ((currentMenuNumber != MENU_MAIN_MENU) && (menuDataGlobal.controlData.stackPosition >= 1))
		{
			if (menuDataGlobal.data[menuDataGlobal.controlData.stack[menuDataGlobal.controlData.stackPosition - 1]] != NULL)
			{
				int lastIndex = menuSystemGetLastItemIndex(menuDataGlobal.controlData.stackPosition - 1);

				if (lastIndex != -1)
				{
					menuName = (currentLanguage->LANGUAGE_NAME +
							(menuDataGlobal.data[menuDataGlobal.controlData.stack[menuDataGlobal.controlData.stackPosition - 1]]->items[lastIndex].stringOffset * LANGUAGE_TEXTS_LENGTH));
				}
			}
		}

		voicePromptsInit();
		if (menuName)
		{
			voicePromptsAppendPrompt(PROMPT_SILENCE);
			voicePromptsAppendLanguageString((const char *)menuName);
		}
		voicePromptsAppendLanguageString(currentLanguage->menu);
		voicePromptsAppendPrompt(PROMPT_SILENCE);

		updateScreen(true);

		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}
	else
	{
		menuDisplayListExitCode = MENU_STATUS_SUCCESS;

		if (ev->hasEvent)
		{
			handleEvent(ev);
		}
#if defined(MENU_GRID_ENABLED)
		else if (menuSystemGetCurrentMenuNumber() == MENU_MAIN_MENU)
		{
			refreshGridStatus(false);   // R139: годинник, сигнал і заряд живі, поки меню відкрите
		}
#endif
	}
	return menuDisplayListExitCode;
}

#if defined(MENU_GRID_ENABLED)
/* R139-MENUGRID: значок і фіксований колір (RGB888) плитки за ID меню. Пункт, якого тут нема (інший набір прапорців),
 * дістає запасний значок і сірий колір. */
typedef struct
{
	int16_t  menuNum;
	uint8_t  icon;
	uint32_t rgb;
} menuGridStyle_t;

#define MENU_GRID_OTHER_RGB  0x8C8C8CU

static const menuGridStyle_t menuGridStyles[] =
{
	{ MENU_ZONE_LIST,          MENU_GRID_ICON_ZONE,       0x00B4FFU },
#if defined(CODEPLUG_MENU_ENABLED)
	{ MENU_CODEPLUG_CHANNELS,  MENU_GRID_ICON_CHANNELS,   0x00D23CU },
#endif
	{ MENU_CONTACTS_MENU,      MENU_GRID_ICON_CONTACTS,   0x0055FFU },
	{ MENU_OPTIONS,            MENU_GRID_ICON_SETTINGS,   0x8C9BB4U },
	{ MENU_LAST_HEARD,         MENU_GRID_ICON_LAST_HEARD, 0xFF8C00U },
	{ MENU_RADIO_INFOS,        MENU_GRID_ICON_RADIO_INFO, 0x4B3CFFU },
	{ MENU_SATELLITE,          MENU_GRID_ICON_SATELLITE,  0xFF2800U },
#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
	{ MENU_MESSAGES,           MENU_GRID_ICON_SMS,        0xB400FFU },
#endif
#if defined(APRS_RX)
	{ MENU_APRS_HUB,           MENU_GRID_ICON_APRS,       0x00D0A0U },
#endif
#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
	{ MENU_RCTL_REMOTE,        MENU_GRID_ICON_RCTL,       0xE6001EU },
#endif
#if defined(ENABLE_ROAM_RETRY)
	{ MENU_ROAM,               MENU_GRID_ICON_ROAM,       0x00C8E0U },
#endif
#if defined(RXGROUP_UI_ENABLED)
	{ MENU_RXGROUPS,           MENU_GRID_ICON_RXGROUPS,   0xC87800U },
#endif
#if defined(TONE_REPLY_ENABLED)
	{ MENU_TONE_REPLY,         MENU_GRID_ICON_TONE,       0xFF28B4U },
#endif
#if defined(MAIN_MENU_EXTRA_ENABLED)
	{ MENU_HOTSPOT_SETUP,      MENU_GRID_ICON_HOTSPOT,    0x46C846U },   // SFR-UI
#if defined(ENABLE_AES)
	{ MENU_AES_KEYS,           MENU_GRID_ICON_AES,        0xFFC800U },
#endif
#if defined(SFR_UI_ENABLED)
	{ MENU_SFR,                MENU_GRID_ICON_SFR,        0xFF5050U },
#endif
#endif
};

/* Назва пункту й чи є в нього голосова підказка: «Роумінг», «Списки прийому» і «Тон-відгук» -- тексти не з мовної таблиці,
 * підказку за вказівником для них додати не можна (ті самі винятки, що в списку нижче). */
static const char *gridItemName(int mNum, bool *hasPrompt)
{
	int menuNum = menuDataGlobal.currentMenuList[mNum].menuNum;

	UNUSED_PARAMETER(menuNum);
	*hasPrompt = false;

#if defined(ENABLE_ROAM_RETRY)
	if (menuNum == MENU_ROAM)
	{
		return ROAM_MENU_NAME;
	}
#endif
#if defined(RXGROUP_UI_ENABLED)
	if (menuNum == MENU_RXGROUPS)
	{
		return RXG_MENU_NAME;
	}
#endif
#if defined(TONE_REPLY_ENABLED)
	if (menuNum == MENU_TONE_REPLY)
	{
		return TONEREPLY_MAIN;
	}
#endif
#if defined(SFR_UI_ENABLED)
	if (menuNum == MENU_SFR)
	{
		return MAIN_MENU_SFR_NAME;
	}
#endif
	*hasPrompt = true;
	return (currentLanguage->LANGUAGE_NAME + (menuDataGlobal.currentMenuList[mNum].stringOffset * LANGUAGE_TEXTS_LENGTH));
}

static void drawGridTile(int mNum, bool selected)
{
	int x = menuGridCellX(menuGridCellOf(mNum));
	int y = menuGridCellY(menuGridCellOf(mNum));
	int menuNum = menuDataGlobal.currentMenuList[mNum].menuNum;
	uint8_t icon = MENU_GRID_ICON_OTHER;
	uint32_t rgb = MENU_GRID_OTHER_RGB;
	uint16_t fg, bg, tile;

	for (size_t i = 0; i < (sizeof(menuGridStyles) / sizeof(menuGridStyles[0])); i++)
	{
		if (menuGridStyles[i].menuNum == menuNum)
		{
			icon = menuGridStyles[i].icon;
			rgb = menuGridStyles[i].rgb;
			break;
		}
	}

	displayThemeResetToDefault();
	displayGetForegroundAndBackgroundColours(&fg, &bg);
	tile = displayConvertRGB888ToNative(rgb);

	if (selected)
	{
		// Рамка -- кольором тексту теми: на темній це білий, на світлій -- темний (білу там не було б видно)
		const int outer = MENU_GRID_FRAME + MENU_GRID_FRAME_GAP;
		const int inner = MENU_GRID_FRAME_GAP;

		displayFillRoundRect(x - outer, y - outer, MENU_GRID_TILE + (2 * outer), MENU_GRID_TILE + (2 * outer), MENU_GRID_TILE_RADIUS + outer, true);
		displayFillRoundRect(x - inner, y - inner, MENU_GRID_TILE + (2 * inner), MENU_GRID_TILE + (2 * inner), MENU_GRID_TILE_RADIUS + inner, false);
	}

	displaySetForegroundAndBackgroundColours(tile, bg);
	displayFillRoundRect(x, y, MENU_GRID_TILE, MENU_GRID_TILE, MENU_GRID_TILE_RADIUS, true);
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(0xFFFFFFU), tile);
	displayDrawXBitmap(x + MENU_GRID_ICON_OFFSET, y + MENU_GRID_ICON_OFFSET, menuGridIcons[icon], MENU_GRID_ICON_SIZE, MENU_GRID_ICON_SIZE, true);
	displayThemeResetToDefault();
}

static void updateGridScreen(bool isFirstRun)
{
	int numItems = menuDataGlobal.numItems;
	int current = menuDataGlobal.currentItemIndex;
	int page = menuGridPageOf(current);
	int pages = menuGridPageCount(numItems);
	int first = page * MENU_GRID_PER_PAGE;
	bool hasPrompt;
	const char *name;

	displayThemeResetToDefault();
	displayClearBuf();
	refreshGridStatus(true);

	for (int mNum = first; (mNum < numItems) && (mNum < (first + MENU_GRID_PER_PAGE)); mNum++)
	{
		drawGridTile(mNum, (mNum == current));
	}

	name = gridItemName(current, &hasPrompt);
	displayPrintCentered(MENU_GRID_NAME_Y, name, FONT_SIZE_3);

	// Крапки сторінок: поточна -- залита, решта -- контуром
	for (int p = 0; p < pages; p++)
	{
		int x = ((DISPLAY_SIZE_X - (((pages - 1) * MENU_GRID_DOT_STEP) + MENU_GRID_DOT)) / 2) + (p * MENU_GRID_DOT_STEP);

		if (p == page)
		{
			displayFillRect(x, MENU_GRID_DOTS_Y, MENU_GRID_DOT, MENU_GRID_DOT, false);
		}
		else
		{
			displayDrawRect(x, MENU_GRID_DOTS_Y, MENU_GRID_DOT, MENU_GRID_DOT, true);
		}
	}

	if (!isFirstRun)
	{
		voicePromptsInit();
	}
	if (hasPrompt)
	{
		voicePromptsAppendLanguageString(name);
	}
	promptsPlayNotAfterTx();

	displayRender();
}

/* Статус-рядок. force -- частина повного малювання (на LCD його виштовхне displayRender()); інакше оновлення за таймером:
 * лише рядки 0..15 і лише коли поверх меню нема картки сповіщення. */
static void refreshGridStatus(bool force)
{
	static ticksTimer_t statusTimer = { 0, 0 };

	if ((force == false) && (ticksTimerHasExpired(&statusTimer) == false))
	{
		return;
	}
	ticksTimerStart(&statusTimer, 500U);

	if (force)
	{
		uiUtilityRenderMenuStatus();
	}
	else if (uiNotificationIsVisible() == false)
	{
		uiUtilityRenderMenuStatus();
		displayRenderRows(0, (MENU_GRID_STATUS_HEIGHT / 8));
	}
}
#endif

static void updateScreen(bool isFirstRun)
{
#if defined(MENU_GRID_ENABLED)
	// R139: плитки -- лише головне меню; «Контакти», «Налаштування» й решта списків -- як були
	if (menuSystemGetCurrentMenuNumber() == MENU_MAIN_MENU)
	{
		updateGridScreen(isFirstRun);
		return;
	}
#endif

	int mNum;
	const char *mName = currentLanguage->menu;

	displayClearBuf();

	// Apply some menu title override(s)
	switch (menuSystemGetCurrentMenuNumber())
	{
		case MENU_CONTACTS_MENU:
			mName = currentLanguage->contacts;
			break;
		case MENU_OPTIONS:
			mName = currentLanguage->options;
			break;
	}

	menuDisplayTitle(mName);

	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		mNum = menuGetMenuOffset(menuDataGlobal.numItems, i);
		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
		{
			continue;
		}
		else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
		{
			break;
		}

		if (mNum < menuDataGlobal.numItems)
		{
			if (menuDataGlobal.currentMenuList[mNum].stringOffset >= 0)
			{
				const char *menuName = (currentLanguage->LANGUAGE_NAME + (menuDataGlobal.currentMenuList[mNum].stringOffset * LANGUAGE_TEXTS_LENGTH));
#if defined(ENABLE_ROAM_RETRY)
				// R59: «Роумінг» -- текст не з мовної таблиці. Голосова підказка за вказівником на таблицю тут не можлива (різниця адрес
				// дала б сміттєвий номер підказки), тож для цього пункту підказку не додаємо.
				bool isRoamItem = (menuDataGlobal.currentMenuList[mNum].menuNum == MENU_ROAM);

				if (isRoamItem)
				{
					menuName = ROAM_MENU_NAME;
				}
#endif
#if defined(RXGROUP_UI_ENABLED)
				// R65B: «Списки прийому» -- текст не з мовної таблиці (rxgroup_ua.h); голосової підказки нема, як і в «Роумінгу».
				bool isRxgItem = (menuDataGlobal.currentMenuList[mNum].menuNum == MENU_RXGROUPS);

				if (isRxgItem)
				{
					menuName = RXG_MENU_NAME;
				}
#endif
#if defined(TONE_REPLY_ENABLED)
				// R100: «Тон-відгук» -- текст не з мовної таблиці (tonereply_ua.h); голосової підказки нема, як і в «Роумінгу».
				bool isToneItem = (menuDataGlobal.currentMenuList[mNum].menuNum == MENU_TONE_REPLY);

				if (isToneItem)
				{
					menuName = TONEREPLY_MAIN;
				}
#endif
				menuDisplayEntry(i, mNum, menuName, 0, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_COLOUR_NONE, THEME_ITEM_BG);

				if (i == 0)
				{
					if (!isFirstRun)
					{
						voicePromptsInit();
					}

#if defined(TONE_REPLY_ENABLED)
					if (isToneItem == false)
					{
#endif
#if defined(ENABLE_ROAM_RETRY)
					if ((isRoamItem == false)
#if defined(RXGROUP_UI_ENABLED)
							&& (isRxgItem == false)
#endif
							)
					{
						voicePromptsAppendLanguageString(menuName);
					}
#elif defined(RXGROUP_UI_ENABLED)
					if (isRxgItem == false)
					{
						voicePromptsAppendLanguageString(menuName);
					}
#else
					voicePromptsAppendLanguageString(menuName);
#endif
#if defined(TONE_REPLY_ENABLED)
					}
#endif
					promptsPlayNotAfterTx();
				}
			}
		}
	}

	displayRender();
}

static void handleEvent(uiEvent_t *ev)
{
	if (ev->events & BUTTON_EVENT)
	{
		if (repeatVoicePromptOnSK1(ev))
		{
			return;
		}
	}

	if (ev->events & FUNCTION_EVENT)
	{
		if (ev->function == FUNC_REDRAW)
		{
			updateScreen(false);
		}
		else if ((QUICKKEY_TYPE(ev->function) == QUICKKEY_MENU) && (QUICKKEY_ENTRYID(ev->function) < menuDataGlobal.numItems))
		{
			menuDataGlobal.currentItemIndex = QUICKKEY_ENTRYID(ev->function);
			updateScreen(false);
		}
		return;
	}

#if defined(MENU_GRID_ENABLED)
	// R146: у плитках ▲/▼ -- змійкою по колонках (menu_grid.h), а валкодер (нижче) -- по рядах, по одному пункту
	if ((menuSystemGetCurrentMenuNumber() == MENU_MAIN_MENU) && (menuDataGlobal.numItems > 0) &&
			(KEYCHECK_PRESS(ev->keys, KEY_DOWN) || KEYCHECK_PRESS(ev->keys, KEY_UP)))
	{
		menuDataGlobal.currentItemIndex = menuGridColumnStep(menuDataGlobal.currentItemIndex, menuDataGlobal.numItems, (KEYCHECK_PRESS(ev->keys, KEY_DOWN) ? 1 : -1));
		updateScreen(false);
		menuDisplayListExitCode |= MENU_STATUS_LIST_TYPE;
	}
	else
#endif
	if (KNOB_LIST_DOWN(ev->keys))
	{
		menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, menuDataGlobal.numItems);
		updateScreen(false);
		menuDisplayListExitCode |= MENU_STATUS_LIST_TYPE;
	}
	else if (KNOB_LIST_UP(ev->keys))
	{
		menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, menuDataGlobal.numItems);
		updateScreen(false);
		menuDisplayListExitCode |= MENU_STATUS_LIST_TYPE;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		if (menuDataGlobal.currentMenuList[menuDataGlobal.currentItemIndex].menuNum != -1)
		{
			menuSystemPushNewMenu(menuDataGlobal.currentMenuList[menuDataGlobal.currentItemIndex].menuNum);
		}
		return;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		menuSystemPopPreviousMenu();
		return;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_STAR) && (menuSystemGetCurrentMenuNumber() == MENU_MAIN_MENU))
	{
		keypadLocked = true;
		menuSystemPopAllAndDisplayRootMenu();
		menuSystemPushNewMenu(UI_LOCK_SCREEN);
		return;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH) && (menuSystemGetCurrentMenuNumber() == MENU_MAIN_MENU))
	{
		PTTLocked = !PTTLocked;
		menuSystemPopAllAndDisplayRootMenu();
		menuSystemPushNewMenu(UI_LOCK_SCREEN);
		return;
	}
	else if (KEYCHECK_SHORTUP_NUMBER(ev->keys) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2)))
	{
#if defined(CODEPLUG_MENU_ENABLED) || defined(ENABLE_ROAM_RETRY)   /* R59: «Роумінг» теж має ID > 31 */
		/* R46: QuickKey зберігає ID меню в 5 бітах (QUICKKEY_MENUID), тож для меню з ID > 31 (наше «Канали», за межею швидких клавіш) QUICKKEY_MENUVALUE записало б ID & 0x1F --
		 * швидку клавішу на ЧУЖЕ меню. Такі пункти не запам'ятовуємо. */
		if ((menuDataGlobal.currentMenuList[menuDataGlobal.currentItemIndex].menuNum != -1) && (menuDataGlobal.currentMenuList[menuDataGlobal.currentItemIndex].menuNum <= 31))
#else
		if (menuDataGlobal.currentMenuList[menuDataGlobal.currentItemIndex].menuNum != -1)
#endif
		{
			saveQuickkeyMenuIndex(ev->keys.key, menuDataGlobal.currentMenuList[menuDataGlobal.currentItemIndex].menuNum, 0, 0);
		}
		return;
	}
}
