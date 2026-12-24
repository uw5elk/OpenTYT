/*
 * parrot.h -- DMR Parrot (2026-12-22): рація записує прийнятий DMR-виклик і після паузи передає його назад, щоб той, хто говорив,
 * почув себе. Вмикається з плитки головного меню «Ретрансляція» (Режим: Off / Parrot / SFR), разом із SFR не працює.
 *
 * Запис -- кільце «Переслухати» (callReplay.c, до ~21,7 с), передача -- звичайна DMR-передача (trxSetTX, як PTT), лише замість кодування
 * мікрофона в hrc6000Tick() подаються записані 9-байтові блоки AMBE (той самий формат, що й у SFR --copy, перевірено на рації 21.12).
 *
 * Правила (рішення власника 22.12): лише DMR-симплекс (RX = TX); свій ID; той самий TG, на який прийшов виклик (на приватний виклик --
 * приватний тому, хто говорив); затримка 0..5 с (типово 1); повтор скасовують PTT, будь-яка клавіша, новий виклик; захисту від двох
 * папуг НЕМАЄ (вмикати лише на одній рації, як «Тон-відгук»); режим зберігається між вмиканнями рації.
 *
 * Сховище: custom-data блок CODEPLUG_CUSTOM_DATA_TYPE_PARROT_CFG (= 23), 4 байти:
 *   [0] версія (= 1)
 *   [1] біт 0 -- увімкнено
 *   [2] затримка, с (PARROT_DELAY_MIN_S..PARROT_DELAY_MAX_S)
 *   [3] резерв (0)
 * Блоку нема / версія невідома -- вимкнено, затримка 1 с.
 *
 * Лише з -DENABLE_PARROT (+ ENABLE_CALL_REPLAY, українська збірка UV380, плитки головного меню). Без прапорця збірка без змін.
 * Увесь код -- за кодеком (секція .parrot_text у STM32F405VGTX_FLASH_RODATA_AFTER_CODEC.ld): до кодека 10 W збірці місця майже нема.
 */
#ifndef FUNCTIONS_PARROT_H_
#define FUNCTIONS_PARROT_H_

#include "user_interface/menu_grid.h"

#if defined(ENABLE_PARROT) && defined(ENABLE_CALL_REPLAY) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380) && defined(MENU_GRID_ENABLED)
#define PARROT_ENABLED 1
#endif

#if defined(PARROT_ENABLED)

#include <stdint.h>
#include <stdbool.h>

#define PARROT_CFG_VERSION     1U
#define PARROT_CFG_LEN         4
#define PARROT_DELAY_MIN_S     0U
#define PARROT_DELAY_MAX_S     5U
#define PARROT_DELAY_DEF_S     1U
#define PARROT_OVER_GAP_MS     500U    /* кінець виклику: стільки без нових кадрів (той самий поріг, що й у кільці «Переслухати») */

#define PARROT_FAR             __attribute__((section(".parrot_text")))

void     parrotLoad(void);                       /* старт (applicationMain.c): блок 23 -> увімкнено/затримка */
bool     parrotIsEnabled(void);
uint8_t  parrotDelayS(void);
bool     parrotSave(bool enabled, uint8_t delayS); /* меню: записати блок 23 і застосувати; false -- флеш не записано */
void     parrotTick(const void *ev);             /* головний цикл: запис виклику -> затримка -> передача -> кінець */
void     parrotAbort(void);                      /* PTT оператора: негайно зупинити затримку або повтор */
bool     parrotShowLabel(void);                  /* «PRT» у шапці: увімкнено й на цьому каналі повтор дозволено */
bool     parrotIsTransmitting(void);             /* іде передача повтору (інверсія «PRT») */

/* Задача HR-C6000 (hrc6000Tick): поки іде повтор -- замість codecEncodeBlock() взяти наступний 9-байтовий блок AMBE з кільця. */
bool     parrotTxFeedActive(void);
#if defined(YSF_ENABLED)
bool     parrotYsfGateOk(void);                  /* YSF: увімкнено й на цьому каналі YSF повтор дозволено (рахує головний цикл) */
bool     parrotYsfTxAllowedNow(void);            /* YSF: можна ключуватись зараз (екран каналу/VFO, не грає «Переслухати», не APRS) */
#endif
void     parrotTxNextBlock(uint8_t *out9);

#endif // PARROT_ENABLED

#endif
