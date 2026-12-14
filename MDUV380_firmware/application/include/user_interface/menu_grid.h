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

/* R140: валкодер (у меню -- KEY_RIGHT за годинниковою / KEY_LEFT проти) гортає списки так само, як ▼ / ▲. Разом із плитками
 * (ENABLE_MENU_GRID); без прапорця обидва макроси -- дослівно стокові умови, типова збірка не змінюється.
 * _IF -- для екранів, де ◄► в частині станів мають свою дію: cond -- чи гортати валкодером у цьому стані. */
#if defined(MENU_GRID_ENABLED)
#define KNOB_LIST_DOWN(keys)          (KEYCHECK_PRESS(keys, KEY_DOWN) || KEYCHECK_PRESS(keys, KEY_RIGHT))
#define KNOB_LIST_UP(keys)            (KEYCHECK_PRESS(keys, KEY_UP) || KEYCHECK_PRESS(keys, KEY_LEFT))
#define KNOB_LIST_DOWN_IF(keys, cond) (KEYCHECK_PRESS(keys, KEY_DOWN) || ((cond) && KEYCHECK_PRESS(keys, KEY_RIGHT)))
#define KNOB_LIST_UP_IF(keys, cond)   (KEYCHECK_PRESS(keys, KEY_UP) || ((cond) && KEYCHECK_PRESS(keys, KEY_LEFT)))
#else
#define KNOB_LIST_DOWN(keys)          KEYCHECK_PRESS(keys, KEY_DOWN)
#define KNOB_LIST_UP(keys)            KEYCHECK_PRESS(keys, KEY_UP)
#define KNOB_LIST_DOWN_IF(keys, cond) KEYCHECK_PRESS(keys, KEY_DOWN)
#define KNOB_LIST_UP_IF(keys, cond)   KEYCHECK_PRESS(keys, KEY_UP)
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

/* R146-GRIDNAV: ▲ (dir = -1) / ▼ (dir = 1) -- змійкою по колонках: на сторінці комірки 0, 4, 1, 5, 2, 6, 3, 7 (колонка згори вниз, тоді
 * наступна), після останньої -- наступна сторінка, по колу. Комірки, яких на неповній сторінці нема, пропускаються. numItems > 0.
 * pos -- номер комірки в цьому порядку, наскрізно по сторінках; target -- індекс пункту в тій комірці. */
static inline int menuGridColumnStep(int index, int numItems, int dir)
{
	int slots = menuGridPageCount(numItems) * MENU_GRID_PER_PAGE;
	int cell = menuGridCellOf(index);
	int pos = (menuGridPageOf(index) * MENU_GRID_PER_PAGE) + ((cell % MENU_GRID_COLUMNS) * MENU_GRID_ROWS) + (cell / MENU_GRID_COLUMNS);
	int target;

	do
	{
		pos = (pos + dir + slots) % slots;
		target = (menuGridPageOf(pos) * MENU_GRID_PER_PAGE) + ((menuGridCellOf(pos) % MENU_GRID_ROWS) * MENU_GRID_COLUMNS) + (menuGridCellOf(pos) / MENU_GRID_ROWS);
	} while (target >= numItems);

	return target;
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
