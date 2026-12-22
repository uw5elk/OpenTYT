/* CLEAN-5: numParseDouble() проти strtod() з libc -- побітова рівність double і float на рядках NMEA і полях TLE. */
#include "functions/numparse.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static int fails = 0, checks = 0;

static void cmp(const char *s)
{
	double a = numParseDouble(s), b = strtod(s, NULL);
	float fa = (float)a, fb = (float)b;
	checks++;
	if ((memcmp(&a, &b, sizeof a) != 0) || (memcmp(&fa, &fb, sizeof fa) != 0))
	{
		if (fails < 20) { printf("ПРОВАЛ: \"%s\" numParse=%.17g strtod=%.17g\n", s, a, b); }
		fails++;
	}
}

static uint32_t rng = 12345U;
static uint32_t rnd(void) { rng = rng * 1664525U + 1013904223U; return rng >> 8; }

static void digits(char *p, int n) { for (int i = 0; i < n; i++) { p[i] = (char)('0' + rnd() % 10); } p[n] = 0; }

/* поле фіксованої ширини: ціла частина з n1 цифр, крапка, n2 цифр; ведучі нулі можуть бути пробілами */
static void field(char *out, int n1, int n2, int sign, int spaces)
{
	char a[24], b[24];
	digits(a, n1); digits(b, n2);
	int k = 0;
	if (spaces) { while ((k < n1 - 1) && (a[k] == '0')) { a[k++] = ' '; } }
	sprintf(out, "%s%s%s%s", sign ? ((rnd() & 1) ? "-" : "+") : "", a, (n2 >= 0) ? "." : "", (n2 >= 0) ? b : "");
}

int main(void)
{
	/* відомі рядки: NMEA (широта/довгота DDMM.MMMM, HDOP, висота, швидкість, курс) і поля TLE ISS 2008 */
	const char *known[] = { "4807.038", "01131.000", "4916.45", "12311.12", "5130.5678", "03024.12345", "0.9", "1.2", "99.99", "545.4",
		"-12.3", "0.000", "022.4", "084.4", "359.99", "", ".", "-", "+", " ", "-0", "-0.0", "1.2.3", "12a3", " 51.6416", "247.4627",
		"0006703", "130.5360", "325.0288", "15.72125391", "56353", "08264.51782528", "-.00002182", " .00001234", "24", "08",
		"00000-0", "-11606-4", "  .0000218", "0.000000000000000000001", "123456789012345", "900719925474099", "-.", "+.5", "\t7.25",
		NULL };
	/* > 15 значущих цифр numParseDouble не округлює як strtod (зайві цифри відкидає) -- у NMEA і TLE таких рядків нема (найдовший -- епоха TLE, 13 цифр). */
	for (int i = 0; known[i]; i++) { cmp(known[i]); }

	char buf[64];
	for (int it = 0; it < 300000; it++)
	{
		/* NMEA */
		field(buf, 4, 4 + (int)(rnd() % 3), 0, 0); cmp(buf);           // DDMM.MMMM(M)
		field(buf, 5, 4 + (int)(rnd() % 3), 0, 0); cmp(buf);           // DDDMM.MMMM(M)
		field(buf, 1 + (int)(rnd() % 3), 1 + (int)(rnd() % 3), 0, 0); cmp(buf);   // HDOP/швидкість/курс
		field(buf, 1 + (int)(rnd() % 5), 1, (int)(rnd() & 1), 0); cmp(buf);       // висота зі знаком
		/* TLE (ширини полів satelliteTLE2Native) */
		field(buf, 2, -1, 0, 0); cmp(buf);                              // рік
		field(buf, 5, 8, 0, 0); cmp(buf);                               // епоха 12 симв.
		sprintf(buf, "%c.%08u", (rnd() & 1) ? '-' : ' ', rnd() % 100000000U); cmp(buf);  // зміна руху 10 симв.
		field(buf, 3, 4, 0, 1); cmp(buf);                               // нахил/RAAN/аргумент/аномалія 8 симв.
		field(buf, 7, -1, 0, 0); cmp(buf);                              // ексцентриситет 7 симв.
		field(buf, 2, 8, 0, 1); cmp(buf);                               // середній рух 11 симв.
		field(buf, 5, -1, 0, 1); cmp(buf);                              // номер витка 5 симв.
		/* довільні короткі десяткові до 15 значущих цифр */
		int n1 = (int)(rnd() % 9), n2 = (int)(rnd() % 7);
		field(buf, n1 ? n1 : 1, n2, (int)(rnd() & 1), (int)(rnd() & 1)); cmp(buf);
	}
	printf("numparse: %d перевірок, %d провалів\n", checks, fails);
	return fails ? 1 : 0;
}
