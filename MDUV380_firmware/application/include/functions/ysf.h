/*
 * YSF (C4FM, Yaesu System Fusion), режим DN -- етап 1 (форк, 2026-12-24).
 *
 * Канал YSF -- це цифровий канал кодплага (chMode -- RADIO_MODE_DIGITAL) з прапорцем CHANNEL_FLAG_YSF
 * (LibreDMR_flag1, біт 0x02). Поля DMR на такому каналі не діють; DG-ID лежать у полі contact:
 * молодший байт -- DG-ID передачі, старший -- DG-ID прийому (0 -- приймати всі). Старі прошивки бачать такий канал як DMR.
 *
 * Тут -- лише те, що потрібно інтерфейсу: чи канал YSF, DG-ID і стан прийому (хто зараз говорить).
 */
#ifndef _OPENTYT_YSF_H_
#define _OPENTYT_YSF_H_

#include <stdint.h>
#include <stdbool.h>
#include "functions/codeplug.h"

#if defined(YSF_ENABLED)

#define YSF_DGID_MAX        99
#define YSF_CALL_LEN        10

// Тип даних із FICH (ті самі значення, що й у ysf_frame.h; однакові макроси можна визначати двічі)
#define YSF_DT_VD1          0           // V/D mode 1 (голос + дані, половинна швидкість)
#define YSF_DT_DATA         1           // Data FR
#define YSF_DT_VD2          2           // V/D mode 2 = DN
#define YSF_DT_VW           3           // Voice FR = VW

typedef struct
{
	bool     active;                    // зараз чути виклик YSF
	char     call[YSF_CALL_LEN + 1];    // позивний абонента (з заголовка або DCH), без пробілів у кінці
	uint8_t  dgid;                      // DG-ID із FICH
	uint8_t  dt;                        // YSF_DT_*
	bool     lateEntry;                 // заголовок пропущено, позивний -- з DCH
	uint32_t startMs;
	bool     posValid;                  // у цьому виклику прийнято позицію абонента (дані DN з GPS)
	float    lat, lon;                  // градуси, північ / схід -- плюс
} ysfCall_t;

bool        ysfChannelIs(const CodeplugChannel_t *ch);
void        ysfRxSetPos(float lat, float lon);   // позиція абонента з даних виклику DN
void        ysfChannelSet(CodeplugChannel_t *ch, bool on);
uint8_t     ysfChannelDgTx(const CodeplugChannel_t *ch);
uint8_t     ysfChannelDgRx(const CodeplugChannel_t *ch);
void        ysfChannelSetDgTx(CodeplugChannel_t *ch, uint8_t dg);
void        ysfChannelSetDgRx(CodeplugChannel_t *ch, uint8_t dg);
bool        ysfChannelVw(const CodeplugChannel_t *ch);         /* передача VW (повна швидкість), інакше DN; без YSF_VW_ENABLED -- завжди false */
void        ysfChannelSetVw(CodeplugChannel_t *ch, bool vw);
#if defined(YSF_AMS_ENABLED)
/* AMS (2026-12-26): на YSF-каналі чути й звичайний FM. Типово увімкнено; біт 15 contact -- «AMS вимкнено» (DG-ID прийому
 * 0..99 займає біти 8..14). Стара прошивка бачить такий байт як DG-ID > 99 і бере «усі». */
bool        ysfChannelAms(const CodeplugChannel_t *ch);
void        ysfChannelSetAms(CodeplugChannel_t *ch, bool on);
bool        ysfAmsFmOpen(void);                     /* зараз грає FM (рушій прийому), для екрана */
void        ysfAmsFmSet(bool open);
#endif
void        ysfModeStep(bool vfo, int dir);   /* FM -> DMR -> YSF по колу на поточному каналі/VFO (плитка «Режим», SK2 + *) */

bool        ysfIsCurrent(void);         // поточний канал / VFO -- YSF
void        ysfDetectSet(bool on);      // спектр слухає сигнал: модем YSF -- лише розпізнавання (DMR / YSF / FM), без передачі, DG-ID -- усі, AMS
bool        ysfDetectOn(void);
void        ysfSweepSet(bool on);       // спектр оглядає: модем YSF не тримає чип навіть на VFO YSF (огляд перебудовує приймач кожні кілька мс)
bool        ysfSweepOn(void);
const ysfCall_t *ysfRxCall(void);       // стан прийому (active == false -- тиша)
const char *ysfDtName(uint8_t dt);      // «DN» (V/D 1 і 2), «VW», «Data»
const char *ysfMyCall(void);            // свій позивний (назва рації в кодплагу, як для APRS); "" -- не задано
void        ysfMyCallReload(void);

void        ysfRxSetCall(const char *call, uint8_t dgid, uint8_t dt, bool lateEntry);   // рушій прийому (і віртуальна рація)
void        ysfRxEndCall(void);
#if defined(YSF_GM_ENABLED)
/* Свій маяк Group Monitor: rxGroupList каналу YSF (список прийому DMR там не потрібен; при зміні режиму на YSF -- 0, тобто вимк) */
bool        ysfChannelGm(const CodeplugChannel_t *ch);
void        ysfChannelSetGm(CodeplugChannel_t *ch, bool on);
void        ysfGmHeard(const char *call, uint8_t dgid, bool hasPos, float lat, float lon);   /* маяк Group Monitor -> «Останні абоненти» */
#endif

#endif
#endif
