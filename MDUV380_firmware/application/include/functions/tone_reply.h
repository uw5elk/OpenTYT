/*
 * tone_reply.h -- R99-TONE / R100-TONE / R102-TONE: «Тон-відгук» (перевірка покриття й антен). Коли функцію ввімкнено і рація чула сигнал FM довше за поріг,
 * ПІСЛЯ того як шумодав закрився, вона після затримки передає тон заданої частоти й тривалості. Позивного у відповіді нема (рішення власника); межа -- лише
 * тривалість. R102: відгук на КОЖЕН такий сигнал, без паузи-сторожа після відгуку; захисту від зациклення двох рацій з увімкненою функцією НЕМАЄ
 * (рішення власника: вмикати лише на одній).
 *
 * R141-TONESTART: два режими «Старт». «Кінець» (типово) -- як описано вище. «Одразу» -- щойно сигнал протримався «Поріг», відлічується затримка і
 * передається тон, НЕ чекаючи закриття шумодава; один тон на сигнал. Кореспондент, поки тримає PTT, тону не чує.
 *
 * Лише FM. DMR не реалізовано: безпечного підтвердженого способу передати чутний тон у DMR нема (claude/r99-tone-recon.md).
 * Компілюється лише з -DENABLE_TONE_REPLY в українській збірці UV380 (TONE_REPLY_ENABLED нижче); без прапорця -- без змін.
 * Чиста частина (стан-машина, розбір/збирання блоку, межі значень) збирається й на хості з -DTONE_REPLY_HOST_TEST (tools/test_r99tone.py,
 * tools/test_r100tone.py). Константи TONE_REPLY_* -- ЄДИНЕ джерело меж і типових значень: CPS (tools/tone_reply_cfg.py) розбирає їх з цього файла.
 *
 * Сховище: custom-data блок CODEPLUG_CUSTOM_DATA_TYPE_TONE_REPLY_CFG (= 19), 8 байт (довжина не змінювалась). R110: версія 4:
 *   [0] version (= 4)
 *   [1] тривалість тону, с (TONE_REPLY_DUR_MIN_S..TONE_REPLY_DUR_MAX_S)
 *   [2] затримка перед тоном, с (TONE_REPLY_DELAY_MIN_S..TONE_REPLY_DELAY_MAX_S)
 *   [3] біт 0 -- «увімкнено» (зберігається після вимкнення рації); біт 1 -- «Старт» (R141: 0 = «Кінець», 1 = «Одразу»; лише у v4); решта бітів 0
 *   [4..5] частота тону, Гц, uint16 LE (TONE_REPLY_FREQ_MIN..TONE_REPLY_FREQ_MAX, крок TONE_REPLY_FREQ_STEP)
 *   [6] поріг тривалості сигналу, ДЕСЯТІ частки секунди (TONE_REPLY_THRESH_MIN_DS..TONE_REPLY_THRESH_MAX_DS, крок TONE_REPLY_THRESH_STEP_DS = 0,1 с;
 *       0 -- будь-яке відкриття шумодава); більше за MAX -- обрізається до MAX
 *   [7] резерв (0)
 * Версія 3 (R102): [6] поріг у ЦІЛИХ секундах (0..5). Читається з міграцією: десяті = секунди ×10 (обрізання до TONE_REPLY_THRESH_MAX_DS), решта як є.
 * Версія 2 (R100): те саме, але [6..7] = 0 (поріг був константою 1 с). Читається з міграцією: поріг = TONE_REPLY_THRESH_DEF_DS (1,0 с), решта як є («увімкнено» зберігається).
 * Версія 1 (R99-TONE): [1] тривалість ×100 мс, [2] затримка ×100 мс, [3] 0; «увімкнено» не зберігалось. Читається з міграцією: секунди = округлення
 * ВГОРУ в межах нових констант, «увімкнено» = 0, поріг = типовий. У флеші лишається стара версія (1, 2 або 3), доки користувач не збереже (GREEN у меню) -- тоді v4.
 * Блоку нема / версія невідома -- типові значення (1000 Гц, 10 с, 2 с, поріг 1,0 с), вимкнено.
 */
#ifndef FUNCTIONS_TONE_REPLY_H_
#define FUNCTIONS_TONE_REPLY_H_

#if defined(ENABLE_TONE_REPLY) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380)
#define TONE_REPLY_ENABLED 1
#endif

#if defined(TONE_REPLY_ENABLED) || defined(TONE_REPLY_HOST_TEST)

#include <stdint.h>
#include <stdbool.h>
#include "functions/sql_open_delay.h"   /* R141: межі «Затр.шуму» -- з них інтервал стабільного «закрито» */

#define TONE_REPLY_CFG_VERSION   4U
#define TONE_REPLY_CFG_V3        3U
#define TONE_REPLY_CFG_V2        2U
#define TONE_REPLY_CFG_V1        1U
#define TONE_REPLY_CFG_LEN       8

#define TONE_REPLY_FREQ_MIN      300U      /* Гц -- нижня межа тону (смуга голосового тракту FM) */
#define TONE_REPLY_FREQ_MAX      3000U     /* Гц -- верхня */
#define TONE_REPLY_FREQ_STEP     50U
#define TONE_REPLY_FREQ_DEF      1000U
#define TONE_REPLY_DUR_MIN_S     1U        /* с */
#define TONE_REPLY_DUR_MAX_S     60U       /* с: ЖОРСТКА межа тривалості передачі тону (стан-машина обрізає навіть пошкоджене значення) */
#define TONE_REPLY_DUR_DEF_S     10U
#define TONE_REPLY_DELAY_MIN_S   0U
#define TONE_REPLY_DELAY_MAX_S   10U
#define TONE_REPLY_DELAY_DEF_S   2U
#define TONE_REPLY_STEP_S        1U        /* крок тривалості й затримки в меню й CPS */
#define TONE_REPLY_FLAG_ENABLED  0x01U     /* [3] біт 0 */
#define TONE_REPLY_FLAG_IMMEDIATE 0x02U    /* [3] біт 1, R141: «Старт:Одразу» (не плутати з TR_SAVED_OLD у tone_reply.c -- той лише в RAM) */

/* R141: коли передавати тон (toneReplyCfg_t.start) */
#define TONE_REPLY_START_END     0U        /* «Кінець»: після закриття шумодава (типово) */
#define TONE_REPLY_START_NOW     1U        /* «Одразу»: щойно сигнал протримався поріг */
/* R141: лише «Одразу» -- скільки шумодав має бути закритим БЕЗ ПЕРЕРВИ, щоб наступне відкриття вважалось новим сигналом. Після тону приймач
 * читається «закрито», хоча сигнал триває: trxActivateTx ставить шум 255, перша перевірка -- через RSSI_NOISE_SAMPLE_PERIOD_PIT (25 мс), далі
 * динамік може чекати «Затр.шуму» (до SQL_OPEN_DELAY_STEPS_MAX × SQL_OPEN_DELAY_STEP_MS = 500 мс) і CTCSS/DCS. Інтервал -- найбільша з цих
 * навмисних затримок trx.c; CTCSS окремо покриває обгортка (несуча = не «закрито»). */
#define TONE_REPLY_RECLOSE_MS    (SQL_OPEN_DELAY_STEPS_MAX * SQL_OPEN_DELAY_STEP_MS)

/* R110: поріг -- у ДЕСЯТИХ частках секунди (0,1 с), діапазон 0..5,0 с (допущення брифу; власник меж не називав), типово 1,0 с. */
#define TONE_REPLY_THRESH_MIN_DS  0U      /* 0,1 с: 0 -- відгук на будь-яке відкриття шумодава, включно зі сплесками шуму (ризик; попередження в CPS) */
#define TONE_REPLY_THRESH_MAX_DS  50U     /* 5,0 с */
#define TONE_REPLY_THRESH_DEF_DS  10U     /* 1,0 с: відгук лише на сигнал, що тривав не менше порогу (короткі сплески шумодава й чужі короткі тони -- ні) */
#define TONE_REPLY_THRESH_STEP_DS 1U      /* крок у меню й CPS: 0,1 с */
#define TONE_REPLY_THRESH_UNIT_MS  100U    /* мс на одиницю порогу */
/* R102: паузи-сторожа після відгуку НЕМАЄ. Відгук запускається від КОЖНОГО сигналу >= порогу, у тому числі від відгуку іншої рації з цією ж функцією
 * (дві рації з увімкненою функцією відповідають одна одній без кінця -- відома властивість за рішенням власника). */
_Static_assert((TONE_REPLY_DUR_MAX_S <= 255U) && (TONE_REPLY_DELAY_MAX_S <= 255U) && (TONE_REPLY_DUR_MIN_S >= 1U) && (TONE_REPLY_THRESH_MAX_DS <= 255U) && (TONE_REPLY_THRESH_MAX_DS * 10U <= 1000U), "значення -- байт блоку 19");

/* Стани машини. TR_ST_WAITCLOSE -- НЕ пауза, а умова коректності: «свіже відкриття» (спостережено закрито -> відкрито). Відгук можна почати лише від сигналу, що
 * ВІДКРИВ шумодав на очах у машини; інакше вона відповіла б на стан «шумодав уже відкритий» одразу після власної передачі (тону/PTT), на старті, при вмиканні
 * функції, при поверненні на екран каналу, після скасування -- без жодного нового сигналу. Із WAITCLOSE вихід -- одразу, щойно шумодав закритий і передача дозволена
 * (часу не чекає). */
enum { TR_ST_IDLE = 0, TR_ST_RX, TR_ST_DELAY, TR_ST_TX, TR_ST_WAITCLOSE };
/* Дії, які має виконати обгортка */
enum { TR_ACT_NONE = 0, TR_ACT_START, TR_ACT_STOP };

typedef struct
{
	uint32_t t;        /* ticksGetMillis() початку поточного стану */
	uint8_t  state;    /* TR_ST_* */
} toneReplySm_t;

typedef struct
{
	uint16_t freqHz;
	uint8_t  durS;     /* с */
	uint8_t  delayS;   /* с */
	uint8_t  threshDs; /* 0,1 с: R110, поріг тривалості сигналу (R102 -- цілі секунди) */
	uint8_t  start;    /* TONE_REPLY_START_* (R141) */
} toneReplyCfg_t;

typedef struct
{
	uint8_t version;
	uint8_t dur;       /* v2..v4: с; v1: ×100 мс */
	uint8_t delay;     /* v2..v4: с; v1: ×100 мс */
	uint8_t flags;     /* v2..v4: біт 0 -- увімкнено; v4: біт 1 -- «Одразу» */
	uint8_t freqLo;
	uint8_t freqHi;
	uint8_t thresh;    /* v4: 0,1 с; v3: с; v2: 0, не використовується */
	uint8_t reserved1;
} toneReplyOnFlash_t;

/* Крок стан-машини (чиста функція). enabled -- функцію ввімкнено; rxOpen -- шумодав відкритий (чути сигнал); txAllowed -- передача зараз дозволена
 * (екран, канал FM, без заборон); cancel -- користувач щось натиснув (PTT, клавіша) або змінився канал. Повертає TR_ACT_*. */
int toneReplyStep(toneReplySm_t *s, uint32_t now, bool enabled, bool rxOpen, bool txAllowed, bool cancel, const toneReplyCfg_t *cfg);
/* Межі значень: привести налаштування до дозволених. */
void toneReplyCfgClamp(toneReplyCfg_t *c);
void toneReplyCfgDefaults(toneReplyCfg_t *c);
/* Розібрати блок: повертає версію, з якої прочитано (4; 3, 2 і 1 -- з міграцією), або 0 -- невідома/сміття (типові значення, вимкнено). */
int toneReplyCfgParse(const toneReplyOnFlash_t *raw, toneReplyCfg_t *c, bool *enabled);
/* Зібрати блок версії 4. */
void toneReplyCfgBuild(toneReplyOnFlash_t *raw, const toneReplyCfg_t *c, bool enabled);

#if defined(TONE_REPLY_ENABLED)
/* Обгортка на рації (UI-задача). */
void toneReplyLoad(void);                  /* старт: налаштування й «увімкнено» з блоку 19; стан-машина -- ЧЕКАЮ, на старті нічого не передається */
void toneReplyTick(const void *ev);        /* головний цикл (applicationMain), кожен прохід; ev -- uiEvent_t* цього проходу */
void toneReplyAbort(void);                 /* PTT: негайно зупинити тон/затримку (до відкриття екрана передачі) */
bool toneReplyIsEnabled(void);
void toneReplySetEnabled(bool on);
bool toneReplyIsTransmitting(void);
toneReplyCfg_t *toneReplyCfg(void);        /* поточні (редаговані меню) налаштування */
bool toneReplySave(void);                  /* записати блок 19 (v4), якщо змінилось (налаштування або «увімкнено») або у флеші ще v1/v2/v3 */
void toneReplyMenuCancel(void);            /* меню: повернути збережене */
#endif

#endif
#endif /* FUNCTIONS_TONE_REPLY_H_ */
