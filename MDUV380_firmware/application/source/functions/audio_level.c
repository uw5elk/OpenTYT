/*
 * audio_level.c -- рівень звуку прийому (пробна збірка ENABLE_YSF_LEVEL=1). Див. audio_level.h.
 */
#include "functions/audio_level.h"

#if defined(YSF_LEVEL)
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "functions/ticks.h"

#define AL_FAR __attribute__((section(".sfr_test_text")))   /* код за кодеком */
#define AL_WIN      256u     /* 32 мс */
#define AL_SPEECH   40u      /* середнє |x| вікна мови, ~ -58 дБ (lvl3: зі 150 у DMR не набиралось вікон -- цифровий рівень DMR нижчий) */

static struct
{
	uint64_t sq;
	uint32_t absSum;
	uint16_t n;
	float    dbSum;
	uint16_t win;
	uint16_t peak;
	char     kind[4];
	uint8_t  have;
	uint32_t dmrMs;          /* останній відлік DMR */
} al;

static volatile uint32_t s_dmrN;     /* діагностика: усього відліків DMR від увімкнення */
static volatile uint16_t s_dmrPk;    /* пік поточного прийому DMR */

AL_FAR void audioLevelStart(const char *kind)
{
	uint32_t keep = al.dmrMs;

	memset(&al, 0, sizeof(al));
	al.dmrMs = keep;
	strncpy(al.kind, kind, sizeof(al.kind) - 1u);
	al.have = 1;
}

AL_FAR void audioLevelSample(int16_t v)
{
	uint16_t a = (uint16_t)((v < 0) ? -(int32_t)v : v);

	if (al.have == 0u)
	{
		return;
	}
	al.sq += (uint64_t)((int32_t)v * (int32_t)v);
	al.absSum += a;
	if (a > al.peak)
	{
		al.peak = a;
	}
	if (++al.n >= AL_WIN)
	{
		if ((al.absSum / AL_WIN) > AL_SPEECH)
		{
			al.dbSum += 10.0f * log10f((float)al.sq / ((float)AL_WIN * 32768.0f * 32768.0f));
			al.win++;
		}
		al.sq = 0;
		al.absSum = 0;
		al.n = 0;
	}
}

AL_FAR void audioLevelDmrSample(int16_t v)
{
	uint32_t now = ticksGetMillis();

	uint16_t a = (uint16_t)((v < 0) ? -(int32_t)v : v);

	if ((now - al.dmrMs) > 600u)
	{
		audioLevelStart("DMR");
		s_dmrPk = 0;
	}
	al.dmrMs = now;
	s_dmrN++;
	if (a > s_dmrPk)
	{
		s_dmrPk = a;
	}
	audioLevelSample(v);
}

AL_FAR void audioLevelDmrDiag(char *buf, int len)
{
	snprintf(buf, (size_t)len, "DMR n%lu pk%u w%u", (unsigned long)(s_dmrN / 1000u), (unsigned)s_dmrPk, (unsigned)al.win);
}

AL_FAR bool audioLevelText(char *buf, int len)
{
	if ((al.have == 0u) || (al.win < 8u))
	{
		return false;
	}
	snprintf(buf, (size_t)len, "%s %d/%d dB", al.kind, (int)((al.dbSum / (float)al.win) - 0.5f),
			(int)((20.0f * log10f(((float)al.peak + 1.0f) / 32768.0f)) - 0.5f));
	return true;
}
#endif
