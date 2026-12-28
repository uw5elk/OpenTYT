/*
 * Copyright (C) 2019-2025 Roger Clark, VK3KYY / G4KYF
 *                         Colin Durbridge, G4EML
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
#include "functions/roaming_gate.h"   /* R74: ROAMING_EFFECTIVE() */
#include "functions/trx.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/uiLocalisation.h"
#include "interfaces/gps.h"
#include "user_interface/uiNameEditor.h"   /* R65A: nameEdFitLabel() */
#include "user_interface/uiSmsKeys.h"      /* R98-FIX2 Л: підказка літер клавіші при наборі назви (лише українська збірка) */
#include "io/keyboard.h"
#if defined(LANGUAGE_BUILD_UKRAINIAN) && ((defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)) || defined(APRS_RX))
#define CH_NAME_KEY_HINT 1
#define CH_NAME_HINT_Y   (DISPLAY_SIZE_Y - 12)   /* нижній рядок екрана: заміщує останній (7-й) пункт списку, поки виділено «Назва» */
#endif
#include "functions/codeplug.h"
/* 2026-12-25 (ENABLE_CH_NAME_MT): назва каналу набирається як повідомлення -- multitap з кирилицею (functions/sms_multitap.c), «#» -- режим
 * «АБВ» -> «абв» -> «ABC» -> «abc» -> «123», довге «#» -- шпаргалка розкладки, ЛІВОРУЧ стирає, набір завжди в кінець (як назва контакту, R23).
 * Сира назва з кодплага (GBK / UTF-8 з CPS) перекодовується в cp1251 лише при першій правці: не редагована назва пишеться назад байт-у-байт, як і раніше. */
#if defined(ENABLE_CH_NAME_MT) && defined(CH_NAME_KEY_HINT) && defined(APRS_R21_NAMES)
#define CH_NAME_MT 1
#include "functions/sms_multitap.h"
#include "functions/ticks.h"
#if defined(ENABLE_RODATA_AFTER_CODEC_LD)
#define CHMT_FAR __attribute__((section(".sfr_test_text"), noinline))   /* код набору -- після кодека: вікно до кодека майже повне */
#else
#define CHMT_FAR
#endif
#include "user_interface/languages/aprsmode_ua.h"   /* APRSM_L_MTHINT -- «#:режим» */
#include "user_interface/languages/messages_ua.h"   /* MSGS_TITLE_LAYOUT_FMT / MSGS_HINT_LAYOUT -- шпаргалка, як у «Повідомленнях» */
static struct
{
	char     key;      /* клавіша, що гортається (0 -- нічого) */
	uint8_t  idx;
	uint8_t  mode;
	uint8_t  edited;   /* channelName уже в cp1251 (була правка) */
	uint8_t  sheet;    /* показано шпаргалку */
	char     swallow;  /* клавіша, що закрила шпаргалку: її відпускання не обробляється */
	uint32_t ms;
} chMt;
#endif
#include "functions/aes_key_name.h"   /* R64C: ім'я ключа в «Деталях каналу» (лише з ENABLE_AES_KEY_NAMES) */
#if defined(AES_KEY_NAMES_ENABLED)
#include "user_interface/languages/aeskeys_ua.h"
#endif
#if defined(ENABLE_ROAM_RETRY)
#include "functions/wake_hop.h"       /* R60: номер списку роумінгу каналу (roamRecList/roamRecSetList/roamRecSuitable) */
#include "user_interface/roam_ui.h"
#include "functions/roam_cfg.h"
#endif
#if defined(ENABLE_AES)
#include "functions/channelVox.h"   /* ui8: одна умова «VOX доступний» для показу й обробників */
#if defined(APRS_R21_NAMES)
#include "functions/aprs_rx_parse.h"   /* CC X1: aprsNameToDisplay() -- показ назви каналу, записаної CPS (GBK) або в UTF-8 */
#endif
#endif

#if defined(CPU_MK22FN512VLL12)
// On MK22, isnan macro has a bug, circumvent it
#undef isnan
#define isnan(x) (__builtin_isnan(x))
#endif

static void updateScreen(bool isFirstRun, bool allowedToSpeakUpdate);
static void updateCursor(bool moved);
static void handleEvent(uiEvent_t *ev);
static void cssDecrementFromEvent(uiEvent_t *ev, uint16_t *tone, uint8_t *index, CodeplugCSSTypes_t *type);
static void cssIncrementFromEvent(uiEvent_t *ev, uint16_t *tone, uint8_t *index, CodeplugCSSTypes_t *type);
static bool saveChanges(uiEvent_t *ev);
static void resetChannelData(void);
static void applyShiftOffset(bool increase);
static void exitCallback(void *data);
static void readAprsConfig(void);


static uint8_t RxCSSIndex = 0;
static uint8_t TxCSSIndex = 0;
static CodeplugCSSTypes_t RxCSSType = CSS_TYPE_NONE;
static CodeplugCSSTypes_t TxCSSType = CSS_TYPE_NONE;
static const char CHANNEL_UNSET[5] = { 0xFF, 0xDE, 0xAD, 0xBE, 0xEF };
static CodeplugChannel_t tmpChannel =  // update a temporary copy of the channel and only write back if green menu is pressed
{
		.name = { 0xFF, 0xDE, 0xAD, 0xBE, 0xEF }
};
static char channelName[SCREEN_LINE_BUFFER_SIZE];
static int namePos;
static bool nameInError = false;
static uint8_t shiftOffsets[] = { 0, 6, 10, 15, 16, 20, 46, 50, 70, 76, 90, 94 };
static int8_t shiftOffsetMax = (sizeof(shiftOffsets) - 1);
static int8_t shiftOffsetIndex = 0; // Beware, could be negative;
static bool coordinateIsNeg = false;
static CodeplugAPRSConfig_t aprsConfig;
static bool hasAprsConfig = false;
static char aprsConfigName[9U] = { 0 };
static bool rootMenuIsVFO = false;

static menuStatus_t menuChannelDetailsExitCode = MENU_STATUS_SUCCESS;

#if defined(YSF_ENABLED)
#include "functions/ysf.h"
#include "user_interface/languages/ysf_ua.h"
#define CH_IS_YSF(c)   ysfChannelIs(c)
#define CH_IS_DMR(c)   (((c)->chMode == RADIO_MODE_DIGITAL) && (CH_IS_YSF(c) == false))   // цифровий канал, але не YSF
#define CH_NOT_DMR(c)  (CH_IS_DMR(c) == false)                                            // FM або YSF
#else
// Без YSF -- рівно ті самі вирази, що були (типова збірка байт-у-байт)
#define CH_IS_YSF(c)   false
#define CH_IS_DMR(c)   ((c)->chMode == RADIO_MODE_DIGITAL)
#define CH_NOT_DMR(c)  ((c)->chMode == RADIO_MODE_ANALOG)
#endif

typedef enum
{
	COORDINATE_CHANNEL_LAT         = (1 << 0),
	COORDINATE_CHANNEL_LON         = (1 << 1),
	COORDINATE_CHANNEL_LAT_AND_LON = (COORDINATE_CHANNEL_LAT | COORDINATE_CHANNEL_LON)
} Coordinate_Channel_t;

enum
{
	CH_DETAILS_NAME = 0,
	CH_DETAILS_RXFREQ,
	CH_DETAILS_TXFREQ,
	CH_DETAILS_MODE,
	CH_DETAILS_USE_LOCATION,
	CH_DETAILS_LOCATION_LAT,
	CH_DETAILS_LOCATION_LON,
	CH_DETAILS_DMRID,
	CH_DETAILS_DMR_CC,
	CH_DETAILS_DMR_TS,
	CH_DETAILS_RXGROUP,
	CH_DETAILS_CONTACT,
	CH_DETAILS_RXCSS,
	CH_DETAILS_TXCSS,
	CH_DETAILS_BANDWIDTH,
	CH_DETAILS_FREQ_STEP,
	CH_DETAILS_TOT,
	CH_DETAILS_RXONLY,
	CH_DETAILS_ZONE_SKIP,
	CH_DETAILS_ALL_SKIP,
	CH_DETAILS_VOX,
	CH_DETAILS_POWER,
	CH_DETAILS_SQUELCH,
	CH_DETAILS_NO_BEEP,
	CH_DETAILS_NO_ECO,
	CH_DETAILS_TA_TX_TS1,
	CH_DETAILS_TA_TX_TS2,
	CH_DETAILS_APRS_CONFIG,
	CH_DETAILS_DMR_FORCE_DMO,
#if defined(ENABLE_AES)
	CH_DETAILS_ENCRYPT,// per-channel AES TX key (codeplug encrypt byte); appended last so entryIds don't shift
#endif
#if defined(ENABLE_ROAM_RETRY)
	CH_DETAILS_ROAM_LIST,// R60: список роумінгу каналу (Вимк, 1..10); ОСТАННІЙ пункт, тож номери наявних пунктів (швидкі клавіші) не зсуваються
#endif
	NUM_CH_DETAILS_ITEMS
};// The last item in the list is used so that we automatically get a total number of items in the list

#if defined(LANGUAGE_BUILD_UKRAINIAN)
/* R133-CHANLOC (форк): рядки координат каналу («Локація», «Шир», «Довг») лише плутають: відстань у рядку зони вимкнено ще в R91B, єдина власна позиція --
 * «Моя позиція». Тому ці три рядки сховано (увага: «8 довго» на екрані каналу ще читає збережені координати). enum НЕ чіпано: швидкі клавіші зберігають саме номер пункту (QUICKKEY_ENTRYID). Показуються пункти з цієї
 * таблиці (значення enum у порядку показу; ті самі #if, що й в enum). На відміну від «Дисплея» (R91B) currentItemIndex ТУТ ЛИШАЄТЬСЯ значенням enum -- у позицію
 * списку його переводять лише листання й відмальовка, тож обробники пунктів і збереження швидкої клавіші не змінено. Байти lat/lon і CHANNEL_FLAG_USE_LOCATION у
 * записі каналу не стираються й не переписуються. */
#define CH_DETAILS_HIDE_LOCATION 1
static const uint8_t chDetailsVisibleItems[] =
{
	CH_DETAILS_NAME,
	CH_DETAILS_RXFREQ,
	CH_DETAILS_TXFREQ,
	CH_DETAILS_MODE,
	CH_DETAILS_DMRID,
	CH_DETAILS_DMR_CC,
	CH_DETAILS_DMR_TS,
	CH_DETAILS_RXGROUP,
	CH_DETAILS_CONTACT,
	CH_DETAILS_RXCSS,
	CH_DETAILS_TXCSS,
	CH_DETAILS_BANDWIDTH,
	CH_DETAILS_FREQ_STEP,
	CH_DETAILS_TOT,
	CH_DETAILS_RXONLY,
	CH_DETAILS_ZONE_SKIP,
	CH_DETAILS_ALL_SKIP,
	CH_DETAILS_VOX,
	CH_DETAILS_POWER,
	CH_DETAILS_SQUELCH,
	CH_DETAILS_NO_BEEP,
	CH_DETAILS_NO_ECO,
	CH_DETAILS_TA_TX_TS1,
	CH_DETAILS_TA_TX_TS2,
	CH_DETAILS_APRS_CONFIG,
	CH_DETAILS_DMR_FORCE_DMO,
#if defined(ENABLE_AES)
	CH_DETAILS_ENCRYPT,
#endif
#if defined(ENABLE_ROAM_RETRY)
	CH_DETAILS_ROAM_LIST
#endif
};
#define CH_DETAILS_NUM_VISIBLE   ((int)(sizeof(chDetailsVisibleItems) / sizeof(chDetailsVisibleItems[0])))

static int chDetailsItemAt(int position)
{
	return (((position >= 0) && (position < CH_DETAILS_NUM_VISIBLE)) ? (int)chDetailsVisibleItems[position] : (int)chDetailsVisibleItems[0]);
}

/* Позиція пункту за значенням enum; -1, якщо пункт сховано. */
static int chDetailsItemPosition(int item)
{
	for (int i = 0; i < CH_DETAILS_NUM_VISIBLE; i++)
	{
		if ((int)chDetailsVisibleItems[i] == item)
		{
			return i;
		}
	}
	return -1;
}

/* Пункт (значення enum) для рядка екрана loopOffset; MENU_OFFSET_* -- як у menuGetMenuOffset(). Та рахує від menuDataGlobal.currentItemIndex, тож на час виклику
 * туди тимчасово йде позиція у видимому списку. */
static int chDetailsMenuOffset(int loopOffset)
{
	int item = menuDataGlobal.currentItemIndex;

	menuDataGlobal.currentItemIndex = chDetailsItemPosition(item);
	int position = menuGetMenuOffset(CH_DETAILS_NUM_VISIBLE, loopOffset);
	menuDataGlobal.currentItemIndex = item;

	return ((position < 0) ? position : chDetailsItemAt(position));
}

/* Сусідній видимий пункт: step = 1 (униз) або CH_DETAILS_NUM_VISIBLE - 1 (угору), по колу. */
static int chDetailsNeighbour(int item, int step)
{
	return chDetailsItemAt((chDetailsItemPosition(item) + step) % CH_DETAILS_NUM_VISIBLE);
}
#endif

menuStatus_t menuChannelDetails(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		menuDataGlobal.menuOptionsSetQuickkey = 0;
		menuDataGlobal.menuOptionsTimeout = 0;
		menuDataGlobal.numItems = NUM_CH_DETAILS_ITEMS;
		uiDataGlobal.FreqEnter.index = 0;
		nameInError = false;
		shiftOffsetIndex = 0;
		rootMenuIsVFO = (menuSystemGetRootMenuNumber() == UI_VFO_MODE);
#if defined(DUAL_CHANNEL_ENABLED)
		// R98-FIX1 Г: екран «Подвійного прийому» з обраним B = VFO -- деталі VFO (без канальних пунктів, позначка «VFO брудний» при збереженні,
		// без «перечитати зону» -- яка стерла б частоту VFO), хоч корінь меню -- екран каналу
		if (uiChannelModeDualOnVfo())
		{
			rootMenuIsVFO = true;
		}
#endif

		if (memcmp(tmpChannel.name, CHANNEL_UNSET, 5) == 0) // Check if the channel was already loaded (TX Screen was triggered within this menu)
		{
			memcpy(&tmpChannel, currentChannelData, CHANNEL_DATA_STRUCT_SIZE);

			readAprsConfig();
		}

		freqEnterReset();

		RxCSSType = codeplugGetCSSType(tmpChannel.rxTone);
		RxCSSIndex = cssGetToneIndex(tmpChannel.rxTone, RxCSSType);

		TxCSSType = codeplugGetCSSType(tmpChannel.txTone);
		TxCSSIndex = cssGetToneIndex(tmpChannel.txTone, TxCSSType);

		codeplugUtilConvertBufToString(tmpChannel.name, channelName, 16);
		namePos = strlen(channelName);

		if ((uiDataGlobal.currentSelectedChannelNumber == CH_DETAILS_VFO_CHANNEL) && (namePos == 0)) // In VFO, and VFO has no name in the codeplug
		{
#if defined(DUAL_CHANNEL_ENABLED)
			// R98: «Подвійний прийом» може тримати на екрані VFO, що не збігається з поточним VFO налаштувань -- назва за записом, який редагуємо
			snprintf(channelName, SCREEN_LINE_BUFFER_SIZE, "VFO %s", (((currentChannelData->NOT_IN_CODEPLUG_flag & 0x02) == 0x02) ? "B" : "A"));
#else
			snprintf(channelName, SCREEN_LINE_BUFFER_SIZE, "VFO %s", (nonVolatileSettings.currentVFONumber == 0 ? "A" : "B"));
#endif
			namePos = 5;
		}
#if defined(CH_NAME_MT)
		memset(&chMt, 0, sizeof(chMt));
		chMt.mode = (uint8_t)((channelName[0] == 0) ? SMS_MT_UA_UP : SMS_MT_UA_LO);   /* порожня назва починається з великої */
#endif

		voicePromptsInit();
		voicePromptsAppendPrompt(PROMPT_SILENCE);
		voicePromptsAppendLanguageString(currentLanguage->channel_details);
		voicePromptsAppendLanguageString(currentLanguage->menu);
		voicePromptsAppendPrompt(PROMPT_SILENCE);

		menuSystemRegisterExitCallback(exitCallback, NULL);

		updateScreen(true, true);
		updateCursor(true);

		return (MENU_STATUS_LIST_TYPE | MENU_STATUS_SUCCESS);
	}
	else
	{
		menuChannelDetailsExitCode = MENU_STATUS_SUCCESS;

		updateCursor(false);

		if (ev->hasEvent || (menuDataGlobal.menuOptionsTimeout > 0))
		{
			handleEvent(ev);
		}
	}
	return menuChannelDetailsExitCode;
}

#if defined(APRS_R21_NAMES)
/* CC X1: позиція курсора в ПОКАЗАНІЙ назві. channelName (сирі байти кодплуга) лишається буфером редагування, а на екран назва йде перекодованою
 * (пара GBK 2 байти -> 1 літера cp1251): курсор мусить стояти після перекодованого префікса, а не після namePos сирих байтів. */
#if defined(CH_NAME_MT)
static CHMT_FAR uint8_t chMtMode(void)
{
	return (chMt.mode < SMS_MT_MODES) ? chMt.mode : (uint8_t)SMS_MT_DEFAULT;
}

/* Перша правка: назва -- у cp1251 (як показано), далі редагується вона. */
static CHMT_FAR void chMtBegin(void)
{
	if (chMt.edited == 0)
	{
		codeplugUtilConvertBufToDisplayString(tmpChannel.name, channelName, 16);
		chMt.edited = 1;
	}
}

static CHMT_FAR void chMtCommit(void)
{
	if (chMt.key != 0)
	{
		smsMt_t mt = { chMt.key, chMt.idx };
		int16_t p = (int16_t)(strlen(channelName) - 1U);   /* символ перегляду -- в останній позиції */

		smsMtCommit(&mt, &p);
		chMt.key = 0;
		chMt.idx = 0;
	}
}

static CHMT_FAR bool chMtIsKey(uint32_t key)
{
	return ((key >= '0') && (key <= '9')) || (key == '*') || (key == KEY_HASH);
}

static CHMT_FAR void chMtBackspace(void)
{
	smsMt_t mt = { chMt.key, chMt.idx };
	int16_t p;

	chMtBegin();
	p = (int16_t)strlen(channelName);
	if (mt.key != 0)
	{
		p--;
	}
	smsMtBackspace(&mt, channelName, &p);
	chMt.key = mt.key;
	chMt.idx = mt.idx;
}

static CHMT_FAR void chMtLayoutShow(void)
{
	char title[24];

	snprintf(title, sizeof(title), MSGS_TITLE_LAYOUT_FMT, smsMtModeLabel(chMtMode()));
	uiSmsKeyLayoutDraw(chMtMode(), title, MSGS_HINT_LAYOUT);
	displayRender();
}

/* Текстова клавіша в рядку «Назва»: цифри / «*» -- на натисканні; «#» коротко -- режим, довго -- шпаргалка. true -- перемалювати. */
static CHMT_FAR bool chMtKey(uiEvent_t *ev)
{
	char k = (char)ev->keys.key;
	uint8_t mode = chMtMode();
	smsMt_t mt = { chMt.key, chMt.idx };
	int16_t p;

	if (k == KEY_HASH)
	{
		if (KEYCHECK_LONGDOWN(ev->keys, KEY_HASH))
		{
			chMtCommit();
			chMt.sheet = 1;
			chMtLayoutShow();
			return false;
		}
		if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH) == false)
		{
			return false;
		}
		p = (int16_t)strlen(channelName);
		if (mt.key != 0)
		{
			p--;
		}
		smsMtCommit(&mt, &p);
		chMt.mode = smsMtModeNext(mode);
	}
	else
	{
		uint32_t now;
		bool same;

		if ((ev->keys.event & KEY_MOD_LONG) || ((ev->keys.event & KEY_MOD_PRESS) == 0) || (smsMtKeyMap(mode, k) == NULL))
		{
			return false;
		}
		chMtBegin();
		p = (int16_t)strlen(channelName);
		if (mt.key != 0)
		{
			p--;
		}
		now = ticksGetMillis();
		same = (mt.key == k) && ((now - chMt.ms) < SMS_MT_TIMEOUT_MS);
		if (smsMtKey(&mt, mode, k, same, channelName, &p, 16) == 1)
		{
			chMt.ms = now;
		}
	}
	chMt.key = mt.key;
	chMt.idx = mt.idx;
	return true;
}
static CHMT_FAR void chMtHint(void)
{
	/* як у назві контакту: плашка режиму, «#:режим» (або літери клавіші, що гортається) і лічильник */
	const char *lbl = smsMtModeLabel(chMtMode());
	int16_t chipW = (int16_t)((strlen(lbl) * 6U) + 4U);
	char cnt[8];

	displayThemeApply(THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_BG);
	displayFillRect(0, CH_NAME_HINT_Y, chipW, 10, false);
	displayPrintCore(2, (int16_t)(CH_NAME_HINT_Y + 1), lbl, FONT_SIZE_1, TEXT_ALIGN_LEFT, true);
	displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	if (chMt.key != 0)
	{
		uiSmsKeyHintMap(smsMtKeyMap(chMtMode(), chMt.key), (int)chMt.idx, (int16_t)(chipW + 4), (int16_t)(CH_NAME_HINT_Y + 1));
	}
	else
	{
		displayPrintAt((uint16_t)(chipW + 4), (uint16_t)(CH_NAME_HINT_Y + 1), APRSM_L_MTHINT, FONT_SIZE_1);
		snprintf(cnt, sizeof(cnt), "%d/16", (int)strlen(channelName));
		displayPrintCore(0, (int16_t)(CH_NAME_HINT_Y + 1), cnt, FONT_SIZE_1, TEXT_ALIGN_RIGHT, false);
	}
	displayThemeResetToDefault();
}


/* Шпаргалка, ковтання відпускання і підтвердження символу, що гортається. true -- подію спожито. */
static CHMT_FAR bool chMtPreKey(uiEvent_t *ev)
{
	/* шпаргалку закриває НАТИСКАННЯ будь-якої клавіші; її відпускання (зелена / червона діють на відпусканні) ковтаємо */
	if (chMt.sheet)
	{
		if ((ev->keys.event & KEY_MOD_PRESS) && ((ev->keys.event & KEY_MOD_LONG) == 0))
		{
			chMt.sheet = 0;
			chMt.swallow = (char)((ev->keys.event & KEY_MOD_UP) ? 0 : ev->keys.key);
			updateScreen(false, false);
		}
		return true;
	}
	if (chMt.swallow != 0)
	{
		if ((ev->keys.key == chMt.swallow) && (ev->keys.event & KEY_MOD_UP))
		{
			chMt.swallow = 0;
			return true;
		}
		if (ev->keys.event & KEY_MOD_PRESS)
		{
			chMt.swallow = 0;
		}
	}
	/* будь-яка не текстова клавіша спершу підтверджує символ, що гортається (ЛІВОРУЧ у назві -- стирає його) */
	if ((chMt.key != 0) && (ev->keys.key != 0) && (ev->keys.event & KEY_MOD_PRESS) && (chMtIsKey(ev->keys.key) == false)
			&& ((ev->keys.key != KEY_LEFT) || (menuDataGlobal.currentItemIndex != CH_DETAILS_NAME)))
	{
		chMtCommit();
	}
	return false;
}
#endif

static int chNameDisplayPos(void)
{
	char tmp[SCREEN_LINE_BUFFER_SIZE];
	int n = MIN(namePos, 16);
#if defined(CH_NAME_MT)
	if (chMt.edited)
	{
		n = (int)strlen(channelName);
		if ((chMt.key != 0) && (n > 0))
		{
			n--;   /* курсор -- під символом, що гортається */
		}
		return n;
	}
	n = (int)strlen(channelName);   /* без правки курсор -- у кінці показаної назви */
#endif

	memcpy(tmp, channelName, (size_t)n);
	tmp[n] = 0;
	aprsNameToDisplay(tmp);
	return (int)strlen(tmp);
}
#endif

static void updateCursor(bool moved)
{
	if (uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL)
	{
		displayThemeApply(THEME_ITEM_BG, THEME_ITEM_BG_MENU_ITEM_SELECTED);

		switch (menuDataGlobal.currentItemIndex)
		{
		case CH_DETAILS_NAME:
#if defined(APRS_R21_NAMES)
			menuUpdateCursor(MIN(chNameDisplayPos(), 15), moved, true);
#else
			menuUpdateCursor(MIN(namePos, 15), moved, true);
#endif
			break;
		}

		displayThemeResetToDefault();
	}
}

static void coordinateVoicePromptSpellCardinal(void)
{
	LanguageSymbol_t cardinal = ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON) ?
			(coordinateIsNeg ? SYMBOLS_WEST : SYMBOLS_EAST) : (coordinateIsNeg ? SYMBOLS_SOUTH : SYMBOLS_NORTH));
	char cardinalStr[2] = { currentLanguageGetSymbol(cardinal), 0 };

	voicePromptsInit();
	voicePromptsAppendString(cardinalStr);
	voicePromptsPlay();
}

static void coordinateToString(uint32_t coord, char *dest, bool isLon)
{
	uint32_t intPart = ((coord & 0x7FFFFF) >> 15);
	uint32_t decPart = (coord & 0x7FFF);

	coordinateIsNeg = (coord & 0x800000);

	LanguageSymbol_t cardinal = (isLon ? (coordinateIsNeg ? SYMBOLS_WEST : SYMBOLS_EAST) : (coordinateIsNeg ? SYMBOLS_SOUTH : SYMBOLS_NORTH));

	snprintf(dest, SCREEN_LINE_BUFFER_SIZE, "%0*u.%04u%c", (isLon ? 3 : 2), intPart, decPart, currentLanguageGetSymbol(cardinal));
}

static void coordinateSetLatOrLonCoord(double lat, double lon, Coordinate_Channel_t coordChan)
{
	union {
		uint8_t  bytes[4];
		uint32_t value;
	} V;

	if ((coordChan & COORDINATE_CHANNEL_LAT) && (isnan(lat) == 0))
	{
		V.value = latLonDoubleToFixed24(lat);
		tmpChannel.locationLat0 = V.bytes[0];
		tmpChannel.locationLat1 = V.bytes[1];
		tmpChannel.locationLat2 = V.bytes[2];
	}

	if ((coordChan & COORDINATE_CHANNEL_LON) && (isnan(lon) == 0))
	{
		V.value = latLonDoubleToFixed24(lon);
		tmpChannel.locationLon0 = V.bytes[0];
		tmpChannel.locationLon1 = V.bytes[1];
		tmpChannel.locationLon2 = V.bytes[2];
	}
}

static void coordinateUpdate(int coord)
{
	double coordDouble = (((double)coord) * 1E-4);
	bool isLatitude = (menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT);

	if (coordinateIsNeg)
	{
		coordDouble = -coordDouble;
	}

	coordinateSetLatOrLonCoord((isLatitude ? coordDouble : NAN), (isLatitude ? NAN : coordDouble), (isLatitude ? COORDINATE_CHANNEL_LAT : COORDINATE_CHANNEL_LON));
	freqEnterReset();
}

static void readAprsConfig(void)
{
	if (tmpChannel.aprsConfigIndex != 0)
	{
		if (codeplugAPRSGetDataForIndex(tmpChannel.aprsConfigIndex, &aprsConfig))
		{
			codeplugUtilConvertBufToDisplayString((char *)&aprsConfig.name, aprsConfigName, sizeof(aprsConfig.name));
			hasAprsConfig = true;
		}
		else
		{
			snprintf(aprsConfigName, sizeof(aprsConfigName), "%s", "INVALID");
			hasAprsConfig = false;
		}
	}
	else
	{
		hasAprsConfig = false;
	}
}

static void updateScreen(bool isFirstRun, bool allowedToSpeakUpdate)
{
	int mNum = 0;
	char buf[SCREEN_LINE_BUFFER_SIZE];
	int tmpVal;
	int val_before_dp;
	int val_after_dp;
	CodeplugRxGroup_t rxGroupBuf;
	CodeplugContact_t contactBuf;
	char tmpBuf[SCREEN_LINE_BUFFER_SIZE];
	const char *leftSide = NULL;// initialise to please the compiler
	const char *rightSideConst = NULL;// initialise to please the compiler
	char rightSideVar[SCREEN_LINE_BUFFER_SIZE];
	voicePrompt_t rightSideUnitsPrompt;
	const char *rightSideUnitsStr;

#if defined(CH_NAME_MT)
	if (chMt.sheet)
	{
		chMtLayoutShow();   /* шпаргалка розкладки, також при FUNC_REDRAW */
		return;
	}
#endif
	displayClearBuf();

	bool settingOption = uiQuickKeysShowChoices(buf, SCREEN_LINE_BUFFER_SIZE, currentLanguage->channel_details);

	if (uiDataGlobal.FreqEnter.index != 0)
	{
		if ((menuDataGlobal.currentItemIndex == CH_DETAILS_RXFREQ) || (menuDataGlobal.currentItemIndex == CH_DETAILS_TXFREQ) || (menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID))
		{
			snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%c%c%c%s%c%c%c%c%c%s", uiDataGlobal.FreqEnter.digits[0], uiDataGlobal.FreqEnter.digits[1], uiDataGlobal.FreqEnter.digits[2], (menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID) ? "" : ".",
					uiDataGlobal.FreqEnter.digits[3], uiDataGlobal.FreqEnter.digits[4], uiDataGlobal.FreqEnter.digits[5], uiDataGlobal.FreqEnter.digits[6], uiDataGlobal.FreqEnter.digits[7], (menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID) ? "" : " MHz");
		}
		else // Lat/Lon
		{
			char *cardinals = (char *)currentLanguage->symbols;
			uint8_t offsetCardinals = ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) ? 0 : 2);

			if (menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT)
			{
				snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%c%c.%c%c%c%c%c", uiDataGlobal.FreqEnter.digits[0], uiDataGlobal.FreqEnter.digits[1], uiDataGlobal.FreqEnter.digits[2],
						uiDataGlobal.FreqEnter.digits[3], uiDataGlobal.FreqEnter.digits[4], uiDataGlobal.FreqEnter.digits[5],
						(coordinateIsNeg ? *(&cardinals[offsetCardinals + 1]) : *(&cardinals[offsetCardinals])));
			}
			else
			{
				snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%c%c%c.%c%c%c%c%c", uiDataGlobal.FreqEnter.digits[0], uiDataGlobal.FreqEnter.digits[1], uiDataGlobal.FreqEnter.digits[2],
						uiDataGlobal.FreqEnter.digits[3], uiDataGlobal.FreqEnter.digits[4], uiDataGlobal.FreqEnter.digits[5], uiDataGlobal.FreqEnter.digits[6],
						(coordinateIsNeg ? *(&cardinals[offsetCardinals + 1]) : *(&cardinals[offsetCardinals])));
			}
		}

		displayPrintCentered(32, buf, FONT_SIZE_3);
	}
	else
	{
#if defined(CH_NAME_MT)
		keypadAlphaEnable = false;   /* набір назви -- власний multitap (chMtKey), клавіші приходять сирими */
#else
		keypadAlphaEnable = (menuDataGlobal.currentItemIndex == CH_DETAILS_NAME);
#endif

#if defined(CH_NAME_KEY_HINT)
		// R98-FIX2 Л: поки набираємо «Назву» -- нижній рядок екрана займає підказка літер; останній пункт списку на цей час не малюється (щоб не накладались)
		bool nameHint = ((settingOption == false) && (menuDataGlobal.currentItemIndex == CH_DETAILS_NAME) && (uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL));
#endif

		for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++)
		{
#if defined(CH_NAME_KEY_HINT)
			if (nameHint && (i == MENU_END_ITERATION_VALUE))
			{
				continue;
			}
#endif
			if ((settingOption == false) || (i == 0))
			{
#if defined(CH_DETAILS_HIDE_LOCATION)
				mNum = chDetailsMenuOffset(i);
#else
				mNum = menuGetMenuOffset(NUM_CH_DETAILS_ITEMS, i);
#endif
				if (mNum == MENU_OFFSET_BEFORE_FIRST_ENTRY)
				{
					continue;
				}
				else if (mNum == MENU_OFFSET_AFTER_LAST_ENTRY)
				{
					break;
				}

				buf[0] = 0;
				leftSide = NULL;
				rightSideConst = NULL;
				rightSideVar[0] = 0;
				rightSideUnitsPrompt = PROMPT_SILENCE;// use PROMPT_SILENCE as flag that the unit has not been set
				rightSideUnitsStr = NULL;

				switch(mNum)
				{
					case CH_DETAILS_NAME:
						strncpy(rightSideVar, channelName, SCREEN_LINE_BUFFER_SIZE);
#if defined(APRS_R21_NAMES)
						/* CC X1: на екран -- перекодована копія (як на головному екрані, uiChannelMode.c), редагується далі сирий channelName;
						 * байти, що йдуть у кодплаг (codeplugUtilConvertStringToBuf нижче), не змінюються */
						rightSideVar[SCREEN_LINE_BUFFER_SIZE - 1] = 0;
#if defined(CH_NAME_MT)
						if (chMt.edited == 0)   /* після правки channelName уже в cp1251 */
#endif
						aprsNameToDisplay(rightSideVar);
#endif
					break;
					case CH_DETAILS_MODE:
						leftSide = currentLanguage->mode;
						strcpy(rightSideVar, (tmpChannel.chMode == RADIO_MODE_ANALOG) ? "FM" : (CH_IS_YSF(&tmpChannel) ? "YSF" : "DMR"));
						break;
					break;
					case CH_DETAILS_USE_LOCATION:
						leftSide = currentLanguage->use_location_short;
						rightSideConst = (rootMenuIsVFO ? currentLanguage->n_a : ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_USE_LOCATION) != 0) ? currentLanguage->yes : currentLanguage->no));
						break;
					case CH_DETAILS_LOCATION_LAT:
						leftSide = currentLanguage->latitude_short;

						if (rootMenuIsVFO)
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							uint32_t lat = ((tmpChannel.locationLat2 << 16) | (tmpChannel.locationLat1 << 8) | tmpChannel.locationLat0);
							coordinateToString(lat, rightSideVar, false);
						}
						break;
					case CH_DETAILS_LOCATION_LON:
						leftSide = currentLanguage->longitude_short;

						if (rootMenuIsVFO)
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							uint32_t lon = ((tmpChannel.locationLon2 << 16) | (tmpChannel.locationLon1 << 8) | tmpChannel.locationLon0);
							coordinateToString(lon, rightSideVar, true);
						}
						break;
					case CH_DETAILS_DMRID:
						leftSide = currentLanguage->dmr_id;
						if (CH_NOT_DMR(&tmpChannel))
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							uint32_t dmrID = codeplugChannelGetOptionalDMRID(&tmpChannel);
							if (dmrID == 0)
							{
								rightSideConst = currentLanguage->none;
							}
							else
							{
								snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%u", dmrID);
							}
						}
						break;
					case CH_DETAILS_DMR_CC:
						leftSide = currentLanguage->colour_code;
						rightSideConst = currentLanguage->n_a;
#if defined(YSF_ENABLED)
						if (CH_IS_YSF(&tmpChannel))
						{
							leftSide = "DG-ID TX";   // YSF: на місці колірного коду -- DG-ID передачі
							snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%u", ysfChannelDgTx(&tmpChannel));
						}
						else
#endif
						if (tmpChannel.chMode == RADIO_MODE_ANALOG)
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%u", tmpChannel.txColor);
						}
						break;
					case CH_DETAILS_DMR_TS:
						leftSide = currentLanguage->timeSlot;
#if defined(YSF_ENABLED)
						if (CH_IS_YSF(&tmpChannel))
						{
							leftSide = "DG-ID RX";   // YSF: на місці таймслота -- DG-ID прийому (0 -- усі)
							if (ysfChannelDgRx(&tmpChannel) == 0U)
							{
								rightSideConst = YSF_DGID_ALL;
							}
							else
							{
								snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%u", ysfChannelDgRx(&tmpChannel));
							}
						}
						else
#endif
						if (tmpChannel.chMode == RADIO_MODE_ANALOG)
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%u", ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_TIMESLOT_TWO) != 0) ? 2 : 1));
						}
						break;
					case CH_DETAILS_RXGROUP:
						leftSide = currentLanguage->tg_list;
#if defined(YSF_VW_ENABLED)
						if (CH_IS_YSF(&tmpChannel))
						{
							leftSide = currentLanguage->voice_prompt_level_1;   // YSF: «Голос» / «Voice» на місці списку TG -- голос передачі (прийом розпізнає обидва сам)
							rightSideConst = (ysfChannelVw(&tmpChannel) ? "VW" : "DN");
						}
						else
#endif
						if (CH_IS_DMR(&tmpChannel))
						{
							if (tmpChannel.rxGroupList == 0)
							{
								rightSideConst = currentLanguage->none;
							}
							else
							{
								codeplugRxGroupGetDataForIndex(tmpChannel.rxGroupList, &rxGroupBuf);
								codeplugUtilConvertBufToDisplayString(rxGroupBuf.name, tmpBuf, 16);
								snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%s", tmpBuf);
							}
						}
						else
						{
							rightSideConst = currentLanguage->n_a;
						}
						break;
					case CH_DETAILS_CONTACT:
						leftSide = currentLanguage->contact;
#if defined(YSF_AMS_ENABLED)
						if (CH_IS_YSF(&tmpChannel))
						{
							leftSide = "AMS";   // YSF: на місці контакту DMR -- чути й звичайний FM на цьому каналі
							rightSideConst = (ysfChannelAms(&tmpChannel) ? currentLanguage->on : currentLanguage->off);
						}
						else
#endif
						if (CH_IS_DMR(&tmpChannel))
						{
							if (tmpChannel.contact == 0)
							{
								rightSideConst = currentLanguage->none;
							}
							else
							{
								codeplugContactGetDataForIndex(tmpChannel.contact, &contactBuf);
								codeplugUtilConvertBufToDisplayString(contactBuf.name, tmpBuf, 16);
								snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%s", tmpBuf);
							}
						}
						else
						{
							rightSideConst = currentLanguage->n_a;
						}
						break;
					case CH_DETAILS_RXCSS:
						{
							if ((tmpChannel.chMode == RADIO_MODE_ANALOG) &&
									((tmpChannel.aprsConfigIndex == 0) || (hasAprsConfig && (aprsConfig.txFrequency != 0U))))
							{
								if (RxCSSType == CSS_TYPE_CTCSS)
								{
									snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Rx CTCSS:%u.%uHz", tmpChannel.rxTone / 10 , tmpChannel.rxTone % 10);
								}
								else if (RxCSSType & CSS_TYPE_DCS)
								{
									dcsPrintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Rx DCS:", tmpChannel.rxTone);
								}
								else
								{
									snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Rx CSS:%s", currentLanguage->none);
								}
							}
							else
							{
								snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Rx CSS:%s", currentLanguage->n_a);
							}
						}
						break;
					case CH_DETAILS_TXCSS:
						if ((tmpChannel.chMode == RADIO_MODE_ANALOG) &&
								((tmpChannel.aprsConfigIndex == 0) || (hasAprsConfig && (aprsConfig.txFrequency != 0U))))
						{
							if  (TxCSSType == CSS_TYPE_CTCSS)
							{
								snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Tx CTCSS:%u.%uHz", tmpChannel.txTone / 10 , tmpChannel.txTone % 10);
							}
							else if (TxCSSType & CSS_TYPE_DCS)
							{
								dcsPrintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Tx DCS:", tmpChannel.txTone);
							}
							else
							{
								snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Tx CSS:%s", currentLanguage->none);
							}
						}
						else
						{
							snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Tx CSS:%s", currentLanguage->n_a);
						}
						break;
					case CH_DETAILS_RXFREQ:
						rightSideUnitsPrompt = PROMPT_MEGAHERTZ;
						rightSideUnitsStr = "MHz";
						val_before_dp = tmpChannel.rxFreq / 100000;
						val_after_dp = tmpChannel.rxFreq - val_before_dp * 100000;
						snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Rx:%d.%05d", val_before_dp, val_after_dp);
						break;
					case CH_DETAILS_TXFREQ:
						rightSideUnitsPrompt = PROMPT_MEGAHERTZ;
						rightSideUnitsStr = "MHz";
						val_before_dp = tmpChannel.txFreq / 100000;
						val_after_dp = tmpChannel.txFreq - val_before_dp * 100000;
						snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Tx:%d.%05d", val_before_dp, val_after_dp);
						break;
					case CH_DETAILS_BANDWIDTH:
						// Bandwidth
						leftSide = currentLanguage->bandwidth;
						if (tmpChannel.chMode == RADIO_MODE_DIGITAL)
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							rightSideUnitsPrompt = PROMPT_KILOHERTZ;
							rightSideUnitsStr = "kHz";
							snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%s", ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_BW_25K) != 0)) ? "25" : "12.5");
						}
						break;
					case CH_DETAILS_FREQ_STEP:
						rightSideUnitsPrompt = PROMPT_KILOHERTZ;
						rightSideUnitsStr = "kHz";
						leftSide = currentLanguage->stepFreq;
						tmpVal = VFO_FREQ_STEP_TABLE[(tmpChannel.VFOflag5 >> 4)] / 100;
						snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%u.%02u", tmpVal, VFO_FREQ_STEP_TABLE[(tmpChannel.VFOflag5 >> 4)] - (tmpVal * 100));
						break;
					case CH_DETAILS_TOT:// TOT
						leftSide = currentLanguage->tot;
						if (tmpChannel.tot != 0)
						{
							rightSideUnitsPrompt = PROMPT_SECONDS;
							rightSideUnitsStr = "s";

							snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%u", tmpChannel.tot * 15);
						}
						else
						{
							rightSideConst = currentLanguage->off;
						}
						break;
					case CH_DETAILS_RXONLY:
						leftSide = currentLanguage->rx_only;
						rightSideConst = ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_RX_ONLY) != 0) ? currentLanguage->yes : currentLanguage->no);
						break;
					case CH_DETAILS_ZONE_SKIP:						// Zone Scan Skip Channel (Using CPS Auto Scan flag)
						leftSide = currentLanguage->zone_skip;
						rightSideConst = ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_ZONE_SKIP) != 0) ? currentLanguage->yes : currentLanguage->no);
						break;
					case CH_DETAILS_ALL_SKIP:					// All Scan Skip Channel (Using CPS Lone Worker flag)
						leftSide = currentLanguage->all_skip;
						rightSideConst = ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_ALL_SKIP) != 0) ? currentLanguage->yes : currentLanguage->no);
						break;
					case CH_DETAILS_VOX:
#if defined(ENABLE_AES)
						if (channelVoxIsAllowed((tmpChannel.chMode == RADIO_MODE_DIGITAL), tmpChannel.aprsConfigIndex))
#else
						if (tmpChannel.chMode == RADIO_MODE_DIGITAL || tmpChannel.aprsConfigIndex == 0)
#endif
						{
							rightSideConst = ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_VOX) != 0) ? currentLanguage->on : currentLanguage->off);
						}
						else
						{
							rightSideConst = currentLanguage->n_a;
						}
						snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "VOX:%s", rightSideConst);
						break;
					case CH_DETAILS_POWER:
						leftSide = currentLanguage->channel_power;
						if (uiDataGlobal.currentSelectedChannelNumber == CH_DETAILS_VFO_CHANNEL)
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							if (tmpChannel.libreDMR_Power == 0U)
							{
								rightSideConst = currentLanguage->from_master;
							}
							else
							{
								uint8_t powerIndex = (tmpChannel.libreDMR_Power - 1U);
								snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%s%s", getPowerLevel(powerIndex), getPowerLevelUnit(powerIndex));
							}
						}
						break;
					case CH_DETAILS_SQUELCH:
						leftSide = currentLanguage->squelch;
						if (tmpChannel.chMode == RADIO_MODE_DIGITAL)
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							if (tmpChannel.sql == 0)
							{
								rightSideConst = currentLanguage->from_master;
							}
							else
							{
								snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%u%%", (5 * (tmpChannel.sql - 1)));
							}
						}
						break;
					case CH_DETAILS_NO_BEEP:
						leftSide = currentLanguage->beep;
						rightSideConst = ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_NO_BEEP) != 0) ? currentLanguage->no : currentLanguage->yes);
						break;
					case CH_DETAILS_NO_ECO:
						leftSide = currentLanguage->eco;
						rightSideConst = ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_NO_ECO) != 0) ? currentLanguage->no : currentLanguage->yes);
						break;
					case CH_DETAILS_TA_TX_TS1:
					case CH_DETAILS_TA_TX_TS2:
						{
							bool isTS1 = (mNum == CH_DETAILS_TA_TX_TS1);

							leftSide = (isTS1 ? currentLanguage->transmitTalkerAliasTS1 : currentLanguage->transmitTalkerAliasTS2);
							if (CH_IS_DMR(&tmpChannel))
							{
								switch(codeplugGetTATxForTS(&tmpChannel, (isTS1 ? 0 : 1)))
								{
									case TA_TX_OFF:
										rightSideConst = currentLanguage->off;
										break;
									case TA_TX_APRS:
										rightSideConst = currentLanguage->APRS;
										break;
									case TA_TX_TEXT:
										rightSideConst = currentLanguage->ta_text;
										break;
									case TA_TX_BOTH:
										rightSideConst = currentLanguage->both;
										break;
								}
							}
							else
							{
								rightSideConst = currentLanguage->n_a;
							}
						}
						break;
					case CH_DETAILS_APRS_CONFIG:
						leftSide = currentLanguage->APRS;
						if (hasAprsConfig)
						{
							snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "%s", aprsConfigName);
						}
						else
						{
							rightSideConst = currentLanguage->none;
						}
						break;
#if defined(ENABLE_AES)
					case CH_DETAILS_ENCRYPT:
						leftSide = currentLanguage->encrypt_tx;
						// Канал із власним DMR ID більше не виняток: слот ключа там лежить
						// в іншому байті, див. codeplugChannelGetAesKeySlot() у codeplug.h.
						if (rootMenuIsVFO || (CH_NOT_DMR(&tmpChannel)))
						{
							rightSideConst = currentLanguage->n_a;
						}
						// Global TX key/"Inherit" прибрано: лише Off або конкретний ключ.
						// Старий slot 0 (спадок) показуємо як Off -- він тепер = без шифру.
						else if ((codeplugChannelGetAesKeySlot(&tmpChannel) == 0) ||
								(codeplugChannelGetAesKeySlot(&tmpChannel) == 0xFF))
						{
							strcpy(rightSideVar, "Off");
						}
						else
						{
							snprintf(rightSideVar, SCREEN_LINE_BUFFER_SIZE, "Key %u", codeplugChannelGetAesKeySlot(&tmpChannel));
#if defined(AES_KEY_NAMES_ENABLED)
							/* R64C: у ключа є власне ім'я -- «N ім'я» замість «Key N» (скорочується рядком "%s:%s" до 16 символів). Без імені рядок не змінюється. */
							{
								char keyNm[AESN_CHARS + 1U];

								if (dmrAesKeyNameGet((uint8_t)codeplugChannelGetAesKeySlot(&tmpChannel), keyNm) != 0)
								{
									/* R65A: з повним підписом «Шифр. TX:» ім'я не вміщалось і обривалось посеред слова -- короткий підпис і скорочення з «..» */
									leftSide = AESK_DET_LABEL_SHORT;
									nameEdFitLabel(rightSideVar, (unsigned)codeplugChannelGetAesKeySlot(&tmpChannel), keyNm, (SCREEN_LINE_BUFFER_SIZE - 1U) - (unsigned)strlen(AESK_DET_LABEL_SHORT) - 1U);
								}
							}
#endif
						}
						break;
#endif
#if defined(ENABLE_ROAM_RETRY)
					case CH_DETAILS_ROAM_LIST:
						leftSide = ROAM_DET_LABEL;
						if (rootMenuIsVFO)
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							roamListText(roamRecList(&tmpChannel), rightSideVar, SCREEN_LINE_BUFFER_SIZE);
#if defined(ROAM_NAMES_ENABLED)
							/* R64: у списка є ім'я -- «Роум.:N ім'я» (з повним підписом «Роум.список:» ім'я не вміщається в 16 символів рядка). Без імені рядок не змінюється. */
							if (roamRecList(&tmpChannel) != 0U)
							{
								char roamNm[ROAM_NAME_LEN + 1U];

								if (roamNameGet(roamRecList(&tmpChannel), roamNm) && (roamNm[0] != 0))
								{
									leftSide = ROAM_DET_LABEL_SHORT;
									nameEdFitLabel(rightSideVar, (unsigned)roamRecList(&tmpChannel), roamNm, (SCREEN_LINE_BUFFER_SIZE - 1U) - (unsigned)strlen(ROAM_DET_LABEL_SHORT) - 1U);   /* R65A: «..» як ознака обрізання */
								}
							}
#endif
						}
						break;
#endif
					case CH_DETAILS_DMR_FORCE_DMO:
						leftSide = currentLanguage->dmr_force_dmo;
#if defined(YSF_GM_ENABLED)
						if (CH_IS_YSF(&tmpChannel))
						{
							leftSide = "GM";   // YSF: на місці «DMO» -- свій маяк Group Monitor
							rightSideConst = (ysfChannelGm(&tmpChannel) ? currentLanguage->on : currentLanguage->off);
						}
						else
#endif
						if (CH_NOT_DMR(&tmpChannel))
						{
							rightSideConst = currentLanguage->n_a;
						}
						else
						{
							rightSideConst = ((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_FORCE_DMO) != 0) ? currentLanguage->yes : currentLanguage->no);
						}
						break;
				}

				if (leftSide != NULL)
				{
					snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%s:%s", leftSide, (rightSideVar[0] ? rightSideVar : (rightSideConst ? rightSideConst : "")));
				}
				else
				{
					strcpy(buf, rightSideVar);
				}

				if ((i == 0) && allowedToSpeakUpdate && (uiDataGlobal.FreqEnter.index == 0))
				{
					if (!isFirstRun && (menuDataGlobal.menuOptionsSetQuickkey == 0))
					{
						voicePromptsInit();
					}

					if ((mNum == CH_DETAILS_NAME) && (rightSideVar[0] == 0))
					{
						if (nameInError)
						{
							voicePromptsAppendLanguageString(currentLanguage->error);
							voicePromptsAppendPrompt(PROMPT_SILENCE);
						}
						voicePromptsAppendLanguageString(currentLanguage->name);
						voicePromptsAppendPrompt(PROMPT_SILENCE);
						voicePromptsAppendLanguageString(currentLanguage->none);
					}
					else if ((mNum == CH_DETAILS_RXCSS) || (mNum == CH_DETAILS_TXCSS))
					{
						if (CH_NOT_DMR(&tmpChannel))
						{
							switch (mNum)
							{
								case CH_DETAILS_RXCSS:
									announceCSSCode(tmpChannel.rxTone, RxCSSType, DIRECTION_RECEIVE, true, AUDIO_PROMPT_MODE_VOICE_LEVEL_3);
									break;
								case CH_DETAILS_TXCSS:
									announceCSSCode(tmpChannel.txTone, TxCSSType, DIRECTION_TRANSMIT, true, AUDIO_PROMPT_MODE_VOICE_LEVEL_3);
									break;
								default:
									break;
							}
						}
						else
						{
							voicePromptsAppendString(((mNum == CH_DETAILS_RXCSS) ? "Rx CSS" : "Tx CSS"));
							voicePromptsAppendLanguageString(currentLanguage->n_a);
						}
					}
					else if (mNum == CH_DETAILS_VOX)
					{
						voicePromptsAppendPrompt(PROMPT_VOX);
						voicePromptsAppendLanguageString(rightSideConst);
					}
					else if ((mNum == CH_DETAILS_POWER) &&
							((tmpChannel.libreDMR_Power != 0) && (uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL)))
					{
						char buf2[SCREEN_LINE_BUFFER_SIZE];
						char *p;

						voicePromptsAppendLanguageString(leftSide);
						memcpy(buf2, rightSideVar, SCREEN_LINE_BUFFER_SIZE);
						if ((p = strstr(buf2, "mW")))
						{
							*p = 0;
							voicePromptsAppendString(buf2);
							voicePromptsAppendPrompt(PROMPT_MILLIWATTS);
						}
						else if (strstr(buf2, "+W-"))
						{
							voicePromptsAppendLanguageString(currentLanguage->user_power);
						}
						else if ((p = strstr(buf2, "W")))
						{
							*p = 0;
							voicePromptsAppendString(buf2);
							voicePromptsAppendPrompt((((tmpChannel.libreDMR_Power - 1) == 4) ? PROMPT_WATT : PROMPT_WATTS));
						}
					}
					else
					{
						if (leftSide != NULL)
						{
							voicePromptsAppendLanguageString(leftSide);
						}

						if ((rightSideVar[0] != 0) || ((rightSideVar[0] == 0) && (rightSideConst == NULL)))
						{
							voicePromptsAppendString(rightSideVar);
						}
						else
						{
							voicePromptsAppendLanguageString(rightSideConst);
						}

						if (rightSideUnitsPrompt != PROMPT_SILENCE)
						{
							voicePromptsAppendPrompt(rightSideUnitsPrompt);
						}

						if (rightSideUnitsStr != NULL)
						{
							strncat(rightSideVar, rightSideUnitsStr, (SCREEN_LINE_BUFFER_SIZE - 1) - strlen(rightSideVar));   // аудит 2026-12-28: межа -- залишок буфера, а не його розмір
						}
					}

					if (menuDataGlobal.menuOptionsTimeout != -1)
					{
						promptsPlayNotAfterTx();
					}
					else
					{
						menuDataGlobal.menuOptionsTimeout = 0;// clear flag indicating that a QuickKey has just been set
					}
				}

				// QuickKeys
				if (menuDataGlobal.menuOptionsTimeout > 0)
				{
					menuDisplaySettingOption(leftSide, (rightSideVar[0] ? rightSideVar : rightSideConst));
				}
				else
				{
					if (rightSideUnitsStr != NULL)
					{
						strncat(buf, rightSideUnitsStr, (SCREEN_LINE_BUFFER_SIZE - 1) - strlen(buf));
					}

					switch(mNum)
					{
						case CH_DETAILS_NAME:
							menuDisplayEntry(i, mNum, buf, -1, THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
							break;

						default:
							menuDisplayEntry(i, mNum, buf, (((leftSide != NULL) ? strlen(leftSide) : (strchr(rightSideVar, ':') - rightSideVar)) + 1), THEME_ITEM_FG_MENU_ITEM, THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
							break;
					}
				}
			}
		}
	}

#if defined(CH_NAME_KEY_HINT)
	if ((settingOption == false) && (uiDataGlobal.FreqEnter.index == 0) && (menuDataGlobal.currentItemIndex == CH_DETAILS_NAME) && (uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL))
	{
#if defined(CH_NAME_MT)
		chMtHint();
#else
		int alphaIdx = 0;
		const char *alphaMap = keypadAlphaPreviewMap(&alphaIdx);

		displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);

		if (alphaMap != NULL)
		{
			uiSmsKeyHintMap(alphaMap, alphaIdx, 2, CH_NAME_HINT_Y);   // літери клавіші, що гортається (та сама відмальовка, що й у повідомленнях)
		}
		else
		{
			displayPrintCore(2, CH_NAME_HINT_Y, "1=.,@ 2=abc ... 9=wxyz", FONT_SIZE_1, TEXT_ALIGN_LEFT, false);   // до першого натискання -- загальна підказка (ASCII, без таблиць)
		}

		displayThemeResetToDefault();
#endif
	}
#endif

	displayRender();
}

static void updateFrequency(int frequency)
{
	switch (menuDataGlobal.currentItemIndex)
	{
		case CH_DETAILS_RXFREQ:
			tmpChannel.rxFreq = frequency;
			break;
		case CH_DETAILS_TXFREQ:
			tmpChannel.txFreq = frequency;
			break;
	}

	freqEnterReset();
}

static void handleEvent(uiEvent_t *ev)
{
	int tmpVal;
	CodeplugRxGroup_t rxGroupBuf;
	CodeplugContact_t contactBuf;
	//bool isDirty = false;

	if ((menuDataGlobal.menuOptionsTimeout > 0) && (!BUTTONCHECK_DOWN(ev, BUTTON_SK2)))
	{
		menuDataGlobal.menuOptionsTimeout--;
		if (menuDataGlobal.menuOptionsTimeout == 0)
		{
			resetChannelData();
			menuSystemPopPreviousMenu();
			return;
		}
	}

#if defined(CH_NAME_MT)
	if ((ev->events & KEY_EVENT) && chMtPreKey(ev))
	{
		return;
	}
#endif

	if (ev->events & FUNCTION_EVENT)
	{
		if (ev->function == FUNC_REDRAW)
		{
			updateScreen(false, false);
			return;
		}
		else if ((QUICKKEY_TYPE(ev->function) == QUICKKEY_MENU) && (QUICKKEY_ENTRYID(ev->function) < NUM_CH_DETAILS_ITEMS))
		{
#if defined(CH_DETAILS_HIDE_LOCATION)
			/* R133-CHANLOC: клавіша, збережена на сховану координату -- «Деталі» на першому пункті; її дію (вліво/вправо) не виконувати. */
			if (chDetailsItemPosition((int)QUICKKEY_ENTRYID(ev->function)) < 0)
			{
				menuDataGlobal.currentItemIndex = chDetailsItemAt(0);
				updateScreen(false, true);
				return;
			}
#endif
			menuDataGlobal.currentItemIndex = QUICKKEY_ENTRYID(ev->function);
		}

		if ((QUICKKEY_FUNCTIONID(ev->function) != 0) &&
			((menuDataGlobal.currentItemIndex != CH_DETAILS_NAME) && (menuDataGlobal.currentItemIndex != CH_DETAILS_RXFREQ) && (menuDataGlobal.currentItemIndex != CH_DETAILS_TXFREQ)))
		{
			menuDataGlobal.menuOptionsTimeout = 1000;
		}

		updateScreen(false, true);
	}

	if (ev->events & BUTTON_EVENT)
	{
		if (BUTTONCHECK_SHORTUP(ev, BUTTON_SK1))
		{
			if (menuDataGlobal.currentItemIndex == CH_DETAILS_RXCSS)
			{
				announceCSSCode(tmpChannel.rxTone, RxCSSType, DIRECTION_RECEIVE, true, PROMPT_THRESHOLD_NEVER_PLAY_IMMEDIATELY);
			}
			else if (menuDataGlobal.currentItemIndex == CH_DETAILS_TXCSS)
			{
				announceCSSCode(tmpChannel.txTone, TxCSSType, DIRECTION_TRANSMIT, true, PROMPT_THRESHOLD_NEVER_PLAY_IMMEDIATELY);
			}
		}

		if (repeatVoicePromptOnSK1(ev))
		{
			return;
		}
	}

	if ((menuDataGlobal.currentItemIndex == CH_DETAILS_RXFREQ) || (menuDataGlobal.currentItemIndex == CH_DETAILS_TXFREQ) ||
			(menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID) ||
			((rootMenuIsVFO == false) &&
					((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) || (menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON))))
	{
		if (uiDataGlobal.FreqEnter.index != 0)
		{
			if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
			{
				int endDigit = ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) ? 6 : ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON) ? 7 : 8));
				int number = freqEnterRead(0, endDigit, (menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID));

				if (((menuDataGlobal.currentItemIndex == CH_DETAILS_RXFREQ) || (menuDataGlobal.currentItemIndex == CH_DETAILS_TXFREQ))
						&& (trxGetBandFromFrequency(number) != FREQUENCY_OUT_OF_BAND))
				{
					updateFrequency(number);
				}
				else if ((menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID)
						&& (((number >= MIN_TG_OR_PC_VALUE) && (number <= MAX_TG_OR_PC_VALUE)) || (number == 0)))
				{
					codeplugChannelSetOptionalDMRID(&tmpChannel, number);
					freqEnterReset();
				}
				else if(((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) && (number <= 900000)) ||
						((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON) && (number <= 1800000)))
				{
					coordinateUpdate(number);
				}
				else
				{
					menuChannelDetailsExitCode |= MENU_STATUS_ERROR;
				}
				updateScreen(false, true);
				return;
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
			{
				freqEnterReset();
				updateScreen(false, true);
				return;
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_LEFT))
			{
				char buf[SCREEN_LINE_BUFFER_SIZE];

				uiDataGlobal.FreqEnter.index--;
				uiDataGlobal.FreqEnter.digits[uiDataGlobal.FreqEnter.index] = '-';

				voicePromptsInit();
				snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%c%c%c%s%c%c%c%c%c", uiDataGlobal.FreqEnter.digits[0], uiDataGlobal.FreqEnter.digits[1], uiDataGlobal.FreqEnter.digits[2], (menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID) ? "" : ".",
						uiDataGlobal.FreqEnter.digits[3], uiDataGlobal.FreqEnter.digits[4], uiDataGlobal.FreqEnter.digits[5], uiDataGlobal.FreqEnter.digits[6], uiDataGlobal.FreqEnter.digits[7]);
				buf[(menuDataGlobal.currentItemIndex != CH_DETAILS_DMRID) ? ((uiDataGlobal.FreqEnter.index > 2) ? (uiDataGlobal.FreqEnter.index + 1) : uiDataGlobal.FreqEnter.index) : uiDataGlobal.FreqEnter.index] = 0;
				voicePromptsAppendString(buf);
				if (menuDataGlobal.currentItemIndex != CH_DETAILS_DMRID)
				{
					voicePromptsAppendPrompt(PROMPT_MEGAHERTZ);
				}
				voicePromptsPlay();

				updateScreen(false, true);

				return;
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_UP))
			{
				if ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) || (menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON))
				{
					coordinateIsNeg = false;
					coordinateVoicePromptSpellCardinal();
				}

				updateScreen(false, true);
			}
			else if (KEYCHECK_SHORTUP(ev->keys, KEY_DOWN))
			{
				if ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) || (menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON))
				{
					coordinateIsNeg = true;
					coordinateVoicePromptSpellCardinal();
				}

				updateScreen(false, true);
			}
		}

		if (uiDataGlobal.FreqEnter.index < ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) ? 6 : ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON) ? 7 : 8)))
		{
			if (!BUTTONCHECK_DOWN(ev, BUTTON_SK2))
			{
				int keyval = menuGetKeypadKeyValue(ev, true);

				if ((keyval != 99) &&
						((menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID) ||
								((rootMenuIsVFO == false) &&
										((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) || (menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON))) ||
								(((uiDataGlobal.FreqEnter.index == 0) && (keyval == 0)) == false)))
				{
					int endDigit = ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) ? 6 : ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON) ? 7 : 8));

					voicePromptsInit();
					voicePromptsAppendInteger(keyval);
					voicePromptsPlay();

					uiDataGlobal.FreqEnter.digits[uiDataGlobal.FreqEnter.index] = (char) keyval + '0';
					uiDataGlobal.FreqEnter.index++;

					if (uiDataGlobal.FreqEnter.index == endDigit)
					{
						int number = freqEnterRead(0, endDigit, (menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID));

						if (((menuDataGlobal.currentItemIndex == CH_DETAILS_RXFREQ) || (menuDataGlobal.currentItemIndex == CH_DETAILS_TXFREQ))
								&& (trxGetBandFromFrequency(number) != FREQUENCY_OUT_OF_BAND))
						{
							updateFrequency(number);
						}
						else if ((menuDataGlobal.currentItemIndex == CH_DETAILS_DMRID)
								&& (((number >= MIN_TG_OR_PC_VALUE) && (number <= MAX_TG_OR_PC_VALUE)) || (number == 0)))
						{
							codeplugChannelSetOptionalDMRID(&tmpChannel, number);
							freqEnterReset();
						}
						else if (((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) && (number <= 900000)) ||
								((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON) && (number <= 1800000)))
						{
							coordinateUpdate(number);
						}
						else
						{
							uiDataGlobal.FreqEnter.index--;
							uiDataGlobal.FreqEnter.digits[uiDataGlobal.FreqEnter.index] = '-';
							soundSetMelody(MELODY_ERROR_BEEP);
						}
					}

					updateScreen(false, true);
					return;
				}
			}
			else
			{
				if (KEYCHECK_PRESS_NUMBER(ev->keys))
				{
					soundSetMelody(MELODY_ERROR_BEEP);
				}
			}
		}
	}

	// We're entering some numbers, don't go further.
	if (uiDataGlobal.FreqEnter.index != 0)
	{
		return;
	}

	// Not entering a frequency numeric digit
	bool allowedToSpeakUpdate = true;

	if ((ev->events & KEY_EVENT) && (menuDataGlobal.menuOptionsSetQuickkey == 0) && (menuDataGlobal.menuOptionsTimeout == 0))
	{
		if (KEYCHECK_PRESS(ev->keys, KEY_DOWN))
		{
#if defined(CH_DETAILS_HIDE_LOCATION)
			menuDataGlobal.currentItemIndex = chDetailsNeighbour(menuDataGlobal.currentItemIndex, 1);
#else
			menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, NUM_CH_DETAILS_ITEMS);
#endif
			updateScreen(false, true);
			menuChannelDetailsExitCode |= MENU_STATUS_LIST_TYPE;
		}
		else if (KEYCHECK_PRESS(ev->keys, KEY_UP))
		{
#if defined(CH_DETAILS_HIDE_LOCATION)
			menuDataGlobal.currentItemIndex = chDetailsNeighbour(menuDataGlobal.currentItemIndex, CH_DETAILS_NUM_VISIBLE - 1);
#else
			menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, NUM_CH_DETAILS_ITEMS);
#endif
			updateScreen(false, true);
			menuChannelDetailsExitCode |= MENU_STATUS_LIST_TYPE;
		}
#if defined(HAS_GPS)
		else if (KEYCHECK_LONGDOWN(ev->keys, KEY_STAR))
		{
			if ((rootMenuIsVFO == false) && ((menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LAT) || (menuDataGlobal.currentItemIndex == CH_DETAILS_LOCATION_LON)))
			{
				if (((SETTINGS_GPS_MODE_EFFECTIVE(nonVolatileSettings) >= GPS_MODE_ON) && ((gpsData.Status & GPS_STATUS_HAS_FIX) != 0)))
				{
					coordinateSetLatOrLonCoord(gpsData.LatitudeHiRes, gpsData.LongitudeHiRes, COORDINATE_CHANNEL_LAT_AND_LON);

					if ((nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_BEEP) && (nonVolatileSettings.audioPromptMode < AUDIO_PROMPT_MODE_VOICE_THRESHOLD))
					{
						nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;
					}

					updateScreen(false, true);
				}
				else
				{
					menuChannelDetailsExitCode |= MENU_STATUS_ERROR;
				}
			}
		}
#endif
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			if (strlen(channelName) == 0) // Do not permit empty names, like CPS does
			{
				menuDataGlobal.currentItemIndex = CH_DETAILS_NAME;
				nameInError = true;
				updateScreen(false, true);
				nameInError = false;
				menuChannelDetailsExitCode |= MENU_STATUS_ERROR;
			}
			else
			{
				bool playVP = saveChanges(ev);

				menuSystemPopAllAndDisplayRootMenu();

				if (playVP)
				{
					voicePromptsPlay();
				}
			}
			return;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			menuSystemPopPreviousMenu();
			return;
		}
		else if (KEYCHECK_SHORTUP_NUMBER(ev->keys) && BUTTONCHECK_DOWN(ev, BUTTON_SK2))
		{
			menuDataGlobal.menuOptionsSetQuickkey = ev->keys.key;
			updateScreen(false, false);
		}
	}

	if ((ev->events & (KEY_EVENT | FUNCTION_EVENT)) && (menuDataGlobal.menuOptionsSetQuickkey == 0))
	{
		if (KEYCHECK_LONGDOWN(ev->keys, KEY_RIGHT) || KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_RIGHT))
		{
			if (menuDataGlobal.currentItemIndex == CH_DETAILS_NAME)
			{
#if !defined(CH_NAME_MT)
				namePos = strlen(channelName);
				updateScreen(false, !voicePromptsIsPlaying());
#endif
			}
			else if ((menuDataGlobal.currentItemIndex == CH_DETAILS_RXCSS) || (menuDataGlobal.currentItemIndex == CH_DETAILS_TXCSS))
			{
				goto handlesRightKey;
			}
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_RIGHT)
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				|| KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_INCREMENT)
#endif
				|| (QUICKKEY_FUNCTIONID(ev->function) == FUNC_RIGHT))
		{
			handlesRightKey:
			if (menuDataGlobal.menuOptionsTimeout > 0)
			{
				menuDataGlobal.menuOptionsTimeout = 1000;
			}

			switch(menuDataGlobal.currentItemIndex)
			{
				case CH_DETAILS_NAME:
					if (uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL)
					{
#if defined(CH_NAME_MT)
						allowedToSpeakUpdate = false;   /* праворуч у назві -- нічого: набір завжди в кінець, як у повідомленнях */
#else
						moveCursorRightInString(channelName, &namePos, 16, BUTTONCHECK_DOWN(ev, BUTTON_SK2));
						updateCursor(true);
						allowedToSpeakUpdate = (strlen(channelName) == 0);
#endif
					}
					break;
				case CH_DETAILS_RXFREQ:
				case CH_DETAILS_TXFREQ:
					applyShiftOffset(true);
					break;
				case CH_DETAILS_MODE:
#if defined(YSF_ENABLED)
					if (CH_IS_YSF(&tmpChannel))   // YSF -> DMR -> FM
					{
						ysfChannelSet(&tmpChannel, false);
					}
					else
#endif
					if (tmpChannel.chMode == RADIO_MODE_DIGITAL)
					{
						tmpChannel.chMode = RADIO_MODE_ANALOG;
					}
					break;
				case CH_DETAILS_USE_LOCATION:
					if (rootMenuIsVFO == false)
					{
						codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_USE_LOCATION, 1);
					}
					break;
				case CH_DETAILS_LOCATION_LAT: // NOOP
				case CH_DETAILS_LOCATION_LON:
					break;
				case CH_DETAILS_DMR_CC:
#if defined(YSF_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						if (ysfChannelDgTx(&tmpChannel) < YSF_DGID_MAX)
						{
							ysfChannelSetDgTx(&tmpChannel, (uint8_t)(ysfChannelDgTx(&tmpChannel) + 1U));
						}
					}
					else
#endif
					if (tmpChannel.chMode == RADIO_MODE_DIGITAL)
					{
						if (tmpChannel.txColor < 15)
						{
							tmpChannel.txColor++;
							trxSetDMRColourCode(tmpChannel.txColor);
						}
					}
					break;
				case CH_DETAILS_DMR_TS:
#if defined(YSF_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						if (ysfChannelDgRx(&tmpChannel) < YSF_DGID_MAX)
						{
							ysfChannelSetDgRx(&tmpChannel, (uint8_t)(ysfChannelDgRx(&tmpChannel) + 1U));
						}
					}
					else
#endif
					if (tmpChannel.chMode == RADIO_MODE_DIGITAL)
					{
						codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_TIMESLOT_TWO, 1);
					}
					break;
				case CH_DETAILS_RXCSS:
					if ((tmpChannel.chMode == RADIO_MODE_ANALOG) &&
							((tmpChannel.aprsConfigIndex == 0) || (hasAprsConfig && (aprsConfig.txFrequency != 0U))))
					{
						bool voicePromptWasPlaying = voicePromptsIsPlaying();

						cssIncrementFromEvent(ev, &tmpChannel.rxTone, &RxCSSIndex, &RxCSSType);
						trxSetRxCSS(RADIO_DEVICE_PRIMARY, tmpChannel.rxTone);
						announceCSSCode(tmpChannel.rxTone, RxCSSType,
								(((voicePromptWasPlaying == false) && (nonVolatileSettings.audioPromptMode > AUDIO_PROMPT_MODE_VOICE_LEVEL_2)) ? DIRECTION_RECEIVE : DIRECTION_NONE),
								(voicePromptWasPlaying == false), AUDIO_PROMPT_MODE_VOICE_LEVEL_1);
						allowedToSpeakUpdate = false;
					}
					break;
				case CH_DETAILS_TXCSS:
					if ((tmpChannel.chMode == RADIO_MODE_ANALOG) &&
							((tmpChannel.aprsConfigIndex == 0) || (hasAprsConfig && (aprsConfig.txFrequency != 0U))))
					{
						bool voicePromptWasPlaying = voicePromptsIsPlaying();

						cssIncrementFromEvent(ev, &tmpChannel.txTone, &TxCSSIndex, &TxCSSType);
						announceCSSCode(tmpChannel.txTone, TxCSSType,
								(((voicePromptWasPlaying == false) && (nonVolatileSettings.audioPromptMode > AUDIO_PROMPT_MODE_VOICE_LEVEL_2)) ? DIRECTION_TRANSMIT : DIRECTION_NONE),
								(voicePromptWasPlaying == false), AUDIO_PROMPT_MODE_VOICE_LEVEL_1);
						allowedToSpeakUpdate = false;
					}
					break;
				case CH_DETAILS_BANDWIDTH:
					if (tmpChannel.chMode == RADIO_MODE_ANALOG)
					{
						codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_BW_25K, 1);// set 25kHz bit
					}
					break;
				case CH_DETAILS_FREQ_STEP:
					tmpVal = (tmpChannel.VFOflag5 >> 4) + 1;
					if (tmpVal > 7)
					{
						tmpVal = 7;
					}
					tmpChannel.VFOflag5 &= 0x0F;
					tmpChannel.VFOflag5 |= tmpVal << 4;
					break;
				case CH_DETAILS_TOT:
					if (tmpChannel.tot < 255)
					{
						tmpChannel.tot++;
					}
					break;
				case CH_DETAILS_RXONLY:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_RX_ONLY, 1);// set Channel RX-Only Bit
					break;
				case CH_DETAILS_ZONE_SKIP:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_ZONE_SKIP, 1);// set Channel Zone Skip bit (was Auto Scan)
					break;
				case CH_DETAILS_ALL_SKIP:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_ALL_SKIP, 1);// set Channel All Skip bit (was Lone Worker)
					break;
				case CH_DETAILS_RXGROUP:
#if defined(YSF_VW_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						ysfChannelSetVw(&tmpChannel, (ysfChannelVw(&tmpChannel) == false));   // DN <-> VW
					}
					else
#endif
					if (CH_IS_DMR(&tmpChannel))
					{
						tmpVal = SAFE_MIN((tmpChannel.rxGroupList + 1), CODEPLUG_RX_GROUPLIST_MAX);

						while (tmpVal <= CODEPLUG_RX_GROUPLIST_MAX) // 1 .. CODEPLUG_RX_GROUPLIST_MAX, codeplugRxGroupGetDataForIndex() is using (index - 1)
						{
							if (codeplugRxGroupGetDataForIndex(tmpVal, &rxGroupBuf))
							{
								tmpChannel.rxGroupList = tmpVal;
								break;
							}
							tmpVal++;
						}

						// RxGroup OR Contact could be selected at once
						if (tmpChannel.rxGroupList > 0)
						{
							tmpChannel.contact = 0;
						}
					}
					break;
				case CH_DETAILS_CONTACT:
#if defined(YSF_AMS_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						ysfChannelSetAms(&tmpChannel, (ysfChannelAms(&tmpChannel) == false));   // AMS увімк <-> вимк
					}
					else
#endif
					if (CH_IS_DMR(&tmpChannel))
					{
						tmpVal = SAFE_MIN((tmpChannel.contact + 1), CODEPLUG_CONTACTS_MAX);

						while (tmpVal <= CODEPLUG_CONTACTS_MAX) // 1 .. CODEPLUG_CONTACTS_MAX, codeplugContactGetDataForIndex() is using (index - 1)
						{
							if (codeplugContactGetDataForIndex(tmpVal, &contactBuf) && (contactBuf.name[0] != 0xFF))
							{
								tmpChannel.contact = tmpVal;
								break;
							}
							tmpVal++;
						}

						// RxGroup OR Contact could be selected at once
						if (tmpChannel.contact > 0)
						{
							tmpChannel.rxGroupList = 0;
						}
					}
					break;
				case CH_DETAILS_VOX:
#if defined(ENABLE_AES)
					/* ui8: на аналоговому APRS-каналі VOX «Н/Д» -- і змінювати прапорець не можна. */
					if (channelVoxIsAllowed((tmpChannel.chMode == RADIO_MODE_DIGITAL), tmpChannel.aprsConfigIndex))
#endif
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_VOX, 1);
					break;
				case CH_DETAILS_POWER:
					if ((uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL) &&
						(tmpChannel.libreDMR_Power < (MAX_POWER_SETTING_NUM + CODEPLUG_MIN_PER_CHANNEL_POWER)))
					{

							tmpChannel.libreDMR_Power++;
					}
					break;
				case CH_DETAILS_SQUELCH:
					if (tmpChannel.chMode == RADIO_MODE_ANALOG)
					{
						if (tmpChannel.sql < CODEPLUG_MAX_VARIABLE_SQUELCH)
						{
							tmpChannel.sql++;
						}
					}
					break;
				case CH_DETAILS_NO_BEEP:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_NO_BEEP, 0);
					break;
				case CH_DETAILS_NO_ECO:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_NO_ECO, 0);
					break;
				case CH_DETAILS_TA_TX_TS1:
				case CH_DETAILS_TA_TX_TS2:
					if (CH_IS_DMR(&tmpChannel))
					{
						bool isTS1 = (menuDataGlobal.currentItemIndex == CH_DETAILS_TA_TX_TS1);
						CodeplugTATxDestination_t v = codeplugGetTATxForTS(&tmpChannel, (isTS1 ? 0 : 1));

						if (v < TA_TX_BOTH)
						{
							v++;
							codeplugSetTATxForTS(&tmpChannel, (isTS1 ? 0 : 1), v);
						}
					}
					break;
				case CH_DETAILS_APRS_CONFIG:
					if (tmpChannel.aprsConfigIndex < codeplugAPRSConfigGetCount())
					{
						tmpChannel.aprsConfigIndex++;
						readAprsConfig();
					}
					break;
#if defined(ENABLE_AES)
				case CH_DETAILS_ENCRYPT:
					if ((rootMenuIsVFO == false) && (CH_IS_DMR(&tmpChannel)))
					{
						// Порядок: Off, Key 1 ... Key 15 (без Inherit). 0 = Off.
						uint8_t slot = codeplugChannelGetAesKeySlot(&tmpChannel);
						int eidx = ((slot >= 1) && (slot <= 15)) ? slot : 0;
						if (eidx < 15) { eidx++; }
						codeplugChannelSetAesKeySlot(&tmpChannel, (eidx == 0) ? 0xFF : (uint8_t)eidx);
					}
					break;
#endif
#if defined(ENABLE_ROAM_RETRY)
				case CH_DETAILS_ROAM_LIST:
					if ((rootMenuIsVFO == false) && (roamRecStepList(&tmpChannel, 1) == false))
					{
						uiNotificationShowShort(1500, ROAM_MSG_UNSUITABLE, true);   // аналог, DMO, симплекс, лише прийом, поза діапазоном
					}
					break;
#endif
				case CH_DETAILS_DMR_FORCE_DMO:
#if defined(YSF_GM_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						ysfChannelSetGm(&tmpChannel, true);
					}
#endif
					if (CH_IS_DMR(&tmpChannel))
					{
						codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_FORCE_DMO, 1);// Set Channel DMR Force DMO Bit
					}
					break;
			}

			if (ev->events & FUNCTION_EVENT)
			{
				if (saveChanges(ev))
				{
					voicePromptsPlay();
				}
			}

			updateScreen(false, allowedToSpeakUpdate);
		}
		else if (KEYCHECK_LONGDOWN(ev->keys, KEY_LEFT) || KEYCHECK_LONGDOWN_REPEAT(ev->keys, KEY_LEFT))
		{
			if (menuDataGlobal.currentItemIndex == CH_DETAILS_NAME)
			{
#if !defined(CH_NAME_MT)
				namePos = 0;
				updateScreen(false, !voicePromptsIsPlaying());
#endif
			}
			else if ((menuDataGlobal.currentItemIndex == CH_DETAILS_RXCSS) || (menuDataGlobal.currentItemIndex == CH_DETAILS_TXCSS))
			{
				goto handlesLeftKey;
			}
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_LEFT)
#if defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				|| KEYCHECK_SHORTUP(ev->keys, KEY_ROTARY_DECREMENT)
#endif
				|| (QUICKKEY_FUNCTIONID(ev->function) == FUNC_LEFT))
		{
			handlesLeftKey:
			if (menuDataGlobal.menuOptionsTimeout > 0)
			{
				menuDataGlobal.menuOptionsTimeout = 1000;
			}

			switch(menuDataGlobal.currentItemIndex)
			{
				case CH_DETAILS_NAME:
					if (uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL)
					{
#if defined(CH_NAME_MT)
						chMtBackspace();   /* ліворуч -- стерти символ, як у повідомленнях */
						allowedToSpeakUpdate = (strlen(channelName) == 0);
#else
						moveCursorLeftInString(channelName, &namePos, BUTTONCHECK_DOWN(ev, BUTTON_SK2));
						updateCursor(true);
						allowedToSpeakUpdate = (strlen(channelName) == 0);
#endif
					}
					break;
				case CH_DETAILS_RXFREQ:
				case CH_DETAILS_TXFREQ:
					applyShiftOffset(false);
					break;
				case CH_DETAILS_MODE:
					if (tmpChannel.chMode == RADIO_MODE_ANALOG)   // FM -> DMR -> YSF
					{
						tmpChannel.chMode = RADIO_MODE_DIGITAL;
						codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_BW_25K, 0);// clear 25kHz bit
					}
#if defined(YSF_ENABLED)
					else if (CH_IS_YSF(&tmpChannel) == false)
					{
						ysfChannelSet(&tmpChannel, true);
					}
#endif
					break;
				case CH_DETAILS_USE_LOCATION:
					if (rootMenuIsVFO == false)
					{
						codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_USE_LOCATION, 0);
					}
					break;
				case CH_DETAILS_LOCATION_LAT: // NOOP
				case CH_DETAILS_LOCATION_LON:
					break;
				case CH_DETAILS_DMR_CC:
#if defined(YSF_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						if (ysfChannelDgTx(&tmpChannel) > 0U)
						{
							ysfChannelSetDgTx(&tmpChannel, (uint8_t)(ysfChannelDgTx(&tmpChannel) - 1U));
						}
					}
					else
#endif
					if (tmpChannel.chMode == RADIO_MODE_DIGITAL)
					{
						if (tmpChannel.txColor > 0)
						{
							tmpChannel.txColor--;
							trxSetDMRColourCode(tmpChannel.txColor);
						}
					}
					break;
				case CH_DETAILS_DMR_TS:
#if defined(YSF_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						if (ysfChannelDgRx(&tmpChannel) > 0U)
						{
							ysfChannelSetDgRx(&tmpChannel, (uint8_t)(ysfChannelDgRx(&tmpChannel) - 1U));
						}
					}
					else
#endif
					if (tmpChannel.chMode == RADIO_MODE_DIGITAL)
					{
						codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_TIMESLOT_TWO, 0);
					}
					break;
				case CH_DETAILS_RXCSS:
					if ((tmpChannel.chMode == RADIO_MODE_ANALOG) &&
							((tmpChannel.aprsConfigIndex == 0) || (hasAprsConfig && (aprsConfig.txFrequency != 0U))))
					{
						bool voicePromptWasPlaying = voicePromptsIsPlaying();

						cssDecrementFromEvent(ev, &tmpChannel.rxTone, &RxCSSIndex, &RxCSSType);
						trxSetRxCSS(RADIO_DEVICE_PRIMARY, tmpChannel.rxTone);
						announceCSSCode(tmpChannel.rxTone, RxCSSType,
								(((voicePromptWasPlaying == false) && (nonVolatileSettings.audioPromptMode > AUDIO_PROMPT_MODE_VOICE_LEVEL_2)) ? DIRECTION_RECEIVE : DIRECTION_NONE),
								(voicePromptWasPlaying == false), AUDIO_PROMPT_MODE_VOICE_LEVEL_1);
						allowedToSpeakUpdate = false;
					}
					break;
				case CH_DETAILS_TXCSS:
					if ((tmpChannel.chMode == RADIO_MODE_ANALOG) &&
							((tmpChannel.aprsConfigIndex == 0) || (hasAprsConfig && (aprsConfig.txFrequency != 0U))))
					{
						bool voicePromptWasPlaying = voicePromptsIsPlaying();

						cssDecrementFromEvent(ev, &tmpChannel.txTone, &TxCSSIndex, &TxCSSType);
						announceCSSCode(tmpChannel.txTone, TxCSSType,
								(((voicePromptWasPlaying == false) && (nonVolatileSettings.audioPromptMode > AUDIO_PROMPT_MODE_VOICE_LEVEL_2)) ? DIRECTION_TRANSMIT : DIRECTION_NONE),
								(voicePromptWasPlaying == false), AUDIO_PROMPT_MODE_VOICE_LEVEL_1);
						allowedToSpeakUpdate = false;
					}
					break;
				case CH_DETAILS_BANDWIDTH:
					if (tmpChannel.chMode == RADIO_MODE_ANALOG)
					{
						codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_BW_25K, 0);// clear 25kHz bit
					}
					break;
				case CH_DETAILS_FREQ_STEP:
					tmpVal = (tmpChannel.VFOflag5 >> 4) - 1;
					if (tmpVal < 0)
					{
						tmpVal = 0;
					}
					tmpChannel.VFOflag5 &= 0x0F;
					tmpChannel.VFOflag5 |= tmpVal << 4;
					break;
				case CH_DETAILS_TOT:
					if (tmpChannel.tot > 0)
					{
						tmpChannel.tot--;
					}
					break;
				case CH_DETAILS_RXONLY:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_RX_ONLY, 0);// clear Channel RX-Only Bit
					break;
				case CH_DETAILS_ZONE_SKIP:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_ZONE_SKIP, 0);// clear Channel Zone Skip Bit (was Auto Scan bit)
					break;
				case CH_DETAILS_ALL_SKIP:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_ALL_SKIP, 0);// clear Channel All Skip Bit (was Lone Worker bit)
					break;
				case CH_DETAILS_RXGROUP:
#if defined(YSF_VW_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						ysfChannelSetVw(&tmpChannel, (ysfChannelVw(&tmpChannel) == false));   // DN <-> VW
					}
					else
#endif
					if (CH_IS_DMR(&tmpChannel))
					{
						tmpVal = tmpChannel.rxGroupList;

						tmpVal = SAFE_MAX((tmpVal - 1), 0);

						if (tmpVal == 0)
						{
							tmpChannel.rxGroupList = tmpVal;
						}
						else
						{
							while (tmpVal > 0)
							{
								if (codeplugRxGroupGetDataForIndex(tmpVal, &rxGroupBuf))
								{
									tmpChannel.rxGroupList = tmpVal;
									break;
								}
								tmpVal--;
							}
						}

						// RxGroup OR Contact could be selected at once
						if (tmpChannel.rxGroupList > 0)
						{
							tmpChannel.contact = 0;
						}
					}
					break;
				case CH_DETAILS_CONTACT:
#if defined(YSF_AMS_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						ysfChannelSetAms(&tmpChannel, (ysfChannelAms(&tmpChannel) == false));   // AMS увімк <-> вимк
					}
					else
#endif
					if (CH_IS_DMR(&tmpChannel))
					{
						tmpVal = tmpChannel.contact;

						tmpVal = SAFE_MAX((tmpVal - 1), 0);

						if (tmpVal == 0)
						{
							tmpChannel.contact = tmpVal;
						}
						else
						{
							while (tmpVal > 0)
							{
								if (codeplugContactGetDataForIndex(tmpVal, &contactBuf) && (contactBuf.name[0] != 0xFF))
								{
									tmpChannel.contact = tmpVal;
									break;
								}
								tmpVal--;
							}
						}

						// RxGroup OR Contact could be selected at once
						if (tmpChannel.contact > 0)
						{
							tmpChannel.rxGroupList = 0;
						}
					}
					break;
				case CH_DETAILS_VOX:
#if defined(ENABLE_AES)
					if (channelVoxIsAllowed((tmpChannel.chMode == RADIO_MODE_DIGITAL), tmpChannel.aprsConfigIndex))   /* ui8 */
#endif
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_VOX, 0);
					break;
				case CH_DETAILS_POWER:
					if ((uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL) &&
						(tmpChannel.libreDMR_Power > 0))
					{
						tmpChannel.libreDMR_Power--;
					}
					break;
				case CH_DETAILS_SQUELCH:
					if (tmpChannel.chMode == RADIO_MODE_ANALOG)
					{
						if (tmpChannel.sql >= CODEPLUG_MIN_VARIABLE_SQUELCH) // Here, we permit to reach 0 value, aka global squelch setting.
						{
							tmpChannel.sql--;
						}
					}
					break;
				case CH_DETAILS_NO_BEEP:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_NO_BEEP, 1);
					break;
				case CH_DETAILS_NO_ECO:
					codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_NO_ECO, 1);
					break;
				case CH_DETAILS_TA_TX_TS1:
				case CH_DETAILS_TA_TX_TS2:
					if (CH_IS_DMR(&tmpChannel))
					{
						bool isTS1 = (menuDataGlobal.currentItemIndex == CH_DETAILS_TA_TX_TS1);
						CodeplugTATxDestination_t v = codeplugGetTATxForTS(&tmpChannel, (isTS1 ? 0 : 1));

						if (v > TA_TX_OFF)
						{
							v--;
							codeplugSetTATxForTS(&tmpChannel, (isTS1 ? 0 : 1), v);
						}
					}
					break;
				case CH_DETAILS_APRS_CONFIG:
					if (tmpChannel.aprsConfigIndex > 0)
					{
						tmpChannel.aprsConfigIndex--;
						readAprsConfig();
					}
					break;
#if defined(ENABLE_AES)
				case CH_DETAILS_ENCRYPT:
					if ((rootMenuIsVFO == false) && (CH_IS_DMR(&tmpChannel)))
					{
						// Порядок: Off, Key 1 ... Key 15 (без Inherit). 0 = Off.
						uint8_t slot = codeplugChannelGetAesKeySlot(&tmpChannel);
						int eidx = ((slot >= 1) && (slot <= 15)) ? slot : 0;
						if (eidx > 0) { eidx--; }
						codeplugChannelSetAesKeySlot(&tmpChannel, (eidx == 0) ? 0xFF : (uint8_t)eidx);
					}
					break;
#endif
#if defined(ENABLE_ROAM_RETRY)
				case CH_DETAILS_ROAM_LIST:
					if (rootMenuIsVFO == false)
					{
						(void)roamRecStepList(&tmpChannel, -1);   // зняти зі списку завжди можна
					}
					break;
#endif
				case CH_DETAILS_DMR_FORCE_DMO:
#if defined(YSF_GM_ENABLED)
					if (CH_IS_YSF(&tmpChannel))
					{
						ysfChannelSetGm(&tmpChannel, false);
					}
#endif
					if (CH_IS_DMR(&tmpChannel))
					{
						codeplugChannelSetFlag(&tmpChannel, CHANNEL_FLAG_FORCE_DMO, 0);// Clear Channel DMR Force DMO Bit
					}
					break;
			}

			if (ev->events & FUNCTION_EVENT)
			{
				saveChanges(ev);
			}

			updateScreen(false, allowedToSpeakUpdate);
		}
		else if (!BUTTONCHECK_DOWN(ev, BUTTON_SK2) && (menuDataGlobal.currentItemIndex == CH_DETAILS_NAME) && (uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL))
		{
			// vk3kyy - Commented this out, as BUTTON_SK2 is now changed in the enclosing if, as this was needed so that QuicKeys worked (see also next comment below)
			//if (!BUTTONCHECK_DOWN(ev, BUTTON_SK2))
#if defined(CH_NAME_MT)
			if (chMtIsKey(ev->keys.key) && chMtKey(ev))
			{
				updateScreen(false, false);
				updateCursor(true);
			}
#else
			{
				if ((ev->keys.event == KEY_MOD_PREVIEW) && (namePos < 16))
				{
					channelName[namePos] = ev->keys.key;
					updateCursor(true);
					announceChar(ev->keys.key);
					updateScreen(false, false);
				}
				else if ((ev->keys.event == KEY_MOD_PRESS) && (namePos < 16))
				{
					channelName[namePos] = ev->keys.key;
					if ((namePos < strlen(channelName)) && (namePos < 15))
					{
						namePos++;
					}
					updateCursor(true);
					announceChar(ev->keys.key);
					updateScreen(false, false);
				}
			}
#endif
			/*
			 * vk3kyy - needed to stop this code because it interferes with the QuickKeys and saveing of the channel SK2 + Green
			 * And I don't know what it was intended to do.
			else
			{
				keyboardReset();
				keypadAlphaEnable = true;
				soundSetMelody(MELODY_ERROR_BEEP);
			}*/
		}
		else if ((ev->keys.event & KEY_MOD_PRESS) && (menuDataGlobal.menuOptionsTimeout > 0))
		{
			menuDataGlobal.menuOptionsTimeout = 0;
			resetChannelData();
			menuSystemPopPreviousMenu();
			return;
		}
	}

	if (uiQuickKeysIsStoring(ev))
	{
		uiQuickKeysStore(ev, &menuChannelDetailsExitCode);

		updateScreen(false, true);
	}
}

static void cssIncrementFromEvent(uiEvent_t *ev, uint16_t *tone, uint8_t *index, CodeplugCSSTypes_t *type)
{
	if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		switch (*type)
		{
			case CSS_TYPE_CTCSS:
				if (*index < (TRX_NUM_CTCSS - 1))
				{
					*index = (TRX_NUM_CTCSS - 1);
					*tone = TRX_CTCSSTones[*index];
				}
				else
				{
					*type = CSS_TYPE_DCS;
					*index = 0;
					*tone = TRX_DCSCodes[*index] | CSS_TYPE_DCS;
				}
				break;
			case CSS_TYPE_DCS:
				if (*index < (TRX_NUM_DCS - 1))
				{
					*index = (TRX_NUM_DCS - 1);
					*tone = TRX_DCSCodes[*index] | CSS_TYPE_DCS;
				}
				else
				{
					*type = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED);
					*index = 0;
					*tone = TRX_DCSCodes[*index] | CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED;
				}
				break;
			case (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED):
				if (*index < (TRX_NUM_DCS - 1))
				{
					*index = (TRX_NUM_DCS - 1);
					*tone = TRX_DCSCodes[*index] | CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED;
				}
				break;
			case CSS_TYPE_NONE:
				*type = CSS_TYPE_CTCSS;
				*index = 0;
				*tone = TRX_CTCSSTones[*index];
				break;
			default:
				break;
		}
	}
	else
	{
		// Step +5, cssIncrement() handles index overflow
		cssIncrement(tone, index, ((ev->keys.event & KEY_MOD_LONG) ? 5 : 1), type, false, false);
	}
}

static void cssDecrementFromEvent(uiEvent_t *ev, uint16_t *tone, uint8_t *index, CodeplugCSSTypes_t *type)
{
	if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
	{
		switch (*type)
		{
			case CSS_TYPE_CTCSS:
				if (*index > 0)
				{
					*index = 0;
					*tone = TRX_CTCSSTones[*index];
				}
				else
				{
					*type = CSS_TYPE_NONE;
					*index = 0;
					*tone = CODEPLUG_CSS_TONE_NONE;
				}
				break;
			case CSS_TYPE_DCS:
				if (*index > 0)
				{
					*index = 0;
					*tone = TRX_DCSCodes[*index] | CSS_TYPE_DCS;
				}
				else
				{
					*type = CSS_TYPE_CTCSS;
					*index = (TRX_NUM_CTCSS - 1);
					*tone = TRX_CTCSSTones[*index];
				}
				break;
			case (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED):
				if (*index > 0)
				{
					*index = 0;
					*tone = TRX_DCSCodes[*index] | CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED;
				}
				else
				{
					*type = CSS_TYPE_DCS;
					*index = (TRX_NUM_DCS - 1);
					*tone = TRX_DCSCodes[*index] | CSS_TYPE_DCS;
				}
				break;
			default:
				break;
		}
	}
	else
	{
		// Step -5 on long press, cssDecrement() handles index < 0
		cssDecrement(tone, index, ((ev->keys.event & KEY_MOD_LONG) ? 5 : 1), type, false, false);
	}
}

static bool saveChanges(uiEvent_t *ev)
{
	bool ret = false;
	bool roamingSortZone = (((ROAMING_EFFECTIVE() != ROAMING_OFF) &&
			(rootMenuIsVFO == false) &&
			(CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) == false)) &&
					((codeplugChannelGetFlag(&tmpChannel, CHANNEL_FLAG_USE_LOCATION) != codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_USE_LOCATION)) ||
							(tmpChannel.locationLat0 != currentChannelData->locationLat0) ||
							(tmpChannel.locationLat1 != currentChannelData->locationLat1) ||
							(tmpChannel.locationLat2 != currentChannelData->locationLat2) ||
							(tmpChannel.locationLon0 != currentChannelData->locationLon0) ||
							(tmpChannel.locationLon1 != currentChannelData->locationLon1) ||
							(tmpChannel.locationLon2 != currentChannelData->locationLon2)));

	if (uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL)
	{
#if defined(APRS_R21_NAMES)
		/* R34: назву, яку не редагували, не переписуємо -- її байти (хвіст 0xFF або 0x00, мала «я» наприкінці) лишаються, як у кодплазі. Раніше codeplugUtilConvertBufToString
		 * псував tmpChannel.name, і цей запис був обов'язковий; тепер читання буфер не змінює. */
		if (codeplugUtilNameBufEqualsString((const char *)&tmpChannel.name, channelName, 16) == false)
#endif
		{
			codeplugUtilConvertStringToBuf(channelName, (char *)&tmpChannel.name, 16);
		}
	}

	memcpy(currentChannelData, &tmpChannel, CODEPLUG_CHANNEL_DATA_STRUCT_SIZE); // Leave channel's NOT_IN_CODEPLUG_flag out of the copy

	// uiDataGlobal.currentSelectedChannelNumber is -1 when in VFO mode
	// But the VFO is stored in the nonVolatile settings, and not saved back to the codeplug
	// Also don't store this back to the codeplug unless the Function key (Blue / SK2 ) is pressed at the same time.
	if (!(ev->events & FUNCTION_EVENT) && ((uiDataGlobal.currentSelectedChannelNumber != CH_DETAILS_VFO_CHANNEL) && BUTTONCHECK_DOWN(ev, BUTTON_SK2)))
	{
		if (settingsIsOptionBitSet(BIT_CHANNELS_ARE_READ_ONLY))
		{
			char buf[NOTIFICATION_MESSAGE_LEN_MAX];

			snprintf(buf, NOTIFICATION_MESSAGE_LEN_MAX, "%s\n%s", currentLanguage->aprs_channel, currentLanguage->locked);
			uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_MESSAGE, 3000U, buf, false);

			uiDataGlobal.VoicePrompts.inhibitInitial = true;
			roamingSortZone = false;

			voicePromptsInit();
			voicePromptsAppendLanguageString(currentLanguage->aprs_channel);
			voicePromptsAppendLanguageString(currentLanguage->locked);
			ret = true;
		}
		else
		{
			codeplugChannelSaveDataForIndex(uiDataGlobal.currentSelectedChannelNumber, currentChannelData);
		}
	}

	if ((uiDataGlobal.currentSelectedChannelNumber == CH_DETAILS_VFO_CHANNEL) || (currentChannelData->libreDMR_Power == 0))
	{
		trxSetPowerFromLevel(nonVolatileSettings.txPowerLevel);
	}
	else
	{
		trxSetPowerFromLevel(currentChannelData->libreDMR_Power - 1);
	}

	if (rootMenuIsVFO)
	{
		settingsSetVFODirty();
	}
	settingsSaveIfNeeded(true);
	aprsBeaconingInvalidateFixedPosition(); // Because of possible APRS config changes.
	aprsBeaconingResetTimers(); // Maybe edited the APRS config

	// If any setting regarding the channel location has changed,
	// force zone re-sorting, under conditions.
	if (roamingSortZone)
	{
		currentChannelData->rxFreq = 0U;
	}

	return ret;
}

static void resetChannelData(void)
{
	memcpy(tmpChannel.name, CHANNEL_UNSET, 5);
}

static void applyShiftOffset(bool increase)
{
	// Currently entering frequency;
	if (uiDataGlobal.FreqEnter.index != 0)
	{
		return;
	}

	if ((increase && (shiftOffsetIndex < shiftOffsetMax)) ||
			((increase == false) && (shiftOffsetIndex > -shiftOffsetMax)))
	{
		int8_t prevIndex = shiftOffsetIndex;

		shiftOffsetIndex += (increase ? 1 : -1);

		int8_t shitOffsetValue = (shiftOffsets[abs(shiftOffsetIndex)] * ((shiftOffsetIndex < 0) ? -1 : 1));
		uint32_t txFreq = (tmpChannel.rxFreq + (shitOffsetValue * 10000));

		// Check Frequency validity
		if (trxGetBandFromFrequency(txFreq) != FREQUENCY_OUT_OF_BAND)
		{
			char buf[SCREEN_LINE_BUFFER_SIZE];

			tmpChannel.txFreq = txFreq;

			snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%s%d.%d MHz", ((shiftOffsetIndex < 0) ? "-" : ""),
					(shiftOffsets[abs(shiftOffsetIndex)] / 10),	(shiftOffsets[abs(shiftOffsetIndex)] - ((shiftOffsets[abs(shiftOffsetIndex)] / 10) * 10)));

			uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_MESSAGE, 1000, buf, false);
		}
		else
		{
			shiftOffsetIndex = prevIndex;
			uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_MESSAGE, 1000, currentLanguage->out_of_band, false);
		}
	}
}

static void exitCallback(void *data)
{
	freqEnterReset();
	resetChannelData();
}

