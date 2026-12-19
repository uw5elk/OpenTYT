/*
 * quick_grid.h -- R149-QUICKGRID: швидке меню плитками 3x3 (ENABLE_QUICK_GRID=1). утримання зеленої на екрані каналу або VFO відкриває
 * дев'ять плиток з поточними значеннями -- лише те, що не має своєї клавіші й не видно на головному екрані:
 *   1 DMR фільтр / Фільтр FM     2 TS фільтр (DMR) / CTCSS/DCS передачі (FM)     3 Скан CC (DMR) / Скан тонів (FM, VFO і канал)
 *   4 Канал -> VFO / Новий канал 5 Маяк APRS (канал) / Tx <-> Rx (VFO)           6 Talkaround (канал) / Rx -> Tx (VFO)
 *   7 VOX                        8 Яскравість                                    9 Тема День/Ніч
 * Цифра 1..9 вибирає плитку, валкодер (та ▲▼) змінює значення, зелена (або та сама цифра ще раз) виконує дію плитки, червона закриває.
 * SK2 + цифра на будь-якій плитці призначає їй швидку клавішу (зелена -- дія або меню на цій плитці, ◄ / ► -- крок значення); клавіша
 * зберігає меню екрана й «пункт» 22 + плитка, поза пунктами списку, і обробляється uiQuickGridQuickKey(). Цифра 0 відкриває решту
 * старого швидкого меню (список): канал -- «VFO --> Канал», «Видалити канал», «Вийняти з зони»; VFO -- «Tx --> Rx», «TX за RX».
 * Номери пунктів списку не зсуваються, старі швидкі клавіші SK2 + цифра працюють, як раніше.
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
bool uiQuickGridQuickKey(int menuId, int entry, int function); /* швидка клавіша плитки (SK2 + цифра на головному екрані); false -- не плитки */

/* uiChannelMode.c (екран каналу) */
void uiChannelModeQgCopyToVfo(void);             /* стокова дія «Канал -> VFO» (та сама, що в старому списку) і перехід на VFO */
bool uiChannelModeQgDualOnVfo(void);             /* у режимі подвійного прийому зараз обрано картку VFO (дії лише для каналу -- помилка) */
bool uiChannelModeQgListItemHidden(int item);    /* пункт старого швидкого меню прихований у списку під 0 */

/* uiVFOMode.c (екран VFO; скан тонів -- і для каналу FM) */
void uiVFOModeQgNewChannel(void);                /* стокова дія «VFO -> новий канал» (вікно підтвердження) */
bool uiVFOModeQgTakeNewChannelHandled(void);     /* після вікна «новий канал»: true -- закрити плитки й повернутися на головний екран */
int uiVFOModeQgNewChannelNumber(void);           /* номер, який отримає «Новий канал» (перший вільний); 0 -- вільних нема */
void uiVFOModeQgSwapTxRx(void);                  /* стокова дія «Tx <-> Rx» */
void uiVFOModeQgRxToTx(void);                    /* стокова дія «Rx -> Tx» (передача = прийом) */
bool uiVFOModeQgListItemHidden(int item);        /* пункт старого швидкого меню VFO прихований у списку під 0 */
#include "functions/codeplug.h"
CodeplugCSSTypes_t uiVFOModeQgToneScanCSS(void); /* тип скану тонів (CSS_TYPE_NONE -- усі) */
bool uiVFOModeQgToneScanCSSStep(int dir);        /* крок типу, як ручка в стоковому пункті; false -- межа */
void uiVFOModeQgToneScanStart(void);             /* стоковий старт скану тонів на поточному каналі/VFO (FM; викликати вже на головному екрані) */
void uiVFOModeQgToneScanStep(void);              /* крок скану на екрані каналу (стоковий toneScan з перемальовуванням екрана каналу) */
void uiVFOModeQgToneScanStop(void);              /* зупинка на екрані каналу: повернути тон, що був до скану, якщо нічого не знайдено */
void uiVFOModeQgToneScanText(char *buf, int cap);/* рядок «CTCSS 88.5Hz» / «DCS ...» під час скану */

/* uiUtilities.c */
void uiUtilityQgMuteNotify(void);                /* сповіщення «Без звуку: Так/Ні», як довге 0 (після зміни у списку під цифрою 0) */

#endif /* QUICK_GRID_ENABLED */

#endif /* USER_INTERFACE_QUICK_GRID_H_ */
