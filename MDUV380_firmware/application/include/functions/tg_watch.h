/*
 * tg_watch.h -- R130-EVBCN (рішення 20): ручна зміна активного TG передачі (trxTalkGroupOrPcId) як подія маяка.
 *
 * Опитування, а не хуки в кожного, хто пише trxTalkGroupOrPcId: подія -- коли значення відрізняється від «стабільного» і НЕ змінювалось
 * щонайменше TG_WATCH_STABLE_MS, поки ми не передаємо (і не скануємо -- це вирішує викликач, параметр hold). Так тимчасові зміни
 * (прокрутка списку TG, SK2-відповідь, RCTL-монітор на час передачі) не дають шквалу: змінилось і повернулось за < 2 с -- нічого;
 * під час передачі -- кандидат скидається, відлік 2 с починається заново після передачі.
 *
 * Стан -- 12 Б скалярами у викликача (dmr_pos.c і aprs.c, кожен свій). Лише з DMR_POS (і в хостових тестах).
 */
#ifndef _OPENGD77_TG_WATCH_H_
#define _OPENGD77_TG_WATCH_H_

#include <stdint.h>

#define TG_WATCH_STABLE_MS   2000U

typedef struct
{
	uint32_t stable;    /* TG, від якого рахуємо зміну */
	uint32_t cand;      /* поточний кандидат */
	uint32_t since;     /* коли кандидат з'явився */
} tgWatch_t;

/* Нова база без події: зміна каналу (вона сама -- подія), старт. */
static inline void tgWatchRebase(tgWatch_t *w, uint32_t tg)
{
	w->stable = tg;
	w->cand = tg;
}

/* 1 -- рівно один раз на стабільну зміну TG; hold != 0 -- передача / скан: кандидат скидається. */
static inline int tgWatchStep(tgWatch_t *w, uint32_t tg, int hold, uint32_t now)
{
	if (hold)
	{
		w->cand = w->stable;
		return 0;
	}
	if (tg == w->stable)
	{
		w->cand = tg;
		return 0;
	}
	if (tg != w->cand)
	{
		w->cand = tg;
		w->since = now;
		return 0;
	}
	if ((uint32_t)(now - w->since) >= TG_WATCH_STABLE_MS)
	{
		w->stable = tg;
		return 1;
	}
	return 0;
}

#endif /* _OPENGD77_TG_WATCH_H_ */
