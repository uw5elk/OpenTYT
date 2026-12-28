/*
 * uiGm.c -- екран Group Monitor на каналі YSF (довге * ; 2026-12-26).
 *
 * Хто з групи поруч: учасники, чиї маяки GM прийнято (FT1D тощо), найсвіжіші зверху -- позивний, відстань і напрям (якщо маяк
 * мав позицію, а своя позиція задана), DG-ID і скільки часу тому. Дані -- з «Останніх абонентів» (записи YSF з позначкою GM),
 * своєї пам'яті екран не має.
 * Поки екран відкрито, рація сама шле свій маяк GM кожні 30 с (без позиції), зелена -- маяк зараз. Червона -- вийти.
 *
 * Згенеровано з tools/uiGm.tpl: python3 /tmp/gmgen/gen.py tools/uiGm.tpl application/source/user_interface/uiGm.c (рядки "..." -> cp1251).
 */
#include "user_interface/menuSystem.h"

#if defined(YSF_GM_ENABLED)

#include "user_interface/uiGlobals.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/wiresx_icons.h"
#include "functions/ysf.h"
#include "functions/ysf_modem.h"
#include "functions/lc_distance.h"
#include "functions/settings.h"
#include "functions/ticks.h"
#include "io/keyboard.h"
#include <string.h>
#include <stdio.h>

#define W 160
#define H 128
#define GMU_FAR __attribute__((section(".sfr_test_text")))   /* код екрана -- після кодека */
#define IC(n) wxIc_##n, WXIC_##n##_W, WXIC_##n##_H

#define ROWS    4
#define ROW_H   24
#define ROW_Y0  17
#define RGB_GREEN  0x00C000U
#define RGB_RED    0xFF0000U

static struct
{
	uint8_t  top;       /* перший показаний рядок */
	uint8_t  sel;
	uint32_t drawnS;    /* секунда останнього малювання (вік і відлік маяка) */
} g;

static GMU_FAR bool isGm(const LinkItem_t *it)
{
	return LH_ITEM_IS_YSF(it) && (it->receivedTS == LH_YSF_GM_MARK);
}

static GMU_FAR int countGm(void)
{
	int n = 0;

	for (const LinkItem_t *it = LinkHead; it != NULL; it = it->next)
	{
		if ((it->id != 0) && isGm(it))
		{
			n++;
		}
	}
	return n;
}

static GMU_FAR const LinkItem_t *gmAt(int idx)
{
	for (const LinkItem_t *it = LinkHead; it != NULL; it = it->next)
	{
		if ((it->id != 0) && isGm(it) && (idx-- == 0))
		{
			return it;
		}
	}
	return NULL;
}

static GMU_FAR void iconRgb(const uint8_t *b, int iw, int ih, int x, int y, uint32_t rgb)
{
	uint16_t fg, bg;

	displayThemeResetToDefault();
	displayGetForegroundAndBackgroundColours(&fg, &bg);
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(rgb), bg);
	displayDrawXBitmap(x, y, b, iw, ih, true);
}

static GMU_FAR void fmtAgo(char *buf, size_t n, uint32_t ms)
{
	uint32_t s = ms / 1000U;

	if (s < 60U)
	{
		snprintf(buf, n, "%u \xF1""", (unsigned)s);
	}
	else if (s < 3600U)
	{
		snprintf(buf, n, "%u \xF5""\xE2""", (unsigned)(s / 60U));
	}
	else
	{
		snprintf(buf, n, "%u \xE3""\xEE""\xE4""", (unsigned)(s / 3600U));
	}
}

static GMU_FAR void drawRow(int y, const LinkItem_t *it, bool sel, uint32_t now)
{
	char buf[40], dist[LC_DIST_LABEL_SIZE], ago[12];
	themeItem_t fgName = sel ? THEME_ITEM_BG : THEME_ITEM_FG_CHANNEL_NAME;
	themeItem_t fgInfo = sel ? THEME_ITEM_BG : THEME_ITEM_FG_ZONE_NAME;
	themeItem_t bg = sel ? THEME_ITEM_BG_MENU_ITEM_SELECTED : THEME_ITEM_BG;
	uint16_t bearing = 0;
	bool bearingKnown = false;
	bool haveDist;

	if (sel)
	{
		displayThemeApply(THEME_ITEM_BG_MENU_ITEM_SELECTED, THEME_ITEM_BG);
		displayFillRoundRect(1, (int16_t)y, W - 2, ROW_H - 1, 3, true);
	}
	snprintf(buf, sizeof(buf), "%.10s", it->contact);
	displayThemeApply(fgName, bg);
	displayPrintCore(3, (int16_t)(y + 1), buf, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);

	haveDist = lcDistLabel(dist, sizeof(dist), settingsLocationIsValid(), settingsLocationGetLatitude(), settingsLocationGetLongitude(),
			it->locationLat, it->locationLon, &bearing, &bearingKnown);
	if (haveDist)
	{
		int16_t right = (int16_t)(W - (bearingKnown ? 16 : 4));

		displayThemeApply(sel ? THEME_ITEM_BG : THEME_ITEM_FG_CSS_SQL_VALUES, bg);
		displayPrintCore((int16_t)(right - (int16_t)(strlen(dist) * 8)), (int16_t)(y + 1), dist, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
		if (bearingKnown)
		{
			lcDistArrow_t a;

			lcDistArrowGeom(&a, W, (int16_t)(y + 1), 16, bearing);
			displayFillTriangle(a.g.tx, a.g.ty, a.g.lx, a.g.ly, a.g.nx, a.g.ny, true);
			displayFillTriangle(a.g.tx, a.g.ty, a.g.rx, a.g.ry, a.g.nx, a.g.ny, true);
		}
	}

	fmtAgo(ago, sizeof(ago), (now - it->time));
	snprintf(buf, sizeof(buf), haveDist ? "DG-ID %u  %s" : "DG-ID %u  %s \xE1""\xE5""\xE7"" \xEF""\xEE""\xE7""\xE8""\xF6""\xB3""\xBF""", (unsigned)(it->talkGroupOrPcId & 0xFFU), ago);
	/* аудит 2026-12-28: «DG-ID 99  12 хв без позиції» -- 27 знаків по 6 px з x 4 не влазить у 160: спершу один пробіл після DG-ID,
	 * а якщо й так задовго (години) -- без «без позиції» */
	if (((strlen(buf) * 6U) + 4U) > W)
	{
		snprintf(buf, sizeof(buf), haveDist ? "DG-ID %u %s" : "DG-ID %u %s \xE1""\xE5""\xE7"" \xEF""\xEE""\xE7""\xE8""\xF6""\xB3""\xBF""", (unsigned)(it->talkGroupOrPcId & 0xFFU), ago);
		if (((strlen(buf) * 6U) + 4U) > W)
		{
			snprintf(buf, sizeof(buf), "DG-ID %u %s", (unsigned)(it->talkGroupOrPcId & 0xFFU), ago);
		}
	}
	displayThemeApply(fgInfo, bg);
	displayPrintCore(4, (int16_t)(y + 15), buf, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
}

static GMU_FAR void draw(void)
{
	uint32_t now = ticksGetMillis();
	int n = countGm();
	int16_t next = ysfModemGmNextS();
	char buf[24];

	g.drawnS = now / 1000U;
	displayClearBuf();
	displayThemeApply(THEME_ITEM_BG_MENU_NAME, THEME_ITEM_COLOUR_NONE);
	displayFillRect(0, 0, W, 16, false);
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawFastHLine(0, 15, W, true);
	displayThemeApply(THEME_ITEM_FG_MENU_NAME, THEME_ITEM_BG_MENU_NAME);
	displayPrintCore(0, 4, "Group Monitor", FONT_SIZE_2, TEXT_ALIGN_CENTER, false);

	if (g.sel >= n)
	{
		g.sel = (uint8_t)((n > 0) ? (n - 1) : 0);
	}
	if (g.sel < g.top)
	{
		g.top = g.sel;
	}
	else if (g.sel >= (g.top + ROWS))
	{
		g.top = (uint8_t)(g.sel - ROWS + 1);
	}

	if (n == 0)
	{
		displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		displayPrintCore(0, 44, "\xD9""\xE5"" \xED""\xB3""\xEA""\xEE""\xE3""\xEE"" \xED""\xE5"" \xF7""\xF3""\xF2""\xE8""", FONT_SIZE_3, TEXT_ALIGN_CENTER, false);
		displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
		displayPrintCore(0, 68, "\xD2""\xF3""\xF2"" \xE7""'\xFF""\xE2""\xEB""\xFF""\xF2""\xFC""\xF1""\xFF"" \xF3""\xF7""\xE0""\xF1""\xED""\xE8""\xEA""\xE8""", FONT_SIZE_1, TEXT_ALIGN_CENTER, false);
		displayPrintCore(0, 80, "\xE3""\xF0""\xF3""\xEF""\xE8"" \xE7"" \xF3""\xE2""\xB3""\xEC""\xEA""\xED""\xE5""\xED""\xE8""\xEC"" GM", FONT_SIZE_1, TEXT_ALIGN_CENTER, false);
	}
	else
	{
		for (int r = 0; r < ROWS; r++)
		{
			const LinkItem_t *it = gmAt(g.top + r);

			if (it == NULL)
			{
				break;
			}
			drawRow(ROW_Y0 + (r * ROW_H), it, ((g.top + r) == g.sel), now);
		}
	}

	/* низ -- як клавіші на рації (2026-12-27, його прохання): зліва зелена -> маяк зараз, справа червона -> вийти; між ними -- стан
	 * свого маяка */
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawFastHLine(0, H - 12, W, true);
	iconRgb(IC(k_green), 2, H - 8, RGB_GREEN);
	iconRgb(IC(k_red), (W - 24), H - 8, RGB_RED);
	iconRgb(IC(s_x), (W - 10), H - 9, RGB_RED);
	displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG);
	displayPrintCore(16, H - 9, "TX", FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
	if (next < 0)
	{
		snprintf(buf, sizeof(buf), "\xE1""\xE5""\xE7"" \xEF""\xEE""\xE7""\xE8""\xE2""\xED""\xEE""\xE3""\xEE""");
	}
	else if ((next == 0) || (ysfModemWxState() == YSF_WX_SENDING) || (ysfModemWxState() == YSF_WX_QUEUED))
	{
		snprintf(buf, sizeof(buf), "\xEC""\xE0""\xFF""\xEA"" \xE7""\xE0""\xF0""\xE0""\xE7""");
	}
	else
	{
		snprintf(buf, sizeof(buf), "\xEC""\xE0""\xFF""\xEA"" \xE7""\xE0"" %u \xF1""", (unsigned)next);
	}
	displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
	const int16_t bx = (int16_t)(W - 28 - (int16_t)(strlen(buf) * 6));   /* стан маяка -- впритул до червоної */

	displayPrintCore(bx, H - 9, buf, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
	if (n > ROWS)
	{
		snprintf(buf, sizeof(buf), "%u/%u", (unsigned)(g.sel + 1), (unsigned)n);
		if ((34 + (int16_t)(strlen(buf) * 6) + 4) <= bx)   /* номер у списку -- після «TX», якщо є місце */
		{
			displayPrintCore(34, H - 9, buf, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
		}
	}
	displayRender();
	displayThemeResetToDefault();
}

GMU_FAR void uiGmOpen(void)
{
	menuSystemPushNewMenu(MENU_YSF_GM);
}

/* Довге * на каналі чи VFO: true -- це YSF (і не SK2), Group Monitor відкрито. Спільне для обох екранів (його прохання 2026-12-26: у VFO -- як на каналі). */
GMU_FAR bool uiGmLongStar(bool sk2)
{
	if (sk2 || (ysfIsCurrent() == false))
	{
		return false;
	}
	uiGmOpen();
	return true;
}

static GMU_FAR void gmClose(void)
{
	ysfModemGmBeacon(false);
	if (menuSystemGetCurrentMenuNumber() == MENU_YSF_GM)
	{
		menuSystemPopPreviousMenu();
	}
}

GMU_FAR menuStatus_t uiGm(uiEvent_t *ev, bool isFirstRun)
{
	int n;

	if (isFirstRun)
	{
		keypadAlphaEnable = false;
		g.top = g.sel = 0;
		ysfModemGmBeacon(true);
		draw();
		return MENU_STATUS_SUCCESS;
	}
	if (ysfIsCurrent() == false)
	{
		gmClose();   /* канал змінено: GM -- лише на YSF */
		return MENU_STATUS_SUCCESS;
	}
	if ((ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		draw();
		return MENU_STATUS_SUCCESS;
	}
	if ((ev->events & KEY_EVENT) == 0)
	{
		if ((ticksGetMillis() / 1000U) != g.drawnS)
		{
			draw();   /* раз на секунду: вік учасників і відлік маяка */
		}
		return MENU_STATUS_SUCCESS;
	}
	n = countGm();
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		gmClose();
		return MENU_STATUS_SUCCESS;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		ysfModemGmBeaconNow();
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_DOWN) && (n > 0))
	{
		g.sel = (uint8_t)((g.sel + 1) % n);
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_UP) && (n > 0))
	{
		g.sel = (uint8_t)((g.sel + n - 1) % n);
	}
	draw();
	return MENU_STATUS_SUCCESS;
}

#endif /* YSF_GM_ENABLED */
