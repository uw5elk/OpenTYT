/*
 * menu_main_extra.h -- SFR-UI (2026-12-21): «Hotspot», «Ключі AES» і «SFR ретранслятор» -- окремі плитки головного меню.
 *
 *  - «Hotspot»: екран з одним рядком «Режим:Off/MMDVM/BlueDV» (menuMainExtra.c); рядок «Hotspot» із «Загальних опцій» прибрано.
 *  - «Ключі AES»: той самий екран menuAESKeys(); пункт із «Налаштувань» прибрано.
 *  - «Ретрансляція» (2026-12-22, була «SFR ретранслятор»): «Режим:Off/Parrot/SFR» (+ «Затримка» у Parrot). Parrot -- functions/parrot.c
 *    (з ENABLE_PARROT), SFR -- повтор DMO-виклику у вільному слоті (functions/sfr_test.c, лише збірка з SFR_ENABLED). Разом не працюють.
 *    Режим зберігається між вмиканнями рації (SFR -- BIT_SFR_ENABLED, settings.h; Parrot -- custom-data блок 23).
 *    SFR_UI_ENABLED -- є плитка «Ретрансляція» (є хоч один із двох режимів); назва лишилась від першої версії.
 *
 * Лише українська збірка UV380 з плитками (MENU_GRID_ENABLED). Без них головне меню й опції -- як були.
 */
#ifndef USER_INTERFACE_MENU_MAIN_EXTRA_H_
#define USER_INTERFACE_MENU_MAIN_EXTRA_H_

#include "user_interface/menu_grid.h"
#include "functions/parrot.h"   /* PARROT_ENABLED */

#if defined(MENU_GRID_ENABLED) && defined(LANGUAGE_BUILD_UKRAINIAN)
#define MAIN_MENU_EXTRA_ENABLED 1
#if defined(SFR_ENABLED) || defined(PARROT_ENABLED)
#define SFR_UI_ENABLED 1   /* плитка «Ретрансляція» */
#endif
#endif

#if defined(MAIN_MENU_EXTRA_ENABLED)
#include "user_interface/languages/mainextra_ua.h"   /* рядки (cp1251) */
#endif

#endif
