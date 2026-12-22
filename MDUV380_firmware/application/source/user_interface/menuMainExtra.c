/*
 * menuMainExtra.c -- SFR-UI (2026-12-21): екрани плиток головного меню «Hotspot» і «Ретрансляція» (опис -- menu_main_extra.h).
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
#include "functions/parrot.h"
#include "functions/callReplay.h"
#include <string.h>

#if defined(MAIN_MENU_EXTRA_ENABLED)

#if defined(SFR_ENABLED)
#define MME_FAR SFR_TEST_FAR   // флеш до кодека майже повний -- код екранів за кодеком, як і решта SFR
#elif defined(PARROT_ENABLED)
#define MME_FAR PARROT_FAR     // те саме для збірки з Parrot без SFR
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

// ---- «Ретрансляція» (2026-12-22, була «SFR ретранслятор»): Режим Off / Parrot / SFR, у Parrot -- ще «Затримка» ----------------------
// Режими разом не працюють: зелена зберігає вибраний і вимикає інший. Зберігається між вмиканнями рації (SFR -- біт 8 банку 0,
// Parrot -- custom-data блок 23). ◄ / ► міняє значення, ▲ / ▼ -- рядок (у Parrot їх два; з одним рядком ▲ / ▼ теж міняють значення).
#if defined(SFR_UI_ENABLED)
#define RPT_OFF     0U
#define RPT_PARROT  1U
#define RPT_SFR     2U

static uint8_t s_rptMode;
static uint8_t s_rptDelay;
static bool    s_rptSaveErr;

MME_FAR static bool rptModeAvailable(uint8_t m)
{
	if (m == RPT_OFF)
	{
		return true;
	}
#if defined(PARROT_ENABLED)
	if (m == RPT_PARROT)
	{
		return true;
	}
#endif
#if defined(SFR_ENABLED)
	if (m == RPT_SFR)
	{
		return true;
	}
#endif
	return false;
}

MME_FAR static uint8_t rptCurrentMode(void)
{
#if defined(SFR_ENABLED)
	if (sfrUserIsOn())
	{
		return RPT_SFR;
	}
#endif
#if defined(PARROT_ENABLED)
	if (parrotIsEnabled())
	{
		return RPT_PARROT;
	}
#endif
	return RPT_OFF;
}

MME_FAR static int rptRows(void)
{
	return ((s_rptMode == RPT_PARROT) ? 2 : 1);
}

MME_FAR static void rptDraw(void)
{
	char buf[SCREEN_LINE_BUFFER_SIZE];
	int rows = rptRows();

	displayClearBuf();
	menuDisplayTitle(MAIN_MENU_SFR_NAME);
	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		int mNum = menuGetMenuOffset(rows, i);
		const char *label;

		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY) { continue; }
		if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)   { break; }
		if (mNum == 0)
		{
			label = MAIN_MENU_EXTRA_MODE;
			snprintf(buf, sizeof(buf), "%s:%s", label, ((s_rptMode == RPT_PARROT) ? MAIN_MENU_RPT_PARROT : ((s_rptMode == RPT_SFR) ? MAIN_MENU_RPT_SFR : currentLanguage->off)));
		}
		else
		{
			label = MAIN_MENU_RPT_DELAY;
			snprintf(buf, sizeof(buf), "%s:%u%s", label, (unsigned)s_rptDelay, MAIN_MENU_RPT_SEC);
		}
		menuDisplayEntry(i, mNum, buf, (int32_t)(strlen(label) + 1), THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	}
#if defined(PARROT_ENABLED)
	if ((s_rptMode == RPT_PARROT) && (callReplayIsRecordingEnabled() == false))
	{
		displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
		displayPrintCentered(96, MAIN_MENU_RPT_NEED_REC1, FONT_SIZE_1);
		displayPrintCentered(110, MAIN_MENU_RPT_NEED_REC2, FONT_SIZE_1);
		displayThemeResetToDefault();
	}
#endif
	if (s_rptSaveErr)
	{
		displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
		displayPrintCentered(96, MAIN_MENU_RPT_SAVE_ERR, FONT_SIZE_1);
		displayThemeResetToDefault();
	}
	displayRender();
}

MME_FAR static void rptChange(int dir)
{
	if ((menuDataGlobal.currentItemIndex == 1) && (s_rptMode == RPT_PARROT))
	{
#if defined(PARROT_ENABLED)
		if ((dir > 0) && (s_rptDelay < PARROT_DELAY_MAX_S))
		{
			s_rptDelay++;
		}
		else if ((dir < 0) && (s_rptDelay > PARROT_DELAY_MIN_S))
		{
			s_rptDelay--;
		}
#endif
		return;
	}
	// Режим: по колу Off -> Parrot -> SFR, пропускаючи відсутні в цій збірці
	for (int n = 0; n < 3; n++)
	{
		s_rptMode = (uint8_t)((s_rptMode + ((dir > 0) ? 1U : 2U)) % 3U);
		if (rptModeAvailable(s_rptMode))
		{
			break;
		}
	}
	menuDataGlobal.numItems = rptRows();
	if (menuDataGlobal.currentItemIndex >= menuDataGlobal.numItems)
	{
		menuDataGlobal.currentItemIndex = 0;
	}
}

MME_FAR static bool rptSave(void)
{
	bool ok = true;

#if defined(PARROT_ENABLED)
	// Спершу вимкнути той, що не вибрано, потім увімкнути вибраний -- разом вони не працюють ні миті
	if (parrotSave((s_rptMode == RPT_PARROT), s_rptDelay) == false)
	{
		ok = false;
	}
#endif
#if defined(SFR_ENABLED)
	{
		bool sfrOn = (s_rptMode == RPT_SFR);

		if (sfrOn != sfrUserIsOn())
		{
			sfrUserSet(sfrOn);
		}
#if defined(STM32F405xx)
		if (settingsIsOptionBitSet(BIT_SFR_ENABLED) != sfrOn)
		{
			settingsSetOptionBit(BIT_SFR_ENABLED, sfrOn);
			settingsSaveIfNeeded(true);
		}
#endif
	}
#endif
	return ok;
}

MME_FAR menuStatus_t menuSfr(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		s_rptMode = rptCurrentMode();
#if defined(PARROT_ENABLED)
		s_rptDelay = parrotDelayS();
#else
		s_rptDelay = 0U;
#endif
		s_rptSaveErr = false;
		menuDataGlobal.currentItemIndex = 0;
		menuDataGlobal.numItems = rptRows();
		rptDraw();
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}

	if (ev->hasEvent && (ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		rptDraw();
		return MENU_STATUS_SUCCESS;
	}

	if ((ev->hasEvent == false) || ((ev->events & KEY_EVENT) == 0))
	{
		return MENU_STATUS_SUCCESS;
	}

	if ((rptRows() > 1) && (KEYCHECK_PRESS(ev->keys, KEY_DOWN) || KEYCHECK_PRESS(ev->keys, KEY_UP)))
	{
		if (KEYCHECK_PRESS(ev->keys, KEY_DOWN))
		{
			menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, rptRows());
		}
		else
		{
			menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, rptRows());
		}
		rptDraw();
		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}

	int k = extraKeys(ev);

	switch (k)
	{
		case 1:
		case -1:
			rptChange(k);
			s_rptSaveErr = false;
			rptDraw();
			break;
		case 2:
			if (rptSave())
			{
				menuSystemPopPreviousMenu();
			}
			else
			{
				s_rptSaveErr = true;   // флеш не записано -- лишаємось на екрані, щоб було видно
				rptDraw();
			}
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
