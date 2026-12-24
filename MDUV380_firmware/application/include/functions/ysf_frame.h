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

/* DN: VCH блоку block (0..4) з 49 параметрів AMBE+2 (біт 0 = старший біт params[0]; 7 байт, останні 7 біт -- 0). */
void ysfWriteVch(uint8_t frame[YSF_FRAME_BYTES], int block, const uint8_t params49[7]);

/* DN: 49 параметрів з VCH блоку (голосування трьох копій). Повертає кількість виправлених трійок (0..27). */
int ysfReadVch(const uint8_t frame[YSF_FRAME_BYTES], int block, uint8_t params49[7]);

/* 49 параметрів тиші AMBE+2 (виведено з кадру тиші DN; хост-тест звіряє з еталоном). */
extern const uint8_t ysfAmbeSilence49[7];

#endif
