#ifndef _OPENGD77_EFIRFONT_H_
#define _OPENGD77_EFIRFONT_H_
#include <stdint.h>
#include <stdbool.h>

/* Шрифти «Ефіру» середнього розміру (рядок назви й «герой» головного екрана): моноширинні, кирилиця cp1251. */
typedef enum
{
	EFIR_FONT_18 = 0,   // 9x18 (довга назва з номером каналу)
	EFIR_FONT_20,       // 10x20
	EFIR_FONT_24,       // 12x24
	EFIR_FONT_28,       // 14x28
	EFIR_FONT_COUNT
} efirFontId_t;

typedef struct
{
	uint8_t w;
	uint8_t h;
	const uint16_t *rows;   // [гліф][h], біт 15 -- лівий стовпчик
} efirFont_t;

extern const efirFont_t efirFonts[EFIR_FONT_COUNT];
const uint8_t *efirFontGlyphIndex(void);   // код cp1251 -> номер гліфа, 0xFF -- гліфа нема

bool efirFontCanDraw(const char *s);       // усі знаки є в шрифті
// Рядок від x, обрізаний до x1 (лише цілі знаки); inverted -- смуга [x, x1) кольором переднього плану, текст кольором фону.
// Повертає x після останнього знака.
int16_t efirFontPrint(int16_t x, int16_t x1, int16_t y, const char *s, efirFontId_t f, bool inverted);
#endif
