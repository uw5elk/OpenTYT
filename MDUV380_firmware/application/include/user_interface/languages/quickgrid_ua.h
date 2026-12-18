/*
 * quickgrid_ua.h -- R149-QUICKGRID: рядки швидкого меню плитками (uiQuickGrid.c).
 *
 * УВАГА: файл у кодуванні cp1251, як tonereply_ua.h -- шрифт HX8353E_charset_UA.h має кирилицю в кодах 192-255. Не конвертувати в UTF-8.
 * Лише під ENABLE_QUICK_GRID + українська збірка (QUICK_GRID_ENABLED, quick_grid.h). Рядки -- прості макроси, а не поля stringsTable_t
 * (мовний файл CPS не змінюється). Назва -- до 13 символів (рядок унизу, шрифт 8x8, лише для вибраної плитки);
 * значення на плитці -- до 5 символів шрифтом 8x8 (довше -- шрифтом 6x8, до 7 символів).
 * Технічні терміни (TG, TS, Squelch, CTCSS/DCS, VOX, VFO, Talkaround, On/Off) -- англійською, як у решті інтерфейсу OpenTYT.
 */
#ifndef USER_INTERFACE_LANGUAGES_QUICKGRID_UA_H_
#define USER_INTERFACE_LANGUAGES_QUICKGRID_UA_H_

#define QG_TITLE          "Швидке меню"
#define QG_POWER          "Потужність"
#define QG_SQL            "Squelch"
#define QG_TG             "TG"
#define QG_TONE           "CTCSS/DCS"
#define QG_SLOT           "TS"
#define QG_COPY           "Канал у VFO"
#define QG_COPY_VAL       "Копія"
#define QG_NEWCH          "Новий канал"
#define QG_NEWCH_VAL      "Новий"
#define QG_MON            "Монітор"
#define QG_VOX            "VOX"
#define QG_DUAL           "Подв. прийом"
#define QG_WIDTH          "Смуга"
#define QG_TALKAROUND     "Talkaround"
#define QG_BRIGHT         "Яскравість"
#define QG_ON             "On"
#define QG_OFF            "Off"
#define QG_NA             "Н/Д"
#define QG_NONE           "Немає"
#define QG_START          "Пуск"
#define QG_KHZ            "k"
#define QG_REST           "0 Інші"

#endif /* USER_INTERFACE_LANGUAGES_QUICKGRID_UA_H_ */
