/*
 * dmr_ta_pos.c -- R128-TAPOS: позиція для «TA Tx = APRS» з налаштувань APRS. Опис -- functions/dmr_ta_pos.h.
 */
#include "functions/dmr_ta_pos.h"

#if defined(DMR_POS)
#include "functions/aprs_mode.h"
#include "functions/codeplug.h"
#include "hardware/HR-C6000.h"

#define TA_TX_FLAGS_APRS_MASK  0x05U   /* flag1: біт 0 -- TA Tx TS1 = APRS/Обидва, біт 2 -- TS2 (TA_TX_APRS = 1, TA_TX_BOTH = 3) */

void dmrTaPosRefresh(void)
{
	int32_t latU = 0, lonU = 0;
	bool have;

	/* Канал не просить позицію в TA -- кеш не потрібен (і кодплаг без потреби не читаємо). */
	if ((currentChannelData == NULL) || ((currentChannelData->flag1 & TA_TX_FLAGS_APRS_MASK) == 0U))
	{
		return;
	}

	/* Оверрайд «Режиму APRS» -> слот APRS кодплага -> «Локація» рації (та сама функція, що й у DMR-маяка). Для «Локації» (десяткова фіксована
	 * точка 1e-5 градуса) мікроградуси точні, тож LC збігається зі стоковим байт-у-байт (перевіряє test_r128tapos). */
	have = aprsModeOwnPositionAny(&latU, &lonU);
	HRC6000SetTalkerAliasLocationMicro(have, latU, lonU);
}

#endif /* DMR_POS */
