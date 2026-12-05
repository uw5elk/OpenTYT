/*
 * dmr_pos_pdu.h -- R127-DMRPOS: пакування й розбір Motorola ARS (UDP 4005) і LRRP (UDP 4001) для DMR-маяка позиції.
 *
 * Чистий код без заліза й без глобального стану: лінкується хостовими тестами (tests/test_dmr_pos_pdu.c, tools/test_r127dmrpos.py).
 * Формати -- claude/r126b-lrrp-recon.md §1-§3. Правила кодування (uintvar, порядок токенів, координати цілими числами)
 * запозичено з RadioFoundry (MIT, core/dmr/dmrLrrp.c, dmrData.c dmrDataBuildARS*) і dmrgo (MIT, v2/mototrbo/ars, lrrp,
 * internal/wire) -- див. THIRD_PARTY_NOTICES.md. Коду GPL-проєктів тут нема; їхні байти -- лише еталони в тестах.
 *
 * Координати -- мікроградуси int32 (50.4501° = 50450100), північ і схід -- додатні. Без float/libm.
 */
#ifndef _OPENGD77_DMR_POS_PDU_H_
#define _OPENGD77_DMR_POS_PDU_H_

#include <stdint.h>

/* ---------- uintvar (base-128, старша група першою, біт 7 -- «далі ще октет») ---------- */
int dmrPosUintvarPut(uint8_t *out, uint32_t v);                       /* -> кількість октетів (1..5) */
/* Читає uintvar з p[*i..len); *i просувається. 0 -- обрізано або довше 5 октетів (тоді *v = 0). */
int dmrPosUintvarGet(const uint8_t *p, int len, int *i, uint32_t *v);

/* ---------- ARS ---------- */
#define DMR_POS_ARS_EVENT_INITIAL   1U    /* після ввімкнення / зміни каналу: F0 20 */
#define DMR_POS_ARS_EVENT_REFRESH   2U    /* оновлення реєстрації: F0 40 */
#define DMR_POS_ARS_MAX             16    /* найдовша наша реєстрація: 2 + 2 + 1 + 8 цифр + 2 */

#define DMR_POS_ARS_T_REG           0x0U  /* Device Registration */
#define DMR_POS_ARS_T_DEREG         0x1U
#define DMR_POS_ARS_T_QUERY         0x4U  /* сервер: «зареєструйся» */
#define DMR_POS_ARS_T_ACK           0xFU  /* відповідь на реєстрацію */

/* Реєстрація рації id (десятковими ASCII-цифрами) з подією event; поле довжини = октети ПІСЛЯ нього.
 * -> довжина пакета (14 для 7-цифрового ID); 0 -- id == 0 або подія невідома. */
int dmrPosArsBuildReg(uint32_t id, uint8_t event, uint8_t *out);

/* Розбір ARS від сервера. -> 1: *type = тип PDU (0x0..0xF), *refused = біт 0x40 у відповіді-ACK, *refreshMin = час оновлення
 * в хвилинах (октет після заголовка x 30; 0 -- не оновлювати; октета нема -- 30). Хвіст поза полем довжини ігнорується.
 * 0 -- обрізано / порожньо. */
int dmrPosArsParse(const uint8_t *p, int len, uint8_t *type, uint8_t *refused, uint16_t *refreshMin);

/* ---------- LRRP: запит від сервера ---------- */
#define DMR_POS_RID_MAX             8     /* найдовший request-id, який ми зберігаємо (BM шле 4) */

#define DMR_POS_REQ_IMMEDIATE       1U    /* 0x04 / 0x05 */
#define DMR_POS_REQ_START           2U    /* 0x08 / 0x09 Triggered */
#define DMR_POS_REQ_STOP            3U    /* 0x0E / 0x0F */
#define DMR_POS_REQ_PROTOCOL        4U    /* 0x14 -- не відповідаємо (як RadioFoundry) */

#define DMR_POS_REQF_PERIODIC       0x01U /* токен 34 */
#define DMR_POS_REQF_ONESHOT        0x02U /* токен 33 */
#define DMR_POS_REQF_EMERGENCY      0x04U /* 4A 02 */
#define DMR_POS_REQF_DISTANCE       0x08U /* 78 */
#define DMR_POS_REQF_RID_LONG       0x10U /* request-id довший за DMR_POS_RID_MAX: відповідь 37 0A без id */

/* Код відповіді (токен 37 uintvar) */
#define DMR_POS_RES_OK              0x00U /* -> токен 38 */
#define DMR_POS_RES_BAD             0x0AU /* недійсна / непідтримувана команда */
#define DMR_POS_RES_NO_FIX          0x10U /* позиції нема */

typedef struct
{
	uint8_t  kind;                 /* DMR_POS_REQ_*; 0 -- не запит */
	uint8_t  flags;                /* DMR_POS_REQF_* */
	uint8_t  ridLen;               /* 0..DMR_POS_RID_MAX */
	uint8_t  rid[DMR_POS_RID_MAX];
	uint32_t intervalS;            /* токен 31; 0 -- нема */
} dmrPosLrrpReq_t;

/* Розбір запиту. -> 1 -- це запит (kind != 0) і request-id є (або він задовгий -- DMR_POS_REQF_RID_LONG); 0 -- інше/зіпсоване.
 * Документ коротший за датаграму -- кінець на ньому; невідомий токен -- кінець розбору, вже прочитане чинне (як RadioFoundry).
 * request-id: 22 (довжина + байти), 23 (1 Б), 24 (uintvar -> 4 Б big-endian, як RadioFoundry); відповідь завжди echo через 22. */
int dmrPosLrrpParseRequest(const uint8_t *p, int len, dmrPosLrrpReq_t *req);

/* ---------- LRRP: відповіді рації ---------- */
#define DMR_POS_DOC_IMM_REPORT      0x07U
#define DMR_POS_DOC_START_ANSWER    0x0BU
#define DMR_POS_DOC_TRIG_REPORT     0x0DU
#define DMR_POS_DOC_STOP_ANSWER     0x11U
#define DMR_POS_LRRP_MAX            40    /* найдовший наш документ: 2 + 10 (id 8) + 6 (час) + 11 (позиція) + 3 (код) */

/* Відповідь на запит: doc (0x0B / 0x11), echo request-id (ridLen 0 -- без токена 22), результат: 0 -> 38, інакше 37 <код>. */
int dmrPosLrrpBuildAnswer(uint8_t doc, const uint8_t *rid, int ridLen, uint32_t result, uint8_t *out);

/* Звіт позиції: doc (0x0D / 0x07), echo request-id, [34 час UTC -- лише якщо utc != 0], 51 широта/довгота + радіус 10 м «0A 00».
 * havePos == 0 -> замість позиції 37 10 (нема фіксу). Швидкість і курс не шлемо (нерухомий маяк). */
int dmrPosLrrpBuildReport(uint8_t doc, const uint8_t *rid, int ridLen, int havePos, int32_t latMicro, int32_t lonMicro,
		uint32_t utc, uint8_t *out);

/* Координати <-> сирі значення LRRP: широта -- знак (1 = південь) + 31 біт модуля, 90/2^31°; довгота -- доповнювальний код, 360/2^32°.
 * Округлення до найближчого; поза межами -- насичення (як RadioFoundry putPosition). */
uint32_t dmrPosLatRaw(int32_t latMicro);
uint32_t dmrPosLonRaw(int32_t lonMicro);
int32_t  dmrPosLatMicro(uint32_t raw);
int32_t  dmrPosLonMicro(uint32_t raw);

/* Час UTC (секунди від 1970) -> 5 октетів токена 34: рік 14 | місяць 4 | день 5 | година 5 | хвилина 6 | секунда 6. */
void dmrPosTimePack(uint32_t utc, uint8_t out[5]);

/* Для тестів: розбір звіту 0x07/0x0D/0x13 -- request-id, позиція з 51/66 (1 -- знайдено). */
int dmrPosLrrpParseReport(const uint8_t *p, int len, uint8_t *doc, int32_t *latMicro, int32_t *lonMicro);

#endif /* _OPENGD77_DMR_POS_PDU_H_ */
