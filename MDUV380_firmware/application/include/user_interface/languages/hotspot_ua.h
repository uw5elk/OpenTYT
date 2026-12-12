/*
 * hotspot_ua.h -- рядки екрана Hotspot (uiHotspot.c, R135-HOTSPOT) українською.
 *
 * ВАЖЛИВО: файл у кодуванні cp1251, як ukrainian.h/txerr_ua.h -- саме так шрифт
 * HX8353E_charset_UA.h трактує коди 192-255. Не зберігати в UTF-8.
 *
 * Ширина: FONT_SIZE_3 -- 8 px на символ, екран 160 px => максимум 20 символів.
 * Жирний FONT_SIZE_1_BOLD кирилиці не має -- для цих рядків його не вживати.
 */
#ifndef USER_INTERFACE_LANGUAGES_HOTSPOT_UA_H_
#define USER_INTERFACE_LANGUAGES_HOTSPOT_UA_H_

/* Назви у смузі стану */
#define HSUI_TITLE_IDLE          "HOTSPOT"
#define HSUI_TITLE_NET           "В ЕФІР"
#define HSUI_TITLE_RF            "З РАЦІЇ"

#define HSUI_WAIT_CALL           "Очікую виклик"
#define HSUI_WAIT_LINK           "Очікую з'єднання"
#define HSUI_LAST_CALL           "Останній"
#define HSUI_MHZ                 "МГц"

#endif /* USER_INTERFACE_LANGUAGES_HOTSPOT_UA_H_ */
