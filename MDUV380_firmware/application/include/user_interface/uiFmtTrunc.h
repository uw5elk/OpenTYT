/*
 * R122-AUDITFIX: явне й передбачуване обрізання рядків меню/шапки в буфер фіксованої довжини.
 *
 * snprintf("%s %d", ...) у буфер на 16 символів мовчки відрізає КІНЕЦЬ -- тобто число (кількість зон, ТГ, значення «Увімк.») пропадає,
 * а довга мітка лишається. Тут навпаки: частина, яку не можна втрачати (число, значення, позначка), лишається цілою, а коротшає
 * інша (мітка або назва). Для коротких рядків результат ТОЙ САМИЙ, що давав snprintf.
 *
 *   uiFmtKeepTail(out, sz, head, sep, tail)  -- out = head [sep] tail;  tail цілий, head коротшає (мітка + число: «У зонах 12»).
 *   uiFmtKeepHead(out, sz, head, sep, tail)  -- out = head [sep] tail;  head цілий, tail коротшає (число + назва: «12 Назва…»).
 *   uiFmtI(buf12, v)                          -- ціле у рядок (buf12 -- 12 байтів: найдовше «-2147483648» + NUL).
 *
 * sep == 0 -- без роздільника. Усе -- static inline: у збірці, що цих функцій не викликає (типова), код не потрапляє в образ.
 * Рядки -- однобайтові (cp1251 у прошивці), тож обрізання за байтами не рве символ.
 */
#ifndef UI_FMT_TRUNC_H_
#define UI_FMT_TRUNC_H_

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static inline const char *uiFmtI(char *buf12, long v)
{
	(void)snprintf(buf12, 12, "%ld", v);
	return buf12;
}

static inline void uiFmtKeepTail(char *out, size_t sz, const char *head, char sep, const char *tail)
{
	size_t room;
	size_t hl = strlen(head);
	size_t tl = strlen(tail);
	size_t sl = (sep != 0) ? 1U : 0U;
	size_t n;

	if (sz == 0U)
	{
		return;
	}

	room = sz - 1U;

	if (tl >= room)
	{
		/* хвіст сам не вміщується -- коротшає він (голову відкинуто) */
		memcpy(out, tail, room);
		out[room] = 0;
		return;
	}

	room -= tl;

	if ((hl + sl) > room)
	{
		/* голова коротшає (роздільник лишається, якщо після нього є хоч один символ голови) */
		if (room > sl)
		{
			hl = room - sl;
		}
		else
		{
			hl = 0U;
			sl = 0U;
		}
	}

	memcpy(out, head, hl);
	n = hl;

	if (sl != 0U)
	{
		out[n++] = sep;
	}

	memcpy(out + n, tail, tl);
	out[n + tl] = 0;
}

static inline void uiFmtKeepHead(char *out, size_t sz, const char *head, char sep, const char *tail)
{
	size_t room;
	size_t hl = strlen(head);
	size_t tl = strlen(tail);
	size_t n;

	if (sz == 0U)
	{
		return;
	}

	room = sz - 1U;

	if (hl > room)
	{
		memcpy(out, head, room);
		out[room] = 0;
		return;
	}

	memcpy(out, head, hl);
	n = hl;

	if ((sep != 0) && (n < room))
	{
		out[n++] = sep;
	}

	if (tl > (room - n))
	{
		tl = room - n;
	}

	memcpy(out + n, tail, tl);
	out[n + tl] = 0;
}

#endif /* UI_FMT_TRUNC_H_ */
