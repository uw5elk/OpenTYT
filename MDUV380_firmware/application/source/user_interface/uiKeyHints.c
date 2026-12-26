/*
 * uiKeyHints.c -- підказки клавіш значками. Див. user_interface/uiKeyHints.h.
 */
#include "user_interface/uiKeyHints.h"

#if defined(KEY_HINTS)

#include "user_interface/uiKeyHints_icons.h"
#include "hardware/HX8353E.h"

#if defined(ENABLE_RODATA_AFTER_CODEC_LD)
#define KH_FAR __attribute__((section(".sfr_test_text"), noinline))
#else
#define KH_FAR
#endif

#define KH_RGB_GREEN 0x00C000U
#define KH_RGB_RED   0xFF0000U
#define KH_GAP       1
#define KH_ITEM_GAP  6

typedef struct { const uint8_t *b; uint8_t w, h; } khIc_t;
#define IC(n) { khIc_##n, KHIC_##n##_W, KHIC_##n##_H }

static const khIc_t KEYS[] = { IC(kgreen), IC(kred), IC(kup), IC(kdown), IC(kleft) };
static const khIc_t ACTS[] = { IC(check), IC(cross), IC(person), IC(keys), IC(del), IC(back), IC(send), IC(tmpl) };
static const khIc_t ARROW = IC(arrow);

static KH_FAR void drawRgb(const khIc_t *ic, int16_t x, int16_t y, uint32_t rgb)
{
	uint16_t fg, bg;

	displayThemeResetToDefault();
	displayGetForegroundAndBackgroundColours(&fg, &bg);
	displaySetForegroundAndBackgroundColours(displayConvertRGB888ToNative(rgb), bg);
	displayDrawXBitmap(x, y, ic->b, ic->w, ic->h, true);
	displayThemeResetToDefault();
}

static KH_FAR void drawTheme(const khIc_t *ic, int16_t x, int16_t y, themeItem_t fg)
{
	displayThemeApply(fg, THEME_ITEM_BG);
	displayDrawXBitmap(x, y, ic->b, ic->w, ic->h, true);
	displayThemeResetToDefault();
}

KH_FAR int16_t uiKeyHintWidth(khKey_t k, khAct_t a)
{
	return (int16_t)(KEYS[k].w + KH_GAP + ARROW.w + KH_GAP + 1 + ACTS[a].w);
}

KH_FAR int16_t uiKeyHint(int16_t x, int16_t y, khKey_t k, khAct_t a)
{
	const khIc_t *ki = &KEYS[k];
	const khIc_t *ai = &ACTS[a];

	/* значки -- по центру рядка 9 px */
	if (k == KH_K_GREEN)
	{
		drawRgb(ki, x, (int16_t)(y + 1), KH_RGB_GREEN);   /* клавіша -- суцільний прямокутник її кольору */
	}
	else if (k == KH_K_RED)
	{
		drawRgb(ki, x, (int16_t)(y + 1), KH_RGB_RED);
	}
	else
	{
		drawTheme(ki, x, (int16_t)(y + ((9 - ki->h) / 2)), THEME_ITEM_FG_DEFAULT);
	}
	x = (int16_t)(x + ki->w + KH_GAP);
	drawTheme(&ARROW, x, (int16_t)(y + 2), THEME_ITEM_FG_DECORATION);
	x = (int16_t)(x + ARROW.w + KH_GAP + 1);
	if (a == KH_A_OK)
	{
		drawRgb(ai, x, (int16_t)(y + 1), KH_RGB_GREEN);
	}
	else if (a == KH_A_NO)
	{
		drawRgb(ai, x, (int16_t)(y + 1), KH_RGB_RED);
	}
	else
	{
		drawTheme(ai, x, (int16_t)(y + ((9 - ai->h) / 2)), THEME_ITEM_FG_DEFAULT);
	}
	return (int16_t)(x + ai->w + KH_ITEM_GAP);
}

KH_FAR void uiKeyHintLine(int16_t y)
{
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawFastHLine(0, y, DISPLAY_SIZE_X, true);
	displayThemeResetToDefault();
}

KH_FAR void uiKeyHintsChoice(int choice, int16_t lineY, int16_t y)
{
	uiKeyHintLine(lineY);
	switch (choice)
	{
		case CHOICE_YESNO:
			uiKeyHint(4, y, KH_K_GREEN, KH_A_OK);
			uiKeyHint((int16_t)(DISPLAY_SIZE_X - 4 - uiKeyHintWidth(KH_K_RED, KH_A_NO)), y, KH_K_RED, KH_A_NO);
			break;
		case CHOICE_DISMISS:
			uiKeyHint((int16_t)(DISPLAY_SIZE_X - 4 - uiKeyHintWidth(KH_K_RED, KH_A_NO)), y, KH_K_RED, KH_A_NO);
			break;
		default:   /* OK, OK зі стрілками */
			uiKeyHint(4, y, KH_K_GREEN, KH_A_OK);
			break;
	}
}

#endif
