/*
 * test_ysf_vw.c -- VW (повношвидкісний голос YSF): кодек і захист кадру, перенесені з RadioFoundry (application/source/imbe).
 * 1. Декодер: 104 кадри еталона -> PCM біт-у-біт як у RadioFoundry (tests/data/vw).
 * 2. Захист кадру (P25: Golay 23,12 + Hamming 15,11 + скремблювання + перемежування): 88 біт -> 144 -> 88, з помилками.
 * 3. Петля кодер -> декодер: звук не тиша і не перевантажений.
 * 4. Петля ефіру: кадри VW, як їх шле Yaesu (header, FN0/FT1 з CSD3 і двома голосовими, FN1/FT1, далі FN0/FT0), ->
 *    4FSK -> демодулятор прошивки -> байти 30 + 18 n -> декодер: звук біт-у-біт як з еталонних кадрів.
 * 5. Скільки пам'яті потрібно (прошивка позичатиме буфери кодека DMR).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../application/source/imbe/imbe.h"
#include "../application/source/imbe/imbe_frame.h"
#include "../application/source/imbe/mbe_est.h"
#include "functions/ysf_frame.h"
#include "functions/ysf_demod.h"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } } while (0)
static uint32_t rng = 777u;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }

typedef struct {
	imbe_dec_state_t st;
	mbe_params_t pr;
	mbe_state_t ms;
	mbe_frame_t prev, cur;
	int32_t buf[MBE_BUF_WORDS];
	imbe_mem_t m;
} dec_t;

static void decInit(dec_t *r)
{
	memset(r, 0, sizeof *r);
	r->m.s = &r->st; r->m.p = &r->pr; r->m.mbe.s = &r->ms; r->m.mbe.prev = &r->prev; r->m.mbe.cur = &r->cur; r->m.mbe.buf = r->buf;
	imbe_dec_init(&r->m);
}

static unsigned char *readAll(const char *dir, const char *name, long *len)
{
	char p[512];
	snprintf(p, sizeof p, "%s/data/vw/%s", dir, name);
	FILE *f = fopen(p, "rb");
	if (!f) { printf("FAIL немає %s\n", p); fails++; return NULL; }
	fseek(f, 0, SEEK_END); *len = ftell(f); fseek(f, 0, SEEK_SET);
	unsigned char *b = malloc((size_t)*len);
	if (fread(b, 1, (size_t)*len, f) != (size_t)*len) { fclose(f); free(b); return NULL; }
	fclose(f);
	return b;
}


/* ---------- петля ефіру ---------- */
#define NVW 21   /* кадрів COMMS: 2 + 5 * 20 = 102 голосових (еталон -- 104) */
static uint8_t frames[2 + NVW + 1][120];
static uint8_t sentImbe[120][IMBE_BYTES];
static int nSent;
static ysfFich_t fichOf(int fi, int fn, int ft) { ysfFich_t f; memset(&f, 0, sizeof f); f.fi = fi; f.cs = 2; f.cm = 1; f.fn = fn; f.ft = ft; f.dt = 3; f.dgid = 0; return f; }
static void buildVw(const unsigned char *imb)
{
	uint8_t c1[20], c2[20];
	ysfFich_t fi;
	memset(frames[0], 0x77, 120);
	memcpy(c1, "*****EC4SV", 10); memcpy(&c1[10], "UW5ELK    ", 10); memset(c2, ' ', 20);
	fi = fichOf(YSF_FI_HEADER, 0, 0); ysfWriteSyncFich(frames[1], &fi); ysfWriteCsd(frames[1], c1, c2);
	for (int k = 0; k < NVW; k++)
	{
		uint8_t *f = frames[2 + k];
		int first = (k == 0);
		fi = fichOf(YSF_FI_COMMS, (k == 1) ? 1 : 0, (k <= 1) ? 1 : 0); ysfWriteSyncFich(f, &fi);
		if (first) memset(&f[30], 0x00, 54);   /* CSD3 тут не перевіряємо: нулі */
		for (int n = first ? 3 : 0; n < 5; n++)
		{
			memcpy(sentImbe[nSent], imb + nSent * IMBE_BYTES, IMBE_BYTES);
			fec_imbe_put(&f[30 + 18 * n], sentImbe[nSent]);
			nSent++;
		}
	}
	fi = fichOf(YSF_FI_TERMINATOR, 0, 0); ysfWriteSyncFich(frames[2 + NVW], &fi); ysfWriteCsd(frames[2 + NVW], c1, c2);
}
static int16_t *audio; static int nAudio;
static void modulate(double amp)
{
	static double h[81];
	const int sps = 5, taps = 81, nsym = (2 + NVW + 1) * 480;
	for (int i = 0; i < taps; i++)
	{
		double t = (i - 40) / (double)sps, a = 0.2, v;
		if (fabs(t) < 1e-9) v = 1.0 - a + 4.0 * a / M_PI;
		else if (fabs(fabs(4.0 * a * t) - 1.0) < 1e-9) v = a / sqrt(2.0) * ((1 + 2 / M_PI) * sin(M_PI / (4 * a)) + (1 - 2 / M_PI) * cos(M_PI / (4 * a)));
		else v = (sin(M_PI * t * (1 - a)) + 4 * a * t * cos(M_PI * t * (1 + a))) / (M_PI * t * (1 - 16 * a * a * t * t));
		h[i] = v;
	}
	int lead = 12000, n24 = lead + nsym * sps + 2 * taps + 2400;
	double *x = calloc((size_t)n24, sizeof(double));
	for (int s = 0; s < nsym; s++)
	{
		int byte = frames[s / 480][(s % 480) / 4], dib = (byte >> (6 - 2 * (s % 4))) & 3;
		double lv = (dib == 1) ? 3 : (dib == 0) ? 1 : (dib == 2) ? -1 : -3;
		for (int i = 0; i < taps; i++) x[lead + s * sps + i] += lv * h[i];
	}
	nAudio = n24 / 3;
	audio = malloc((size_t)nAudio * sizeof(int16_t));
	for (int i = 0; i < nAudio; i++) { double v = x[3 * i] * amp / 3.0; audio[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v); }
	free(x);
}
static uint8_t gotImbe[120][IMBE_BYTES]; static int nGot, gotHdr, gotTerm, gotErr;
static void onFrame(const uint8_t f[120], float evm, bool fromLock, void *ctx)
{
	(void)evm; (void)fromLock; (void)ctx;
	ysfFich_t fi; int ge;
	if (!ysfReadFich(f, &fi, &ge)) return;
	if (fi.fi == YSF_FI_HEADER) gotHdr++;
	if (fi.fi == YSF_FI_TERMINATOR) gotTerm++;
	if (fi.fi != YSF_FI_COMMS || fi.dt != YSF_DT_VOICE_FR) return;
	for (int n = (fi.fn == 0 && fi.ft == 1) ? 3 : 0; n < 5 && nGot < 120; n++)
	{
		uint8_t e = fec_imbe_get(&f[30 + 18 * n], gotImbe[nGot]);
		gotErr += e & 15;
		nGot++;
	}
}

static void flipBit(uint8_t *a, int i) { a[i >> 3] ^= (uint8_t)(0x80u >> (i & 7)); }

int main(void)
{
	char dir[512];
	snprintf(dir, sizeof dir, "%s", __FILE__);
	char *sl = strrchr(dir, '/');
	if (sl) *sl = 0; else strcpy(dir, ".");

	/* 1. Декодер проти еталона */
	long nI = 0, nW = 0;
	unsigned char *imb = readAll(dir, "test_transmission.imbe", &nI);
	unsigned char *wav = readAll(dir, "test_transmission_imbe_decoded.wav", &nW);
	if (imb && wav)
	{
		static dec_t d;
		int frames = (int)(nI / IMBE_BYTES), diff = 0;
		decInit(&d);
		for (int i = 0; i < frames; i++)
		{
			int16_t pcm[MBE_FRAME_LEN];
			imbe_dec_frame(&d.m, imb + i * IMBE_BYTES, 0, pcm);
			for (int k = 0; k < MBE_FRAME_LEN; k++)
			{
				long at = 44 + 2L * (i * MBE_FRAME_LEN + k);
				int16_t ref = (at + 1 < nW) ? (int16_t)(wav[at] | (wav[at + 1] << 8)) : 0;
				if (ref != pcm[k]) diff++;
			}
		}
		printf("декодер: %d кадрів, відліків не як в еталоні: %d\n", frames, diff);
		CHECK(frames == 104, "104 кадри еталона");
		CHECK(diff == 0, "PCM біт-у-біт як у RadioFoundry");
	}

	/* 2. Захист кадру */
	{
		int bad = 0, badErr = 0;
		for (int t = 0; t < 3000; t++)
		{
			uint8_t in[FEC_IMBE_BYTES], air[FEC_IMBE_AIR_BYTES], out[FEC_IMBE_BYTES];
			for (int i = 0; i < FEC_IMBE_BYTES; i++) in[i] = (uint8_t)rnd();
			fec_imbe_put(air, in);
			int nflip = (int)(rnd() % 3u);   /* 0..2 помилки в довільних місцях -- Golay/Hamming мають виправити хоча б частину */
			for (int k = 0; k < nflip; k++) flipBit(air, (int)(rnd() % 144u));
			uint8_t e = fec_imbe_get(air, out);
			if (nflip == 0)
			{
				if (memcmp(in, out, FEC_IMBE_BYTES) != 0) bad++;
				if ((e & 15u) != 0u) badErr++;
			}
		}
		printf("захист кадру: без помилок -- %d розбіжностей, %d хибних лічильників\n", bad, badErr);
		CHECK(bad == 0 && badErr == 0, "88 -> 144 -> 88 без помилок");
		/* одна помилка у слові Golay c0 виправляється завжди */
		int fixed = 0;
		for (int t = 0; t < 144; t++)
		{
			uint8_t in[FEC_IMBE_BYTES], air[FEC_IMBE_AIR_BYTES], out[FEC_IMBE_BYTES];
			for (int i = 0; i < FEC_IMBE_BYTES; i++) in[i] = (uint8_t)rnd();
			fec_imbe_put(air, in);
			flipBit(air, t);
			(void)fec_imbe_get(air, out);
			if (memcmp(in, out, FEC_IMBE_BYTES) == 0) fixed++;
		}
		printf("захист кадру: одна помилка в кожному з 144 місць -- виправлено %d\n", fixed);
		CHECK(fixed >= 144 - 7, "одна помилка виправляється (крім 7 голих біт u7)");
	}

	/* 3. Петля кодер -> декодер на еталонному звуці (декодований wav як вхід) */
	if (wav)
	{
		static imbe_state_t es;
		static mbe_est_state_t est;
		static mbe_params_t ep;
		static int32_t ebuf[MBE_BUF_WORDS];
		imbe_enc_mem_t em = { &es, (struct mbe_est_state *)&est, &ep, ebuf };
		static dec_t d;
		double eIn = 0, eOut = 0;
		int frames = (int)((nW - 44) / 2 / MBE_FRAME_LEN);
		imbe_enc_init(&em);
		decInit(&d);
		for (int i = 0; i < frames; i++)
		{
			int16_t pcm[MBE_FRAME_LEN], o[MBE_FRAME_LEN];
			uint8_t fr[IMBE_BYTES];
			for (int k = 0; k < MBE_FRAME_LEN; k++) { long at = 44 + 2L * (i * MBE_FRAME_LEN + k); pcm[k] = (int16_t)(wav[at] | (wav[at + 1] << 8)); }
			imbe_enc_frame(&em, pcm, fr);
			imbe_dec_frame(&d.m, fr, 0, o);
			for (int k = 0; k < MBE_FRAME_LEN; k++) { eIn += (double)pcm[k] * pcm[k]; eOut += (double)o[k] * o[k]; }
		}
		double r = 10.0 * log10((eOut + 1) / (eIn + 1));
		printf("петля кодер -> декодер: рівень виходу проти входу %.1f дБ\n", r);
		CHECK(fabs(r) < 6.0, "петля кодер -> декодер: рівень у межах 6 дБ");
	}

	/* 4. Петля ефіру */
	if (imb)
	{
		static ysfDemod_t dm;
		buildVw(imb);
		modulate(4000);
		ysfDemodInit(&dm);
		for (int i = 0; i < nAudio; i += 256) ysfDemodPush(&dm, audio + i, (nAudio - i < 256) ? nAudio - i : 256, onFrame, NULL);
		free(audio);
		int same = 0;
		for (int i = 0; i < nGot && i < nSent; i++) same += (memcmp(gotImbe[i], sentImbe[i], IMBE_BYTES) == 0);
		printf("петля ефіру: header %d, голосових %d/%d, без змін %d, виправлено біт %d, кінець %d\n", gotHdr, nGot, nSent, same, gotErr, gotTerm);
		CHECK(gotHdr == 1 && gotTerm == 1, "петля ефіру: header і кінець");
		CHECK(nGot == nSent && same == nSent, "петля ефіру: усі голосові кадри VW без змін");
	}

	/* 5. Пам'ять */
	printf("пам'ять: декодер стан %zu Б + робоча %zu Б; кодер стан %zu Б + робоча %zu Б\n",
	       sizeof(imbe_dec_state_t) + sizeof(mbe_state_t) + sizeof(mbe_frame_t),
	       sizeof(mbe_params_t) + sizeof(mbe_frame_t) + sizeof(int32_t) * MBE_BUF_WORDS,
	       sizeof(imbe_state_t) + sizeof(mbe_est_state_t), sizeof(mbe_params_t) + sizeof(int32_t) * MBE_BUF_WORDS);

	free(imb); free(wav);
	printf("%s (%d)\n", fails ? "ПРОВАЛ" : "OK", fails);
	return fails ? 1 : 0;
}
