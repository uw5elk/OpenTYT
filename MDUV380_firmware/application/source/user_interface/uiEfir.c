/*
 * «Ефір» -- головний екран каналу й VFO (форк, 2026-12-22..23). Опис -- у uiEfir.h. y, екран 160x128:
 *   0..19    шапка: кольорові фішки 8x16 (режим, TS, CC / тони, APRS) і годинник (uiUtilities.c, efirRenderHeader)
 *   20..35   рядок A (8x16): фішка номера каналу і назва каналу (інверсно на реверсі); VFO -- «[A]» і контакт;
 *            під час виклику -- TG (інверсно, якщо TG/TS/CC не наші) або «Приватний виклик»
 *   36..67   герой (16x32, лише латиниця і до 10 знаків; інакше 8x16 на y=44): TG/контакт (DMR), частота RX (FM, VFO), позивний (виклик)
 *   68..83   рядок інфо (8x16): «TG9 438.10000» (DMR) / тони (FM) / ім'я (виклик)
 *   84..99   рядок стану (8x16): годинник + «UW5EHB 24с» (востаннє), динамік + «0:06» (чути), «TX частота», хвіст TA (виклик),
 *            «SQL 45%»; праворуч -- фішки конвертів непрочитаних, списку роумінгу і замка AES
 *   102..110 S-метр: рамка 130 px, праворуч дБм / MIC / % гучності; FM -- червона мітка порогу SQL; 111 -- рисочки шкали
 *   112..127 рядок зони (8x16): назва зони, GPS, потужність, фішка заряду
 * SK1 (тримати) -- деталі каналу в цьому ж стилі: частоти RX і TX, TG або тони і SQL, заряд у вольтах.
 *
 * Мітка SQL: шумодав рації відкривається за ШУМОМ (trx.c, trxRxNoise < поріг), а не за рівнем у дБм, тож точного місця на шкалі дБм
 * немає. Мітка ставиться на найслабший сигнал, на якому шумодав на цій частоті відкривався, і з'являється після першого відкриття.
 *
 * Передача (той самий екран): кільце TOT із секундами праворуч від героя, «TX частота» (DMR) / «TX m:ss» (FM, скільки вже) червоним,
 * смуга MIC на місці S-метра. Рядок тонів FM: «T..» і «R..» окремо; без тонів -- порожній.
 *
 * Той самий стиль на інших екранах (2026-12-23): VFO -- ввід частоти, межі скану, скан (рядки A..інфо свої, efirSetVfoExtra);
 * «Подвійний прийом» = Dual Watch -- дві картки (efirDwCard); шапки «Подвійного прийому» і спектра -- у uiUtilities.c.
 */
#if defined(YSF_LEVEL)
#include "functions/audio_level.h"
#endif
#include "user_interface/uiEfir.h"
#include "user_interface/efirFont.h"

#if defined(EFIR_ENABLED)
bool uiTxScreenShowingLastHeard(void);   // uiTxScreen.c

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
#include "applicationMain.h"   // headerRowIsDirty
#include "interfaces/batteryAndPowerManagement.h"   // заряд у рядку зони
#include "interfaces/gps.h"
#include "functions/aprs.h"   // маяк APRS -- червона фішка в шапці
#if defined(YSF_ENABLED)
#include "functions/ysf.h"
#include "functions/ysf_modem.h"
#include "user_interface/languages/ysf_ua.h"
#endif
#if defined(ENABLE_LC_DISTANCE)
#include "functions/lc_distance.h"   // YSF: відстань до абонента
#endif

#if defined(YSF_ENABLED)   /* збірка YSF -- з ENABLE_RODATA_AFTER_CODEC: рідше потрібне -- після кодека */
#define EFIR_YSF_FAR __attribute__((section(".sfr_test_text")))
#else
#define EFIR_YSF_FAR
#endif

#define EFIR_Y_A          20
#define EFIR_Y_HERO       36
#define EFIR_Y_HERO_SMALL 44
#define EFIR_Y_INFO       68
#define EFIR_Y_STATE      84
#define EFIR_Y_SMETER     102
#define EFIR_SMETER_H     9
#define EFIR_SMETER_FW    130   // рамка S-метра; праворуч -- dBm / MIC / % гучності
#define EFIR_SMETER_BAR_W (EFIR_SMETER_FW - 2)            // 128: смуга всередині рамки
#define EFIR_Y_SCALE      (EFIR_Y_SMETER + 2)   // лише межа очистки: під рамкою -- рисочки (y+9)
#define EFIR_Y_ZONE       112
#define EFIR_Y_LIM_LO     36    // межі скану: «Від» -- цифри 16x32 (y=36..67)
#define EFIR_Y_LIM_HI     70    // «До» (y=70..101)
#define EFIR_LIM_X        28    // цифри меж -- після підпису (3 знаки 8x16 + проміжок)
#define EFIR_ICON_W       9
#define EFIR_ICON_TEXT_X  12

#define EFIR_TEXT_LEN     52
#define EFIR_NAME_LEN     20   // назва каналу: 16 знаків + запас
#define EFIR_ZONE_LEN     32   // рядок зони стокового коду (назва, «Ch:N», список роумінгу)
#define EFIR_TAIL_LEN     40
// Кільце TOT на передачі: велике, щоб число не тулилось до кола (його вибір, 2026-12-23)
/* Кільце TOT на передачі: під рядком A, праворуч від героя (його прохання 2026-12-25: нічого не обрізається; 16 знаків
 * 8x16 поруч із ним влазять). */
#define EFIR_RING_R       15
#define EFIR_RING_CX      (DISPLAY_SIZE_X - 1 - EFIR_RING_R)
#define EFIR_RING_CY      (heroBandY() + EFIR_RING_R - 1)
#define EFIR_RING_T       3
#define EFIR_HERO_TX_W    (EFIR_RING_CX - EFIR_RING_R - 1)                    // герой на передачі -- до кільця

static bool         s_active;
static bool         s_inFull;
static bool         s_qso;
static efirScreen_t s_screen;
static bool         s_vfoTxSel;
static int          s_txSecs = -1;          // передача: секунди з екрана TX (до TOT або від початку); -1 -- прийом
static int16_t      s_micW;                 // рівень мікрофона, 0..EFIR_SMETER_BAR_W

// Рядки, які стоковий код екрана віддав через uiUtilityDisplayInformation()/displayContactTextInfos()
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

// Стан прийому для рядка стану і мітки SQL
static uint32_t s_freqKey;
static int      s_modeKey = -1;
static int      s_sqlKey = -1;
static uint32_t s_rxStartMs;                // початок поточного прийому (0 -- не приймаємо)
static uint32_t s_lastOpenMs;               // коли востаннє було чути (0 -- не було)
static uint32_t s_dmrEndMs;                 // DMR: коли востаннє йшов виклик (для «Ост. абонент» N с після виклику)
static bool     s_carrierPrev;
static int16_t  s_sqlDbm;                   // рівень у мить відкриття шумодава (усереднений)
static bool     s_sqlDbmValid;

// Значки 9x9, XBM (LSB-first, 2 байти на рядок)
static const uint8_t iconClock[] = {   // «востаннє»
	0x7C, 0x00, 0x82, 0x00, 0x11, 0x01, 0x11, 0x01, 0x71, 0x01, 0x01, 0x01, 0x01, 0x01, 0x82, 0x00, 0x7C, 0x00
};
static const uint8_t iconSpeaker[] = { // «чути»
	0x10, 0x00, 0x98, 0x00, 0x1F, 0x01, 0x5F, 0x01, 0x5F, 0x01, 0x5F, 0x01, 0x1F, 0x01, 0x98, 0x00, 0x10, 0x00
};

static bool volumeVisible(void);
static bool flashActive(bool *shown, uint32_t until);
static void drawZoneLine(void);
static uint32_t zoneSignature(void);
static uint32_t s_zoneSig;
static bool s_sqlShown = false;   // «Ефір»: SQL і потужність 1,5 с після зміни -- замість спливаючих вікон
static uint32_t s_sqlUntil = 0;
static bool s_pwrShown = false;
static uint32_t s_pwrUntil = 0;

static bool efirMenuMatches(void)
{
	int menu = menuSystemGetCurrentMenuNumber();

	if ((s_txSecs >= 0) && (menu == UI_TX_SCREEN))
	{
		if (uiTxScreenShowingLastHeard())
		{
			return false;
		}
		// Передача: екран TX перемальовує себе через екран каналу/VFO (uiTxScreen.c::updateScreen, за кореневим меню)
		menu = menuSystemGetRootMenuNumber();
	}

	return (((s_screen == EFIR_SCREEN_CHANNEL) && (menu == UI_CHANNEL_MODE)) || ((s_screen == EFIR_SCREEN_VFO) && (menu == UI_VFO_MODE)));
}

static efirVfoExtra_t s_vfo = { .kind = EFIR_VFO_PLAIN };   // VFO: ввід частоти, межі скану, скан (efirSetVfoExtra після efirBegin)
static bool vfoEntryKind(void);
static void drawVfoExtra(uint32_t rx, uint32_t tx);

static bool s_details = false;   // SK1: сторінка деталей каналу (частоти RX/TX, TG або тони і SQL, заряд у вольтах)

bool efirIsActive(void)
{
	return (s_active && efirMenuMatches());
}

void efirBegin(efirScreen_t screen, bool allowed, bool vfoTxSelected, int txSecs)
{
	if ((txSecs >= 0) && (s_txSecs < 0))
	{
		s_micW = 0;
	}
	s_screen = screen;
	s_vfo.kind = EFIR_VFO_PLAIN;   // інший вигляд VFO задає efirSetVfoExtra() після efirBegin
	s_details = (uiDataGlobal.displayChannelSettings && (txSecs < 0));   // SK1 утримано: деталі каналу
	s_vfoTxSel = vfoTxSelected;
	s_txSecs = txSecs;
	s_active = (allowed && !UI_USES_DOUBLE_HEIGHT());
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
		efirVfoKind_t kind = s_vfo.kind;

		efirBegin(s_screen, true, s_vfoTxSel, -1);
		s_vfo.kind = kind;   // той самий вигляд VFO (скан, ввід), що в останньому кадрі
		return true;
	}
	return false;
}

void efirEndFrame(void)
{
	s_inFull = false;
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

		case DISPLAY_INFO_CHANNEL_DETAILS:
			if (s_details == false)
			{
				return false;
			}
			break;   // SK1: деталі малює efirFinish() / drawState()

		default:
			return false;   // TX_TIMER -- «Ефір» тоді неактивний, але про всяк випадок малює стоковий код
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

// ---------------------------------------------------------------- допоміжне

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

static int squelchSetting(void)
{
	return ((currentChannelData->sql != 0) ? currentChannelData->sql :
			nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]]);
}

// Текст від x0 (притиснутий уліво), обрізаний до x1. inverted -- заливка смуги [x0, x1) кольором переднього плану.
static void printLeft(int16_t x0, int16_t x1, int16_t y, const char *str, ucFont_t font, int16_t charW, int16_t h, bool inverted)
{
	char buf[EFIR_TEXT_LEN];
	int maxChars = (x1 - x0) / charW;

	snprintf(buf, sizeof(buf), "%s", str);
	if ((int)strlen(buf) > maxChars)
	{
		buf[maxChars] = 0;
	}

	if (inverted)
	{
		displayFillRect(x0, y, (x1 - x0), h, false);
	}
	displayPrintCore(x0, y, buf, font, TEXT_ALIGN_LEFT, inverted);
}

// ---------------------------------------------------------------- шрифти середнього розміру (efirFont.c)

/* Розкладка середини екрана (його прохання 2026-12-25: назва каналу й TG/DG-ID гармонійніші за розміром).
 * 1 (A): назва 12x24, герой 12x24; 2 (B): назва 10x20, герой 14x28. Між рядком A (y=20) і рядком інфо (y=68) -- 48 px. */
uint8_t efirLayout = 2;   // B -- за його вибором 2026-12-25
/* Номер каналу (його питання 2026-12-25 «Може прибрати номер каналу?»): 0 -- ніде, 1 -- фішкою в рядку A, 2 -- фішкою в
 * рядку зони, після назви зони. */
uint8_t efirChNum = 0;   // його вибір 2026-12-25: «Без номера»

static efirFontId_t nameFont(void)
{
	return ((efirLayout == 1) ? EFIR_FONT_24 : EFIR_FONT_20);
}

static efirFontId_t heroFont(void)
{
	return ((efirLayout == 1) ? EFIR_FONT_24 : EFIR_FONT_28);
}

static int16_t nameH(void)
{
	return efirFonts[nameFont()].h;
}

static int16_t heroBandY(void)
{
	return (int16_t)(EFIR_Y_A + nameH());
}

static int16_t heroBandH(void)
{
	return (int16_t)(EFIR_Y_INFO - heroBandY());
}

bool efirFontCanDraw(const char *s)
{
	const uint8_t *idx = efirFontGlyphIndex();

	while (*s)
	{
		if (idx[(uint8_t)*s++] == 0xFF)
		{
			return false;
		}
	}
	return true;
}

// Гліфи без заливки смуги; pixInv -- кольором фону (текст на залитій фішці чи смузі)
static int16_t efirFontDraw(int16_t x, int16_t x1, int16_t y, const char *s, efirFontId_t f, bool pixInv)
{
	const efirFont_t *ft = &efirFonts[f];
	const uint8_t *idx = efirFontGlyphIndex();

	while (*s && ((x + ft->w) <= x1))
	{
		uint8_t g = idx[(uint8_t)*s++];

		if (g != 0xFF)
		{
			const uint16_t *r = &ft->rows[(uint32_t)g * ft->h];

			for (int16_t yy = 0; yy < ft->h; yy++)
			{
				uint16_t v = r[yy];
				int16_t xx = 0;

				while (v)
				{
					if (v & 0x8000)
					{
						int16_t run = 0;

						while (v & 0x8000)
						{
							run++;
							v = (uint16_t)(v << 1);
						}
						displayFillRect((int16_t)(x + xx), (int16_t)(y + yy), run, 1, pixInv);   // false -- колір тексту, true -- колір фону
						xx = (int16_t)(xx + run);
					}
					else
					{
						v = (uint16_t)(v << 1);
						xx++;
					}
				}
			}
		}
		x = (int16_t)(x + ft->w);
	}
	return x;
}

int16_t efirFontPrint(int16_t x, int16_t x1, int16_t y, const char *s, efirFontId_t f, bool inverted)
{
	if (inverted)
	{
		displayFillRect(x, y, (x1 - x), efirFonts[f].h, false);
	}
	return efirFontDraw(x, x1, y, s, f, inverted);
}

// Рядок у смузі [y, y+h): найбільший шрифт від `f` донизу, яким рядок влазить цілим у [x0, x1); інакше -- 8x16 посередині
// смуги (обрізаний, якщо й так не влазить). Кирилиця, якої нема в шрифті, -- теж 8x16.
static void printFit(int16_t x0, int16_t x1, int16_t y, int16_t h, const char *str, efirFontId_t f, bool inverted)
{
	int len = (int)strlen(str);
	bool ok = efirFontCanDraw(str);

	for (int k = (int)f; ok && (k >= 0); k--)
	{
		const efirFont_t *ft = &efirFonts[k];

		if (((len * ft->w) <= (x1 - x0)) && (ft->h <= h))
		{
			if (inverted)
			{
				displayFillRect(x0, y, (x1 - x0), h, false);
			}
			efirFontDraw(x0, x1, (int16_t)(y + ((h - ft->h) / 2)), str, (efirFontId_t)k, inverted);
			return;
		}
	}
	if (inverted)
	{
		displayFillRect(x0, y, (x1 - x0), h, false);   // уся смуга; printLeft заливає лише свої 16 px
	}
	printLeft(x0, x1, (int16_t)(y + ((h - FONT_SIZE_3_HEIGHT) / 2)), str, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, inverted);
}

// Рядок A (назва каналу, група, позивний VFO): шрифт назви, від x0 до x1
static void printNameRow(int16_t x0, int16_t x1, const char *str, bool inverted)
{
	printFit(x0, x1, EFIR_Y_A, nameH(), str, nameFont(), inverted);
}

// Фішка висотою рядка A (номер каналу, літера VFO) з лівим краєм x; повертає x правого краю + 2. Цифри -- шрифтом назви;
// номер із 3 цифр -- 8x16, з 4 (усі канали, до 1024) -- 6x8: поруч лишається місце на назву 16 знаків 8x16.
static int16_t nameChip(int16_t x, const char *t, bool filled)
{
	efirFontId_t f = nameFont();
	int16_t h = nameH();
	size_t n = strlen(t);
	int16_t cw = ((n <= 2U) ? efirFonts[f].w : ((n == 3U) ? 8 : 6));
	int16_t w = (int16_t)((n * cw) + 4);

	if (filled)
	{
		displayFillRoundRect(x, EFIR_Y_A, w, h, 3, true);
	}
	else
	{
		displayDrawRoundRect(x, EFIR_Y_A, w, h, 3, true);
	}
	if (n <= 2U)
	{
		efirFontDraw((int16_t)(x + 2), (int16_t)(x + w), EFIR_Y_A, t, f, filled);
	}
	else
	{
		displayPrintCore((int16_t)(x + 2), (int16_t)(EFIR_Y_A + ((h - ((n == 3U) ? FONT_SIZE_3_HEIGHT : FONT_SIZE_1_HEIGHT)) / 2)), t,
				((n == 3U) ? FONT_SIZE_3 : FONT_SIZE_1), TEXT_ALIGN_LEFT, filled);
	}
	return (int16_t)(x + w + 2);   // з однією цифрою назва 16 знаків 9x18 ще влазить (16 + 144 = 160)
}

// Герой: шрифт героя (менший, якщо не влазить); на передачі праворуч -- кільце TOT
static void printHero(const char *str, bool frame)
{
	int16_t w = ((s_txSecs >= 0) ? EFIR_HERO_TX_W : DISPLAY_SIZE_X);

	printFit(0, w, heroBandY(), heroBandH(), str, heroFont(), false);

	if (frame)
	{
		displayDrawRect(0, heroBandY(), w, heroBandH(), true);
	}
}

// Позивний -- перше слово; решта -- у rest (обидва буфери EFIR_TEXT_LEN)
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

// ---------------------------------------------------------------- стан прийому

static void trackReception(void)
{
	uint32_t now = ticksGetMillis();
	uint32_t rx, tx;
	bool digital = (trxGetMode() == RADIO_MODE_DIGITAL);
	bool audio = ((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) != 0);
	bool carrier = (digital ? false : currentRadioDevice->analogSignalReceived);

	rxTxFreqs(&rx, &tx);

	// Нова частота, режим чи рівень SQL -- попереднє «востаннє» і мітка SQL вже не про цей канал
	if ((rx != s_freqKey) || (trxGetMode() != s_modeKey) || (squelchSetting() != s_sqlKey))
	{
		s_freqKey = rx;
		s_modeKey = trxGetMode();
		s_sqlKey = squelchSetting();
		s_rxStartMs = 0U;
		s_lastOpenMs = 0U;
		s_dmrEndMs = 0U;
		s_sqlDbmValid = false;
		s_carrierPrev = carrier;
	}

	if (audio)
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
	if (digital && (audio || s_qso))
	{
		s_dmrEndMs = now;   // виклик триває (чути або показано абонента)
	}

	// FM: шумодав щойно відкрився -- запам'ятати рівень (мітка SQL на смузі S-метра)
	if (carrier && (s_carrierPrev == false))
	{
		int dbm = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);

		// Найслабший сигнал, на якому шумодав відкривався: сильна станція мітку не зсуває
		s_sqlDbm = (int16_t)((s_sqlDbmValid && (s_sqlDbm < dbm)) ? s_sqlDbm : dbm);
		s_sqlDbmValid = true;
	}
	s_carrierPrev = carrier;
}

// ---------------------------------------------------------------- передача: кільце TOT і смуга MIC


// sin(0..90°) з кроком 3°, x256: кільце без плаваючої коми (displayFillArc тягнув би sinf/cosf у флеш)
static const uint8_t sinQ[31] = { 0, 13, 27, 40, 53, 66, 79, 92, 104, 116, 128, 139, 150, 161, 171, 181, 190, 199, 207, 215, 222, 228, 234, 239, 243, 247, 250, 253, 255, 255, 255 };

static int sinStep(int step)   // step: 0..119 (3° кожен), повертає sin x256
{
	int q = step / 30;
	int i = step % 30;

	switch (q)
	{
		case 0:  return sinQ[i];
		case 1:  return (i == 0) ? 256 : sinQ[30 - i];
		case 2:  return -(int)sinQ[i];
		default: return -(int)sinQ[30 - i];
	}
}

// Кільце: тло -- колір декору, відрізок за годинниковою від 12-ї години -- частка frac/256 кольором TX
static void drawRing(int frac256)
{
	int on = (frac256 * 120) / 256;

	for (int step = 0; step < 120; step++)
	{
		int sn = sinStep(step);
		int cs = sinStep((step + 30) % 120);

		displayThemeApply(((step < on) ? THEME_ITEM_FG_TX_FREQ : THEME_ITEM_FG_DECORATION), THEME_ITEM_BG);
		int sn2 = sinStep((step + 1) % 120);
		int cs2 = sinStep((step + 31) % 120);
		int snm = ((sn + sn2) / 2);   // проміжна точка (1,5°): на великому кільці без дірок
		int csm = ((cs + cs2) / 2);

		for (int r = (EFIR_RING_R - EFIR_RING_T + 1); r <= EFIR_RING_R; r++)
		{
			displaySetPixel((int16_t)(EFIR_RING_CX + ((sn * r) / 256)), (int16_t)(EFIR_RING_CY - ((cs * r) / 256)), true);
			displaySetPixel((int16_t)(EFIR_RING_CX + ((snm * r) / 256)), (int16_t)(EFIR_RING_CY - ((csm * r) / 256)), true);
		}
	}
}

static void drawTxRing(void)
{
	char buf[8];
	int frac = 256;
	int len;

	if (currentChannelData->tot != 0)
	{
		int total = currentChannelData->tot * 15;   // uiTxScreen.c: timeInSeconds = tot * 15, далі вниз до 0

		frac = CLAMP(((s_txSecs * 256) / total), 0, 256);
	}
	drawRing(frac);

	snprintf(buf, sizeof(buf), "%d", s_txSecs);
	len = (int)strlen(buf);
	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);   // цифри світлі (кольором тексту): червоні на темному погано читались
	if (len <= 2)
	{
		displayPrintCore((int16_t)(EFIR_RING_CX - ((len * 8) / 2) + 1), (EFIR_RING_CY - 7), buf, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
	}
	else
	{
		displayPrintCore((int16_t)(EFIR_RING_CX - ((len * 6) / 2) + 1), (EFIR_RING_CY - 3), buf, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
	}
	displayThemeResetToDefault();
}

static void drawMic(void)
{
	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, (EFIR_Y_SMETER - 2), DISPLAY_SIZE_X, ((EFIR_Y_SCALE + FONT_SIZE_1_HEIGHT) - (EFIR_Y_SMETER - 2)), true);

	if (s_micW > 0)
	{
		displayThemeApply(THEME_ITEM_FG_TX_FREQ, THEME_ITEM_BG);
		displayFillRect(1, (EFIR_Y_SMETER + 2), s_micW, 5, false);
	}
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawRect(0, EFIR_Y_SMETER, EFIR_SMETER_FW, EFIR_SMETER_H, true);
	displayPrintAt((DISPLAY_SIZE_X - 18), (EFIR_Y_SMETER + 1), "MIC", FONT_SIZE_1);
	displayThemeResetToDefault();
}

bool efirDrawMicLevel(int barWidth)
{
	if ((efirIsActive() == false) || (s_txSecs < 0))
	{
		return false;
	}

	s_micW = (int16_t)CLAMP(((barWidth * EFIR_SMETER_BAR_W) / DISPLAY_SIZE_X), 0, EFIR_SMETER_BAR_W);
	if (volumeVisible())
	{
		return true;   // поки видно гучність, MIC не малюємо
	}
	drawMic();
	if (uiNotificationIsVisible() == false)
	{
		displayRenderRows(((EFIR_Y_SMETER - 2) / 8), ((EFIR_Y_SCALE + FONT_SIZE_1_HEIGHT - 1) / 8) + 1);
	}
	return true;
}

// ---------------------------------------------------------------- рядок стану і S-метр

// Замок AES і конверт непрочитаних -- фішки 8x16 у стилі шапки: залита фішка, значок кольором фону
static const char *const s_iconLock[] = {
	"..#####..",
	".##...##.",
	".#.....#.",
	".#.....#.",
	"#########",
	"#########",
	"####.####",
	"####.####",
	"####.####",
	"#########",
	"#########",
};
static const char *const s_iconEnvelope[] = {
	"###########",
	"##.......##",
	"#.##...##.#",
	"#...#.#...#",
	"#....#....#",
	"#.........#",
	"#.........#",
	"###########",
};

// Фішка зі значком (і числом) притиснута правим краєм до right; повертає її ліву межу
// h -- висота фішки: 16 у тілі, 17 у шапці (текст -- на 1 px нижче, як у фішках шапки)
static int16_t iconChip(int16_t right, int16_t y, int16_t h, themeItem_t key, const char *const *rows, int nRows, const char *num)
{
	int iconW = (int)strlen(rows[0]);
	int16_t w = (int16_t)(2 + iconW + ((num != NULL) ? (1 + ((int)strlen(num) * 8)) : 0) + 2);
	int16_t x = (int16_t)(right - w);
	int16_t iy = (int16_t)(y + ((h - nRows) / 2));

	displayThemeApply(key, THEME_ITEM_BG);
	displayFillRoundRect(x, y, w, h, 2, true);
	for (int r = 0; r < nRows; r++)
	{
		for (int c = 0; c < iconW; c++)
		{
			if (rows[r][c] == '#')
			{
				displaySetPixel((int16_t)(x + 2 + c), (int16_t)(iy + r), false);
			}
		}
	}
	if (num != NULL)
	{
		displayPrintCore((int16_t)(x + 2 + iconW + 1), (int16_t)(y + ((h - FONT_SIZE_3_HEIGHT + 1) / 2)), num, FONT_SIZE_3, TEXT_ALIGN_LEFT, true);
	}
	return x;
}

// Конверти непрочитаних: SMS DMR -- кольором контакту (як фішка DMR), лівіше; APRS -- білим (як фішка APRS), праворуч
static int16_t envelopeChips(int16_t right, int16_t y, int16_t h)
{
#if defined(DUAL_CHANNEL_ENABLED)   // uiUnreadCount() -- там же
	static const char kinds[2] = { 'A', 'D' };   // малюємо справа наліво: APRS праворуч, DMR лівіше

	for (int k = 0; k < 2; k++)
	{
		unsigned n = uiUnreadCount(kinds[k]);

		if (n > 0U)
		{
			char num[4];

			snprintf(num, sizeof(num), "%u", ((n > 99U) ? 99U : n));
			right = (int16_t)(iconChip(right, y, h, ((kinds[k] == 'D') ? THEME_ITEM_FG_CHANNEL_CONTACT : THEME_ITEM_FG_ZONE_NAME),
					s_iconEnvelope, (int)(sizeof(s_iconEnvelope) / sizeof(s_iconEnvelope[0])), num) - 2);
		}
	}
#else
	(void)y;
	(void)h;
#endif
	return right;
}

// Рядок зони стокового коду -- «назва Ch:N» (і « R<n>» списку роумінгу): ділимо, щоб кожна частина стала на своє місце
static void zoneSplit(char *name, size_t nl, char *num, size_t nn, char *roam, size_t rl)
{
	const char *p = NULL;
	const char *c = s_zone;
	const char *d;

	name[0] = 0;
	num[0] = 0;
	roam[0] = 0;
	while ((c = strstr(c, " Ch")) != NULL)
	{
		if (((c[3] == ':') || (c[3] == '^')) && (c[4] >= '0') && (c[4] <= '9'))
		{
			p = c;
		}
		c++;
	}
	if (p == NULL)
	{
		snprintf(name, nl, "%s", s_zone);
		return;
	}
	snprintf(name, nl, "%.*s", (int)(p - s_zone), s_zone);
	c = (p + 4);
	d = c;
	while ((*d >= '0') && (*d <= '9'))
	{
		d++;
	}
	snprintf(num, nn, "%s%.*s", ((p[3] == '^') ? "^" : ""), (int)(d - c), c);
	if ((d[0] == ' ') && (d[1] == 'R'))
	{
		snprintf(roam, rl, "%s", (d + 1));
	}
}

// Текстова фішка 8x16 (залита або контур), правим краєм до right; повертає ліву межу
static int16_t textChipH(int16_t right, int16_t y, int16_t h, themeItem_t key, const char *t, bool filled)
{
	int16_t w = (int16_t)((strlen(t) * 8) + 3);
	int16_t x = (int16_t)(right - w);

	displayThemeApply(key, THEME_ITEM_BG);
	if (filled)
	{
		displayFillRoundRect(x, y, w, h, 2, true);
	}
	else
	{
		displayDrawRoundRect(x, y, w, h, 2, true);
	}
	displayPrintCore((int16_t)(x + 2), (int16_t)(y + ((h - FONT_SIZE_3_HEIGHT + 1) / 2)), t, FONT_SIZE_3, TEXT_ALIGN_LEFT, filled);
	return x;
}

static int16_t textChip(int16_t right, int16_t y, themeItem_t key, const char *t, bool filled)
{
	return textChipH(right, y, FONT_SIZE_3_HEIGHT, key, t, filled);
}

// Праворуч у рядку стану: замок AES (канал із шифруванням) і конверти непрочитаних. Повертає праву межу тексту стану.
static int16_t stateChips(void)
{
	int16_t right = DISPLAY_SIZE_X;

#if defined(ENABLE_AES)
	if (uiAesLockShown())
	{
		right = (int16_t)(iconChip(right, EFIR_Y_STATE, FONT_SIZE_3_HEIGHT, THEME_ITEM_FG_CHANNEL_NAME, s_iconLock, (int)(sizeof(s_iconLock) / sizeof(s_iconLock[0])), NULL) - 2);
	}
#endif
	if (s_screen == EFIR_SCREEN_CHANNEL)
	{
		char name[EFIR_ZONE_LEN];
		char num[8];
		char roam[8];

		zoneSplit(name, sizeof(name), num, sizeof(num), roam, sizeof(roam));
		if (roam[0])
		{
			right = (int16_t)(textChip(right, EFIR_Y_STATE, THEME_ITEM_FG_DECORATION, roam, true) - 2);   // список роумінгу
		}
	}
	right = envelopeChips(right, EFIR_Y_STATE, FONT_SIZE_3_HEIGHT);
	return right;
}

static void drawState(void)
{
	char line[EFIR_TEXT_LEN];
	char a[24];
	const uint8_t *icon = NULL;
	themeItem_t colour = THEME_ITEM_FG_CHANNEL_CONTACT;
	bool inverted = false;
	uint32_t now = ticksGetMillis();
	uint32_t rx, tx;

	rxTxFreqs(&rx, &tx);
	line[0] = 0;

	if (s_txSecs >= 0)
	{
		colour = THEME_ITEM_FG_TX_FREQ;
		if (trxGetMode() == RADIO_MODE_DIGITAL)
		{
			char t[16];

			fmtFreq(t, sizeof(t), tx, 5);                              // DMR: куди йде передача
			snprintf(line, sizeof(line), "TX %s", t);
		}
		else if (currentChannelData->tot != 0)
		{
			int el = ((currentChannelData->tot * 15) - s_txSecs);       // FM: частота TX -- великим, у кільці -- до TOT, тут -- скільки вже

			el = ((el < 0) ? 0 : el);
			snprintf(line, sizeof(line), "TX %d:%02d", (el / 60), (el % 60));
		}
		else
		{
			copyText(line, "TX");                                       // без TOT кільце саме показує, скільки вже
		}
	}
	else if (s_details)
	{
#if defined(YSF_ENABLED)
		if (ysfIsCurrent())
		{
			// YSF: DG-ID передачі й прийому (0 на прийомі -- усі)
			uint8_t dgRx = ysfChannelDgRx(currentChannelData);
			char r[8];

			if (dgRx == 0U)
			{
				copyText(r, YSF_DGID_ALL);
			}
			else
			{
				snprintf(r, sizeof(r), "%u", (unsigned)dgRx);
			}
			snprintf(line, sizeof(line), "DG-ID %u  RX %s", (unsigned)ysfChannelDgTx(currentChannelData), r);
			colour = THEME_ITEM_FG_CSS_SQL_VALUES;
		}
		else
#endif
		if (trxGetMode() == RADIO_MODE_DIGITAL)
		{
			uint32_t id = ((nonVolatileSettings.overrideTG != 0) ? nonVolatileSettings.overrideTG : codeplugContactGetPackedId(&currentContactData));

			if (s_screen == EFIR_SCREEN_CHANNEL)   // у VFO номер TG -- уже в рядку A
			{
				snprintf(line, sizeof(line), "%s%u %s", (((id >> 24) == PC_CALL_FLAG) ? "PC" : "TG"), (unsigned)(id & 0xFFFFFF), s_contact);
			}
		}
		else
		{
			char t1[12];
			char t2[12];

			fmtTone(t1, sizeof(t1), currentChannelData->txTone);
			fmtTone(t2, sizeof(t2), currentChannelData->rxTone);
			snprintf(line, sizeof(line), "%s%s%s%s%sSQL %d%%", (t1[0] ? "T" : ""), t1, (t2[0] ? (t1[0] ? " R" : "R") : ""), t2, ((t1[0] || t2[0]) ? " " : ""), (5 * (squelchSetting() - 1)));
			colour = THEME_ITEM_FG_CSS_SQL_VALUES;
		}
	}
	else if (flashActive(&s_sqlShown, s_sqlUntil))
	{
		snprintf(line, sizeof(line), EFIR_SQL_LEVEL_FMT, (5 * (squelchSetting() - 1)));   // щойно змінений SQL -- замість спливаючого вікна
		colour = THEME_ITEM_FG_CSS_SQL_VALUES;
	}
#if defined(YSF_LEVEL)
	else if (audioLevelText(line, sizeof(line)))
	{
		colour = THEME_ITEM_FG_CSS_SQL_VALUES;   // пробна збірка: рівень звуку прийому (DN / VW / FM / DMR) -- наживо й після, на місці часу прийому
	}
	else if ((s_rxStartMs != 0U) && (trxGetMode() == RADIO_MODE_DIGITAL)
#if defined(YSF_ENABLED)
			&& (ysfIsCurrent() == false)
#endif
			)
	{
		audioLevelDmrDiag(line, sizeof(line));   // пробна збірка: DMR чути, а рівня ще нема -- чи доходять відліки і який пік
		colour = THEME_ITEM_FG_CSS_SQL_VALUES;
	}
#endif
	else if (s_qso && s_tail[0])
	{
		copyText(line, s_tail);                                        // виклик: хвіст TA / імені, «=> TG»
		colour = THEME_ITEM_FG_CHANNEL_NAME;
	}
	else if (s_rxStartMs != 0U)
	{
		uint32_t s = (now - s_rxStartMs) / 1000U;

		icon = iconSpeaker;                                             // чути
		snprintf(line, sizeof(line), "%u:%02u", (unsigned)(s / 60U), (unsigned)(s % 60U));
		colour = THEME_ITEM_FG_RSSI_BAR;
	}
	else if (s_qso)
	{
		// виклик без хвоста і без звуку (чужий TG) -- порожньо
	}

	else if ((s_screen == EFIR_SCREEN_VFO) && (s_vfo.kind == EFIR_VFO_PLAIN) && ((tx != rx) || s_vfoTxSel))
	{
		char t[16];

		fmtFreq(t, sizeof(t), tx, 5);                                  // VFO: частота TX (інверсно, коли цифри вводять TX)
		snprintf(line, sizeof(line), "TX %s", t);
		colour = THEME_ITEM_FG_TX_FREQ;
		inverted = s_vfoTxSel;
	}
	else if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
		// «Ост. абонент» (Дисплей): Вимк (0) -- рядок порожній; N с -- останній абонент N секунд після виклику, далі рядок очищається
		if ((nonVolatileSettings.lastTalkerOnScreenTimer > 0U) && (uiDataGlobal.lastHeardCount > 0) && (LinkHead != NULL) && (s_dmrEndMs != 0U) &&
				((now - s_dmrEndMs) < ((uint32_t)nonVolatileSettings.lastTalkerOnScreenTimer * 1000U)))
		{
			char call[24];

			icon = iconClock;                                           // востаннє
			fmtAge(a, sizeof(a), (now - s_dmrEndMs));   // скільки секунд після виклику
			snprintf(line, sizeof(line), "%s %s", lastHeardCallsign(call), a);
		}
	}
	else if (s_lastOpenMs != 0U)
	{
		icon = iconClock;
		fmtAge(line, sizeof(line), (now - s_lastOpenMs));
	}
	else
	{
		snprintf(line, sizeof(line), EFIR_SQL_LEVEL_FMT, (5 * (squelchSetting() - 1)));
		colour = THEME_ITEM_FG_CSS_SQL_VALUES;
	}

	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, EFIR_Y_STATE, DISPLAY_SIZE_X, FONT_SIZE_3_HEIGHT, true);

	{
		int16_t right = stateChips();

		displayThemeApply(colour, THEME_ITEM_BG);
		if (icon != NULL)
		{
			displayDrawXBitmap(0, (EFIR_Y_STATE + 3), icon, EFIR_ICON_W, EFIR_ICON_W, true);
			printLeft(EFIR_ICON_TEXT_X, right, EFIR_Y_STATE, line, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
		}
		else
		{
			printLeft(0, right, EFIR_Y_STATE, line, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, inverted);
		}
	}
	displayThemeResetToDefault();
}

#if defined(LC_DISTANCE)
/* Відстань і стрілка до абонента в правій частині рядка інфо (DMR -- GPS із LC, YSF -- позиція з виклику DN; своя -- з налаштувань
 * або GPS). Ті самі правила, що в подвійному прийомі (lcDistLabel): нема своєї позиції чи чужа непридатна -- нічого; ближче за
 * поріг -- без стрілки. Повертає ліву межу підпису (текст рядка інфо -- до неї мінус 8 px) або DISPLAY_SIZE_X, якщо нічого. */
/* Прибрати хвіст « [...]» (відстань або локатор, які стоковий код дописує до імені). */
static EFIR_YSF_FAR void stripBracketTail(char *t)
{
	char *o = strrchr(t, '[');

	if ((o != NULL) && (strchr(o, ']') != NULL))
	{
		while ((o > t) && (o[-1] == ' '))
		{
			o--;
		}
		*o = 0;
	}
}

static EFIR_YSF_FAR int16_t drawDistanceRight(double lat, double lon)
{
	char label[LC_DIST_LABEL_SIZE];
	uint16_t bearing = 0;
	bool known = false;

	if (lcDistLabel(label, sizeof(label), settingsLocationIsValid(), settingsLocationGetLatitude(), settingsLocationGetLongitude(),
			lat, lon, &bearing, &known) == false)
	{
		return DISPLAY_SIZE_X;
	}

	int16_t x1 = (int16_t)(DISPLAY_SIZE_X - (known ? (LC_ARROW_CELL + LC_ARROW_GAP) : 0));
	int16_t x0 = (int16_t)(x1 - (int16_t)(strlen(label) * 8));

	displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
	displayPrintCore(x0, EFIR_Y_INFO, label, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
	if (known)
	{
		lcDistArrow_t a;
		lcDistSpan_t tail = { .x0 = x0, .x1 = x1, .y = EFIR_Y_INFO, .h = FONT_SIZE_3_HEIGHT };
		lcDistSpan_t above = { .x0 = 0, .x1 = 0, .y = 0, .h = 0 };

		lcDistArrowAfter(&a, &tail, &above, DISPLAY_SIZE_X, bearing);
		displayFillTriangle(a.g.tx, a.g.ty, a.g.lx, a.g.ly, a.g.nx, a.g.ny, true);
		displayFillTriangle(a.g.tx, a.g.ty, a.g.rx, a.g.ry, a.g.nx, a.g.ny, true);
		displayDrawLine(a.g.tx, a.g.ty, a.g.lx, a.g.ly, true);
		displayDrawLine(a.g.lx, a.g.ly, a.g.nx, a.g.ny, true);
		displayDrawLine(a.g.nx, a.g.ny, a.g.rx, a.g.ry, true);
		displayDrawLine(a.g.rx, a.g.ry, a.g.tx, a.g.ty, true);
	}
	displayThemeResetToDefault();
	return x0;
}
#endif

static void drawSmeter(void)
{
	char buf[8];
	int dbm = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);
	int pos = CLAMP(uiUtilitySmeterPos(dbm, EFIR_SMETER_BAR_W), 0, EFIR_SMETER_BAR_W);
	int s9 = uiUtilitySmeterPos(SMETER_S9, EFIR_SMETER_BAR_W);
	int16_t len;

	// Від y=97 (над рамкою -- верх мітки SQL) до низу цифр шкали
	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, (EFIR_Y_SMETER - 2), DISPLAY_SIZE_X, ((EFIR_Y_SCALE + FONT_SIZE_1_HEIGHT) - (EFIR_Y_SMETER - 2)), true);

	if (pos > 0)
	{
		displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG);
		displayFillRect(1, (EFIR_Y_SMETER + 2), MIN(pos, s9), 5, false);
	}
	if (pos > s9)
	{
		displayThemeApply(THEME_ITEM_FG_RSSI_BAR_S9P, THEME_ITEM_BG);
		displayFillRect((int16_t)(1 + s9), (EFIR_Y_SMETER + 2), (int16_t)(pos - s9), 5, false);
	}

	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawRect(0, EFIR_Y_SMETER, EFIR_SMETER_FW, EFIR_SMETER_H, true);
	for (int s = 1; s <= 9; s++)
	{
		int16_t tx = (int16_t)(1 + uiUtilitySmeterPos((SMETER_S0 + (s * 4)), EFIR_SMETER_BAR_W));

		displayDrawFastVLine(tx, (EFIR_Y_SMETER + EFIR_SMETER_H), 1, true);

	}

	// FM: мітка порогу SQL на самій смузі (рівень, на якому шумодав відкривався на цій частоті)
	if ((trxGetMode() == RADIO_MODE_ANALOG) && s_sqlDbmValid)
	{
		int16_t xs = (int16_t)(1 + CLAMP(uiUtilitySmeterPos(s_sqlDbm, EFIR_SMETER_BAR_W), 0, (EFIR_SMETER_BAR_W - 1)));

		displayThemeApply(THEME_ITEM_FG_TX_FREQ, THEME_ITEM_BG);
		displayFillRect((int16_t)(xs - 1), (EFIR_Y_SMETER - 2), 3, 13, false);
	}

	snprintf(buf, sizeof(buf), "%d", dbm);
	len = (int16_t)strlen(buf);
	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayPrintAt((uint16_t)(DISPLAY_SIZE_X - (len * 6)), (EFIR_Y_SMETER + 1), buf, FONT_SIZE_1);
	displayThemeResetToDefault();
}

// Гучність: на 1,5 с після повороту ручки смуга гучності стоїть на місці S-метра (замість повноекранної картки)
#define EFIR_VOLUME_MS 1500
static uint32_t s_volUntil = 0;
static bool s_volShown = false;

static bool volumeVisible(void)
{
	if (s_volShown && ((int32_t)(ticksGetMillis() - s_volUntil) >= 0))
	{
		s_volShown = false;
	}
	return s_volShown;
}

static void drawVolume(void)
{
	char buf[8];
	int pct = ((CLAMP((lastVolume + 32), 0, 62) * 100) / 62);
	int fillW = (((EFIR_SMETER_FW - 16) * pct) / 100);
	int16_t len;

	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, (EFIR_Y_SMETER - 2), DISPLAY_SIZE_X, ((EFIR_Y_SCALE + FONT_SIZE_1_HEIGHT) - (EFIR_Y_SMETER - 2)), true);

	displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
	displayDrawXBitmap(0, EFIR_Y_SMETER, iconSpeaker, 9, 9, true);
	if (fillW > 0)
	{
		displayFillRect(14, (EFIR_Y_SMETER + 2), (int16_t)fillW, 5, false);
	}
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawRect(12, EFIR_Y_SMETER, (EFIR_SMETER_FW - 12), EFIR_SMETER_H, true);

	snprintf(buf, sizeof(buf), "%d%%", pct);
	len = (int16_t)strlen(buf);
	displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
	displayPrintCore((int16_t)(DISPLAY_SIZE_X - (len * 6)), (EFIR_Y_SMETER + 1), buf, FONT_SIZE_1_BOLD, TEXT_ALIGN_LEFT, false);
	displayThemeResetToDefault();
}

bool efirShowVolume(void)
{
	if (efirIsActive() == false)
	{
		return false;
	}
	s_volUntil = (ticksGetMillis() + EFIR_VOLUME_MS);
	s_volShown = true;
	drawVolume();
	if (uiNotificationIsVisible() == false)
	{
		displayRenderRows(((EFIR_Y_SMETER - 2) / 8), ((EFIR_Y_ZONE - 1) / 8) + 1);
	}
	return true;
}

void efirDrawLower(void)
{
	if (efirIsActive() == false)
	{
		return;
	}


	trackReception();
	{
		// Шапка Б: режим зелений, поки чути -- перемалювати шапку, коли це змінилось (головний цикл, headerRowIsDirty)
		static bool hearPrev = false;
		bool hear = ((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) != 0);

		if (hear != hearPrev)
		{
			hearPrev = hear;
			if (s_inFull == false)
			{
				headerRowIsDirty = true;
			}
		}
	}
	if (((s_pwrShown && (flashActive(&s_pwrShown, s_pwrUntil) == false)) || (zoneSignature() != s_zoneSig)) && (s_inFull == false))
	{
		drawZoneLine();   // потужність знову звичайним текстом / змінився заряд чи GPS
		if (uiNotificationIsVisible() == false)
		{
			displayRenderRows((EFIR_Y_ZONE / 8), (DISPLAY_SIZE_Y / 8));
		}
	}
	if (vfoEntryKind())
	{
		return;   // ввід частоти / меж: лише цифри (рядка стану й S-метра нема, рядки не чіпаємо)
	}
	drawState();
	if (volumeVisible())
	{
		drawVolume();
	}
	else if (s_txSecs >= 0)
	{
		drawMic();
	}
	else
	{
		drawSmeter();
	}

	// Періодичне оновлення (кожні 200 мс): на LCD лише рядки 10..14 (стан і S-метр). Під час повного
	// малювання екрана (s_inFull) рендер робить сам екран.
	if ((s_inFull == false) && (uiNotificationIsVisible() == false))
	{
		displayRenderRows((EFIR_Y_STATE / 8), ((EFIR_Y_ZONE - 1) / 8) + 1);
	}
}

// Рядок зони + потужність (з шапки, щоб там вміщався годинник) і конверти непрочитаних справа.
// Щойно змінену потужність (SK2 + стрілка) 1,5 с видно залитою фішкою -- замість спливаючого вікна.
#define EFIR_FLASH_MS 1500

static bool flashActive(bool *shown, uint32_t until)
{
	if (*shown && ((int32_t)(ticksGetMillis() - until) >= 0))
	{
		*shown = false;
	}
	return *shown;
}

// Заряд для рядка зони: «44%» (або «7.4V»), колір за рівнем; низький -- червоний і блимає
static bool batteryText(char *buf, size_t n, themeItem_t *key, bool *lowBlinkOff)
{
	bool low = batteryIsLowWarning();
	int pct = -1;

	if (s_details || settingsIsOptionBitSet(BIT_BATTERY_VOLTAGE_IN_HEADER))
	{
		int volts, mvolts;

		getBatteryVoltage(&volts, &mvolts);
		snprintf(buf, n, "%d.%dV", volts, mvolts);
	}
	else
	{
		pct = getBatteryPercentage();
		snprintf(buf, n, "%d%%", pct);
	}
	*key = ((low || ((pct >= 0) && (pct <= 15))) ? THEME_ITEM_FG_TX_FREQ : (((pct >= 0) && (pct <= 30)) ? THEME_ITEM_FG_CHANNEL_NAME : THEME_ITEM_FG_RSSI_BAR));
	*lowBlinkOff = (low && (((ticksGetMillis() / 500U) & 1U) != 0U));
	return low;
}

// Фішка заряду правим краєм до right (низький заряд -- блимає контуром); повертає ліву межу
static int16_t batteryChip(int16_t right, int16_t y, int16_t h)
{
	char bat[8];
	themeItem_t key;
	bool blinkOff;

	batteryText(bat, sizeof(bat), &key, &blinkOff);
	return textChipH(right, y, h, key, bat, (blinkOff == false));
}

// Знімок того, що показує рядок зони праворуч (заряд, GPS): змінився -- efirDrawLower() перемальовує рядок
static uint32_t zoneSignature(void)
{
	char bat[8];
	themeItem_t key;
	bool blinkOff;
	uint32_t sig = 0;

	batteryText(bat, sizeof(bat), &key, &blinkOff);
	for (const char *c = bat; *c; c++)
	{
		sig = ((sig * 31U) + (uint8_t)*c);
	}
	sig = ((sig * 7U) + (uint32_t)key);
	sig = ((sig << 1) | (blinkOff ? 1U : 0U));
	sig = ((sig << 1) | ((SETTINGS_GPS_MODE_EFFECTIVE(nonVolatileSettings) >= GPS_MODE_ON) ? 1U : 0U));
	sig = ((sig << 1) | (s_details ? 1U : 0U));
	sig = ((sig << 1) | (((gpsData.Status & GPS_STATUS_HAS_FIX) != 0) ? 1U : 0U));
	return sig;
}


// Рядок зони (y=112..127): назва зони ... [GPS] потужність [заряд]. Заряд і GPS -- тут, щоб у шапці завжди вміщався годинник 8x16.
static void drawZoneLine(void)
{
	char pwr[12];
	uint8_t powerLevel = trxGetPowerLevel();
	bool perChannel = ((currentChannelData->libreDMR_Power != 0x00) && (nonVolatileSettings.extendedInfosOnScreen & (INFO_ON_SCREEN_PWR & INFO_ON_SCREEN_BOTH)));
	bool flash = s_pwrShown;
	bool gpsOn = (SETTINGS_GPS_MODE_EFFECTIVE(nonVolatileSettings) >= GPS_MODE_ON);
	bool fix = ((gpsData.Status & GPS_STATUS_HAS_FIX) != 0);
	int16_t x = DISPLAY_SIZE_X;
	int16_t w;

	s_zoneSig = zoneSignature();

	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, EFIR_Y_ZONE, DISPLAY_SIZE_X, (DISPLAY_SIZE_Y - EFIR_Y_ZONE), true);

	snprintf(pwr, sizeof(pwr), "%s%s", UI_SAFE_STR(getPowerLevel(powerLevel)), UI_SAFE_STR(getPowerLevelUnit(powerLevel)));

	// Усе шрифтом 8x16, як назва зони
	x = (int16_t)(batteryChip(x, EFIR_Y_ZONE, FONT_SIZE_3_HEIGHT) - 2);

	w = (int16_t)(strlen(pwr) * 8);
	x = (int16_t)(x - w);
	displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	if (flash)
	{
		displayFillRect((int16_t)(x - 1), EFIR_Y_ZONE, (int16_t)(w + 2), FONT_SIZE_3_HEIGHT, false);
	}
	displayPrintCore(x, EFIR_Y_ZONE, pwr, FONT_SIZE_3, TEXT_ALIGN_LEFT, flash);
	if (perChannel)
	{
		// потужність задана для каналу -- підкреслена (у шрифті 8x16 немає жирного)
		displayDrawFastHLine(x, (EFIR_Y_ZONE + FONT_SIZE_3_HEIGHT - 1), w, (flash == false));
	}
	x = (int16_t)(x - 3);

	if (gpsOn)
	{
		x = (int16_t)(x - 7);
		displayThemeApply((fix ? THEME_ITEM_FG_GPS_COLOUR : THEME_ITEM_FG_DECORATION), THEME_ITEM_BG);
		displayDrawCircle((int16_t)(x + 3), (EFIR_Y_ZONE + 7), 3, true);
		displayFillCircle((int16_t)(x + 3), (EFIR_Y_ZONE + 7), 1, true);
		x = (int16_t)(x - 4);
	}

	{
		char name[EFIR_ZONE_LEN];
		char num[8];
		char roam[8];
		char zb[EFIR_TEXT_LEN];

		zoneSplit(name, sizeof(name), num, sizeof(num), roam, sizeof(roam));
		// назва зони; номер каналу -- фішкою в рядку A або тут, після назви (efirChNum)
		snprintf(zb, sizeof(zb), "%s", name);
		displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
		if ((efirChNum == 2) && num[0] && (s_screen == EFIR_SCREEN_CHANNEL))
		{
			bool skip = (num[0] == '^');
			const char *n = (skip ? (num + 1) : num);
			int16_t cw = (int16_t)((strlen(n) * 8) + 3);
			size_t nl = strlen(zb);
			int16_t room = (int16_t)(x - cw - 4);

			while ((nl > 0U) && ((int16_t)(nl * 8U) > room))
			{
				zb[--nl] = 0;
			}
			printLeft(0, room, EFIR_Y_ZONE, zb, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
			textChip((int16_t)((nl * 8U) + 3U + cw), EFIR_Y_ZONE, THEME_ITEM_FG_ZONE_NAME, n, (skip == false));
		}
		else
		{
			printLeft(0, x, EFIR_Y_ZONE, zb, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
		}
	}
	displayThemeResetToDefault();
}

bool efirShowPower(void)
{
#if defined(DUAL_CHANNEL_ENABLED)
	if ((menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE) && uiChannelModeDualScreenShown())
	{
		uiChannelModeUpdateScreen(0);   // «Подвійний прийом»: потужність -- у рядку 3 картки; перемалювати картки замість вікна
		return true;
	}
#endif
	if (efirIsActive() == false)
	{
		return false;
	}
	s_pwrUntil = (ticksGetMillis() + EFIR_FLASH_MS);
	s_pwrShown = true;
	drawZoneLine();
	if (uiNotificationIsVisible() == false)
	{
		displayRenderRows((EFIR_Y_ZONE / 8), (DISPLAY_SIZE_Y / 8));
	}
	return true;
}

bool efirShowSql(void)
{
	if (efirIsActive() == false)
	{
		return false;
	}
	s_sqlUntil = (ticksGetMillis() + EFIR_FLASH_MS);
	s_sqlShown = true;   // рядок стану 1,5 с показує «SQL NN%» (екран перемальовує сам виклик)
	return true;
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
	if ((s_txSecs >= 0) && ((EFIR_RING_CY - EFIR_RING_R) < (EFIR_Y_A + nameH() - 1)))
	{
		aRight = (int16_t)(EFIR_RING_CX - EFIR_RING_R - 2);   // велике кільце заходить на рядок A
	}

	info[0] = 0;
	hero[0] = 0;

#if defined(YSF_AMS_ENABLED)
	if (ysfIsCurrent() && ysfAmsFmOpen() && (ysfRxCall()->active == false) && (s_txSecs < 0) && (s_details == false))
	{
		// AMS: на YSF-каналі чути звичайний FM -- позивного нема, герой -- «FM», інфо -- «AMS» (час прийому -- у рядку стану)
		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		printNameRow(0, aRight, s_channel, false);
		displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
		printHero("FM", false);
		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		printLeft(0, DISPLAY_SIZE_X, EFIR_Y_INFO, "AMS", FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
		goto lower;
	}
#endif
#if defined(YSF_ENABLED)
	if (ysfIsCurrent() && ysfRxCall()->active && (s_txSecs < 0) && (s_details == false))
	{
		// YSF, чути абонента: рядок A -- назва каналу, герой -- позивний, інфо -- режим і DG-ID абонента
		// (інверсно, якщо DG-ID не наш, як чужа TG на DMR)
		const ysfCall_t *c = ysfRxCall();
		uint8_t dgTx = ysfChannelDgTx(currentChannelData);

		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		printNameRow(0, aRight, s_channel, false);
		displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
		printHero((c->call[0] ? c->call : "?"), false);
#if defined(YSF_VW_ENABLED)
		// Є і DN, і VW -- режим виклику підписуємо завжди (його рішення, 2026-12-24)
		snprintf(info, sizeof(info), "%s DG-ID %u", ysfDtName(c->dt), (unsigned)c->dgid);
#else
		// Режим підписуємо лише тоді, коли його не чути (VW тощо): «DN» без VW нічого не каже (його рішення, 2026-12-24)
		if (c->dt == YSF_DT_VD2)
		{
			snprintf(info, sizeof(info), "DG-ID %u", (unsigned)c->dgid);
		}
		else
		{
			snprintf(info, sizeof(info), "%s DG-ID %u", ysfDtName(c->dt), (unsigned)c->dgid);
		}
#endif
#if defined(LC_DISTANCE)
		if (c->posValid)
		{
			int16_t dx = drawDistanceRight((double)c->lat, (double)c->lon);

			if (dx < DISPLAY_SIZE_X)
			{
				/* відстань праворуч: DG-ID (і його інверсія) -- лише під своїм текстом */
				displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
				printLeft(0, (int16_t)MIN((int)(strlen(info) * 8) + ((c->dgid != dgTx) ? 2 : 0), (dx - 8)), EFIR_Y_INFO, info, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, (c->dgid != dgTx));
				goto lower;
			}
		}
#endif
		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		printLeft(0, DISPLAY_SIZE_X, EFIR_Y_INFO, info, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, (c->dgid != dgTx));
		goto lower;
	}
#endif

	if (qso)
	{
		bool pc = ((LinkHead->talkGroupOrPcId >> 24) == PC_CALL_FLAG);
		char rest[EFIR_TEXT_LEN];

		// Рядок A: група (інверсно, якщо TG/TS/CC не наші) або «Приватний виклик»
		displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
		printNameRow(0, aRight, (pc ? currentLanguage->private_call : s_contact), (pc || s_contactInv));

		splitCallsign(((pc || (s_text[0] == 0)) ? LinkHead->contact : s_text), hero, rest);

		displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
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
			snprintf(s_tail, sizeof(s_tail), "=> %.30s", s_zoneTmp);
		}

		int16_t infoEnd = DISPLAY_SIZE_X;

#if defined(LC_DISTANCE)
		if (LinkHead->locationLat <= 90)   /* GPS абонента прийнято в цьому виклику (NaN -- нема) */
		{
			int16_t dx = drawDistanceRight(LinkHead->locationLat, LinkHead->locationLon);

			if (dx < DISPLAY_SIZE_X)
			{
				infoEnd = (int16_t)(dx - 8);   /* ім'я -- до підпису відстані */
				stripBracketTail(info);         /* «Ім'я [8.8км]» зі стокового рядка -- відстань уже праворуч */
				stripBracketTail(s_tail);
			}
		}
#endif
		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		printLeft(0, infoEnd, EFIR_Y_INFO, info, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
	}
	else
	{
		// Рядок A: назва каналу (інверсно на реверсі) / VFO -- «[A]» і контакт (DMR)
		if (s_screen == EFIR_SCREEN_VFO)
		{
			char letter[2] = { (char)('A' + nonVolatileSettings.currentVFONumber), 0 };

			int16_t vx;

			displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
			if (s_vfo.kind != EFIR_VFO_PLAIN)
			{
				// ввід частоти, межі скану, скан VFO: свої рядки 8x16 і великі цифри -- як були
				displayFillRoundRect(0, EFIR_Y_A, 13, FONT_SIZE_3_HEIGHT, 3, true);
				displayPrintCore(3, EFIR_Y_A, letter, FONT_SIZE_3, TEXT_ALIGN_LEFT, true);
			}
			vx = ((s_vfo.kind != EFIR_VFO_PLAIN) ? 18 : nameChip(0, letter, true));
			if (s_vfo.kind != EFIR_VFO_PLAIN)
			{
				drawVfoExtra(rx, tx);   // ввід частоти, межі скану, скан VFO: свій вміст рядків A..інфо
				goto lower;
			}
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
			{
				const char *a = (digital ? s_contact : "VFO");
#if defined(YSF_ENABLED)
				if (ysfIsCurrent())
				{
					a = "YSF";
				}
#endif
				printNameRow(vx, aRight, a, false);
			}
		}
		else
		{
			displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
			{
				char name[EFIR_ZONE_LEN];
				char num[8];
				char roam[8];
				int16_t ax = 0;

				zoneSplit(name, sizeof(name), num, sizeof(num), roam, sizeof(roam));
				if (num[0] && (efirChNum == 1))
				{
					bool skip = (num[0] == '^');   // канал пропускається скануванням -- фішка контуром

					displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
					ax = nameChip(0, (skip ? (num + 1) : num), (skip == false));
				}
				displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
				printNameRow(ax, aRight, s_channel, s_channelInv);
			}
		}

		if (s_details)
		{
			// SK1: частоти RX і TX повністю (у DMR TX інакше не видно), номер TG / тони і SQL -- у рядку стану
			char t[16];

			fmtFreq(hero, sizeof(hero), rx, 5);
			displayThemeApply(THEME_ITEM_FG_RX_FREQ, THEME_ITEM_BG);
			printHero(hero, false);
			fmtFreq(t, sizeof(t), tx, 5);
			snprintf(info, sizeof(info), "TX %s", t);
			displayThemeApply(THEME_ITEM_FG_TX_FREQ, THEME_ITEM_BG);
		}
#if defined(YSF_ENABLED)
		else if (ysfIsCurrent() && (s_screen == EFIR_SCREEN_CHANNEL))
		{
			// YSF: герой -- DG-ID передачі (як TG на DMR); інфо -- частота RX, на передачі -- свій позивний
			char f[16];

			snprintf(hero, sizeof(hero), "DG-ID %u", (unsigned)ysfChannelDgTx(currentChannelData));
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
			printHero(hero, false);
			if (s_txSecs >= 0)
			{
				copyText(info, ysfMyCall());
			}
#if defined(YSF_DIAG)
			else if (ysfModemDiagText(info, sizeof(info)))
			{
				// діагностична збірка: лічильники звуку останнього виклику замість частоти
			}
#endif
			else
			{
				fmtFreq(f, sizeof(f), rx, 5);
				copyText(info, f);
				if ((s_screen == EFIR_SCREEN_CHANNEL) && (tx != rx))
				{
					char t[16];

					fmtFreq(t, sizeof(t), tx, 4);
					fmtFreq(f, sizeof(f), rx, 4);
					snprintf(info, sizeof(info), "%s TX%s", f, t);
				}
			}
			displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
		}
#endif
		else if (digital && (s_screen == EFIR_SCREEN_CHANNEL))
		{
			// Герой: TG/контакт (рамка -- тимчасовий TG); інфо: номер TG/PC і частота RX (TS, CC, потужність -- у шапці)
			uint32_t id = ((nonVolatileSettings.overrideTG != 0) ? nonVolatileSettings.overrideTG : codeplugContactGetPackedId(&currentContactData));
			char f[16];
			size_t l;

			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
			printHero(s_contact, s_overrideFrame);

			snprintf(info, sizeof(info), "%s%u", (((id >> 24) == PC_CALL_FLAG) ? "PC" : "TG"), (unsigned)(id & 0xFFFFFF));
			l = strlen(info);
			if (s_txSecs >= 0)
			{
				l = 99U;   // передача: частота TX -- у рядку стану
			}
			fmtFreq(f, sizeof(f), rx, 5);
			if ((l + 1U + strlen(f)) > 20U)
			{
				fmtFreq(f, sizeof(f), rx, 4);
			}
			if ((l + 1U + strlen(f)) <= 20U)
			{
				snprintf(info + l, sizeof(info) - l, " %s", f);
			}
			displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
		}
		else
		{
			char t1[12];
			char t2[12];

			// Герой: частота RX; на передачі -- частота TX (4 знаки після крапки: праворуч кільце TOT)
			if (s_txSecs >= 0)
			{
				size_t hl;

				fmtFreq(hero, sizeof(hero), tx, 5);
				hl = strlen(hero);
				while ((hl > 7U) && (hero[hl - 1U] == '0'))   // 433.450 -- великим поруч із кільцем (до 3 знаків після крапки)
				{
					hero[--hl] = 0;
				}
			}
			else
			{
				fmtFreq(hero, sizeof(hero), rx, 5);
			}
			displayThemeApply(THEME_ITEM_FG_RX_FREQ, THEME_ITEM_BG);
			printHero(hero, false);

#if defined(YSF_ENABLED)
			if (ysfIsCurrent())
			{
				snprintf(info, sizeof(info), "DG-ID %u", (unsigned)ysfChannelDgTx(currentChannelData));
			}
			else
#endif
			if (digital)
			{
				// VFO DMR: номер TG/PC (назва -- у рядку A)
				uint32_t id = ((nonVolatileSettings.overrideTG != 0) ? nonVolatileSettings.overrideTG : codeplugContactGetPackedId(&currentContactData));

				snprintf(info, sizeof(info), "%s%u", (((id >> 24) == PC_CALL_FLAG) ? "PC" : "TG"), (unsigned)(id & 0xFFFFFF));
			}
			else
			{
				// FM: тони (точні значення; позначки CT/DT -- у шапці); скан тонів -- рядок стокового екрана
				fmtTone(t1, sizeof(t1), currentChannelData->txTone);
				fmtTone(t2, sizeof(t2), currentChannelData->rxTone);

				if (s_contactSet && s_contact[0])
				{
					copyText(info, s_contact);
				}
				else
				{
					// Тон TX -- «T», тон RX -- «R», обидва завжди окремо; без тонів рядок порожній (його вибір, 2026-12-22)
					snprintf(info, sizeof(info), "%s%s%s%s", (t1[0] ? "T" : ""), t1, (t2[0] ? (t1[0] ? " R" : "R") : ""), t2);
				}
			}

			// Канал з розносом -- TX у рядку інфо, якщо влазить (у VFO TX -- у рядку стану)
			if ((s_screen == EFIR_SCREEN_CHANNEL) && (tx != rx) && (s_txSecs < 0))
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

		printLeft(0, DISPLAY_SIZE_X, EFIR_Y_INFO, info, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
	}

lower:
	drawZoneLine();

	if (s_txSecs >= 0)
	{
		drawTxRing();
	}

	s_inFull = true;
	efirDrawLower();   // рядок стану і S-метр / MIC (без окремого рендеру)
	s_inFull = false;

	displayThemeResetToDefault();
}

// ---------------------------------------------------------------- шапка інших екранів (uiUtilities.c малює смугу, фішки й годинник)

// Фішка заряду правим краєм до right, ліворуч від неї -- конверти непрочитаних (envelopes): шапка «Подвійного прийому», низ спектра. Повертає ліву межу.
int16_t efirHeaderRightChips(int16_t right, int16_t y, int16_t h, bool envelopes)
{
	right = (int16_t)(batteryChip(right, y, h) - 1);
	if (envelopes)
	{
		right = (int16_t)(envelopeChips(right, y, h) - 1);
	}
	displayThemeResetToDefault();
	return right;
}

#if defined(DUAL_CHANNEL_ENABLED)
// ---------------------------------------------------------------- «Подвійний прийом» (Dual Watch) у стилі «Ефіру» (його вибір, 2026-12-23)
// Дві картки без рамок, між ними -- одна лінія. Рядки (від верху картки y): 1 -- стрілка обраної, назва, фішка режиму (8x16, y+1);
// 2 -- абонент / контакт / частота FM ліворуч, коротка частота або відстань праворуч (8x16, y+18); 3 -- TG, TS, CC або тони ліворуч,
// потужність і фішка замка праворуч (8x16, y+34); 4 -- тонкий S-метр картки, де чути (2 px, y+50).

// Рядок 3: частини по черзі, поки влазять (TG > TS > CC); перша, що не влазить і сама, -- обрізається
static void dwJoinParts(char *out, size_t size, const char *const *parts, int n, int maxChars)
{
	size_t len = 0;

	out[0] = 0;
	for (int i = 0; i < n; i++)
	{
		size_t pl;

		if ((parts[i] == NULL) || (parts[i][0] == 0))
		{
			continue;
		}
		pl = strlen(parts[i]);
		if ((len + ((len != 0) ? 1U : 0U) + pl) > (size_t)maxChars)
		{
			if (len == 0)
			{
				snprintf(out, size, "%.*s", maxChars, parts[i]);
			}
			break;
		}
		len += (size_t)snprintf((out + len), (size - len), "%s%s", ((len != 0) ? " " : ""), parts[i]);
	}
}

int16_t efirDwCard(int16_t y, const efirDwCard_t *c)
{
	int16_t right = DISPLAY_SIZE_X;
	int16_t r2x = -1;
	char l3[EFIR_TEXT_LEN];

	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, y, DISPLAY_SIZE_X, EFIR_DW_CARD_H, true);

	// Рядок 1
	if (c->selected)
	{
		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		displayFillTriangle(1, (y + EFIR_DW_ROW1_DY + 1), 1, (y + EFIR_DW_ROW1_DY + 13), 7, (y + EFIR_DW_ROW1_DY + 7), true);
	}
	if ((c->mode != NULL) && (c->mode[0] != 0))
	{
		right = (int16_t)(textChip(right, (y + EFIR_DW_ROW1_DY), (c->hearing ? THEME_ITEM_FG_RSSI_BAR : THEME_ITEM_FG_CHANNEL_CONTACT), c->mode, true) - 2);
	}
	displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
	printLeft(EFIR_DW_NAME_X, right, (y + EFIR_DW_ROW1_DY), c->name, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);

	// Рядок 2: ліва частина важливіша -- права лише коли обидві влазять з проміжком в один знак;
	// r2First (відстань до кореспондента) -- навпаки: обрізається кінець лівої (ім'я після позивного)
	{
		size_t ll = strlen(c->l2);
		size_t rl = ((c->r2 != NULL) ? strlen(c->r2) : 0U);
		int16_t l2Right = DISPLAY_SIZE_X;

		if ((rl != 0U) && (c->r2First || ((int)((ll + 1U + rl) * 8) <= c->r2Right)))
		{
			r2x = (int16_t)(c->r2Right - (int16_t)(rl * 8));
			l2Right = (int16_t)(r2x - 8);
			displayThemeApply(c->r2Key, THEME_ITEM_BG);
			displayPrintCore(r2x, (y + EFIR_DW_ROW2_DY), c->r2, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
		}
		displayThemeApply(c->l2Key, THEME_ITEM_BG);
		printLeft(0, l2Right, (y + EFIR_DW_ROW2_DY), c->l2, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
	}

	// Рядок 3: праворуч замок і потужність, ліворуч -- що влізе
	right = DISPLAY_SIZE_X;
	if (c->aes)
	{
		right = (int16_t)(iconChip(right, (y + EFIR_DW_ROW3_DY), FONT_SIZE_3_HEIGHT, THEME_ITEM_FG_CHANNEL_NAME, s_iconLock, (int)(sizeof(s_iconLock) / sizeof(s_iconLock[0])), NULL) - 2);
	}
	if ((c->power != NULL) && (c->power[0] != 0))
	{
		right = (int16_t)(right - (int16_t)(strlen(c->power) * 8));
		displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
		displayPrintCore(right, (y + EFIR_DW_ROW3_DY), c->power, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
		right = (int16_t)(right - 8);
	}
	dwJoinParts(l3, sizeof(l3), c->l3, 3, (right / 8));
	displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
	displayPrintCore(0, (y + EFIR_DW_ROW3_DY), l3, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);

	displayThemeResetToDefault();
	return r2x;
}

// S-метр картки, де чути: тонка смуга на всю ширину (понад S9 -- кольором «S9+»); active == false -- лише стерти
void efirDwMeter(int16_t y, bool active)
{
	int16_t my = (int16_t)(y + EFIR_DW_METER_DY);

	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, my, DISPLAY_SIZE_X, EFIR_DW_METER_H, true);
	if (active)
	{
		int dbm = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);
		int w = (DISPLAY_SIZE_X - 2);
		int pos = CLAMP(uiUtilitySmeterPos(dbm, w), 0, w);
		int s9 = uiUtilitySmeterPos(SMETER_S9, w);

		if (pos > 0)
		{
			displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG);
			displayFillRect(1, my, (int16_t)MIN(pos, s9), EFIR_DW_METER_H, false);
		}
		if (pos > s9)
		{
			displayThemeApply(THEME_ITEM_FG_RSSI_BAR_S9P, THEME_ITEM_BG);
			displayFillRect((int16_t)(1 + s9), my, (int16_t)(pos - s9), EFIR_DW_METER_H, false);
		}
	}
	displayThemeResetToDefault();
}

// Лінія між картками
void efirDwSeparator(void)
{
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawFastHLine(0, EFIR_DW_SEP_Y, DISPLAY_SIZE_X, true);
	displayThemeResetToDefault();
}
#endif // DUAL_CHANNEL_ENABLED

// ---------------------------------------------------------------- VFO: ввід частоти, межі скану, скан VFO (його вибір, 2026-12-23)
// Рядок A -- фішка VFO і заголовок; велике -- цифри 16x32; рядок інфо -- друга частота / межі зі стрілкою напрямку.
// Під час вводу S-метра й рядка стану нема (лише цифри); низ -- потужність і заряд, як на головному екрані.

void efirSetVfoExtra(const efirVfoExtra_t *x)
{
	if (x == NULL)
	{
		s_vfo.kind = EFIR_VFO_PLAIN;
		return;
	}
	s_vfo = *x;
	s_vfo.digits[sizeof(s_vfo.digits) - 1] = 0;
}

bool efirVfoScanChip(themeItem_t *key)
{
	if ((efirIsActive() == false) || (s_vfo.kind != EFIR_VFO_SCAN))
	{
		return false;
	}
	*key = (s_vfo.onSignal ? THEME_ITEM_FG_RSSI_BAR : THEME_ITEM_FG_CHANNEL_NAME);
	return true;
}

static bool vfoEntryKind(void)
{
	return ((s_vfo.kind == EFIR_VFO_FREQ_ENTRY) || (s_vfo.kind == EFIR_VFO_LIMITS_ENTRY));
}

// Цифри вводу: n знаків digits (решта -- «_»), крапка після третього; курсор -- риска під знаком index (блимає)
static void bigDigits(int16_t x, int16_t y, int from, int n, themeItem_t key, int cursor)
{
	char buf[12];
	int k = 0;
	int len = (int)strlen(s_vfo.digits);

	for (int i = 0; i < n; i++)
	{
		char ch = (((from + i) < len) ? s_vfo.digits[from + i] : '-');

		if (i == 3)
		{
			buf[k++] = '.';
		}
		buf[k++] = ((ch == '-') ? '_' : ch);
	}
	buf[k] = 0;
	displayThemeApply(key, THEME_ITEM_BG);
	displayPrintCore(x, y, buf, FONT_SIZE_4, TEXT_ALIGN_LEFT, false);

	if ((cursor >= 0) && (cursor < n) && (((ticksGetMillis() / 500U) & 1U) == 0U))
	{
		int16_t cx = (int16_t)(x + ((cursor + ((cursor >= 3) ? 1 : 0)) * 16));

		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		displayFillRect(cx, (int16_t)(y + FONT_SIZE_4_HEIGHT - 3), 15, 3, false);
	}
}

static void drawVfoExtra(uint32_t rx, uint32_t tx)
{
	char line[EFIR_TEXT_LEN];
	char f[16];
	const char *title = EFIR_VFO_SCAN_TITLE;

	if (s_vfo.kind == EFIR_VFO_FREQ_ENTRY)
	{
		title = (s_vfo.txEntry ? EFIR_VFO_TX_TITLE : EFIR_VFO_RX_TITLE);
	}
	else if (s_vfo.kind == EFIR_VFO_LIMITS_ENTRY)
	{
		title = EFIR_VFO_LIMITS_TITLE;
	}
	displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
	printLeft(18, DISPLAY_SIZE_X, EFIR_Y_A, title, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);

	switch (s_vfo.kind)
	{
		case EFIR_VFO_FREQ_ENTRY:
			bigDigits(0, EFIR_Y_HERO, 0, 8, (s_vfo.txEntry ? THEME_ITEM_FG_TX_FREQ : THEME_ITEM_FG_RX_FREQ), s_vfo.index);
			fmtFreq(f, sizeof(f), (s_vfo.txEntry ? rx : tx), 5);
			snprintf(line, sizeof(line), "%s %s", (s_vfo.txEntry ? "RX" : "TX"), f);
			displayThemeApply((s_vfo.txEntry ? THEME_ITEM_FG_RX_FREQ : THEME_ITEM_FG_TX_FREQ), THEME_ITEM_BG);
			printLeft(0, DISPLAY_SIZE_X, EFIR_Y_INFO, line, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
			break;

		case EFIR_VFO_LIMITS_ENTRY:
			displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
			displayPrintCore(0, (EFIR_Y_LIM_LO + 8), EFIR_VFO_FROM, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
			displayPrintCore(0, (EFIR_Y_LIM_HI + 8), EFIR_VFO_TO, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
			bigDigits(EFIR_LIM_X, EFIR_Y_LIM_LO, 0, 6, THEME_ITEM_FG_RX_FREQ, ((s_vfo.index < 6) ? s_vfo.index : -1));
			bigDigits(EFIR_LIM_X, EFIR_Y_LIM_HI, 6, 6, THEME_ITEM_FG_RX_FREQ, ((s_vfo.index >= 6) ? (s_vfo.index - 6) : -1));
			break;

		default:   // EFIR_VFO_SCAN
		{
			int16_t x;

			fmtFreq(line, sizeof(line), rx, 5);
			displayThemeApply((s_vfo.onSignal ? THEME_ITEM_FG_RSSI_BAR : THEME_ITEM_FG_RX_FREQ), THEME_ITEM_BG);
			printHero(line, false);

			snprintf(f, sizeof(f), "%u.%03u", (unsigned)(s_vfo.lo / 100000U), (unsigned)((s_vfo.lo % 100000U) / 100U));
			displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
			displayPrintCore(0, EFIR_Y_INFO, f, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
			x = (int16_t)((strlen(f) * 8) + 4);
			displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
			if (s_vfo.up)
			{
				displayFillTriangle(x, (EFIR_Y_INFO + 3), x, (EFIR_Y_INFO + 13), (int16_t)(x + 6), (EFIR_Y_INFO + 8), true);
			}
			else
			{
				displayFillTriangle((int16_t)(x + 6), (EFIR_Y_INFO + 3), (int16_t)(x + 6), (EFIR_Y_INFO + 13), x, (EFIR_Y_INFO + 8), true);
			}
			snprintf(f, sizeof(f), "%u.%03u", (unsigned)(s_vfo.hi / 100000U), (unsigned)((s_vfo.hi % 100000U) / 100U));
			displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
			displayPrintCore((int16_t)(x + 11), EFIR_Y_INFO, f, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
			break;
		}
	}
}

// Маяк APRS (разовий SK1+3 або ручний): тік каналу/VFO на час маяка повертається зарані, тож шапку з червоною фішкою «APRS»
// перемальовуємо тут -- щойно маяк почався і щойно закінчився.
void efirBeaconHeaderTick(void)
{
	static bool shown = false;
	bool tx = aprsBeaconingIsTransmitting();

	if (tx != shown)
	{
		shown = tx;
		if (efirIsActive())
		{
			uiUtilityRedrawHeaderOnly(false, false, false);
		}
	}
}

#endif // EFIR_ENABLED
