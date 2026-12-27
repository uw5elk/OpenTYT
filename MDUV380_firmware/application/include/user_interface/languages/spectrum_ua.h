/*
 * spectrum_ua.h -- R125-SPECTRUM: рядки екрана налаштувань спектра (uiVFOMode.c, ENABLE_FAST_SCAN) українською.
 *
 * ВАЖЛИВО: кодування cp1251 (як ukrainian.h/rctl_ua.h) -- шрифт HX8353E_charset_UA.h трактує коди 192-255 саме так.
 *
 * Той самий підхід, що rctl_ua.h: рядки не в stringsTable_t (не роздувають мовний файл, який читає ще й CPS); у збірці
 * без LANGUAGE_BUILD_UKRAINIAN uiVFOMode.c визначає англійські замінники.
 *
 * Бюджет пункту -- 16 символів разом із ":" і значенням (SCREEN_LINE_BUFFER_SIZE - 1):
 *   "Слух. макс.:Off" 15, "Слух. макс.:60с" 15, "Слух. мін.:0.8с" 15, "Огляд:Від-До" 12, "Від:146.000" 11, "До:146.000" 10.
 * Підказка -- FONT_SIZE_1, не довша за 26 символів ("Зел.:зберегти Черв.:назад" -- 25). Заголовок -- «VFO A»/«VFO B» (R125-FIX1), рядка в цьому файлі нема.
 */
#ifndef USER_INTERFACE_LANGUAGES_SPECTRUM_UA_H_
#define USER_INTERFACE_LANGUAGES_SPECTRUM_UA_H_

#define SPS_HINT           "Зел.:зберегти Черв.:назад"
#define SPS_MODE           "Огляд"
#define SPS_MODE_CENTRE    "Центр"
#define SPS_MODE_RANGE     "Від-До"
#define SPS_FROM           "Від"
#define SPS_TO             "До"
#define SPS_TAIL           "Слух. мін."
#define SPS_MAX            "Слух. макс."
#define SPS_SECONDS        "с"
#define SPS_FILTER         "Моди"      /* які моди слухати (2026-12-27) */
#define SPS_ALL            "Усі"
#define SPS_DET_OFF        "Вимк"      /* без автовизначення мод */
#define SPS_SAVED          "Збережено канал"
#define SPS_KHZ            "кГц"   /* ширина огляду в режимі «Центр» */
#define SPS_MHZ            "МГц"
#define SPS_K_SHORT        "к"     /* те саме коротко -- у шапці спектра */
#define SPS_M_SHORT        "М"

#endif /* USER_INTERFACE_LANGUAGES_SPECTRUM_UA_H_ */
