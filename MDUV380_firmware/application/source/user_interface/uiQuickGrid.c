/*
 * uiQuickGrid.c -- R149-QUICKGRID: швидке меню плитками 3x3 (утримання зеленої на екрані каналу / VFO).
 *
 * На плитках -- лише те, що не має своєї клавіші й не видно на головному екрані:
 *   1 DMR фільтр / Фільтр FM           2 TS фільтр (DMR) / CTCSS/DCS передачі (FM)     3 Скан CC (DMR) / Скан тонів (FM, VFO і канал)
 *   4 Канал -> VFO / Новий канал (VFO) 5 Маяк APRS (канал) / Tx <-> Rx (VFO)           6 Talkaround (канал) / Rx -> Tx (VFO)
 *   7 VOX                              8 Яскравість                                    9 Тема День/Ніч
 *   0 -- решта старого швидкого меню (список): канал -- «VFO --> Канал», «Видалити канал», «Вийняти з зони»; VFO -- «Tx --> Rx», «TX за RX».
 *
 * Цифра вибирає плитку; валкодер (KEY_RIGHT/KEY_LEFT) і ▲▼ змінюють значення вибраної плитки одразу (фільтри -- у налаштуваннях, як у списку;
 * субтон, VOX -- у робочій копії каналу до перемикання каналу, у VFO -- з VFO). Зелена (або та сама цифра ще раз) на плитці-дії виконує її
 * («У VFO», «Новий канал», маяк APRS, «Tx <-> Rx», «Rx -> Tx», скан тонів у FM), на інших -- закриває меню; червона закриває.
 * SK2 + цифра на будь-якій плитці призначає цю цифру швидкою клавішею плитки: зелена -- дія плитки (або меню, відкрите на цій плитці),
 * ◄ / ► -- крок значення з карткою «назва: значення». Зберігається меню екрана й «пункт» 22 + плитка (поза пунктами списку), див. uiQuickGridQuickKey().
 * Голос: як у стоковому списку -- «Швидке меню» при відкритті, назва й значення плитки при виборі та зміні.
 * Значення на плитках перемальовуються щосекунди, поки меню відкрите.
 * Скан тонів на каналі FM: знайдений тон живе лише в буфері каналу (до перемикання каналу), у кодплаг не пишеться.
 * Відкриття з екрана каналу спершу зупиняє сканування й чергування подвійного прийому -- як стоковий список (uiChannelModeStopScanning).
 * Перемальовування екрана каналу/VFO на час меню придушено (uiChannelModeUpdateScreen / uiVFOModeUpdateScreen).
 *
 * Лише під QUICK_GRID_ENABLED (ENABLE_QUICK_GRID + українська + UV380); без прапорця файл порожній.
 */
#include "user_interface/quick_grid.h"   /* лише він -- до #if: без прапорця файл порожній */

#if defined(QUICK_GRID_ENABLED)

#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/menu_grid.h"
#include "functions/settings.h"
#include "functions/trx.h"
#include "functions/codeplug.h"
#include "functions/sound.h"
#include "functions/ticks.h"
#include "functions/channelVox.h"
#include "functions/voicePrompts.h"
#include "hardware/HR-C6000.h"
#if defined(APRS_RX)
#include "functions/aprs_mode.h"
#endif
#include "interfaces/gpio.h"
#if defined(DUAL_CHANNEL_ENABLED) || defined(ENABLE_DUAL_CHANNEL)
#include "functions/dual_channel.h"
#endif
#include "utils.h"
#include <stdio.h>
#include <string.h>
#include "user_interface/languages/quickgrid_ua.h"
#include "user_interface/quickgrid_icons.h"
#if defined(YSF_ENABLED)
/* Плитка «Режим» (2026-12-25, його рішення: швидке перемикання FM/DMR/YSF плиткою; у плитках -- те, що стосується всіх режимів).
 * Стає на місце «Скан CC/тонів»; скан CC і скан тонів -- у «0 Інші» (його рішення: функції не прибирати, а переносити туди). */
#define QG_MODE_TILE
#include "functions/ysf.h"
#include "user_interface/languages/ysf_ua.h"   /* YSF_DGID_ALL: «Усі» на плитці DG-ID RX */
#define QG_ICON_MODE   QG_ICON_COUNT    /* свій значок (не в quickgrid_icons.h: та таблиця спільна з типовою збіркою) */
static const uint8_t qgIconMode[QG_ICON_BYTES] = {
	0x00, 0x00, 0xFF, 0xFF, 0xE1, 0x87, 0xE1, 0x87, 0xE1, 0x87, 0xE1, 0x87, 0xFF, 0xFF, 0x00, 0x00,
	0x00, 0x00, 0x08, 0x10, 0x0C, 0x30, 0xFE, 0x7F, 0x0C, 0x30, 0x08, 0x10, 0x00, 0x00, 0x00, 0x00
};
/* Плитки DG-ID у YSF (його прохання 2026-12-26/27: «іконки відповідні», «погано читаються», «стрілки краще праворуч від написів DG»):
 * значок 32x16 -- великі жирні «DG» і товста стрілка праворуч, угору (передача) / донизу (прийом) */
#define QG_ICON_DGTX   (QG_ICON_COUNT + 1)
#define QG_ICON_DGRX   (QG_ICON_COUNT + 2)
#define QG_DG_ICON_W   32
static const uint8_t qgIconDg[2][(QG_DG_ICON_W / 8) * QG_ICON_SIZE] = {
	{
	  0x00, 0x00, 0x00, 0x00, 0x3F, 0xF8, 0x01, 0x06, 0x7F, 0xFC, 0x03, 0x0F, 0xE3, 0x1C, 0x83, 0x1F,
	  0xC3, 0x0C, 0xC0, 0x3F, 0xC3, 0x0C, 0xE0, 0x7F, 0xC3, 0x0C, 0xE0, 0x7F, 0xC3, 0xCC, 0x03, 0x0F,
	  0xC3, 0xCC, 0x03, 0x0F, 0xC3, 0x0C, 0x03, 0x0F, 0xC3, 0x0C, 0x03, 0x0F, 0xC3, 0x0C, 0x03, 0x0F,
	  0xE3, 0x9C, 0x03, 0x0F, 0x7F, 0xFC, 0x03, 0x0F, 0x3F, 0xF8, 0x01, 0x0F, 0x00, 0x00, 0x00, 0x00 },
	{
	  0x00, 0x00, 0x00, 0x00, 0x3F, 0xF8, 0x01, 0x0F, 0x7F, 0xFC, 0x03, 0x0F, 0xE3, 0x1C, 0x03, 0x0F,
	  0xC3, 0x0C, 0x00, 0x0F, 0xC3, 0x0C, 0x00, 0x0F, 0xC3, 0x0C, 0x00, 0x0F, 0xC3, 0xCC, 0x03, 0x0F,
	  0xC3, 0xCC, 0x03, 0x0F, 0xC3, 0x0C, 0xE3, 0x7F, 0xC3, 0x0C, 0xE3, 0x7F, 0xC3, 0x0C, 0xC3, 0x3F,
	  0xE3, 0x9C, 0x83, 0x1F, 0x7F, 0xFC, 0x03, 0x0F, 0x3F, 0xF8, 0x01, 0x06, 0x00, 0x00, 0x00, 0x00 }
};
#endif

#if defined(QG_MODE_TILE)
/* «Режим» (QG_T_SCAN) -- плитка 1, фільтр -- плитка 3 (його прохання 2026-12-25: «поміняй плитки 1 і 3 місцями»); колір іде з плиткою */
enum { QG_T_SCAN = 0, QG_T_TSF, QG_T_FILTER, QG_T_COPY, QG_T_SWAP, QG_T_TALK, QG_T_VOX, QG_T_BRIGHT, QG_T_THEME, QG_TILES };
#else
enum { QG_T_FILTER = 0, QG_T_TSF, QG_T_SCAN, QG_T_COPY, QG_T_SWAP, QG_T_TALK, QG_T_VOX, QG_T_BRIGHT, QG_T_THEME, QG_TILES };
#endif

#if defined(QG_MODE_TILE)
#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text"), noinline))   /* вибір значка -- за кодеком (запас до кодека) */
#endif
static void qgDrawIcon(int x, int y, uint8_t i)
{
	if ((i == QG_ICON_DGTX) || (i == QG_ICON_DGRX))
	{
		displayDrawXBitmap(x, y, qgIconDg[(i == QG_ICON_DGTX) ? 0 : 1], QG_DG_ICON_W, QG_ICON_SIZE, true);   // ширший: стрілка праворуч від «DG»
	}
	else
	{
		displayDrawXBitmap(x, y, ((i == QG_ICON_MODE) ? qgIconMode : qgIcons[i]), QG_ICON_SIZE, QG_ICON_SIZE, true);
	}
}
#else
#endif

/* Геометрія (екран 160x128), у стилі плиток головного меню: статус-рядок 0..15; три ряди кольорових плиток 48x28 (крок 32 по вертикалі,
 * проміжок 5 -- місце для рамки вибраної); на плитці білий значок 16x16, цифра клавіші й значення; унизу -- назва вибраної плитки й «0 Інші». */
#define QG_TILE_W      48
#define QG_TILE_H      28
#define QG_GAP         5
#define QG_LEFT        3
#define QG_TOP         20
#define QG_STEP_Y      32
#define QG_RADIUS      4
#define QG_FRAME       3      /* рамка вибраної плитки: кольором тексту теми, як у головному меню */
#define QG_NAME_Y      118
#define QG_REST_Y      119
#define QG_RGB_TEXT    0xFFFFFFU
#define QG_RGB_NA      0x30343CU   /* сіра плитка (дія недоступна): темна заливка без обвідки (обвідка нагадувала рамку вибору), світліша за нічний фон */
#define QG_RGB_NA_ICON 0x9098A0U   /* значок і цифра на сірій плитці -- приглушені */
#define QG_RGB_NA_TEXT 0xFFC040U   /* причина на сірій плитці -- жовта, найпомітніше на плитці */
#define QG_RGB_HINT    0x7A8590U   /* «0 Інші» */
#define QG_RGB_DGTX    0xC80000U   /* YSF: плитка 2 DG-ID TX -- червона, плитка 3 DG-ID RX -- зелена (його прохання 2026-12-27) */
#define QG_RGB_DGRX    0x007A1CU

/* Колір плитки за місцем (1..9). Дисплей рації сильно висвітлює середні тони (фото власника: 0x1D4ED8 виглядав блакитним), тому -- чисті
 * насичені кольори: другорядні складові 0, головна не вище ~0xC0. На рації вони світлішають до яскравих, а білий текст лишається контрастним. */
#if defined(QG_MODE_TILE)
static const uint32_t QG_TILE_RGB[QG_TILES] = { 0x6800B8U, 0x0034C8U, 0xB83000U, 0x004E44U, 0x005C18U, 0xB80010U, 0xA80060U, 0x2C18B0U, 0x703000U };
#else
static const uint32_t QG_TILE_RGB[QG_TILES] = { 0xB83000U, 0x0034C8U, 0x6800B8U, 0x004E44U, 0x005C18U, 0xB80010U, 0xA80060U, 0x2C18B0U, 0x703000U };
#endif

static bool    qgFromVfo;
static uint8_t qgSel;          /* вибрана плитка; зберігається між відкриттями */
static char    qgSetKey;       /* SK2 + цифра: цифра, яку призначаємо швидкою клавішею ('0'..'9'); 0 -- не призначаємо */

static void qgDraw(void);

void uiQuickGridOpen(bool fromVfo)
{
	qgFromVfo = fromVfo;
	qgSetKey = 0;
	menuSystemPushNewMenu(MENU_QUICK_GRID);
}

/* Закрити плитки: назад на екран каналу/VFO. Якщо дія прийшла швидкою клавішею з головного екрана (плиток нема) -- нічого. */
static void qgClose(void)
{
	qgSetKey = 0;
	if (menuSystemGetCurrentMenuNumber() == MENU_QUICK_GRID)
	{
		menuSystemPopPreviousMenu();
	}
}

/* Іде разовий маяк APRS (плитка 5, SK1+3 чи швидка клавіша): рація на частоті APRS із каналом режиму. */
static bool qgBeaconBusy(void)
{
#if defined(APRS_RX)
	return aprsModeBeaconOnceBusy();
#else
	return false;
#endif
}

static bool qgIsDigital(void)
{
	return (currentChannelData->chMode == RADIO_MODE_DIGITAL);
}

#if defined(QG_MODE_TILE)
static bool qgIsYsf(void)
{
	return ysfIsCurrent();
}

/* Режим плитки: 0 FM, 1 DMR, 2 YSF */
static int qgModeNow(void)
{
	return (qgIsDigital() == false) ? 0 : (qgIsYsf() ? 2 : 1);
}

static const char *qgModeName(int m)
{
	static const char *const N[3] = { "FM", "DMR", "YSF" };

	return N[m % 3];
}

static void qgModeStep(int dir)
{
	ysfModeStep(qgFromVfo, dir);   /* спільне з SK2 + * (його прохання: продублювати) */
}
#endif

/* Канал на екрані -- VFO у подвійному прийомі (картка B або A): дії, що мають сенс лише для каналу кодплага, недоступні (як у старому списку). */
static bool qgDualOnVfo(void)
{
#if defined(DUAL_CHANNEL_ENABLED)
	return ((qgFromVfo == false) && uiChannelModeQgDualOnVfo());
#else
	return false;
#endif
}

static void qgVfoDirty(void)
{
	if (qgFromVfo)
	{
		settingsSetVFODirty();
	}
}

#if defined(QG_MODE_TILE)
/* YSF (його прохання 2026-12-26): плитка 2 -- DG-ID TX, плитка 3 -- DG-ID RX (0 -- усі). Фільтри DMR/FM і TS у YSF не діють, тож ці плитки були сірі.
 * Значення 0..99 по колу (з 0 униз -- одразу 99); як і інші плитки, на каналі діє до переходу на інший канал, у VFO -- зберігається.
 * Код рідкий -- за кодеком (запас до кодека). */
#if defined(STM32F405xx)
#define QG_YSF_FAR __attribute__((section(".sfr_test_text"), noinline))
#else
#define QG_YSF_FAR
#endif

static QG_YSF_FAR void qgYsfTileText(int t, const char **label, char *val, size_t cap)
{
	uint8_t dg = (t == QG_T_TSF) ? ysfChannelDgTx(currentChannelData) : ysfChannelDgRx(currentChannelData);

	*label = (t == QG_T_TSF) ? QG_DGID_TX : QG_DGID_RX;
	if ((t != QG_T_TSF) && (dg == 0U))
	{
		snprintf(val, cap, "%s", YSF_DGID_ALL);
	}
	else
	{
		snprintf(val, cap, "%u", (unsigned)dg);
	}
}

static QG_YSF_FAR bool qgYsfChange(int t, int dir)
{
	uint8_t v = (t == QG_T_TSF) ? ysfChannelDgTx(currentChannelData) : ysfChannelDgRx(currentChannelData);

	v = (uint8_t)((dir > 0) ? ((v >= YSF_DGID_MAX) ? 0U : (v + 1U)) : ((v == 0U) ? YSF_DGID_MAX : (v - 1U)));
	if (t == QG_T_TSF)
	{
		ysfChannelSetDgTx(currentChannelData, v);
	}
	else
	{
		ysfChannelSetDgRx(currentChannelData, v);
	}
	qgVfoDirty();
	return true;
}

static QG_YSF_FAR void qgYsfAnnounce(int t)
{
	char num[8];

	snprintf(num, sizeof(num), "%u", (unsigned)((t == QG_T_TSF) ? ysfChannelDgTx(currentChannelData) : ysfChannelDgRx(currentChannelData)));
	voicePromptsAppendString((t == QG_T_TSF) ? "DG ID TX" : "DG ID RX");
	voicePromptsAppendString(num);
}
#endif

/* Субтон передачі: CTCSS -> DCS -> DCS інв. (як у «Деталях каналу», без кільця); від «Немає» вгору -- перший CTCSS, з першого CTCSS вниз -- «Немає».
 * Якщо прийом мав той самий тон (режим «тон на прийом і передачу»), прийом іде слідом. */
static void qgToneStep(int dir)
{
	uint16_t oldTx = currentChannelData->txTone;
	CodeplugCSSTypes_t type = codeplugGetCSSType(oldTx);
	uint16_t tone = oldTx;

	if (type == CSS_TYPE_NONE)
	{
		if (dir < 0)
		{
			return;
		}
		tone = TRX_CTCSSTones[0];
	}
	else
	{
		uint8_t index = cssGetToneIndex(oldTx, type);

		if (dir > 0)
		{
			cssIncrement(&tone, &index, 1, &type, false, false);
		}
		else if ((type == CSS_TYPE_CTCSS) && (index == 0))
		{
			tone = CODEPLUG_CSS_TONE_NONE;
		}
		else
		{
			cssDecrement(&tone, &index, 1, &type, false, false);
		}
	}

	currentChannelData->txTone = tone;
	if ((oldTx != CODEPLUG_CSS_TONE_NONE) && (currentChannelData->rxTone == oldTx))
	{
		currentChannelData->rxTone = tone;
		trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
	}
	qgVfoDirty();
}

/* Фільтри -- ті самі налаштування й застосування, що в старому списку (гілка зеленої), але одразу. */
static void qgFilterDmrApply(bool ccts)
{
	if (qgIsDigital())
	{
		HRC6000InitDigitalDmrRx();
		if (ccts)
		{
			HRC6000ResyncTimeSlot();
		}
		audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
	}
}

/* FM: Немає / Тон; DMR: Немає / TG / Ct / TGL -- без кільця, як ручка в списку. false -- межа. */
static bool qgFilterStep(int dir)
{
	if (qgIsDigital())
	{
		int v = nonVolatileSettings.dmrDestinationFilter + dir;

		if ((v < DMR_DESTINATION_FILTER_NONE) || (v > (NUM_DMR_DESTINATION_FILTER_LEVELS - 1)))
		{
			return false;
		}
		settingsSet(nonVolatileSettings.dmrDestinationFilter, (uint8_t)v);
		qgFilterDmrApply(false);
	}
	else
	{
		int v = nonVolatileSettings.analogFilterLevel + dir;

		if ((v < ANALOG_FILTER_NONE) || (v > (NUM_ANALOG_FILTER_LEVELS - 1)))
		{
			return false;
		}
		settingsSet(nonVolatileSettings.analogFilterLevel, (uint8_t)v);
		trxSetAnalogFilterLevel(nonVolatileSettings.analogFilterLevel);
	}
	return true;
}

/* TS фільтр / Скан CC (DMR): прапорець у dmrCcTsFilter; дві позиції -- будь-який напрям ручки перемикає. */
static void qgCcTsToggle(uint8_t pattern)
{
	settingsSet(nonVolatileSettings.dmrCcTsFilter, (uint8_t)(nonVolatileSettings.dmrCcTsFilter ^ pattern));
	qgFilterDmrApply(true);
}

/* Чому рація не передаватиме на поточному каналі/VFO (NULL -- передавати може). Ті самі умови, що у voxIsEnabled() і гейті
 * uiTxScreen: «Заборона TX» в опціях, канал «Тільки RX», частота TX поза діапазоном при обмеженні діапазону (checkBand).
 * Дистанційне блокування (RCTL) не потрібне: заблокована рація гасить екран і ковтає клавіші -- плиток не видно. */
static const char *qgTxBlockedWhy(bool checkBand)
{
	if (settingsIsOptionBitSet(BIT_TX_INHIBIT))
	{
		return QG_WHY_TXINH;
	}
	if (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY) != 0)
	{
		return QG_WHY_RXONLY;
	}
	if (checkBand && (nonVolatileSettings.txFreqLimited != BAND_LIMITS_NONE) && (trxCheckFrequencyInAmateurBand(currentChannelData->txFreq) == false)
#if defined(PLATFORM_MD9600)
			&& (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_OUT_OF_BAND) == 0)
#endif
			)
	{
		return QG_WHY_BAND;
	}
	return NULL;
}

static bool qgTalkaroundAvailable(void)
{
	return ((qgFromVfo == false) && (currentChannelData->txFreq != currentChannelData->rxFreq) && (qgDualOnVfo() == false) && (qgTxBlockedWhy(false) == NULL));
}

/* Пункт «Без репітера» старого меню: прапорець uiDataGlobal.talkaround; взаємовиключний з реверсом репітера. */
static void qgTalkaroundToggle(void)
{
	uiDataGlobal.talkaround = !uiDataGlobal.talkaround;
	if (uiDataGlobal.reverseRepeaterChannel && uiDataGlobal.talkaround)
	{
		uiDataGlobal.reverseRepeaterChannel = false;
	}
}

static bool qgVoxAvailable(void)
{
#if defined(ENABLE_AES)
	return ((nonVolatileSettings.voxThreshold != 0) && (qgTxBlockedWhy(true) == NULL) && channelVoxIsAllowed(qgIsDigital(), currentChannelData->aprsConfigIndex));
#else
	return ((nonVolatileSettings.voxThreshold != 0) && (qgTxBlockedWhy(true) == NULL));
#endif
}

static void qgVoxToggle(void)
{
	codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_VOX, !(codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_VOX)));
	qgVfoDirty();
}

/* Підсвітка поточного режиму (день/ніч), крок як у «Опціях дисплея»; поріг «вимкненої» підсвітки лишається нижче. */
static void qgBrightStep(int dir)
{
	int idx = DAYTIME_CURRENT;
	int v = nonVolatileSettings.displayBacklightPercentage[idx];

	if (dir > 0)
	{
		v += ((v < 10) ? 1 : 10);
	}
	else
	{
		v -= ((v <= 10) ? 1 : 10);
	}
	v = CLAMP(v, BACKLIGHT_MIN_USABLE_VALUE, 100);
	settingsSet(nonVolatileSettings.displayBacklightPercentage[idx], (int8_t)v);

	if (nonVolatileSettings.displayBacklightPercentageOff >= v)
	{
		settingsSet(nonVolatileSettings.displayBacklightPercentageOff, (int8_t)(v - 1));
	}
	displayLightTrigger(true);
}

/* Обидві частоти однакові -- «Симпл»: зсуву немає, Talkaround / Tx <-> Rx / Rx -> Tx нема чого робити. */
static bool qgSimplex(void)
{
	return (currentChannelData->txFreq == currentChannelData->rxFreq);
}

/* Скан тонів: лише FM; на каналі -- не на картці VFO подвійного прийому й не при ввімкненому подвійному прийомі
 * (чергування перемикає канали й зупинило б скан). */
static bool qgToneScanAvailable(void)
{
	if (qgIsDigital())
	{
		return false;
	}
#if defined(DUAL_CHANNEL_ENABLED)
	if ((qgFromVfo == false) && (qgDualOnVfo() || dcIsEnabled()))
	{
		return false;
	}
#endif
	return true;
}

/* Зсув TX від RX (одиниці частоти -- 10 Гц): «-600k», «+12.5k», «-7600k», «+12.5M», «+290M». */
static void qgFormatOffset(char *val, size_t cap)
{
	int32_t d = (int32_t)currentChannelData->txFreq - (int32_t)currentChannelData->rxFreq;
	char sign = ((d < 0) ? '-' : '+');
	uint32_t a = (uint32_t)((d < 0) ? -d : d);

	if (a < 1000000U)          /* менше 10 МГц -- у кГц */
	{
		uint32_t khz = a / 100U;
		uint32_t tenth = (a % 100U) / 10U;

		if ((tenth != 0) && (khz < 1000U))
		{
			snprintf(val, cap, "%c%u.%uk", sign, (unsigned)khz, (unsigned)tenth);
		}
		else
		{
			snprintf(val, cap, "%c%uk", sign, (unsigned)khz);
		}
	}
	else                       /* інакше -- у МГц */
	{
		uint32_t mhz = a / 100000U;
		uint32_t tenth = (a % 100000U) / 10000U;

		if ((tenth != 0) && (mhz < 100U))
		{
			snprintf(val, cap, "%c%u.%uM", sign, (unsigned)mhz, (unsigned)tenth);
		}
		else
		{
			snprintf(val, cap, "%c%uM", sign, (unsigned)mhz);
		}
	}
}

/* Частота передачі: «145.000». */
static void qgFormatTxFreq(char *val, size_t cap)
{
	uint32_t f = currentChannelData->txFreq;

	snprintf(val, cap, "%u.%03u", (unsigned)(f / 100000U), (unsigned)((f / 100U) % 1000U));
}

#if defined(APRS_RX)
/* Скільки минуло від останнього маяка: «40с», «5хв», «2год», «3д»; маяка ще не було -- «APRS». */
static void qgFormatBeaconAge(char *val, size_t cap)
{
	uint32_t s = aprsModeQgLastBeaconAgeSec();   /* власна мітка: aprsModeLastBeaconAgeSec() поза режимом APRS читала б чужий буфер */

	if (s == 0xFFFFFFFFU)
	{
		snprintf(val, cap, "%s", QG_BEACON_VAL);
	}
	else if (s < 60U)
	{
		snprintf(val, cap, "%u%s", (unsigned)s, QG_SEC);
	}
	else if (s < 3600U)
	{
		snprintf(val, cap, "%u%s", (unsigned)(s / 60U), QG_MIN);
	}
	else if (s < 86400U)
	{
		snprintf(val, cap, "%u%s", (unsigned)(s / 3600U), QG_HOUR);
	}
	else
	{
		snprintf(val, cap, "%u%s", (unsigned)SAFE_MIN((s / 86400U), 99U), QG_DAYS);
	}
}
#endif

/* Повна причина сірої плитки для нижнього рядка (там, де назва вибраної плитки). Ставить qgSetDim, скидає qgTileText --
 * тож після qgTileText(t, ...) тут причина саме плитки t (або NULL, якщо плитка не сіра). */
static const char *qgWhyLong;

static void qgSetDim(char *val, size_t cap, const char *why, const char *whyLong, bool *dim)
{
	snprintf(val, cap, "%s", why);
	qgWhyLong = whyLong;
	*dim = true;
}

/* Назва, значок і значення плитки; *dim -- дія/значення недоступні (плитка сіра, на ній -- чому).
 * На плитках-діях замість постійного підпису -- те, що дія зробить або з чим працюватиме (R149: «інформативні» плитки). */
static void qgTileText(int t, const char **label, uint8_t *icon, char *val, size_t cap, bool *dim)
{
	bool digital = qgIsDigital();

	*dim = false;
	val[0] = 0;
	qgWhyLong = NULL;

	switch (t)
	{
		case QG_T_FILTER:
			*icon = QG_ICON_FILTER;
#if defined(QG_MODE_TILE)
			if (qgIsYsf())
			{
				*icon = QG_ICON_DGRX;
				qgYsfTileText(t, label, val, cap);   /* YSF: плитка 3 -- DG-ID RX */
			}
			else
#endif
			if (digital)
			{
				*label = QG_FILTER_DMR;
				snprintf(val, cap, "%s", ((nonVolatileSettings.dmrDestinationFilter == DMR_DESTINATION_FILTER_NONE) ? QG_NONE :
						DMR_DESTINATION_FILTER_LEVELS[nonVolatileSettings.dmrDestinationFilter - 1]));
			}
			else
			{
				*label = QG_FILTER_FM;
				snprintf(val, cap, "%s", ((nonVolatileSettings.analogFilterLevel == ANALOG_FILTER_NONE) ? QG_NONE : QG_FILTER_TONE));
			}
			break;

		case QG_T_TSF:
#if defined(QG_MODE_TILE)
			if (qgIsYsf())
			{
				*icon = QG_ICON_DGTX;
				qgYsfTileText(t, label, val, cap);   /* YSF: плитка 2 -- DG-ID TX */
			}
			else
#endif
			if (digital)
			{
				*label = QG_TSF;
				*icon = QG_ICON_SLOT;
				snprintf(val, cap, "%s", ((nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN) ? QG_ON : QG_OFF));
			}
			else
			{
				uint16_t tone = currentChannelData->txTone;
				CodeplugCSSTypes_t type = codeplugGetCSSType(tone);

				*label = QG_TONE;
				*icon = QG_ICON_TONE;
				if (type == CSS_TYPE_CTCSS)
				{
					snprintf(val, cap, "%u.%u", (unsigned)(tone / 10), (unsigned)(tone % 10));
				}
				else if (type & CSS_TYPE_DCS)
				{
					dcsPrintf(val, cap, "", tone);
				}
				else
				{
					snprintf(val, cap, "%s", QG_NONE);
				}
			}
			break;

		case QG_T_SCAN:
#if defined(QG_MODE_TILE)
			*icon = QG_ICON_MODE;
			*label = QG_MODE;
			snprintf(val, cap, "%s", qgModeName(qgModeNow()));
			break;
#endif
			*icon = QG_ICON_SCAN;
			if (digital)
			{
				*label = QG_CCSCAN;
				snprintf(val, cap, "%s", ((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) ? QG_OFF : QG_ON));
			}
			else
			{
				*label = QG_TONESCAN;
				/* Скан тонів і у VFO, і на каналі FM (R149). На каналі знайдений CTCSS/DCS живе лише в буфері каналу
				 * (channelScreenChannelData): діє до переходу на інший канал, у кодплаг не пишеться. Тип скану (Всі/CTCSS/DCS/iDCS) -- спільний. */
				if (qgToneScanAvailable() == false)
				{
					qgSetDim(val, cap, QG_DW, QG_WHY_DW, dim);
				}
				else
				{
					CodeplugCSSTypes_t css = uiVFOModeQgToneScanCSS();

					snprintf(val, cap, "%s", ((css == CSS_TYPE_CTCSS) ? "CTCSS" : ((css == CSS_TYPE_DCS) ? "DCS" :
							((css == (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED)) ? "iDCS" : currentLanguage->all))));
				}
			}
			break;

		case QG_T_COPY:
			if (qgFromVfo)
			{
				/* Номер каналу, який з'явиться: перший вільний, як у «Новий канал» старого списку. */
				int n = uiVFOModeQgNewChannelNumber();

				*label = QG_NEWCH;
				*icon = QG_ICON_NEWCH;
				if (n <= 0)
				{
					qgSetDim(val, cap, QG_NONE, QG_WHY_NOFREE, dim);
				}
				else
				{
					snprintf(val, cap, ((n < 1000) ? "%s %d" : "%s%d"), QG_CH_SHORT, n);
				}
			}
			else
			{
				*label = QG_COPY;
				*icon = QG_ICON_COPY;
				if (qgDualOnVfo())
				{
					qgSetDim(val, cap, QG_DW, QG_WHY_DW, dim);
				}
				else
				{
					/* Куди піде канал: у поточний VFO (A чи B). */
					snprintf(val, cap, "%s", ((nonVolatileSettings.currentVFONumber == 0) ? QG_VFO_A : QG_VFO_B));
				}
			}
			break;

		case QG_T_SWAP:
			if (qgFromVfo)
			{
				*label = QG_SWAP;
				*icon = QG_ICON_SWAP;
				if (qgSimplex())
				{
					qgSetDim(val, cap, QG_SIMPLEX, QG_WHY_SIMPLEX, dim);
				}
				else
				{
					qgFormatTxFreq(val, cap);   /* ця частота стане частотою прийому */
				}
			}
			else
			{
				/* Разовий маяк «Режиму APRS» (як SK1+3). «VFO -> Канал» лишився тільки в списку під 0, з підтвердженням: на плитці ним легко зіпсувати канал. */
				*label = QG_BEACON;
				*icon = QG_ICON_BEACON;
#if defined(APRS_RX)
				if (settingsIsOptionBitSet(BIT_TX_INHIBIT))
				{
					qgSetDim(val, cap, QG_NO_TX, QG_WHY_TXINH, dim);   /* маяк іде на частоті «Режиму APRS», тож важить лише заборона TX */
				}
				else
				{
					qgFormatBeaconAge(val, cap);
				}
#else
				qgSetDim(val, cap, QG_NA, QG_WHY_NOBUILD, dim);
#endif
			}
			break;

		case QG_T_TALK:
			if (qgFromVfo)
			{
				*label = QG_RX2TX;
				/* Значок -- напрям зсуву, як на шкалі частот: стрілка вправо, коли TX вище RX, вліво -- коли нижче; «=» -- симплекс. */
				if (qgSimplex())
				{
					*icon = QG_ICON_SIMPLEX;
					qgSetDim(val, cap, QG_SIMPLEX, QG_WHY_SIMPLEX, dim);
				}
				else
				{
					*icon = ((currentChannelData->txFreq > currentChannelData->rxFreq) ? QG_ICON_OFFPLUS : QG_ICON_OFFMINUS);
					qgFormatOffset(val, cap);   /* зсув, який натискання прибере */
				}
			}
			else
			{
				*label = QG_TALKAROUND;
				*icon = QG_ICON_TALKAROUND;
				const char *noTx = qgTxBlockedWhy(false);

				if (qgDualOnVfo())
				{
					qgSetDim(val, cap, QG_DW, QG_WHY_DW, dim);
				}
				else if (qgSimplex())
				{
					qgSetDim(val, cap, QG_SIMPLEX, QG_WHY_SIMPLEX, dim);
				}
				else if (noTx != NULL)
				{
					qgSetDim(val, cap, QG_NO_TX, noTx, dim);
				}
				else
				{
					snprintf(val, cap, "%s", (uiDataGlobal.talkaround ? QG_ON : QG_OFF));
				}
			}
			break;

		case QG_T_VOX:
			*label = QG_VOX;
			*icon = QG_ICON_VOX;
			if (nonVolatileSettings.voxThreshold == 0)
			{
				qgSetDim(val, cap, QG_VOX_THR0, QG_WHY_THR0, dim);
			}
			else if (qgTxBlockedWhy(true) != NULL)
			{
				qgSetDim(val, cap, QG_NO_TX, qgTxBlockedWhy(true), dim);   /* VOX не ключить: voxIsEnabled() перевіряє те саме */
			}
			else if (qgVoxAvailable() == false)
			{
				qgSetDim(val, cap, QG_VOX_APRS, QG_WHY_APRS, dim);   /* FM-канал / VFO з налаштуванням APRS -- причину видно одразу (як «Н/Д» у «Деталях каналу») */
			}
			else
			{
				snprintf(val, cap, "%s", (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_VOX) ? QG_ON : QG_OFF));
			}
			break;

		case QG_T_BRIGHT:
			*label = QG_BRIGHT;
			*icon = QG_ICON_BRIGHT;
			snprintf(val, cap, "%d%%", nonVolatileSettings.displayBacklightPercentage[DAYTIME_CURRENT]);
			break;

		default:
			*label = QG_THEME;
			*icon = QG_ICON_THEME;
			snprintf(val, cap, "%s", ((DAYTIME_CURRENT == DAY) ? QG_DAY : QG_NIGHT));
			break;
	}
}

static void qgDrawTile(int t)
{
	const char *label;
	uint8_t icon;
	char val[SCREEN_LINE_BUFFER_SIZE];
	char digit[2] = { (char)('1' + t), 0 };
	bool dim;
	int x = QG_LEFT + ((t % 3) * (QG_TILE_W + QG_GAP));
	int y = QG_TOP + ((t / 3) * QG_STEP_Y);
	uint16_t fg, bg, tile;
	int len;

	qgTileText(t, &label, &icon, val, sizeof(val), &dim);

	displayThemeResetToDefault();
	displayGetForegroundAndBackgroundColours(&fg, &bg);
#if defined(QG_MODE_TILE)
	tile = displayConvertRGB888ToNative(dim ? QG_RGB_NA : ((icon == QG_ICON_DGTX) ? QG_RGB_DGTX : ((icon == QG_ICON_DGRX) ? QG_RGB_DGRX : QG_TILE_RGB[t])));
#else
	tile = displayConvertRGB888ToNative(dim ? QG_RGB_NA : QG_TILE_RGB[t]);
#endif

	if (t == qgSel)
	{
		/* Рамка -- кольором тексту теми (на темній -- біла, на світлій -- темна), з проміжком 1 px до плитки, як у головному меню */
		displayFillRoundRect(x - QG_FRAME, y - QG_FRAME, QG_TILE_W + (2 * QG_FRAME), QG_TILE_H + (2 * QG_FRAME), QG_RADIUS + QG_FRAME, true);
		displayFillRoundRect(x - 1, y - 1, QG_TILE_W + 2, QG_TILE_H + 2, QG_RADIUS + 1, false);
	}

	if (dim)
	{
		/* Сіра плитка: темна заливка без обвідки, приглушені значок і цифра, причина -- жовта (нижче) */
		displaySetForegroundAndBackgroundColours(tile, bg);
		displayFillRoundRect(x, y, QG_TILE_W, QG_TILE_H, QG_RADIUS, true);
		displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(QG_RGB_NA_ICON), tile);
	}
	else
	{
		displaySetForegroundAndBackgroundColours(tile, bg);
		displayFillRoundRect(x, y, QG_TILE_W, QG_TILE_H, QG_RADIUS, true);
		displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(QG_RGB_TEXT), tile);
	}
#if defined(QG_MODE_TILE)
	qgDrawIcon(x + 4, y + 2, icon);
#else
	displayDrawXBitmap(x + 4, y + 2, qgIcons[icon], QG_ICON_SIZE, QG_ICON_SIZE, true);
#endif
	displayPrintAt(x + QG_TILE_W - 9, y + 3, digit, FONT_SIZE_1);
	if (dim)
	{
		displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(QG_RGB_NA_TEXT), tile);
	}

	len = (int)strlen(val);
	if ((len * 8) <= (QG_TILE_W - 4))
	{
		displayPrintAt(x + ((QG_TILE_W - (len * 8)) / 2), y + 19, val, FONT_SIZE_2);
	}
	else
	{
		displayPrintAt(x + SAFE_MAX(0, ((QG_TILE_W - (len * 6)) / 2)), y + 19, val, FONT_SIZE_1);
	}
	displayThemeResetToDefault();
}

static void qgDrawStatus(void)
{
#if defined(MENU_GRID_ENABLED)
	uiUtilityRenderMenuStatus();
#else
	menuDisplayTitle(QG_TITLE);
#endif
}

static void qgDraw(void)
{
	const char *label;
	uint8_t icon;
	char val[SCREEN_LINE_BUFFER_SIZE];
	bool dim;
	uint16_t fg, bg;

	displayThemeResetToDefault();
	displayClearBuf();
	qgDrawStatus();

	for (int t = 0; t < QG_TILES; t++)
	{
		qgDrawTile(t);
	}

	qgTileText(qgSel, &label, &icon, val, sizeof(val), &dim);
	if (dim && (qgWhyLong != NULL))
	{
		/* Сіра плитка: замість назви -- повна причина дрібним шрифтом на весь рядок (до 25 знаків); «0 Інші» на цей час ховаємо. */
		displayPrintAt(3, QG_REST_Y, qgWhyLong, FONT_SIZE_1);
	}
	else
	{
		displayPrintAt(3, QG_NAME_Y, label, FONT_SIZE_2);
		displayGetForegroundAndBackgroundColours(&fg, &bg);
		displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(QG_RGB_HINT), bg);
		displayPrintAt(DISPLAY_SIZE_X - 3 - ((int)strlen(QG_REST) * 6), QG_REST_Y, QG_REST, FONT_SIZE_1);
	}
	displayThemeResetToDefault();
	displayRender();
}

/* Статус-рядок раз на 0,5 с (годинник, батарея), як у плитках головного меню; щосекунди -- увесь екран, щоб значення на плитках
 * (час від маяка тощо) не застигали, поки меню відкрите. Не поверх картки сповіщення. */
static void qgRefreshStatus(void)
{
	static ticksTimer_t statusTimer = { 0, 0 };
	static bool fullRedraw = false;

	if (ticksTimerHasExpired(&statusTimer) == false)
	{
		return;
	}
	ticksTimerStart(&statusTimer, 500U);

	if (uiNotificationIsVisible() == false)
	{
		fullRedraw = !fullRedraw;
		if (fullRedraw)
		{
			qgDraw();
		}
		else
		{
			qgDrawStatus();
			displayRenderRows(0, 2);
		}
	}
}

/* Зміна значення вибраної плитки (валкодер / ▲▼). Повертає false, якщо змінювати нема чого (звук помилки). */
static bool qgChange(int t, int dir)
{
	bool digital = qgIsDigital();

	switch (t)
	{
		case QG_T_FILTER:
#if defined(QG_MODE_TILE)
			if (qgIsYsf())
			{
				return qgYsfChange(t, dir);
			}
#endif
			return qgFilterStep(dir);

		case QG_T_TSF:
#if defined(QG_MODE_TILE)
			if (qgIsYsf())
			{
				return qgYsfChange(t, dir);
			}
#endif
			if (digital)
			{
				qgCcTsToggle(DMR_TS_FILTER_PATTERN);
			}
			else
			{
				qgToneStep(dir);
			}
			return true;

		case QG_T_SCAN:
#if defined(QG_MODE_TILE)
			qgModeStep(dir);
			return true;
#endif
			if (digital)
			{
				qgCcTsToggle(DMR_CC_FILTER_PATTERN);
				return true;
			}
			if (qgToneScanAvailable() == false)
			{
				return false;
			}
			return uiVFOModeQgToneScanCSSStep(dir);   /* тип скану: Всі -> CTCSS -> DCS -> iDCS */

		case QG_T_TALK:
			if (qgFromVfo || (qgTalkaroundAvailable() == false))
			{
				return false;
			}
			qgTalkaroundToggle();
			return true;

		case QG_T_VOX:
			if (qgVoxAvailable() == false)
			{
				return false;
			}
			qgVoxToggle();
			return true;

		case QG_T_BRIGHT:
			qgBrightStep(dir);
			return true;

		case QG_T_THEME:
			uiChannelModeOrVFOModeThemeDaytimeChange(true, (qgFromVfo == false));   /* перемальовка головного екрана під плитками придушена */
			return true;

		default:
			return false;   /* дії -- зеленою або тією ж цифрою ще раз */
	}
}

/* Після дії, що лишає рацію на екрані каналу/VFO: оновити його (перемальовку під плитками було придушено). */
static void qgRedrawRoot(void)
{
	if (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE)
	{
		uiChannelModeUpdateScreen(0);
	}
	else if (menuSystemGetCurrentMenuNumber() == UI_VFO_MODE)
	{
		uiVFOModeUpdateScreen(0);
	}
}

/* Зелена на плитці. Повертає true, якщо меню вже закрито (дію виконано або почато). */
static bool qgAction(int t)
{
	switch (t)
	{
#if !defined(QG_MODE_TILE)   /* з плиткою «Режим» скан тонів -- у «0 Інші» (його рішення 2026-12-25: функції не прибирати, а переносити туди) */
		case QG_T_SCAN:
			if (qgIsDigital())
			{
				break;
			}
			if (qgToneScanAvailable() == false)
			{
				soundSetMelody(MELODY_ERROR_BEEP);
				return false;
			}
			/* Спершу закрити: перший запуск екрана каналу перечитує канал і зупинив би скан. */
			qgClose();
			uiVFOModeQgToneScanStart();
			qgRedrawRoot();
			return true;
#endif

		case QG_T_COPY:
			if (qgFromVfo)
			{
				if (uiVFOModeQgNewChannelNumber() <= 0)
				{
					soundSetMelody(MELODY_ERROR_BEEP);
					return false;
				}
				uiVFOModeQgNewChannel();   /* вікно підтвердження поверх плиток; після нього -- uiVFOModeQgTakeNewChannelHandled() */
				return true;
			}
			if (qgDualOnVfo())
			{
				soundSetMelody(MELODY_ERROR_BEEP);
				return false;
			}
			uiChannelModeQgCopyToVfo();
			return true;

		case QG_T_SWAP:
			if (qgFromVfo)
			{
				if (qgSimplex())
				{
					soundSetMelody(MELODY_ERROR_BEEP);
					return false;
				}
				uiVFOModeQgSwapTxRx();
				qgClose();
				qgRedrawRoot();   /* швидка клавіша з головного екрана: закривати нічого, але екран треба оновити */
				return true;
			}
#if defined(APRS_RX)
			if (settingsIsOptionBitSet(BIT_TX_INHIBIT))
			{
				soundSetMelody(MELODY_ERROR_BEEP);   /* сіра «Без TX» -- як інші сірі плитки */
				return false;
			}
			/* Плитки лишаються відкритими (рішення власника): режим маяка живе й на MENU_QUICK_GRID (isMainScreenMenu() в aprs_mode.c). Не
			 * перемальовуємо: рація вже «запаркована» з власним каналом режиму -- перемалює repaintMainScreen(), коли маяк завершиться. */
			aprsModeBeaconHotkey();   /* як SK1+3 на головному екрані */
			return true;
#else
			soundSetMelody(MELODY_ERROR_BEEP);
			return false;
#endif

		case QG_T_TALK:
			if (qgFromVfo == false)
			{
				break;
			}
			if (qgSimplex())
			{
				soundSetMelody(MELODY_ERROR_BEEP);
				return false;
			}
			uiVFOModeQgRxToTx();
			qgClose();
			qgRedrawRoot();
			return true;

		default:
			break;
	}

	qgClose();
	return true;
}

static bool qgIsActionTile(int t)
{
#if defined(QG_MODE_TILE)
	return ((t == QG_T_COPY) || (t == QG_T_SWAP) || ((t == QG_T_TALK) && qgFromVfo));   /* «Режим» -- плитка зі значенням */
#else
	return ((t == QG_T_COPY) || (t == QG_T_SWAP) || ((t == QG_T_TALK) && qgFromVfo) || ((t == QG_T_SCAN) && (qgIsDigital() == false)));
#endif
}

/* SK2 + цифра: швидка клавіша плитки. Зберігається меню екрана (UI_CHANNEL_QUICK_MENU / UI_VFO_QUICK_MENU) і «номер пункту»
 * QG_QK_ENTRY_BASE + плитка -- за межами справжніх пунктів обох списків (їх до 13), тож список ці клавіші ніколи не отримує:
 * applicationMain.c віддає їх uiQuickGridQuickKey() до стокової обробки. Так клавіша є для кожної з дев'яти плиток. */
#define QG_QK_ENTRY_BASE   22
_Static_assert((QG_QK_ENTRY_BASE + QG_TILES) <= 32, "QUICKKEY_ENTRYID is 5 bits");
_Static_assert(NUM_CH_SCREEN_QUICK_MENU_ITEMS <= QG_QK_ENTRY_BASE, "channel list items would overlap tile keys");
_Static_assert(NUM_VFO_SCREEN_QUICK_MENU_ITEMS <= QG_QK_ENTRY_BASE, "VFO list items would overlap tile keys");

/* Плитки 4..6 на каналі й у VFO -- різні дії; 1..3 і 7..9 -- ті самі (з поправкою на DMR/FM), тож їхня клавіша діє на обох екранах. */
static bool qgTileIsScreenSpecific(int t)
{
	return ((t == QG_T_COPY) || (t == QG_T_SWAP) || (t == QG_T_TALK));
}

/* Голос (як у стоковому списку, лише коли ввімкнено голосові підказки): назва плитки й значення; withTitle -- спершу «Швидке меню». */
static void qgVoiceValueWithUnit(const char *val)
{
	char buf[SCREEN_LINE_BUFFER_SIZE];
	size_t len = strlen(val);
	char unit = ((len > 0) ? val[len - 1] : 0);

	snprintf(buf, sizeof(buf), "%s", val);
	if ((unit == 'k') || (unit == 'M'))
	{
		buf[len - 1] = 0;
	}
	voicePromptsAppendString(buf);
	if (unit == 'k')
	{
		voicePromptsAppendPrompt(PROMPT_KILOHERTZ);
	}
	else if (unit == 'M')
	{
		voicePromptsAppendPrompt(PROMPT_MEGAHERTZ);
	}
}

static void qgAnnounce(int t, bool withTitle)
{
	const char *label;
	uint8_t icon;
	char val[SCREEN_LINE_BUFFER_SIZE];
	bool dim;
	bool digital = qgIsDigital();

	if (nonVolatileSettings.audioPromptMode < AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
	{
		return;
	}

	qgTileText(t, &label, &icon, val, sizeof(val), &dim);

	voicePromptsInit();
	if (withTitle)
	{
		voicePromptsAppendLanguageString(currentLanguage->quick_menu);
		voicePromptsAppendPrompt(PROMPT_SILENCE);
	}

	switch (t)
	{
		case QG_T_FILTER:
#if defined(QG_MODE_TILE)
			if (qgIsYsf())
			{
				qgYsfAnnounce(t);
				break;
			}
#endif
			voicePromptsAppendLanguageString(digital ? currentLanguage->dmr_filter : currentLanguage->filter);
			if (digital ? (nonVolatileSettings.dmrDestinationFilter == DMR_DESTINATION_FILTER_NONE) : (nonVolatileSettings.analogFilterLevel == ANALOG_FILTER_NONE))
			{
				voicePromptsAppendLanguageString(currentLanguage->none);
			}
			else
			{
				voicePromptsAppendString(digital ? DMR_DESTINATION_FILTER_LEVELS[nonVolatileSettings.dmrDestinationFilter - 1] :
						ANALOG_FILTER_LEVELS[nonVolatileSettings.analogFilterLevel - 1]);
			}
			break;

		case QG_T_TSF:
#if defined(QG_MODE_TILE)
			if (qgIsYsf())
			{
				qgYsfAnnounce(t);
				break;
			}
#endif
			if (digital)
			{
				voicePromptsAppendLanguageString(currentLanguage->dmr_ts_filter);
				voicePromptsAppendLanguageString((nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN) ? currentLanguage->on : currentLanguage->off);
			}
			else
			{
				buildCSSCodeVoicePrompts(currentChannelData->txTone, codeplugGetCSSType(currentChannelData->txTone), DIRECTION_TRANSMIT, true);
			}
			break;

		case QG_T_SCAN:
#if defined(QG_MODE_TILE)
			voicePromptsAppendLanguageString(currentLanguage->mode);
			voicePromptsAppendString(val);   /* FM / DMR / YSF */
			break;
#endif
			if (digital)
			{
				voicePromptsAppendLanguageString(currentLanguage->dmr_cc_scan);
				voicePromptsAppendLanguageString((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) ? currentLanguage->off : currentLanguage->on);
			}
			else
			{
				voicePromptsAppendLanguageString(currentLanguage->tone_scan);
				if (dim)
				{
					voicePromptsAppendLanguageString(currentLanguage->n_a);
				}
				else if (uiVFOModeQgToneScanCSS() == CSS_TYPE_NONE)
				{
					voicePromptsAppendLanguageString(currentLanguage->all);
				}
				else
				{
					voicePromptsAppendString(val);   /* CTCSS / DCS / iDCS */
				}
			}
			break;

		case QG_T_COPY:
			if (qgFromVfo)
			{
				voicePromptsAppendLanguageString(currentLanguage->new_channel);
				if (dim)
				{
					voicePromptsAppendLanguageString(currentLanguage->n_a);
				}
				else
				{
					voicePromptsAppendInteger(uiVFOModeQgNewChannelNumber());
				}
			}
			else
			{
				voicePromptsAppendLanguageString(currentLanguage->channelToVfo);
				if (dim)
				{
					voicePromptsAppendLanguageString(currentLanguage->n_a);
				}
				else
				{
					voicePromptsAppendString((nonVolatileSettings.currentVFONumber == 0) ? "A" : "B");
				}
			}
			break;

		case QG_T_SWAP:
			if (qgFromVfo)
			{
				voicePromptsAppendPrompt(PROMPT_VFO_EXCHANGE_TX_RX);
				if (dim)
				{
					voicePromptsAppendLanguageString(currentLanguage->n_a);
				}
				else
				{
					voicePromptsAppendString(val);   /* частота передачі */
					voicePromptsAppendPrompt(PROMPT_MEGAHERTZ);
				}
			}
			else
			{
				voicePromptsAppendLanguageString(currentLanguage->APRS);
				if (dim)
				{
					voicePromptsAppendLanguageString(currentLanguage->n_a);
				}
			}
			break;

		case QG_T_TALK:
			if (qgFromVfo)
			{
				voicePromptsAppendPrompt(PROMPT_VFO_COPY_RX_TO_TX);
				if (dim)
				{
					voicePromptsAppendLanguageString(currentLanguage->n_a);
				}
				else
				{
					qgVoiceValueWithUnit(val);   /* зсув: «-600k» -> мінус 600 кілогерц */
				}
			}
			else
			{
				voicePromptsAppendLanguageString(currentLanguage->talkaround);
				voicePromptsAppendLanguageString(dim ? currentLanguage->n_a : (uiDataGlobal.talkaround ? currentLanguage->on : currentLanguage->off));
			}
			break;

		case QG_T_VOX:
			voicePromptsAppendPrompt(PROMPT_VOX);
			voicePromptsAppendLanguageString(dim ? currentLanguage->n_a :
					(codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_VOX) ? currentLanguage->on : currentLanguage->off));
			break;

		case QG_T_BRIGHT:
			voicePromptsAppendLanguageString((DAYTIME_CURRENT == DAY) ? currentLanguage->brightness : currentLanguage->brightness_night);
			voicePromptsAppendInteger(nonVolatileSettings.displayBacklightPercentage[DAYTIME_CURRENT]);
			voicePromptsAppendPrompt(PROMPT_PERCENT);
			break;

		default:
			voicePromptsAppendLanguageString((DAYTIME_CURRENT == DAY) ? currentLanguage->daytime_theme_day : currentLanguage->daytime_theme_night);
			break;
	}

	promptsPlayNotAfterTx();
}

/* Екран призначення: заголовок «Швидка клав. N» (як у списку), назва й значення плитки, унизу -- стокові підказки ОК/◄/►. */
static void qgDrawSetKey(void)
{
	char buf[SCREEN_LINE_BUFFER_SIZE];
	const char *label;
	uint8_t icon;
	char val[SCREEN_LINE_BUFFER_SIZE];
	bool dim;

	qgTileText(qgSel, &label, &icon, val, sizeof(val), &dim);

	displayThemeResetToDefault();
	displayClearBuf();
	snprintf(buf, sizeof(buf), "%s %c", currentLanguage->set_quickkey, qgSetKey);
	menuDisplayTitle(buf);
	displayPrintCentered(48, label, FONT_SIZE_3);
	displayPrintCentered(72, val, FONT_SIZE_3);
	displayDrawChoice(CHOICES_OKARROWS, true);
	displayRender();

	if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
	{
		voicePromptsInit();
		voicePromptsAppendLanguageString(currentLanguage->set_quickkey);
		voicePromptsAppendPrompt(PROMPT_0 + (qgSetKey - '0'));
		promptsPlayNotAfterTx();
	}
}

/* Відповідь на екран призначення: зелена -- плитка (дія або меню на цій плитці), ◄/► -- крок значення вліво/вправо (як у списку),
 * червона -- скасувати. Решта клавіш поки екран відкрито -- ігнорується. */
static void qgSetKeyHandle(uiEvent_t *ev)
{
	uint8_t function;

	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		qgSetKey = 0;
		qgDraw();
		return;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		function = 0;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_LEFT))
	{
		function = FUNC_LEFT;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RIGHT))
	{
		function = FUNC_RIGHT;
	}
	else
	{
		return;
	}

	saveQuickkeyMenuIndex(qgSetKey, (qgFromVfo ? UI_VFO_QUICK_MENU : UI_CHANNEL_QUICK_MENU), (uint8_t)(QG_QK_ENTRY_BASE + qgSel), function);   /* сам дає звук ОК / помилки */
	menuDataGlobal.menuOptionsTimeout = 0;   /* прапорець «щойно призначено» потрібен лише списку */
	qgSetKey = 0;
	qgDraw();
}

/* Швидка клавіша плитки (SK2 + цифра на екрані каналу / VFO), з applicationMain.c. false -- це не клавіша плитки (стокова обробка).
 * Зелена: плитка-дія виконується, інакше відкривається меню на цій плитці. ◄/►: крок значення (на плитці-дії без значення -- дія).
 * Після зміни -- коротка картка «назва: значення» і голос, як у меню. Плитки 4..6 -- лише на екрані, з якого клавішу призначено. */
bool uiQuickGridQuickKey(int menuId, int entry, int function)
{
	int root = menuSystemGetCurrentMenuNumber();
	int t = (entry - QG_QK_ENTRY_BASE);
	bool keyFromVfo = (menuId == UI_VFO_QUICK_MENU);

	if (((menuId != UI_CHANNEL_QUICK_MENU) && (menuId != UI_VFO_QUICK_MENU)) || (t < 0) || (t >= QG_TILES) ||
			((root != UI_CHANNEL_MODE) && (root != UI_VFO_MODE)))
	{
		return false;
	}

	qgFromVfo = (root == UI_VFO_MODE);
	qgSetKey = 0;

	if (qgTileIsScreenSpecific(t) && (keyFromVfo != qgFromVfo))
	{
		soundSetMelody(MELODY_ERROR_BEEP);   /* «Новий канал» на екрані каналу тощо -- як стокова клавіша пункту з іншого списку */
		return true;
	}

	if (qgFromVfo == false)
	{
		uiChannelModeStopScanning();   /* як відкриття меню чи стокового списку */
	}

	if (function == 0)
	{
		qgSel = (uint8_t)t;
		if (qgIsActionTile(t) == false)
		{
			uiQuickGridOpen(qgFromVfo);   /* плитка зі значенням: меню на ній */
			return true;
		}
		if ((t == QG_T_COPY) && qgFromVfo)
		{
			/* «Новий канал»: вікно підтвердження -- поверх плиток, як з меню (повернення з нього обробляє перший запуск плиток). */
			uiQuickGridOpen(true);
		}
		if ((qgAction(t) == false) && (menuSystemGetCurrentMenuNumber() == MENU_QUICK_GRID))
		{
			qgDraw();
		}
		return true;
	}

	if (qgChange(t, ((function == FUNC_LEFT) ? -1 : 1)))
	{
		char buf[SCREEN_LINE_BUFFER_SIZE];
		const char *label;
		uint8_t icon;
		char val[SCREEN_LINE_BUFFER_SIZE];
		bool dim;

		qgRedrawRoot();
		qgTileText(t, &label, &icon, val, sizeof(val), &dim);
		/* Картка в один рядок: довгий текст просто обрізається. */
		strncpy(buf, label, sizeof(buf) - 1U);
		buf[sizeof(buf) - 1U] = 0;
		strncat(buf, ": ", sizeof(buf) - 1U - strlen(buf));
		strncat(buf, val, sizeof(buf) - 1U - strlen(buf));
		uiNotificationShowShort(1000U, buf, true);
		qgAnnounce(t, false);
		return true;
	}

	if (qgIsActionTile(t) && (t != QG_T_SCAN))
	{
		qgSel = (uint8_t)t;
		if ((t == QG_T_COPY) && qgFromVfo)
		{
			uiQuickGridOpen(true);
		}
		if ((qgAction(t) == false) && (menuSystemGetCurrentMenuNumber() == MENU_QUICK_GRID))
		{
			qgDraw();
		}
		return true;
	}

	soundSetMelody(MELODY_ERROR_BEEP);
	return true;
}

menuStatus_t uiQuickGrid(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		if (qgFromVfo && uiVFOModeQgTakeNewChannelHandled())
		{
			menuSystemPopAllAndDisplayRootMenu();   /* повернулися з вікна «новий канал» -- як стоковий список */
			return MENU_STATUS_SUCCESS;
		}
		if (qgSel >= QG_TILES)
		{
			qgSel = 0;
		}
		qgSetKey = 0;
		if (qgFromVfo == false)
		{
			uiChannelModeStopScanning();   /* як стоковий список: сканування стоп, чергування подвійного прийому -- пауза (рація на обраному каналі) */
		}
		if (uiNotificationIsVisible() == false)
		{
			qgDraw();   /* картка (вікно маяка APRS, SMS) лишається поверх; плитки намалює FUNC_REDRAW, коли її закриють */
		}
		qgAnnounce(qgSel, true);   /* «Швидке меню», назва й значення вибраної плитки -- як стоковий список */
		return MENU_STATUS_SUCCESS;
	}

	if (qgBeaconBusy())
	{
		/* Іде разовий маяк з плитки 5: currentChannelData -- канал режиму APRS. Значення плиток не перемальовуємо (показали б частоту APRS),
		 * дії плиток не виконуємо (змінили б не той канал), «0» не відкриває список (інше меню обірвало б маяк). Червона -- закрити плитки.
		 * Коли маяк завершиться, repaintMainScreen() пришле FUNC_REDRAW. */
		if ((ev->events & KEY_EVENT) && KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			qgClose();
		}
		return MENU_STATUS_SUCCESS;
	}

	if (ev->hasEvent == false)
	{
		if (qgSetKey == 0)
		{
			qgRefreshStatus();
		}
		return MENU_STATUS_SUCCESS;
	}

	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		if (qgSetKey != 0)
		{
			qgDrawSetKey();
		}
		else
		{
			qgDraw();
		}
		return MENU_STATUS_SUCCESS;
	}

	if ((ev->events & KEY_EVENT) == 0)
	{
		return MENU_STATUS_SUCCESS;
	}

	if (uiNotificationIsVisible() && uiNotificationIsSms())
	{
		/* Стійка картка поверх плиток (вікно маяка APRS, SMS): під нею клавіші плиток не діють -- інакше плитки намалювались би поверх картки.
		 * Червону (закрити картку), ручку й ▲/▼ (станції у вікні маяка) уже забрав applicationMain. */
		return MENU_STATUS_SUCCESS;
	}

	if (qgSetKey != 0)
	{
		qgSetKeyHandle(ev);
		return MENU_STATUS_SUCCESS;
	}

	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		qgClose();
		return MENU_STATUS_SUCCESS;
	}

	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		if (qgAction(qgSel) == false)
		{
			qgDraw();
		}
		return MENU_STATUS_SUCCESS;
	}

	if (KEYCHECK_SHORTUP_NUMBER(ev->keys))
	{
		if (BUTTONCHECK_DOWN(ev, BUTTON_SK2))
		{
			/* SK2 + цифра: призначити цю цифру швидкою клавішею вибраної плитки (є в кожної з дев'яти). */
			qgSetKey = ev->keys.key;
			qgDrawSetKey();
			return MENU_STATUS_SUCCESS;
		}

		if (ev->keys.key == '0')
		{
			/* Решта старого швидкого меню: замість плиток -- стоковий список (зелена/червона в ньому повертають на екран каналу/VFO). */
			int root = (qgFromVfo ? UI_VFO_MODE : UI_CHANNEL_MODE);

			qgClose();
			if (menuSystemGetCurrentMenuNumber() == root)
			{
				menuSystemPushNewMenu(qgFromVfo ? UI_VFO_QUICK_MENU : UI_CHANNEL_QUICK_MENU);
			}
			return MENU_STATUS_SUCCESS;
		}

		int t = (ev->keys.key - '1');

		if ((t == qgSel) && qgIsActionTile(t))
		{
			/* Та сама цифра ще раз на плитці-дії -- як зелена. */
			if (qgAction(qgSel) == false)
			{
				qgDraw();
			}
			return MENU_STATUS_SUCCESS;
		}
		qgSel = (uint8_t)t;
		qgDraw();
		qgAnnounce(qgSel, false);
		return MENU_STATUS_SUCCESS;
	}

	if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_UP) ||
			KEYCHECK_PRESS(ev->keys, KEY_LEFT) || KEYCHECK_PRESS(ev->keys, KEY_DOWN))
	{
		int dir = ((KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_UP)) ? 1 : -1);

		if (qgChange(qgSel, dir) == false)
		{
			soundSetMelody(MELODY_ERROR_BEEP);
		}
		else
		{
			qgAnnounce(qgSel, false);
		}
		qgDraw();
		return MENU_STATUS_SUCCESS;
	}

	return MENU_STATUS_SUCCESS;
}

#endif /* QUICK_GRID_ENABLED */
