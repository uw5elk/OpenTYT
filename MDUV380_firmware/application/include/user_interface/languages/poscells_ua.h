/*
 * poscells_ua.h -- R132-POSCELLS / R137-POSMENU: рядки «Моя позиція» (8 комірок) українською: екран «APRS -> Налаштування -> Позиція» (uiPosCells.c).
 *
 * ВАЖЛИВО: файл у кодуванні cp1251, як aeskeys_ua.h/ukrainian.h -- саме так шрифт HX8353E_charset_UA.h трактує коди 192-255. Не зберігати в UTF-8.
 */
#ifndef USER_INTERFACE_LANGUAGES_POSCELLS_UA_H_
#define USER_INTERFACE_LANGUAGES_POSCELLS_UA_H_

#define POSC_LIST_FMT         "%d %s:"                 /* рядок списку: «N назва:» + галочка (активна) або «---» (порожня) */
#define POSC_REN_TITLE_FMT    "Назва комірки %d"
#define POSC_MSG_ACTIVE       "Активна\nкомірка %d"
#define POSC_MSG_EMPTY        "Комірка порожня"
#define POSC_MSG_SAVED        "Збережено"
#define POSC_MSG_CLEARED      "Комірку стерто"
#define POSC_MSG_ERR          "Помилка запису"
#define POSC_MSG_BAD_COORDS   "Координати\nпоза межами"

#define POSC_TITLE            "Позиція"                 /* заголовок, коли виділено «Неточність»; «Позиція?» на TX без позиції */
#define POSC_COORD_TITLE_FMT  "Комірка %d"              /* заголовок набору координат */
/* Підказки під списком і набором (шрифт 6 px, не ширше 26 символів). */
#define POSC_HINT_CELL        "Зел.:актив. *:ред #:назва"
#define POSC_HINT_EXTRA       "Зел.:змінити Черв.:вихід"
#define POSC_HINT_COORD       "Вгору/вниз:N/S SK2:E/W"
#define POSC_HINT_EDIT        "Ручка:знак  Зел.:запис"      /* другий рядок редактора координат */

/* «APRS -> Налаштування -> Маяк»: рядок після «DPRS», лише коли позиції нема. */
#define POSC_APRS_NONE        "Позиції нема!"
#define POSC_APRS_TX_NONE     "Позиція"                 /* «Позиція?» -- APRS Tx без позиції */

#endif /* USER_INTERFACE_LANGUAGES_POSCELLS_UA_H_ */
