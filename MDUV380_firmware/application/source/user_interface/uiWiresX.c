/*
 * uiWiresX.c -- екран WIRES-X (ENABLE_WIRESX): керування вузлом (хотспот з YSFGateway або вузол ретранслятора Yaesu) з рації.
 * Відкривається довгим 0 на каналі / VFO YSF. Угорі картка стану вузла (кімната, номер, кількість станцій), під нею 6 плиток:
 * список, пошук, номер кімнати, обране, останні, від'єднатися. Назва вибраної плитки -- у смузі заголовка (погоджено 25.12).
 * У цій збірці працюють: статус вузла (запит при відкритті), номер кімнати (5 цифр, зелена -- підключитися), від'єднатися.
 * Список, пошук, обране й останні -- наступна збірка (протокол уже є: ysf_wiresx.c).
 * Клавіші: ▲▼ / валкодер -- плитка, зелена -- дія, червона -- назад; на екрані номера -- цифри, червона стирає.
 * Рядки -- cp1251 escape-послідовностями (джерело з українським текстом -- tools/uiWiresX.tpl, перетворює tools/wiresx_strings.py).
 */
#include "user_interface/menuSystem.h"

#if defined(WIRESX_ENABLED)

#include "user_interface/uiGlobals.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/efirFont.h"
#include "user_interface/wiresx_icons.h"
#include "functions/ysf.h"
#include "functions/ysf_modem.h"
#include "functions/sound.h"
#include "functions/ticks.h"
#include <string.h>
#include <stdio.h>

#define W 160
#define H 128
#define WXU_FAR __attribute__((section(".sfr_test_text")))   /* код екрана -- після кодека: вікно до кодека майже повне */
#define IC(n) wxIc_##n, WXIC_##n##_W, WXIC_##n##_H

enum { V_TILES = 0, V_NUMBER, V_WAIT };
enum { RQ_NONE = 0, RQ_DX, RQ_CONN, RQ_DISC };
enum { T_LIST = 0, T_SEARCH, T_NUMBER, T_FAV, T_RECENT, T_UNLINK, T_COUNT };
enum { ER_NONE = 0, ER_NOANSWER, ER_BUSY, ER_BAD, ER_NOCALL, ER_LATER, ER_NOROOM };

#define RGB_GREEN  0x00C000U
#define RGB_RED    0xFF0000U
#define RGB_WHITE  0xFFFFFFU

static const uint32_t TILE_RGB[T_COUNT] = { 0x00B4FFU, 0xB400FFU, 0xFF8C00U, 0xE6B400U, 0x00C8A0U, 0xE6001EU };
static const uint8_t *const TILE_IC[T_COUNT] = { wxIc_t_list, wxIc_t_search, wxIc_t_number, wxIc_t_star, wxIc_t_recent, wxIc_t_unlink };
static const char *const TILE_NAME[T_COUNT] = { "\xD1""\xEF""\xE8""\xF1""\xEE""\xEA"" \xEA""\xB3""\xEC""\xED""\xE0""\xF2", "\xCF""\xEE""\xF8""\xF3""\xEA"" \xE7""\xE0"" \xED""\xE0""\xE7""\xE2""\xEE""\xFE", "\xCD""\xEE""\xEC""\xE5""\xF0"" \xEA""\xB3""\xEC""\xED""\xE0""\xF2""\xE8", "\xCE""\xE1""\xF0""\xE0""\xED""\xE5", "\xCE""\xF1""\xF2""\xE0""\xED""\xED""\xB3", "\xC2""\xB3""\xE4""'\xBA""\xE4""\xED""\xE0""\xF2""\xE8""\xF1""\xFF" };

static struct
{
	uint8_t  view;
	uint8_t  sel;
	uint8_t  req;
	uint8_t  lastSt;
	uint16_t lastFr;
	uint8_t  have;               /* стан вузла відомий */
	uint8_t  link;               /* WX_ST_* */
	uint8_t  err;                /* ER_* -- замість стану на картці */
	uint8_t  nlen;
	char     num[WX_ROOM_ID_LEN + 1];
	char     room[WX_ROOM_NAME_LEN + 1];
	char     roomId[WX_ROOM_ID_LEN + 1];
	char     users[4];
	char     node[WX_NODE_LEN + 1];
} w;

/* ---------- малювання ---------- */

static WXU_FAR void iconTheme(const uint8_t *b, int iw, int ih, int x, int y, themeItem_t fg)
{
	displayThemeApply(fg, THEME_ITEM_BG);
	displayDrawXBitmap(x, y, b, iw, ih, true);
}

static WXU_FAR void iconRgb(const uint8_t *b, int iw, int ih, int x, int y, uint32_t rgb)
{
	uint16_t fg, bg;

	displayThemeResetToDefault();
	displayGetForegroundAndBackgroundColours(&fg, &bg);
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(rgb), bg);
	displayDrawXBitmap(x, y, b, iw, ih, true);
}

static WXU_FAR void title(const char *t)
{
	displayThemeApply(THEME_ITEM_BG_MENU_NAME, THEME_ITEM_COLOUR_NONE);
	displayFillRect(0, 0, W, 16, false);
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawFastHLine(0, 15, W, true);
	displayThemeApply(THEME_ITEM_FG_MENU_NAME, THEME_ITEM_BG_MENU_NAME);
	displayPrintCore(0, 4, t, FONT_SIZE_2, TEXT_ALIGN_CENTER, false);
}

static WXU_FAR void tile(int x, int y, uint32_t rgb, const uint8_t *b, bool selected)
{
	uint16_t fg, bg, t;

	displayThemeResetToDefault();
	displayGetForegroundAndBackgroundColours(&fg, &bg);
	t = displayConvertRGB888ToNative(rgb);
	if (selected)
	{
		displayFillRoundRect(x - 3, y - 3, 38, 38, 8, true);   /* рамка -- кольором тексту теми, як у головному меню */
		displayFillRoundRect(x - 1, y - 1, 34, 34, 6, false);
	}
	displaySetForegroundAndBackgroundColours(t, bg);
	displayFillRoundRect(x, y, 32, 32, 5, true);
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(RGB_WHITE), t);
	displayDrawXBitmap(x + 4, y + 4, b, 24, 24, true);
	displayThemeResetToDefault();
}

static WXU_FAR void hintBar(void)
{
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawFastHLine(0, H - 12, W, true);
}

/* значок клавіші -> стрілка -> значок дії */
static WXU_FAR void keyHint(int x, bool green, const uint8_t *b, int iw, int ih, uint32_t rgb)
{
	int y = H - 9;

	if (green)
	{
		iconRgb(IC(k_green), x, y + 1, RGB_GREEN);
	}
	else
	{
		iconRgb(IC(k_red), x, y + 2, RGB_RED);
	}
	x += 13;
	iconTheme(IC(arrow), x, y + 1, THEME_ITEM_FG_DECORATION);
	x += 10;
	iconRgb(b, iw, ih, x, y + ((9 - ih) / 2), rgb);
}

static WXU_FAR const char *errText(uint8_t e)
{
	switch (e)
	{
		case ER_NOANSWER: return "\xC2""\xF3""\xE7""\xEE""\xEB"" \xED""\xE5"" \xE2""\xB3""\xE4""\xEF""\xEE""\xE2""\xB3""\xE2";
		case ER_BUSY:     return "\xCA""\xE0""\xED""\xE0""\xEB"" \xE7""\xE0""\xE9""\xED""\xFF""\xF2""\xE8""\xE9";
		case ER_BAD:      return "\xC2""\xB3""\xE4""\xEF""\xEE""\xE2""\xB3""\xE4""\xFC"" \xEF""\xEE""\xF8""\xEA""\xEE""\xE4""\xE6""\xE5""\xED""\xEE";
		case ER_NOCALL:   return "\xCD""\xE5""\xEC""\xE0""\xBA"" \xEF""\xEE""\xE7""\xE8""\xE2""\xED""\xEE""\xE3""\xEE";
		case ER_LATER:    return "\xD9""\xE5"" \xED""\xE5"" \xE3""\xEE""\xF2""\xEE""\xE2""\xEE";
		case ER_NOROOM:   return "\xCA""\xB3""\xEC""\xED""\xE0""\xF2""\xE8"" \xED""\xE5""\xEC""\xE0""\xBA";
		default:          return "";
	}
}

static WXU_FAR void card(void)
{
	if (w.req == RQ_DX)
	{
		iconTheme(wxIc_t_antenna, 24, 24, 2, 18, THEME_ITEM_FG_DEFAULT);
		displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
		displayPrintCore(30, 22, "\xC7""\xE0""\xEF""\xE8""\xF2"" \xE4""\xEE"" \xE2""\xF3""\xE7""\xEB""\xE0", FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
	}
	else if (w.err != ER_NONE)
	{
		iconRgb(IC(s_x), 4, 24, RGB_RED);
		displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG);
		if (w.err == ER_NOROOM)
		{
			efirFontPrint(16, W - 1, 17, w.num, EFIR_FONT_20, false);
			displayPrintCore(76, 22, errText(w.err), FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
		}
		else
		{
			displayPrintCore(16, 21, errText(w.err), FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
		}
	}
	else if (w.have && (w.link == WX_ST_LINKED))
	{
		iconRgb(IC(s_link), 2, 23, RGB_GREEN);
		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		efirFontPrint(23, W - 1, 17, w.room, EFIR_FONT_20, false);
	}
	else if (w.have)
	{
		iconRgb(IC(s_unlink), 2, 23, RGB_RED);
		displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
		displayPrintCore(23, 21, (w.link == WX_ST_BUSY) ? "\xC2""\xF3""\xE7""\xEE""\xEB"" \xE7""\xE0""\xE9""\xED""\xFF""\xF2""\xE8""\xE9" : "\xCD""\xE5"" \xE2"" \xEA""\xB3""\xEC""\xED""\xE0""\xF2""\xB3", FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
	}

	if (w.have && w.node[0])
	{
		iconTheme(IC(s_node), 3, 40, THEME_ITEM_FG_ZONE_NAME);
		displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
		displayPrintCore(16, 41, w.node, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
		if (w.link == WX_ST_LINKED)
		{
			if (w.roomId[0])
			{
				iconTheme(IC(s_hash), 82, 41, THEME_ITEM_FG_DEFAULT);
				displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
				displayPrintCore(93, 41, w.roomId, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
			}
			if (w.users[0])
			{
				iconTheme(IC(s_person), 132, 41, THEME_ITEM_FG_CSS_SQL_VALUES);
				displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
				displayPrintCore(0, 41, w.users, FONT_SIZE_1, TEXT_ALIGN_RIGHT, false);
			}
		}
	}
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawFastHLine(0, 51, W, true);
}

static WXU_FAR void drawTiles(void)
{
	static const int xs[3] = { 16, 64, 112 };
	static const int ys[2] = { 56, 92 };

	title(TILE_NAME[w.sel]);
	card();
	for (int i = 0; i < T_COUNT; i++)
	{
		tile(xs[i % 3], ys[i / 3], TILE_RGB[i], TILE_IC[i], (w.sel == i));
	}
}

static WXU_FAR void drawNumber(void)
{
	char shown[WX_ROOM_ID_LEN + 1];

	title(TILE_NAME[T_NUMBER]);
	tile(64, 22, TILE_RGB[T_NUMBER], wxIc_t_number, false);
	memcpy(shown, w.num, w.nlen);
	shown[w.nlen] = 0;
	displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
	efirFontPrint((int16_t)((W - (WX_ROOM_ID_LEN * efirFonts[EFIR_FONT_28].w)) / 2), W - 1, 64, shown, EFIR_FONT_28, false);
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	for (int i = 0; i < WX_ROOM_ID_LEN; i++)
	{
		int cw = efirFonts[EFIR_FONT_28].w;   /* риска під кожною цифрою -- з кроком шрифту */

		displayFillRect((int16_t)(((W - (WX_ROOM_ID_LEN * cw)) / 2) + (i * cw)), 94, (int16_t)(cw - 3), 2, false);
	}
	hintBar();
	if (w.nlen == WX_ROOM_ID_LEN)
	{
		keyHint(58, true, IC(s_link), RGB_GREEN);
	}
}

static WXU_FAR void drawWait(void)
{
	uint16_t fr = ysfModemWxFrames();
	uint16_t full = 6u;   /* коротка відповідь вузла -- кілька кадрів */
	uint8_t st = ysfModemWxState();
	char buf[12];

	title("WIRES-X");
	tile(64, 22, 0x00B4FFU, wxIc_t_antenna, false);
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawRect(14, 64, W - 28, 10, true);
	if (fr > full)
	{
		fr = full;
	}
	displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG);
	displayFillRect(16, 66, (int16_t)(((W - 32) * ((st == YSF_WX_WAITING) ? (1u + fr) : 0u)) / (full + 1u)), 6, false);
	displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	if ((st == YSF_WX_QUEUED) || (st == YSF_WX_SENDING))
	{
		snprintf(buf, sizeof(buf), "TX");
	}
	else
	{
		snprintf(buf, sizeof(buf), "%u", (unsigned)fr);
	}
	displayPrintCore(0, 80, buf, FONT_SIZE_1, TEXT_ALIGN_CENTER, false);
	hintBar();
	keyHint(62, false, IC(s_x), RGB_RED);
}

static WXU_FAR void draw(void)
{
	displayThemeResetToDefault();
	displayClearBuf();
	switch (w.view)
	{
		case V_NUMBER: drawNumber(); break;
		case V_WAIT:   drawWait();   break;
		default:       drawTiles();  break;
	}
	displayThemeResetToDefault();
	displayRender();
}

/* ---------- запити ---------- */

static WXU_FAR void ask(uint8_t rq, wxCmd_t cmd, const char *arg)
{
	if (ysfMyCall()[0] == 0)
	{
		w.err = ER_NOCALL;
		w.view = V_TILES;
		soundSetMelody(MELODY_ERROR_BEEP);
		return;
	}
	if (ysfModemWxRequest(cmd, arg, 0) == false)
	{
		soundSetMelody(MELODY_ERROR_BEEP);
		return;
	}
	w.req = rq;
	w.err = ER_NONE;
	w.lastSt = YSF_WX_QUEUED;
	w.lastFr = 0;
	w.view = (rq == RQ_DX) ? V_TILES : V_WAIT;
}

static WXU_FAR void copyStatus(const wxReply_t *r)
{
	w.have = 1;
	w.link = r->state;
	strncpy(w.node, r->node, sizeof(w.node) - 1);
	w.node[sizeof(w.node) - 1] = 0;
	strncpy(w.room, r->room.name, sizeof(w.room) - 1);
	w.room[sizeof(w.room) - 1] = 0;
	strncpy(w.roomId, r->room.id, sizeof(w.roomId) - 1);
	w.roomId[sizeof(w.roomId) - 1] = 0;
	strncpy(w.users, r->room.users, sizeof(w.users) - 1);
	w.users[sizeof(w.users) - 1] = 0;
	/* «012» -> «12» */
	while ((w.users[0] == '0') && (w.users[1] != 0))
	{
		memmove(w.users, &w.users[1], strlen(w.users));
	}
}

/* Стан модема змінився: показати результат. true -- перемалювати. */
static WXU_FAR bool poll(void)
{
	uint8_t st;
	uint16_t fr;

	if (w.req == RQ_NONE)
	{
		return false;
	}
	st = ysfModemWxState();
	fr = ysfModemWxFrames();
	if ((st == w.lastSt) && (fr == w.lastFr))
	{
		return false;
	}
	w.lastSt = st;
	w.lastFr = fr;
	switch (st)
	{
		case YSF_WX_DONE:
		{
			const wxReply_t *r = ysfModemWxReply();

			if (r)
			{
				copyStatus(r);
				if ((w.req == RQ_CONN) && (r->state != WX_ST_LINKED))
				{
					w.err = ER_NOROOM;
				}
			}
			w.req = RQ_NONE;
			w.view = V_TILES;
			ysfModemWxCancel();
			soundSetMelody(MELODY_ACK_BEEP);
			break;
		}
		case YSF_WX_TIMEOUT:
		case YSF_WX_BUSY:
		case YSF_WX_BAD:
			w.err = (st == YSF_WX_BUSY) ? ER_BUSY : ((st == YSF_WX_BAD) ? ER_BAD : ER_NOANSWER);
			w.req = RQ_NONE;
			w.view = V_TILES;
			ysfModemWxCancel();
			soundSetMelody(MELODY_ERROR_BEEP);
			break;
		case YSF_WX_IDLE:
			w.req = RQ_NONE;   /* скасовано */
			w.view = V_TILES;
			break;
		default:
			break;
	}
	return true;
}

/* ---------- вхід і клавіші ---------- */

WXU_FAR void uiWiresXOpen(void)
{
	menuSystemPushNewMenu(MENU_WIRESX);
}

static WXU_FAR void wxClose(void)
{
	if (w.req != RQ_NONE)
	{
		ysfModemWxCancel();
		w.req = RQ_NONE;
	}
	if (menuSystemGetCurrentMenuNumber() == MENU_WIRESX)
	{
		menuSystemPopPreviousMenu();
	}
}

static WXU_FAR void tileAction(void)
{
	switch (w.sel)
	{
		case T_NUMBER:
			w.nlen = 0;
			w.num[0] = 0;
			w.err = ER_NONE;
			w.view = V_NUMBER;
			break;
		case T_UNLINK:
			ask(RQ_DISC, WX_CMD_DISCONNECT, NULL);
			break;
		default:
			w.err = ER_LATER;   /* список, пошук, обране, останні -- наступна збірка */
			break;
	}
}

static WXU_FAR void keys(uiEvent_t *ev)
{
	if (w.view == V_WAIT)
	{
		if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			ysfModemWxCancel();
			w.req = RQ_NONE;
			w.view = V_TILES;
		}
		return;
	}

	if (w.view == V_NUMBER)
	{
		if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			if (w.nlen > 0u)
			{
				w.num[--w.nlen] = 0;
			}
			else
			{
				w.view = V_TILES;
			}
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			if (w.nlen == WX_ROOM_ID_LEN)
			{
				ask(RQ_CONN, WX_CMD_CONNECT, w.num);
			}
			else
			{
				soundSetMelody(MELODY_ERROR_BEEP);
			}
		}
		else if (KEYCHECK_SHORTUP_NUMBER(ev->keys) && (w.nlen < WX_ROOM_ID_LEN))
		{
			w.num[w.nlen++] = (char)ev->keys.key;
			w.num[w.nlen] = 0;
		}
		return;
	}

	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		wxClose();
		return;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		if (w.req == RQ_NONE)
		{
			tileAction();
		}
		return;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_STAR))
	{
		if (w.req == RQ_NONE)
		{
			ask(RQ_DX, WX_CMD_DX, NULL);   /* * -- оновити стан вузла */
		}
		return;
	}
	/* Як у головному меню: ▲/▼ -- змійкою по колонках (0, 3, 1, 4, 2, 5), валкодер (◄/►) -- по рядах, по одній плитці */
	int step = 0;
	bool column = false;

	if (KEYCHECK_PRESS(ev->keys, KEY_DOWN) || KEYCHECK_PRESS(ev->keys, KEY_UP))
	{
		step = (KEYCHECK_PRESS(ev->keys, KEY_DOWN) ? 1 : -1);
		column = true;
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		step = (KEYCHECK_PRESS(ev->keys, KEY_RIGHT) ? 1 : -1);
	}
	if (step != 0)
	{
		if (column)
		{
			int pos = ((w.sel % 3) * 2) + (w.sel / 3);   /* місце плитки в порядку «по колонках» */

			pos = (pos + step + T_COUNT) % T_COUNT;
			w.sel = (uint8_t)(((pos % 2) * 3) + (pos / 2));
		}
		else
		{
			w.sel = (uint8_t)((w.sel + T_COUNT + step) % T_COUNT);
		}
		if (w.err == ER_LATER)
		{
			w.err = ER_NONE;
		}
	}
}

WXU_FAR menuStatus_t uiWiresX(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		w.view = V_TILES;
		w.err = ER_NONE;
		if (w.sel >= T_COUNT)
		{
			w.sel = 0;
		}
		if (w.req == RQ_NONE)
		{
			ask(RQ_DX, WX_CMD_DX, NULL);   /* при відкритті -- стан вузла */
		}
		draw();
		return MENU_STATUS_SUCCESS;
	}

	if (ysfIsCurrent() == false)
	{
		wxClose();   /* канал змінено (сканом, подвійним прийомом): WIRES-X лише на YSF */
		return MENU_STATUS_SUCCESS;
	}

	if (ev->hasEvent == false)
	{
		if (poll())
		{
			draw();
		}
		return MENU_STATUS_SUCCESS;
	}

	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		draw();
		return MENU_STATUS_SUCCESS;
	}

	if (ev->events & KEY_EVENT)
	{
		keys(ev);
		if (menuSystemGetCurrentMenuNumber() == MENU_WIRESX)
		{
			draw();
		}
	}
	(void)poll();
	return MENU_STATUS_SUCCESS;
}

#endif /* WIRESX_ENABLED */
