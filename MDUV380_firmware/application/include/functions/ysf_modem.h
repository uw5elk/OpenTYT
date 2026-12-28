/*
 * ysf_modem.h -- YSF (C4FM) DN: прийом і передача з голосом на HR-C6000 (етап 1, 2026-12-24, YSF_ENABLED).
 *
 * Поки поточний канал (або VFO) -- YSF, задача HR-C6000 замість DMR-тіку кличе ysfModemTaskTick(), а три обробники
 * переривань HR-C6000 спершу питають ysfModem*: true -- переривання наше, DMR-обробник не працює.
 * Прийом: FM-копія дискримінатора (8 кГц) -> ysf_demod.c -> кадри -> ysf_frame.c -> голос AMBE+2 у кодек DMR.
 * Передача: physical layer HR-C6000, кадри будує задача з голосу мікрофона (codecEncodeBlock -> 49 параметрів).
 * Перевірено на залізі в етапі 0 (ysf_probe.c); тут -- той самий низ, але з голосом і без USB.
 */
#ifndef _OPENTYT_YSF_MODEM_H_
#define _OPENTYT_YSF_MODEM_H_

#include <stdint.h>
#include <stdbool.h>

#if defined(YSF_ENABLED)
bool ysfModemIsrSys(void);
bool ysfModemIsrTimeslot(void);
bool ysfModemIsrRfTx(void);
bool ysfModemTaskTick(void);     // true -- канал YSF, DMR-тік не кличемо
void ysfModemLightTick(void);   /* головний цикл: прийом YSF будить підсвітку */
bool ysfModemRxBusy(void);
enum { YSF_DET_NONE = 0, YSF_DET_FM, YSF_DET_DMR, YSF_DET_YSF };   /* ті самі числа, що SWEEP_HEARD_* у menuSystem.h */
bool ysfModemHolding(void);
#if defined(SWEEP_DIAG)
void ysfModemDiag(char *b, unsigned n);   // діагностика спектра (пробна збірка)
#endif
uint16_t ysfModemToneHz10(void);   /* спектр: тон CTCSS сигналу, Гц x 10 (0 -- не знайдено) */   /* спектр: модем ще тримає чип (після ysfDetectSet(false) -- до звільнення) */
uint8_t ysfModemDetect(uint8_t *dt);   /* спектр (ysfDetectOn): яку моду чути; dt -- YSF_DT_* для YSF_DET_YSF */       // іде прийом виклику YSF або догравання звуку (світлодіод тримає модем)
bool ysfModemIsActive(void);     // чип зараз у режимі YSF (кодек і буфер кодера позичено)
void ysfModemParrotAbort(void);  // Parrot: PTT оператора -- скасувати очікування або доробити повтор
bool ysfModemParrotIsTransmitting(void);   // Parrot: іде передача повтору YSF
#if defined(WIRESX_ENABLED)
#include "functions/ysf_wiresx.h"
/* WIRES-X: стан запиту */
enum { YSF_WX_IDLE = 0, YSF_WX_QUEUED, YSF_WX_SENDING, YSF_WX_WAITING, YSF_WX_DONE, YSF_WX_TIMEOUT, YSF_WX_BUSY, YSF_WX_BAD };
bool ysfModemWxRequest(wxCmd_t cmd, const char *arg, uint16_t start);   // покласти запит; false -- попередній ще йде
uint8_t ysfModemWxState(void);
const wxReply_t *ysfModemWxReply(void);   // відповідь при YSF_WX_DONE (інакше NULL); скопіювати одразу -- буфер прийому
uint16_t ysfModemWxFrames(void);          // кадрів відповіді вже прийнято (для довгого списку)
void ysfModemWxCancel(void);              // скасувати очікування (передачу, що йде, доробить)
wxReply_t *ysfModemWxBuf(void);
#if defined(YSF_GM_ENABLED)
void ysfModemGmBeacon(bool on);           // екран Group Monitor відкрито: свій маяк кожні 30 с (закрито -- не передавати)
int16_t ysfModemGmNextS(void);
void ysfModemGmBeaconNow(void);           // маяк одразу (зелена на екрані GM)            // секунд до маяка; -1 -- маяк вимкнено або нема позивного
#endif           // буфер розібраної відповіді: екран тримає в ньому список кімнат (і обране / останні); NULL -- прийом перезапущено або йде збирання
#endif
#if defined(YSF_VW_ENABLED) && defined(ENABLE_CALL_REPLAY)
/* «Переслухати»: група VW з кільця (два кадри IMBE) -> буфери звуку; тиша 60 мс; кінець (повернути буфер декодеру AMBE) */
void ysfVwReplayGroup(const uint8_t *g);
void ysfVwReplaySilence(void);
void ysfVwReplayEnd(void);
bool ysfVwReplayActive(void);
#endif
#if defined(HOTSPOT_YSF_ENABLED)
/* Hotspot YSF (2026-12-28): модем YSF працює для MMDVMHost / Pi-Star замість каналу. Режим: 0 -- вимкнено (DMR-хотспот як був),
 * 1 -- лише YSF, 2 -- YSF і пошук sync DMR (хотспот сам перемикається на DMR). Черги кадрів -- у буфері DMR-хотспота (поки модем
 * YSF тримає чип, DMR-частина хотспота його не чіпає). Прийом: кадр, що прийшов з ефіру, -- MMDVMHost; передача: кадри мережі. */
enum { YSF_HS_OFF = 0, YSF_HS_YSF, YSF_HS_YSF_DMR };
enum { YSF_HS_ITEM_DATA = 1, YSF_HS_ITEM_LOST };
enum { YSF_HS_DIR_NONE = 0, YSF_HS_DIR_RF, YSF_HS_DIR_NET };
typedef struct
{
	char    call[11];   /* позивний абонента (до 10 знаків), "" -- ще невідомий */
	uint8_t dir;        /* YSF_HS_DIR_*: зараз виклик з рації (у мережу) чи з мережі (в ефір) */
	uint8_t dt;         /* DT кадру: YSF_DT_VD2 / VD1 -- DN, YSF_DT_VOICE_FR -- VW, YSF_DT_DATA_FR -- дані (команди WIRES-X, маяки GM) */
	uint8_t seq;        /* змінюється з кожною зміною -- екран перемальовує */
} ysfHsCall_t;
void ysfModemHotspot(uint8_t mode);
uint8_t ysfModemHotspotMode(void);
bool ysfModemHsTxPut(const uint8_t *frame120);   /* кадр мережі на передачу; false -- черга повна */
uint8_t ysfModemHsTxSpace(void);                 /* скільки кадрів ще вміститься (для GET_STATUS) */
uint8_t ysfModemHsRxGet(uint8_t *frame120);      /* YSF_HS_ITEM_*; 0 -- черга порожня */
bool ysfModemHsTransmitting(void);
bool ysfModemHsDmrHeard(void);                   /* режим 2: на частоті DMR -- віддати чип DMR-хотспоту */
const ysfHsCall_t *ysfModemHsCall(void);
#endif
#if defined(YSF_DIAG)
bool ysfModemDiagText(char *buf, int len);   // лічильники звуку прийому за останній виклик (діагностична збірка)
#endif
#endif

#endif
