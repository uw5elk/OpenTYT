/*
 * uiPosCells.h -- R132-POSCELLS: екран «Інфо рації -> Локація» як список 8 комірок «Моя позиція» (functions/pos_cells.h).
 *
 * Екран лишається сторінкою «Інфо рації» (menuRadioInfos.c, RADIO_INFOS_LOCATION; сторінки перегортаються ВГОРУ/ВНИЗ): тут лише малювання списку й
 * обробка клавіш цієї сторінки. Стан -- у uiDataGlobal.MessageBox.message (нової RAM/CCM немає): [0..27] редактор назви (uiNameEditor.h),
 * [28] режим (0 список, 1 редактор назви), [29] виділена комірка 0..7. Блок комірок читається з флеша при кожному малюванні (130 Б на стеку).
 *
 * Клавіші списку: ВГОРУ/ВНИЗ і валкодер (ЛІВОРУЧ/ПРАВОРУЧ) рухають виділення; на краю списку ВГОРУ/ВНИЗ перегортають сторінку «Інфо рації», як стоково;
 * ЗЕЛЕНА -- зробити виділену комірку активною (✓); цифри -- координати виділеної комірки (стоковий 13-цифровий редактор, ЗЕЛЕНА пише, ЧЕРВОНА скасовує);
 * «#» -- назва комірки; SK2+ЗЕЛЕНА -- стерти виділену комірку; ЧЕРВОНА -- вихід.
 */
#ifndef _OPENGD77_UI_POS_CELLS_H_
#define _OPENGD77_UI_POS_CELLS_H_

#include "functions/pos_cells.h"

#if defined(POS_CELLS)

#include <stdint.h>
#include <stdbool.h>
#include "user_interface/menuSystem.h"

typedef enum
{
	POSUI_NONE = 0,     /* подію не спожито -- далі стокова обробка сторінки (цифри, ЧЕРВОНА, SK1) */
	POSUI_CONSUMED,     /* спожито, екран перемальовано */
	POSUI_PAGE_PREV,    /* виділення вийшло за верх списку -- попередня сторінка «Інфо рації» */
	POSUI_PAGE_NEXT     /* ... за низ -- наступна сторінка */
} posUiResult_t;

void posCellsUiOpen(void);                                   /* перший вхід у «Інфо рації»: стан скинуто, виділено активну (або першу) */
void posCellsUiDraw(void);                                   /* намалювати список у буфері екрана (без displayRender) */
posUiResult_t posCellsUiEvent(uiEvent_t *ev);                /* лише коли набір цифр порожній */
bool posCellsUiNameEditorOn(void);                           /* відкрито редактор назви (стокові клавіші сторінки не діють) */
uint8_t posCellsUiCursor(void);
void posCellsUiSelectHemisphere(bool *southern, bool *western);   /* півкулі виділеної комірки -- початкові значення для N/S, E/W при наборі */
bool posCellsUiCommit(uint32_t lat, uint32_t lon);           /* стоковий редактор набрав 13 цифр: записати у виділену комірку; false -- координати поза межами */

#endif /* POS_CELLS */
#endif /* _OPENGD77_UI_POS_CELLS_H_ */
