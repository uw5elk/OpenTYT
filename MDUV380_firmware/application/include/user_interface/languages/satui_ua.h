/*
 * satui_ua.h -- рядки нового вигляду екранів супутників (R148-SATUI, menuSatelliteScreen.c).
 *
 * ВАЖЛИВО: файл у кодуванні cp1251, як ukrainian.h/txerr_ua.h -- саме так шрифт
 * HX8353E_charset_UA.h трактує коди 192-255. Не зберігати в UTF-8.
 * Прапорець ENABLE_SAT_UI стоїть лише в українських збірках; англійська гілка -- щоб інша мова збиралась.
 */
#ifndef USER_INTERFACE_LANGUAGES_SATUI_UA_H_
#define USER_INTERFACE_LANGUAGES_SATUI_UA_H_

#if defined(LANGUAGE_BUILD_UKRAINIAN)
#define SATUI_IN_S          "за %u с"
#define SATUI_IN_M          "за %u хв"
#define SATUI_IN_HM         "за %u год %u хв"
#define SATUI_ONGOING       "триває"
#define SATUI_TO_AOS        "до AOS"
#define SATUI_LOS_IN        "LOS за"
#define SATUI_MAX           "макс"
#define SATUI_FROM          "з"
#define SATUI_PASS_OF       "%u з %u"
#define SATUI_DURATION      "%u:%02u хв"
#define SATUI_NO_APRS_PATH  "Нема шляху APRS"   /* R148-FIX2: клавіша 2 + PTT, а в супутника нема шляху APRS */
#define SATUI_APRS_TX       "Передача APRS"     /* R148-FIX4: на панелі головного екрана, поки йде пакет */
#else
#define SATUI_IN_S          "in %u s"
#define SATUI_IN_M          "in %u min"
#define SATUI_IN_HM         "in %u h %u min"
#define SATUI_ONGOING       "now"
#define SATUI_TO_AOS        "to AOS"
#define SATUI_LOS_IN        "LOS in"
#define SATUI_MAX           "max"
#define SATUI_FROM          "from"
#define SATUI_PASS_OF       "%u of %u"
#define SATUI_DURATION      "%u:%02u min"
#define SATUI_NO_APRS_PATH  "No APRS path"
#define SATUI_APRS_TX       "APRS Tx"
#endif

#endif /* USER_INTERFACE_LANGUAGES_SATUI_UA_H_ */
