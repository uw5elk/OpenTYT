/* test_audio_level.c -- вимірювач рівня прийому (пробна збірка ENABLE_YSF_LEVEL): тихий DMR теж дає цифри, пауза > 0,6 с починає новий прийом. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "functions/audio_level.h"

static uint32_t s_ms;
uint32_t ticksGetMillis(void) { return s_ms; }

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

/* мова: 1 с тону 300 Гц з амплітудою amp, 8 кГц, з паузами по 100 мс кожні 200 мс */
static void dmrSpeech(int amp, int ms)
{
	for (int i = 0; i < ms * 8; i++)
	{
		int on = ((i / 800) % 2) == 0;
		int16_t v = (int16_t)(on ? amp * sin(2.0 * M_PI * 300.0 * i / 8000.0) : 0);

		if ((i % 8) == 0)
		{
			s_ms++;
		}
		audioLevelDmrSample(v);
	}
}

int main(void)
{
	char t[40];

	/* тихий DMR: пік ~ -38 дБ (amp 400, середнє |x| ~ 255 у мові, ~ 128 у вікнах з паузою) -- зі старим порогом 150 могло не набратись */
	s_ms = 1000;
	dmrSpeech(400, 2000);
	CHECK(audioLevelText(t, sizeof(t)));
	CHECK(strncmp(t, "DMR ", 4) == 0);
	printf("quiet DMR: %s\n", t);

	/* дуже тихий: amp 100 (~ -50 дБ) -- теж має бути */
	s_ms += 2000;
	dmrSpeech(100, 2000);
	CHECK(audioLevelText(t, sizeof(t)));
	printf("very quiet DMR: %s\n", t);

	/* діагностика: відліки й пік */
	audioLevelDmrDiag(t, sizeof(t));
	printf("diag: %s\n", t);
	CHECK(strstr(t, "n32") != NULL);
	CHECK(strstr(t, "pk100") != NULL || strstr(t, "pk99") != NULL);

	/* новий прийом після паузи: старий рівень скинуто, поки мови замало -- нема тексту */
	s_ms += 2000;
	dmrSpeech(0, 100);
	CHECK(audioLevelText(t, sizeof(t)) == false);

	/* YSF: DN з повним рівнем */
	audioLevelStart("DN");
	for (int i = 0; i < 8000; i++)
	{
		audioLevelSample((int16_t)(8000 * sin(2.0 * M_PI * 400.0 * i / 8000.0)));
	}
	CHECK(audioLevelText(t, sizeof(t)));
	printf("DN: %s\n", t);
	CHECK(strcmp(t, "DN -15/-12 dB") == 0);

	printf(fails ? "FAILED\n" : "OK\n");
	return fails ? 1 : 0;
}
