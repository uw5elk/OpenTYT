/*
 * test_dmr_pos_pdu.c -- R127-DMRPOS: пакування й розбір Motorola ARS / LRRP (СПРАВЖНІЙ functions/dmr_pos_pdu.c) і
 * розділення білдера SMS на IPv4/UDP + TMS (СПРАВЖНІЙ functions/dmr_sms_pdu.c): SMS -- байт-у-байт як до R127.
 * Еталони -- claude/r126b-lrrp-recon.md §1-§3 (dmrgo MIT, ADN/BM-трафік -- лише байти, RadioFoundry MIT, пораховані).
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "functions/dmr_pos_pdu.h"
#include "functions/dmr_sms_pdu.h"
#include "functions/dmr_sms.h"

static int fails = 0;
#define CHECK(c, ...) do { if (c) { printf("  ok   "); } else { printf("  FAIL "); fails++; } printf(__VA_ARGS__); printf("\n"); } while (0)

static int same(const uint8_t *a, int na, const uint8_t *b, int nb)
{
	if (na != nb) { return 0; }
	return memcmp(a, b, (size_t)na) == 0;
}

static void hexs(const char *t, const uint8_t *p, int n)
{
	printf("       %s:", t);
	for (int i = 0; i < n; i++) { printf(" %02X", p[i]); }
	printf("\n");
}

static int abs32(int32_t v) { return (v < 0) ? -v : v; }

/* Еталони старого dmrSmsPduBuildPlaintext (до R127, база R125-FIX2) -- згенеровано ~/r127/gold.c */
static const uint8_t SMS_GOLD0[48] = {0x45,0x00,0x00,0x30,0x00,0x00,0x00,0x00,0x40,0x11,0x8e,0x38,0x0c,0x26,0xea,0x29,0x0c,0x26,0xea,0x0f,0x0f,0xa7,0x0f,0xa7,0x00,0x1c,0xaf,0xc9,0x00,0x12,0xa0,0x00,0x99,0x04,0x0d,0x00,0x0a,0x00,0x48,0x00,0x65,0x00,0x6c,0x00,0x6c,0x00,0x6f,0x00};
static const uint8_t SMS_GOLD1[50] = {0x45,0x00,0x00,0x32,0x12,0x34,0x00,0x00,0x40,0x11,0x7e,0x35,0x0c,0x26,0xea,0x29,0x0c,0x03,0xe7,0xff,0x0f,0xa7,0x0f,0xa7,0x00,0x1e,0x4a,0xdf,0x00,0x14,0xa0,0x00,0x93,0x04,0x0d,0x00,0x0a,0x00,0x1f,0x04,0x40,0x04,0x38,0x04,0x32,0x04,0x56,0x04,0x42,0x04};
static const uint8_t SMS_GOLD2[40] = {0x45,0x00,0x00,0x28,0x00,0x01,0x00,0x00,0x40,0x11,0xa3,0x19,0x0c,0x26,0xea,0x29,0xe1,0x00,0x00,0x5b,0x0f,0xa7,0x0f,0xa7,0x00,0x14,0x80,0xbd,0x00,0x0a,0xa0,0x00,0x90,0x04,0x0d,0x00,0x0a,0x00,0x41,0x00};
static const uint8_t SMS_GOLD3[326] = {0x45,0x00,0x01,0x46,0x00,0x02,0x00,0x00,0x40,0x11,0x8d,0x20,0x0c,0x26,0xea,0x29,0x0c,0x26,0xea,0x0f,0x0f,0xa7,0x0f,0xa7,0x01,0x32,0x98,0x57,0x01,0x28,0xa0,0x00,0x01,0x04,0x0d,0x00,0x0a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00,0x5a,0x00};


int main(void)
{
	uint8_t o[128];
	int n;

	printf("test_dmr_pos_pdu:\n");

	/* ---------- uintvar ---------- */
	{
		static const uint32_t V[] = { 0, 1, 127, 128, 16383, 16384, 0x7FFFFFFFU, 0xFFFFFFFFU };
		static const int NB[] = { 1, 1, 1, 2, 2, 3, 5, 5 };
		int ok = 1;
		for (int k = 0; k < 8; k++)
		{
			int i = 0;
			uint32_t v;
			n = dmrPosUintvarPut(o, V[k]);
			if ((n != NB[k]) || !dmrPosUintvarGet(o, n, &i, &v) || (v != V[k]) || (i != n)) { ok = 0; printf("       uintvar %u\n", V[k]); }
		}
		CHECK(ok, "uintvar 0/1/127/128/16383/16384/2^31-1/2^32-1: довжина й туди-назад");
		n = dmrPosUintvarPut(o, 128);
		CHECK((n == 2) && (o[0] == 0x81) && (o[1] == 0x00), "uintvar 128 = 81 00 (старша група першою)");
		{
			static const uint8_t cut[] = { 0x81 };
			int i = 0; uint32_t v = 9;
			CHECK(!dmrPosUintvarGet(cut, 1, &i, &v) && (v == 0), "uintvar обрізаний -> 0");
		}
	}

	/* ---------- ARS ---------- */
	{
		static const uint8_t REG[] = { 0x00,0x0C,0xF0,0x20,0x07,'2','5','5','0','3','1','3',0x00,0x00 };
		static const uint8_t DMRGO[] = { 0x00,0x0c,0xf0,0x20,0x07,'3','1','9','1','8','6','8',0x00,0x00 };
		n = dmrPosArsBuildReg(2550313, DMR_POS_ARS_EVENT_INITIAL, o);
		CHECK(same(o, n, REG, sizeof REG), "ARS реєстрація 2550313 Initial = 00 0C F0 20 07 '2550313' 00 00");
		if (!same(o, n, REG, sizeof REG)) { hexs("є", o, n); }
		n = dmrPosArsBuildReg(3191868, DMR_POS_ARS_EVENT_INITIAL, o);
		CHECK(same(o, n, DMRGO, sizeof DMRGO), "ARS еталон dmrgo 3191868");
		n = dmrPosArsBuildReg(2550313, DMR_POS_ARS_EVENT_REFRESH, o);
		CHECK((n == 14) && (o[2] == 0xF0) && (o[3] == 0x40), "ARS Refresh = F0 40");
		n = dmrPosArsBuildReg(91, DMR_POS_ARS_EVENT_INITIAL, o);
		CHECK((n == 9) && (o[0] == 0) && (o[1] == 7) && (o[4] == 2) && (o[5] == '9') && (o[6] == '1'), "ARS короткий ID 91: довжина 7 після поля");
		CHECK(dmrPosArsBuildReg(0, DMR_POS_ARS_EVENT_INITIAL, o) == 0, "ARS ID 0 -> 0");
		CHECK(dmrPosArsBuildReg(2550313, 3, o) == 0, "ARS невідома подія -> 0");
		n = dmrPosArsBuildReg(16777215, DMR_POS_ARS_EVENT_INITIAL, o);
		CHECK((n <= DMR_POS_ARS_MAX) && (o[4] == 8), "ARS найдовший ID 16777215 -- 8 цифр, вміщується в DMR_POS_ARS_MAX");

		uint8_t t, r; uint16_t m;
		static const uint8_t A1[] = { 0x00,0x02,0xBF,0x01 };
		static const uint8_t A2[] = { 0x00,0x02,0xBF,0x01,0x10,0x80 };
		static const uint8_t A3[] = { 0x00,0x02,0xFF,0x00 };
		static const uint8_t A4[] = { 0x00,0x01,0x74 };
		static const uint8_t A5[] = { 0x00,0x02,0xBF,0x04 };
		static const uint8_t A6[] = { 0x00,0x01,0x3F };
		CHECK(dmrPosArsParse(A1, 4, &t, &r, &m) && (t == 0xF) && !r && (m == 30), "ARS 00 02 BF 01 -> ACK, 30 хв");
		CHECK(dmrPosArsParse(A2, 6, &t, &r, &m) && (t == 0xF) && !r && (m == 30), "ARS 00 02 BF 01 10 80 -> хвіст поза довжиною ігнорується");
		CHECK(dmrPosArsParse(A3, 4, &t, &r, &m) && (t == 0xF) && r && (m == 0), "ARS 00 02 FF 00 -> відмова");
		CHECK(dmrPosArsParse(A4, 3, &t, &r, &m) && (t == 0x4) && !r, "ARS 00 01 74 -> Query");
		CHECK(dmrPosArsParse(A5, 4, &t, &r, &m) && (m == 120), "ARS BF 04 -> 2 год");
		CHECK(dmrPosArsParse(A6, 3, &t, &r, &m) && (t == 0xF) && (m == 30), "ARS ACK без октета часу -> 30 хв");
		CHECK(!dmrPosArsParse(A1, 2, &t, &r, &m), "ARS обрізаний -> 0");
	}

	/* ---------- LRRP: запити ---------- */
	{
		dmrPosLrrpReq_t q;
		static const uint8_t BM[] = { 0x09,0x0C,0x22,0x04,0x7F,0xFF,0xFF,0xFF,0x54,0x62,0x57,0x34,0x31,0x3C };
		static const uint8_t TN[] = { 0x09,0x0D,0x22,0x04,0x37,0x27,0x17,0x07,0x50,0x74,0x69,0x34,0x31,0x81,0x2C };
		static const uint8_t ST[] = { 0x0F,0x06,0x22,0x04,0x37,0x27,0x17,0x07 };
		static const uint8_t IM[] = { 0x05,0x08,0x22,0x04,0x7F,0xFF,0xFF,0xFF,0x51,0x52 };
		static const uint8_t LONG[] = { 0x09,0x0E,0x22,0x09,1,2,3,4,5,6,7,8,9,0x34,0x31,0x3C };
		static const uint8_t UNK[] = { 0x09,0x0A,0x22,0x04,1,2,3,4,0x34,0x7E,0x31,0x3C };
		static const uint8_t CUT[] = { 0x09,0x0C,0x22,0x04,0x7F,0xFF };
		static const uint8_t ANS[] = { 0x0B,0x07,0x22,0x04,0x7F,0xFF,0xFF,0xFF,0x38 };
		static const uint8_t SH[] = { 0x05,0x03,0x23,0x2F,0x52 };
		static const uint8_t PR[] = { 0x14,0x03,0x23,0x01,0x3F };
		static const uint8_t EM[] = { 0x09,0x08,0x22,0x01,0x05,0x4A,0x02,0x31,0x3C,0x34 };

		CHECK(dmrPosLrrpParseRequest(BM, sizeof BM, &q) && (q.kind == DMR_POS_REQ_START) && (q.ridLen == 4) &&
				(memcmp(q.rid, "\x7F\xFF\xFF\xFF", 4) == 0) && (q.flags & DMR_POS_REQF_PERIODIC) && (q.intervalS == 60),
				"LRRP запит BM 09 0C 22 04 7FFFFFFF 54 62 57 34 31 3C -> Triggered, periodic, 60 с");
		CHECK(dmrPosLrrpParseRequest(TN, sizeof TN, &q) && (q.kind == DMR_POS_REQ_START) && (q.ridLen == 4) &&
				(memcmp(q.rid, "\x37\x27\x17\x07", 4) == 0) && (q.flags & DMR_POS_REQF_PERIODIC) && (q.intervalS == 172),
				"LRRP TRBO-NET 09 .. 22 04 37271707 50 74 69 34 31 81 2C -> 172 с");
		CHECK(dmrPosLrrpParseRequest(ST, sizeof ST, &q) && (q.kind == DMR_POS_REQ_STOP) && (q.ridLen == 4), "LRRP Stop 0F");
		CHECK(dmrPosLrrpParseRequest(IM, sizeof IM, &q) && (q.kind == DMR_POS_REQ_IMMEDIATE) && (q.ridLen == 4), "LRRP Immediate 05");
		CHECK(dmrPosLrrpParseRequest(LONG, sizeof LONG, &q) && (q.flags & DMR_POS_REQF_RID_LONG) && (q.ridLen == 0) && (q.intervalS == 60),
				"LRRP request-id 9 Б -> прапорець «задовгий» (відповідь 0x0A), решта розібрана");
		CHECK(dmrPosLrrpParseRequest(UNK, sizeof UNK, &q) && (q.flags & DMR_POS_REQF_PERIODIC) && (q.intervalS == 0),
				"LRRP невідомий токен 7E -> кінець розбору, прочитане до нього чинне");
		CHECK(!dmrPosLrrpParseRequest(CUT, sizeof CUT, &q), "LRRP обрізаний request-id -> не запит");
		CHECK(!dmrPosLrrpParseRequest(ANS, sizeof ANS, &q), "LRRP відповідь 0B -- не запит");
		CHECK(dmrPosLrrpParseRequest(SH, sizeof SH, &q) && (q.ridLen == 1) && (q.rid[0] == 0x2F), "LRRP короткий id 23 2F");
		CHECK(dmrPosLrrpParseRequest(PR, sizeof PR, &q) && (q.kind == DMR_POS_REQ_PROTOCOL), "LRRP Protocol 14");
		CHECK(dmrPosLrrpParseRequest(EM, sizeof EM, &q) && (q.flags & DMR_POS_REQF_EMERGENCY), "LRRP умова 4A 02 -> тривога");
		{
			uint8_t d2[sizeof BM + 3];
			memcpy(d2, BM, sizeof BM); d2[sizeof BM] = 0x33; d2[sizeof BM + 1] = 0x33; d2[sizeof BM + 2] = 0x33;
			CHECK(dmrPosLrrpParseRequest(d2, sizeof d2, &q) && !(q.flags & DMR_POS_REQF_ONESHOT), "LRRP хвіст поза довжиною документа не читається");
		}
	}

	/* ---------- LRRP: відповіді й звіти ---------- */
	{
		static const uint8_t RID[] = { 0x7F,0xFF,0xFF,0xFF };
		static const uint8_t ANS[] = { 0x0B,0x07,0x22,0x04,0x7F,0xFF,0xFF,0xFF,0x38 };
		static const uint8_t STP[] = { 0x11,0x07,0x22,0x04,0x7F,0xFF,0xFF,0xFF,0x38 };
		static const uint8_t BAD[] = { 0x0B,0x02,0x37,0x0A };
		static const uint8_t KYIV[] = { 0x0D,0x17,0x22,0x04,0x7F,0xFF,0xFF,0xFF,0x34,0x1F,0xAB,0x0A,0xE7,0x80,0x51,0x47,0xC0,0x52,0x23,0x15,0xB4,0x9D,0x8B,0x0A,0x00 };
		static const uint8_t UNS[] = { 0x0D,0x11,0x22,0x04,0x00,0x00,0x00,0x01,0x51,0x47,0xC0,0x52,0x23,0x15,0xB4,0x9D,0x8B,0x0A,0x00 };
		static const uint8_t NOFIX[] = { 0x07,0x08,0x22,0x04,0x7F,0xFF,0xFF,0xFF,0x37,0x10 };
		static const uint8_t ONE[] = { 0,0,0,1 };
		const uint32_t T_KYIV = 1796481000U;   /* 2026-12-05 14:30:00 UTC */

		n = dmrPosLrrpBuildAnswer(DMR_POS_DOC_START_ANSWER, RID, 4, DMR_POS_RES_OK, o);
		CHECK(same(o, n, ANS, sizeof ANS), "відповідь 0B 07 22 04 7FFFFFFF 38");
		n = dmrPosLrrpBuildAnswer(DMR_POS_DOC_STOP_ANSWER, RID, 4, DMR_POS_RES_OK, o);
		CHECK(same(o, n, STP, sizeof STP), "відповідь на Stop 11 .. 38");
		n = dmrPosLrrpBuildAnswer(DMR_POS_DOC_START_ANSWER, NULL, 0, DMR_POS_RES_BAD, o);
		CHECK(same(o, n, BAD, sizeof BAD), "відмова без id (задовгий) 0B 02 37 0A");
		n = dmrPosLrrpBuildReport(DMR_POS_DOC_TRIG_REPORT, RID, 4, 1, 50450100, 30523400, T_KYIV, o);
		CHECK(same(o, n, KYIV, sizeof KYIV), "звіт Київ 50.4501 N 30.5234 E 2026-12-05 14:30:00 = 0D 17 .. 0A 00 (25 Б)");
		if (!same(o, n, KYIV, sizeof KYIV)) { hexs("є", o, n); }
		n = dmrPosLrrpBuildReport(DMR_POS_DOC_TRIG_REPORT, ONE, 4, 1, 50450100, 30523400, 0, o);
		CHECK(same(o, n, UNS, sizeof UNS), "запасний непрошений: id 00000001, без часу = 0D 11 .. 0A 00");
		n = dmrPosLrrpBuildReport(DMR_POS_DOC_IMM_REPORT, RID, 4, 0, 0, 0, T_KYIV, o);
		CHECK(same(o, n, NOFIX, sizeof NOFIX), "Immediate без позиції: 07 .. 37 10 (нема фіксу)");
		CHECK(DMR_POS_LRRP_MAX >= 2 + 10 + 6 + 11, "DMR_POS_LRRP_MAX вміщує найдовший звіт (id 8 Б, час, позиція)");
		{
			uint8_t id8[8] = { 1,2,3,4,5,6,7,8 };
			n = dmrPosLrrpBuildReport(DMR_POS_DOC_TRIG_REPORT, id8, 8, 1, -89999999, -179999999, T_KYIV, o);
			CHECK((n <= DMR_POS_LRRP_MAX) && (o[1] == n - 2), "найдовший звіт %d Б <= %d", n, DMR_POS_LRRP_MAX);
		}
	}

	/* ---------- Розбір еталонних звітів ---------- */
	{
		static const uint8_t DMRGO[] = { 0x07,0x1a,0x22,0x04,0x24,0x68,0xac,0xe0,0x34,0x1f,0x4d,0xbc,0x77,0x80,0x51,0x11,0x8e,0xcd,0x8d,0x11,0x8a,0xd4,0x7b,0x00,0x63,0x6c,0x00,0x06 };
		static const uint8_t ADN[] = { 0x0D,0x1A,0x22,0x04,0x00,0x00,0x00,0x01,0x34,0x1F,0x97,0x32,0x80,0xC6,0x51,0x4B,0xE8,0xAE,0xD7,0x3B,0x88,0x2B,0x46,0x03,0x52,0x6C,0x02,0x15 };
		uint8_t d; int32_t la = 0, lo = 0;
		CHECK(dmrPosLrrpParseReport(DMRGO, sizeof DMRGO, &d, &la, &lo) && (d == 0x07) && (abs32(la - 12345345) <= 1) && (abs32(lo - 24668866) <= 1),
				"еталон dmrgo 07 1a .. -> 12.345345 / 24.668866 (є %d / %d)", la, lo);
		CHECK(dmrPosLrrpParseReport(ADN, sizeof ADN, &d, &la, &lo) && (d == 0x0D) && (abs32(la - 53373460) <= 5) && (abs32(lo - 83716750) <= 5),
				"еталон ADN (BM) 0D 1A .. -> 53.37346 / 83.71675 (є %d / %d)", la, lo);
		{
			uint8_t tp[5];
			dmrPosTimePack(1640419386U, tp);   /* 2021-12-25 08:03:06 */
			CHECK(memcmp(tp, "\x1F\x97\x32\x80\xC6", 5) == 0, "час 2021-12-25 08:03:06 = 1F 97 32 80 C6 (ADN)");
			dmrPosTimePack(1056958200U, tp);   /* 2003-06-30 07:30:00 */
			CHECK(memcmp(tp, "\x1f\x4d\xbc\x77\x80", 5) == 0, "час 2003-06-30 07:30:00 = 1F 4D BC 77 80 (dmrgo)");
			dmrPosTimePack(1709164800U + 86399U, tp);   /* 2024-02-29 23:59:59 -- високосний */
			{
				uint64_t v = 0;
				for (int i = 0; i < 5; i++) { v = (v << 8) | tp[i]; }
				CHECK(((v >> 26) == 2024) && (((v >> 22) & 0x0F) == 2) && (((v >> 17) & 0x1F) == 29) && (((v >> 12) & 0x1F) == 23) &&
						(((v >> 6) & 0x3F) == 59) && ((v & 0x3F) == 59), "час 2024-02-29 23:59:59 (високосний)");
			}
		}
	}

	/* ---------- Межі координат ---------- */
	{
		CHECK(dmrPosLatRaw(0) == 0 && dmrPosLonRaw(0) == 0, "0° -> 0");
		CHECK(dmrPosLatRaw(90000000) == 0x7FFFFFFFU, "+90° насичується 7FFFFFFF");
		CHECK(dmrPosLatRaw(-90000000) == 0xFFFFFFFFU, "-90°: знаковий біт + 7FFFFFFF");
		CHECK(dmrPosLatRaw(-50450100) == (0x80000000U | 0x47C05223U), "південь: знаковий біт + модуль (не доповнення)");
		CHECK(dmrPosLonRaw(-30523400) == (uint32_t)(-(int32_t)0x15B49D8B), "захід: доповнювальний код");
		CHECK(dmrPosLonRaw(180000000) == 0x7FFFFFFFU && dmrPosLonRaw(-180000000) == 0x80000000U, "±180° насичуються");
		CHECK(dmrPosLatRaw(-1) == 0x80000018U, "-0.000001° -- південь");
		int ok = 1;
		static const int32_t P[] = { 0, 1, -1, 45000000, -45000000, 89999999, -89999999, 50450100, -33868820 };
		for (unsigned k = 0; k < sizeof P / sizeof P[0]; k++)
		{
			if (abs32(dmrPosLatMicro(dmrPosLatRaw(P[k])) - P[k]) > 1) { ok = 0; printf("       lat %d\n", P[k]); }
			if (abs32(dmrPosLonMicro(dmrPosLonRaw(P[k] * 2)) - P[k] * 2) > 1) { ok = 0; printf("       lon %d\n", P[k] * 2); }
		}
		CHECK(ok, "туди-назад широта/довгота в межах 1 µ°");
	}

	/* ---------- SMS: IPv4/UDP + TMS -- байт-у-байт як до R127 ---------- */
	{
		char big[DMR_SMS_TEXT_MAX];
		memset(big, 'Z', sizeof big);
		uint8_t s[400];
		n = dmrSmsPduBuildPlaintext("Hello", 5, 0x26EA29, 0x26EA0F, 0, 0x99, 0, s);
		CHECK(same(s, n, SMS_GOLD0, sizeof SMS_GOLD0), "SMS «Hello» = як до R127");
		n = dmrSmsPduBuildPlaintext("\xcf\xf0\xe8\xe2\xb3\xf2", 6, 2550313, 255999, 0, 0x93, 0x1234, s);
		CHECK(same(s, n, SMS_GOLD1, sizeof SMS_GOLD1), "SMS кирилиця на 255999 = як до R127");
		n = dmrSmsPduBuildPlaintext("A", 1, 2550313, 91, 1, 0x90, 1, s);
		CHECK(same(s, n, SMS_GOLD2, sizeof SMS_GOLD2), "SMS групове = як до R127");
		n = dmrSmsPduBuildPlaintext(big, DMR_SMS_TEXT_MAX, 0x26EA29, 0x26EA0F, 0, 1, 2, s);
		CHECK(same(s, n, SMS_GOLD3, sizeof SMS_GOLD3), "SMS найдовше (%d симв.) = як до R127", DMR_SMS_TEXT_MAX);

		/* ARS у IPv4/UDP 4005: 20 + 8 + 14 = 42 Б, порти src = dst */
		uint8_t ars[16];
		int an = dmrPosArsBuildReg(2550313, DMR_POS_ARS_EVENT_INITIAL, ars);
		n = dmrSmsPduBuildIpUdp(ars, an, 2550313, 255999, 0, 4005, 7, s);
		CHECK((n == 42) && (s[9] == 0x11) && (s[20] == 0x0F) && (s[21] == 0xA5) && (s[22] == 0x0F) && (s[23] == 0xA5) &&
				(s[24] == 0) && (s[25] == 22) && (memcmp(&s[28], ars, an) == 0) && (s[16] == 12) && (s[17] == 0x03) && (s[18] == 0xE7) && (s[19] == 0xFF),
				"ARS у IPv4/UDP: 42 Б, порти 4005/4005, UDP 22, адресат 12.3.231.255 (255999)");
		{
			/* контрольна сума IPv4 і UDP сходяться (як у SMS) */
			uint32_t c = 0;
			for (int i = 0; i < 20; i += 2) { c += (uint32_t)((s[i] << 8) | s[i + 1]); }
			while (c >> 16) { c = (c & 0xFFFF) + (c >> 16); }
			CHECK(c == 0xFFFF, "ARS: контрольна сума IPv4 сходиться");
			c = 0;
			for (int i = 12; i < 20; i += 2) { c += (uint32_t)((s[i] << 8) | s[i + 1]); }
			c += 17U + (uint32_t)(n - 20);
			for (int i = 20; i < n; i += 2) { c += (uint32_t)((s[i] << 8) | ((i + 1 < n) ? s[i + 1] : 0)); }
			while (c >> 16) { c = (c & 0xFFFF) + (c >> 16); }
			CHECK(c == 0xFFFF, "ARS: контрольна сума UDP сходиться");
		}
	}

	printf("%s (%d FAIL)\n", fails ? "ПРОВАЛ" : "OK", fails);
	return fails ? 1 : 0;
}
