/*
 * uiPosCells.c -- R132-POSCELLS / R137-POSMENU: список 8 комірок «Моя позиція» («APRS -> Налаштування -> Позиція»). Опис і клавіші -- user_interface/uiPosCells.h.
 */
#include "user_interface/uiPosCells.h"

#if defined(POS_CELLS)
#include <string.h>
#include <stdio.h>
#include "user_interface/uiGlobals.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/languages/poscells_ua.h"
#include "user_interface/menuAprsStations.h"   /* APRS_LIST_ROWS / APRS_LIST_COLS -- той самий список, що в решті меню APRS */
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/voicePrompts.h"
#include "functions/roaming_gate.h"   /* ROAMING_EFFECTIVE() */
#include "user_interface/uiNameEditor.h"   /* UI_NAME_EDITOR -- лише коли збірка має спільний редактор назви */

#define PUI_BUF          (uiDataGlobal.MessageBox.message)
#define PUI_MODE         (PUI_BUF[28])
#define PUI_CURSOR       (PUI_BUF[29])
#define PUI_MODE_LIST    0
#define PUI_MODE_NAME    1
#define PUI_MODE_DIGITS  2
#define PUI_MODE_EDIT    3    /* R140: редактор наявних координат («*»): усі 13 цифр на місці, курсор по них */

/* набір координат -- у тих самих байтах, що й редактор назви (режими взаємовиключні) */
#define PUI_DIGITS       (PUI_BUF)          /* [0..12] цифри + 0 */
#define PUI_LEN          (PUI_BUF[14])
#define PUI_HEMI         (PUI_BUF[15])
#define PUI_POS          (PUI_BUF[16])      /* R140: цифра під курсором редактора, 0..12 */
#define PUI_HEMI_SOUTH   0x01
#define PUI_HEMI_WEST    0x02
#define PUI_COORD_LEN    13

#define PUI_ROW_EXTRA    ((uint8_t)POSC_COUNT)          /* «Неточність» -- під комірками */
#define PUI_ROWS         ((int)POSC_COUNT + 1)
#define PUI_HINT_Y       116                            /* той самий рядок підказки, що в «APRS -> Налаштування» */

static uint8_t cursorGet(void)
{
	return ((uint8_t)PUI_CURSOR < (uint8_t)PUI_ROWS) ? (uint8_t)PUI_CURSOR : 0U;
}

static bool nameEditorOn(void)
{
#if defined(UI_NAME_EDITOR)
	return ((PUI_MODE == PUI_MODE_NAME) && (NAME_ED_ACTIVE(PUI_BUF) == 1));
#else
	return false;
#endif
}

static bool digitsOn(void)
{
	return ((PUI_MODE == PUI_MODE_DIGITS) && (PUI_LEN > 0) && (PUI_LEN <= PUI_COORD_LEN));
}

static bool editOn(void)
{
	return ((PUI_MODE == PUI_MODE_EDIT) && (PUI_LEN == PUI_COORD_LEN) && ((uint8_t)PUI_POS < PUI_COORD_LEN));
}

/* R140: цифри з збереженої частини fixed32: deg (w знаків) і 4 знаки дробу (крок показу 1e-4 градуса). */
static void digitsFromPart(char *d, uint32_t v, int w)
{
	uint32_t n = (((v & 0x7FFFFFFFU) >> 23) * 10000U) + ((v & 0x7FFFFFU) / 10U);

	for (int i = w + 3; i >= 0; i--)
	{
		d[i] = (char)('0' + (n % 10U));
		n /= 10U;
	}
}

/* R140: «*» на комірці -- редактор із поточними координатами й N/S, E/W; порожня комірка -- нулі. */
static void editOpen(uint8_t cur)
{
	posCellsBlock_t b;
	uint32_t lat = 0U, lon = 0U;

	(void)posCellsLoad(&b);
	if (posCellIsValid(&b, cur))
	{
		lat = b.cell[cur].lat;
		lon = b.cell[cur].lon;
	}
	digitsFromPart(PUI_BUF, lat, 2);
	digitsFromPart(PUI_BUF + 6, lon, 3);
	PUI_DIGITS[PUI_COORD_LEN] = 0;
	PUI_LEN = PUI_COORD_LEN;
	PUI_HEMI = (char)((((lat & 0x80000000U) != 0U) ? PUI_HEMI_SOUTH : 0) | (((lon & 0x80000000U) != 0U) ? PUI_HEMI_WEST : 0));
	PUI_POS = 0;
	PUI_MODE = PUI_MODE_EDIT;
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

/* Те саме, що після стокового запису «Локації»: дзеркало + кеші, і «позицію змінено» для автоперемикання роумінгу за відстанню. */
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

static char hemiChar(bool west)
{
	if (west)
	{
		return currentLanguageGetSymbol(((PUI_HEMI & PUI_HEMI_WEST) != 0) ? SYMBOLS_WEST : SYMBOLS_EAST);
	}
	return currentLanguageGetSymbol(((PUI_HEMI & PUI_HEMI_SOUTH) != 0) ? SYMBOLS_SOUTH : SYMBOLS_NORTH);
}

/* Набір 13 цифр «DD.DDDD» + «DDD.DDDD» -- та сама маска, що на стоковій сторінці «Локація». */
static void digitsDraw(void)
{
	char buf[24];
	int pos = 0;
#if defined(HAS_COLOURS)
	bool dblHeight = UI_USES_DOUBLE_HEIGHT();
#else
	const bool dblHeight = false;
#endif

	snprintf(buf, sizeof(buf), "__.____%c ___.____%c", hemiChar(false), hemiChar(true));
	for (int i = 0; i < PUI_LEN; i++)
	{
		buf[pos++] = PUI_DIGITS[i];
		if ((pos == 2) || (pos == 12))
		{
			pos++;
		}
		else if (pos == 7)
		{
			pos += 2;
		}
	}

	displayClearBuf();
	{
		char title[24];

		snprintf(title, sizeof(title), POSC_COORD_TITLE_FMT, (int)cursorGet() + 1);
		menuDisplayTitle(title);
	}
	displayThemeApply(THEME_ITEM_FG_TEXT_INPUT, THEME_ITEM_BG);
	displayPrintCenteredDoubleHeight((int16_t)((DISPLAY_SIZE_Y / 2) - (dblHeight ? FONT_SIZE_3_HEIGHT : (FONT_SIZE_3_HEIGHT / 2))), buf, FONT_SIZE_3, dblHeight);
	if (editOn())
	{
		/* R140: цифра під курсором -- інверсно; місце в рядку «DD.DDDDx DDD.DDDDx» (крапки, літера й пробіл пропускаються) */
		int d = (int)PUI_POS;
		int at = d + ((d >= 2) ? 1 : 0) + ((d >= 6) ? 2 : 0) + ((d >= 9) ? 1 : 0);
		int16_t x = (int16_t)(((DISPLAY_SIZE_X - ((int)strlen(buf) * 8)) / 2) + (at * 8));
		int16_t y = (int16_t)((DISPLAY_SIZE_Y / 2) - (FONT_SIZE_3_HEIGHT / 2));
		char one[2] = { buf[at], 0 };

		displayFillRect(x, y, 8, FONT_SIZE_3_HEIGHT, false);
		(void)displayPrintCore(x, y, one, FONT_SIZE_3, TEXT_ALIGN_LEFT, true);
	}
	displayThemeResetToDefault();
	if (editOn())
	{
		displayPrintAt(0, PUI_HINT_Y - 12, POSC_HINT_EDIT, FONT_SIZE_1);
	}
	displayPrintAt(0, PUI_HINT_Y, POSC_HINT_COORD, FONT_SIZE_1);
}

static void listDraw(const char *extraRow, int extraOpt)
{
	posCellsBlock_t b;
	char buf[24], nm[POSC_NAME_LEN + 1U];
	int cur = (int)cursorGet();
	int saved = menuDataGlobal.currentItemIndex;
	int top = cur - 2;   /* вікно -- як menuAprsListDraw(): виділений близько верху, на краях впирається в межі списку */

	if (top > (PUI_ROWS - APRS_LIST_ROWS))
	{
		top = PUI_ROWS - APRS_LIST_ROWS;
	}
	if (top < 0)
	{
		top = 0;
	}

	(void)posCellsLoad(&b);
	displayClearBuf();
	if (cur < (int)POSC_COUNT)
	{
		coordsText(&b, (uint8_t)cur, buf, sizeof(buf));
		menuDisplayTitle(buf);   /* заголовок -- координати виділеної комірки: у рядок списку разом з назвою вони не влізають у 160 px */
	}
	else
	{
		menuDisplayTitle(POSC_TITLE);
	}

	menuDataGlobal.currentItemIndex = cur;   /* menuDisplayEntry() виділяє пункт з цим номером; повертаємо нижче (там позиція списку меню «APRS») */
	for (int k = 0; (k < APRS_LIST_ROWS) && ((top + k) < PUI_ROWS); k++)
	{
		int n = top + k;
		int optStart;
		bool isTick = false;

		if (n < (int)POSC_COUNT)
		{
			const char *value = posCellIsValid(&b, (uint8_t)n) ? "" : "---";

			posCellsNameOut(&b, (uint8_t)n, nm);
			snprintf(buf, sizeof(buf), POSC_LIST_FMT "%s", n + 1, nm, value);
			optStart = (int)strlen(buf) - (int)strlen(value);
			isTick = ((b.active == (uint8_t)n) && posCellIsValid(&b, (uint8_t)n));
		}
		else
		{
			snprintf(buf, sizeof(buf), "%s", extraRow);
			optStart = extraOpt;
		}
		buf[APRS_LIST_COLS] = 0;
		menuDisplayEntry(k - 3, n, buf, optStart, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
		if (isTick)
		{
			uiDrawTickMark((int16_t)(DISPLAY_X_POS_MENU_TEXT_OFFSET + (optStart * 8)), (int16_t)(DISPLAY_Y_POS_MENU_ENTRY_HIGHLIGHT + ((k - 3) * MENU_ENTRY_HEIGHT)),
					THEME_ITEM_FG_OPTIONS_VALUE, (n == cur));
		}
	}
	menuDataGlobal.currentItemIndex = saved;
	displayPrintAt(0, PUI_HINT_Y, (cur < (int)POSC_COUNT) ? POSC_HINT_CELL : POSC_HINT_EXTRA, FONT_SIZE_1);
}

void posCellsUiDraw(const char *extraRow, int extraOpt)
{
#if defined(UI_NAME_EDITOR)
	if (nameEditorOn())
	{
		char title[24];

		snprintf(title, sizeof(title), POSC_REN_TITLE_FMT, (int)cursorGet() + 1);
		nameEdDraw(PUI_BUF, title);
		return;
	}
#endif
	if (digitsOn() || editOn())
	{
		digitsDraw();
		return;
	}
	listDraw(extraRow, extraOpt);
}

static bool commitCoords(void)
{
	const char *d = PUI_DIGITS;
	posCellsBlock_t b;
	uint8_t cur = cursorGet();
	uint32_t lat, lon;
	bool wasActive;

	/* ті самі формули, що в стоковому наборі «Локації»: 2 + 4 знаки широти, 3 + 4 довготи, дріб у кроках 1e-5 */
	lat = (uint32_t)(((d[0] - '0') * 10) + (d[1] - '0'));
	lat = (lat << 23) + (uint32_t)(((d[2] - '0') * 10000) + ((d[3] - '0') * 1000) + ((d[4] - '0') * 100) + ((d[5] - '0') * 10));
	lon = (uint32_t)(((d[6] - '0') * 100) + ((d[7] - '0') * 10) + (d[8] - '0'));
	lon = (lon << 23) + (uint32_t)(((d[9] - '0') * 10000) + ((d[10] - '0') * 1000) + ((d[11] - '0') * 100) + ((d[12] - '0') * 10));
	if ((PUI_HEMI & PUI_HEMI_SOUTH) != 0)
	{
		lat |= 0x80000000U;
	}
	if ((PUI_HEMI & PUI_HEMI_WEST) != 0)
	{
		lon |= 0x80000000U;
	}

	if (posCellCoordsValid(lat, lon) == false)
	{
		uiNotificationShowShort(1500, POSC_MSG_BAD_COORDS, true);
		return false;
	}
	(void)posCellsLoad(&b);
	if ((PUI_MODE == PUI_MODE_EDIT) && posCellIsValid(&b, cur))
	{
		/* R140: редактор показує 4 знаки дробу з 5 збережених (ПК може записати й 5-й): незмінену частину не округлюємо */
		if (((lat & 0x7FFFFFFFU) / 10U) == ((b.cell[cur].lat & 0x7FFFFFFFU) / 10U))
		{
			lat = (lat & 0x80000000U) | (b.cell[cur].lat & 0x7FFFFFFFU);
		}
		if (((lon & 0x7FFFFFFFU) / 10U) == ((b.cell[cur].lon & 0x7FFFFFFFU) / 10U))
		{
			lon = (lon & 0x80000000U) | (b.cell[cur].lon & 0x7FFFFFFFU);
		}
	}
	posCellsSetCoords(&b, cur, lat, lon);
	wasActive = (b.active == cur);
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

/* Найбільша цифра на позиції len (стокові обмеження: широта <= 90, довгота <= 180). */
static int coordDigitMax(int len)
{
	const char *d = PUI_DIGITS;

	if ((len >= 1) && (len <= 5))
	{
		return (d[0] == '9') ? 0 : 9;
	}
	if (len == 6)
	{
		return 1;
	}
	if (len == 7)
	{
		return (d[6] == '1') ? 8 : 9;
	}
	if ((len >= 8) && (d[6] == '1') && (d[7] == '8'))
	{
		return 0;
	}
	return 9;
}

static void digitVoice(int len, char c)
{
	char s[2] = { c, 0 };

	if (nonVolatileSettings.audioPromptMode < AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
	{
		return;
	}
	voicePromptsInit();
	if (((len == 0) && ((PUI_HEMI & PUI_HEMI_SOUTH) != 0)) || ((len == 6) && ((PUI_HEMI & PUI_HEMI_WEST) != 0)))
	{
		voicePromptsAppendPrompt(PROMPT_MINUS);
	}
	voicePromptsAppendString(s);
	if ((len == 1) || (len == 8))
	{
		voicePromptsAppendPrompt(PROMPT_POINT);
	}
	else if ((len == 5) || (len == 12))
	{
		s[0] = hemiChar(len == 12);
		voicePromptsAppendString(s);
	}
	voicePromptsPlay();
}

/* Цифра з клавіатури: перша відкриває набір для виділеної комірки. false -- це не цифра. */
static bool digitKey(uiEvent_t *ev)
{
	int v, len;

	if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		return false;
	}
	v = menuGetKeypadKeyValue(ev, true);
	if (v == 99)
	{
		return false;
	}
	len = digitsOn() ? PUI_LEN : 0;
	if (len == 0)
	{
		posCellsBlock_t b;
		uint8_t cur = cursorGet();
		char hemi = 0;

		(void)posCellsLoad(&b);
		if (posCellIsValid(&b, cur))   /* початкові N/S, E/W -- за виділеною коміркою */
		{
			hemi |= ((b.cell[cur].lat & 0x80000000U) != 0U) ? PUI_HEMI_SOUTH : 0;
			hemi |= ((b.cell[cur].lon & 0x80000000U) != 0U) ? PUI_HEMI_WEST : 0;
		}
		PUI_HEMI = hemi;
		PUI_LEN = 0;
	}
	if ((len >= PUI_COORD_LEN) || (v > coordDigitMax(len)))
	{
		nextKeyBeepMelody = (int16_t *)MELODY_NACK_BEEP;
		return true;
	}
	digitVoice(len, (char)('0' + v));
	PUI_DIGITS[len] = (char)('0' + v);
	PUI_DIGITS[len + 1] = 0;
	PUI_LEN = (char)(len + 1);
	PUI_MODE = PUI_MODE_DIGITS;
	nextKeyBeepMelody = (int16_t *)MELODY_KEY_BEEP;
	return true;
}

/* ВГОРУ/ВНИЗ -- N/S, із SK2 -- E/W (набір і редактор). false -- інша клавіша. */
static bool hemiKey(uiEvent_t *ev)
{
	bool up = KEYCHECK_PRESS(ev->keys, KEY_UP);

	if (up || KEYCHECK_PRESS(ev->keys, KEY_DOWN))
	{
		bool sk2 = BUTTONCHECK_DOWN(ev, BUTTON_SK2);
		char bit = sk2 ? PUI_HEMI_WEST : PUI_HEMI_SOUTH;
		char s[2] = { 0, 0 };

		PUI_HEMI = up ? (char)(PUI_HEMI & ~bit) : (char)(PUI_HEMI | bit);
		s[0] = hemiChar(sk2);
		voicePromptsInit();
		voicePromptsAppendString(s);
		voicePromptsPlay();
		return true;
	}
	return false;
}

/* R140: редактор -- валкодер рухає курсор (без переходу через край), цифра замінює знак під курсором і йде далі; ЗЕЛЕНА -- записати,
 * ЧЕРВОНА -- вийти без змін. Межі широти й довготи перевіряються лише при записі (posCellCoordsValid()). */
static posUiResult_t editEvent(uiEvent_t *ev)
{
	int pos = (int)PUI_POS;

	if (hemiKey(ev))
	{
		return POSUI_REDRAW;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT))
	{
		PUI_POS = (char)((pos < (PUI_COORD_LEN - 1)) ? (pos + 1) : pos);
		return POSUI_REDRAW;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		PUI_POS = (char)((pos > 0) ? (pos - 1) : pos);
		return POSUI_REDRAW;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		PUI_MODE = PUI_MODE_LIST;
		return POSUI_REDRAW;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0))
	{
		if (commitCoords())
		{
			PUI_MODE = PUI_MODE_LIST;
			nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;
		}
		else
		{
			nextKeyBeepMelody = (int16_t *)MELODY_NACK_BEEP;
		}
		return POSUI_REDRAW;
	}
	if (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0)
	{
		int v = menuGetKeypadKeyValue(ev, true);

		if (v != 99)
		{
			digitVoice(pos, (char)('0' + v));
			PUI_DIGITS[pos] = (char)('0' + v);
			PUI_POS = (char)((pos < (PUI_COORD_LEN - 1)) ? (pos + 1) : pos);
			nextKeyBeepMelody = (int16_t *)MELODY_KEY_BEEP;
			return POSUI_REDRAW;
		}
	}
	return POSUI_NONE;
}

static posUiResult_t digitsEvent(uiEvent_t *ev)
{
	if (hemiKey(ev))
	{
		return POSUI_REDRAW;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		PUI_LEN = (char)(PUI_LEN - 1);
		PUI_DIGITS[(int)PUI_LEN] = 0;
		if (PUI_LEN == 0)
		{
			PUI_MODE = PUI_MODE_LIST;
		}
		return POSUI_REDRAW;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		PUI_MODE = PUI_MODE_LIST;
		return POSUI_REDRAW;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0))
	{
		if ((PUI_LEN == PUI_COORD_LEN) && commitCoords())
		{
			PUI_MODE = PUI_MODE_LIST;
			nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;
		}
		else
		{
			nextKeyBeepMelody = (int16_t *)MELODY_NACK_BEEP;
		}
		return POSUI_REDRAW;
	}
	return digitKey(ev) ? POSUI_REDRAW : POSUI_NONE;
}

#if defined(UI_NAME_EDITOR)
static void nameTitle(char *title, size_t len)
{
	snprintf(title, len, POSC_REN_TITLE_FMT, (int)cursorGet() + 1);
}

static void nameOpen(void)
{
	posCellsBlock_t b;
	char nm[POSC_NAME_LEN + 1U];

	(void)posCellsLoad(&b);
	posCellsNameOut(&b, cursorGet(), nm);
	nameEdInit(PUI_BUF, nm);
	PUI_MODE = PUI_MODE_NAME;
}

static void nameClose(void)
{
	nameEdClose(PUI_BUF);
	PUI_MODE = PUI_MODE_LIST;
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

static posUiResult_t nameEvent(uiEvent_t *ev)
{
	char title[24];

	if ((ev->events & KEY_EVENT) == 0)
	{
		return POSUI_NONE;
	}
	nameTitle(title, sizeof(title));
	if (nameEdSheetEvent(PUI_BUF, title, ev))
	{
		return POSUI_NONE;   /* шпаргалка й набір малюють себе самі */
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		nameSave();
		return POSUI_REDRAW;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		nameClose();
		return POSUI_REDRAW;
	}
	(void)nameEdHandleKey(PUI_BUF, title, ev);
	return POSUI_NONE;
}
#endif /* UI_NAME_EDITOR */

posUiResult_t posCellsUiEvent(uiEvent_t *ev)
{
	posCellsBlock_t b;
	uint8_t cur;

#if defined(UI_NAME_EDITOR)
	if (nameEditorOn())
	{
		return nameEvent(ev);
	}
#endif
	if ((ev->events & KEY_EVENT) == 0)
	{
		return POSUI_NONE;
	}
	if (digitsOn())
	{
		return digitsEvent(ev);
	}
	if (editOn())
	{
		return editEvent(ev);
	}
	cur = cursorGet();
	PUI_CURSOR = cur;
	PUI_MODE = PUI_MODE_LIST;

	if (KEYCHECK_PRESS(ev->keys, KEY_DOWN))
	{
		PUI_CURSOR = (char)((cur + 1) % PUI_ROWS);
		return POSUI_REDRAW;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_UP))
	{
		PUI_CURSOR = (char)((cur + PUI_ROWS - 1) % PUI_ROWS);
		return POSUI_REDRAW;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT))   /* валкодер (menuSystem.c перетворює KEY_ROTARY_* на ПРАВОРУЧ/ЛІВОРУЧ); через край не переходить */
	{
		PUI_CURSOR = (char)((cur < PUI_ROW_EXTRA) ? (cur + 1) : cur);
		return POSUI_REDRAW;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		PUI_CURSOR = (char)((cur > 0) ? (cur - 1) : cur);
		return POSUI_REDRAW;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		return POSUI_EXIT;
	}
	if (cur == PUI_ROW_EXTRA)
	{
		/* рядок «Неточність»: лише ЗЕЛЕНА (без SK2); цифри, «#», SK2+ЗЕЛЕНА тут нічого не роблять */
		return (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0)) ? POSUI_EXTRA : POSUI_NONE;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		/* SK2 + ЗЕЛЕНА: стерти виділену комірку (навмисна комбінація, як стирання ключа AES) */
		bool wasActiveClr;

		(void)posCellsLoad(&b);
		wasActiveClr = (b.active == cur);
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
		return POSUI_REDRAW;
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
		return POSUI_REDRAW;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_STAR) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0))
	{
		editOpen(cur);
		return POSUI_REDRAW;
	}
#if defined(UI_NAME_EDITOR)
	if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH))
	{
		nameOpen();
		return POSUI_REDRAW;
	}
#endif
	return digitKey(ev) ? POSUI_REDRAW : POSUI_NONE;
}

#endif /* POS_CELLS */
