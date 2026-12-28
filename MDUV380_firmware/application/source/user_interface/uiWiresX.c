/*
 * uiWiresX.c -- екран WIRES-X (ENABLE_WIRESX): керування вузлом (хотспот з YSFGateway або вузол ретранслятора Yaesu) з рації.
 * Відкривається довгим 0 на каналі / VFO YSF. Угорі картка стану вузла (кімната, номер, кількість станцій), під нею 6 плиток:
 * список, пошук, номер кімнати, обране, останні, від'єднатися. Назва вибраної плитки -- у смузі заголовка (погоджено 25.12).
 * Працюють усі плитки: статус вузла (запит при відкритті, * -- ще раз), список кімнат вузла (сторінками по 20), пошук за назвою
 * (латинські літери з клавіатури), номер кімнати (5 цифр), обране (до 10, * у списку додає / прибирає, зберігається після вимкнення),
 * останні (5 кімнат, куди підключався), від'єднатися. Обране й останні -- functions/wiresx_rooms.c (custom data 24).
 * Список тримається в буфері відповіді модема (ysfModemWxBuf), власної пам'яті екран на нього не бере.
 * Клавіші: ▲▼ / валкодер -- плитка або рядок, зелена -- дія / підключитися, червона -- назад; на екрані номера -- цифри,
 * на екрані пошуку -- літери (як у назві контакту), червона стирає.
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
#include "functions/wiresx_rooms.h"
#include "io/keyboard.h"
#include "functions/sms_multitap.h"
#include "user_interface/uiSmsKeys.h"
#if !defined(SMS_MT_DEFAULT)
#error "WIRES-X: room search needs the SMS multi-tap input (functions/sms_multitap.h)"
#endif
#include "functions/sound.h"
#include "functions/ticks.h"
#include <string.h>
#include <stdio.h>

#define W 160
#define H 128
#define WXU_FAR __attribute__((section(".sfr_test_text")))   /* код екрана -- після кодека: вікно до кодека майже повне */
#define IC(n) wxIc_##n, WXIC_##n##_W, WXIC_##n##_H

enum { V_TILES = 0, V_NUMBER, V_WAIT, V_LIST, V_SEARCH };
enum { RQ_NONE = 0, RQ_DX, RQ_CONN, RQ_DISC, RQ_LIST };
enum { T_LIST = 0, T_SEARCH, T_NUMBER, T_FAV, T_RECENT, T_UNLINK, T_COUNT };
enum { ER_NONE = 0, ER_NOANSWER, ER_BUSY, ER_BAD, ER_NOCALL, ER_LATER, ER_NOROOM, ER_LOST };
enum { NT_NONE = 0, NT_ADDED, NT_REMOVED, NT_FULL };   /* підказка внизу списку після * */

#define ROWS    4        /* рядків списку на екрані */
#define ROW_H   24
#define ROW_Y0  17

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
	uint8_t  nfresh;             /* номер підставлено з минулого разу: перша цифра замінює його цілком */
	char     num[WX_ROOM_ID_LEN + 1];
	char     room[WX_ROOM_NAME_LEN + 1];
	char     roomId[WX_ROOM_ID_LEN + 1];
	char     users[4];
	char     node[WX_NODE_LEN + 1];
	uint8_t  lsrc;               /* плитка, з якої список: T_LIST / T_SEARCH (з вузла), T_FAV / T_RECENT (з рації) */
	uint8_t  lsel;               /* вибраний рядок на сторінці */
	uint8_t  ltop;               /* перший видимий рядок */
	uint8_t  note;               /* NT_* */
	uint8_t  wantLast;           /* після запиту попередньої сторінки -- стати на останній рядок */
	uint16_t lstart;             /* номер першого запису сторінки на вузлі (від 1) */
	uint16_t ltotal;             /* всього записів (на вузлі або в обраному / останніх) */
	uint16_t pend;               /* start сторінки, що запитано */
	uint16_t lsig;               /* підпис списку в буфері модема: інший -- буфер затерто */
	uint32_t favMask;            /* які рядки сторінки в обраному */
	char     qkey;               /* пошук: клавіша, що гортається (0 -- нічого); її літера вже стоїть останньою в q */
	uint8_t  qidx;
	uint8_t  qmode;              /* SMS_MT_LAT_UP або SMS_MT_NUM: назви кімнат -- латиниця й цифри, кирилиця не потрібна */
	uint32_t qms;                /* час останнього натискання (вікно multitap) */
	char     q[WX_ROOM_NAME_LEN + 1];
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
		iconRgb(IC(k_red), x, y + 1, RGB_RED);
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
		case ER_NOROOM:   return "\xCA""\xB3""\xEC""\xED""\xE0""\xF2""\xE8"" \xED""\xE5""\xEC""\xE0""\xBA";
		case ER_LOST:     return "\xD1""\xEF""\xE8""\xF1""\xEE""\xEA"" \xF1""\xEA""\xE8""\xED""\xF3""\xF2""\xEE";
		default:          return "";
	}
}

static WXU_FAR void card(void)
{
	if (w.req == RQ_DX)
	{
		iconTheme(wxIc_t_antenna, 24, 24, 2, 15, THEME_ITEM_FG_DEFAULT);   /* малюнок -- рядки 2..22 значка: 17..37, до рядка вузла (40) лишається 2 px */
		displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
		displayPrintCore(30, 20, "\xC7""\xE0""\xEF""\xE8""\xF2"" \xE4""\xEE"" \xE2""\xF3""\xE7""\xEB""\xE0", FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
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
		if (((strlen(w.room) * (size_t)efirFonts[EFIR_FONT_20].w) <= (size_t)(W - 1 - 23)) && efirFontCanDraw(w.room))
		{
			efirFontPrint(23, W - 1, 17, w.room, EFIR_FONT_20, false);
		}
		else
		{
			/* аудит 2026-12-28: назва кімнати -- до 16 знаків, а шрифт 10x20 вміщує 13: довша -- 8x16 (16 знаків до x 151), як у списку кімнат */
			displayPrintCore(23, 19, w.room, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
		}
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
		keyHint(2, true, IC(s_link), RGB_GREEN);   /* зелена -- зліва, як на рації */
	}
}

static WXU_FAR void drawWait(void)
{
	uint16_t fr = ysfModemWxFrames();
	uint16_t full = (w.req == RQ_LIST) ? 26u : 6u;   /* список із 20 кімнат -- ~26 кадрів, решта відповідей -- кілька */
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
	keyHint((W - 2 - 31), false, IC(s_x), RGB_RED);   /* червона -- справа, як на рації */
}

/* ---------- список кімнат ---------- */

static WXU_FAR uint16_t listSig(const wxReply_t *r)
{
	uint16_t v = (uint16_t)(r->count + (r->kind << 5));

	for (int i = 0; i < r->count; i++)
	{
		for (int k = 0; r->list[i].id[k] && (k < WX_ROOM_ID_LEN); k++)
		{
			v = (uint16_t)((v * 31u) + (uint8_t)r->list[i].id[k]);
		}
	}
	return v;
}

/* Список у буфері модема, якщо він той самий, що екран заповнив; NULL -- затерто (новий прийом після передачі чи підказки). */
static WXU_FAR wxReply_t *listBuf(void)
{
	wxReply_t *r = ysfModemWxBuf();

	return (r && (r->kind == WX_REPLY_LIST) && (r->count <= WX_LIST_MAX) && (listSig(r) == w.lsig)) ? r : NULL;
}

static WXU_FAR void favMaskOf(const wxReply_t *r)
{
	uint8_t blk[WXR_BYTES];

	wxrLoad(blk);
	w.favMask = 0;
	for (int i = 0; i < r->count; i++)
	{
		if (wxrFind(blk, WXR_FAV, r->list[i].id) >= 0)
		{
			w.favMask |= (1UL << i);
		}
	}
}

static WXU_FAR void listShown(wxReply_t *r)
{
	w.lsig = listSig(r);
	if (w.lsel >= r->count)
	{
		w.lsel = (r->count > 0u) ? (uint8_t)(r->count - 1u) : 0u;
	}
	if (w.lsel < w.ltop)
	{
		w.ltop = w.lsel;
	}
	else if (w.lsel >= (w.ltop + ROWS))
	{
		w.ltop = (uint8_t)(w.lsel - ROWS + 1);
	}
	w.view = V_LIST;
}

/* Обране / останні -- з рації у буфер модема, без запиту до вузла. false -- буфера нема (не той режим). */
static WXU_FAR bool openStored(uint8_t tileNo)
{
	wxReply_t *r = ysfModemWxBuf();
	uint8_t blk[WXR_BYTES];
	int kind = (tileNo == T_FAV) ? WXR_FAV : WXR_RECENT;

	if (r == NULL)
	{
		return false;
	}
	wxrLoad(blk);
	memset(r, 0, sizeof(*r));
	r->kind = WX_REPLY_LIST;
	r->count = (uint8_t)wxrCount(blk, kind);
	for (int i = 0; i < r->count; i++)
	{
		wxrGet(blk, kind, i, &r->list[i]);
	}
	r->total = r->count;
	w.lsrc = tileNo;
	w.lstart = 1;
	w.ltotal = r->count;
	w.favMask = 0;
	for (int i = 0; i < r->count; i++)
	{
		if ((kind == WXR_FAV) || (wxrFind(blk, WXR_FAV, r->list[i].id) >= 0))
		{
			w.favMask |= (1UL << i);
		}
	}
	listShown(r);
	return true;
}

static WXU_FAR void users(char *dst, const char *src)
{
	strncpy(dst, src, 3);
	dst[3] = 0;
	while ((dst[0] == '0') && (dst[1] != 0))
	{
		memmove(dst, &dst[1], strlen(dst));
	}
}

static WXU_FAR void drawRow(int y, const wxRoom_t *rm, bool sel, bool fav)
{
	char buf[WX_ROOM_NAME_LEN + 1];
	themeItem_t fgName = sel ? THEME_ITEM_BG : THEME_ITEM_FG_CHANNEL_NAME;
	themeItem_t fgInfo = sel ? THEME_ITEM_BG : THEME_ITEM_FG_ZONE_NAME;
	themeItem_t bg = sel ? THEME_ITEM_BG_MENU_ITEM_SELECTED : THEME_ITEM_BG;

	if (sel)
	{
		displayThemeApply(THEME_ITEM_BG_MENU_ITEM_SELECTED, THEME_ITEM_BG);
		displayFillRoundRect(1, (int16_t)y, W - 2, ROW_H - 1, 3, true);
	}
	strncpy(buf, rm->name, WX_ROOM_NAME_LEN);
	buf[WX_ROOM_NAME_LEN] = 0;
	displayThemeApply(fgName, bg);
	displayPrintCore(3, (int16_t)y, buf[0] ? buf : rm->id, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);   /* аудит 2026-12-28: на 1 px вище (було y + 1) */

	/* аудит 2026-12-28: назва на 1 px вище, рядок номера й учасників на 1 px нижче -- хвости літер назви (y, g, p, j) шрифту 8x16
	 * сягали рядка номера */
	iconTheme(IC(s_hash), 4, y + 16, fgInfo);
	displayThemeApply(fgInfo, bg);
	displayPrintCore(14, (int16_t)(y + 16), rm->id, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
	if (rm->users[0])
	{
		users(buf, rm->users);
		iconTheme(IC(s_person), 52, y + 16, sel ? THEME_ITEM_BG : THEME_ITEM_FG_CSS_SQL_VALUES);
		displayThemeApply(sel ? THEME_ITEM_BG : THEME_ITEM_FG_CSS_SQL_VALUES, bg);
		displayPrintCore(62, (int16_t)(y + 16), buf, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
	}
	if (fav)
	{
		if (sel)
		{
			iconTheme(IC(s_star), W - 15, y + 6, THEME_ITEM_BG);
		}
		else
		{
			iconRgb(IC(s_star), W - 15, y + 6, 0xE6B400U);
		}
	}
}

static WXU_FAR void drawList(void)
{
	wxReply_t *r = listBuf();
	char buf[24];

	if ((w.lsrc == T_SEARCH) && w.q[0])
	{
		snprintf(buf, sizeof(buf), "\xCF""\xEE""\xF8""\xF3""\xEA"": %s", w.q);
		title(buf);
	}
	else
	{
		title(TILE_NAME[w.lsrc]);
	}
	if ((r == NULL) || (r->count == 0u))
	{
		const char *t = "\xCD""\xB3""\xF7""\xEE""\xE3""\xEE"" \xED""\xE5"" \xE7""\xED""\xE0""\xE9""\xE4""\xE5""\xED""\xEE";
		const char *h = NULL;

		if (w.lsrc == T_FAV)
		{
			t = "\xCE""\xE1""\xF0""\xE0""\xED""\xE5"" \xEF""\xEE""\xF0""\xEE""\xE6""\xED""\xBA";
			h = "* \xF3"" \xF1""\xEF""\xE8""\xF1""\xEA""\xF3"" -- \xE4""\xEE""\xE4""\xE0""\xF2""\xE8";
		}
		else if (w.lsrc == T_RECENT)
		{
			t = "\xD9""\xE5"" \xED""\xE5"" \xEF""\xB3""\xE4""\xEA""\xEB""\xFE""\xF7""\xE0""\xEB""\xE8""\xF1""\xFC";
		}
		else if (w.lsrc == T_LIST)
		{
			t = "\xCA""\xB3""\xEC""\xED""\xE0""\xF2"" \xED""\xE5""\xEC""\xE0""\xBA";
		}
		tile(64, 24, TILE_RGB[w.lsrc], TILE_IC[w.lsrc], false);
		displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
		displayPrintCore(0, 66, t, FONT_SIZE_3, TEXT_ALIGN_CENTER, false);
		if (h)
		{
			displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
			displayPrintCore(0, 88, h, FONT_SIZE_1, TEXT_ALIGN_CENTER, false);
		}
		hintBar();
		return;
	}

	for (int i = 0; (i < ROWS) && ((w.ltop + i) < r->count); i++)
	{
		int n = w.ltop + i;

		drawRow(ROW_Y0 + (i * ROW_H), &r->list[n], (n == w.lsel), ((w.favMask >> n) & 1UL) != 0UL);
	}

	hintBar();
	if (w.note != NT_NONE)
	{
		static const char *const NOTE[] = { "", "\xC4""\xEE""\xE4""\xE0""\xED""\xEE"" \xE2"" \xEE""\xE1""\xF0""\xE0""\xED""\xE5", "\xCF""\xF0""\xE8""\xE1""\xF0""\xE0""\xED""\xEE"" \xE7"" \xEE""\xE1""\xF0""\xE0""\xED""\xEE""\xE3""\xEE", "\xCE""\xE1""\xF0""\xE0""\xED""\xE5"": \xE2""\xE6""\xE5"" 10" };

		displayThemeApply((w.note == NT_FULL) ? THEME_ITEM_FG_ERROR_NOTIFICATION : THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
		displayPrintCore(0, H - 9, NOTE[w.note], FONT_SIZE_1, TEXT_ALIGN_CENTER, false);
		return;
	}
	keyHint(2, true, IC(s_link), RGB_GREEN);
	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayPrintCore(46, H - 9, "*", FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
	iconTheme(IC(arrow), 54, H - 8, THEME_ITEM_FG_DECORATION);
	iconRgb(IC(s_star), 64, H - 11, 0xE6B400U);
	snprintf(buf, sizeof(buf), "%u/%u", (unsigned)(w.lstart + w.lsel), (unsigned)w.ltotal);
	displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	displayPrintCore(0, H - 9, buf, FONT_SIZE_1, TEXT_ALIGN_RIGHT, false);
}

static WXU_FAR void drawSearch(void)
{
	int cw = efirFonts[EFIR_FONT_20].w;
	int n = (int)strlen(w.q);
	int cur = ((w.qkey != 0) && (n > 0)) ? (n - 1) : n;   /* курсор -- під літерою, що гортається, або за текстом */
	int x0;
	const char *lbl = smsMtModeLabel(w.qmode);
	int16_t chipW = (int16_t)((strlen(lbl) * 6U) + 4U);

	title(TILE_NAME[T_SEARCH]);
	tile(64, 22, TILE_RGB[T_SEARCH], wxIc_t_search, false);
	x0 = (n <= 14) ? ((W - (14 * cw)) / 2) : (W - (n * cw));   /* 14 літер -- на всю ширину; довше -- видно кінець */
	displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
	efirFontPrint((int16_t)x0, W - 1, 64, w.q, EFIR_FONT_20, false);
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	if (cur < WX_ROOM_NAME_LEN)
	{
		displayFillRect((int16_t)(x0 + (cur * cw)), 86, (int16_t)(cw - 2), 2, false);
	}
	displayThemeApply(THEME_ITEM_FG_OPTIONS_VALUE, THEME_ITEM_BG);
	if (w.qkey != 0)
	{
		uiSmsKeyHintMap(smsMtKeyMap(w.qmode, w.qkey), (int)w.qidx, 24, 96);   /* літери клавіші, що гортається, -- як у повідомленнях */
	}
	else
	{
		displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
		displayPrintCore(0, 96, "\xCF""\xEE""\xF7""\xE0""\xF2""\xEE""\xEA"" \xED""\xE0""\xE7""\xE2""\xE8"" \xEA""\xB3""\xEC""\xED""\xE0""\xF2""\xE8", FONT_SIZE_1, TEXT_ALIGN_CENTER, false);
	}
	hintBar();
	const int16_t cx = (int16_t)((n > 0) ? 38 : 2);   /* зелена «шукати» -- зліва, як на рації; режим вводу -- за нею */

	if (n > 0)
	{
		keyHint(2, true, IC(s_search), RGB_GREEN);
	}
	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(cx, H - 10, chipW, 9, false);
	displayPrintCore((int16_t)(cx + 2), H - 9, lbl, FONT_SIZE_1, TEXT_ALIGN_LEFT, true);
	displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
	displayPrintCore((int16_t)(cx + chipW + 4), H - 9, "#:\xF0""\xE5""\xE6""\xE8""\xEC", FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
}

static WXU_FAR void draw(void)
{
	displayThemeResetToDefault();
	displayClearBuf();
	switch (w.view)
	{
		case V_NUMBER: drawNumber(); break;
		case V_WAIT:   drawWait();   break;
		case V_LIST:   drawList();   break;
		case V_SEARCH: drawSearch(); break;
		default:       drawTiles();  break;
	}
	displayThemeResetToDefault();
	displayRender();
}

/* ---------- запити ---------- */

static WXU_FAR void askAt(uint8_t rq, wxCmd_t cmd, const char *arg, uint16_t start)
{
	if (ysfMyCall()[0] == 0)
	{
		w.err = ER_NOCALL;
		w.view = V_TILES;
		soundSetMelody(MELODY_ERROR_BEEP);
		return;
	}
	if (ysfModemWxRequest(cmd, arg, start) == false)
	{
		soundSetMelody(MELODY_ERROR_BEEP);
		return;
	}
	w.req = rq;
	w.err = ER_NONE;
	w.lastSt = YSF_WX_QUEUED;
	w.lastFr = 0;
	w.pend = start;
	w.view = (rq == RQ_DX) ? V_TILES : V_WAIT;
}

static WXU_FAR void ask(uint8_t rq, wxCmd_t cmd, const char *arg)
{
	askAt(rq, cmd, arg, 0);
}

/* Сторінка списку / пошуку з вузла: start -- номер першого запису (від 1). */
static WXU_FAR void askPage(uint16_t start, bool last)
{
	w.wantLast = last ? 1u : 0u;
	askAt(RQ_LIST, (w.lsrc == T_SEARCH) ? WX_CMD_SEARCH : WX_CMD_LIST, (w.lsrc == T_SEARCH) ? w.q : NULL, start);
}

/* Підключитися до кімнати з рядка списку. */
static WXU_FAR void connectTo(const wxRoom_t *rm)
{
	strncpy(w.num, rm->id, WX_ROOM_ID_LEN);
	w.num[WX_ROOM_ID_LEN] = 0;
	w.nlen = (uint8_t)strlen(w.num);
	ask(RQ_CONN, WX_CMD_CONNECT, w.num);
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

			uint8_t rq = w.req;

			w.req = RQ_NONE;
			w.view = V_TILES;
			ysfModemWxCancel();
			if (r && (rq == RQ_LIST))
			{
				wxReply_t *b = ysfModemWxBuf();

				if (b)
				{
					w.lstart = (w.pend > 0u) ? w.pend : 1u;
					w.ltotal = (b->total > 0u) ? b->total : b->count;
					if ((w.lstart + b->count - 1u) > w.ltotal)
					{
						w.ltotal = (uint16_t)(w.lstart + b->count - 1u);
					}
					w.lsel = (w.wantLast && (b->count > 0u)) ? (uint8_t)(b->count - 1u) : 0u;
					w.ltop = 0;
					w.note = NT_NONE;
					favMaskOf(b);
					listShown(b);
				}
			}
			else if (r)
			{
				copyStatus(r);
				if ((rq == RQ_CONN) && (r->state != WX_ST_LINKED))
				{
					w.err = ER_NOROOM;
				}
				else if ((rq == RQ_CONN) && r->room.id[0])
				{
					uint8_t blk[WXR_BYTES];

					wxrLoad(blk);
					wxrRecentPush(blk, &r->room);   /* «Останні» -- кімнати, куди справді підключився */
					(void)wxrSave(blk);
				}
			}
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

/* Його прохання 2026-12-26: у YSF # відкриває WIRES-X (раніше -- довге 0; набір TG/контакту DMR у YSF нічого не дає). SK2 + # (контакти DMR) у YSF не діє. */
WXU_FAR bool uiWiresXHashKey(bool sk2)
{
	if (ysfIsCurrent() == false)
	{
		return false;
	}
	if (sk2)
	{
		soundSetMelody(MELODY_ERROR_BEEP);
	}
	else
	{
		uiWiresXOpen();
	}
	return true;
}

static WXU_FAR void wxClose(void)
{
	keypadAlphaEnable = false;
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
			w.num[WX_ROOM_ID_LEN] = 0;
			w.nlen = (uint8_t)strlen(w.num);   /* останній номер лишається: зелена -- спробувати ще раз, цифра -- набрати новий */
			w.nfresh = (w.nlen > 0u) ? 1u : 0u;
			w.err = ER_NONE;
			w.view = V_NUMBER;
			break;
		case T_UNLINK:
			ask(RQ_DISC, WX_CMD_DISCONNECT, NULL);
			break;
		case T_LIST:
			w.lsrc = T_LIST;
			w.err = ER_NONE;
			askPage(1, false);
			break;
		case T_SEARCH:
			w.err = ER_NONE;
			w.qkey = 0;                 /* попередній запит лишається: червона стирає */
			w.qidx = 0;
			if (w.qmode != SMS_MT_NUM)
			{
				w.qmode = SMS_MT_LAT_UP;
			}
			keypadAlphaEnable = false;  /* набір -- як у повідомленнях (sms_multitap), клавіші сирі */
			w.view = V_SEARCH;
			break;
		case T_FAV:
		case T_RECENT:
			w.err = ER_NONE;
			w.note = NT_NONE;
			w.lsel = 0;
			w.ltop = 0;
			if (openStored(w.sel) == false)
			{
				soundSetMelody(MELODY_ERROR_BEEP);
			}
			break;
		default:
			break;
	}
}

static WXU_FAR void qCommit(void)
{
	if (w.qkey != 0)
	{
		smsMt_t mt = { w.qkey, w.qidx };
		int16_t p = (int16_t)(strlen(w.q) - 1U);

		smsMtCommit(&mt, &p);
		w.qkey = 0;
		w.qidx = 0;
	}
}

static WXU_FAR void searchKeys(uiEvent_t *ev)
{
	char k = (char)ev->keys.key;
	bool text = ((k >= '0') && (k <= '9')) || (k == '*');

	if ((w.qkey != 0) && (k != 0) && (ev->keys.event & KEY_MOD_PRESS) && (text == false) && (k != KEY_HASH) && (k != KEY_LEFT) && (k != KEY_RED))
	{
		qCommit();   /* інша клавіша підтверджує літеру, що гортається */
	}
	if (text)
	{
		smsMt_t mt = { w.qkey, w.qidx };
		int16_t p = (int16_t)strlen(w.q);
		uint32_t now = ticksGetMillis();
		bool same;

		if ((ev->keys.event & KEY_MOD_LONG) || ((ev->keys.event & KEY_MOD_PRESS) == 0) || (smsMtKeyMap(w.qmode, k) == NULL))
		{
			return;
		}
		if (mt.key != 0)
		{
			p--;
		}
		same = (mt.key == k) && ((now - w.qms) < SMS_MT_TIMEOUT_MS);
		if (smsMtKey(&mt, w.qmode, k, same, w.q, &p, WX_ROOM_NAME_LEN) == 1)
		{
			w.qms = now;
		}
		w.qkey = mt.key;
		w.qidx = mt.idx;
		return;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH))
	{
		qCommit();
		w.qmode = (w.qmode == SMS_MT_LAT_UP) ? (uint8_t)SMS_MT_NUM : (uint8_t)SMS_MT_LAT_UP;   /* лише «ABC» і «123» */
		return;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_LEFT) || KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		if (w.q[0] || w.qkey)
		{
			smsMt_t mt = { w.qkey, w.qidx };
			int16_t p = (int16_t)strlen(w.q);

			if (mt.key != 0)
			{
				p--;
			}
			smsMtBackspace(&mt, w.q, &p);
			w.qkey = mt.key;
			w.qidx = mt.idx;
		}
		else if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			w.view = V_TILES;
		}
		return;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		size_t n;

		qCommit();
		n = strlen(w.q);
		while ((n > 0u) && (w.q[n - 1u] == ' '))
		{
			w.q[--n] = 0;
		}
		if (n == 0u)
		{
			soundSetMelody(MELODY_ERROR_BEEP);
			return;
		}
		w.lsrc = T_SEARCH;
		askPage(1, false);
	}
}

static WXU_FAR void listKeys(uiEvent_t *ev)
{
	wxReply_t *r = listBuf();
	int step = 0;

	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		w.view = V_TILES;
		return;
	}
	if (r == NULL)
	{
		if ((w.lsrc == T_FAV) || (w.lsrc == T_RECENT))
		{
			(void)openStored(w.lsrc);   /* буфер затерто -- обране й останні просто читаємо знову */
			return;
		}
		w.err = ER_LOST;
		w.view = V_TILES;
		return;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_DOWN) || KEYCHECK_PRESS(ev->keys, KEY_RIGHT))
	{
		step = 1;
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_UP) || KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		step = -1;
	}
	if (step != 0)
	{
		w.note = NT_NONE;
		if (r->count == 0u)
		{
			return;
		}
		if (step > 0)
		{
			if ((w.lsel + 1u) < r->count)
			{
				w.lsel++;
			}
			else if (((w.lsrc == T_LIST) || (w.lsrc == T_SEARCH)) && ((w.lstart + r->count - 1u) < w.ltotal))
			{
				askPage((uint16_t)(w.lstart + r->count), false);   /* наступна сторінка з вузла */
				return;
			}
			else if (((w.lsrc == T_LIST) || (w.lsrc == T_SEARCH)) && (w.lstart > 1u))
			{
				askPage(1, false);   /* з останньої кімнати -- на першу (перша сторінка з вузла) */
				return;
			}
			else
			{
				w.lsel = 0;          /* з останньої -- на першу */
			}
		}
		else
		{
			if (w.lsel > 0u)
			{
				w.lsel--;
			}
			else if (((w.lsrc == T_LIST) || (w.lsrc == T_SEARCH)) && (w.lstart > 1u))
			{
				askPage((uint16_t)((w.lstart > WX_LIST_MAX) ? (w.lstart - WX_LIST_MAX) : 1u), true);
				return;
			}
			else if (((w.lsrc == T_LIST) || (w.lsrc == T_SEARCH)) && ((w.lstart + r->count - 1u) < w.ltotal))
			{
				askPage((uint16_t)((((w.ltotal - 1u) / WX_LIST_MAX) * WX_LIST_MAX) + 1u), true);   /* з першої -- на останню (остання сторінка з вузла) */
				return;
			}
			else
			{
				w.lsel = (uint8_t)(r->count - 1u);   /* з першої -- на останню */
			}
		}
		listShown(r);
		return;
	}
	if (r->count == 0u)
	{
		return;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		w.note = NT_NONE;
		connectTo(&r->list[w.lsel]);
		return;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_STAR))
	{
		uint8_t blk[WXR_BYTES];
		int res;

		wxrLoad(blk);
		res = wxrFavToggle(blk, &r->list[w.lsel]);
		if (res == WXR_FULL)
		{
			w.note = NT_FULL;
			soundSetMelody(MELODY_ERROR_BEEP);
			return;
		}
		if (wxrSave(blk) == false)
		{
			soundSetMelody(MELODY_ERROR_BEEP);
			return;
		}
		soundSetMelody(MELODY_ACK_BEEP);
		w.note = (res == WXR_ADDED) ? NT_ADDED : NT_REMOVED;
		if ((res == WXR_REMOVED) && (w.lsrc == T_FAV))
		{
			(void)openStored(T_FAV);   /* з обраного рядок зникає */
			w.note = NT_REMOVED;
		}
		else
		{
			w.favMask ^= (1UL << w.lsel);
		}
	}
}

static WXU_FAR void keys(uiEvent_t *ev)
{
	if (w.view == V_SEARCH)
	{
		searchKeys(ev);
		return;
	}
	if (w.view == V_LIST)
	{
		listKeys(ev);
		return;
	}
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
			w.nfresh = 0;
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
		else if (KEYCHECK_SHORTUP_NUMBER(ev->keys) && w.nfresh)
		{
			w.nfresh = 0;
			w.num[0] = (char)ev->keys.key;
			w.num[1] = 0;
			w.nlen = 1;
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
	}
}

WXU_FAR menuStatus_t uiWiresX(uiEvent_t *ev, bool isFirstRun)
{
	if (isFirstRun)
	{
		keypadAlphaEnable = false;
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
