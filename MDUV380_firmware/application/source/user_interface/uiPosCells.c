/*
 * uiPosCells.c -- R132-POSCELLS: екран «Інфо рації -> Локація» як список 8 комірок. Опис і клавіші -- user_interface/uiPosCells.h.
 */
#include "user_interface/uiPosCells.h"

#if defined(POS_CELLS)
#include <string.h>
#include <stdio.h>
#include "user_interface/uiGlobals.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/languages/poscells_ua.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/roaming_gate.h"   /* ROAMING_EFFECTIVE() */
#include "user_interface/uiNameEditor.h"   /* UI_NAME_EDITOR -- лише коли збірка має спільний редактор назви */

#define PUI_BUF          (uiDataGlobal.MessageBox.message)
#define PUI_MODE         (PUI_BUF[28])
#define PUI_CURSOR       (PUI_BUF[29])
#define PUI_MODE_LIST    0
#define PUI_MODE_NAME    1

static uint8_t cursorGet(void)
{
	return (PUI_CURSOR < POSC_COUNT) ? PUI_CURSOR : 0U;
}

uint8_t posCellsUiCursor(void)
{
	return cursorGet();
}

bool posCellsUiNameEditorOn(void)
{
#if defined(UI_NAME_EDITOR)
	return ((PUI_MODE == PUI_MODE_NAME) && (NAME_ED_ACTIVE(PUI_BUF) == 1));
#else
	return false;
#endif
}

void posCellsUiOpen(void)
{
	posCellsBlock_t b;

#if defined(UI_NAME_EDITOR)
	nameEdClose(PUI_BUF);   /* буфер -- чужа пам'ять: редактор назви закрито */
#endif
	PUI_MODE = PUI_MODE_LIST;
	(void)posCellsLoad(&b);
	PUI_CURSOR = (b.active < POSC_COUNT) ? b.active : 0U;
}

void posCellsUiSelectHemisphere(bool *southern, bool *western)
{
	posCellsBlock_t b;
	uint8_t i = cursorGet();

	(void)posCellsLoad(&b);
	*southern = (posCellIsValid(&b, i) && ((b.cell[i].lat & 0x80000000U) != 0U));
	*western = (posCellIsValid(&b, i) && ((b.cell[i].lon & 0x80000000U) != 0U));
}

/* Те саме, що після стокового запису «Локації» (menuRadioInfos.c): дзеркало + кеші, і «позицію змінено» для автоперемикання роумінгу за відстанню. */
static void afterChange(const posCellsBlock_t *b)
{
	posCellsMirror(b, true);

	/* Roaming is enabled, and root menu is Channel mode => trigger distance sorting (як стоково). */
	if ((ROAMING_EFFECTIVE() != ROAMING_OFF) &&
			(menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) &&
#if defined(DUAL_CHANNEL_ENABLED)
			(uiChannelModeDualOnVfo() == false) &&
#endif
			(CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) == false))
	{
		currentChannelData->rxFreq = 0U;
	}
}

static void coordsText(const posCellsBlock_t *b, uint8_t i, char *out, size_t len)
{
	if (posCellIsValid(b, i))
	{
		uint32_t la = b->cell[i].lat, lo = b->cell[i].lon;

		/* той самий формат, що на стоковій сторінці (buildLocationAndMaidenheadStrings): крок показу 1e-4 градуса */
		snprintf(out, len, "%02u.%04u%c %03u.%04u%c",
				(unsigned)((la & 0x7FFFFFFFU) >> 23), (unsigned)((la & 0x7FFFFFU) / 10U),
				currentLanguageGetSymbol(((la & 0x80000000U) != 0U) ? SYMBOLS_SOUTH : SYMBOLS_NORTH),
				(unsigned)((lo & 0x7FFFFFFFU) >> 23), (unsigned)((lo & 0x7FFFFFU) / 10U),
				currentLanguageGetSymbol(((lo & 0x80000000U) != 0U) ? SYMBOLS_WEST : SYMBOLS_EAST));
	}
	else
	{
		snprintf(out, len, "%s", currentLanguage->not_set);
	}
}

void posCellsUiDraw(void)
{
	posCellsBlock_t b;
	char buf[24], nm[POSC_NAME_LEN + 1U];
	uint8_t cur = cursorGet();

#if defined(UI_NAME_EDITOR)
	if (posCellsUiNameEditorOn())
	{
		snprintf(buf, sizeof(buf), POSC_REN_TITLE_FMT, (int)cur + 1);
		nameEdDraw(PUI_BUF, buf);
		return;
	}
#endif
	(void)posCellsLoad(&b);
	menuDataGlobal.currentItemIndex = cur;
	menuDataGlobal.numItems = POSC_COUNT;

	displayClearBuf();
	coordsText(&b, cur, buf, sizeof(buf));
	menuDisplayTitle(buf);   /* заголовок -- координати виділеної комірки: у рядок списку разом з назвою вони не влізають у 160 px */

	for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
	{
		int mNum = menuGetMenuOffset((int)POSC_COUNT, i);
		const char *value;
		bool isTick;

		if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
		{
			continue;
		}
		else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
		{
			break;
		}
		isTick = ((b.active == (uint8_t)mNum) && posCellIsValid(&b, (uint8_t)mNum));
		value = posCellIsValid(&b, (uint8_t)mNum) ? "" : "---";
		posCellsNameOut(&b, (uint8_t)mNum, nm);
		snprintf(buf, sizeof(buf), POSC_LIST_FMT "%s", mNum + 1, nm, value);

		int optStart = (int)strlen(buf) - (int)strlen(value);

		menuDisplayEntry(i, mNum, buf, optStart, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
		if (isTick)
		{
			uiDrawTickMark((int16_t)(DISPLAY_X_POS_MENU_TEXT_OFFSET + (optStart * 8)), (int16_t)(DISPLAY_Y_POS_MENU_ENTRY_HIGHLIGHT + (i * MENU_ENTRY_HEIGHT)),
					THEME_ITEM_FG_OPTIONS_VALUE, (mNum == menuDataGlobal.currentItemIndex));
		}
	}
}

bool posCellsUiCommit(uint32_t lat, uint32_t lon)
{
	posCellsBlock_t b;
	uint8_t cur = cursorGet();
	bool wasActive;

	if (posCellCoordsValid(lat, lon) == false)
	{
		uiNotificationShowShort(1500, POSC_MSG_BAD_COORDS, true);
		return false;
	}
	(void)posCellsLoad(&b);
	posCellsSetCoords(&b, cur, lat, lon);
	wasActive = ((b.active == cur) || (posCellsChannelCell() == cur));
	if (posCellsStore(&b) == false)
	{
		uiNotificationShowShort(1500, POSC_MSG_ERR, true);
		return false;
	}
	if (wasActive)
	{
		afterChange(&b);   /* змінили координати активної -- дзеркало й кеші */
	}
	return true;
}

#if defined(UI_NAME_EDITOR)
static void nameTitle(char *title, size_t len)
{
	snprintf(title, len, POSC_REN_TITLE_FMT, (int)cursorGet() + 1);
}

static void nameOpen(void)
{
	posCellsBlock_t b;
	char nm[POSC_NAME_LEN + 1U], title[24];

	(void)posCellsLoad(&b);
	posCellsNameOut(&b, cursorGet(), nm);
	nameEdInit(PUI_BUF, nm);
	PUI_MODE = PUI_MODE_NAME;
	nameTitle(title, sizeof(title));
	nameEdDraw(PUI_BUF, title);
}

static void nameClose(void)
{
	nameEdClose(PUI_BUF);
	PUI_MODE = PUI_MODE_LIST;
	posCellsUiDraw();
}

static void nameSave(void)
{
	posCellsBlock_t b;
	char nm[POSC_NAME_LEN + 1U];

	nameEdCommit(PUI_BUF);
	(void)posCellsLoad(&b);
	memcpy(nm, PUI_BUF, POSC_NAME_LEN);   /* редактор тримає до 16 символів -- у комірку лише перші 8 */
	nm[POSC_NAME_LEN] = 0;
	posCellsSetName(&b, cursorGet(), nm);
	if (posCellsStore(&b))
	{
		nameClose();
		uiNotificationShowShort(1500, POSC_MSG_SAVED, true);
	}
	else
	{
		uiNotificationShowShort(1500, POSC_MSG_ERR, true);   /* лишаємось у редакторі: набране не втрачено */
	}
}

static void nameEvent(uiEvent_t *ev)
{
	char title[24];

	if ((ev->events & KEY_EVENT) == 0)
	{
		return;
	}
	nameTitle(title, sizeof(title));
	if (nameEdSheetEvent(PUI_BUF, title, ev))
	{
		return;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		nameSave();
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		nameClose();
	}
	else
	{
		(void)nameEdHandleKey(PUI_BUF, title, ev);
	}
}
#endif /* UI_NAME_EDITOR */

static posUiResult_t cursorStep(int dir, bool pageAtEdge)
{
	uint8_t cur = cursorGet();

	if (dir > 0)
	{
		if (cur + 1U < POSC_COUNT)
		{
			PUI_CURSOR = (uint8_t)(cur + 1U);
		}
		else
		{
			return pageAtEdge ? POSUI_PAGE_NEXT : POSUI_CONSUMED;
		}
	}
	else
	{
		if (cur > 0U)
		{
			PUI_CURSOR = (uint8_t)(cur - 1U);
		}
		else
		{
			return pageAtEdge ? POSUI_PAGE_PREV : POSUI_CONSUMED;
		}
	}
	posCellsUiDraw();
	return POSUI_CONSUMED;
}

posUiResult_t posCellsUiEvent(uiEvent_t *ev)
{
	posCellsBlock_t b;
	uint8_t cur;

#if defined(UI_NAME_EDITOR)
	if (posCellsUiNameEditorOn())
	{
		nameEvent(ev);
		return POSUI_CONSUMED;
	}
#endif
	if ((ev->events & KEY_EVENT) == 0)
	{
		return POSUI_NONE;
	}
	cur = cursorGet();
	PUI_CURSOR = cur;

	if (KEYCHECK_PRESS(ev->keys, KEY_DOWN))
	{
		return cursorStep(+1, true);
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_UP))
	{
		return cursorStep(-1, true);
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT))   /* валкодер (menuSystem.c перетворює KEY_ROTARY_* на ПРАВОРУЧ/ЛІВОРУЧ) */
	{
		return cursorStep(+1, false);
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		return cursorStep(-1, false);
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		/* SK2 + ЗЕЛЕНА: стерти виділену комірку (навмисна комбінація, як стирання ключа AES) */
		bool wasActiveClr;

		(void)posCellsLoad(&b);
		wasActiveClr = ((b.active == cur) || (posCellsChannelCell() == cur));
		posCellsClear(&b, cur);   /* стерта активна комірка сама скидає «активна» */
		if (posCellsStore(&b))
		{
			if (wasActiveClr)
			{
				afterChange(&b);   /* стерли активну -- «Позиції нема», дзеркало й кеші */
			}
			nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;
			uiNotificationShowShort(1000, POSC_MSG_CLEARED, true);
		}
		else
		{
			nextKeyBeepMelody = (int16_t *)MELODY_NACK_BEEP;
			uiNotificationShowShort(1500, POSC_MSG_ERR, true);
		}
		posCellsUiDraw();
		return POSUI_CONSUMED;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		/* ЗЕЛЕНА: виділену комірку -- активною. Порожню активною не робимо. Запис у флеш -- лише тут (не на кожен крок валкодера). */
		(void)posCellsLoad(&b);
		if (b.active == cur)
		{
			nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;   /* вона вже активна */
		}
		else if (posCellsSetActive(&b, cur) == false)
		{
			nextKeyBeepMelody = (int16_t *)MELODY_NACK_BEEP;
			uiNotificationShowShort(1500, POSC_MSG_EMPTY, true);
		}
		else if (posCellsStore(&b))
		{
			afterChange(&b);
			nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;
		}
		else
		{
			nextKeyBeepMelody = (int16_t *)MELODY_NACK_BEEP;
			uiNotificationShowShort(1500, POSC_MSG_ERR, true);
		}
		posCellsUiDraw();
		return POSUI_CONSUMED;
	}
#if defined(UI_NAME_EDITOR)
	if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH))
	{
		nameOpen();
		return POSUI_CONSUMED;
	}
#endif
	return POSUI_NONE;
}

#endif /* POS_CELLS */
