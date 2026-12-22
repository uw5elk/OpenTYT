/*
 * «Ефір» -- другий вигляд головного екрана каналу й VFO (форк, 2026-12-22, EFIR_ENABLED).
 *
 * Вмикається в меню «Дисплей» пунктом «Головний екран» (біт BIT_EFIR_SCREEN, типово -- «Класичний»).
 * Шапка лишається стокова (режим, TS/CC, тони, потужність, APRS, GPS, заряд, годинник -- усі позначки як були).
 * Тіло: назва каналу / TG, великий контакт або частота, рядок частоти/тонів, рядок стану, графік за 60 с,
 * S-метр смугою, рядок зони. Стоковий код каналу/VFO будує всі рядки як завжди, а uiUtilityDisplayInformation()
 * лише віддає їх сюди (efirCapture) замість малювання; у кінці efirFinish() малює тіло наново.
 * На передачі, в параметрах SK1, у вводі частоти, скануванні меж, спектрі й Dual Watch -- стоковий екран.
 */
#ifndef _OPENGD77_UIEFIR_H_
#define _OPENGD77_UIEFIR_H_

#include <stdint.h>
#include <stdbool.h>
#include "user_interface/uiUtilities.h"

#if defined(EFIR_ENABLED)

typedef enum
{
	EFIR_SCREEN_CHANNEL = 0,
	EFIR_SCREEN_VFO
} efirScreen_t;

bool efirEnabled(void);                                   // біт «Головний екран: Ефір»
void efirBegin(efirScreen_t screen, bool allowed, bool vfoTxSelected); // на початку UpdateScreen, ДО шапки
bool efirResume(void);                                    // повторне малювання виклику поза UpdateScreen (той самий екран)
bool efirIsActive(void);                                  // тіло «Ефіру» зараз на екрані (і це поточне меню)
bool efirCapture(const char *str, displayInformation_t line); // з uiUtilityDisplayInformation(): true -- рядок забрано, не малювати
bool efirCaptureText(const char *text);                   // з displayContactTextInfos(): текст абонента
void efirEndFrame(void);                                  // кінець UpdateScreen (у т.ч. без efirFinish)
void efirFinish(bool qso);                                // перед displayRender(): очистити тіло й намалювати «Ефір»
void efirDrawLower(void);                                 // кожні 200 мс: графік і S-метр (з uiUtilityDrawRSSIBarGraph)

#endif // EFIR_ENABLED
#endif // _OPENGD77_UIEFIR_H_
