/*
 * dmr_pos.h -- R127-DMRPOS: DMR-маяк позиції. Motorola ARS (UDP 4005) реєструє рацію на сервері (BrandMeister 255999),
 * сервер шле LRRP-запит (UDP 4001), рація відповідає. R130-EVBCN (рішення 15, 20): позицію звітує ЛИШЕ за подією -- після голосового
 * PTT (не частіше «Не частіше», типово 15 хв, або одразу, якщо після попереднього звіту змінився канал чи TG), один звіт після зміни
 * каналу (коли ARS прийнято або «нема відп.») і на Immediate від сервера. Розкладу нема. Без запиту сервера -- id 00000001 (рішення 7).
 *
 * Рішення (claude/dmr-aprs-decisions.md): 1 -- ЗМІНЕНО рішенням 15 (R130-EVBCN); 20 -- зміна TG = подія (без нової ARS);
 * 2 -- ARS + LRRP, Brand = Motorola; 5 -- AES-канал: служба на паузі; 6 -- меню «APRS -> Налаштування», група «DMR-маяк»;
 * 8 -- завжди приватний виклик; 9 (ЗМІНЕНО рішенням 14, R127-FIX3) -- маяк ЗАВЖДИ unconfirmed rate-1/2, незалежно від «Режиму TX SMS»;
 * R127-FIX3: маяк -- лише в таймслот каналу (кодплаг/VFO), не поверх чужої активності на ньому (+2 с).
 *
 * Усе -- лише з DMR_POS (functions/dmr_pos_cfg.h). Без нього заголовок порожній.
 *
 * Налаштування -- custom-data блок 21 (CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG), 8 Б:
 *   [0] версія 1
 *   [1] біти: 0 -- маяк увімкнено; 1 -- звіт після PTT; решта 0
 *   [2] індекс «Не частіше» (до R130 -- «Інтервал»): 0..4 = 5 / 10 / 15 / 30 / 60 хв (типово 2 = 15 хв з R130-EVBCN; до нього 1 = 10 хв;
 *       збережений у блоці індекс не змінюється)
 *   [3] 0
 *   [4..7] ID сервера, uint32 LE (типово 255999); 0 або > 16777215 -> типовий
 * Нема блока / інша версія / поле поза межами -> типові значення (вимкнено, після PTT -- так, 15 хв, 255999).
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
#define DMR_POS_INT_DEFAULT      2U   /* R130-EVBCN: 15 хв (було 1 = 10 хв) */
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
#define DMR_POS_REQ_FALLBACK     2U   /* запасний: звіти (за подією, R130-EVBCN) з id 00000001 */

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
uint16_t dmrPosServerIntervalS(void); /* інтервал, який просить сервер (0 -- запиту нема); R130-EVBCN: лише діагностика, звітів за ним нема */
/* R130-EVBCN: рядок «Звіт» -- чого чекає звіт за подією; *minLeft -- хвилин до кінця «Не частіше» (лише для _WAIT, 1..60). */
#define DMR_POS_EVT_OFF          0U   /* «-»: служба на паузі / вимкнено */
#define DMR_POS_EVT_CHG          1U   /* «після ARS»: зміна каналу -- звіт піде після реєстрації */
#define DMR_POS_EVT_NOPTT        2U   /* «лише канал»: «Після PTT» = Ні */
#define DMR_POS_EVT_EVENT        3U   /* «подія»: канал/TG змінено після останнього звіту -- наступний PTT дає звіт одразу */
#define DMR_POS_EVT_READY        4U   /* «чекає PTT»: «Не частіше» минуло -- наступний PTT дає звіт */
#define DMR_POS_EVT_WAIT         5U   /* «PTT за N хв»: до того PTT звіту не дає */
uint8_t  dmrPosEvtState(uint8_t *minLeft);

/* R127-FIX1 (рішення 10): постійна діагностика групи «DMR-маяк».
 *  tx   -- пакетів ARS + LRRP поставлено в ефір (насичення 255);
 *  fail -- невдач: dmrSmsSendUdp повернула помилку АБО ARS не вдалося відправити за вікно спроби (30 с, 1, 2, 4, 8 хв, 60 с) -- насичення 255;
 *  why  -- остання причина, з якої пакет, що мав іти, затримано / не пішов: біти 0-3 DMR_POS_WHY_*, біти 4-7 -- модуль коду помилки (для _ERR);
 *  rx   -- остання датаграма нам на 4005/4001: DMR_POS_RX_*, біт 7 -- відкинуто (не від ID сервера або служба на паузі); peer -- її відправник. */
#define DMR_POS_WHY_NONE         0U
#define DMR_POS_WHY_BUSY         1U   /* шлях даних зайнятий: чужі дані в каналі, квитанція/запис SMS */
#define DMR_POS_WHY_VOICE        2U   /* у каналі чути голос */
#define DMR_POS_WHY_TX           3U   /* іде наша передача */
#define DMR_POS_WHY_BAT          4U   /* низький заряд */
#define DMR_POS_WHY_ERR          5U   /* dmrSmsSendUdp повернула помилку (код -- у старших бітах) */
#define DMR_POS_RX_NONE          0U
#define DMR_POS_RX_ACK           1U   /* ARS: прийнято */
#define DMR_POS_RX_REFUSED       2U   /* ARS: відмова */
#define DMR_POS_RX_QUERY         3U   /* ARS: Query */
#define DMR_POS_RX_LRRP          4U   /* запит LRRP */
#define DMR_POS_RX_OTHER         5U   /* інше / не розібрано */
#define DMR_POS_RX_DROPPED       0x80U
void     dmrPosDiag(uint8_t *tx, uint8_t *fail, uint8_t *why, uint8_t *rx, uint32_t *peer);
/* R127-FIX2: результат передачі останнього пакета маяка (dmr_data_txr.h): *wakeMs -- DMR_DATA_WAKE_NONE «без пробудж.», мс до AWAKEN,
 * DMR_DATA_WAKE_FAILED, DMR_DATA_WAKE_UNKNOWN, або DMR_POS_WAKE_NOTYET (пакетів ще не було); *ack -- DMR_POS_ACK_*.
 * «Відпр.» (tx у dmrPosDiag) з R127-FIX2 рахує лише пакети, що пішли в ефір ЦІЛКОМ (усі burst-и після пробудження). */
#define DMR_POS_WHY_WAKE         6U   /* ретранслятор не прокинувся -- пакет не пішов */
#define DMR_POS_WHY_TXTO         7U   /* передача обірвалась за таймаутом (3 с без поступу) */
#define DMR_POS_WAKE_NOTYET      0xFFFDU
#define DMR_POS_ACK_NOTYET       0U   /* «-»: пакетів ще не було */
#define DMR_POS_ACK_NONE         1U   /* «нема»: confirmed-пакет, квитанції (ще) нема */
#define DMR_POS_ACK_UNCONF       2U   /* «unconf»: пакет без підтвердження -- квитанції не буде */
#define DMR_POS_ACK_YES          3U   /* «є» */
void     dmrPosDiagTx(uint16_t *wakeMs, uint8_t *ack);
/* R127-FIX3: з рішенням 14 квитанції на пакет маяка нема ніколи: *ack -- лише DMR_POS_ACK_NOTYET або DMR_POS_ACK_UNCONF (рядок «Квит.» замінено
 * рядком «Відп.» -- тип останньої відповіді нам, dmrSmsLastResp()). */
#define DMR_POS_WHY_BUSYTS       8U   /* на таймслоті маяка чужа активність (голос/дані/CSBK, будь-яка TG/ID) або < 2 с після неї */
int      dmrPosChannelTs(void);                     /* таймслот маяка: з кодплага каналу / VFO (CHANNEL_FLAG_TIMESLOT_TWO), 0 -- TS1, 1 -- TS2 */
uint32_t HRC6000TsLastActivityMs(int ts);           /* HR-C6000.c: мітка останньої чужої активності на TS (переривання) */
#endif

#endif /* _OPENGD77_DMR_POS_H_ */
