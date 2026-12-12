/*
 * dmr_pos_cfg.h -- R127-DMRPOS: чи є в збірці DMR-позиція (з R138-TAONLY -- лише в TA голосового виклику; службу маяка прибрано).
 *
 * DMR_POS визначено лише тоді, коли:
 *   ENABLE_DMR_POS   -- сам прапорець (Makefile, у CI -- лише build-ukrainian);
 *   ENABLE_DMR_DATA і ENABLE_AES -- транспорт: шлях SMS DMR (dmr_sms.c) компілюється лише з ними;
 *   APRS_RX без ENABLE_APRS_RX_PROBE -- меню «APRS -> Налаштування» (група «DMR-позиція») і позиція з налаштувань APRS
 *     (aprsModeOwnPositionAny) є лише в користувацькій українській збірці з хабом APRS.
 * Без будь-якої з умов -- нічого з цього не компілюється, а типова збірка без прапорців байт-у-байт та сама.
 */
#ifndef _OPENGD77_DMR_POS_CFG_H_
#define _OPENGD77_DMR_POS_CFG_H_

#include "functions/aprs_rx_cfg.h"

#if defined(ENABLE_DMR_POS) && defined(ENABLE_DMR_DATA) && defined(ENABLE_AES) && defined(APRS_RX) && !defined(ENABLE_APRS_RX_PROBE)
#define DMR_POS 1
#endif

#endif /* _OPENGD77_DMR_POS_CFG_H_ */
