/*
 * ysf_frame.c -- кодер кадрів YSF (C4FM): FICH, CSD, DCH, VCH (DN). Опис -- ysf_frame.h.
 * Чистий C без заліза: те саме збирає хост-тест tests/test_ysf_frame.c.
 * Етап 1 (2026-12-24): і декодер прийому -- FICH (Golay + Viterbi), CSD, DCH.
 */
#include "functions/ysf_frame.h"
#include <string.h>

/* У прошивці -- лише з ENABLE_YSF_PROBE; на ПК (хост-тест, без STM32F405xx) -- завжди. */
#if defined(ENABLE_YSF_PROBE) || defined(YSF_ENABLED) || !defined(STM32F405xx)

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

/* VW, перший кадр після header: CSD3 одним шматком на символах 0..179 корисного навантаження, далі 36 нульових символів
 * (до голосових кадрів 3 і 4). Кодування -- як у CSD header (20 байт, CRC, згортковий код, перемежування 9 стовпців). */
YSF_FAR void ysfWriteCsd3(uint8_t frame[YSF_FRAME_BYTES], const uint8_t csd3[20])
{
	uint8_t *payload = &frame[30];

	memset(payload, 0, 3 * 18);
	dataChannel(csd3, 20, payload, 9);   /* 45 байт = 180 символів */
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


/* ---------------------------------------------------------------- прийом (етап 1) */

/* Синдром (23,12) Голея: залишок від ділення на 0xC75 (11 біт). Кодове слово ділиться без залишку. */
static YSF_FAR uint16_t golaySyndrome(uint32_t c23)
{
	for (int i = 22; i >= 11; i--)
	{
		if (c23 & (1u << i))
		{
			c23 ^= 0xC75u << (i - 11);
		}
	}
	return (uint16_t)(c23 & 0x7FFu);
}

YSF_FAR int ysfGolay24Decode(uint32_t cw24, uint16_t *data12)
{
	uint32_t c23 = (cw24 >> 1) & 0x7FFFFFu;
	uint16_t s = golaySyndrome(c23);
	uint16_t syn[23];
	int errs = 0;

	if (s != 0u)
	{
		/* Досконалий код: синдром відповідає рівно одній помилці вагою до 3. Синдроми одиночних біт -- і далі XOR. */
		for (int i = 0; i < 23; i++)
		{
			syn[i] = golaySyndrome(1u << i);
		}
		uint32_t e = 0;
		for (int i = 0; (i < 23) && (e == 0u); i++)
		{
			if (syn[i] == s)
			{
				e = 1u << i;
				errs = 1;
			}
		}
		for (int i = 0; (i < 23) && (e == 0u); i++)
		{
			for (int j = i + 1; (j < 23) && (e == 0u); j++)
			{
				uint16_t sij = (uint16_t)(syn[i] ^ syn[j]);

				if (sij == s)
				{
					e = (1u << i) | (1u << j);
					errs = 2;
				}
				for (int k = j + 1; (k < 23) && (e == 0u); k++)
				{
					if ((uint16_t)(sij ^ syn[k]) == s)
					{
						e = (1u << i) | (1u << j) | (1u << k);
						errs = 3;
					}
				}
			}
		}
		c23 ^= e;
	}
	*data12 = (uint16_t)(c23 >> 11);
	return errs;
}

/* Viterbi (жорсткі рішення) для згорткового K=5 з convEncode: nBits кроків по 2 біти, кінець -- стан 0.
 * surv -- місце для nBits слів (біт на стан). Повертає метрику шляху (кількість розбіжностей). */
static YSF_FAR int viterbi(const uint8_t *coded, uint8_t *out, int nBits, uint16_t *surv)
{
	uint16_t pm[16];
	uint16_t npm[16];

	for (int i = 0; i < 16; i++)
	{
		pm[i] = (i == 0) ? 0u : 0x3FFFu;
	}
	for (int t = 0; t < nBits; t++)
	{
		int r1 = getBit(coded, 2 * t);
		int r2 = getBit(coded, 2 * t + 1);
		uint16_t sv = 0;

		for (int ns = 0; ns < 16; ns++)
		{
			int d = ns >> 3;
			uint16_t best = 0xFFFFu;
			int bestB = 0;

			for (int b = 0; b < 2; b++)
			{
				int ps = ((ns << 1) & 0xF) | b;          /* попередній стан: d1 d2 d3 d4 = біти 3..0 */
				int d1 = (ps >> 3) & 1, d2 = (ps >> 2) & 1, d3 = (ps >> 1) & 1, d4 = ps & 1;
				int g1 = d ^ d3 ^ d4;
				int g2 = d ^ d1 ^ d2 ^ d4;
				uint16_t m = (uint16_t)(pm[ps] + (uint16_t)((g1 != r1) + (g2 != r2)));

				if (m < best)
				{
					best = m;
					bestB = b;
				}
			}
			npm[ns] = best;
			if (bestB)
			{
				sv |= (uint16_t)(1u << ns);
			}
		}
		surv[t] = sv;
		memcpy(pm, npm, sizeof(pm));
	}
	int st = 0;
	for (int t = nBits - 1; t >= 0; t--)
	{
		putBit(out, t, st >> 3);
		st = ((st << 1) & 0xF) | ((surv[t] >> st) & 1);
	}
	return pm[0];
}

/* Обернене до interleave(): дібіти каналу -> закодовані дібіти. */
static YSF_FAR void deinterleave(const uint8_t *chan, uint8_t *coded, int nDibits, int cols)
{
	for (int i = 0; i < nDibits; i++)
	{
		int n = (i % cols) * 40 + (i / cols) * 2;
		putBit(coded, 2 * i, getBit(chan, n));
		putBit(coded, 2 * i + 1, getBit(chan, n + 1));
	}
}

YSF_FAR bool ysfReadFich(const uint8_t frame[YSF_FRAME_BYTES], ysfFich_t *f, int *golayErrs)
{
	uint8_t coded[25];
	uint8_t conv[13];
	uint16_t surv[100];
	uint8_t fich[6];
	uint16_t b[4];
	int errs = 0;

	deinterleave(&frame[YSF_SYNC_BYTES], coded, 100, 5);
	memset(conv, 0, sizeof(conv));
	viterbi(coded, conv, 100, surv);
	for (int i = 0; i < 4; i++)
	{
		uint32_t c = ((uint32_t)conv[i * 3] << 16) | ((uint32_t)conv[i * 3 + 1] << 8) | conv[i * 3 + 2];
		errs += ysfGolay24Decode(c, &b[i]);
	}
	fich[0] = (uint8_t)(b[0] >> 4);
	fich[1] = (uint8_t)(((b[0] & 0x0Fu) << 4) | (b[1] >> 8));
	fich[2] = (uint8_t)b[1];
	fich[3] = (uint8_t)(b[2] >> 4);
	fich[4] = (uint8_t)(((b[2] & 0x0Fu) << 4) | (b[3] >> 8));
	fich[5] = (uint8_t)b[3];
	if (golayErrs != NULL)
	{
		*golayErrs = errs;
	}
	if (ysfCrc16(fich, 4) != (uint16_t)((fich[4] << 8) | fich[5]))
	{
		return false;
	}
	f->fi = (uint8_t)(fich[0] >> 6);
	f->cs = (uint8_t)((fich[0] >> 4) & 3u);
	f->cm = (uint8_t)((fich[0] >> 2) & 3u);
	f->bn = (uint8_t)(fich[0] & 3u);
	f->bt = (uint8_t)(fich[1] >> 6);
	f->fn = (uint8_t)((fich[1] >> 3) & 7u);
	f->ft = (uint8_t)(fich[1] & 7u);
	f->dev = (uint8_t)((fich[2] >> 6) & 1u);
	f->mr = (uint8_t)((fich[2] >> 3) & 7u);
	f->voip = (uint8_t)((fich[2] >> 2) & 1u);
	f->dt = (uint8_t)(fich[2] & 3u);
	f->sql = (uint8_t)(fich[3] >> 7);
	f->dgid = (uint8_t)(fich[3] & 0x7Fu);
	return true;
}

/* Канал даних назад: deinterleave, Viterbi, CRC, de-whitening. surv -- місце на nBits слів. */
static YSF_FAR bool dataChannelRead(const uint8_t *chan, int nBytes, int cols, uint8_t *content, uint16_t *surv)
{
	uint8_t coded[45];
	uint8_t buf[23];
	int nBits = (nBytes + 2) * 8 + 4;

	deinterleave(chan, coded, nBits, cols);
	memset(buf, 0, sizeof(buf));
	viterbi(coded, buf, nBits, surv);
	if (ysfCrc16(buf, nBytes) != (uint16_t)((buf[nBytes] << 8) | buf[nBytes + 1]))
	{
		return false;
	}
	for (int i = 0; i < nBytes; i++)
	{
		content[i] = buf[i] ^ YSF_WHITEN[i];
	}
	return true;
}

YSF_FAR bool ysfReadCsd(const uint8_t frame[YSF_FRAME_BYTES], int which, uint8_t csd[20], uint16_t surv[180])
{
	uint8_t chan[45];
	const uint8_t *payload = &frame[30];

	for (int b = 0; b < 5; b++)
	{
		memcpy(&chan[b * 9], &payload[b * 18 + ((which == 2) ? 9 : 0)], 9);
	}
	return dataChannelRead(chan, 20, 9, csd, surv);
}

YSF_FAR bool ysfReadDch(const uint8_t frame[YSF_FRAME_BYTES], uint8_t dch[10], uint16_t surv[180])
{
	uint8_t chan[25];
	const uint8_t *payload = &frame[30];

	for (int b = 0; b < 5; b++)
	{
		memcpy(&chan[b * 5], &payload[b * 18], 5);
	}
	return dataChannelRead(chan, 10, 5, dch, surv);
}

/* ---------------------------------------------------------------- AMBE+2: 49 параметрів <-> кадр DMR 72 біти
 * Формат кадру (AMBE 3600x2450, як у голосовому пакеті DMR / DMR_frame_buffer): C0 = Golay(24,12) біт 0-11,
 * C1 = Golay(23,12) біт 12-23, XOR з псевдовипадковою послідовністю від даних C0 (x0 = 16 d, x' = 173 x + 13849
 * mod 65536, біт 15 кожного нового x), C2 = біти 24-34, C3 = 35-48; послідовність S = C0 C1 C2 C3 (72 біти,
 * старші першими) іде в ефір так: біт ефіру 4k + q = S(18q + k). YSF DN несе ті самі 49 параметрів. */
static YSF_FAR uint32_t ambeC1Mask(uint16_t d0)
{
	uint32_t x = 16u * (d0 & 0xFFFu);
	uint32_t m = 0;

	for (int k = 0; k < 23; k++)
	{
		x = (173u * x + 13849u) & 0xFFFFu;
		m = (m << 1) | (x >> 15);
	}
	return m;
}

static YSF_FAR uint32_t takeBits(const uint8_t *p, int from, int n)
{
	uint32_t v = 0;

	for (int i = 0; i < n; i++)
	{
		v = (v << 1) | (uint32_t)getBit(p, from + i);
	}
	return v;
}

YSF_FAR void ysfAmbe49To72(const uint8_t params49[7], uint8_t frame9[9])
{
	static const uint8_t len[4] = { 24, 23, 11, 14 };
	uint16_t d0 = (uint16_t)takeBits(params49, 0, 12);
	uint32_t c[4];
	int n = 0;

	c[0] = ysfGolay24Encode(d0);
	c[1] = (ysfGolay24Encode((uint16_t)takeBits(params49, 12, 12)) >> 1) ^ ambeC1Mask(d0);
	c[2] = takeBits(params49, 24, 11);
	c[3] = takeBits(params49, 35, 14);
	memset(frame9, 0, 9);
	for (int w = 0; w < 4; w++)
	{
		for (int b = len[w] - 1; b >= 0; b--, n++)
		{
			putBit(frame9, 4 * (n % 18) + n / 18, (int)((c[w] >> b) & 1u));
		}
	}
}

YSF_FAR int ysfAmbe72To49(const uint8_t frame9[9], uint8_t params49[7])
{
	static const uint8_t len[4] = { 24, 23, 11, 14 };
	uint32_t c[4];
	uint16_t d0, d1;
	int n = 0;
	int errs;

	for (int w = 0; w < 4; w++)
	{
		uint32_t v = 0;

		for (int b = 0; b < len[w]; b++, n++)
		{
			v = (v << 1) | (uint32_t)getBit(frame9, 4 * (n % 18) + n / 18);
		}
		c[w] = v;
	}
	errs = ysfGolay24Decode(c[0], &d0);
	errs += ysfGolay24Decode(((c[1] ^ ambeC1Mask(d0)) << 1), &d1);   /* 23 біти -- як перші 23 з 24 */
	memset(params49, 0, 7);
	for (int i = 0; i < 12; i++)
	{
		putBit(params49, i, (d0 >> (11 - i)) & 1);
		putBit(params49, 12 + i, (d1 >> (11 - i)) & 1);
	}
	for (int i = 0; i < 11; i++)
	{
		putBit(params49, 24 + i, (int)((c[2] >> (10 - i)) & 1u));
	}
	for (int i = 0; i < 14; i++)
	{
		putBit(params49, 35 + i, (int)((c[3] >> (13 - i)) & 1u));
	}
	return errs;
}
#endif
