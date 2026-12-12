/*
 * poscells_ua.h -- R132-POSCELLS: рядки «Моя позиція» (8 комірок) українською: екран «Інфо рації -> Локація» (uiPosCells.c) і рядок «Позиція: ...» у меню APRS.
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

/* Меню APRS: рядок лише для читання у групах «Позиція» і «DMR-маяк». Підпис -- 8 символів, значення: назва комірки (до 8) або «Позиції нема!». */
#define POSC_APRS_LABEL       "Позиція"
#define POSC_APRS_NONE        "Позиції нема!"
#define POSC_APRS_NONE_SHORT  "нема!"

#endif /* USER_INTERFACE_LANGUAGES_POSCELLS_UA_H_ */
