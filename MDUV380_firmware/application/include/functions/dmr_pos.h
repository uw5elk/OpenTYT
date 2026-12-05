/*
 * dmr_pos.h -- R127-DMRPOS: DMR-маяк позиції. Motorola ARS (UDP 4005) реєструє рацію на сервері (BrandMeister 255999),
 * сервер шле LRRP-запит (UDP 4001), рація відповідає й звітує позицію (з налаштувань APRS) за інтервалом.
 * Якщо після прийнятої ARS запиту за 60 с нема -- запасний непрошений звіт з id 00000001 (рішення 7).
 *
 * Рішення (claude/dmr-aprs-decisions.md): 1 -- інтервал звіту = max(меню, сервер) і один звіт «після PTT», не частіше за інтервал меню;
 * 2 -- ARS + LRRP, Brand = Motorola; 5 -- AES-канал: служба на паузі; 6 -- меню «APRS -> Налаштування», група «DMR-маяк»;
 * 8 -- завжди приватний виклик; 9 -- confirmed/unconfirmed за «Режимом TX SMS».
 *
 * Усе -- лише з DMR_POS (functions/dmr_pos_cfg.h). Без нього заголовок порожній.
 *
 * Налаштування -- custom-data блок 21 (CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG), 8 Б:
 *   [0] версія 1
 *   [1] біти: 0 -- маяк увімкнено; 1 -- звіт після PTT; решта 0
 *   [2] індекс інтервалу: 0..4 = 5 / 10 / 15 / 30 / 60 хв (типово 1 = 10 хв)
 *   [3] 0
 *   [4..7] ID сервера, uint32 LE (типово 255999); 0 або > 16777215 -> типовий
 * Нема блока / інша версія / поле поза межами -> типові значення (вимкнено, після PTT -- так, 10 хв, 255999).
 */
#ifndef _OPENGD77_DMR_POS_H_
#define _OPENGD77_DMR_POS_H_

#include "functions/dmr_pos_cfg.h"
#include <stdint.h>

#define DMR_POS_CFG_LEN          8
#define DMR_POS_CFG_VERSION      1U
#define DMR_POS_CFG_F_ENABLED    0x01U
#define DMR_POS_CFG_F_AFTER_PTT  0x02U
#define DMR_POS_INT_NUM          5
#define DMR_POS_INT_DEFAULT      1U
#define DMR_POS_SERVER_DEFAULT   255999U
#define DMR_POS_SERVER_MAX       16777215U

/* Стан ARS для рядка стану меню */
#define DMR_POS_ARS_OFF          0U   /* маяк вимкнено / служба на паузі (AES, аналог, скан...) */
#define DMR_POS_ARS_WAIT         1U   /* чекає часу реєстрації / відповіді сервера */
#define DMR_POS_ARS_REG          2U   /* зареєстровано */
#define DMR_POS_ARS_NORESP       3U   /* 5 повторів без відповіді -- тиша до зміни каналу */
#define DMR_POS_ARS_REFUSED      4U   /* сервер відмовив */

/* Стан запиту сервера */
#define DMR_POS_REQ_NONE         0U
#define DMR_POS_REQ_ACTIVE       1U   /* Triggered від сервера діє */
#define DMR_POS_REQ_FALLBACK     2U   /* запасний: непрошені звіти з id 00000001 */

/* Без DMR_POS (і не в хостовому тесті) -- жодного оголошення: файли, що включають цей заголовок, у таких збірках препроцесуються як до R127. */
#if defined(DMR_POS) || defined(DMR_POS_HOST_TEST)
/* Чисті функції блоку 21 (хостові тести): розбір із типовими значеннями і збирання. */
void     dmrPosCfgParse(const uint8_t *raw, int rawValid, uint8_t *flags, uint8_t *intIdx, uint32_t *server);
void     dmrPosCfgBuild(uint8_t raw[DMR_POS_CFG_LEN], uint8_t flags, uint8_t intIdx, uint32_t server);
uint16_t dmrPosIntervalMin(uint8_t intIdx);   /* 5/10/15/30/60; поза межами -- типовий */
#endif

#if defined(DMR_POS)
void     dmrPosTick(void);                                                  /* головний цикл, поруч із dmrSmsRxTick() */
void     dmrPosRxUdp(uint32_t peer, uint16_t port, const uint8_t *p, int len); /* з dmrSmsRxTick(): ARS / LRRP, приватно нам */
void     dmrPosTxAcked(void);                                               /* link-ACK на наш пакет маяка (не «SMS доставлено») */
void     dmrPosPttReleased(void);                                           /* спад PTT голосової DMR-передачі */

/* Меню «DMR-маяк»: значення в RAM; dmrPosCfgSave() пише блок 21, лише якщо змінилось. */
uint8_t  dmrPosGetFlags(void);
void     dmrPosSetFlags(uint8_t flags);
uint8_t  dmrPosGetIntervalIdx(void);
void     dmrPosSetIntervalIdx(uint8_t idx);
uint32_t dmrPosGetServer(void);
void     dmrPosSetServer(uint32_t id);
void     dmrPosCfgSave(void);
uint8_t  dmrPosArsState(void);        /* DMR_POS_ARS_* */
uint8_t  dmrPosReqState(void);        /* DMR_POS_REQ_* */
uint16_t dmrPosServerIntervalS(void); /* інтервал, який просить сервер (0 -- запиту нема) */
#endif

#endif /* _OPENGD77_DMR_POS_H_ */
