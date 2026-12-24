/*
 * parrot.c -- DMR Parrot (опис -- functions/parrot.h).
 *
 * Стан-машина (головний цикл, parrotTick):
 *   IDLE  -- стежимо за кільцем «Переслухати»: нові групи = іде виклик; запам'ятовуємо фізичний індекс першої групи, кількість,
 *            TG/ID того, хто говорить. Кадрів нема довше PARROT_OVER_GAP_MS і ефір вільний -- виклик скінчився -> DELAY.
 *   DELAY -- чекаємо затримку. Новий кадр, несуча, клавіша -- цикл скасовано (новий виклик сам запишеться й повториться).
 *   TX    -- ключування як у монітора RCTL (HRC6000ForceDMRIdleForTx + trxSetTX), TG = як прийшло; задача HR-C6000 бере блоки
 *            з кільця (parrotTxNextBlock). Усі групи віддано -- trxTransmissionEnabled = false -> DRAIN.
 *   DRAIN -- HR-C6000 передає термінатор; trxIsTransmitting == false -> повернути TG оператора, LED, назад у IDLE.
 * Під час передачі кільце не пишеться (захоплення лише на прийомі), тож записане не зсувається під ногами.
 */
#include "functions/parrot.h"

#if defined(PARROT_ENABLED)

#include <string.h>
#include "functions/callReplay.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/sound.h"
#include "functions/ticks.h"
#include "functions/trx.h"
#include "functions/aprs.h"
#include "functions/dual_channel.h"
#include "functions/dmr_rctl_cfg.h"
#include "functions/dmr_data.h"
#include "crypto/dmr_aes_hook.h"
#include "hardware/HR-C6000.h"
#include "hardware/radioHardwareInterface.h"
#include "io/LEDs.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/uiUtilities.h"
#if defined(SFR_ENABLED)
#include "functions/sfr_test.h"
#endif
#if defined(YSF_ENABLED)
#include "functions/ysf.h"
#include "functions/ysf_modem.h"
#endif

typedef enum
{
	PARROT_ST_IDLE = 0,
	PARROT_ST_DELAY,
	PARROT_ST_TX,
	PARROT_ST_DRAIN
} parrotState_t;

typedef struct
{
	uint8_t version;
	uint8_t flags;
	uint8_t delayS;
	uint8_t reserved;
} parrotOnFlash_t;

_Static_assert(sizeof(parrotOnFlash_t) == PARROT_CFG_LEN, "parrot cfg block must stay 4 bytes");

/* Тиша AMBE -- перші 9 Б SILENCE_AUDIO з HR-C6000.c (там 3 однакові блоки). Після останньої групи, поки HR-C6000 не закінчив пакет. */
static const uint8_t PARROT_SILENCE_BLOCK[9] = { 0xB9U, 0xE8U, 0x81U, 0x52U, 0x61U, 0x73U, 0x00U, 0x2AU, 0x6BU };

static bool          s_enabled;
static uint8_t       s_delayS = PARROT_DELAY_DEF_S;
static parrotState_t s_state;
static uint32_t      s_t;              /* мітка часу стану: останній кадр (IDLE), кінець виклику (DELAY), старт кінця передачі (DRAIN) */
static uint16_t      s_lastWrite;      /* позиція запису кільця, яку ми бачили востаннє */
static uint16_t      s_startPhys;      /* фізичний індекс першої групи виклику */
static uint16_t      s_groups;         /* скільки груп у виклику (не більше кільця) */
static bool          s_hearing;        /* іде виклик (є групи, ще не скінчився) */
static uint32_t      s_rxTgOrPc;       /* куди адресовано виклик (receivedTgOrPcId: старший байт -- FLCO) */
static uint32_t      s_rxSrc;          /* хто говорив */
static uint32_t      s_savedTgOrPc;    /* TG/контакт оператора на час повтору */
static uint32_t      s_txFreq;         /* частота передачі на старті: інша -- канал змінено, повтор зупиняється */
static bool          s_gateOk;         /* канал дозволяє повтор (кеш для шапки) */

/* Подача блоків: пише головний цикл до ключування, читає задача HR-C6000. */
static volatile bool     s_feedActive;
static volatile bool     s_fedAll;
static volatile uint16_t s_feedPhys;
static volatile uint16_t s_feedLeft;   /* груп лишилось */
static volatile uint8_t  s_feedSub;    /* 0..2 -- 9-байтовий блок у групі */

PARROT_FAR static uint16_t parrotWriteIdx(void)
{
	return (uint16_t)((callReplayOldestPhysIndex() + callReplayGroupCount()) % CALL_REPLAY_GROUPS);
}

PARROT_FAR void parrotLoad(void)
{
	parrotOnFlash_t raw;

	memset(&raw, 0, sizeof(raw));
	s_enabled = false;
	s_delayS = PARROT_DELAY_DEF_S;
	if (codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_PARROT_CFG, (uint8_t *)&raw, (int)sizeof(raw)) && (raw.version == PARROT_CFG_VERSION))
	{
		s_enabled = ((raw.flags & 0x01U) != 0U);
		s_delayS = ((raw.delayS <= PARROT_DELAY_MAX_S) ? raw.delayS : PARROT_DELAY_DEF_S);
	}
#if defined(SFR_ENABLED) && defined(STM32F405xx)
	if (s_enabled && settingsIsOptionBitSet(BIT_SFR_ENABLED))
	{
		s_enabled = false;   /* разом не працюють; меню так не зберігає, але якщо обидва -- лишається SFR (зберігся раніше за Parrot) */
	}
#endif
	s_state = PARROT_ST_IDLE;
	s_hearing = false;
	s_lastWrite = parrotWriteIdx();
	s_feedActive = false;
}

PARROT_FAR bool parrotIsEnabled(void)
{
	return s_enabled;
}

PARROT_FAR uint8_t parrotDelayS(void)
{
	return s_delayS;
}

PARROT_FAR bool parrotSave(bool enabled, uint8_t delayS)
{
	parrotOnFlash_t raw;

	if (delayS > PARROT_DELAY_MAX_S)
	{
		delayS = PARROT_DELAY_DEF_S;
	}
	if ((enabled == s_enabled) && (delayS == s_delayS))
	{
		return true;
	}
	raw.version = PARROT_CFG_VERSION;
	raw.flags = (enabled ? 0x01U : 0x00U);
	raw.delayS = delayS;
	raw.reserved = 0U;
	(void)dmrAesEnsureCustomDataRegion();   /* без магії «OpenGD77» запис не відбудеться (як «Тон-відгук») */
	if (codeplugSetOpenGD77CustomData(CODEPLUG_CUSTOM_DATA_TYPE_PARROT_CFG, (uint8_t *)&raw, (int)sizeof(raw)) == false)
	{
		return false;
	}
	if ((enabled == false) && s_enabled)
	{
		parrotAbort();
	}
	s_enabled = enabled;
	s_delayS = delayS;
	return true;
}

/* Спільні для DMR і YSF умови повтору: як для PTT («лише прийом», «Заборона TX», межі, блокування RCTL) + лише симплекс (RX = TX),
 * не в Hotspot, не під час сканування, не з «Подвійним прийомом», «Запис RX» увімкнено й кільце не позичене. */
PARROT_FAR static bool parrotCommonOk(void)
{
	if ((currentChannelData == NULL) || (currentChannelData->txFreq == 0U) || (currentChannelData->rxFreq != currentChannelData->txFreq))
	{
		return false;
	}
	if ((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY) != 0) || settingsIsOptionBitSet(BIT_TX_INHIBIT))
	{
		return false;
	}
	if ((nonVolatileSettings.txFreqLimited != BAND_LIMITS_NONE) && (trxCheckFrequencyInAmateurBand(currentChannelData->txFreq) == false))
	{
		return false;
	}
	if ((settingsUsbMode == USB_MODE_HOTSPOT) || uiDataGlobal.Scan.active || uiDataGlobal.Scan.toneActive)
	{
		return false;
	}
#if defined(DUAL_CHANNEL_ENABLED)
	if (dcIsEnabled())
	{
		return false;
	}
#endif
#if defined(ENABLE_DMR_DATA) && defined(ENABLE_AES)
	if (dmrRctlIsInhibited())
	{
		return false;
	}
#endif
	if (callReplayIsRecordingEnabled() == false)
	{
		return false;
	}
#if defined(ENABLE_APRS_RX)
	if (callReplayIsBorrowed())
	{
		return false;
	}
#endif
	return true;
}

/* Канал дозволяє повтор DMR: цифровий канал DMR (не YSF -- там свій повтор у ysf_modem.c) + спільні умови + не AES. */
PARROT_FAR static bool parrotChannelOk(void)
{
	if ((trxGetMode() != RADIO_MODE_DIGITAL) || (currentChannelData == NULL) || (currentChannelData->chMode != RADIO_MODE_DIGITAL))
	{
		return false;
	}
#if defined(YSF_ENABLED)
	if (ysfIsCurrent())
	{
		return false;   /* канал YSF теж цифровий, але DMR-повтор ключував би DMR; YSF повторює ysf_modem.c */
	}
#endif
#if defined(ENABLE_AES)
	/* AES-канал (є TX-ключ, замок у шапці): повтор подає записані блоки повз шифрування, а заголовок оголосив би шифрований виклик --
	 * не повторюємо (dmrAesTxActive() тут не годиться: він стає 1 лише під час передачі). */
	if (uiChannelHasAesEnabled() != 0)
	{
		return false;
	}
#endif
	return parrotCommonOk();
}

#if defined(YSF_ENABLED)
/* YSF: канал YSF і спільні умови (рахує головний цикл, ysf_modem.c лише читає готове) */
static volatile bool s_ysfGateOk;
static volatile bool s_ysfTxNow;

PARROT_FAR static bool parrotYsfChannelOk(void)
{
	return (trxGetMode() == RADIO_MODE_DIGITAL) && ysfIsCurrent() && parrotCommonOk();
}

bool parrotYsfGateOk(void)
{
	return s_enabled && s_ysfGateOk;
}

bool parrotYsfTxAllowedNow(void)
{
	return s_enabled && s_ysfGateOk && s_ysfTxNow;
}
#endif

/* Можна ключуватись саме зараз: канал, екран каналу/VFO, ефір вільний, ніхто інший не передає, «Переслухати» не грає. */
PARROT_FAR static bool parrotTxAllowedNow(void)
{
	int m = menuSystemGetCurrentMenuNumber();

	if ((m != UI_CHANNEL_MODE) && (m != UI_VFO_MODE))
	{
		return false;
	}
	if (s_gateOk == false)
	{
		return false;
	}
	if (trxTransmissionEnabled || trxIsTransmitting || trxCarrierDetected(RADIO_DEVICE_PRIMARY) || aprsBeaconingIsTransmitting() || callReplayIsPlaying())
	{
		return false;
	}
#if defined(ENABLE_DMR_DATA)
	if (dmrDataTxActive())
	{
		return false;
	}
#endif
	return true;
}

PARROT_FAR static void parrotForgetCall(void)
{
	s_hearing = false;
	s_groups = 0U;
	s_lastWrite = parrotWriteIdx();
	s_state = PARROT_ST_IDLE;
}

PARROT_FAR static void parrotTxStart(void)
{
	uint32_t maxGroups = s_groups;

	/* Межа тривалості: не довше TOT каналу (tot x 15 с, 0 -- без межі) */
	if (currentChannelData->tot != 0U)
	{
		uint32_t totGroups = ((uint32_t)currentChannelData->tot * 15000U) / 60U;

		if (totGroups < maxGroups)
		{
			maxGroups = totGroups;
		}
	}

	s_savedTgOrPc = trxTalkGroupOrPcId;
	if (((s_rxTgOrPc >> 24) == PC_CALL_FLAG) && (s_rxSrc != 0U))
	{
		trxTalkGroupOrPcId = ((uint32_t)PC_CALL_FLAG << 24) | (s_rxSrc & 0x00FFFFFFU);   /* приватний виклик -- приватна відповідь тому, хто говорив */
	}
	else if (((s_rxTgOrPc >> 24) != PC_CALL_FLAG) && ((s_rxTgOrPc & 0x00FFFFFFU) != 0U))
	{
		trxTalkGroupOrPcId = (s_rxTgOrPc & 0x00FFFFFFU);                                /* груповий -- той самий TG */
	}
	/* інакше адреси виклику не прочитали (пізній вхід без LC) -- контакт каналу, як при PTT */

	s_feedPhys = s_startPhys;
	s_feedLeft = (uint16_t)maxGroups;
	s_feedSub = 0U;
	s_fedAll = false;
	s_feedActive = true;
	s_txFreq = currentChannelData->txFreq;

	LedWrite(LED_GREEN, 0);
	LedWrite(LED_RED, 1);
	HRC6000ForceDMRIdleForTx();   /* чистий старт (як монітор RCTL і дані-TX) */
	trxSetTX();                   /* звичайна передача: ЦАП потужності, PA, як при PTT */
	s_state = PARROT_ST_TX;
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
}

/* Кінець повтору. hard -- PTT оператора: обірвати одразу (як monitorStop), інакше -- м'який кінець з термінатором (DRAIN). */
PARROT_FAR static void parrotTxStop(bool hard)
{
	s_feedActive = false;
	if (hard)
	{
		trxDisableTransmission();
		trxTransmissionEnabled = false;
		trxTalkGroupOrPcId = s_savedTgOrPc;
		LedWrite(LED_RED, 0);
		HRC6000ResetTimeSlotDetection();
		HRC6000ClearActiveDMRID();
		parrotForgetCall();
	}
	else
	{
		trxTransmissionEnabled = false;   /* HR-C6000 дошле пакет і термінатор */
		s_state = PARROT_ST_DRAIN;
		s_t = ticksGetMillis();
	}
}

PARROT_FAR void parrotAbort(void)
{
#if defined(YSF_ENABLED)
	ysfModemParrotAbort();
#endif
	if ((s_state == PARROT_ST_TX) || (s_state == PARROT_ST_DRAIN))
	{
		parrotTxStop(true);
	}
	else
	{
		parrotForgetCall();
	}
}

PARROT_FAR bool parrotShowLabel(void)
{
#if defined(YSF_ENABLED)
	if (s_enabled && s_ysfGateOk)
	{
		return true;
	}
#endif
	return s_enabled && s_gateOk;
}

PARROT_FAR bool parrotIsTransmitting(void)
{
#if defined(YSF_ENABLED)
	if (ysfModemParrotIsTransmitting())
	{
		return true;
	}
#endif
	return (s_state == PARROT_ST_TX) || (s_state == PARROT_ST_DRAIN);
}

PARROT_FAR bool parrotTxFeedActive(void)
{
	return s_feedActive;
}

/* Задача HR-C6000: замість codecEncodeBlock(). Темп той самий: два 10-мс буфери мікрофона на один 9-байтовий блок. */
PARROT_FAR void parrotTxNextBlock(uint8_t *out9)
{
	const uint8_t *g;
	bool overStart;

	soundRetrieveBuffer();
	soundRetrieveBuffer();

	if (s_feedLeft == 0U)
	{
		memcpy(out9, PARROT_SILENCE_BLOCK, 9);
		s_fedAll = true;
		return;
	}
	callReplayRawGroupAt(s_feedPhys, &g, &overStart);
	memcpy(out9, g + (9U * s_feedSub), 9);
	if (++s_feedSub == 3U)
	{
		s_feedSub = 0U;
		s_feedPhys = (uint16_t)((s_feedPhys + 1U) % CALL_REPLAY_GROUPS);
		s_feedLeft--;
	}
}

PARROT_FAR void parrotTick(const void *evp)
{
	const uiEvent_t *ev = (const uiEvent_t *)evp;
	uint32_t now = ticksGetMillis();
	bool key = (ev->hasEvent && ((ev->events & (KEY_EVENT | BUTTON_EVENT)) != 0));

	s_gateOk = parrotChannelOk();
#if defined(YSF_ENABLED)
	{
		int m = menuSystemGetCurrentMenuNumber();

		s_ysfGateOk = parrotYsfChannelOk();
		s_ysfTxNow = (((m == UI_CHANNEL_MODE) || (m == UI_VFO_MODE)) && (aprsBeaconingIsTransmitting() == false) && (callReplayIsPlaying() == false)
#if defined(ENABLE_DMR_DATA)
				&& (dmrDataTxActive() == false)
#endif
				);
	}
#endif

	if (s_enabled == false)
	{
		if (s_state != PARROT_ST_IDLE)
		{
			parrotAbort();
		}
		s_lastWrite = parrotWriteIdx();
		return;
	}

	switch (s_state)
	{
		case PARROT_ST_IDLE:
		case PARROT_ST_DELAY:
		{
			uint16_t w = parrotWriteIdx();
			uint16_t delta = (uint16_t)((w + CALL_REPLAY_GROUPS - s_lastWrite) % CALL_REPLAY_GROUPS);

			if ((delta == 0U) && (callReplayGroupCount() == 0U))
			{
				s_lastWrite = w;   /* кільце спорожнили («Запис RX» вимкнено, APRS) -- нічого записаного */
				s_hearing = false;
				s_state = PARROT_ST_IDLE;
				break;
			}

			if (delta != 0U)
			{
				/* Нові групи: виклик іде (або почався новий -- тоді попередній, що чекав затримку, скасовано) */
				if ((s_hearing == false) || (s_state == PARROT_ST_DELAY))
				{
					s_hearing = true;
					s_startPhys = s_lastWrite;
					s_groups = 0U;
					s_rxTgOrPc = 0U;
					s_rxSrc = 0U;
					s_state = PARROT_ST_IDLE;
				}
				s_groups = (uint16_t)(s_groups + delta);
				if (s_groups >= CALL_REPLAY_GROUPS)
				{
					s_groups = CALL_REPLAY_GROUPS;   /* довший за кільце -- повторимо хвіст */
					s_startPhys = w;
				}
				s_lastWrite = w;
				s_t = now;
				{
					uint32_t tg = HRC6000GetReceivedTgOrPcId();
					uint32_t src = HRC6000GetReceivedSrcId();

					if (src != 0U)
					{
						s_rxTgOrPc = tg;
						s_rxSrc = src;
					}
				}
				break;
			}

			if (s_state == PARROT_ST_IDLE)
			{
				if (s_hearing && ((now - s_t) > PARROT_OVER_GAP_MS))
				{
					if (trxCarrierDetected(RADIO_DEVICE_PRIMARY))
					{
						s_t = now;   /* несуча ще є (кадри не пишуться: AES, помилки) -- ще не кінець */
					}
					else if ((s_groups == 0U) || (s_gateOk == false))
					{
						parrotForgetCall();
					}
					else
					{
						s_hearing = false;
						s_state = PARROT_ST_DELAY;
						s_t = now;
					}
				}
			}
			else   /* DELAY */
			{
				if (key || (s_gateOk == false) || trxCarrierDetected(RADIO_DEVICE_PRIMARY))
				{
					parrotForgetCall();   /* клавіша, зміна каналу, нова несуча -- цикл скасовано */
				}
				else if ((now - s_t) >= ((uint32_t)s_delayS * 1000U))
				{
					if (parrotTxAllowedNow())
					{
						parrotTxStart();
					}
					else if ((now - s_t) > (((uint32_t)s_delayS * 1000U) + 3000U))
					{
						parrotForgetCall();   /* 3 с після затримки так і не можна -- не повторюємо */
					}
				}
			}
			break;
		}

		case PARROT_ST_TX:
			if (key || (currentChannelData->txFreq != s_txFreq) || (s_gateOk == false))
			{
				parrotTxStop(false);   /* клавіша, канал змінено -- м'який кінець */
			}
			else if (s_fedAll)
			{
				parrotTxStop(false);
			}
			break;

		case PARROT_ST_DRAIN:
			if ((trxIsTransmitting == false) || ((now - s_t) > 2000U))
			{
				if (trxIsTransmitting)
				{
					trxDisableTransmission();   /* аварійно: HR-C6000 не закінчив за 2 с */
				}
				trxTalkGroupOrPcId = s_savedTgOrPc;
				LedWrite(LED_RED, 0);
				HRC6000ClearIsWakingState();
				parrotForgetCall();
				{
					int m = menuSystemGetCurrentMenuNumber();

					if ((m == UI_CHANNEL_MODE) || (m == UI_VFO_MODE))
					{
						uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
					}
				}
			}
			break;
	}
}

#endif // PARROT_ENABLED
