/*
 * «Ефір» -- другий вигляд головного екрана каналу й VFO (форк, 2026-12-22). Опис -- у uiEfir.h.
 *
 * Розкладка (y, екран 160x128):
 *   0..13    шапка -- стокова, без змін (uiUtilityRenderHeader), конверти «A/D ✉ N» переїжджають у рядок зони
 *   16..31   рядок A (FONT_3): назва каналу / «VFO A» / TG виклику (інверсно -- реверс, чужий TG/TS/CC, «Приватний виклик»)
 *   32..63   герой (FONT_4 16x32, лише латиниця і до 10 знаків; інакше FONT_3 по центру): TG/контакт (DMR), частота RX (FM), позивний (виклик)
 *   64..79   рядок інфо (FONT_3): частота (DMR) / тони (FM) / ім'я (виклик); у VFO з вибраною TX -- «TX частота» інверсно
 *   81..88   рядок стану (FONT_1): «Прийом m:ss», «Останній: позивний Nс», «SQL відкривався Nс тому», «SQL N%», решта TA
 *   90..99   графік за 60 с (138 стовпчиків по 435 мс, x=22..159); FM -- з пунктиром порога SQL
 *   101..108 S-метр (рамка, смуга 4 px), 109..110 поділки, 111..118 цифри «1 3 5 7 9» і дБм
 *   120..127 рядок зони (FONT_1) і конверти непрочитаних справа
 * Замок AES (y=14..22, x=147..156) лишається на стоковому місці; рядок A тоді вужчий (до x=144).
 */
#include "user_interface/uiEfir.h"

#if defined(EFIR_ENABLED)

#include <string.h>
#include <stdio.h>
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/languages/efir_ua.h"
#include "functions/settings.h"
#include "functions/trx.h"
#include "functions/ticks.h"
#include "functions/sound.h"
#include "functions/codeplug.h"
#include "hardware/HX8353E.h"
#include "hardware/HR-C6000.h"
#include "hardware/radioHardwareInterface.h"

#define EFIR_Y_A          16
#define EFIR_Y_HERO       32
#define EFIR_Y_HERO_SMALL 40
#define EFIR_Y_INFO       64
#define EFIR_Y_STATE      81
#define EFIR_Y_GRAPH      90
#define EFIR_GRAPH_H      10
#define EFIR_GX           22
#define EFIR_GRAPH_W      (DISPLAY_SIZE_X - EFIR_GX)     // 138
#define EFIR_STEP_MS      435U                           // 138 x 435 мс = 60 с
#define EFIR_Y_SMETER     101
#define EFIR_SMETER_H     8
#define EFIR_Y_TICKS      109
#define EFIR_Y_SCALE      111
#define EFIR_Y_ZONE       120
#define EFIR_A_RIGHT_LOCK 144                            // ліва межа замка AES -- 3 px

#define EFIR_TEXT_LEN     52

enum { K_NONE = 0, K_IDLE, K_OURS, K_OTHER };

static bool         s_active;
static bool         s_inFull;
static bool         s_qso;
static efirScreen_t s_screen;
static bool         s_vfoTxSel;

// Рядки, які стоковий код екрана віддав через uiUtilityDisplayInformation()/displayContactTextInfos()
#define EFIR_NAME_LEN     20   // назва каналу / TG: 16 знаків + запас
#define EFIR_ZONE_LEN     32   // рядок зони FONT_1: 26 знаків
#define EFIR_TAIL_LEN     40
static char s_channel[EFIR_NAME_LEN];
static bool s_channelInv;
static bool s_channelSet;
static char s_contact[EFIR_NAME_LEN + 4];
static bool s_contactInv;
static bool s_contactSet;
static bool s_overrideFrame;
static char s_zone[EFIR_ZONE_LEN];          // останній рядок зони екрана каналу (не стирається на час виклику)
static char s_zoneTmp[EFIR_ZONE_LEN];
static bool s_zoneSet;
static char s_text[EFIR_TEXT_LEN];          // текст абонента (ім'я / TA / «TA [відстань]»)
static bool s_textSet;
static char s_tail[EFIR_TAIL_LEN];          // хвіст тексту абонента для рядка стану

// Графік: кільце 138 значень за 60 с
static uint8_t  s_g[EFIR_GRAPH_W];          // біти 0..3 -- висота 0..10, біти 4..5 -- вид (K_*): 138 Б RAM на 60 с
static uint16_t s_head;                     // наступна позиція запису = найстаріший стовпчик
static uint32_t s_lastSampleMs;
static uint32_t s_freqKey;
static int      s_modeKey = -1;
static uint32_t s_rxStartMs;                // початок поточного прийому (0 -- не приймаємо)
static uint32_t s_lastOpenMs;               // коли востаннє був прийом (0 -- не було)

bool efirEnabled(void)
{
	return settingsIsOptionBitSet(BIT_EFIR_SCREEN);
}

static bool efirMenuMatches(void)
{
	int menu = menuSystemGetCurrentMenuNumber();

	return (((s_screen == EFIR_SCREEN_CHANNEL) && (menu == UI_CHANNEL_MODE)) || ((s_screen == EFIR_SCREEN_VFO) && (menu == UI_VFO_MODE)));
}

bool efirIsActive(void)
{
	return (s_active && efirMenuMatches());
}

void efirBegin(efirScreen_t screen, bool allowed, bool vfoTxSelected)
{
	s_screen = screen;
	s_vfoTxSel = vfoTxSelected;
	s_active = (allowed && efirEnabled() && !UI_USES_DOUBLE_HEIGHT());
	s_active = (s_active && efirMenuMatches());
	s_inFull = s_active;
	s_channelSet = false;
	s_contactSet = false;
	s_contactInv = false;
	s_channelInv = false;
	s_overrideFrame = false;
	s_zoneSet = false;
	s_textSet = false;
	s_channel[0] = 0;
	s_contact[0] = 0;
	s_text[0] = 0;
	s_zoneTmp[0] = 0;
}

bool efirResume(void)
{
	if (s_active && efirMenuMatches())
	{
		efirBegin(s_screen, true, s_vfoTxSel);
		return true;
	}
	return false;
}

#define copyText(dst, src) copyTextN((dst), sizeof(dst), (src))
static void copyTextN(char *dst, size_t len, const char *src)
{
	snprintf(dst, len, "%s", ((src != NULL) ? src : ""));
}

bool efirCapture(const char *str, displayInformation_t line)
{
	if ((s_inFull == false) || (efirIsActive() == false))
	{
		return false;
	}

	switch (line)
	{
		case DISPLAY_INFO_CHANNEL_INVERTED:
		case DISPLAY_INFO_CHANNEL:
			if (s_channelSet == false)   // далі CHANNEL кличе вивід тексту абонента (displayContactTextInfos) -- це не назва каналу
			{
				copyText(s_channel, str);
				s_channelInv = (line == DISPLAY_INFO_CHANNEL_INVERTED);
				s_channelSet = true;
			}
			break;

		case DISPLAY_INFO_CONTACT_INVERTED:
		case DISPLAY_INFO_CONTACT:
			copyText(s_contact, str);
			s_contactInv = (line == DISPLAY_INFO_CONTACT_INVERTED);
			s_contactSet = true;
			break;

		case DISPLAY_INFO_CONTACT_OVERRIDE_FRAME:
			s_overrideFrame = true;
			break;

		case DISPLAY_INFO_ZONE:
			copyText(s_zoneTmp, str);
			s_zoneSet = true;
			break;

		default:
			return false;   // TX_TIMER / CHANNEL_DETAILS -- «Ефір» тоді неактивний, але про всяк випадок малює стоковий код
	}

	return true;
}

bool efirCaptureText(const char *text)
{
	if ((s_inFull == false) || (efirIsActive() == false))
	{
		return false;
	}

	if (s_textSet == false)
	{
		copyText(s_text, text);
		s_textSet = true;
	}
	return true;
}

void efirEndFrame(void)
{
	s_inFull = false;
}

// ---------------------------------------------------------------- допоміжне

static bool isAsciiOnly(const char *s)
{
	while (*s)
	{
		if ((uint8_t)*s >= 0x80)
		{
			return false;
		}
		s++;
	}
	return true;
}

static void fmtFreq(char *buf, size_t len, uint32_t freq, int decimals)
{
	uint32_t mhz = freq / 100000U;
	uint32_t frac = freq % 100000U;

	if (decimals == 4)
	{
		snprintf(buf, len, "%u.%04u", (unsigned)mhz, (unsigned)(frac / 10U));
	}
	else
	{
		snprintf(buf, len, "%u.%05u", (unsigned)mhz, (unsigned)frac);
	}
}

static void fmtTone(char *buf, size_t len, uint16_t tone)
{
	CodeplugCSSTypes_t type = codeplugGetCSSType(tone);

	if (type == CSS_TYPE_CTCSS)
	{
		snprintf(buf, len, "%d.%d", (tone / 10), (tone % 10));
	}
	else if (type & CSS_TYPE_DCS)
	{
		dcsPrintf(buf, len, NULL, tone);
	}
	else
	{
		buf[0] = 0;
	}
}

static void fmtAge(char *buf, size_t len, uint32_t ms)
{
	uint32_t s = ms / 1000U;

	if (s < 60U)
	{
		snprintf(buf, len, EFIR_AGE_SEC_FMT, (unsigned)s);
	}
	else if (s < 3600U)
	{
		snprintf(buf, len, EFIR_AGE_MIN_FMT, (unsigned)(s / 60U));
	}
	else
	{
		snprintf(buf, len, EFIR_AGE_HOUR_FMT, (unsigned)(s / 3600U));
	}
}

static void rxTxFreqs(uint32_t *rx, uint32_t *tx)
{
	uint32_t r = currentChannelData->rxFreq;
	uint32_t t = currentChannelData->txFreq;

	if ((s_screen == EFIR_SCREEN_CHANNEL) && uiDataGlobal.reverseRepeaterChannel)
	{
		uint32_t x = r;
		r = t;
		t = x;
	}
	if (uiDataGlobal.talkaround)
	{
		t = r;
	}
	*rx = r;
	*tx = t;
}

// Текст у межах [x0, x1): по центру; обрізаний до ширини. inverted -- заливка кольором переднього плану.
static void printBox(int16_t x0, int16_t x1, int16_t y, const char *str, ucFont_t font, int16_t charW, int16_t h, bool inverted)
{
	char buf[EFIR_TEXT_LEN];
	int maxChars = (x1 - x0) / charW;
	int len;

	snprintf(buf, sizeof(buf), "%s", str);
	len = (int)strlen(buf);
	if (len > maxChars)
	{
		len = maxChars;
		buf[len] = 0;
	}

	if (inverted)
	{
		displayFillRect(x0, y, (x1 - x0), h, false);
	}
	displayPrintCore((int16_t)(x0 + (((x1 - x0) - (len * charW)) / 2)), y, buf, font, TEXT_ALIGN_LEFT, inverted);
}

// Великий рядок: FONT_4, якщо латиниця і до 10 знаків, інакше FONT_3 посередині тієї самої смуги
static void printHero(const char *str, bool frame)
{
	int len = (int)strlen(str);

	if ((len > 0) && (len <= 10) && isAsciiOnly(str))
	{
		printBox(0, DISPLAY_SIZE_X, EFIR_Y_HERO, str, FONT_SIZE_4, 16, FONT_SIZE_4_HEIGHT, false);
	}
	else
	{
		printBox(0, DISPLAY_SIZE_X, EFIR_Y_HERO_SMALL, str, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
	}

	if (frame)
	{
		displayDrawRect(0, EFIR_Y_HERO, DISPLAY_SIZE_X, FONT_SIZE_4_HEIGHT, true);
	}
}

// Позивний -- перше слово; решта -- у rest
static void splitCallsign(const char *src, char *call, char *rest)
{
	const char *sp;

	while (*src == ' ')
	{
		src++;
	}
	sp = strchr(src, ' ');

	if (sp == NULL)
	{
		copyTextN(call, EFIR_TEXT_LEN, src);
		rest[0] = 0;
	}
	else
	{
		int n = (int)(sp - src);

		if (n >= EFIR_TEXT_LEN)
		{
			n = EFIR_TEXT_LEN - 1;
		}
		memcpy(call, src, n);
		call[n] = 0;
		while (*sp == ' ')
		{
			sp++;
		}
		copyTextN(rest, EFIR_TEXT_LEN, sp);
	}
}

static const char *lastHeardCallsign(char *buf)
{
	LinkItem_t *item = LinkHead;
	bool useTA = false;

	switch (nonVolatileSettings.contactDisplayPriority)
	{
		case CONTACT_DISPLAY_PRIO_CC_DB_TA:
		case CONTACT_DISPLAY_PRIO_DB_CC_TA:
			useTA = ((strncmp(item->contact, "ID:", 3) == 0) && (item->talkerAlias[0] != 0x00));
			break;
		default:
			useTA = (item->talkerAlias[0] != 0x00);
			break;
	}

	getCallsignOnly(buf, (useTA ? item->talkerAlias : item->contact));
	return buf;
}

// ---------------------------------------------------------------- графік

static void sampleNow(uint32_t now)
{
	bool digital = (trxGetMode() == RADIO_MODE_DIGITAL);
	bool audio = ((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) != 0);
	uint8_t kind;
	int v;

	if (digital)
	{
		int dbm = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);

		v = ((dbm + 130) * EFIR_GRAPH_H) / 70;
		kind = (audio ? K_OURS : (currentRadioDevice->digitalSignalReceived ? K_OTHER : K_IDLE));
	}
	else
	{
		int q = 70 - (int)currentRadioDevice->trxRxNoise;

		v = (q * EFIR_GRAPH_H) / 70;
		kind = (audio ? K_OURS : (currentRadioDevice->analogSignalReceived ? K_OTHER : K_IDLE));
	}

	v = CLAMP(v, 0, EFIR_GRAPH_H);
	if ((kind != K_IDLE) && (v < 1))
	{
		v = 1;
	}

	s_g[s_head] = (uint8_t)(v | (kind << 4));
	s_head = (uint16_t)((s_head + 1U) % EFIR_GRAPH_W);

	if (kind == K_OURS)
	{
		if (s_rxStartMs == 0U)
		{
			s_rxStartMs = now;
		}
		s_lastOpenMs = now;
	}
	else
	{
		s_rxStartMs = 0U;
	}
}

static void sampleUpdate(void)
{
	uint32_t now = ticksGetMillis();
	uint32_t rx, tx;

	rxTxFreqs(&rx, &tx);

	// Нова частота чи режим -- історія вже не про цей канал
	if ((rx != s_freqKey) || (trxGetMode() != s_modeKey))
	{
		memset(s_g, 0, sizeof(s_g));
		s_head = 0U;
		s_freqKey = rx;
		s_modeKey = trxGetMode();
		s_lastSampleMs = now - EFIR_STEP_MS;
		s_rxStartMs = 0U;
		s_lastOpenMs = 0U;
	}

	uint32_t steps = (now - s_lastSampleMs) / EFIR_STEP_MS;

	if (steps == 0U)
	{
		return;
	}

	if (steps > EFIR_GRAPH_W)
	{
		steps = EFIR_GRAPH_W;
		s_lastSampleMs = now - EFIR_STEP_MS;
	}

	// Пропущені кроки (меню, передача) -- порожні стовпчики
	for (uint32_t i = 1U; i < steps; i++)
	{
		s_g[s_head] = 0U;   // K_NONE
		s_head = (uint16_t)((s_head + 1U) % EFIR_GRAPH_W);
	}

	sampleNow(now);
	s_lastSampleMs += (steps * EFIR_STEP_MS);
	if ((now - s_lastSampleMs) >= EFIR_STEP_MS)
	{
		s_lastSampleMs = now;
	}
}

static int squelchLine(void)
{
	int sql = ((currentChannelData->sql != 0) ? currentChannelData->sql :
			nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]]);
	int thr = 70 - ((sql - 1) * 3);   // trx.c: TRX_SQUELCH_MAX - (sql - 1) * TRX_SQUELCH_INC

	return CLAMP((((70 - thr) * EFIR_GRAPH_H) / 70), 0, EFIR_GRAPH_H);
}

static void drawGraph(void)
{
	bool digital = (trxGetMode() == RADIO_MODE_DIGITAL);
	int16_t base = (EFIR_Y_GRAPH + EFIR_GRAPH_H - 1);

	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, EFIR_Y_GRAPH, DISPLAY_SIZE_X, EFIR_GRAPH_H, true);

	for (int i = 0; i < EFIR_GRAPH_W; i++)
	{
		int idx = (s_head + i) % EFIR_GRAPH_W;
		int v = (s_g[idx] & 0x0F);
		int16_t x = (int16_t)(EFIR_GX + i);

		switch (s_g[idx] >> 4)
		{
			case K_IDLE:
				displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
				displaySetPixel(x, (int16_t)(base - ((v > 0) ? (v - 1) : 0)), true);
				break;
			case K_OURS:
				displayThemeApply((digital ? THEME_ITEM_FG_CHANNEL_CONTACT : THEME_ITEM_FG_RSSI_BAR), THEME_ITEM_BG);
				displayDrawFastVLine(x, (int16_t)(base - v + 1), (int16_t)v, true);
				break;
			case K_OTHER:
				displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
				displayDrawFastVLine(x, (int16_t)(base - v + 1), (int16_t)v, true);
				break;
			default:
				break;
		}
	}

	if (digital)
	{
		displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
		displayPrintAt(0, (EFIR_Y_GRAPH + 1), EFIR_60S, FONT_SIZE_1);
	}
	else
	{
		int16_t ys = (int16_t)(base - squelchLine());

		displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG);
		for (int16_t x = EFIR_GX; x < DISPLAY_SIZE_X; x += 4)
		{
			displayDrawFastHLine(x, ys, 2, true);
		}
		displayPrintAt(0, (EFIR_Y_GRAPH + 1), "SQL", FONT_SIZE_1);
	}
	displayThemeResetToDefault();
}

static void drawSmeter(void)
{
	char buf[8];
	int dbm = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);
	int16_t barX = (EFIR_GX + 1);
	int16_t barW = (EFIR_GRAPH_W - 2);
	int pos = CLAMP(uiUtilitySmeterPos(dbm, barW), 0, barW);
	int s9 = uiUtilitySmeterPos(SMETER_S9, barW);

	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, EFIR_Y_SMETER, DISPLAY_SIZE_X, (EFIR_Y_SCALE + FONT_SIZE_1_HEIGHT - EFIR_Y_SMETER), true);

	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayPrintAt(0, EFIR_Y_SMETER, "S", FONT_SIZE_1);
	displayDrawRect(EFIR_GX, EFIR_Y_SMETER, EFIR_GRAPH_W, EFIR_SMETER_H, true);

	if (pos > 0)
	{
		displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG);
		displayFillRect(barX, (EFIR_Y_SMETER + 2), MIN(pos, s9), 4, false);
	}
	if (pos > s9)
	{
		displayThemeApply(THEME_ITEM_FG_RSSI_BAR_S9P, THEME_ITEM_BG);
		displayFillRect((int16_t)(barX + s9), (EFIR_Y_SMETER + 2), (int16_t)(pos - s9), 4, false);
	}

	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	for (int s = 1; s <= 9; s++)
	{
		int16_t tx = (int16_t)(barX + uiUtilitySmeterPos((SMETER_S0 + (s * 4)), barW));

		displayDrawFastVLine(tx, EFIR_Y_TICKS, ((s & 1) ? 2 : 1), true);
		if (s & 1)
		{
			char d[2] = { (char)('0' + s), 0 };

			displayPrintAt((uint16_t)(tx - 2), EFIR_Y_SCALE, d, FONT_SIZE_1);
		}
	}

	snprintf(buf, sizeof(buf), "%d", dbm);
	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayPrintAt((uint16_t)(DISPLAY_SIZE_X - ((int)strlen(buf) * 6)), EFIR_Y_SCALE, buf, FONT_SIZE_1);
	displayThemeResetToDefault();
}

static void drawState(void)
{
	char line[EFIR_TEXT_LEN];
	char a[24];
	uint32_t now = ticksGetMillis();

	line[0] = 0;

	if (s_rxStartMs != 0U)
	{
		uint32_t s = (now - s_rxStartMs) / 1000U;

		if (s_qso && s_tail[0])
		{
			copyText(line, s_tail);
		}
		else
		{
			snprintf(line, sizeof(line), EFIR_RX_FMT, (unsigned)(s / 60U), (unsigned)(s % 60U));
		}
	}
	else if (s_qso)
	{
		copyText(line, s_tail);
	}
	else if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
		if ((uiDataGlobal.lastHeardCount > 0) && (LinkHead != NULL))
		{
			char call[24];

			fmtAge(a, sizeof(a), (now - LinkHead->time));
			snprintf(line, sizeof(line), EFIR_LAST_FMT, lastHeardCallsign(call), a);
		}
	}
	else
	{
		if (s_lastOpenMs != 0U)
		{
			fmtAge(a, sizeof(a), (now - s_lastOpenMs));
			snprintf(line, sizeof(line), EFIR_SQL_AGO_FMT, a);
		}
		else
		{
			int sql = ((currentChannelData->sql != 0) ? currentChannelData->sql :
					nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]]);

			snprintf(line, sizeof(line), EFIR_SQL_LEVEL_FMT, (5 * (sql - 1)));
		}
	}

	displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
	displayFillRect(0, EFIR_Y_STATE, DISPLAY_SIZE_X, FONT_SIZE_1_HEIGHT, true);
	printBox(0, DISPLAY_SIZE_X, EFIR_Y_STATE, line, FONT_SIZE_1, 6, FONT_SIZE_1_HEIGHT, false);
	displayThemeResetToDefault();
}

void efirDrawLower(void)
{
	if (efirIsActive() == false)
	{
		return;
	}

	// Тонка смуга RSSI у шапці не малюється (як і з блоком S-метра) -- гасимо її місце
	displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG_HEADER_TEXT);
	displayFillRect(0, DISPLAY_Y_POS_BAR, DISPLAY_SIZE_X, 4, true);
	displayThemeResetToDefault();

	sampleUpdate();
	drawState();
	drawGraph();
	drawSmeter();

	// Періодичне оновлення (кожні 200 мс): на LCD лише рядки 10..14 (стан, графік, S-метр). Під час повного
	// малювання екрана (s_inFull) рендер робить сам екран.
	if ((s_inFull == false) && (uiNotificationIsVisible() == false))
	{
		displayRenderRows((EFIR_Y_STATE / 8), ((EFIR_Y_ZONE - 1) / 8) + 1);
	}
}

// ---------------------------------------------------------------- тіло

void efirFinish(bool qso)
{
	char info[EFIR_TEXT_LEN];
	char hero[EFIR_TEXT_LEN];
	bool digital = (trxGetMode() == RADIO_MODE_DIGITAL);
	uint32_t rx, tx;
	int16_t aRight;

	if ((s_inFull == false) || (efirIsActive() == false))
	{
		s_inFull = false;
		return;
	}

	s_qso = qso;
	rxTxFreqs(&rx, &tx);

	if (qso == false)
	{
		if (s_zoneSet)
		{
			copyText(s_zone, s_zoneTmp);
		}
		else if (s_screen == EFIR_SCREEN_VFO)
		{
			s_zone[0] = 0;
		}
		s_tail[0] = 0;
	}

	// Тіло -- з чистого аркуша (усе, що стоковий код встиг намалювати нижче шапки)
	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, EFIR_Y_A, DISPLAY_SIZE_X, (DISPLAY_SIZE_Y - EFIR_Y_A), true);

	aRight = DISPLAY_SIZE_X;
#if defined(ENABLE_AES)
	if (uiAesLockShown())
	{
		aRight = EFIR_A_RIGHT_LOCK;
	}
#endif

	info[0] = 0;
	hero[0] = 0;

	if (qso)
	{
		bool pc = ((LinkHead->talkGroupOrPcId >> 24) == PC_CALL_FLAG);
		char rest[EFIR_TEXT_LEN];

		// Рядок A: група (інверсно, якщо TG/TS/CC не наші) або «Приватний виклик»
		displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
		printBox(0, aRight, EFIR_Y_A, (pc ? currentLanguage->private_call : s_contact), FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, (pc || s_contactInv));

		splitCallsign(((pc || (s_text[0] == 0)) ? LinkHead->contact : s_text), hero, rest);

		displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
		printHero(hero, false);

		// Ім'я -- до 20 знаків у рядку інфо, решта -- у рядку стану
		size_t rl = strlen(rest);

		if (rl > 20U)
		{
			const char *cut = rest + 20;
			int back = 0;

			// розрив по пробілу, якщо він недалеко
			while ((back < 8) && (cut[-back] != ' '))
			{
				back++;
			}
			if (back < 8)
			{
				cut -= back;
			}
			memcpy(info, rest, (size_t)(cut - rest));
			info[cut - rest] = 0;
			while (*cut == ' ')
			{
				cut++;
			}
			copyText(s_tail, cut);
		}
		else
		{
			copyText(info, rest);
			s_tail[0] = 0;
		}

		if (pc && s_zoneSet && s_zoneTmp[0])
		{
			snprintf(s_tail, sizeof(s_tail), "=> %.44s", s_zoneTmp);
		}

		displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
		printBox(0, DISPLAY_SIZE_X, EFIR_Y_INFO, info, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
	}
	else
	{
		// Рядок A: назва каналу (інверсно на реверсі) / «VFO A»
		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		if (s_screen == EFIR_SCREEN_VFO)
		{
			char vfo[8];

			snprintf(vfo, sizeof(vfo), "VFO %c", (char)('A' + nonVolatileSettings.currentVFONumber));
			printBox(0, aRight, EFIR_Y_A, vfo, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
		}
		else
		{
			printBox(0, aRight, EFIR_Y_A, s_channel, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, s_channelInv);
		}

		if (digital)
		{
			// Герой: TG/контакт (рамка -- тимчасовий TG); інфо: частота RX (+TX, якщо рознос)
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
			printHero(s_contact, s_overrideFrame);

			fmtFreq(info, sizeof(info), rx, 5);
			if (tx != rx)
			{
				char t[16];
				size_t l;

				fmtFreq(info, sizeof(info), rx, 4);
				fmtFreq(t, sizeof(t), tx, 4);
				l = strlen(info);
				snprintf(info + l, sizeof(info) - l, " TX%s", t);
			}
			displayThemeApply(THEME_ITEM_FG_RX_FREQ, THEME_ITEM_BG);
		}
		else
		{
			char t1[12];
			char t2[12];

			// Герой: частота RX; інфо: тони (точні значення; позначки CT/DT -- у шапці), рознос -- TX
			fmtFreq(hero, sizeof(hero), rx, 5);
			displayThemeApply(THEME_ITEM_FG_RX_FREQ, THEME_ITEM_BG);
			printHero(hero, false);

			fmtTone(t1, sizeof(t1), currentChannelData->txTone);
			fmtTone(t2, sizeof(t2), currentChannelData->rxTone);

			if (s_contactSet && s_contact[0])
			{
				copyText(info, s_contact);   // скан тонів -- рядок стокового екрана
			}
			else if (t1[0] || t2[0])
			{
				if (strcmp(t1, t2) == 0)
				{
					snprintf(info, sizeof(info), "T%s", t1);
				}
				else
				{
					snprintf(info, sizeof(info), "%s%s%s%s", (t1[0] ? "T" : ""), t1, (t2[0] ? (t1[0] ? " R" : "R") : ""), t2);
				}
			}
			else if (tx == rx)
			{
				copyText(info, EFIR_NO_TONES);
			}

			if (tx != rx)
			{
				char t[16];
				size_t l = strlen(info);

				fmtFreq(t, sizeof(t), tx, 4);
				if ((l + 3U + strlen(t)) <= 20U)
				{
					snprintf(info + l, sizeof(info) - l, "%sTX%s", (l ? " " : ""), t);
				}
			}
			displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
		}

		if ((s_screen == EFIR_SCREEN_VFO) && s_vfoTxSel)
		{
			char t[16];

			// VFO: цифри зараз вводять частоту TX -- показуємо саме її, інверсно
			fmtFreq(t, sizeof(t), tx, 5);
			snprintf(info, sizeof(info), "TX %s", t);
			displayThemeApply(THEME_ITEM_FG_TX_FREQ, THEME_ITEM_BG);
			printBox(0, DISPLAY_SIZE_X, EFIR_Y_INFO, info, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, true);
		}
		else
		{
			printBox(0, DISPLAY_SIZE_X, EFIR_Y_INFO, info, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
		}
	}

	// Рядок зони + конверти непрочитаних справа
	{
		int16_t right = uiUtilityDrawMsgEnvelopes(DISPLAY_SIZE_X - 1, (EFIR_Y_ZONE - 1));

		displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
		printBox(0, (int16_t)(right - 2), EFIR_Y_ZONE, s_zone, FONT_SIZE_1, 6, FONT_SIZE_1_HEIGHT, false);
	}

	s_inFull = true;
	efirDrawLower();   // стан, графік, S-метр (без окремого рендеру)
	s_inFull = false;

#if defined(ENABLE_AES)
	uiDrawAesEnabledIcon();
#endif
	displayThemeResetToDefault();
}

#endif // EFIR_ENABLED
