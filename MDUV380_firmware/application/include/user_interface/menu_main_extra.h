/*
 * menu_main_extra.h -- SFR-UI (2026-12-21): «Hotspot», «Ключі AES» і «SFR ретранслятор» -- окремі плитки головного меню.
 *
 *  - «Hotspot»: екран з одним рядком «Режим:Off/MMDVM/BlueDV» (menuMainExtra.c); рядок «Hotspot» із «Загальних опцій» прибрано.
 *  - «Ключі AES»: той самий екран menuAESKeys(); пункт із «Налаштувань» прибрано.
 *  - «SFR ретранслятор» (лише збірка з SFR_TEST): «Режим:Off/On». Повтор DMO-виклику у вільному слоті (functions/sfr_test.c).
 *    Стан не зберігається: після вмикання рації SFR завжди Off (вільних бітів у налаштуваннях нема, і так безпечніше).
 *
 * Лише українська збірка UV380 з плитками (MENU_GRID_ENABLED). Без них головне меню й опції -- як були.
 */
#ifndef USER_INTERFACE_MENU_MAIN_EXTRA_H_
#define USER_INTERFACE_MENU_MAIN_EXTRA_H_

#include "user_interface/menu_grid.h"

#if defined(MENU_GRID_ENABLED) && defined(LANGUAGE_BUILD_UKRAINIAN)
#define MAIN_MENU_EXTRA_ENABLED 1
#if defined(SFR_TEST)
#define SFR_UI_ENABLED 1
#endif
#endif

#if defined(MAIN_MENU_EXTRA_ENABLED)
#include "user_interface/languages/mainextra_ua.h"   /* рядки (cp1251) */
#endif

#endif
