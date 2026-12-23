/*
 * «Ефір» -- другий вигляд головного екрана каналу й VFO (форк, 2026-12-22). Опис -- у uiEfir.h.
 *
 * Розкладка «після» з розбору читабельності (main-ui/READABILITY.md, main-read-*.png, ряд 2 -- шрифти прошивки).
 * Графіка за 60 с немає; рядок стану -- 8x16; дрібних рядків два (цифри шкали і зона). y, екран 160x128:
 *   0..13    шапка -- стокова, без змін (uiUtilityRenderHeader); конверти «A/D ✉ N» переїжджають у рядок зони
 *   16..31   рядок A (8x16), притиснутий уліво: назва каналу (інверсно на реверсі); VFO -- «[A]» і контакт;
 *            під час виклику -- TG (інверсно, якщо TG/TS/CC не наші) або «Приватний виклик»
 *   32..63   герой (16x32, лише латиниця і до 10 знаків; інакше 8x16 на y=40): TG/контакт (DMR), частота RX (FM, VFO), позивний (виклик)
 *   64..79   рядок інфо (8x16): «TG9 438.10000» (DMR) / тони (FM) / ім'я (виклик)
 *   81..96   рядок стану (8x16): годинник + «UW5EHB 1хв» (востаннє), динамік + «0:06» (чути), «TX частота» (VFO з розносом),
 *            хвіст TA (виклик), «SQL 45%» (FM, ще не відкривався)
 *   99..107  S-метр на всю ширину: рамка 9 px, смуга 5 px; FM -- червона мітка порогу SQL на смузі
 *   108..109 поділки, 110..117 цифри «1 3 5 7 9» і дБм
 *   120..127 рядок зони (6x8) і конверти непрочитаних справа
 * Замок AES (y=14..22, x=147..156) -- на стоковому місці; рядок A тоді коротший (до x=144).
 *
 * Мітка SQL: шумодав рації відкривається за ШУМОМ (trx.c, trxRxNoise < поріг), а не за рівнем у дБм, тож точного місця на шкалі дБм
 * немає. Мітка ставиться на найслабший сигнал, на якому шумодав на цій частоті відкривався, і з'являється після першого відкриття.
 *
 * Передача (той самий екран): кільце TOT із секундами праворуч від героя, «TX частота» (DMR) / «TX m:ss» (FM, скільки вже) червоним,
 * смуга MIC на місці S-метра. Рядок тонів FM: «T..» і «R..» окремо; без тонів -- порожній.
 */
#include "user_interface/uiEfir.h"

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
#define EFIR_ICON_W       9
#define EFIR_ICON_TEXT_X  12

#define EFIR_TEXT_LEN     52
#define EFIR_NAME_LEN     20   // назва каналу: 16 знаків + запас
#define EFIR_ZONE_LEN     32   // рядок зони 6x8: 26 знаків
#define EFIR_TAIL_LEN     40
// Кільце TOT на передачі: велике, щоб число не тулилось до кола (його вибір, 2026-12-23)
#define EFIR_RING_CX      137
#define EFIR_RING_CY      54
#define EFIR_RING_R       22
#define EFIR_RING_T       3
#define EFIR_HERO_TX_W    (EFIR_RING_CX - EFIR_RING_R - 2)                    // герой на передачі -- до кільця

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

bool efirEnabled(void)
{
	return settingsIsOptionBitSet(BIT_EFIR_SCREEN);
}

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
	s_details = (uiDataGlobal.displayChannelSettings && (txSecs < 0));   // SK1 утримано: деталі каналу
	s_vfoTxSel = vfoTxSelected;
	s_txSecs = txSecs;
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
		efirBegin(s_screen, true, s_vfoTxSel, -1);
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

// Великий рядок: 16x32, якщо латиниця і до 10 знаків, інакше 8x16 посередині тієї самої смуги
static void printHero(const char *str, bool frame)
{
	int len = (int)strlen(str);
	int16_t w = ((s_txSecs >= 0) ? EFIR_HERO_TX_W : DISPLAY_SIZE_X);   // на передачі праворуч -- кільце TOT

	if ((len > 0) && (len <= (w / 16)) && isAsciiOnly(str))
	{
		printLeft(0, w, EFIR_Y_HERO, str, FONT_SIZE_4, 16, FONT_SIZE_4_HEIGHT, false);
	}
	else
	{
		printLeft(0, w, EFIR_Y_HERO_SMALL, str, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
	}

	if (frame)
	{
		displayDrawRect(0, EFIR_Y_HERO, w, FONT_SIZE_4_HEIGHT, true);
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
	if (len <= 3)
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
static int16_t iconChip(int16_t right, int16_t y, themeItem_t key, const char *const *rows, int nRows, const char *num)
{
	int iconW = (int)strlen(rows[0]);
	int16_t w = (int16_t)(2 + iconW + ((num != NULL) ? (1 + ((int)strlen(num) * 8)) : 0) + 2);
	int16_t x = (int16_t)(right - w);
	int16_t iy = (int16_t)(y + ((FONT_SIZE_3_HEIGHT - nRows) / 2));

	displayThemeApply(key, THEME_ITEM_BG);
	displayFillRoundRect(x, y, w, FONT_SIZE_3_HEIGHT, 2, true);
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
		displayPrintCore((int16_t)(x + 2 + iconW + 1), y, num, FONT_SIZE_3, TEXT_ALIGN_LEFT, true);
	}
	return x;
}

// Конверти непрочитаних: SMS DMR -- кольором контакту (як фішка DMR), APRS -- білим (як фішка APRS)
static int16_t envelopeChips(int16_t right, int16_t y)
{
#if defined(DUAL_CHANNEL_ENABLED)   // uiUnreadCount() -- там же
	static const char kinds[2] = { 'D', 'A' };

	for (int k = 0; k < 2; k++)
	{
		unsigned n = uiUnreadCount(kinds[k]);

		if (n > 0U)
		{
			char num[4];

			snprintf(num, sizeof(num), "%u", ((n > 99U) ? 99U : n));
			right = (int16_t)(iconChip(right, y, ((kinds[k] == 'D') ? THEME_ITEM_FG_CHANNEL_CONTACT : THEME_ITEM_FG_ZONE_NAME),
					s_iconEnvelope, (int)(sizeof(s_iconEnvelope) / sizeof(s_iconEnvelope[0])), num) - 2);
		}
	}
#else
	(void)y;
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
static int16_t textChip(int16_t right, int16_t y, themeItem_t key, const char *t, bool filled)
{
	int16_t w = (int16_t)((strlen(t) * 8) + 3);
	int16_t x = (int16_t)(right - w);

	displayThemeApply(key, THEME_ITEM_BG);
	if (filled)
	{
		displayFillRoundRect(x, y, w, FONT_SIZE_3_HEIGHT, 2, true);
	}
	else
	{
		displayDrawRoundRect(x, y, w, FONT_SIZE_3_HEIGHT, 2, true);
	}
	displayPrintCore((int16_t)(x + 2), y, t, FONT_SIZE_3, TEXT_ALIGN_LEFT, filled);
	return x;
}

// Праворуч у рядку стану: замок AES (канал із шифруванням) і конверти непрочитаних. Повертає праву межу тексту стану.
static int16_t stateChips(void)
{
	int16_t right = DISPLAY_SIZE_X;

#if defined(ENABLE_AES)
	if (uiAesLockShown())
	{
		right = (int16_t)(iconChip(right, EFIR_Y_STATE, THEME_ITEM_FG_CHANNEL_NAME, s_iconLock, (int)(sizeof(s_iconLock) / sizeof(s_iconLock[0])), NULL) - 2);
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
	right = envelopeChips(right, EFIR_Y_STATE);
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
	else if ((s_screen == EFIR_SCREEN_VFO) && ((tx != rx) || s_vfoTxSel))
	{
		char t[16];

		fmtFreq(t, sizeof(t), tx, 5);                                  // VFO: частота TX (інверсно, коли цифри вводять TX)
		snprintf(line, sizeof(line), "TX %s", t);
		colour = THEME_ITEM_FG_TX_FREQ;
		inverted = s_vfoTxSel;
	}
	else if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
		if ((uiDataGlobal.lastHeardCount > 0) && (LinkHead != NULL))
		{
			char call[24];

			icon = iconClock;                                           // востаннє
			fmtAge(a, sizeof(a), (now - LinkHead->time));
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
	char bat[8];
	themeItem_t batKey;
	bool batBlinkOff;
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

	batteryText(bat, sizeof(bat), &batKey, &batBlinkOff);
	snprintf(pwr, sizeof(pwr), "%s%s", UI_SAFE_STR(getPowerLevel(powerLevel)), UI_SAFE_STR(getPowerLevelUnit(powerLevel)));

	// Усе шрифтом 8x16, як назва зони
	w = (int16_t)((strlen(bat) * 8) + 3);
	x = (int16_t)(x - w);
	displayThemeApply(batKey, THEME_ITEM_BG);
	if (batBlinkOff)
	{
		displayDrawRoundRect(x, EFIR_Y_ZONE, w, FONT_SIZE_3_HEIGHT, 2, true);
	}
	else
	{
		displayFillRoundRect(x, EFIR_Y_ZONE, w, FONT_SIZE_3_HEIGHT, 2, true);
	}
	displayPrintCore((int16_t)(x + 2), EFIR_Y_ZONE, bat, FONT_SIZE_3, TEXT_ALIGN_LEFT, (batBlinkOff == false));
	x = (int16_t)(x - 2);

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
		// лише назва зони (номер каналу -- фішкою в рядку A)
		snprintf(zb, sizeof(zb), "%s", name);
		displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
		printLeft(0, x, EFIR_Y_ZONE, zb, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
	}
	displayThemeResetToDefault();
}

bool efirShowPower(void)
{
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
	if ((s_txSecs >= 0) && ((EFIR_RING_CY - EFIR_RING_R) < (EFIR_Y_A + FONT_SIZE_3_HEIGHT - 1)))
	{
		aRight = (int16_t)(EFIR_RING_CX - EFIR_RING_R - 2);   // велике кільце заходить на рядок A
	}

	info[0] = 0;
	hero[0] = 0;

	if (qso)
	{
		bool pc = ((LinkHead->talkGroupOrPcId >> 24) == PC_CALL_FLAG);
		char rest[EFIR_TEXT_LEN];

		// Рядок A: група (інверсно, якщо TG/TS/CC не наші) або «Приватний виклик»
		displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
		printLeft(0, aRight, EFIR_Y_A, (pc ? currentLanguage->private_call : s_contact), FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, (pc || s_contactInv));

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

		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		printLeft(0, DISPLAY_SIZE_X, EFIR_Y_INFO, info, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
	}
	else
	{
		// Рядок A: назва каналу (інверсно на реверсі) / VFO -- «[A]» і контакт (DMR)
		if (s_screen == EFIR_SCREEN_VFO)
		{
			char letter[2] = { (char)('A' + nonVolatileSettings.currentVFONumber), 0 };

			displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
			displayFillRoundRect(0, EFIR_Y_A, 13, FONT_SIZE_3_HEIGHT, 3, true);
			displayPrintCore(3, EFIR_Y_A, letter, FONT_SIZE_3, TEXT_ALIGN_LEFT, true);
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
			printLeft(18, aRight, EFIR_Y_A, (digital ? s_contact : "VFO"), FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, false);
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
				if (num[0])
				{
					bool skip = (num[0] == '^');   // канал пропускається скануванням -- фішка контуром
					const char *n = (skip ? (num + 1) : num);
					int16_t w = (int16_t)((strlen(n) * 8) + 3);

					ax = (int16_t)(textChip(w, EFIR_Y_A, THEME_ITEM_FG_CHANNEL_NAME, n, (skip == false)) + w + 3);
				}
				displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
				printLeft(ax, aRight, EFIR_Y_A, s_channel, FONT_SIZE_3, 8, FONT_SIZE_3_HEIGHT, s_channelInv);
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
