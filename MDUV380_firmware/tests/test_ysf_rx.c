/*
 * test_ysf_rx.c -- YSF етап 1: прийом на ПК без рації.
 *
 * 1. Golay(24,12): до 3 помилок виправляються завжди.
 * 2. FICH, CSD, DCH з бітовими помилками читаються (Viterbi + Golay + CRC).
 * 3. AMBE+2: 49 параметрів YSF <-> кадр DMR 72 біти; тиша YSF = кадр тиші DMR (SILENCE_AUDIO).
 * 4. Петля: кадри, зібрані так само, як їх будує передача (ysf_modem.c: преамбула, header, DN з FN 0..6,
 *    terminator) -> модуляція 4FSK з RRC 0,2 -> 8 кГц, постійна складова і шум -> демодулятор (ysf_demod.c) ->
 *    декодер. Усі кадри, позивний, DG-ID і кожен голосовий блок мають прийти без змін.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "functions/ysf_frame.h"
#include "functions/ysf_demod.h"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } } while (0)

static uint32_t rng = 12345u;
static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
static double gauss(void)
{
	double u1 = ((rnd() & 0xFFFFFF) + 1.0) / 16777217.0, u2 = (rnd() & 0xFFFFFF) / 16777216.0;
	return sqrt(-2.0 * log(u1)) * cos(2.0 * M_PI * u2);
}
static void flip(uint8_t *f, int bit) { f[bit >> 3] ^= (uint8_t)(0x80u >> (bit & 7)); }

/* ---------- кадри як у ysf_modem.c ---------- */
#define NCOMMS 21
static const char *CALL = "UW5ELK";
static uint8_t frames[2 + NCOMMS + 1][120];
static uint8_t vchSent[NCOMMS][5][7];

static void padCall(uint8_t *d, const char *s) { memset(d, ' ', 10); memcpy(d, s, strlen(s)); }
static ysfFich_t fich(int fi, int fn) { ysfFich_t f; memset(&f, 0, sizeof f); f.fi = fi; f.cs = 2; f.cm = 1; f.fn = fn; f.ft = 6; f.dt = YSF_DT_VD2; f.dgid = 17; return f; }

static void buildFrames(void)
{
	uint8_t c1[20], c2[20], dch[10];
	ysfFich_t fi;

	memset(frames[0], 0x77, 120);
	memcpy(c1, "*****EC4SV", 10); padCall(&c1[10], CALL); memset(c2, ' ', 20);
	fi = fich(YSF_FI_HEADER, 0); ysfWriteSyncFich(frames[1], &fi); ysfWriteCsd(frames[1], c1, c2);
	for (int k = 0; k < NCOMMS; k++)
	{
		int fn = k % 7;
		uint8_t *f = frames[2 + k];
		fi = fich(YSF_FI_COMMS, fn); ysfWriteSyncFich(f, &fi);
		if (fn == 0) memcpy(dch, "*****EC4SV", 10); else if (fn == 1) padCall(dch, CALL); else memset(dch, ' ', 10);
		ysfWriteDch(f, dch);
		for (int b = 0; b < 5; b++)
		{
			for (int i = 0; i < 7; i++) vchSent[k][b][i] = (uint8_t)rnd();
			vchSent[k][b][6] &= 0x80;
			ysfWriteVch(f, b, vchSent[k][b]);
		}
	}
	fi = fich(YSF_FI_TERMINATOR, 0); ysfWriteSyncFich(frames[2 + NCOMMS], &fi); ysfWriteCsd(frames[2 + NCOMMS], c1, c2);
}

/* ---------- модулятор: 24 кГц, 5 відліків на символ, RRC 0,2 на 16 символів -> 8 кГц ---------- */
static int16_t *audio;
static int nAudio;

static int lead = 12000;         /* 0,5 с шуму перед сигналом (24 кГц) */
static double toneHz, toneAmp;   /* тон CTCSS ретранслятора під C4FM (частка від крайнього рівня) */

static void modulate(double amp, double noise, double dc, int phase24)
{
	static double h[81];
	const int sps = 5, taps = 81, nsym = (2 + NCOMMS + 1) * 480;
	for (int i = 0; i < taps; i++)
	{
		double t = (i - 40) / (double)sps, a = 0.2, v;
		if (fabs(t) < 1e-9) v = 1.0 - a + 4.0 * a / M_PI;
		else if (fabs(fabs(4.0 * a * t) - 1.0) < 1e-9) v = a / sqrt(2.0) * ((1 + 2 / M_PI) * sin(M_PI / (4 * a)) + (1 - 2 / M_PI) * cos(M_PI / (4 * a)));
		else v = (sin(M_PI * t * (1 - a)) + 4 * a * t * cos(M_PI * t * (1 + a))) / (M_PI * t * (1 - 16 * a * a * t * t));
		h[i] = v;
	}
	/* lead -- відліки 24 кГц шуму перед сигналом */
	int n24 = lead + nsym * sps + 2 * taps + 2400;
	double *x = calloc((size_t)n24, sizeof(double));
	for (int s = 0; s < nsym; s++)
	{
		int byte = frames[s / 480][(s % 480) / 4], dib = (byte >> (6 - 2 * (s % 4))) & 3;
		double lv = (dib == 1) ? 3 : (dib == 0) ? 1 : (dib == 2) ? -1 : -3;
		int at = lead + phase24 + s * sps;
		for (int i = 0; i < taps; i++) x[at + i] += lv * h[i];
	}
	nAudio = n24 / 3;
	audio = malloc((size_t)nAudio * sizeof(int16_t));
	for (int i = 0; i < nAudio; i++)
	{
		double v = x[3 * i] * amp / 3.0 + dc + gauss() * noise * amp + toneAmp * amp * sin(2.0 * M_PI * toneHz * i / 8000.0);
		audio[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
	free(x);
}

/* ---------- приймач як у ysf_modem.c onFrame ---------- */
static int gotHdr, gotTerm, gotComms, vchOk, vchBad, dgBad, callOk;
static uint16_t surv[180];

static void onFrame(const uint8_t f[120], float evm, bool fromLock, void *ctx)
{
	ysfFich_t fi;
	int ge;
	(void)evm; (void)fromLock; (void)ctx;
	if (!ysfReadFich(f, &fi, &ge)) return;
	if (fi.dgid != 17) dgBad++;
	if (fi.fi == YSF_FI_HEADER)
	{
		uint8_t csd[20];
		if (ysfReadCsd(f, 1, csd, surv) && (memcmp(&csd[10], "UW5ELK    ", 10) == 0)) callOk++;
		gotHdr++;
	}
	else if (fi.fi == YSF_FI_TERMINATOR) gotTerm++;
	else if (fi.fi == YSF_FI_COMMS && fi.dt == YSF_DT_VD2)
	{
		int k = gotComms++;
		if (fi.fn == 1)
		{
			uint8_t dch[10];
			if (ysfReadDch(f, dch, surv) && memcmp(dch, "UW5ELK    ", 10) == 0) callOk++;
		}
		if ((k < NCOMMS) && (fi.fn == (k % 7)))
		{
			for (int b = 0; b < 5; b++)
			{
				uint8_t p[7];
				ysfReadVch(f, b, p);
				if (memcmp(p, vchSent[k][b], 7) == 0) vchOk++; else vchBad++;
			}
		}
		else vchBad += 5;
	}
}

static void loop(const char *name, double amp, double noise, double dc, int phase, int chunk, int needAll)
{
	static ysfDemod_t d;
	char m[96];

	gotHdr = gotTerm = gotComms = vchOk = vchBad = dgBad = callOk = 0;
	modulate(amp, noise, dc, phase);
	ysfDemodInit(&d);
	for (int i = 0; i < nAudio; i += chunk) ysfDemodPush(&d, audio + i, (nAudio - i < chunk) ? nAudio - i : chunk, onFrame, NULL);
	free(audio);
	printf("  %-24s header %d  DN %d/%d  голос %d/%d  позивний %d  кінець %d\n", name, gotHdr, gotComms, NCOMMS, vchOk, NCOMMS * 5, callOk, gotTerm);
	if (needAll)
	{
		snprintf(m, sizeof m, "%s: всі кадри", name);
		CHECK(gotHdr == 1 && gotComms == NCOMMS && gotTerm == 1, m);
		snprintf(m, sizeof m, "%s: голос без змін", name);
		CHECK(vchOk == NCOMMS * 5 && vchBad == 0, m);
		snprintf(m, sizeof m, "%s: позивний (header + DCH FN1)", name);
		CHECK(callOk == 1 + (NCOMMS + 5) / 7, m);
		snprintf(m, sizeof m, "%s: DG-ID", name);
		CHECK(dgBad == 0, m);
	}
	else
	{
		/* голосові біти DN поза трійками без захисту: на такому шумі голос хрипить, але кадри й позивний мають приходити */
		snprintf(m, sizeof m, "%s: кадри й позивний", name);
		CHECK(gotHdr == 1 && gotComms >= NCOMMS - 1 && callOk >= 3, m);
	}
}

int main(void)
{
	/* 1. Golay */
	int bad = 0;
	for (int t = 0; t < 20000; t++)
	{
		uint16_t v = (uint16_t)(rnd() & 0xFFF), o;
		uint32_t c = ysfGolay24Encode(v);
		int e = (int)(rnd() % 4);
		for (int k = 0; k < e; k++) c ^= 1u << (1 + rnd() % 23);   /* 23 біти коду (без парності, біт 0) */
		ysfGolay24Decode(c, &o);
		if (o != v) bad++;
	}
	CHECK(bad == 0, "golay <= 3 помилки");

	/* 1b. V/D mode 1 (DT 0): DCH -- CSD1 у першій половині кожного блоку, голос -- 9 байт AMBE формату DMR у другій,
	 * без вибілювання; FICH з DT 0 читається, CSD1 читається тим самим ysfReadCsd(.., 1, ..), що й у header */
	{
		uint8_t f[120], csd1[20], other[20], got[20], ambe[5][9];
		uint16_t surv[180];
		ysfFich_t fi = { 0 }, g;
		int ge, ok = 1;

		memset(f, 0, sizeof(f));
		memcpy(csd1, "ALL       UW5ELK    ", 20);
		memset(other, 0x5A, sizeof(other));
		fi.fi = YSF_FI_COMMS;
		fi.cs = 2;
		fi.fn = 0;
		fi.ft = 2;
		fi.dt = YSF_DT_VD1;
		fi.dgid = 7;
		ysfWriteSyncFich(f, &fi);
		ysfWriteCsd(f, csd1, other);
		for (int b = 0; b < 5; b++)
		{
			for (int k = 0; k < 9; k++)
			{
				ambe[b][k] = (uint8_t)rnd();
			}
			memcpy(&f[30 + 18 * b + 9], ambe[b], 9);   /* на місці другої половини -- голос */
		}
		CHECK(ysfReadFich(f, &g, &ge) && g.dt == YSF_DT_VD1 && g.fi == YSF_FI_COMMS && g.dgid == 7, "V/D1: FICH");
		CHECK(ysfReadCsd(f, 1, got, surv) && memcmp(got, csd1, 20) == 0, "V/D1: DCH = CSD1, позивний");
		for (int b = 0; b < 5; b++)
		{
			ok &= (memcmp(&f[30 + 18 * b + 9], ambe[b], 9) == 0);
		}
		CHECK(ok, "V/D1: голос не зачеплено DCH");
	}

	/* 2. FICH / CSD / DCH з помилками */
	buildFrames();
	{
		uint8_t f[120];
		ysfFich_t g;
		int ge;
		uint8_t csd[20], dch[10];
		memcpy(f, frames[1], 120);
		for (int k = 0; k < 6; k++) flip(f, 40 + 7 * k * 13);
		CHECK(ysfReadFich(f, &g, &ge) && g.fi == YSF_FI_HEADER && g.dgid == 17, "FICH з помилками");
		memcpy(f, frames[1], 120);
		for (int k = 0; k < 6; k++) flip(f, 400 + 61 * k);
		CHECK(ysfReadCsd(f, 1, csd, surv) && memcmp(&csd[10], "UW5ELK", 6) == 0, "CSD1 з помилками");
		memcpy(f, frames[3], 120);
		for (int k = 0; k < 4; k++) flip(f, 240 + 144 * k + 5);
		CHECK(ysfReadDch(f, dch, surv) && memcmp(dch, "UW5ELK", 6) == 0, "DCH FN1 з помилками");
	}

	/* 3. AMBE */
	{
		static const uint8_t SILENCE[9] = { 0xB9, 0xE8, 0x81, 0x52, 0x61, 0x73, 0x00, 0x2A, 0x6B };
		uint8_t a9[9], p[7];
		ysfAmbe49To72(ysfAmbeSilence49, a9);
		CHECK(memcmp(a9, SILENCE, 9) == 0, "тиша YSF = SILENCE_AUDIO DMR");
		bad = 0;
		for (int t = 0; t < 20000; t++)
		{
			uint8_t q[7];
			for (int i = 0; i < 7; i++) q[i] = (uint8_t)rnd();
			q[6] &= 0x80;
			ysfAmbe49To72(q, a9);
			ysfAmbe72To49(a9, p);
			if (memcmp(p, q, 7)) bad++;
		}
		CHECK(bad == 0, "AMBE 49 -> 72 -> 49");
	}

	/* 4. Петля передача -> ефір -> прийом */
	printf("петля (21 кадр DN = 2,1 с голосу):\n");
	loop("чисто", 4000, 0.0, 0, 0, 256, 1);
	loop("шум 5%, DC, зсув фази", 3000, 0.05, -700, 2, 256, 1);
	loop("шум 10%, слабкий", 900, 0.10, 300, 4, 256, 1);
	loop("шматки по 37 відліків", 3000, 0.05, 0, 1, 37, 1);
	loop("шум 25% (на межі)", 3000, 0.25, 0, 3, 256, 0);

	/* 5. Тон CTCSS ретранслятора (0,3 від крайнього рівня): без віднімача кадри губляться; тон шукається ~1 с,
	 *    тому 1,5 с тону перед сигналом (ретранслятор уже передає), частота зсунута на 0,3 % від стандартної */
	printf("тон CTCSS під C4FM:\n");
	toneAmp = 0.3;
	toneHz = 127.3 * 1.003; lead = 36000; loop("127,3 Гц +0,3 %", 3000, 0.05, 0, 0, 256, 1);
	toneHz = 67.0 * 0.997; loop("67,0 Гц -0,3 %", 3000, 0.05, 0, 2, 256, 1);
	toneHz = 250.3; loop("250,3 Гц", 3000, 0.05, 0, 1, 256, 1);
	toneAmp = 0.0; lead = 12000;

	printf("%s (%d)\n", fails ? "ПРОВАЛ" : "OK", fails);
	return fails ? 1 : 0;
}
