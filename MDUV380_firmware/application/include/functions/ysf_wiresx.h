/*
 * ysf_wiresx.h -- керування вузлом WIRES-X з рації (YSF DN): запити кадрами Data FR і розбір відповідей вузла.
 * Чистий C без заліза: той самий файл збирає хост-тест tests/test_ysf_wiresx.c.
 *
 * Пакет (обидва напрямки): заголовок (FI 0) -> кадри зв'язку FN 0..FT (блоками по 8, BN) -> термінатор (FI 2), DT = Data FR.
 * У кадрі два блоки по 20 байт (Data1, Data2), закодовані як CSD заголовка. FN 0 -- CSD1/CSD2, FN 1 -- Data1 = CSD3,
 * Data2 = перші 20 байт повідомлення (у блоках BN > 0 -- байт 0x00 і 19 байт), FN >= 2 -- по 40 байт.
 * Повідомлення: [номер][3 байти коду][...][0x03][сума всіх байтів до 0x03 включно].
 * Опис протоколу -- opentyt/wiresx/ANALYSIS.md (поза репозиторієм).
 */
#ifndef _OPENTYT_YSF_WIRESX_H_
#define _OPENTYT_YSF_WIRESX_H_

#include <stdint.h>
#include <stdbool.h>

#define WX_REQ_MAX       60      /* найдовший запит (пошук): 20 + 40 байт */
#define WX_RX_MAX        1100    /* найдовша відповідь (список із 20 кімнат) -- 1031 байт */
#define WX_ROOM_ID_LEN   5
#define WX_ROOM_NAME_LEN 16
#define WX_NODE_LEN      10
#define WX_LIST_MAX      20

typedef enum
{
	WX_CMD_DX = 0,        /* інформація про вузол і поточну кімнату */
	WX_CMD_CONNECT,       /* підключитися до кімнати за номером */
	WX_CMD_DISCONNECT,
	WX_CMD_LIST,          /* список кімнат від запису start */
	WX_CMD_SEARCH         /* пошук за назвою від запису start */
} wxCmd_t;

typedef enum
{
	WX_REPLY_NONE = 0,
	WX_REPLY_DX,          /* відповідь на DX */
	WX_REPLY_LINK,        /* відповідь на підключення / від'єднання (той самий код) */
	WX_REPLY_LIST,        /* список / пошук / категорія */
	WX_REPLY_BAD          /* пошкоджено або невідомо */
} wxReplyKind_t;

/* стан вузла з відповіді */
enum { WX_ST_OFFLINE = 0, WX_ST_BUSY, WX_ST_UNLINKED, WX_ST_LINKED, WX_ST_UNKNOWN };

typedef struct
{
	char id[WX_ROOM_ID_LEN + 1];
	char name[WX_ROOM_NAME_LEN + 1];
	char users[4];
} wxRoom_t;

typedef struct
{
	uint8_t  kind;                          /* wxReplyKind_t */
	uint8_t  state;                         /* WX_ST_* (DX / LINK) */
	char     nodeId[WX_ROOM_ID_LEN + 1];
	char     node[WX_NODE_LEN + 1];         /* позивний вузла з суфіксом */
	wxRoom_t room;                          /* поточна кімната (DX / LINK); порожня -- не підключено */
	uint16_t total;                         /* список: всього записів на вузлі */
	uint8_t  count;                         /* список: записів у цій відповіді */
	wxRoom_t list[WX_LIST_MAX];
} wxReply_t;

/* Запит: повертає довжину повідомлення (20 або 60). arg -- номер кімнати (CONNECT), назва (SEARCH), інакше NULL.
 * start -- номер першого запису (LIST / SEARCH, від 1). */
int wxMakeRequest(uint8_t out[WX_REQ_MAX], wxCmd_t cmd, const char *arg, uint16_t start, uint8_t seq);

/* Скільки кадрів у пакеті з повідомленням довжини len: заголовок + FN 0..FT + термінатор. */
int wxFrameCount(int len);

/* DG-ID у FICH запиту: DX -- 127 («вихід» до вузла, як рація Yaesu), решта -- 0. */
#define WX_DGID_FOR(cmd) (((cmd) == WX_CMD_DX) ? 127u : 0u)

/* Кадр idx пакета (0 -- заголовок, останній -- термінатор). myCall -- позивний (до 10 знаків), rid -- Radio ID (5 знаків). */
void wxMakeFrame(uint8_t f[120], const uint8_t *msg, int len, int idx, const char *myCall, const char rid[5], uint8_t dgid);

/* Прийом відповіді вузла: заголовок -- wxRxStart, кожен кадр зв'язку -- wxRxComms, термінатор -- wxRxFinish. */
typedef struct
{
	uint8_t  buf[WX_RX_MAX];
	uint16_t len;          /* найдальший записаний байт */
	uint16_t frames;       /* кадрів зв'язку з даними */
	uint16_t bad;          /* кадрів, де Data не пройшов CRC */
	uint8_t  active;
	uint8_t  lastBn;       /* BN у FICH -- 2 біти: після блоку 3 знову 0, рахуємо оберти */
	uint8_t  wrap;
} wxRx_t;

void wxRxStart(wxRx_t *rx);
void wxRxComms(wxRx_t *rx, uint8_t bn, uint8_t fn, const uint8_t d1[20], bool ok1, const uint8_t d2[20], bool ok2);
bool wxRxFinish(wxRx_t *rx, wxReply_t *out);

/* Розібрати готове повідомлення (з кінцевим 0x03 і сумою). */
bool wxParse(const uint8_t *msg, int len, wxReply_t *out);

/* Group Monitor (2026-12-26): маяк учасника групи -- коротка передача даних (DT 1), повідомлення роду 0x47 (ysf-app.md 2-4
 * RadioFoundry). Тип 0x61 / 0x63 -- без позиції, 0x62 / 0x64 -- з позицією (тіло Mic-E у байтах 5..16), 0x65 -- текстове
 * повідомлення (не маяк: false). */
typedef struct
{
	uint8_t type;
	uint8_t model;                          /* байт моделі відправника */
	bool    hasPos;
	int32_t lat, lon;                       /* 1e-7 градуса */
} wxGm_t;

bool wxGmParse(const uint8_t *msg, int len, wxGm_t *out);
/* Свій маяк без позиції: seq, 0x47, 0x61, 0x5F, модель (портативна 2), '0', 0x03, сума (ysf-app.md 3: «`0` with no position»). Повертає 8;
 * out доповнено нулями до 20 байт (кадр FN 1 бере 20). */
int wxGmMake(uint8_t out[WX_REQ_MAX], uint8_t seq);

#endif
