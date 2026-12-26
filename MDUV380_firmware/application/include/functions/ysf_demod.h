/*
 * ysf_demod.h -- демодулятор C4FM (YSF) з «FM-копії» HR-C6000: відліки 8 кГц -> кадри по 120 байт (етап 1, 2026-12-24).
 *
 * Шлях: прибирання постійної складової -> інтерполяція до 24 кГц з RRC 0,2 (5 відліків на символ) -> пошук sync
 * (нормована кореляція з 20 символами D4 71 C9 63 4D) -> рівень і зсув з sync (найменші квадрати) -> 460 символів
 * через кожні 5 відліків -> кадр. Пороги рішень -- посередині між центрами чотирьох рівнів, що стежать за сигналом
 * упродовж кадру (стиснуті крайні рівні, коли копія входить у насичення, не зсувають рішень). Після доброго кадру наступний sync шукається у вікні ±SYNC_WIN відліків там,
 * де він має бути (кадр рівно 2400 відліків), з нижчим порогом -- так кадри не губляться на слабкому сигналі.
 * Чистий C без заліза: те саме збирає хост-тест (запис з рації -> кадри). Пам'ять стану -- ysfDemod_t (~1 КБ),
 * у прошивці вона лежить у позиченому буфері кодера AMBE.
 */
#ifndef _OPENTYT_YSF_DEMOD_H_
#define _OPENTYT_YSF_DEMOD_H_

#include <stdint.h>
#include <stdbool.h>
#include "functions/ysf_tone.h"

#define YSF_DEMOD_TAPS       27      /* на фазу інтерполятора (81 / 3) */
#define YSF_DEMOD_RING       128     /* відліки 24 кГц для кореляції sync (потрібно 96) */

typedef struct
{
	float    x[YSF_DEMOD_TAPS];      /* останні відліки 8 кГц (кільце) */
	uint8_t  xPos;
	float    dc;                     /* постійна складова (повільне середнє) */
	float    y[YSF_DEMOD_RING];      /* вихід RRC 24 кГц (кільце) */
	uint32_t n;                      /* номер відліку 24 кГц */
	uint8_t  inFrame;
	uint8_t  locked;                 /* попередній кадр добрий: наступний sync -- у вікні */
	int8_t   sign;                   /* полярність кадру (+1 / -1) */
	uint8_t  candActive;
	float    candBest;
	uint32_t candAt;
	uint32_t expectAt;               /* де має закінчитись наступний sync */
	uint32_t nextSym;
	uint16_t symIdx;
	float    a, b;                   /* рівень і зсув кадру */
	float    cen[4];                 /* центри рівнів -3, -1, +1, +3 (зі знаком кадру): пороги посередині, стежать за сигналом */
	float    evmAcc;
	uint8_t  frame[120];
	/* лічильники */
	uint32_t syncs, lockedSyncs, lost;
	ysfTone_t tone;                  /* тон CTCSS ретранслятора під C4FM -- знайти й відняти */
	/* Спектр, автовизначення мод (2026-12-26): DMR -- теж 4FSK 4800 символів/с; його sync (48 біт) шукається в тих самих відліках */
	uint8_t  dmrScan;                /* 1 -- шукати sync DMR (лише коли спектр слухає: кореляція -- на кожен відлік) */
	uint16_t dmrSyncs;               /* скільки sync DMR знайдено */
	uint32_t dmrLastN;               /* відлік останнього */
} ysfDemod_t;

typedef void (*ysfDemodFrameCb_t)(const uint8_t frame[120], float evm, bool fromLock, void *ctx);

void ysfDemodInit(ysfDemod_t *d);
void ysfDemodPush(ysfDemod_t *d, const int16_t *x, int n, ysfDemodFrameCb_t cb, void *ctx);

#endif
