/*
 * pos_cells_cfg.h -- R132-POSCELLS: чи є в збірці «Моя позиція» з 8 комірками.
 *
 * POS_CELLS визначено лише тоді, коли:
 *   ENABLE_POS_CELLS -- сам прапорець (Makefile, у CI -- лише build-ukrainian);
 *   LANGUAGE_BUILD_UKRAINIAN -- рядки меню й підписи в aprsmode_ua.h (cp1251);
 *   APRS_RX без ENABLE_APRS_RX_PROBE -- меню «APRS -> Налаштування» (групи «Позиція» і «DMR-позиція») є лише в користувацькій українській збірці з хабом APRS.
 * Без будь-якої з умов -- нічого з комірок не компілюється, а типова збірка без прапорців байт-у-байт та сама.
 */
#ifndef _OPENGD77_POS_CELLS_CFG_H_
#define _OPENGD77_POS_CELLS_CFG_H_

#include "functions/aprs_rx_cfg.h"

#if defined(ENABLE_POS_CELLS) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(APRS_RX) && !defined(ENABLE_APRS_RX_PROBE)
#define POS_CELLS 1
#endif

#endif /* _OPENGD77_POS_CELLS_CFG_H_ */
