/*
 * audio_level.h -- рівень звуку прийому, що йде в динамік (пробна збірка ENABLE_YSF_LEVEL=1, 2026-12-26): щоб вирівняти гучність
 * YSF DN / VW / FM (AMS) з DMR. Середній рівень мови (вікна по 32 мс, що голосніші за ~ -47 дБ) і пік за прийом, дБ від повної шкали.
 */
#ifndef _OPENTYT_AUDIO_LEVEL_H_
#define _OPENTYT_AUDIO_LEVEL_H_

#include <stdbool.h>
#include <stdint.h>

#if defined(YSF_LEVEL)
void audioLevelStart(const char *kind);        /* новий прийом: «DN», «VW», «FM» */
void audioLevelSample(int16_t v);              /* відлік 8 кГц, як іде в динамік */
void audioLevelDmrSample(int16_t v);           /* DMR: прийом починається сам після паузи 0,6 с */
bool audioLevelText(char *buf, int len);       /* «DN -21/-4 dB»; false -- ще замало мови */
void audioLevelDmrDiag(char *buf, int len);    /* «DMR n12 pk3400 w3»: тисяч відліків DMR від увімкнення, пік, вікон мови */
#endif

#endif
