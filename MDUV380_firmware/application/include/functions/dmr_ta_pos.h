/*
 * dmr_ta_pos.h -- R128-TAPOS: позиція для стокового «TA Tx = APRS/Обидва» (деталі DMR-каналу) береться з налаштувань APRS.
 *
 * Стоково позицію в LC 0x08 (GPS Info голосового виклику) рація бере з «Інфо рації -> Локація» (ручне введення). Тут -- той самий порядок
 * пріоритетів, що й для DMR-маяка (aprsModeOwnPositionAny): оверрайд «Режиму APRS» -> слот APRS кодплага (канал або №1, з прапорцем
 * «використовувати позицію») -> «Локація» рації. Нема ніде -- TA APRS нічого не шле (як стоково).
 *
 * dmrTaPosRefresh() -- ТІЛЬКИ з UI-задачі (читає кодплаг/флеш): викликається з uiTxScreen.c при PTT у цифровому режимі, ДО ключування.
 * Переривання/стан-машина HR-C6000 кодплага не читають: беруть готовий LC з hrc.talkAliasLocation і прапорець s_taPosCached.
 *
 * Лише з DMR_POS (functions/dmr_pos_cfg.h): без нього заголовок порожній, а типова збірка без прапорців байт-у-байт та сама.
 */
#ifndef _OPENGD77_DMR_TA_POS_H_
#define _OPENGD77_DMR_TA_POS_H_

#include "functions/dmr_pos_cfg.h"
#include <stdbool.h>
#include <stdint.h>

#if defined(DMR_POS)
void dmrTaPosRefresh(void);
/* Кодує позицію (мікроградуси) в LC 0x08 так само, як стокова HRC6000SetTalkerAliasLocation(), і ставить прапорець «є позиція для TA APRS»;
 * valid == false -- прапорець скидається. Лише з UI-задачі. Оголошено тут, а не в HR-C6000.h, щоб не змінювати препроцесинг інших файлів. */
void HRC6000SetTalkerAliasLocationMicro(bool valid, int32_t latU, int32_t lonU);
#endif

#endif /* _OPENGD77_DMR_TA_POS_H_ */
