/*
 * ysf_frame.c -- кодер кадрів YSF (C4FM): FICH, CSD, DCH, VCH (DN). Опис -- ysf_frame.h.
 * Чистий C без заліза: те саме збирає хост-тест tests/test_ysf_frame.c.
 */
#include "functions/ysf_frame.h"
#include <string.h>

/* У прошивці -- лише з ENABLE_YSF_PROBE; на ПК (хост-тест, без STM32F405xx) -- завжди. */
#if defined(ENABLE_YSF_PROBE) || !defined(STM32F405xx)

#if !defined(STM32F405xx)
#define YSF_FAR
#else
#define YSF_FAR __attribute__((section(".sfr_test_text")))   /* код за кодеком */
#endif

static const uint8_t YSF_SYNC[YSF_SYNC_BYTES] = { 0xD4, 0x71, 0xC9, 0x63, 0x4D };

/* Перші 160 біт послідовності x^9 + x^5 + 1 (початок 1 0 0 1 0 0 1 1 1). */
static const uint8_t YSF_WHITEN[20] = { 0x93, 0xD7, 0x51, 0x21, 0x9C, 0x2F, 0x6C, 0xD0, 0xEF, 0x0F,
		0xF8, 0x3D, 0xF1, 0x73, 0x20, 0x94, 0xED, 0x1E, 0x7C, 0xD8 };

/* Тиша AMBE+2: 49 параметрів (заповнюється з еталонного кадру тиші; перевіряє хост-тест). */
const uint8_t ysfAmbeSilence49[7] = { 0xF8, 0x01, 0xA9, 0x9F, 0x8C, 0xE0, 0x80 };

static inline int getBit(const uint8_t *p, int i)
{
	return (p[i >> 3] >> (7 - (i & 7))) & 1;
}

static inline void putBit(uint8_t *p, int i, int b)
{
	uint8_t m = (uint8_t)(0x80u >> (i & 7));
	if (b)
	{
		p[i >> 3] |= m;
	}
	else
	{
		p[i >> 3] &= (uint8_t)~m;
	}
}

YSF_FAR void ysfFichPack(const ysfFich_t *f, uint8_t out4[4])
{
	out4[0] = (uint8_t)(((f->fi & 3u) << 6) | ((f->cs & 3u) << 4) | ((f->cm & 3u) << 2) | (f->bn & 3u));
	out4[1] = (uint8_t)(((f->bt & 3u) << 6) | ((f->fn & 7u) << 3) | (f->ft & 7u));
	out4[2] = (uint8_t)(((f->dev & 1u) << 6) | ((f->mr & 7u) << 3) | ((f->voip & 1u) << 2) | (f->dt & 3u));
	out4[3] = (uint8_t)(((f->sql & 1u) << 7) | (f->dgid & 0x7Fu));
}

YSF_FAR uint16_t ysfCrc16(const uint8_t *buf, int len)
{
	uint16_t crc = 0;

	for (int i = 0; i < len; i++)
	{
		crc ^= (uint16_t)((uint16_t)buf[i] << 8);
		for (int b = 0; b < 8; b++)
		{
			crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
		}
	}
	return (uint16_t)~crc;
}

YSF_FAR uint32_t ysfGolay24Encode(uint16_t data12)
{
	uint32_t r = (uint32_t)(data12 & 0xFFFu) << 11;

	for (int i = 22; i >= 11; i--)
	{
		if (r & (1u << i))
		{
			r ^= 0xC75u << (i - 11);
		}
	}
	uint32_t c23 = ((uint32_t)(data12 & 0xFFFu) << 11) | (r & 0x7FFu);
	uint32_t p = c23;
	p ^= p >> 16;
	p ^= p >> 8;
	p ^= p >> 4;
	p ^= p >> 2;
	p ^= p >> 1;
	return (c23 << 1) | (p & 1u);
}

/* Згорткове 1/2, K=5: G1 = 1 + D^3 + D^4, G2 = 1 + D + D^2 + D^4; вихід G1 першим. */
static YSF_FAR void convEncode(const uint8_t *in, uint8_t *out, int nBits)
{
	uint8_t d1 = 0, d2 = 0, d3 = 0, d4 = 0;
	int k = 0;

	for (int i = 0; i < nBits; i++)
	{
		uint8_t d = (uint8_t)getBit(in, i);
		putBit(out, k++, (d ^ d3 ^ d4) & 1);
		putBit(out, k++, (d ^ d1 ^ d2 ^ d4) & 1);
		d4 = d3;
		d3 = d2;
		d2 = d1;
		d1 = d;
	}
}

/* Закодовані дібіти i -> позиція (i mod cols) * 40 + (i / cols) * 2 у буфері каналу. */
static YSF_FAR void interleave(const uint8_t *coded, uint8_t *chan, int nDibits, int cols)
{
	for (int i = 0; i < nDibits; i++)
	{
		int n = (i % cols) * 40 + (i / cols) * 2;
		putBit(chan, n, getBit(coded, 2 * i));
		putBit(chan, n + 1, getBit(coded, 2 * i + 1));
	}
}

YSF_FAR void ysfWriteSyncFich(uint8_t frame[YSF_FRAME_BYTES], const ysfFich_t *f)
{
	uint8_t fich[6];
	uint8_t conv[13];
	uint8_t coded[25];

	memcpy(frame, YSF_SYNC, YSF_SYNC_BYTES);
	ysfFichPack(f, fich);
	uint16_t crc = ysfCrc16(fich, 4);
	fich[4] = (uint8_t)(crc >> 8);
	fich[5] = (uint8_t)crc;

	uint16_t b[4];
	b[0] = (uint16_t)(((fich[0] << 4) & 0xFF0u) | ((fich[1] >> 4) & 0x00Fu));
	b[1] = (uint16_t)(((fich[1] << 8) & 0xF00u) | fich[2]);
	b[2] = (uint16_t)(((fich[3] << 4) & 0xFF0u) | ((fich[4] >> 4) & 0x00Fu));
	b[3] = (uint16_t)(((fich[4] << 8) & 0xF00u) | fich[5]);

	for (int i = 0; i < 4; i++)
	{
		uint32_t c = ysfGolay24Encode(b[i]);
		conv[i * 3 + 0] = (uint8_t)(c >> 16);
		conv[i * 3 + 1] = (uint8_t)(c >> 8);
		conv[i * 3 + 2] = (uint8_t)c;
	}
	conv[12] = 0;   /* 4 нульові біти кінця */

	convEncode(conv, coded, 100);
	interleave(coded, &frame[YSF_SYNC_BYTES], 100, 5);
}

/* Канал даних: whitening, CRC, 4 нульові біти, згортка, перемежування; nBytes 20 (CSD) або 10 (DCH). */
static YSF_FAR void dataChannel(const uint8_t *content, int nBytes, uint8_t *chan, int cols)
{
	uint8_t buf[23];
	uint8_t coded[45];

	memset(buf, 0, sizeof(buf));
	for (int i = 0; i < nBytes; i++)
	{
		buf[i] = content[i] ^ YSF_WHITEN[i];
	}
	uint16_t crc = ysfCrc16(buf, nBytes);
	buf[nBytes] = (uint8_t)(crc >> 8);
	buf[nBytes + 1] = (uint8_t)crc;
	buf[nBytes + 2] = 0;    /* 4 нульові біти кінця (і ще 4 непотрібні) */

	int nBits = (nBytes + 2) * 8 + 4;
	convEncode(buf, coded, nBits);
	interleave(coded, chan, nBits, cols);
}

YSF_FAR void ysfWriteCsd(uint8_t frame[YSF_FRAME_BYTES], const uint8_t csd1[20], const uint8_t csd2[20])
{
	uint8_t chan[45];
	uint8_t *payload = &frame[30];

	dataChannel(csd1, 20, chan, 9);
	for (int b = 0; b < 5; b++)
	{
		memcpy(&payload[b * 18], &chan[b * 9], 9);
	}
	dataChannel(csd2, 20, chan, 9);
	for (int b = 0; b < 5; b++)
	{
		memcpy(&payload[b * 18 + 9], &chan[b * 9], 9);
	}
}

YSF_FAR void ysfWriteDch(uint8_t frame[YSF_FRAME_BYTES], const uint8_t dch10[10])
{
	uint8_t chan[25];
	uint8_t *payload = &frame[30];

	dataChannel(dch10, 10, chan, 5);
	for (int b = 0; b < 5; b++)
	{
		memcpy(&payload[b * 18], &chan[b * 5], 5);
	}
}

YSF_FAR void ysfWriteVch(uint8_t frame[YSF_FRAME_BYTES], int block, const uint8_t params49[7])
{
	uint8_t vch[13];
	int k = 0;

	memset(vch, 0, sizeof(vch));
	for (int i = 0; i < 27; i++)
	{
		int b = getBit(params49, i);
		putBit(vch, k++, b);
		putBit(vch, k++, b);
		putBit(vch, k++, b);
	}
	for (int i = 27; i < 49; i++)
	{
		putBit(vch, k++, getBit(params49, i));
	}
	/* біт 103 -- нуль */
	for (int i = 0; i < 13; i++)
	{
		vch[i] ^= YSF_WHITEN[i];
	}

	int offset = 30 * 8 + block * 144 + 40;
	for (int i = 0; i < 104; i++)
	{
		putBit(frame, offset + (i % 26) * 4 + (i / 26), getBit(vch, i));
	}
}

YSF_FAR int ysfReadVch(const uint8_t frame[YSF_FRAME_BYTES], int block, uint8_t params49[7])
{
	uint8_t vch[13];
	int offset = 30 * 8 + block * 144 + 40;
	int fixed = 0;

	for (int i = 0; i < 104; i++)
	{
		putBit(vch, i, getBit(frame, offset + (i % 26) * 4 + (i / 26)));
	}
	for (int i = 0; i < 13; i++)
	{
		vch[i] ^= YSF_WHITEN[i];
	}
	memset(params49, 0, 7);
	for (int i = 0; i < 27; i++)
	{
		int v = getBit(vch, 3 * i) + getBit(vch, 3 * i + 1) + getBit(vch, 3 * i + 2);
		if ((v == 1) || (v == 2))
		{
			fixed++;
		}
		putBit(params49, i, v >= 2);
	}
	for (int i = 27; i < 49; i++)
	{
		putBit(params49, i, getBit(vch, 81 + (i - 27)));
	}
	return fixed;
}

#endif
