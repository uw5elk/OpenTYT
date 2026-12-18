/*
 * uiQuickGrid.c -- R149-QUICKGRID: швидке меню плитками 3x3 (SK1 + зелена на екрані каналу / VFO).
 *
 *   1 Потужність        2 Шумодав (FM) / ТГ (DMR)      3 Субтон передачі (FM) / Слот (DMR)
 *   4 Копія у VFO (канал) / Новий канал (VFO)          5 Монітор (до будь-якої клавіші)
 *   6 VOX               7 Подвійний прийом              8 Смуга (FM) / «Без репітера» (DMR, канал)
 *   9 Підсвітка                                          0 -- решта старого швидкого меню (список)
 *
 * Цифра вибирає плитку; валкодер (KEY_RIGHT/KEY_LEFT) і ▲▼ змінюють значення вибраної плитки одразу (як клавіші на екрані каналу:
 * зміни каналу -- у робочій копії до перемикання каналу, VFO -- зберігаються з VFO, потужність без каналу і підсвітка -- у налаштуваннях);
 * «Подв. прийом» ручкою лише перемикає показане On/Off -- вмикається/вимикається, коли плитки закриваються (режиму потрібен екран каналу).
 * Зелена (або та сама цифра ще раз) на «Копія», «Новий канал», «Монітор», «Подв. прийом» виконує дію, на інших -- закриває меню; червона закриває.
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
#include "interfaces/gpio.h"
#if defined(DUAL_CHANNEL_ENABLED) || defined(ENABLE_DUAL_CHANNEL)
#include "functions/dual_channel.h"
#endif
#include "utils.h"
#include <stdio.h>
#include <string.h>
#include "user_interface/languages/quickgrid_ua.h"
#include "user_interface/quickgrid_icons.h"

enum { QG_T_POWER = 0, QG_T_SQL, QG_T_TONE, QG_T_COPY, QG_T_MON, QG_T_VOX, QG_T_DUAL, QG_T_WIDTH, QG_T_BRIGHT, QG_TILES };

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
#define QG_RGB_NA      0x5A6470U   /* плитка, значення якої недоступне («Н/Д») */
#define QG_RGB_HINT    0x7A8590U   /* «0 Інші» */

/* Колір плитки за місцем (1..9): насичені темні тони, щоб білий текст мав контраст не менше 4,9:1 (WCAG AA) навіть після RGB565. */
static const uint32_t QG_TILE_RGB[QG_TILES] = { 0xC2410CU, 0x1D4ED8U, 0x7E22CEU, 0x0F766EU, 0x15803DU, 0xB91C1CU, 0xBE185DU, 0x4338CAU, 0xA16207U };

static bool    qgFromVfo;
static uint8_t qgSel;          /* вибрана плитка; зберігається між відкриттями */
static int8_t  qgDualPending = -1;   /* «Подв. прийом», виставлений ручкою: -1 -- не чіпали, 0/1 -- застосувати при закритті плиток */

static void qgDraw(void);

void uiQuickGridOpen(bool fromVfo)
{
	qgFromVfo = fromVfo;
	qgDualPending = -1;
	menuSystemPushNewMenu(MENU_QUICK_GRID);
}

#if defined(DUAL_CHANNEL_ENABLED)
/* Значення плитки «Подв. прийом»: виставлене ручкою, інакше поточне (з VFO режим завжди вимкнений -- він працює на екрані каналів). */
static bool qgDualShown(void)
{
	if (qgDualPending >= 0)
	{
		return (qgDualPending != 0);
	}
	return ((qgFromVfo == false) && dcIsEnabled());
}
#endif

/* Вже на екрані каналу/VFO (плитки закрито): застосувати «Подв. прийом», виставлений ручкою, -- тими ж стоковими шляхами, що й зелена. */
static void qgDualApplyPending(void)
{
	if (qgDualPending < 0)
	{
		return;
	}

	bool on = (qgDualPending != 0);

	qgDualPending = -1;
#if defined(DUAL_CHANNEL_ENABLED)
	if (qgFromVfo)
	{
		if (on)
		{
			uiVFOModeQgDualStart();
		}
	}
	else
	{
		uiChannelModeQgDualSet(on);
	}
#else
	(void)on;
#endif
}

/* Закрити плитки (зелена на плитці-значенні, червона): назад на екран каналу/VFO і застосувати відкладений «Подв. прийом». */
static void qgClose(void)
{
	menuSystemPopPreviousMenu();
	qgDualApplyPending();
}

static bool qgIsDigital(void)
{
	return (currentChannelData->chMode == RADIO_MODE_DIGITAL);
}

static void qgVfoDirty(void)
{
	if (qgFromVfo)
	{
		settingsSetVFODirty();
	}
}

static uint8_t qgPowerLevel(void)
{
	return ((currentChannelData->libreDMR_Power != 0x00) ? (uint8_t)(currentChannelData->libreDMR_Power - 1) : (uint8_t)nonVolatileSettings.txPowerLevel);
}

/* Стокова логіка increasePowerLevel(false) / decreasePowerLevel() без картки сповіщення (вона закрила б плитки). */
static void qgPowerStep(int dir)
{
	if (currentChannelData->libreDMR_Power != 0x00)
	{
		if ((dir > 0) && (currentChannelData->libreDMR_Power < (MAX_POWER_SETTING_NUM - 1 + CODEPLUG_MIN_PER_CHANNEL_POWER)))
		{
			currentChannelData->libreDMR_Power++;
		}
		else if ((dir < 0) && (currentChannelData->libreDMR_Power > CODEPLUG_MIN_PER_CHANNEL_POWER))
		{
			currentChannelData->libreDMR_Power--;
		}
		trxSetPowerFromLevel(currentChannelData->libreDMR_Power - 1);
		qgVfoDirty();
	}
	else
	{
		if ((dir > 0) && (nonVolatileSettings.txPowerLevel < (MAX_POWER_SETTING_NUM - 1)))
		{
			settingsIncrement(nonVolatileSettings.txPowerLevel, 1);
		}
		else if ((dir < 0) && (nonVolatileSettings.txPowerLevel > 0))
		{
			settingsDecrement(nonVolatileSettings.txPowerLevel, 1);
		}
		trxSetPowerFromLevel(nonVolatileSettings.txPowerLevel);
	}
	announceItem(PROMPT_SEQUENCE_POWER, PROMPT_THRESHOLD_3);
}

/* Стокова логіка ▲/▼ шумодава FM: старт від типового для діапазону, якщо sql == 0; межі CODEPLUG_MIN/MAX_VARIABLE_SQUELCH. */
static void qgSquelchStep(int dir)
{
	if (currentChannelData->sql == 0)
	{
		currentChannelData->sql = nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]];
	}
	if ((dir > 0) && (currentChannelData->sql < CODEPLUG_MAX_VARIABLE_SQUELCH))
	{
		currentChannelData->sql++;
	}
	else if ((dir < 0) && (currentChannelData->sql > CODEPLUG_MIN_VARIABLE_SQUELCH))
	{
		currentChannelData->sql--;
	}
	qgVfoDirty();
	announceItem(PROMPT_SQUENCE_SQUELCH, PROMPT_THRESHOLD_3);
}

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

/* Стокова логіка * на екрані каналу/VFO в DMR: перемкнути слот, ручне перевизначення слота. */
static void qgSlotToggle(void)
{
	Channel_t chan = (qgFromVfo ? ((Channel_t)nonVolatileSettings.currentVFONumber) : CHANNEL_CHANNEL);

	trxSetDMRTimeSlot(1 - trxGetDMRTimeSlot(), true);
	tsSetManualOverride(chan, (trxGetDMRTimeSlot() + 1));

	if ((nonVolatileSettings.overrideTG == 0) && (currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00)
	{
		tsSetContactHasBeenOverriden(chan, true);
	}

	audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
	lastHeardClearLastID();
	announceItem(PROMPT_SEQUENCE_TS, PROMPT_THRESHOLD_3);
}

/* Стокова логіка * на екрані каналу/VFO у FM: смуга 12,5 / 25 кГц. */
static void qgWidthToggle(void)
{
	uint8_t bw25k = codeplugChannelSetFlag(currentChannelData, CHANNEL_FLAG_BW_25K, !(codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K)));

	trxSetModeAndBandwidth(RADIO_MODE_ANALOG, (bw25k != 0));
	headerRowIsDirty = true;
	qgVfoDirty();
}

static bool qgTalkaroundAvailable(void)
{
	return ((qgFromVfo == false) && (currentChannelData->txFreq != currentChannelData->rxFreq));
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
	return ((nonVolatileSettings.voxThreshold != 0) && channelVoxIsAllowed(qgIsDigital(), currentChannelData->aprsConfigIndex));
#else
	return (nonVolatileSettings.voxThreshold != 0);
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

/* Назва, значок і значення плитки; *dim -- значення недоступне (плитка сіра). */
static void qgTileText(int t, const char **label, uint8_t *icon, char *val, size_t cap, bool *dim)
{
	bool digital = qgIsDigital();

	*dim = false;
	val[0] = 0;

	switch (t)
	{
		case QG_T_POWER:
		{
			uint8_t lvl = qgPowerLevel();

			*label = QG_POWER;
			*icon = QG_ICON_POWER;
			snprintf(val, cap, "%s%s", getPowerLevel(lvl), getPowerLevelUnit(lvl));
		}
		break;

		case QG_T_SQL:
			if (digital)
			{
				*label = QG_TG;
				*icon = QG_ICON_TG;
				snprintf(val, cap, "%u", (unsigned)(trxTalkGroupOrPcId & 0x00FFFFFFU));
			}
			else
			{
				int sql = ((currentChannelData->sql != 0) ? currentChannelData->sql :
						nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]]);
				int pct = CLAMP((((sql - CODEPLUG_MIN_VARIABLE_SQUELCH) * 100) / (CODEPLUG_MAX_VARIABLE_SQUELCH - CODEPLUG_MIN_VARIABLE_SQUELCH)), 0, 100);

				*label = QG_SQL;
				*icon = QG_ICON_SQL;
				snprintf(val, cap, "%d%%", pct);
			}
			break;

		case QG_T_TONE:
			if (digital)
			{
				*label = QG_SLOT;
				*icon = QG_ICON_SLOT;
				snprintf(val, cap, "%d", (trxGetDMRTimeSlot() + 1));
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

		case QG_T_COPY:
			if (qgFromVfo)
			{
				*label = QG_NEWCH;
				*icon = QG_ICON_NEWCH;
				snprintf(val, cap, "%s", QG_NEWCH_VAL);
			}
			else
			{
				*label = QG_COPY;
				*icon = QG_ICON_COPY;
				snprintf(val, cap, "%s", QG_COPY_VAL);
			}
			break;

		case QG_T_MON:
			*label = QG_MON;
			*icon = QG_ICON_MON;
			snprintf(val, cap, "%s", QG_OFF);
			break;

		case QG_T_VOX:
			*label = QG_VOX;
			*icon = QG_ICON_VOX;
			if (qgVoxAvailable())
			{
				snprintf(val, cap, "%s", (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_VOX) ? QG_ON : QG_OFF));
			}
			else
			{
				snprintf(val, cap, "%s", QG_NA);
				*dim = true;
			}
			break;

		case QG_T_DUAL:
			*label = QG_DUAL;
			*icon = QG_ICON_DUAL;
#if defined(DUAL_CHANNEL_ENABLED)
			snprintf(val, cap, "%s", (qgDualShown() ? QG_ON : QG_OFF));
#else
			snprintf(val, cap, "%s", QG_NA);
			*dim = true;
#endif
			break;

		case QG_T_WIDTH:
			if (digital)
			{
				*label = QG_TALKAROUND;
				*icon = QG_ICON_TALKAROUND;
				if (qgTalkaroundAvailable())
				{
					snprintf(val, cap, "%s", (uiDataGlobal.talkaround ? QG_ON : QG_OFF));
				}
				else
				{
					snprintf(val, cap, "%s", QG_NA);
					*dim = true;
				}
			}
			else
			{
				*label = QG_WIDTH;
				*icon = QG_ICON_WIDTH;
				snprintf(val, cap, "%s%s", (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) ? "25" : "12.5"), QG_KHZ);
			}
			break;

		default:
			*label = QG_BRIGHT;
			*icon = QG_ICON_BRIGHT;
			snprintf(val, cap, "%d%%", nonVolatileSettings.displayBacklightPercentage[DAYTIME_CURRENT]);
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
	tile = displayConvertRGB888ToNative(dim ? QG_RGB_NA : QG_TILE_RGB[t]);

	if (t == qgSel)
	{
		/* Рамка -- кольором тексту теми (на темній -- біла, на світлій -- темна), з проміжком 1 px до плитки, як у головному меню */
		displayFillRoundRect(x - QG_FRAME, y - QG_FRAME, QG_TILE_W + (2 * QG_FRAME), QG_TILE_H + (2 * QG_FRAME), QG_RADIUS + QG_FRAME, true);
		displayFillRoundRect(x - 1, y - 1, QG_TILE_W + 2, QG_TILE_H + 2, QG_RADIUS + 1, false);
	}

	displaySetForegroundAndBackgroundColours(tile, bg);
	displayFillRoundRect(x, y, QG_TILE_W, QG_TILE_H, QG_RADIUS, true);

	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(QG_RGB_TEXT), tile);
	displayDrawXBitmap(x + 4, y + 2, qgIcons[icon], QG_ICON_SIZE, QG_ICON_SIZE, true);
	displayPrintAt(x + QG_TILE_W - 9, y + 3, digit, FONT_SIZE_1);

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
	displayPrintAt(3, QG_NAME_Y, label, FONT_SIZE_2);
	displayGetForegroundAndBackgroundColours(&fg, &bg);
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(QG_RGB_HINT), bg);
	displayPrintAt(DISPLAY_SIZE_X - 3 - ((int)strlen(QG_REST) * 6), QG_REST_Y, QG_REST, FONT_SIZE_1);
	displayThemeResetToDefault();
	displayRender();
}

/* Статус-рядок раз на 0,5 с (годинник, батарея), як у плитках головного меню; не поверх картки сповіщення. */
static void qgRefreshStatus(void)
{
	static ticksTimer_t statusTimer = { 0, 0 };

	if (ticksTimerHasExpired(&statusTimer) == false)
	{
		return;
	}
	ticksTimerStart(&statusTimer, 500U);

	if (uiNotificationIsVisible() == false)
	{
		qgDrawStatus();
		displayRenderRows(0, 2);
	}
}

/* Зміна значення вибраної плитки (валкодер / ▲▼). Повертає false, якщо змінювати нема чого (звук помилки). */
static bool qgChange(int dir)
{
	bool digital = qgIsDigital();

	switch (qgSel)
	{
		case QG_T_POWER:
			qgPowerStep(dir);
			return true;

		case QG_T_SQL:
			if (digital)
			{
				if (qgFromVfo)
				{
					uiVFOModeQgTgStep(dir);
				}
				else
				{
					uiChannelModeQgTgStep(dir);
				}
			}
			else
			{
				qgSquelchStep(dir);
			}
			return true;

		case QG_T_TONE:
			if (digital)
			{
				qgSlotToggle();
			}
			else
			{
				qgToneStep(dir);
			}
			return true;

		case QG_T_VOX:
			if (qgVoxAvailable() == false)
			{
				return false;
			}
			qgVoxToggle();
			return true;

		case QG_T_WIDTH:
			if (digital)
			{
				if (qgTalkaroundAvailable() == false)
				{
					return false;
				}
				qgTalkaroundToggle();
			}
			else
			{
				qgWidthToggle();
			}
			return true;

		case QG_T_BRIGHT:
			qgBrightStep(dir);
			return true;

		case QG_T_DUAL:
#if defined(DUAL_CHANNEL_ENABLED)
			qgDualPending = (qgDualShown() ? 0 : 1);   /* показуємо нове On/Off; вмикається/вимикається при закритті плиток */
			return true;
#else
			return false;
#endif

		default:
			return false;   /* дії (копія, новий канал, монітор) -- зеленою або тією ж цифрою ще раз */
	}
}

/* Зелена на плитках-діях. Повертає true, якщо меню вже закрито (дію виконано або почато). */
static bool qgAction(void)
{
	switch (qgSel)
	{
		case QG_T_COPY:
			qgDualPending = -1;   /* копія/новий канал іде на інший екран -- відкладений «Подв. прийом» не застосовуємо */
			if (qgFromVfo)
			{
				uiVFOModeQgNewChannel();   /* вікно підтвердження поверх плиток; після нього -- uiVFOModeQgTakeNewChannelHandled() */
				return true;
			}
#if defined(DUAL_CHANNEL_ENABLED)
			if (uiChannelModeQgDualOnVfo())
			{
				soundSetMelody(MELODY_ERROR_BEEP);
				return false;
			}
#endif
			uiChannelModeQgCopyToVfo();
			return true;

		case QG_T_MON:
			qgClose();
			if (uiUtilityQgMonitorStart() == false)
			{
				soundSetMelody(MELODY_ERROR_BEEP);
			}
			return true;

		case QG_T_DUAL:
#if defined(DUAL_CHANNEL_ENABLED)
			if (qgDualPending < 0)
			{
				qgDualPending = (qgDualShown() ? 0 : 1);   /* зелена без ручки -- перемкнути */
			}
			qgClose();
			return true;
#else
			soundSetMelody(MELODY_ERROR_BEEP);
			return false;
#endif

		default:
			qgClose();
			return true;
	}
}

static bool qgIsActionTile(int t)
{
	return ((t == QG_T_COPY) || (t == QG_T_MON) || (t == QG_T_DUAL));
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
		if (qgFromVfo == false)
		{
			uiChannelModeStopScanning();   /* як стоковий список: сканування стоп, чергування подвійного прийому -- пауза (рація на обраному каналі) */
		}
		qgDraw();
		return MENU_STATUS_SUCCESS;
	}

	if (ev->hasEvent == false)
	{
		qgRefreshStatus();
		return MENU_STATUS_SUCCESS;
	}

	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		qgDraw();
		return MENU_STATUS_SUCCESS;
	}

	if ((ev->events & KEY_EVENT) == 0)
	{
		return MENU_STATUS_SUCCESS;
	}

	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		qgClose();
		return MENU_STATUS_SUCCESS;
	}

	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		if (qgAction() == false)
		{
			qgDraw();
		}
		return MENU_STATUS_SUCCESS;
	}

	if (KEYCHECK_SHORTUP_NUMBER(ev->keys))
	{
		if (ev->keys.key == '0')
		{
			/* Решта старого швидкого меню: замість плиток -- стоковий список (зелена/червона в ньому повертають на екран каналу/VFO). */
			int root = (qgFromVfo ? UI_VFO_MODE : UI_CHANNEL_MODE);

			qgClose();
			if (menuSystemGetCurrentMenuNumber() == root)   /* «Подв. прийом» з VFO переводить на екран каналів -- тоді список VFO вже ні до чого */
			{
				menuSystemPushNewMenu(qgFromVfo ? UI_VFO_QUICK_MENU : UI_CHANNEL_QUICK_MENU);
			}
			return MENU_STATUS_SUCCESS;
		}

		int t = (ev->keys.key - '1');

		if ((t == qgSel) && qgIsActionTile(t))
		{
			/* Та сама цифра ще раз на плитці-дії -- як зелена (7, 7 -- перемкнути подвійний прийом). */
			if (qgAction() == false)
			{
				qgDraw();
			}
			return MENU_STATUS_SUCCESS;
		}
		qgSel = (uint8_t)t;
		qgDraw();
		return MENU_STATUS_SUCCESS;
	}

	if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_UP) ||
			KEYCHECK_PRESS(ev->keys, KEY_LEFT) || KEYCHECK_PRESS(ev->keys, KEY_DOWN))
	{
		int dir = ((KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_UP)) ? 1 : -1);

		if (qgChange(dir) == false)
		{
			soundSetMelody(MELODY_ERROR_BEEP);
		}
		qgDraw();
		return MENU_STATUS_SUCCESS;
	}

	return MENU_STATUS_SUCCESS;
}

#endif /* QUICK_GRID_ENABLED */
