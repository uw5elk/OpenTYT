/*
 * R139-MENUGRID: головне меню плитками 4x2 (ENABLE_MENU_GRID=1). Без прапорця -- звичайний список, код плиток не компілюється.
 *
 * Тут лише геометрія й розкладка «позиція пункту -> сторінка й комірка» (чистий C, без залежностей -- перевіряє
 * tools/test_r139menugrid.py). Малювання -- menuDisplayMenuList.c, значки -- menu_grid_icons.h.
 */
#ifndef _OPENGD77_MENU_GRID_H_
#define _OPENGD77_MENU_GRID_H_

#if defined(ENABLE_MENU_GRID) && defined(PLATFORM_MDUV380)   /* екран 160x128, кольоровий */
#define MENU_GRID_ENABLED
#endif

#if defined(MENU_GRID_ENABLED)

void uiUtilityRenderMenuStatus(void);   /* uiUtilities.c: статус-рядок y=0..15 */

#define MENU_GRID_COLUMNS        4
#define MENU_GRID_ROWS           2
#define MENU_GRID_PER_PAGE       (MENU_GRID_COLUMNS * MENU_GRID_ROWS)

#define MENU_GRID_STATUS_HEIGHT 16   /* статус-рядок y=0..15 */
#define MENU_GRID_TILE          32
#define MENU_GRID_TILE_RADIUS    5
#define MENU_GRID_X              4   /* x = 4, 44, 84, 124 */
#define MENU_GRID_X_STEP        40
#define MENU_GRID_Y             19   /* y = 19, 58 */
#define MENU_GRID_Y_STEP        39
#define MENU_GRID_ICON_OFFSET    4
#define MENU_GRID_FRAME          2   /* товщина рамки вибраної плитки */
#define MENU_GRID_FRAME_GAP      1   /* проміжок тлом між рамкою й плиткою */
#define MENU_GRID_NAME_Y        98
#define MENU_GRID_DOTS_Y       120
#define MENU_GRID_DOT            4
#define MENU_GRID_DOT_STEP       8

static inline int menuGridPageCount(int numItems)
{
	return (numItems + MENU_GRID_PER_PAGE - 1) / MENU_GRID_PER_PAGE;
}

static inline int menuGridPageOf(int index)
{
	return index / MENU_GRID_PER_PAGE;
}

static inline int menuGridCellOf(int index)
{
	return index % MENU_GRID_PER_PAGE;
}

static inline int menuGridCellX(int cell)
{
	return MENU_GRID_X + ((cell % MENU_GRID_COLUMNS) * MENU_GRID_X_STEP);
}

static inline int menuGridCellY(int cell)
{
	return MENU_GRID_Y + ((cell / MENU_GRID_COLUMNS) * MENU_GRID_Y_STEP);
}

#endif   /* MENU_GRID_ENABLED */

#endif
