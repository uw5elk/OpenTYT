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
#if defined(YSF_DIAG)
bool ysfModemDiagText(char *buf, int len);   // лічильники звуку прийому за останній виклик (діагностична збірка)
#endif
#endif

#endif
