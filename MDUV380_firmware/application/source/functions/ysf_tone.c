/*
 * ysf_tone.c -- прибирання тону CTCSS під C4FM (див. ysf_tone.h).
 */
#include "functions/ysf_tone.h"
#include <math.h>
#include <string.h>

#if defined(YSF_ENABLED) || !defined(STM32F405xx)

#if !defined(STM32F405xx)
#define TONE_FAR
#else
#define TONE_FAR __attribute__((section(".sfr_test_text")))   /* код за кодеком */
#endif

#define DEC       8u          /* 8 кГц -> 1 кГц */
#define FTRACK_N  128u        /* підстроювання частоти раз на 16 мс */
#define FTRACK_K  0.1f        /* частка виміряного відхилення, що виправляється за раз */
#define FTRACK_LVL 0.03f      /* тон сильніший за 3 % середнього |відліку| */
#define FTRACK_MAX 0.02f      /* не далі 2 % від стандартної */
#define BLK       500u        /* 0,5 с на 1 кГц: бін 2 Гц */
#define RATIO     10.0f       /* тон над середнім решти */
#ifndef YSF_TONE_MU
#define MU        0.0025f     /* крок віднімача: стала ~0,1 с */
#else
#define MU YSF_TONE_MU
#endif

/* стандартні тони CTCSS, Гц x 10 */
static const uint16_t TONES[YSF_TONE_COUNT] = {
	670, 693, 719, 744, 770, 797, 825, 854, 885, 915, 948, 974, 1000, 1035, 1072, 1109, 1148, 1188, 1230, 1273,
	1318, 1365, 1413, 1462, 1500, 1567, 1598, 1622, 1655, 1679, 1713, 1738, 1773, 1799, 1835, 1862, 1899, 1928, 1966, 1995,
	2035, 2065, 2107, 2181, 2257, 2291, 2336, 2418, 2503, 2541
};

/* 2 cos(2 pi f / 1 кГц) для TONES[] (пораховано заздалегідь: cosf на кожен відлік дорогий) */
static const float COEF[YSF_TONE_COUNT] = {
	1.8253832f, 1.8133819f, 1.7993594f, 1.7854234f, 1.7704626f,
	1.7544264f, 1.7372630f, 1.7189199f, 1.6986808f, 1.6784809f,
	1.6555725f, 1.6370217f, 1.6180340f, 1.5917927f, 1.5632151f,
	1.5337928f, 1.5018830f, 1.4682184f, 1.4318730f, 1.3936293f,
	1.3525181f, 1.3084259f, 1.2622183f, 1.2138641f, 1.1755705f,
	1.1064342f, 1.0737748f, 1.0482096f, 1.0126696f, 0.9865480f,
	0.9491598f, 0.9213911f, 0.8821346f, 0.8526955f, 0.8115595f,
	0.7804339f, 0.7374174f, 0.7034219f, 0.6585244f, 0.6240066f,
	0.5760583f, 0.5398566f, 0.4888549f, 0.3981886f, 0.3041778f,
	0.2618830f, 0.2057240f, 0.1029987f, -0.0037699f, -0.0515164f,
};

/* крок опорного генератора на 8 кГц: cos і sin (без cosf/sinf -- вони тягнуть libm до кодека) */
static const float ROT_C[YSF_TONE_COUNT] = {
	0.998615799f, 0.998519157f, 0.998405986f, 0.998293242f, 0.998171905f,
	0.998041495f, 0.997901516f, 0.997751449f, 0.997585310f, 0.997418899f,
	0.997229451f, 0.997075471f, 0.996917334f, 0.996697892f, 0.996457721f,
	0.996209135f, 0.995938006f, 0.995650217f, 0.995337464f, 0.995006043f,
	0.994647055f, 0.994258848f, 0.993848397f, 0.993414826f, 0.993068457f,
	0.992436209f, 0.992134376f, 0.991896660f, 0.991564046f, 0.991317961f,
	0.990963312f, 0.990698032f, 0.990320223f, 0.990034721f, 0.989632595f,
	0.989325809f, 0.988898172f, 0.988557160f, 0.988102554f, 0.987749696f,
	0.987254588f, 0.986876862f, 0.986338842f, 0.985364792f, 0.984329770f,
	0.983855378f, 0.983216719f, 0.982021365f, 0.980739286f, 0.980151980f,
};

static const float ROT_S[YSF_TONE_COUNT] = {
	0.052597395f, 0.054401224f, 0.056440120f, 0.058400376f, 0.060438802f,
	0.062555363f, 0.064750018f, 0.067022723f, 0.069451782f, 0.071802092f,
	0.074386972f, 0.076423193f, 0.078459096f, 0.081199215f, 0.084095246f,
	0.086990566f, 0.090041595f, 0.093169977f, 0.096453788f, 0.099814697f,
	0.103330708f, 0.107001607f, 0.110749105f, 0.114573053f, 0.117537397f,
	0.122761439f, 0.125177391f, 0.127047297f, 0.129617679f, 0.131486502f,
	0.134133199f, 0.136078691f, 0.138801497f, 0.140823475f, 0.143622166f,
	0.145720432f, 0.148594766f, 0.150846748f, 0.153796433f, 0.156046589f,
	0.159148921f, 0.161474641f, 0.164729140f, 0.170458874f, 0.176337470f,
	0.178965347f, 0.182441454f, 0.188769803f, 0.195321409f, 0.198247564f,
};
static const float WNOM[YSF_TONE_COUNT] = {
	0.052621677f, 0.054428093f, 0.056470128f, 0.058433623f, 0.060475659f,
	0.062596234f, 0.064795348f, 0.067073003f, 0.069507737f, 0.071863932f,
	0.074455746f, 0.076497781f, 0.078539816f, 0.081288710f, 0.084194683f,
	0.087100656f, 0.090163709f, 0.093305302f, 0.096603974f, 0.099981186f,
	0.103515478f, 0.107206849f, 0.110976760f, 0.114825211f, 0.117809725f,
	0.123071892f, 0.125506627f, 0.127391582f, 0.129983396f, 0.131868352f,
	0.134538705f, 0.136502201f, 0.139251094f, 0.141293130f, 0.144120563f,
	0.146241138f, 0.149147111f, 0.151424766f, 0.154409279f, 0.156686934f,
	0.159828526f, 0.162184721f, 0.165483393f, 0.171295339f, 0.177264365f,
	0.179934719f, 0.183469011f, 0.189909276f, 0.196585160f, 0.199569673f,
};

TONE_FAR void ysfToneInit(ysfTone_t *t)
{
	memset(t, 0, sizeof(*t));
	t->cand = -1;
	t->tone = -1;
	t->c = 1.0f;
}

static TONE_FAR void block(ysfTone_t *t)
{
	float p[YSF_TONE_COUNT];
	float sum = 0.0f;
	int best = 0;

	for (int k = 0; k < YSF_TONE_COUNT; k++)
	{
		float cf = COEF[k];

		p[k] = (t->s1[k] * t->s1[k]) + (t->s2[k] * t->s2[k]) - (cf * t->s1[k] * t->s2[k]);
		sum += p[k];
		if (p[k] > p[best])
		{
			best = k;
		}
	}
	/* середнє решти, без сусідів кращого (витік у сусідні біни) */
	float rest = sum - p[best];
	int nRest = YSF_TONE_COUNT - 1;

	for (int k = best - 1; k <= best + 1; k += 2)
	{
		if ((k >= 0) && (k < YSF_TONE_COUNT))
		{
			rest -= p[k];
			nRest--;
		}
	}
	rest = (rest > 0.0f) ? (rest / (float)nRest) : 0.0f;

	bool strong = (p[best] > (RATIO * rest)) && (p[best] > 0.0f);

	if (strong && (best == t->cand) && (best != t->tone))
	{
		ysfToneSet(t, (int8_t)best);   /* двічі поспіль -- беремо (інший тон -- перемикаємось) */
	}
	t->cand = (int8_t)(strong ? best : -1);
	memset(t->s1, 0, sizeof(t->s1));
	memset(t->s2, 0, sizeof(t->s2));
	t->blk = 0;
}

TONE_FAR float ysfToneStep(ysfTone_t *t, float v)
{
	/* пошук: 1 кГц, Goertzel */
	t->acc += v;
	if (++t->dec >= DEC)
	{
		float u = t->acc * (1.0f / (float)DEC);

		t->acc = 0.0f;
		t->dec = 0;
		for (int k = 0; k < YSF_TONE_COUNT; k++)
		{
			float s0 = u + (COEF[k] * t->s1[k]) - t->s2[k];

			t->s2[k] = t->s1[k];
			t->s1[k] = s0;
		}
		if (++t->blk >= BLK)
		{
			block(t);
		}
	}

	if (t->tone < 0)
	{
		return v;
	}

	/* віднімач: y = v - (w1 sin + w2 cos), LMS */
	float y = v - ((t->w1 * t->s) + (t->w2 * t->c));

	t->w1 += MU * y * t->s;
	t->w2 += MU * y * t->c;
	/* поворот опорного вектора */
	float c = (t->c * t->dc) - (t->s * t->ds);
	float s = (t->s * t->dc) + (t->c * t->ds);
	float g = 1.5f - (0.5f * ((c * c) + (s * s)));   /* утримати довжину 1 */

	t->c = c * g;
	t->s = s * g;

	/* підстроювання частоти: ваги повертаються зі швидкістю відхилення (w1 = A cos th, w2 = A sin th) */
	t->lvl += (fabsf(v) - t->lvl) * (1.0f / 1024.0f);
	if (++t->fcnt >= FTRACK_N)
	{
		float m2 = (t->w1 * t->w1) + (t->w2 * t->w2);
		float lim = FTRACK_LVL * t->lvl;

		t->fcnt = 0;
		if ((m2 > (lim * lim)) && (((t->pw1 * t->pw1) + (t->pw2 * t->pw2)) > (lim * lim)))
		{
			float cross = (t->pw1 * t->w2) - (t->pw2 * t->w1);
			float dot = (t->pw1 * t->w1) + (t->pw2 * t->w2);
			float dth = cross / ((dot > 0.0f) ? dot : m2);   /* малий кут, рад за FTRACK_N відліків */
			float w = t->w0 + ((FTRACK_K * dth) / (float)FTRACK_N);
			float maxD = t->wNom * FTRACK_MAX;

			if (w > (t->wNom + maxD))
			{
				w = t->wNom + maxD;
			}
			if (w < (t->wNom - maxD))
			{
				w = t->wNom - maxD;
			}
			if (w != t->w0)
			{
				/* повернути крок на малий кут (w - w0): cos і sin малого кута -- 1 і сам кут, довжину -- до 1 */
				float e = w - t->w0;
				float dc = t->dc - (e * t->ds);
				float ds = t->ds + (e * t->dc);
				float g = 1.5f - (0.5f * ((dc * dc) + (ds * ds)));

				t->w0 = w;
				t->dc = dc * g;
				t->ds = ds * g;
			}
		}
		t->pw1 = t->w1;
		t->pw2 = t->w2;
	}
	return y;
}

TONE_FAR int8_t ysfToneGet(const ysfTone_t *t)
{
	return t->tone;
}

TONE_FAR void ysfToneSet(ysfTone_t *t, int8_t idx)
{
	if ((idx >= 0) && (idx < YSF_TONE_COUNT))
	{
		t->tone = idx;
		t->w0 = WNOM[(int)idx];
		t->wNom = t->w0;
		t->pw1 = 0.0f;
		t->pw2 = 0.0f;
		t->fcnt = 0;
		t->dc = ROT_C[(int)idx];
		t->ds = ROT_S[(int)idx];
		t->c = 1.0f;
		t->s = 0.0f;
		t->w1 = 0.0f;
		t->w2 = 0.0f;
	}
}

TONE_FAR uint16_t ysfToneHz10(const ysfTone_t *t)
{
	return (t->tone >= 0) ? TONES[(int)t->tone] : 0u;
}

#endif
