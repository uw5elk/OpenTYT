/*
 * «Ефір» -- головний екран каналу й VFO (форк, 2026-12-22..23, EFIR_ENABLED; вибору в меню нема, 2026-12-23).
 *
 * Шапка: кольорові фішки 8x16 (режим, TS, CC / тони, APRS) і годинник. Тіло: номер і назва каналу, великий контакт або частота,
 * рядок TG/тонів, рядок стану (8x16) з фішками конвертів, роумінгу й замка, S-метр, рядок зони (назва, GPS, потужність, заряд).
 * Стоковий код каналу/VFO будує всі рядки як завжди, а uiUtilityDisplayInformation() лише віддає їх сюди (efirCapture)
 * замість малювання; у кінці efirFinish() малює тіло наново. Передача і деталі SK1 -- теж «Ефір».
 * Той самий стиль (2026-12-23): ввід частоти, межі скану і скан VFO (efirSetVfoExtra), «Подвійний прийом» = Dual Watch (efirDwCard),
 * шапка й низ спектра. Стоковий екран лишається лише для шрифту подвійної висоти.
 */
#ifndef _OPENGD77_UIEFIR_H_
#define _OPENGD77_UIEFIR_H_

#include <stdint.h>
#include <stdbool.h>
#include "user_interface/uiUtilities.h"

#if defined(EFIR_ENABLED)

typedef enum
{
	EFIR_SCREEN_CHANNEL = 0,
	EFIR_SCREEN_VFO
} efirScreen_t;

void efirBegin(efirScreen_t screen, bool allowed, bool vfoTxSelected, int txSecs); // на початку UpdateScreen, ДО шапки; txSecs -- секунди екрана TX або -1
bool efirDrawMicLevel(int barWidth);                      // передача: смуга MIC (0..DISPLAY_SIZE_X); true -- намальовано тут, не в шапці
bool efirResume(void);                                    // повторне малювання виклику поза UpdateScreen (той самий екран)
bool efirIsActive(void);                                  // тіло «Ефіру» зараз на екрані (і це поточне меню)
bool efirCapture(const char *str, displayInformation_t line); // з uiUtilityDisplayInformation(): true -- рядок забрано, не малювати
bool efirCaptureText(const char *text);                   // з displayContactTextInfos(): текст абонента
void efirEndFrame(void);                                  // кінець UpdateScreen (у т.ч. без efirFinish)
void efirFinish(bool qso);                                // перед displayRender(): очистити тіло й намалювати «Ефір»
void efirDrawLower(void);                                 // кожні 200 мс: рядок стану і S-метр (з uiUtilityDrawRSSIBarGraph)
#define EFIR_HEADER_H 20   // висота шапки «Ефіру» (кольорові фішки 8x16), тіло -- нижче
bool efirShowPower(void);                                 // потужність змінено: 1,5 с залита в рядку зони; true -- без вікна
bool efirShowSql(void);                                   // SQL змінено: 1,5 с у рядку стану; true -- без вікна
void efirBeaconHeaderTick(void);                          // маяк APRS почався / закінчився -- перемалювати шапку (червона фішка «APRS»)
bool efirShowVolume(void);                                // ручка гучності: смуга на місці S-метра на 1,5 с; true -- показано тут, без картки

// Фішка заряду правим краєм до right і (envelopes) ліворуч від неї конверти непрочитаних: шапка «Подвійного прийому», низ спектра; повертає ліву межу
int16_t efirHeaderRightChips(int16_t right, int16_t y, int16_t h, bool envelopes);

// VFO: ввід частоти, межі скану, скан VFO -- той самий екран «Ефір», інший вміст рядків A..інфо
typedef enum
{
	EFIR_VFO_PLAIN = 0,
	EFIR_VFO_FREQ_ENTRY,      // ввід частоти RX або TX (8 цифр)
	EFIR_VFO_LIMITS_ENTRY,    // ввід меж скану (2 x 6 цифр)
	EFIR_VFO_SCAN             // скан VFO між межами
} efirVfoKind_t;

typedef struct
{
	efirVfoKind_t kind;
	char          digits[13]; // копія uiDataGlobal.FreqEnter.digits ('-' -- ще не введено), з нулем у кінці
	int           index;      // курсор вводу
	bool          txEntry;    // вводять частоту TX
	uint32_t      lo;         // межі скану, 10 Гц
	uint32_t      hi;
	bool          up;         // напрямок скану
	bool          onSignal;   // скан зупинився на сигналі
} efirVfoExtra_t;
void efirSetVfoExtra(const efirVfoExtra_t *x);            // одразу після efirBegin(EFIR_SCREEN_VFO, ...); NULL -- звичайний VFO
bool efirVfoScanChip(themeItem_t *key);                   // шапка: фішка «SCAN» (колір) під час скану VFO

#if defined(DUAL_CHANNEL_ENABLED)
// «Подвійний прийом» (Dual Watch): дві картки під шапкою «Ефіру»
#define EFIR_DW_A_Y        EFIR_HEADER_H                   // 20: картка A (y=20..72)
#define EFIR_DW_CARD_H     53
#define EFIR_DW_SEP_Y      (EFIR_DW_A_Y + EFIR_DW_CARD_H)  // 73: лінія між картками
#define EFIR_DW_B_Y        (EFIR_DW_SEP_Y + 2)             // 75: картка B (y=75..127)
#define EFIR_DW_ROW1_DY    1
#define EFIR_DW_ROW2_DY    18
#define EFIR_DW_ROW3_DY    34
#define EFIR_DW_METER_DY   50
#define EFIR_DW_METER_H    2
#define EFIR_DW_NAME_X     11                              // після стрілки обраної картки (x=1..7)
typedef struct
{
	const char  *name;        // рядок 1: назва каналу / «VFO A»
	const char  *mode;        // фішка режиму («DMR», «FM», «FMN»); NULL -- нема
	bool         hearing;     // на цій картці чути -- фішка режиму зелена, під карткою S-метр
	bool         selected;    // сюди йдуть клавіші й PTT -- стрілка
	const char  *l2;          // рядок 2 ліворуч: абонент / контакт / частота FM / набір цифр
	themeItem_t  l2Key;
	const char  *r2;          // рядок 2 праворуч: коротка частота або відстань; NULL -- нема
	themeItem_t  r2Key;
	int16_t      r2Right;     // правий край r2 (праворуч може стояти стрілка азимута)
	bool         r2First;     // r2 важливіший за кінець l2 (відстань до кореспондента): l2 обрізається
	const char  *l3[3];       // рядок 3: частини (TG, TS, CC / тони), зайві відкидаються з кінця
	const char  *power;
	bool         aes;         // фішка замка
} efirDwCard_t;
int16_t efirDwCard(int16_t y, const efirDwCard_t *c);     // повертає x тексту r2 (-1 -- не влізло)
void efirDwMeter(int16_t y, bool active);
void efirDwSeparator(void);
#endif

#endif // EFIR_ENABLED
#endif // _OPENGD77_UIEFIR_H_
