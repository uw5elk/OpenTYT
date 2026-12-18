/*
 * quick_grid.h -- R149-QUICKGRID: швидке меню плитками 3x3 (ENABLE_QUICK_GRID=1). SK1 + зелена на екрані каналу або VFO відкриває
 * дев'ять плиток з поточними значеннями (потужність, шумодав/ТГ, субтон/слот, копія у VFO / новий канал, монітор, VOX, подвійний прийом,
 * смуга/«Без репітера», підсвітка). Цифра 1..9 вибирає плитку, валкодер (та ▲▼) змінює значення, зелена (або та сама цифра ще раз)
 * виконує дію плитки «Копія», «Новий канал», «Монітор», «Подв. прийом», червона закриває. Цифра 0 відкриває решту старого швидкого меню (список) -- пункти, що стоять на плитках,
 * у ньому сховано (номери пунктів не зсуваються, швидкі клавіші SK2 + цифра працюють як раніше).
 *
 * Лише українська збірка UV380 (екран 160x128). Без прапорця -- нічого з цього не компілюється, типова збірка не змінюється.
 * Рядки -- languages/quickgrid_ua.h (cp1251). Малювання й логіка -- uiQuickGrid.c.
 */
#ifndef USER_INTERFACE_QUICK_GRID_H_
#define USER_INTERFACE_QUICK_GRID_H_

#if defined(ENABLE_QUICK_GRID) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380)
#define QUICK_GRID_ENABLED 1
#endif

#if defined(QUICK_GRID_ENABLED)

#include <stdbool.h>
#include <stdint.h>

/* uiQuickGrid.c */
void uiQuickGridOpen(bool fromVfo);              /* відкрити плитки з екрана каналу (false) або VFO (true) */

/* uiChannelMode.c (екран каналу) */
void uiChannelModeQgCopyToVfo(void);             /* стокова дія «Канал -> VFO» (та сама, що в старому списку) і перехід на VFO */
void uiChannelModeQgTgStep(int dir);             /* крок ТГ у списку прийому, як ▲/▼ на екрані каналу */
void uiChannelModeQgDualSet(bool on);           /* «Подвійний прийом» увімк/вимк тією ж dualSetMode(), що довге ▼ і старий список (вже на екрані каналу) */
bool uiChannelModeQgDualOnVfo(void);             /* у режимі подвійного прийому зараз обрано картку VFO (дії лише для каналу -- помилка) */
bool uiChannelModeQgListItemHidden(int item);    /* пункт старого швидкого меню стоїть на плитці -- у списку не показується */

/* uiVFOMode.c (екран VFO) */
void uiVFOModeQgTgStep(int dir);                 /* крок ТГ у списку прийому VFO, як ▲/▼ на екрані VFO */
void uiVFOModeQgNewChannel(void);                /* стокова дія «VFO -> новий канал» (вікно підтвердження) */
bool uiVFOModeQgTakeNewChannelHandled(void);     /* після вікна «новий канал»: true -- закрити плитки й повернутися на головний екран */
void uiVFOModeQgDualStart(void);                 /* «Подвійний прийом» з VFO, як довге ▼ (викликати вже на екрані VFO) */
bool uiVFOModeQgListItemHidden(int item);        /* пункт старого швидкого меню VFO стоїть на плитці */

/* uiUtilities.c */
bool uiUtilityQgMonitorStart(void);              /* стоковий монітор, але без утримання SK2: триває до будь-якої клавіші/кнопки */
void uiUtilityQgMuteNotify(void);                /* сповіщення «Без звуку: Так/Ні», як довге 0 (після зміни у списку під цифрою 0) */

#endif /* QUICK_GRID_ENABLED */

#endif /* USER_INTERFACE_QUICK_GRID_H_ */
