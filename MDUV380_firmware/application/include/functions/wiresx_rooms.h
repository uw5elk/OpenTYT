/*
 * wiresx_rooms.h -- обрані й останні кімнати WIRES-X (ENABLE_WIRESX), зберігаються на рації (custom data 24, пишеться прямо з рації).
 * Блок 319 Б: [0] версія 1; [1] обраних (0..10); [2] останніх (0..5); [3] 0;
 * далі 10 записів обраного і 5 записів останніх, кожен 21 Б: номер кімнати 5 Б ASCII + назва 16 Б ASCII (доповнена пропусками).
 * Чисті функції над блоком (wxr*) збирає й хост-тест tests/test_wiresx_rooms.c; читання/запис кодплага -- wxrLoad / wxrSave.
 */
#ifndef _OPENTYT_WIRESX_ROOMS_H_
#define _OPENTYT_WIRESX_ROOMS_H_

#include <stdint.h>
#include <stdbool.h>
#include "functions/ysf_wiresx.h"

#define WXR_VERSION  1u
#define WXR_FAV_MAX  10
#define WXR_REC_MAX  5
#define WXR_ENTRY    (WX_ROOM_ID_LEN + WX_ROOM_NAME_LEN)
#define WXR_HDR      4
#define WXR_BYTES    (WXR_HDR + ((WXR_FAV_MAX + WXR_REC_MAX) * WXR_ENTRY))

enum { WXR_FAV = 0, WXR_RECENT = 1 };
enum { WXR_REMOVED = 0, WXR_ADDED = 1, WXR_FULL = -1 };

void wxrInit(uint8_t blk[WXR_BYTES]);
bool wxrValid(const uint8_t blk[WXR_BYTES]);
int  wxrCount(const uint8_t blk[WXR_BYTES], int kind);
void wxrGet(const uint8_t blk[WXR_BYTES], int kind, int i, wxRoom_t *out);
int  wxrFind(const uint8_t blk[WXR_BYTES], int kind, const char *id);   /* індекс або -1 */
int  wxrFavToggle(uint8_t blk[WXR_BYTES], const wxRoom_t *r);           /* WXR_ADDED / WXR_REMOVED / WXR_FULL */
void wxrRecentPush(uint8_t blk[WXR_BYTES], const wxRoom_t *r);          /* на початок; той самий номер -- переноситься, найстаріший -- геть */

/* Кодплаг: прочитати (нема або пошкоджено -- порожній блок) і записати. */
void wxrLoad(uint8_t blk[WXR_BYTES]);
bool wxrSave(uint8_t blk[WXR_BYTES]);

#endif
