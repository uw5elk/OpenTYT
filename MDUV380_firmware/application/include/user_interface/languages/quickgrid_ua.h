/*
 * quickgrid_ua.h -- R149-QUICKGRID: рядки швидкого меню плитками (uiQuickGrid.c).
 *
 * УВАГА: файл у кодуванні cp1251, як tonereply_ua.h -- шрифт HX8353E_charset_UA.h має кирилицю в кодах 192-255. Не конвертувати в UTF-8.
 * Лише під ENABLE_QUICK_GRID + українська збірка (QUICK_GRID_ENABLED, quick_grid.h). Рядки -- прості макроси, а не поля stringsTable_t
 * (мовний файл CPS не змінюється). Назва -- до 13 символів (рядок унизу, шрифт 8x8, лише для вибраної плитки);
 * значення на плитці -- до 5 символів шрифтом 8x8 (довше -- шрифтом 6x8, до 7 символів).
 * Технічні терміни (TS, CTCSS/DCS, VOX, VFO, DW, APRS, Talkaround, On/Off) -- англійською, як у решті інтерфейсу OpenTYT.
 */
#ifndef USER_INTERFACE_LANGUAGES_QUICKGRID_UA_H_
#define USER_INTERFACE_LANGUAGES_QUICKGRID_UA_H_

#define QG_TITLE          "Швидке меню"
#define QG_TONE           "CTCSS/DCS"
#define QG_COPY           "Канал -> VFO"
#define QG_NEWCH          "Новий канал"
#define QG_VOX            "VOX"
#define QG_TALKAROUND     "Talkaround"
#define QG_BRIGHT         "Яскравість"
#define QG_FILTER_FM      "Фільтр FM"
#define QG_FILTER_DMR     "DMR фільтр"
#define QG_FILTER_TONE    "Тон"
#define QG_TSF            "TS фільтр"
#define QG_CCSCAN         "Скан CC"
#define QG_TONESCAN       "Скан тонів"
#define QG_BEACON         "Маяк APRS"
#define QG_BEACON_VAL     "APRS"
#define QG_SWAP           "Tx <-> Rx"
#define QG_RX2TX          "Rx -> Tx"
#define QG_THEME          "Тема"
#define QG_DAY            "День"
#define QG_NIGHT          "Ніч"
#define QG_ON             "On"
#define QG_OFF            "Off"
#define QG_NA             "Н/Д"
#define QG_NONE           "Немає"
#define QG_REST           "0 Інші"
/* Значення на плитках-діях (R149) і причини сірої плитки */
#define QG_VFO_A          "VFO A"
#define QG_VFO_B          "VFO B"
#define QG_CH_SHORT       "Кан"
#define QG_SIMPLEX        "Симпл"
#define QG_DW             "DW"
#define QG_VOX_THR0       "Поріг 0"
#define QG_VOX_APRS       "APRS"      /* VOX недоступний: FM-канал або VFO з налаштуванням APRS */
#define QG_NO_TX          "Без TX"    /* плитка сіра: рація не передаватиме (повна причина -- у нижньому рядку) */
/* Повна причина сірої плитки -- у нижньому рядку замість назви, дрібним шрифтом, до 25 знаків. */
#define QG_WHY_TXINH      "Заборона TX: Опції рації"
#define QG_WHY_RXONLY     "Канал тільки на прийом"
#define QG_WHY_BAND       "TX поза діапазоном"
#define QG_WHY_NOFREE     "Немає вільних каналів"
#define QG_WHY_DW         "Увімкнено DW"
#define QG_WHY_SIMPLEX    "TX = RX, зсуву немає"
#define QG_WHY_THR0       "Поріг VOX 0: меню Звук"
#define QG_WHY_APRS       "FM з налаштуванням APRS"
#define QG_WHY_NOBUILD    "Немає в цій збірці"
/* Плитка «Режим» (2026-12-25, збірки з YSF: на місці «Скан CC/тонів»; скан тонів -- зеленою на «CTCSS/DCS», фільтр CC -- разом із TS) */
#define QG_MODE           "Режим"
#define QG_TSCC           "Фільтр TS/CC"
#define QG_YSF_SHORT      "YSF"
#define QG_WHY_YSF        "Не для YSF"
#define QG_DGID_TX        "DG-ID TX"   /* YSF 2026-12-26: плитка 2 */
#define QG_DGID_RX        "DG-ID RX"   /* YSF: плитка 3 */
#define QG_SEC            "с"
#define QG_MIN            "хв"
#define QG_HOUR           "год"
#define QG_DAYS           "д"

#endif /* USER_INTERFACE_LANGUAGES_QUICKGRID_UA_H_ */
