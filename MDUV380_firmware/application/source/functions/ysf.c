/*
 * YSF етап 1: канал YSF у кодплагу, DG-ID і стан прийому для інтерфейсу. Опис -- у ysf.h.
 */
#include "functions/ysf.h"

#if defined(YSF_ENABLED)
#include <string.h>
#include "functions/ticks.h"
#include "functions/settings.h"
#include "functions/trx.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/menuSystem.h"   // режим по колу: перечитати канал/VFO
#include "applicationMain.h"               // headerRowIsDirty   // «Останні абоненти»: записи YSF

static ysfCall_t s_call;
static bool s_sweep;   /* спектр оглядає (ysfSweepSet) */
static char      s_myCall[YSF_CALL_LEN + 1];
static bool      s_myCallRead;

void ysfMyCallReload(void)
{
	char buf[17];
	int n = 0;

	memset(buf, 0, sizeof(buf));
	codeplugGetRadioName(buf);
	while ((n < YSF_CALL_LEN) && buf[n] && (buf[n] != ' ') && (buf[n] != (char)0xFF))
	{
		s_myCall[n] = buf[n];
		n++;
	}
	s_myCall[n] = 0;
	s_myCallRead = true;
}

const char *ysfMyCall(void)
{
	if (s_myCallRead == false)
	{
		ysfMyCallReload();
	}
	return s_myCall;
}

bool ysfChannelIs(const CodeplugChannel_t *ch)
{
	return ((ch != NULL) && (ch->chMode == RADIO_MODE_DIGITAL) && ((ch->LibreDMR_flag1 & CODEPLUG_CHANNEL_LIBREDMR_FLAG1_YSF) != 0));
}

void ysfChannelSet(CodeplugChannel_t *ch, bool on)
{
	if (on)
	{
		ch->chMode = RADIO_MODE_DIGITAL;
		ch->LibreDMR_flag1 |= CODEPLUG_CHANNEL_LIBREDMR_FLAG1_YSF;
		ch->contact = 0;          // DG-ID 0/0
		ch->rxGroupList = 0;
	}
	else if (ch->LibreDMR_flag1 & CODEPLUG_CHANNEL_LIBREDMR_FLAG1_YSF)
	{
		ch->LibreDMR_flag1 &= (uint8_t)~CODEPLUG_CHANNEL_LIBREDMR_FLAG1_YSF;
		ch->contact = 0;          // DG-ID не має стати контактом DMR
	}
}

#if defined(YSF_VW_ENABLED)
/* VW: голос передачі -- біт 7 молодшого байта contact (DG-ID передачі 0..99 займає біти 0..6). Стара прошивка бачить
 * такий байт як DG-ID > 99 і бере 0 -- канал там просто передає DN з DG-ID 0. */
#define YSF_CH_VW_BIT 0x0080U
#define YSF_CH_DG_TX_MASK 0x007FU
#else
#define YSF_CH_VW_BIT 0x0000U
#define YSF_CH_DG_TX_MASK 0x00FFU
#endif

bool ysfChannelVw(const CodeplugChannel_t *ch)
{
	return ((ch != NULL) && ((ch->contact & YSF_CH_VW_BIT) != 0U));
}

void ysfChannelSetVw(CodeplugChannel_t *ch, bool vw)
{
	ch->contact = (uint16_t)(vw ? (ch->contact | YSF_CH_VW_BIT) : (ch->contact & (uint16_t)~YSF_CH_VW_BIT));
}

uint8_t ysfChannelDgTx(const CodeplugChannel_t *ch)
{
	uint8_t v = (uint8_t)(ch->contact & YSF_CH_DG_TX_MASK);

	return ((v <= YSF_DGID_MAX) ? v : 0U);
}

#if defined(YSF_AMS_ENABLED)
#define YSF_CH_AMS_OFF_BIT 0x8000U
#define YSF_CH_DG_RX_MASK  0x7FU
#else
#define YSF_CH_AMS_OFF_BIT 0x0000U
#define YSF_CH_DG_RX_MASK  0xFFU
#endif

uint8_t ysfChannelDgRx(const CodeplugChannel_t *ch)
{
	uint8_t v = (uint8_t)((ch->contact >> 8) & YSF_CH_DG_RX_MASK);

	return ((v <= YSF_DGID_MAX) ? v : 0U);
}

void ysfChannelSetDgTx(CodeplugChannel_t *ch, uint8_t dg)
{
	ch->contact = (uint16_t)((ch->contact & (0xFF00U | YSF_CH_VW_BIT)) | ((dg <= YSF_DGID_MAX) ? dg : 0U));
}

void ysfChannelSetDgRx(CodeplugChannel_t *ch, uint8_t dg)
{
	ch->contact = (uint16_t)((ch->contact & (0x00FFU | YSF_CH_AMS_OFF_BIT)) | ((uint16_t)((dg <= YSF_DGID_MAX) ? dg : 0U) << 8));
}

#if defined(YSF_AMS_ENABLED)
static bool s_amsFm;

bool ysfChannelAms(const CodeplugChannel_t *ch)
{
	return ((ch != NULL) && ((ch->contact & YSF_CH_AMS_OFF_BIT) == 0U));
}

#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text")))   /* рідко: код за кодеком */
#endif
void ysfChannelSetAms(CodeplugChannel_t *ch, bool on)
{
	ch->contact = (uint16_t)(on ? (ch->contact & (uint16_t)~YSF_CH_AMS_OFF_BIT) : (ch->contact | YSF_CH_AMS_OFF_BIT));
}

bool ysfAmsFmOpen(void)
{
	return s_amsFm;
}

#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text")))   /* рідко: код за кодеком */
#endif
void ysfAmsFmSet(bool open)
{
	if (s_amsFm != open)
	{
		s_amsFm = open;
		if (s_sweep == false)
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;   /* екран -- одразу */
		}
		headerRowIsDirty = true;
	}
}
#endif

/* Швидке перемикання режиму (плитка «Режим» і SK2 + *, 2026-12-25): FM -> DMR -> YSF по колу (dir < 0 -- назад). Як і досі SK2 + *,
 * зміна діє до переходу на інший канал і в кодплаг не пишеться; у VFO лишається у VFO. TG/список прийому DMR і DG-ID YSF живуть
 * в одних полях каналу (contact, rxGroupList) -- тож те, що втрачається при переході, пам'ятаємо, доки не зміниться канал. */
static struct
{
	int16_t  key;                 /* номер каналу; VFO -- -1 - номер VFO; -32768 -- нічого не збережено */
	uint8_t  haveDmr, haveYsf, haveFm;
	uint16_t dmrContact, ysfContact;
	uint8_t  dmrRxGroup;
	uint8_t  fmWide;              /* смуга FM цього каналу, коли з FM пішли (повернення -- та сама) */
} s_modeKeep = { -32768, 0, 0, 0, 0, 0, 0, 0 };

#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text")))   /* рідко: код за кодеком */
#endif
void ysfModeStep(bool vfo, int dir)
{
	CodeplugChannel_t *ch = currentChannelData;
	int16_t key = (int16_t)(vfo ? (-1 - (int)nonVolatileSettings.currentVFONumber) : uiDataGlobal.currentSelectedChannelNumber);
	int now = (ch->chMode != RADIO_MODE_DIGITAL) ? 0 : (ysfChannelIs(ch) ? 2 : 1);
	int next = (now + ((dir < 0) ? 2 : 1)) % 3;

	if (s_modeKeep.key != key)
	{
		s_modeKeep.key = key;
		s_modeKeep.haveDmr = s_modeKeep.haveYsf = s_modeKeep.haveFm = 0;
	}
	if (now == 1)
	{
		s_modeKeep.dmrContact = ch->contact;
		s_modeKeep.dmrRxGroup = ch->rxGroupList;
		s_modeKeep.haveDmr = 1;
	}
	else if (now == 2)
	{
		s_modeKeep.ysfContact = ch->contact;
		s_modeKeep.haveYsf = 1;
	}
	if (now == 0)
	{
		s_modeKeep.fmWide = (codeplugChannelGetFlag(ch, CHANNEL_FLAG_BW_25K) != 0) ? 1U : 0U;
		s_modeKeep.haveFm = 1;
		codeplugChannelSetFlag(ch, CHANNEL_FLAG_BW_25K, 0);   /* як у налаштуваннях каналу: FM -> цифра */
	}

	if (next == 0)
	{
		ysfChannelSet(ch, false);
		ch->chMode = RADIO_MODE_ANALOG;
		/* Смуга FM (його прохання 2026-12-26: «типово FM, а не FMN»): канал, що був FM, -- як був; цифровий канал -- 25 кГц (FM) */
		codeplugChannelSetFlag(ch, CHANNEL_FLAG_BW_25K, (s_modeKeep.haveFm ? s_modeKeep.fmWide : 1U));
		if (s_modeKeep.haveDmr)
		{
			ch->contact = s_modeKeep.dmrContact;   /* FM їх не читає, але канал знову стане DMR як був */
			ch->rxGroupList = s_modeKeep.dmrRxGroup;
		}
	}
	else if (next == 1)
	{
		ysfChannelSet(ch, false);
		ch->chMode = RADIO_MODE_DIGITAL;
		if (s_modeKeep.haveDmr)
		{
			ch->contact = s_modeKeep.dmrContact;
			ch->rxGroupList = s_modeKeep.dmrRxGroup;
		}
		else if (now == 2)
		{
			ch->contact = 0;          /* з YSF: contact був DG-ID, не контакт */
			ch->rxGroupList = 0;
		}
	}
	else
	{
		ysfChannelSet(ch, true);
		if (s_modeKeep.haveYsf)
		{
			ch->contact = s_modeKeep.ysfContact;
		}
	}

	uiDataGlobal.VoicePrompts.inhibitInitial = true;
	if (vfo)
	{
		uiVFOModeLoadChannelData(true);
	}
	else
	{
		uiChannelModeLoadChannelData(true, false);
	}
	uiDataGlobal.VoicePrompts.inhibitInitial = false;
	if (next == 0)
	{
		trxSetModeAndBandwidth(RADIO_MODE_ANALOG, (codeplugChannelGetFlag(ch, CHANNEL_FLAG_BW_25K) != 0));
		trxSetRxCSS(RADIO_DEVICE_PRIMARY, ch->rxTone);
	}
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
	headerRowIsDirty = true;
}

bool ysfIsCurrent(void)
{
	return ysfChannelIs(currentChannelData);
}

/* Спектр, автовизначення мод (2026-12-26): поки спектр слухає сигнал, модем YSF працює на прийом незалежно від VFO -- щоб розпізнати моду. */
static bool s_detect;

#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text"), noinline))
#endif
void ysfDetectSet(bool on)
{
	s_detect = on;
}

#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text"), noinline))
#endif
bool ysfDetectOn(void)
{
	return s_detect;
}

/* Спектр на VFO YSF (аналіз 2026-12-27): поки огляд перебудовує приймач, модем щоразу починав прийом з нуля (enterRx на кожну
 * частоту) і забирав задачу HR-C6000. Тепер на час спектра модем вимкнено; слухає він лише на зупинці (ysfDetectSet). */

#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text"), noinline))
#endif
void ysfSweepSet(bool on)
{
	s_sweep = on;
}

#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text"), noinline))
#endif
bool ysfSweepOn(void)
{
	return s_sweep;
}

const ysfCall_t *ysfRxCall(void)
{
	return &s_call;
}

const char *ysfDtName(uint8_t dt)
{
	switch (dt)
	{
		case YSF_DT_VD2:
			return "DN";
		case YSF_DT_VW:
			return "VW";
		case YSF_DT_VD1:
			return "DN";   /* V/D mode 1: Yaesu теж пишуть «DN» (його вибір 2026-12-26) */
		default:
			return "Data";
	}
}

void ysfRxSetCall(const char *call, uint8_t dgid, uint8_t dt, bool lateEntry)
{
	int n = 0;
	bool wasActive = s_call.active;
	char prev[YSF_CALL_LEN + 1];

	memcpy(prev, s_call.call, sizeof(prev));

	while ((n < YSF_CALL_LEN) && call[n] && (call[n] != ' '))
	{
		s_call.call[n] = call[n];
		n++;
	}
	s_call.call[n] = 0;
	s_call.dgid = dgid;
	if ((wasActive == false) || (s_call.dt != dt))
	{
		headerRowIsDirty = true;   /* фішка режиму в шапці: DN / VW абонента -- одразу */
	}
	s_call.dt = dt;
	s_call.lateEntry = lateEntry;
	if (s_call.active == false)
	{
		s_call.startMs = ticksGetMillis();
		s_call.posValid = false;   /* позиція -- лише з цього виклику */
	}
	s_call.active = true;
	if ((s_call.call[0] != 0) && ((wasActive == false) || (strcmp(prev, s_call.call) != 0) || (s_call.dgid != dgid)))
	{
		lastHeardAddYsf(s_call.call, dgid);   /* «Останні абоненти» і «Ост. абонент» на екрані */
	}
	if (s_sweep == false)
	{
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;   // екран «Ефір» перемалює рядки абонента
	}
	/* спектр (wx12d, фото з рації: ~100 повних перемальовувань за виклик YSF -- миготіння): позивний і DG-ID малює рядок відомостей,
	 * мода -- шапка; увесь екран не перемальовуємо */
}

void ysfRxSetPos(float lat, float lon)
{
	if (s_call.active && ((s_call.posValid == false) || (s_call.lat != lat) || (s_call.lon != lon)))
	{
		s_call.lat = lat;
		s_call.lon = lon;
		s_call.posValid = true;
		lastHeardSetYsfPos(s_call.call, (double)lat, (double)lon);
		if (s_sweep == false)
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
		}
	}
}

#if defined(YSF_GM_ENABLED)
bool ysfChannelGm(const CodeplugChannel_t *ch)
{
	return ((ch != NULL) && ((ch->rxGroupList & 0x01U) != 0U));
}

#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text")))   /* рідко: код за кодеком */
#endif
void ysfChannelSetGm(CodeplugChannel_t *ch, bool on)
{
	ch->rxGroupList = (uint8_t)(on ? 1U : 0U);
}

/* Маяк Group Monitor: учасник групи поруч. Лише «Останні абоненти» (позивний, «GM DG-ID n», відстань), без екрана виклику. */
#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text")))   /* рідко: код за кодеком */
#endif
void ysfGmHeard(const char *call, uint8_t dgid, bool hasPos, float lat, float lon)
{
	if ((call == NULL) || (call[0] == 0))
	{
		return;
	}
	lastHeardAddYsfGm(call, dgid);
	if (hasPos)
	{
		lastHeardSetYsfPos(call, (double)lat, (double)lon);
	}
}
#endif

void ysfRxEndCall(void)
{
	if (s_call.active)
	{
		s_call.active = false;
		if (s_sweep == false)
		{
			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
		}
		headerRowIsDirty = true;
	}
}
#endif
