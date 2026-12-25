/*
 * uiKeyHints.h -- підказки клавіш значками (2026-12-26, ENABLE_KEY_HINTS): «значок клавіші -> стрілка -> значок дії», як на екранах WIRES-X.
 * Зелена клавіша -- чисто зелена, червона -- чисто червона; дія «так» -- зелена галочка, «ні / відміна» -- червоний хрестик, решта -- кольором тексту теми.
 * Вживають: displayDrawChoice (усі «ТАК / НІ», «OK», «Закрити») і екрани «Нове повідомлення» / «Надіслати».
 */
#ifndef UI_KEY_HINTS_H_
#define UI_KEY_HINTS_H_

#include <stdint.h>

#if defined(ENABLE_KEY_HINTS)
#define KEY_HINTS 1

typedef enum { KH_K_GREEN = 0, KH_K_RED, KH_K_UP, KH_K_DOWN, KH_K_LEFT } khKey_t;
typedef enum { KH_A_OK = 0, KH_A_NO, KH_A_PERSON, KH_A_KEYS, KH_A_DEL, KH_A_BACK, KH_A_SEND, KH_A_TEMPLATE } khAct_t;

#define KH_BAR_LINE_Y  116   /* лінія над рядком підказок */
#define KH_BAR_Y       119   /* верх значків */

/* Підказка з лівого краю x; повертає x одразу за нею. */
int16_t uiKeyHint(int16_t x, int16_t y, khKey_t k, khAct_t a);
/* Ширина підказки (для вирівнювання праворуч). */
int16_t uiKeyHintWidth(khKey_t k, khAct_t a);
/* Лінія над рядком підказок (кольором оздоблення теми). */
void uiKeyHintLine(int16_t y);
/* Рядок «ТАК / НІ» тощо для displayDrawChoice: choice -- ucChoice_t. */
void uiKeyHintsChoice(int choice, int16_t lineY, int16_t y);

#endif
#endif
