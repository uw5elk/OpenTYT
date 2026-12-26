/*
 * ysf_demod.c -- демодулятор C4FM з FM-копії HR-C6000. Опис -- ysf_demod.h.
 */
#include "functions/ysf_demod.h"
#include <string.h>
#include <math.h>

#if defined(YSF_ENABLED) || !defined(STM32F405xx)
#if !defined(STM32F405xx)
#define YSF_FAR
#else
#define YSF_FAR __attribute__((section(".sfr_test_text")))   /* код за кодеком */
#endif

#define SPS            5
#define FRAME_SYMS     480
#define SYNC_SYMS      20
#define FRAME_SAMPLES  (FRAME_SYMS * SPS)
#define SYNC_TH        0.80f        /* пошук з нуля */
#define SYNC_TH_LOCK   0.55f        /* у вікні після доброго кадру */
#define SYNC_WIN       8
#define LV_MU          0.03f        /* крок стеження центрів рівнів */

/* RRC 0,2, 8 символів в обидва боки, 24 кГц (81 відлік, нормовано за енергією); фаза p -- кожен третій від p. */
static const float RRC[81] = {
-0.001304f, 0.000949f, 0.002815f, 0.003251f, 0.001928f, -0.000522f, -0.002771f, -0.003486f,
-0.002095f, 0.000782f, 0.003548f, 0.004422f, 0.002476f, -0.001665f, -0.005900f, -0.007593f,
-0.005000f, 0.001513f, 0.009208f, 0.013962f, 0.012236f, 0.003159f, -0.010362f, -0.022283f,
-0.025839f, -0.016875f, 0.003407f, 0.027740f, 0.044909f, 0.044235f, 0.020835f, -0.020597f,
-0.065404f, -0.092733f, -0.082549f, -0.023501f, 0.081342f, 0.213364f, 0.342747f, 0.437126f,
0.471681f, 0.437126f, 0.342747f, 0.213364f, 0.081342f, -0.023501f, -0.082549f, -0.092733f,
-0.065404f, -0.020597f, 0.020835f, 0.044235f, 0.044909f, 0.027740f, 0.003407f, -0.016875f,
-0.025839f, -0.022283f, -0.010362f, 0.003159f, 0.012236f, 0.013962f, 0.009208f, 0.001513f,
-0.005000f, -0.007593f, -0.005900f, -0.001665f, 0.002476f, 0.004422f, 0.003548f, 0.000782f,
-0.002095f, -0.003486f, -0.002771f, -0.000522f, 0.001928f, 0.003251f, 0.002815f, 0.000949f,
-0.001304f
};

/* Sync D4 71 C9 63 4D у рівнях символів (дібіт 01 = +3, 00 = +1, 10 = -1, 11 = -3). */
static const int8_t SYNC_LV[SYNC_SYMS] = { -3, 3, 3, 1, 3, -3, 1, 3, -3, 1, -1, 3, 3, -1, 1, -3, 3, 1, -3, 3 };

YSF_FAR void ysfDemodInit(ysfDemod_t *d)
{
	memset(d, 0, sizeof(*d));
	d->sign = 1;
	ysfToneInit(&d->tone);
}

static inline float yAt(const ysfDemod_t *d, uint32_t n)
{
	return d->y[n & (YSF_DEMOD_RING - 1u)];
}

/* Нормована кореляція з sync, що закінчується відліком n (символи n-95, n-90 ... n). */
static YSF_FAR float syncCorr(const ysfDemod_t *d, uint32_t n)
{
	float c = 0.0f, e = 0.0f;
	uint32_t s0 = n - (uint32_t)((SYNC_SYMS - 1) * SPS);

	for (int k = 0; k < SYNC_SYMS; k++)
	{
		float v = yAt(d, s0 + (uint32_t)(k * SPS));

		c += v * (float)SYNC_LV[k];
		e += v * v;
	}
	/* сума квадратів рівнів sync = 124 */
	return (e > 1e-6f) ? (c / sqrtf(e * 124.0f)) : 0.0f;
}

static YSF_FAR void startFrame(ysfDemod_t *d, uint32_t end, float corr, bool fromLock)
{
	uint32_t s0 = end - (uint32_t)((SYNC_SYMS - 1) * SPS);
	float sy = 0.0f, sl = 0.0f, sll = 0.0f, syl = 0.0f;

	d->sign = (corr < 0.0f) ? -1 : 1;
	for (int k = 0; k < SYNC_SYMS; k++)
	{
		float v = (float)d->sign * yAt(d, s0 + (uint32_t)(k * SPS));
		float l = (float)SYNC_LV[k];

		sy += v;
		sl += l;
		sll += l * l;
		syl += v * l;
	}
	/* найменші квадрати v = a l + b */
	float den = (float)SYNC_SYMS * sll - sl * sl;
	d->a = ((float)SYNC_SYMS * syl - sl * sy) / den;
	d->b = (sy - d->a * sl) / (float)SYNC_SYMS;
	if (d->a <= 1e-6f)
	{
		return;
	}
	/* центри рівнів: навпіл -- пряма з sync і середнє символів кожного рівня в sync (у sync є всі чотири) */
	{
		float sum[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		float cnt[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

		for (int k = 0; k < SYNC_SYMS; k++)
		{
			int li = (SYNC_LV[k] + 3) / 2;

			sum[li] += (float)d->sign * yAt(d, s0 + (uint32_t)(k * SPS));
			cnt[li] += 1.0f;
		}
		for (int li = 0; li < 4; li++)
		{
			float lin = d->a * (float)(2 * li - 3) + d->b;

			d->cen[li] = (cnt[li] > 0.0f) ? (0.5f * lin + 0.5f * (sum[li] / cnt[li])) : lin;
		}
	}
	static const uint8_t sync[5] = { 0xD4, 0x71, 0xC9, 0x63, 0x4D };
	memcpy(d->frame, sync, 5);
	d->symIdx = SYNC_SYMS;
	d->nextSym = end + SPS;
	d->evmAcc = 0.0f;
	d->inFrame = 1;
	d->candActive = 0;
	d->syncs++;
	if (fromLock)
	{
		d->lockedSyncs++;
	}
	d->expectAt = end + FRAME_SAMPLES;
}

static YSF_FAR void takeSymbol(ysfDemod_t *d, float y, ysfDemodFrameCb_t cb, void *ctx)
{
	float r = (float)d->sign * y;
	float v = (r - d->b) / d->a;
	uint8_t dib;
	float lv;
	int li;

	if (r >= 0.5f * (d->cen[2] + d->cen[3]))
	{
		li = 3;
		dib = 1u;   /* +3 */
	}
	else if (r >= 0.5f * (d->cen[1] + d->cen[2]))
	{
		li = 2;
		dib = 0u;   /* +1 */
	}
	else if (r >= 0.5f * (d->cen[0] + d->cen[1]))
	{
		li = 1;
		dib = 2u;   /* -1 */
	}
	else
	{
		li = 0;
		dib = 3u;   /* -3 */
	}
	lv = (float)(2 * li - 3);
	d->cen[li] += LV_MU * (r - d->cen[li]);
	d->evmAcc += (v - lv) * (v - lv);
	int i = d->symIdx;
	d->frame[i >> 2] = (uint8_t)((d->frame[i >> 2] & ~(3u << (6 - 2 * (i & 3)))) | (dib << (6 - 2 * (i & 3))));
	d->symIdx++;
	d->nextSym += SPS;
	if (d->symIdx >= FRAME_SYMS)
	{
		float evm = sqrtf(d->evmAcc / (float)(FRAME_SYMS - SYNC_SYMS)) / 3.0f;
		bool fromLock = (d->locked != 0);

		d->inFrame = 0;
		d->locked = (evm < 0.30f) ? 1u : 0u;   /* поганий кадр -- далі шукаємо з нуля */
		cb(d->frame, evm, fromLock, ctx);
	}
}

/* Sync DMR (ETSI TS 102 361-1, 9.1.1): BS, MS, прямий режим TS1, TS2 -- лише рівні +-3, тож знак символу. Голос і дані -- той самий
 * візерунок з оберненим знаком (XOR 0xAAAA...): кореляція за модулем ловить обидва. */
#define DMR_SYNC_SYMS  24
#define DMR_SYNC_TH    0.85f
static const int8_t DMR_SYNC[4][DMR_SYNC_SYMS] = {
	{ 1, -1, 1, 1, 1, 1, -1, -1, -1, 1, 1, -1, -1, 1, -1, -1, 1, -1, 1, 1, -1, -1, 1, -1 },     /* BS  0x755FD7DF75F7 */
	{ 1, -1, -1, -1, 1, -1, -1, 1, 1, 1, -1, 1, -1, 1, 1, 1, 1, -1, -1, 1, -1, -1, -1, 1 },     /* MS  0x7F7D5DD57DFD */
	{ 1, 1, -1, 1, 1, 1, 1, -1, 1, -1, -1, -1, 1, -1, 1, -1, 1, 1, 1, -1, -1, -1, -1, -1 },     /* TS1 0x5D577F7757FF */
	{ 1, -1, -1, 1, -1, -1, -1, -1, -1, 1, 1, 1, -1, -1, 1, 1, 1, 1, -1, 1, 1, 1, -1, -1 }      /* TS2 0x7DFFD5F55D5F */
};

static YSF_FAR void dmrCheck(ysfDemod_t *d, uint32_t n)
{
	float v[DMR_SYNC_SYMS];
	float e = 0.0f, best = 0.0f;
	uint32_t s0;

	if ((n < (uint32_t)((DMR_SYNC_SYMS - 1) * SPS)) || ((d->dmrSyncs != 0u) && ((n - d->dmrLastN) < (uint32_t)(DMR_SYNC_SYMS * SPS))))
	{
		return;   /* мало відліків або щойно знайдений sync -- той самий */
	}
	s0 = n - (uint32_t)((DMR_SYNC_SYMS - 1) * SPS);
	for (int k = 0; k < DMR_SYNC_SYMS; k++)
	{
		v[k] = yAt(d, s0 + (uint32_t)(k * SPS));
		e += v[k] * v[k];
	}
	if (e <= 1e-6f)
	{
		return;
	}
	for (int p = 0; p < 4; p++)
	{
		float c = 0.0f;

		for (int k = 0; k < DMR_SYNC_SYMS; k++)
		{
			c += (DMR_SYNC[p][k] > 0) ? v[k] : -v[k];
		}
		c = fabsf(c);
		if (c > best)
		{
			best = c;
		}
	}
	if ((best / sqrtf(e * (float)DMR_SYNC_SYMS)) >= DMR_SYNC_TH)
	{
		d->dmrSyncs++;
		d->dmrLastN = n;
	}
}

/* Один відлік 24 кГц. */
static YSF_FAR void step24(ysfDemod_t *d, float y, ysfDemodFrameCb_t cb, void *ctx)
{
	uint32_t n = d->n++;

	d->y[n & (YSF_DEMOD_RING - 1u)] = y;
	if (d->inFrame)
	{
		if (n == d->nextSym)
		{
			takeSymbol(d, y, cb, ctx);
		}
		return;
	}
	if (d->dmrScan)
	{
		dmrCheck(d, n);
	}
	if (n < (uint32_t)((SYNC_SYMS - 1) * SPS))
	{
		return;
	}
	if (d->locked)
	{
		/* Вікно навколо очікуваного кінця sync: найкращий збіг у вікні з нижчим порогом */
		if ((int32_t)(n - (d->expectAt - SYNC_WIN)) < 0)
		{
			return;
		}
		float c = syncCorr(d, n);

		if ((d->candActive == 0u) || (fabsf(c) > fabsf(d->candBest)))
		{
			d->candActive = 1u;
			d->candBest = c;
			d->candAt = n;
		}
		if ((int32_t)(n - (d->expectAt + SYNC_WIN)) >= 0)
		{
			if (fabsf(d->candBest) >= SYNC_TH_LOCK)
			{
				startFrame(d, d->candAt, d->candBest, true);
				/* символи після sync уже в кільці? nextSym = candAt + 5 <= n: дозбираємо з кільця */
				while (d->inFrame && ((int32_t)(n - d->nextSym) >= 0))
				{
					takeSymbol(d, yAt(d, d->nextSym), cb, ctx);
				}
			}
			else
			{
				d->locked = 0;
				d->candActive = 0;
				d->lost++;
			}
		}
		return;
	}
	float c = syncCorr(d, n);

	if (d->candActive)
	{
		if (fabsf(c) > fabsf(d->candBest))
		{
			d->candBest = c;
			d->candAt = n;
		}
		if ((n - d->candAt) >= (uint32_t)SPS)
		{
			startFrame(d, d->candAt, d->candBest, false);
			while (d->inFrame && ((int32_t)(n - d->nextSym) >= 0))
			{
				takeSymbol(d, yAt(d, d->nextSym), cb, ctx);
			}
		}
	}
	else if (fabsf(c) >= SYNC_TH)
	{
		d->candActive = 1u;
		d->candBest = c;
		d->candAt = n;
	}
}

YSF_FAR void ysfDemodPush(ysfDemod_t *d, const int16_t *x, int n, ysfDemodFrameCb_t cb, void *ctx)
{
	if ((d->xPos >= YSF_DEMOD_TAPS) || (d->symIdx > FRAME_SYMS))
	{
		ysfDemodInit(d);   /* стан зіпсовано (позичений буфер затерли) -- почати з нуля, а не писати за межі */
	}
	for (int i = 0; i < n; i++)
	{
		float v = (float)x[i];

		d->dc += (v - d->dc) * (1.0f / 512.0f);     /* постійна складова, ~64 мс */
		d->x[d->xPos] = ysfToneStep(&d->tone, (v - d->dc));   /* тон CTCSS ретранслятора -- геть */
		d->xPos = (uint8_t)((d->xPos + 1u) % YSF_DEMOD_TAPS);
		for (int p = 0; p < 3; p++)
		{
			float acc = 0.0f;
			int xi = (int)d->xPos - 1;                 /* найновіший відлік */

			for (int j = 0; j < YSF_DEMOD_TAPS; j++)
			{
				if (xi < 0)
				{
					xi += YSF_DEMOD_TAPS;
				}
				acc += RRC[3 * j + p] * d->x[xi];
				xi--;
			}
			step24(d, acc, cb, ctx);
		}
	}
}
#endif
