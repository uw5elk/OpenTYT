/*
 * pos_cells.h -- R132-POSCELLS: одна «Моя позиція» -- 8 комірок (назва + широта + довгота), одна активна.
 *
 * Рішення (claude/position-cells-decisions.md): 1 -- єдина позиція й показ у групах APRS; 2 -- координати вводяться ЛИШЕ в «Інфо рації -> Локація»;
 * 3 -- 8 комірок, назва до 8 символів, одна активна; 4 -- перемикання зеленою в списку, ✓ на активній; 6 -- старі координати слотів/оверрайду НЕ мігруємо.
 *
 * Сховище -- custom-data блок 22 (CODEPLUG_CUSTOM_DATA_TYPE_POS_CELLS), 130 Б, довжину не міняти:
 *   [0]     версія 1
 *   [1]     індекс активної комірки 0..7; 0xFF -- активної нема
 *   [2..129] 8 x { char name[8] (cp1251, хвіст 0x00); uint32 lat LE; uint32 lon LE }
 * lat/lon -- у ТОМУ Ж fixed32, що стокова «Локація» (nonVolatileSettings.location): біт 31 -- знак, біти 30..23 -- градуси, біти 22..0 -- дріб у кроках
 * 1e-5 градуса (LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32 = 100000). Порожня комірка -- lat == 0x7F000000 (те, що settingsLocationIsValid() вважає
 * недійсним), lon == 0.
 *
 * ДЗЕРКАЛО: активна комірка копіюється в стокову «Локацію» (nonVolatileSettings.location) -- при перемиканні, при зміні координат активної і на старті.
 * Тому супутники, відстань до кореспондента, тема день/ніч, FM APRS, DMR-маяк і TA Tx = APRS читають «Локацію», як і раніше. Поки блока нема --
 * «Локація» діє як є й нічого не перезаписується; після першого запису блока дзеркало завжди = активна (нема активної / порожня активна -> позиції нема).
 *
 * Усе -- лише з POS_CELLS (functions/pos_cells_cfg.h). Без нього заголовок порожній.
 */
#ifndef _OPENGD77_POS_CELLS_H_
#define _OPENGD77_POS_CELLS_H_

#include "functions/pos_cells_cfg.h"

#if defined(POS_CELLS)

#include <stdint.h>
#include <stdbool.h>

#define POSC_VERSION      1U
#define POSC_COUNT        8U
#define POSC_NAME_LEN     8U
#define POSC_NONE         0xFFU
#define POSC_BLOCK_LEN    130U
#define POSC_LAT_EMPTY    0x7F000000U   /* = SETTINGS_UNITIALISED_LOCATION_LAT (перевіряє static assert у pos_cells.c) */

typedef struct __attribute__((packed))
{
	char     name[POSC_NAME_LEN];
	uint32_t lat;
	uint32_t lon;
} posCell_t;

typedef struct __attribute__((packed))
{
	uint8_t   version;
	uint8_t   active;
	posCell_t cell[POSC_COUNT];
} posCellsBlock_t;

/* Чисті функції (без флеша й налаштувань). */
bool posCellCoordsValid(uint32_t lat, uint32_t lon);                         /* |lat| <= 90, |lon| <= 180, дріб < 100000, lat != порожньо */
void posCellsDefault(posCellsBlock_t *b);                                    /* версія 1, активної нема, усі комірки порожні */
bool posCellsParse(const uint8_t *raw, int len, posCellsBlock_t *b);         /* false -- нема/коротший за 130 Б/інша версія (тоді b = типовий) */
bool posCellIsValid(const posCellsBlock_t *b, uint8_t i);                    /* комірка i має дійсні координати */
bool posCellsActiveCoords(const posCellsBlock_t *b, uint32_t *lat, uint32_t *lon);   /* false -- активної нема або вона порожня */
bool posCellsSetActive(posCellsBlock_t *b, uint8_t i);                       /* false (нічого не змінено) -- i поза межами або комірка порожня */
void posCellsSetCoords(posCellsBlock_t *b, uint8_t i, uint32_t lat, uint32_t lon);   /* неприпустимі -> комірка порожня */
void posCellsClear(posCellsBlock_t *b, uint8_t i);                           /* координати й назва стерті */
void posCellsSetName(posCellsBlock_t *b, uint8_t i, const char *name);       /* до 8 символів, решта 0x00 */
void posCellsNameOut(const posCellsBlock_t *b, uint8_t i, char *out);        /* out >= 9 Б, завершений нулем */

/* Флеш і налаштування. */
uint8_t posCellsChannelCell(void);                                           /* R134-CHCELL: комірка 0..7 з профілю APRS поточного каналу, інакше POSC_NONE */
uint8_t posCellsEffective(const posCellsBlock_t *b);                         /* комірка профілю, якщо вона задана й не порожня, інакше активна */
uint8_t posCellsUsedCell(void);                                              /* яку комірку віддзеркалено останньою */
void posCellsTick(void);                                                     /* головний цикл: канал з іншим профілем -> інша комірка */
bool posCellsLoad(posCellsBlock_t *b);                                       /* false -- блока нема (b = типовий) */
bool posCellsStore(const posCellsBlock_t *b);                                /* пише, лише якщо у флеші не те саме; true -- записано або вже таке саме */
void posCellsMirror(const posCellsBlock_t *b, bool resetCaches);             /* активна -> стокова «Локація»; resetCaches -- скинути кеші позиції */
void posCellsBoot(void);                                                     /* на старті після завантаження налаштувань: блок є -> дзеркало; нема, а стара «Локація» задана -> вона стає активною коміркою 1 */

#endif /* POS_CELLS */
#endif /* _OPENGD77_POS_CELLS_H_ */
