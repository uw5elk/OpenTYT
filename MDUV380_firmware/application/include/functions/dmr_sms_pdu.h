/*
 * dmr_sms_pdu.h -- чиста (без заліза) побудова SMS-кадрів: контрольні суми, IPv4/UDP/TMS,
 * черга burst-ів режиму «Без підтвердження», заголовок-квитанція.
 *
 * НАВІЩО ОКРЕМИЙ ФАЙЛ (2026-09-30). Хостові тести раніше КОПІЮВАЛИ цей код у себе й
 * перевіряли копію -- а прошивка тим часом могла розійтися з нею непомітно. Тепер
 * tests/test_dmr_sms_unconf.c і tests/test_dmr_sms_ack.c лінкують САМЕ цей файл, тож
 * перевіряється той код, що йде в рацію. Тут немає звертань до trx/codeplug/HR-C6000.
 *
 * Лише під ENABLE_DMR_DATA + ENABLE_AES -- типова збірка не змінюється.
 */
#ifndef _OPENGD77_DMR_SMS_PDU_H_
#define _OPENGD77_DMR_SMS_PDU_H_

#include <stdint.h>

#if defined(ENABLE_DMR_DATA) && defined(ENABLE_AES)

#include "functions/dmr_data.h"   /* DMR_DATA_BURST_LEN */

/* Тип burst-а в черзі dmrDataTxLoad() (старший ніббл = тип даних слота для HR-C6000). */
#define DTB_CSBK         0x30
#define DTB_DATA_HEADER  0x60
#define DTB_RATE12_DATA  0x70
#define DTB_RATE34_DATA  0x80   /* rate-3/4 CONFIRMED data block (18-байтне навантаження) */

#define UDP_SMS_PORT     0x0FA7 /* 4007, src==dst, стокова TYT */

/* Черга burst-ів: 1 байт типу + DMR_DATA_BURST_LEN (18) байтів навантаження. */
#define BURST_STRIDE     (1 + DMR_DATA_BURST_LEN)

uint16_t dmrSmsPduIpCksum(const uint8_t *b, int len);
uint16_t dmrSmsPduCrc16(const uint8_t *data, int len);      /* CCITT, poly 0x1021, ^0xFFFF */
void     dmrSmsPduHdrCrc(const uint8_t *h, int len, uint16_t mask, uint8_t out2[2]);
/* CRC32 data-PDU: len ВКЛЮЧАЄ 4 байти поля CRC (обробляється len*8-32 бітів). */
uint32_t dmrSmsPduCrc32(const uint8_t *pdu, int len);
/* IPv4/UDP/TMS відкритий текст у out (>= 360 Б). Повертає довжину. */
/* text -- cp1251 (кирилиця -> UTF-16LE U+04xx); group: dst-IP 225.x (групове) або 12.x (приватне). */
int      dmrSmsPduBuildPlaintext(const char *text, int tlen, uint32_t src, uint32_t dst, int group,
                                 uint8_t seq, uint16_t ipid, uint8_t *out);
/* R127-DMRPOS: IPv4/UDP (порти src = dst = port) навколо навантаження payload (може лежати в out+28 -- тоді копії нема).
 * out -- щонайменше 28 + plen Б. Повертає довжину IP-пакета. Для TMS дає байт-у-байт те саме, що dmrSmsPduBuildPlaintext до R127. */
int      dmrSmsPduBuildIpUdp(const uint8_t *payload, int plen, uint32_t src, uint32_t dst, int group,
                             uint16_t port, uint16_t ipid, uint8_t *out);
/* R129-CRC: CRC-9 блока CONFIRMED-даних (ETSI TS 102 361-1 B.3.10): поліном x^9+x^6+x^4+x^3+1 (0x059), init 0; біти -- len октетів
 * даних блока (в останньому -- разом із 4 Б CRC-32), потім 7 біт DBSN, MSB першим; результат інвертується і XOR-иться з маскою швидкості. */
#define DMR_SMS_CRC9_MASK_R12  0x0F0U   /* rate-1/2 */
#define DMR_SMS_CRC9_MASK_R34  0x1FFU   /* rate-3/4 */
uint16_t dmrSmsPduCrc9(const uint8_t *data, int len, uint8_t dbsn, uint16_t mask);
/* R129-CRC: блок CONFIRMED-даних у out (2 + len Б): octet0 = DBSN<<1 | crc9>>8, octet1 = crc9 & 0xFF -- БЕЗ реверсу бітів (як ETSI і
 * RadioFoundry; до R129 біти CRC-9 тут реверсувались за нотаткою ok-dmrlib), далі len октетів даних. */
void     dmrSmsPduConfBlock(uint8_t *out, const uint8_t *data, int len, uint8_t dbsn, uint16_t mask);
/* R129-CRC: як запаковано CRC-9 у вхідному блоці blk (2 + len Б): DMR_SMS_CRC9_ETSI -- за ETSI (як шлемо ми з R129), DMR_SMS_CRC9_REV --
 * біти реверсовані (як слали ми до R129), DMR_SMS_CRC9_NONE -- жодне (напр. стокова TYT: її CRC-9 не за ETSI). */
#define DMR_SMS_CRC9_NONE  0
#define DMR_SMS_CRC9_ETSI  1
#define DMR_SMS_CRC9_REV   2
int      dmrSmsPduCrc9Kind(const uint8_t *blk, int len, uint16_t mask);

/* Додати burst у чергу; решта stride обнуляється. Повертає n+1. */
int      dmrSmsPduAppendBurst(uint8_t *q, int n, uint8_t typeByte, const uint8_t *payload, int plen);

/* Режим 0 «Без підтвердження»: РІВНО той шлях, що працював у полі до CONFIRMED (438ec23):
 * 6 CSBK + Unconfirmed-заголовок (DPF=2, o9=0x00) [+ ENC] + сирі 12-байтні rate-1/2 блоки
 * без DBSN/CRC9, CRC32 в останніх 4 байтах. ct -- вже зашифрований (або чистий) текст.
 * Повертає кількість burst-ів або <0: -4 задовге, -5 не влізло в maxBursts. */
int      dmrSmsPduBuildUnconf(uint8_t *q, int maxBursts, const uint8_t *ct, int ctLen,
                              uint32_t src, uint32_t dst, int group, int encrypt, uint8_t keyId);

/* Програмна перевірка CRC16 12-байтного заголовка/CSBK: crc16(p[0..9]) ^ mask == p[10..11]
 * (big-endian). mask: 0xCCCC -- data header, 0xA5A5 -- CSBK. 1 = валідний. */
int      dmrSmsPduHdrCrcOk(const uint8_t p12[12], uint16_t mask);

/* Response data header (link-layer ACK) на CONFIRMED-повідомлення, 12 Б з CRC.
 * o9 = Class(7-6)=00 | Type(5-3)=001 | Status(2-0)=N(S) відправника. */
void     dmrSmsPduAckHeader(uint32_t to, uint32_t from, uint8_t ns, uint8_t out12[12]);

/* R127-FIX3: розбір Response data header (DPF=1) за o9 (ETSI TS 102 361-1 §9.2.2, TS 102 361-3 табл. 5.7):
 * Class(7-6) | Type(5-3) | Status(2-0) = N(S) пакета, на який відповідь.
 *   Class 00, Type 001                      -- ACK («усі блоки прийнято»);
 *   Class 01 (NACK), Type 000 / 001 / 010 / 011 / 100 / 101 / 110 -- неправильний формат / CRC пакета / пам'ять переповнена /
 *                                              FSN не по порядку / не можна доставити / пакет не по порядку / недійсний користувач;
 *   Class 10                                -- SACK (вибіркове: за заголовком іде блок із бітовою картою блоків);
 *   решта (00 з іншим Type, 11, 01/111)     -- «інше».
 * Повертає DMR_SMS_RESP_*; статус (N(S)) -- (o9 & 7). Квитанцією («доставлено») вважається ЛИШЕ DMR_SMS_RESP_ACK з нашим N(S). */
#define DMR_SMS_RESP_NONE       0U   /* відповідей ще не було */
#define DMR_SMS_RESP_ACK        1U
#define DMR_SMS_RESP_NACK_FMT   2U
#define DMR_SMS_RESP_NACK_CRC   3U
#define DMR_SMS_RESP_NACK_MEM   4U
#define DMR_SMS_RESP_NACK_FSN   5U
#define DMR_SMS_RESP_NACK_UNDLV 6U
#define DMR_SMS_RESP_NACK_SEQ   7U
#define DMR_SMS_RESP_NACK_USER  8U
#define DMR_SMS_RESP_SACK       9U
#define DMR_SMS_RESP_OTHER      10U
uint8_t  dmrSmsPduRespClass(uint8_t o9);

/* Черга квитанції: preambles CSBK-преамбул (0 = як у стокової, одразу заголовок), потім
 * repeats однакових Response-заголовків. Байти заголовка не залежать від preambles.
 * Повертає кількість burst-ів або -5, якщо не влізло в maxBursts. */
int      dmrSmsPduBuildAckQueue(uint8_t *q, int maxBursts, uint32_t to, uint32_t from, uint8_t ns,
                                int preambles, int repeats);

/* ---- Типові значення перемикачів екрана «Діагностика» (fix3, 2026-10-02) ----------
 * Не зберігаються: dmrSmsInit() (старт рації) виставляє саме ці. Винесено сюди, щоб
 * хост-тест перевіряв ті самі числа, з якими стартує прошивка. */
#define DMR_SMS_DEFAULT_FAST_END       1   /* наше CONFIRMED без термінатора (доведено M2) */
#define DMR_SMS_DEFAULT_RX_BYPASS      1   /* data 6/7/8 у SMS-хук до фільтра RX-стану */
#define DMR_SMS_DEFAULT_ACK_PREAMBLES  0   /* квитанція без CSBK-преамбул, як у стокової */
#define DMR_SMS_DEFAULT_ACK_TERM       0   /* квитанція без термінатора */
#define DMR_SMS_DEFAULT_ACK_PAUSE_MS   80  /* ui1: цільова пауза від тиші в каналі до ключування квитанції;
                                             * перемикач 20/50/80. Менше 60 мс -- ризик влізти між burst-ами
                                             * відправника (у DMO він шле раз на 60 мс). */

/* Наступне значення перемикача «Квит. пауза»: 80 -> 50 -> 20 -> 80 (будь-яке інше -> 80). */
int      dmrSmsPduNextAckPause(int ms);

/* Чи слати повідомлення без термінатора: лише CONFIRMED (txMode 1/2) і лише якщо
 * перемикач увімкнено. Режим 0 «Без підтв.» -- завжди звичайний кінець (шлях 438ec23). */
int      dmrSmsPduUseFastEnd(int txMode, int fastEndFlag);

#endif /* ENABLE_DMR_DATA && ENABLE_AES */
#endif /* _OPENGD77_DMR_SMS_PDU_H_ */
