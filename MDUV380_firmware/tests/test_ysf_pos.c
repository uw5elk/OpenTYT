/* YSF DN: позиція (Mic-E) у повідомленні FN 6+7 -- розбір і складання (ysf_pos.c). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "functions/ysf_pos.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else { printf("ok   %s\n", msg); } } while (0)

static int near(int32_t a, int32_t b, int32_t tol) { return abs(a - b) <= tol; }

int main(void)
{
	/* приклад зі специфікації RadioFoundry: 52.2345 N, 0.5 W, стоїть */
	const uint8_t ex[20] = { 0x01, 0x22, 0x62, 0x5F, 0x27, 0x55, 0x32, 0x51, 0x54, 0x50, 0x57, 0x76, 0x3A, 0x1C, 0x6C, 0x20, 0x1C, 0x20, 0x03, 0x75 };
	int32_t la = 0, lo = 0;

	CHECK(ysfPosGet(ex, &la, &lo), "приклад специфікації розбирається");
	CHECK(near(la, 522345000, 2000) && near(lo, -5000000, 2000), "52.2345 N, 0.5 W");

	uint8_t m[20];
	const int32_t pts[][2] = { { 504500000, 305200000 }, { -338688000, 1512093000 }, { 498400000, 240300000 }, { 1000000, -1000000 }, { 640000000, 1795000000 }, { -900000000, -1799000000 } };

	for (unsigned i = 0; i < sizeof(pts) / sizeof(pts[0]); i++)
	{
		char msg[96];

		ysfPosPut(pts[i][0], pts[i][1], (uint8_t)i, m);
		snprintf(msg, sizeof(msg), "туди й назад %ld, %ld", (long)pts[i][0], (long)pts[i][1]);
		CHECK(ysfPosGet(m, &la, &lo) && near(la, pts[i][0], 2000) && near(lo, pts[i][1], 2000), msg);
	}

	ysfPosPut(504500000, 305200000, 3, m);
	m[19] ^= 1;
	CHECK(!ysfPosGet(m, &la, &lo), "зіпсована сума -- відкинуто");
	ysfPosPut(504500000, 305200000, 3, m);
	m[2] = 0x61;
	CHECK(!ysfPosGet(m, &la, &lo), "тип 0x61 (без позиції) -- відкинуто");
	const uint8_t nopos[20] = { 0x01, 0x22, 0x61, 0x5F, 0x2B, 0x03, 0x11 };
	CHECK(!ysfPosGet(nopos, &la, &lo), "повідомлення без позиції -- відкинуто");

	printf(fails ? "test_ysf_pos: ПРОВАЛІВ %d\n" : "test_ysf_pos: усе гаразд\n", fails);
	return fails ? 1 : 0;
}
