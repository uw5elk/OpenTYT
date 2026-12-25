/*
 * ysf_frame.h -- кодер кадрів YSF (C4FM) для передачі: FICH, CSD1/CSD2, DCH (DN), VCH (DN).
 * Етап 0 (вимірювальна збірка YSF, ENABLE_YSF_PROBE): чистий C без заліза, той самий файл збирає хост-тест
 * tests/test_ysf_frame.c, який звіряє кадри з еталонною реалізацією протоколу.
 *
 * Розкладка кадру (100 мс, 480 символів, 120 байт; біти -- старший біт першого байта першим, дібіт `01` = +3):
 *   байти 0-4 sync D4 71 C9 63 4D, 5-29 FICH, 30-119 -- 5 блоків по 18 байт.
 * Опис протоколу й джерела -- opentyt/ysf-analysis/YSF-ANALYSIS-2026-12-24.md (поза репозиторієм).
 */
#ifndef _OPENTYT_YSF_FRAME_H_
#define _OPENTYT_YSF_FRAME_H_

#include <stdint.h>
#include <stdbool.h>

#define YSF_FRAME_BYTES      120
#define YSF_FRAME_SYMS       480
#define YSF_SYNC_BYTES       5
#define YSF_CALLSIGN_LEN     10

#define YSF_FI_HEADER        0
#define YSF_FI_COMMS         1
#define YSF_FI_TERMINATOR    2

#define YSF_DT_VD1           0
#define YSF_DT_DATA_FR       1
#define YSF_DT_VD2           2      /* DN */
#define YSF_DT_VOICE_FR      3      /* VW */

typedef struct
{
	uint8_t fi;     /* 0 header, 1 communications, 2 terminator */
	uint8_t cs;     /* 2, як у всіх радіостанцій */
	uint8_t cm;     /* 0/1 група (1 -- у destination `*****` + Radio ID), 3 індивідуальний */
	uint8_t bn;
	uint8_t bt;
	uint8_t fn;
	uint8_t ft;
	uint8_t dev;    /* 0 wide */
	uint8_t mr;     /* 0 direct */
	uint8_t voip;
	uint8_t dt;
	uint8_t sql;    /* 0 */
	uint8_t dgid;   /* 0..127 */
} ysfFich_t;

/* Чотири октети полів FICH (без CRC) з полів. */
void ysfFichPack(const ysfFich_t *f, uint8_t out4[4]);

/* Ціле: CRC-16 (x^16+x^12+x^5+1, регістр 0, результат інвертовано), старший байт першим. */
uint16_t ysfCrc16(const uint8_t *buf, int len);

/* Golay(24,12) систематичний, твірний 0xC75, загальний біт парності останнім. */
uint32_t ysfGolay24Encode(uint16_t data12);

/* Кадр: sync + FICH; payload не чіпає. */
void ysfWriteSyncFich(uint8_t frame[YSF_FRAME_BYTES], const ysfFich_t *f);

/* Header / terminator: CSD1 (destination + source) і CSD2 (downlink + uplink), по 20 байт. */
void ysfWriteCsd(uint8_t frame[YSF_FRAME_BYTES], const uint8_t csd1[20], const uint8_t csd2[20]);

/* DN: DCH (10 байт) у всіх 5 блоках. */
void ysfWriteDch(uint8_t frame[YSF_FRAME_BYTES], const uint8_t dch10[10]);
/* VW: CSD3 (примітки, 20 байт) у першому кадрі COMMS після header (FN 0, FT 1) -- символи 0..179, далі нулі до голосу 3 */
void ysfWriteCsd3(uint8_t frame[YSF_FRAME_BYTES], const uint8_t csd3[20]);

/* DN: VCH блоку block (0..4) з 49 параметрів AMBE+2 (біт 0 = старший біт params[0]; 7 байт, останні 7 біт -- 0). */
void ysfWriteVch(uint8_t frame[YSF_FRAME_BYTES], int block, const uint8_t params49[7]);

/* DN: 49 параметрів з VCH блоку (голосування трьох копій). Повертає кількість виправлених трійок (0..27). */
int ysfReadVch(const uint8_t frame[YSF_FRAME_BYTES], int block, uint8_t params49[7]);

/* ---- Прийом (етап 1) ---- */

/* Golay(24,12): виправляє до 3 помилок у перших 23 бітах; повертає кількість виправлених (біт парності не перевіряється). */
int ysfGolay24Decode(uint32_t cw24, uint16_t *data12);

/* FICH з кадру (жорсткі рішення): Viterbi, Golay, CRC. false -- CRC не зійшовся. */
bool ysfReadFich(const uint8_t frame[YSF_FRAME_BYTES], ysfFich_t *f, int *golayErrs);

/* CSD1 (which = 1) або CSD2 (which = 2) з header/terminator; DCH (DN) з кадру communications.
 * surv -- робоча пам'ять Viterbi на 180 слів (у прошивці -- позичена, не стек). false -- CRC не зійшовся. */
bool ysfReadCsd(const uint8_t frame[YSF_FRAME_BYTES], int which, uint8_t csd[20], uint16_t surv[180]);
bool ysfReadDch(const uint8_t frame[YSF_FRAME_BYTES], uint8_t dch[10], uint16_t surv[180]);

/* AMBE+2: 49 параметрів (YSF DN) <-> кадр 72 біти, як у DMR (9 байт, ті самі, що йдуть у codecDecode / з codecEncodeBlock).
 * ysfAmbe72To49 повертає кількість виправлених біт у C0 і C1. */
void ysfAmbe49To72(const uint8_t params49[7], uint8_t frame9[9]);
int  ysfAmbe72To49(const uint8_t frame9[9], uint8_t params49[7]);

/* 49 параметрів тиші AMBE+2 (виведено з кадру тиші DN; хост-тест звіряє з еталоном). */
extern const uint8_t ysfAmbeSilence49[7];

#endif
