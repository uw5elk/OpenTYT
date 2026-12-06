/*
 * dmr_data_txr.h -- R127-FIX2: чим закінчилась остання передача даних (dmr_data.c): чи довелось будити ретранслятор, за скільки він
 * прокинувся, чи пішли в ефір усі burst-и. Окремий заголовок (а не dmr_data.h), щоб файли, які лише ключують дані, препроцесувались
 * як раніше (test_r78 порівнює токени). Лише з ENABLE_DMR_DATA.
 */
#ifndef _OPENGD77_DMR_DATA_TXR_H_
#define _OPENGD77_DMR_DATA_TXR_H_

#include <stdint.h>

#if defined(ENABLE_DMR_DATA)

#define DMR_DATA_TXR_NONE         0U   /* передач ще не було */
#define DMR_DATA_TXR_OK           1U   /* усі burst-и черги пішли в ефір */
#define DMR_DATA_TXR_WAKE_FAILED  2U   /* ретранслятор не відповів на пробудження (WAKING_MODE_FAILED) -- в ефір пішли лише пакети пробудження */
#define DMR_DATA_TXR_TIMEOUT      3U   /* передача не дійшла до кінця черги за час без поступу (3 с) */

#define DMR_DATA_WAKE_NONE        0U       /* без пробудження (DMO або ретранслятор не будили) */
#define DMR_DATA_WAKE_FAILED      0xFFFFU  /* пробудження не вдалось */
#define DMR_DATA_WAKE_UNKNOWN     0xFFFEU  /* будили, а мить AWAKEN опитування не застало */

/* Лічильник завершених передач (по колу 0..255): змінився -- є новий результат. */
uint8_t  dmrDataTxSeq(void);
/* Результат останньої завершеної передачі (DMR_DATA_TXR_*); *wakeMs -- від ключування до AWAKEN, мс, або DMR_DATA_WAKE_*. */
uint8_t  dmrDataTxLastResult(uint16_t *wakeMs);
/* R127-FIX3: таймслот ДЛЯ НАСТУПНОЇ передачі даних (0/1), лише раз: dmrDataKeyTx() ставить його (trxSetDMRTimeSlot), а після передачі повертає
 * таймслот, що був. Визначено лише з DMR_POS (маяк і квитанція на пакети BM); оголошення -- без умов, бо цей заголовок не знає DMR_POS. */
void     dmrDataTxSetTs(int ts);
/* R127-FIX3 (HR-C6000.c): ретранслятор зараз активний і ми синхронізовані з його таймслотами -- передачу даних можна почати без пробудження,
 * як голосовий PTT у hang time. Оголошено тут, а не в HR-C6000.h: той заголовок включають десятки файлів (test_r78 порівнює їхні токени). */
#include <stdbool.h>
bool     HRC6000RepeaterActiveForTx(void);

#endif /* ENABLE_DMR_DATA */
#endif /* _OPENGD77_DMR_DATA_TXR_H_ */
