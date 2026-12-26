/*
 * ysf_pos.h -- позиція (GPS) у виклику YSF DN: 20-байтове повідомлення DCH FN 6 і 7, тіло -- у розкладці Mic-E (APRS).
 *
 * Перенесено з RadioFoundry core/ysf/ysf_pos.c (MIT, Copyright (c) 2026 The RadioFoundry Authors), docs/spec/ysf-app.md 2-3.
 * Без залежностей -- перевіряє tests/test_ysf_pos.c.
 */
#ifndef _OPENGD77_YSF_POS_H_
#define _OPENGD77_YSF_POS_H_

#include <stdbool.h>
#include <stdint.h>

#define YSF_POS_BYTES 20   /* DCH FN 6 + FN 7, по 10 байтів */

/* lat, lon -- у 1e-7 градуса (північ / схід -- плюс). false -- не позиція, зіпсоване або поза межами. */
bool ysfPosGet(const uint8_t m[YSF_POS_BYTES], int32_t *lat, int32_t *lon);
/* Своя позиція в повідомлення (seq -- номер повідомлення, модель -- портативна 2, стоїмо на місці). */
/* Лише тіло позиції: байти 5..16 повідомлення (заголовок і кінець перевіряє той, хто кличе). */
bool ysfPosBody(const uint8_t *m, int32_t *lat, int32_t *lon);
void ysfPosPut(int32_t lat, int32_t lon, uint8_t seq, uint8_t out[YSF_POS_BYTES]);

#endif
