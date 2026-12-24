/*
 * test_ysf_frame.c -- кодер кадрів YSF (functions/ysf_frame.c) проти еталонних кадрів.
 * Еталони згенеровано цим кодером і перевірено незалежним декодером YSF (FICH Golay+CRC, CSD/DCH Viterbi+CRC,
 * VCH без виправлень, позивний і destination збігаються) -- 2026-12-24, YSF етап 0. Тут лише фіксуємо байти.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "functions/ysf_frame.h"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } } while (0)

static const char *V_HDR =
	"d471c9634d116d3af0702201fc2741d07283dd6f60330fbcd07d5c252998f3e3301014532e4dc0df2363c017607f1c88b7a5d3c3969426ea5cb9a85a"
	"ba46921014bea9ad2cc3c3451a9c9775a8f77fb81110f2c67573013e6cc949988f3def0e84251e4994640249060557f315d1931373f60dfbd5890193";
static const char *V_COMM_FN0 =
	"d471c9634d219d3a190fe191fc50bf918280d9f52cf30d22fbf79c25dcd0e77be7f9f87bb28e4336e4a23978493368334853a82fae7bb28e4336e4a2"
	"397849336833a9f05231867bb28e4336e4a239784933683318fb2cf7177bb28e4336e4a239784933683334dfc18d8c7bb28e4336e4a2397849336833";
static const char *V_COMM_FN1 =
	"d471c9634d218d4288ace182f3253791a011490b2cc3ff460df75f868887caec376e647bb28e4336e4a2397849336833ab43b606067bb28e4336e4a2"
	"3978493368330dfc7574767bb28e4336e4a2397849336833ccf917e0e37bb28e4336e4a2397849336833475101d9e07bb28e4336e4a2397849336833";
static const char *V_TERM =
	"d471c9634dd2cd3a2c8f63e1ff17da9c4281ab46ea730f3d9bbe9c258468f3e3301014532e4dc0df2363c017607f1c88b7a5d3c3969426ea5cb9a85a"
	"ba46921014bea9ad2cc3c3451a9c9775a8f77fb81110f2c67573013e6cc949988f3def0e84251e4994640249060557f315d1931373f60dfbd5890193";

static void pad(uint8_t *d, const char *s) { memset(d, ' ', 10); memcpy(d, s, strlen(s)); }

static void hex(const uint8_t *f, char *out) { for (int i = 0; i < 120; i++) sprintf(out + 2 * i, "%02x", f[i]); }

static ysfFich_t base(void) { ysfFich_t f; memset(&f, 0, sizeof f); f.cs = 2; f.cm = 1; f.ft = 6; f.dt = YSF_DT_VD2; f.dgid = 5; return f; }

int main(void)
{
	uint8_t f[120], c1[20], c2[20], d[10], p[7];
	char h[241];

	CHECK(ysfCrc16((const uint8_t *)"123456789", 9) == 0xCE3C, "crc 123456789");
	CHECK(ysfGolay24Encode(0) == 0, "golay 0");
	for (unsigned v = 0; v < 4096; v++) { uint32_t c = ysfGolay24Encode((uint16_t)v); if ((c >> 12) != v || (__builtin_popcount(c) & 1)) { CHECK(0, "golay systematic/parity"); break; } }

	memcpy(c1, "*****K7Q2Z", 10); pad(c1 + 10, "UR0ABC"); memset(c2, ' ', 20);
	ysfFich_t fi = base(); fi.fi = YSF_FI_HEADER;
	ysfWriteSyncFich(f, &fi); ysfWriteCsd(f, c1, c2); hex(f, h); CHECK(strcmp(h, V_HDR) == 0, "header");
	fi = base(); fi.fi = YSF_FI_TERMINATOR;
	ysfWriteSyncFich(f, &fi); ysfWriteCsd(f, c1, c2); hex(f, h); CHECK(strcmp(h, V_TERM) == 0, "terminator");
	for (int fn = 0; fn < 2; fn++)
	{
		fi = base(); fi.fi = YSF_FI_COMMS; fi.fn = (uint8_t)fn;
		ysfWriteSyncFich(f, &fi);
		if (fn == 0) memcpy(d, c1, 10); else pad(d, "UR0ABC");
		ysfWriteDch(f, d);
		for (int b = 0; b < 5; b++) ysfWriteVch(f, b, ysfAmbeSilence49);
		hex(f, h); CHECK(strcmp(h, fn ? V_COMM_FN1 : V_COMM_FN0) == 0, fn ? "comms fn1" : "comms fn0");
		for (int b = 0; b < 5; b++) { CHECK(ysfReadVch(f, b, p) == 0 && memcmp(p, ysfAmbeSilence49, 7) == 0, "vch roundtrip"); }
	}
	/* VCH: одна помилка в кожній трійці виправляється */
	srand(7);
	for (int t = 0; t < 50; t++)
	{
		uint8_t q[7], r[7]; for (int i = 0; i < 7; i++) q[i] = (uint8_t)rand(); q[6] &= 0x80;
		memset(f, 0, sizeof f); ysfWriteVch(f, 2, q);
		int fx = ysfReadVch(f, 2, r); CHECK(fx == 0 && memcmp(q, r, 7) == 0, "vch random");
	}
	printf("test_ysf_frame: %s\n", fails ? "FAIL" : "OK");
	return fails ? 1 : 0;
}
