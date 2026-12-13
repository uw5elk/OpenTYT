/*
 * dmr_ta_pos.h -- R128-TAPOS / R138-TAONLY: DMR-позиція -- ЛИШЕ всередині голосового виклику («TA Tx = APRS/Обидва», embedded LC 0x08 GPS Info).
 * Власних пакетів даних для позиції нема (службу DMR-маяка ARS/LRRP прибрано, рішення 22).
 *
 * Коли позиція додається до виклику (вирішується один раз, на PTT):
 *   - ще не передавали після ввімкнення, АБО
 *   - від останньої ПЕРЕДАНОЇ минув інтервал DPRS (меню «APRS -> Налаштування -> Маяк»), АБО
 *   - закодований LC відрізняється від останнього переданого (інша активна позиція).
 * Інакше виклик без позиції: «APRS» -- без TA, «Обидва» -- лише текст. Зміна каналу чи TG сама таймер не скидає. AES-канал і відсутня позиція --
 * без позиції. DPRS «Вимк» -- позиція не додається ніколи. «Передано» -- лише коли суперкадр із GPS-блоком вийшов в ефір (прапорець із переривання HR-C6000).
 *
 * Позиція -- та сама, що й у FM APRS (aprsModeOwnPositionAny). Увімкнення -- лише «TA Tx TS1/TS2» каналу.
 *
 * Налаштування -- custom-data блок 21 (CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG), 8 Б, формат R127 не змінено:
 *   [0] версія 1; [3] інтервал DPRS: 1..180 хв, 255 -- «Вимк», 0 та інше -- не задано (R140);
 *   [2] старий індекс «Не частіше» (R127..R139): 0..4 = 5 / 10 / 15 / 30 / 60 хв -- діє, лише поки [3] не задано; не пишеться. Типово 15 хв;
 *   решта байтів (прапорці й ID сервера колишнього маяка) з R138 не читається; при записі зберігається як є.
 *
 * Усе -- лише з DMR_POS (functions/dmr_pos_cfg.h): без нього заголовок порожній, а типова збірка без прапорців байт-у-байт та сама.
 */
#ifndef _OPENGD77_DMR_TA_POS_H_
#define _OPENGD77_DMR_TA_POS_H_

#include "functions/dmr_pos_cfg.h"
#include <stdbool.h>
#include <stdint.h>

#define DMR_POS_CFG_LEN          8
#define DMR_POS_CFG_VERSION      1U
#define DMR_POS_MIN_MAX          180U
#define DMR_POS_MIN_DEFAULT      15U
#define DMR_POS_MIN_OFF          255U /* «Вимк» */
#define DMR_TA_POS_LC_LEN        7    /* позиція в LC 0x08 */

#if defined(DMR_POS)
/* UI-задача, при PTT у цифровому режимі, ДО ключування (і після стрибка роумінгу): читає кодплаг, вирішує, чи йде позиція. */
void     dmrTaPosRefresh(void);
/* Головний цикл: фіксує «позицію передано», дописує блок 21 після меню. */
void     dmrTaPosTick(void);

/* Меню «APRS -> Налаштування -> Маяк -> DPRS»: значення в RAM (1..180 хв або DMR_POS_MIN_OFF); dmrPosCfgSave() пише блок 21, лише якщо змінилось. */
uint8_t  dmrPosGetIntervalMin(void);
void     dmrPosSetIntervalMin(uint8_t min);
void     dmrPosCfgSave(void);

/* HR-C6000.c. Оголошено тут, а не в HR-C6000.h, щоб не змінювати препроцесинг інших файлів. Лише з UI-задачі. */
void     HRC6000SetTalkerAliasLocationMicro(int32_t latU, int32_t lonU, uint8_t lcOut[DMR_TA_POS_LC_LEN]);   /* кодує LC 0x08, як стокова */
void     HRC6000TaPosArm(bool arm);       /* чи додати позицію в наступний голосовий виклик */
bool     HRC6000TaPosTakeOnAir(void);     /* true один раз: суперкадр із GPS-блоком вийшов в ефір */
#endif

#endif /* _OPENGD77_DMR_TA_POS_H_ */
