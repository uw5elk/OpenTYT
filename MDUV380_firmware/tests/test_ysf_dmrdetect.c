/*
 * test_ysf_dmrdetect.c -- спектр, автовизначення мод (2026-12-26): пошук sync DMR у демодуляторі C4FM (functions/ysf_demod.c, dmrScan).
 * Сигнал DMR синтезовано так само, як C4FM у test_ysf_rx.c (4FSK, 4800 символів/с, RRC 0,2, 24 кГц -> 8 кГц FM-копії):
 *   - ретранслятор (BS): безперервні слоти по 30 мс, голос у слоті 1 (sync лише в кадрі A, раз на 360 мс), слот 2 простоює (sync даних кожні 60 мс);
 *   - рація напряму (MS / DMO TS1): лише кадри одного слота, голос -- sync раз на 360 мс, між кадрами -- шум;
 *   - на шумі (сигнал/шум як у слабкого DMR) і з постійною складовою.
 * Не має знаходити DMR: C4FM (кадри YSF з випадковими даними), голос FM (суміш тонів і шуму), чистий шум.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "functions/ysf_demod.h"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } else { printf("ok   %s\n", m); } } while (0)

static uint32_t rng = 12345u;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
static double gauss(void)
{
	double u = (rnd() + 1.0) / 16777217.0, v = (rnd() + 1.0) / 16777217.0;
	return sqrt(-2.0 * log(u)) * cos(2.0 * M_PI * v);
}

#define SPS 5
#define TAPS 81
static double h[TAPS];
static void rrcInit(void)
{
	for (int i = 0; i < TAPS; i++)
	{
		double t = (i - 40) / (double)SPS, a = 0.2, v;
		if (fabs(t) < 1e-9) v = 1.0 - a + 4.0 * a / M_PI;
		else if (fabs(fabs(4.0 * a * t) - 1.0) < 1e-9) v = a / sqrt(2.0) * ((1 + 2 / M_PI) * sin(M_PI / (4 * a)) + (1 - 2 / M_PI) * cos(M_PI / (4 * a)));
		else v = (sin(M_PI * t * (1 - a)) + 4 * a * t * cos(M_PI * t * (1 + a))) / (M_PI * t * (1 - 16 * a * a * t * t));
		h[i] = v;
	}
}

/* Рівні символів: 0 -- «нема сигналу» (символ пропущено: на місці -- лише шум). */
static double lvOfDibit(int dib) { return (dib == 1) ? 3 : (dib == 0) ? 1 : (dib == 2) ? -1 : -3; }

static const uint64_t BS_VOICE = 0x755FD7DF75F7ull, BS_DATA = 0xDFF57D75DF5Dull, MS_VOICE = 0x7F7D5DD57DFDull, TS1_VOICE = 0x5D577F7757FFull;

/* sym: рівні; on: чи є несуча на цьому символі. Повертає 8 кГц int16. */
static int16_t *render(const double *sym, const unsigned char *on, int nsym, double amp, double noise, double dc, int *nOut)
{
	int n24 = nsym * SPS + 2 * TAPS;
	double *x = calloc((size_t)n24, sizeof(double));
	for (int s = 0; s < nsym; s++)
	{
		if (!on[s]) continue;
		for (int i = 0; i < TAPS; i++) x[s * SPS + i] += sym[s] * h[i];
	}
	int n8 = n24 / 3;
	int16_t *a = malloc((size_t)n8 * sizeof(int16_t));
	for (int i = 0; i < n8; i++)
	{
		double v = x[3 * i] * amp / 3.0 + dc + gauss() * noise * amp;
		a[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
	free(x);
	*nOut = n8;
	return a;
}

static void putSync(double *sym, int at, uint64_t w)
{
	for (int k = 0; k < 24; k++) sym[at + k] = lvOfDibit((int)((w >> (46 - 2 * k)) & 3u));
}

/* DMR: kind 0 -- ретранслятор (обидва слоти, CACH), 1 -- рація напряму (MS, лише слот 1), 2 -- DMO TS1. secs -- тривалість. */
static int16_t *dmrSignal(int kind, double secs, double amp, double noise, double dc, int *n8)
{
	int bursts = (int)(secs / 0.030);
	int nsym = bursts * 144 + 200;
	double *sym = calloc((size_t)nsym, sizeof(double));
	unsigned char *on = calloc((size_t)nsym, 1);
	for (int b = 0; b < bursts; b++)
	{
		int at = 100 + b * 144, slot = b & 1, frame = (b >> 1) % 6;
		int carrier = (kind == 0) || (slot == 0);
		for (int s = 0; s < 144; s++)
		{
			sym[at + s] = lvOfDibit((int)(rnd() & 3u));
			on[at + s] = (unsigned char)carrier;
		}
		/* 12 символів CACH (або пауза в MS), 54 даних, 24 sync, 54 даних */
		int syncAt = at + 12 + 54;
		if (!carrier) continue;
		if (kind == 0)
		{
			if (slot == 0) { if (frame == 0) putSync(sym, syncAt, BS_VOICE); }   /* голос: sync лише в кадрі A */
			else putSync(sym, syncAt, BS_DATA);                                  /* простій слота 2: дані (idle) */
		}
		else if (frame == 0)
		{
			putSync(sym, syncAt, (kind == 1) ? MS_VOICE : TS1_VOICE);
		}
	}
	int16_t *a = render(sym, on, nsym, amp, noise, dc, n8);
	free(sym);
	free(on);
	return a;
}

/* C4FM: кадри по 480 символів, sync YSF на початку, решта -- випадкові дібіти. */
static int16_t *ysfSignal(double secs, double amp, double noise, int *n8)
{
	static const int8_t SYNC_LV[20] = { -3, 3, 3, 1, 3, -3, 1, 3, -3, 1, -1, 3, 3, -1, 1, -3, 3, 1, -3, 3 };
	int frames = (int)(secs / 0.1);
	int nsym = frames * 480 + 200;
	double *sym = calloc((size_t)nsym, sizeof(double));
	unsigned char *on = calloc((size_t)nsym, 1);
	for (int f = 0; f < frames; f++)
	{
		for (int s = 0; s < 480; s++)
		{
			int at = 100 + f * 480 + s;
			sym[at] = (s < 20) ? SYNC_LV[s] : lvOfDibit((int)(rnd() & 3u));
			on[at] = 1;
		}
	}
	int16_t *a = render(sym, on, nsym, amp, noise, 0.0, n8);
	free(sym);
	free(on);
	return a;
}

/* «Голос FM»: кілька тонів, що повільно міняються, плюс шум, 8 кГц. */
static int16_t *fmVoice(double secs, double amp, int *n8)
{
	int n = (int)(secs * 8000);
	int16_t *a = malloc((size_t)n * sizeof(int16_t));
	double ph[4] = { 0 };
	for (int i = 0; i < n; i++)
	{
		double t = i / 8000.0, v = 0.0;
		for (int k = 0; k < 4; k++)
		{
			double f = 200.0 + 350.0 * k + 150.0 * sin(2 * M_PI * (0.7 + 0.3 * k) * t);
			ph[k] += 2 * M_PI * f / 8000.0;
			v += sin(ph[k]) * (0.5 + 0.5 * sin(2 * M_PI * 3.0 * t + k));
		}
		v = v * amp / 3.0 + gauss() * 0.15 * amp;
		a[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
	*n8 = n;
	return a;
}

static int16_t *noiseOnly(double secs, double amp, int *n8)
{
	int n = (int)(secs * 8000);
	int16_t *a = malloc((size_t)n * sizeof(int16_t));
	for (int i = 0; i < n; i++)
	{
		double v = gauss() * amp;
		a[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
	*n8 = n;
	return a;
}

static void noFrame(const uint8_t f[120], float evm, bool fromLock, void *ctx) { (void)f; (void)evm; (void)fromLock; (void)ctx; }

/* Повертає кількість знайдених sync DMR; *firstMs -- коли знайдено другий (як ysf_modem вирішує «DMR»), -1 -- ні. */
static int run(int16_t *a, int n, int chunk, int *secondMs)
{
	static ysfDemod_t d;
	ysfDemodInit(&d);
	d.dmrScan = 1;
	*secondMs = -1;
	for (int i = 0; i < n; i += chunk)
	{
		int m = (n - i < chunk) ? (n - i) : chunk;
		ysfDemodPush(&d, a + i, m, noFrame, NULL);
		if ((*secondMs < 0) && (d.dmrSyncs >= 2u)) *secondMs = (i + m) / 8;
	}
	free(a);
	return (int)d.dmrSyncs;
}

int main(void)
{
	char m[128];
	int n, t, c;
	rrcInit();

	/* DMR: на чистому й шумному сигналі -- знайдено, і швидко (друга синхронізація -- до 1 с) */
	static const struct { const char *name; int kind; double noise, dc; } dm[] = {
		{ "ретранслятор (BS)", 0, 0.02, 0 }, { "ретранслятор, шум", 0, 0.25, 0 }, { "ретранслятор, зсув DC", 0, 0.05, 1500 },
		{ "рація напряму (MS)", 1, 0.02, 0 }, { "MS, шум", 1, 0.25, 0 }, { "MS, сильний шум", 1, 0.4, 0 }, { "DMO TS1", 2, 0.05, 0 },
	};
	for (unsigned k = 0; k < sizeof dm / sizeof dm[0]; k++)
	{
		int16_t *a = dmrSignal(dm[k].kind, 3.0, 4000.0, dm[k].noise, dm[k].dc, &n);
		c = run(a, n, 256, &t);
		snprintf(m, sizeof m, "DMR %s: знайдено %d sync, друга за %d мс", dm[k].name, c, t);
		CHECK((c >= 3) && (t >= 0) && (t <= 1000), m);
	}
	/* Слабший рівень копії (рація далеко, AGC ще не підняв) */
	{
		int16_t *a = dmrSignal(0, 3.0, 1200.0, 0.15, 0, &n);
		c = run(a, n, 64, &t);
		snprintf(m, sizeof m, "DMR слабкий рівень: знайдено %d, друга за %d мс", c, t);
		CHECK((c >= 3) && (t >= 0) && (t <= 1000), m);
	}

	/* Хибних не має бути: C4FM, голос FM, шум -- по 60 с */
	{
		int16_t *a = ysfSignal(60.0, 4000.0, 0.05, &n);
		c = run(a, n, 256, &t);
		snprintf(m, sizeof m, "C4FM 60 с: sync DMR %d (має бути 0..1)", c);
		CHECK(c <= 1, m);
	}
	{
		int16_t *a = ysfSignal(60.0, 4000.0, 0.3, &n);
		c = run(a, n, 256, &t);
		snprintf(m, sizeof m, "C4FM на шумі 60 с: sync DMR %d (має бути 0..1)", c);
		CHECK(c <= 1, m);
	}
	{
		int16_t *a = fmVoice(60.0, 6000.0, &n);
		c = run(a, n, 256, &t);
		snprintf(m, sizeof m, "голос FM 60 с: sync DMR %d (має бути 0..1)", c);
		CHECK(c <= 1, m);
	}
	{
		int16_t *a = noiseOnly(60.0, 3000.0, &n);
		c = run(a, n, 256, &t);
		snprintf(m, sizeof m, "шум 60 с: sync DMR %d (має бути 0..1)", c);
		CHECK(c <= 1, m);
	}
	/* Без dmrScan кореляція DMR не рахується (звичайний канал YSF: процесор не витрачається) */
	{
		static ysfDemod_t d;
		int16_t *a = dmrSignal(0, 2.0, 4000.0, 0.02, 0, &n);
		ysfDemodInit(&d);
		for (int i = 0; i < n; i += 256) ysfDemodPush(&d, a + i, (n - i < 256) ? (n - i) : 256, noFrame, NULL);
		free(a);
		CHECK(d.dmrSyncs == 0u, "без dmrScan sync DMR не шукається");
	}

	printf(fails ? "test_ysf_dmrdetect: ПРОВАЛІВ %d\n" : "test_ysf_dmrdetect: усе гаразд\n", fails);
	return fails ? 1 : 0;
}
