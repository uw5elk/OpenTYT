/*
 * menuMainExtra.c -- SFR-UI (2026-12-21): екрани плиток головного меню «Hotspot» і «SFR ретранслятор» (опис -- menu_main_extra.h).
 *
 * Обидва екрани -- один рядок «Режим:значення». Валкодер або ◄ / ► міняє значення, зелена -- зберегти й вийти, червона --
 * вийти без змін (як «Доступ RCTL»: випадковий поворот валкодера дорогою не вмикає передачу).
 */
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "functions/settings.h"
#include "functions/sfr_test.h"
#include <string.h>

#if defined(MAIN_MENU_EXTRA_ENABLED)

#if defined(SFR_TEST)
#define MME_FAR SFR_TEST_FAR   // флеш до кодека майже повний -- код екранів за кодеком, як і решта SFR
#else
#define MME_FAR
#endif

MME_FAR static void drawOneRow(const char *title, const char *value)
{
	char buf[SCREEN_LINE_BUFFER_SIZE];

	displayClearBuf();
	menuDisplayTitle(title);
	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		int mNum = menuGetMenuOffset(1, i);

		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY) { continue; }
		if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)   { break; }
		snprintf(buf, sizeof(buf), "%s:%s", MAIN_MENU_EXTRA_MODE, value);
		menuDisplayEntry(i, mNum, buf, (int32_t)(strlen(MAIN_MENU_EXTRA_MODE) + 1), THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	}
	displayRender();
}

// Спільна обробка клавіш. Повертає: -1 -- змінити вниз, +1 -- вгору, 2 -- зелена, 3 -- червона, 0 -- нічого
MME_FAR static int extraKeys(uiEvent_t *ev)
{
	if ((ev->hasEvent == false) || ((ev->events & KEY_EVENT) == 0))
	{
		return 0;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_DOWN))
	{
		return 1;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_LEFT) || KEYCHECK_PRESS(ev->keys, KEY_UP))
	{
		return -1;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		return 2;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		return 3;
	}
	return 0;
}

// ---- «Hotspot»: Режим Off / MMDVM / BlueDV (nonVolatileSettings.hotspotType, як було в «Загальних опціях») --------
static uint8_t s_hsType;

MME_FAR static void hotspotDraw(void)
{
	const char *v;

	if (uiDataGlobal.dmrDisabled)
	{
		v = currentLanguage->n_a;
	}
	else
	{
		v = (s_hsType == HOTSPOT_TYPE_OFF) ? currentLanguage->off : ((s_hsType == HOTSPOT_TYPE_BLUEDV) ? "BlueDV" : "MMDVM");
	}
	drawOneRow(MAIN_MENU_HOTSPOT_TITLE, v);
}

MME_FAR menuStatus_t menuHotspotSetup(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		s_hsType = nonVolatileSettings.hotspotType;
		menuDataGlobal.currentItemIndex = 0;
		menuDataGlobal.numItems = 1;
		hotspotDraw();
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}

	if (ev->hasEvent && (ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		hotspotDraw();
		return MENU_STATUS_SUCCESS;
	}

	switch (extraKeys(ev))
	{
		case 1:
			if ((uiDataGlobal.dmrDisabled == false) && (s_hsType < HOTSPOT_TYPE_BLUEDV))
			{
				s_hsType++;
				hotspotDraw();
			}
			break;
		case -1:
			if ((uiDataGlobal.dmrDisabled == false) && (s_hsType > HOTSPOT_TYPE_OFF))
			{
				s_hsType--;
				hotspotDraw();
			}
			break;
		case 2:
			if (s_hsType != nonVolatileSettings.hotspotType)
			{
				settingsSet(nonVolatileSettings.hotspotType, s_hsType);
				settingsSaveIfNeeded(true);
			}
			menuSystemPopPreviousMenu();
			break;
		case 3:
			menuSystemPopPreviousMenu();
			break;
		default:
			break;
	}
	return MENU_STATUS_SUCCESS;
}

// ---- «SFR ретранслятор»: Режим Off / On (не зберігається, після вмикання рації -- Off) --------------------------------
#if defined(SFR_UI_ENABLED)
static bool s_sfrOn;

MME_FAR static void sfrDraw(void)
{
	drawOneRow(MAIN_MENU_SFR_NAME, (s_sfrOn ? currentLanguage->on : currentLanguage->off));
}

MME_FAR menuStatus_t menuSfr(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		s_sfrOn = sfrUserIsOn();
		menuDataGlobal.currentItemIndex = 0;
		menuDataGlobal.numItems = 1;
		sfrDraw();
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}

	if (ev->hasEvent && (ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		sfrDraw();
		return MENU_STATUS_SUCCESS;
	}

	switch (extraKeys(ev))
	{
		case 1:
		case -1:
			s_sfrOn = !s_sfrOn;
			sfrDraw();
			break;
		case 2:
			if (s_sfrOn != sfrUserIsOn())
			{
				sfrUserSet(s_sfrOn);
			}
#if defined(STM32F405xx)
			if (settingsIsOptionBitSet(BIT_SFR_ENABLED) != s_sfrOn)
			{
				settingsSetOptionBit(BIT_SFR_ENABLED, s_sfrOn);   // 22.12: стан зберігається між вмиканнями рації
				settingsSaveIfNeeded(true);
			}
#endif
			menuSystemPopPreviousMenu();
			break;
		case 3:
			menuSystemPopPreviousMenu();
			break;
		default:
			break;
	}
	return MENU_STATUS_SUCCESS;
}
#endif // SFR_UI_ENABLED

#endif // MAIN_MENU_EXTRA_ENABLED
