/*
 * ysf_pos.c -- позиція у виклику YSF DN (див. ysf_pos.h).
 *
 * Перенесено з RadioFoundry core/ysf/ysf_pos.c під ліцензією MIT:
 *   Copyright (c) 2026 The RadioFoundry Authors
 *   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
 *   documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
 *   rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
 *   persons to whom the Software is furnished to do so, subject to the following conditions: The above copyright notice
 *   and this permission notice shall be included in all copies or substantial portions of the Software.
 *   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND.
 */
#include "functions/ysf_pos.h"

#if defined(YSF_ENABLED) || !defined(STM32F405xx)

#if defined(STM32F405xx)
#define POS_FAR __attribute__((section(".sfr_test_text")))   /* після кодека */
#else
#define POS_FAR
#endif

/* Байти 1-4 повідомлення й місця полів */
#define KIND_VOICE 0x22
#define TYPE_POS   0x62   /* 0x64 -- те саме тіло з іншої портативної */
#define TYPE_POS2  0x64
#define TYPE_END   0x5F
#define MODEL      0x2B
#define MSG_END    0x03
#define AT_LAT     5      /* шість цифр: dd mm hh */
#define AT_LON     11     /* градуси, хвилини, соті */
#define AT_SPEED   14
#define AT_EXTRA   17
#define BIAS       28     /* додається до кожного байта від AT_LON */
#define CMIN_DEG   6000   /* сотих хвилини в градусі */

static POS_FAR uint32_t toCmin(int32_t e7)
{
	uint32_t a = (e7 < 0) ? (0u - (uint32_t)e7) : (uint32_t)e7;

	if (a > 1800000000u)
	{
		a = 1800000000u;
	}
	return ((a / 10u * 6u) + 500u) / 1000u;
}

static POS_FAR int32_t fromCmin(uint32_t c, bool neg)
{
	int32_t e7 = (int32_t)((c * 1667u) - (c / 3u));   /* x 5000 / 3 без 64 біт */

	return neg ? -e7 : e7;
}

static POS_FAR uint8_t sum(const uint8_t *m, uint8_t n)
{
	uint8_t s = 0;

	while (n--)
	{
		s = (uint8_t)(s + *m++);
	}
	return s;
}

POS_FAR void ysfPosPut(int32_t lat, int32_t lon, uint8_t seq, uint8_t out[YSF_POS_BYTES])
{
	uint32_t la = toCmin(lat), lo = toCmin(lon), d;
	bool flag[6] = { true, false, true, (lat >= 0), false, (lon < 0) };   /* біти повідомлення 1 0 1, північ, зсув довготи, захід */
	uint32_t digits;

	if (la > (90u * CMIN_DEG))
	{
		la = 90u * CMIN_DEG;
	}
	if (lo >= (180u * CMIN_DEG))
	{
		lo = (180u * CMIN_DEG) - 1u;
	}
	d = lo / CMIN_DEG;
	flag[4] = ((d < 10u) || (d >= 100u));
	out[0] = seq;
	out[1] = KIND_VOICE;
	out[2] = TYPE_POS;
	out[3] = TYPE_END;
	out[4] = MODEL;
	digits = ((la / CMIN_DEG) * 10000u) + (la % CMIN_DEG);
	for (int i = 5; i >= 0; i--)
	{
		out[AT_LAT + i] = (uint8_t)((flag[i] ? 'P' : '0') + (digits % 10u));
		digits /= 10u;
	}
	out[AT_LON] = (uint8_t)(BIAS + ((d < 10u) ? (d + 90u) : ((d < 100u) ? d : ((d < 110u) ? (d - 20u) : (d - 100u)))));
	d = (lo % CMIN_DEG) / 100u;
	out[AT_LON + 1] = (uint8_t)(BIAS + ((d < 10u) ? (d + 60u) : d));
	out[AT_LON + 2] = (uint8_t)(BIAS + (lo % 100u));
	out[AT_SPEED] = 0x6C;   /* стоїмо: швидкості й курсу нема */
	out[AT_SPEED + 1] = 0x20;
	out[AT_SPEED + 2] = 0x1C;
	out[AT_EXTRA] = 0x20;
	out[AT_EXTRA + 1] = MSG_END;
	out[AT_EXTRA + 2] = sum(out, AT_EXTRA + 2);
}

POS_FAR bool ysfPosGet(const uint8_t m[YSF_POS_BYTES], int32_t *lat, int32_t *lon)
{
	bool whole = false;

	if ((m[1] != KIND_VOICE) || ((m[2] != TYPE_POS) && (m[2] != TYPE_POS2)) || (m[3] != TYPE_END))
	{
		return false;
	}
	/* кінець: 0x03 і сума всіх байтів до нього -- одразу після тіла або ще через байт */
	for (uint8_t n = AT_EXTRA; n <= (AT_EXTRA + 1); n++)
	{
		whole = whole || ((m[n] == MSG_END) && (m[n + 1] == sum(m, (uint8_t)(n + 1))));
	}
	if (whole == false)
	{
		return false;
	}
	return ysfPosBody(m, lat, lon);
}

/* Тіло позиції (байти 5..16, Mic-E) -- однакове у голосі DN і в маяку Group Monitor. */
POS_FAR bool ysfPosBody(const uint8_t *m, int32_t *lat, int32_t *lon)
{
	uint32_t dig[6], la, lo, d, mn, h;
	bool flag[6];

	for (int i = 0; i < 6; i++)
	{
		uint8_t c = m[AT_LAT + i];

		flag[i] = ((c >= 'P') && (c <= 'Y'));
		if ((flag[i] == false) && ((c < '0') || (c > '9')))
		{
			return false;
		}
		dig[i] = (uint32_t)(c - (flag[i] ? 'P' : '0'));
	}
	la = (dig[0] * 10u) + dig[1];
	mn = (dig[2] * 10u) + dig[3];
	if (mn > 59u)
	{
		return false;
	}
	la = (la * CMIN_DEG) + (mn * 100u) + (dig[4] * 10u) + dig[5];
	if ((m[AT_LON] < BIAS) || (m[AT_LON + 1] < BIAS) || (m[AT_LON + 2] < BIAS))
	{
		return false;
	}
	d = (uint32_t)(m[AT_LON] - BIAS) + (flag[4] ? 100u : 0u);
	if ((d >= 190u) && (d <= 199u))
	{
		d -= 190u;
	}
	else if ((d >= 180u) && (d <= 189u))
	{
		d -= 80u;
	}
	mn = (uint32_t)(m[AT_LON + 1] - BIAS);
	if (mn >= 60u)
	{
		mn -= 60u;
	}
	h = (uint32_t)(m[AT_LON + 2] - BIAS);
	if ((d > 179u) || (mn > 59u) || (h > 99u) || (la > (90u * CMIN_DEG)))
	{
		return false;
	}
	lo = (d * CMIN_DEG) + (mn * 100u) + h;
	*lat = fromCmin(la, (flag[3] == false));
	*lon = fromCmin(lo, flag[5]);
	return true;
}

#endif
