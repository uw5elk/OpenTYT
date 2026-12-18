/*
 * quickgrid_ua.h -- R149-QUICKGRID: рядки швидкого меню плитками (uiQuickGrid.c).
 *
 * УВАГА: файл у кодуванні cp1251, як tonereply_ua.h -- шрифт HX8353E_charset_UA.h має кирилицю в кодах 192-255. Не конвертувати в UTF-8.
 * Лише під ENABLE_QUICK_GRID + українська збірка (QUICK_GRID_ENABLED, quick_grid.h). Рядки -- прості макроси, а не поля stringsTable_t
 * (мовний файл CPS не змінюється). Підпис плитки -- до 7 символів (шрифт 6x8, плитка 52 px, цифра ліворуч); значення -- до 6 символів
 * великим шрифтом 8x16 (довше -- малим 6x8).
 */
#ifndef USER_INTERFACE_LANGUAGES_QUICKGRID_UA_H_
#define USER_INTERFACE_LANGUAGES_QUICKGRID_UA_H_

#define QG_TITLE          "Швидке меню"
#define QG_POWER          "Потужн"
#define QG_SQL            "Шумодав"
#define QG_TG             "ТГ"
#define QG_TONE           "Субтон"
#define QG_SLOT           "Слот"
#define QG_COPY           "Копія"
#define QG_COPY_VAL       "у VFO"
#define QG_NEWCH          "Новий"
#define QG_NEWCH_VAL      "канал"
#define QG_MON            "Монітор"
#define QG_VOX            "VOX"
#define QG_DUAL           "Подв.RX"
#define QG_WIDTH          "Смуга"
#define QG_TALKAROUND     "Без реп"
#define QG_BRIGHT         "Підсв."
#define QG_ON             "Увімк"
#define QG_OFF            "Вимк"
#define QG_NA             "Н/Д"
#define QG_NONE           "Немає"
#define QG_START          "Пуск"
#define QG_KHZ            "к"
#define QG_REST           "0  Інші пункти"

#endif /* USER_INTERFACE_LANGUAGES_QUICKGRID_UA_H_ */
