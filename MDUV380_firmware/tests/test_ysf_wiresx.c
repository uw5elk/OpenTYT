/*
 * test_ysf_wiresx.c -- запити й відповіді WIRES-X (functions/ysf_wiresx.c).
 * Формат перевірено 2026-12-25 локальною збіркою розбору й складання з YSFGateway (поза репозиторієм):
 * усі 5 запитів розпізнано, відповіді DX / підключення / список із 20 кімнат розібрано. Тут -- петля своїм кодом.
 */
#include <stdio.h>
#include <string.h>
#include "functions/ysf_wiresx.h"
#include "functions/ysf_frame.h"
#include "functions/ysf_pos.h"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } } while (0)

static uint8_t sum8(const uint8_t *p, int n) { uint8_t s = 0; for (int i = 0; i < n; i++) s = (uint8_t)(s + p[i]); return s; }

/* Розібрати пакет запиту так, як вузол: Data2 кадру FN 1, далі Data1/Data2 кадрів FN >= 2. */
static int decodeRequest(uint8_t frames[][120], int n, uint8_t cmd[100])
{
	uint16_t surv[180];
	int got = 0;

	memset(cmd, 0, 100);
	for (int i = 0; i < n; i++)
	{
		ysfFich_t f; int ge;
		if (!ysfReadFich(frames[i], &f, &ge)) return -1;
		if (f.dt != YSF_DT_DATA_FR) return -2;
		if ((i == 0) && (f.fi != YSF_FI_HEADER)) return -3;
		if ((i == n - 1) && (f.fi != YSF_FI_TERMINATOR)) return -4;
		if ((f.fi != YSF_FI_COMMS) || (f.fn == 0)) continue;
		if (f.fn == 1) { if (!ysfReadCsd(frames[i], 2, cmd, surv)) return -5; got = 20; }
		else { if (!ysfReadCsd(frames[i], 1, &cmd[20 + (f.fn - 2) * 40], surv) || !ysfReadCsd(frames[i], 2, &cmd[40 + (f.fn - 2) * 40], surv)) return -6; got = 60 + (f.fn - 2) * 40; }
	}
	return got;
}

static void testRequests(void)
{
	uint8_t msg[WX_REQ_MAX], frames[8][120], cmd[100];
	int len, n;

	len = wxMakeRequest(msg, WX_CMD_CONNECT, "40208", 0, 9);
	CHECK(len == 20, "connect len");
	CHECK(msg[0] == 9 && msg[1] == 0x5D && msg[2] == 0x23 && msg[3] == 0x5F && !memcmp(&msg[5], "40208", 5), "connect bytes");
	CHECK(msg[15] == 0x03 && msg[16] == sum8(msg, 16), "connect end");
	n = wxFrameCount(len);
	CHECK(n == 4, "connect frames");
	for (int i = 0; i < n; i++) wxMakeFrame(frames[i], msg, len, i, "UW5ELK", "AB123", 0);
	CHECK(decodeRequest(frames, n, cmd) == 20 && !memcmp(cmd, msg, 20), "connect decode");

	len = wxMakeRequest(msg, WX_CMD_SEARCH, "ukr", 1, 2);
	CHECK(len == 60 && wxFrameCount(len) == 5, "search size");
	CHECK(msg[4] == 0x27 && !memcmp(&msg[5], "11   UKR             ", 21) && msg[26] == 0x03 && msg[27] == sum8(msg, 27), "search bytes");
	len = wxMakeRequest(msg, WX_CMD_SEARCH, "ukr", 21, 2);
	CHECK(!memcmp(&msg[5], "11021UKR", 8), "search page 2");
	len = wxMakeRequest(msg, WX_CMD_SEARCH, "ukr", 1, 2);
	n = wxFrameCount(len);
	for (int i = 0; i < n; i++) wxMakeFrame(frames[i], msg, len, i, "UW5ELK", "AB123", 0);
	CHECK(decodeRequest(frames, n, cmd) == 60 && !memcmp(cmd, msg, 60), "search decode");

	len = wxMakeRequest(msg, WX_CMD_LIST, NULL, 21, 3);
	CHECK(!memcmp(&msg[5], "01021", 5), "list start");
	len = wxMakeRequest(msg, WX_CMD_DX, NULL, 0, 4);
	CHECK(msg[2] == 0x71 && msg[15] == 0x03, "dx");
	len = wxMakeRequest(msg, WX_CMD_DISCONNECT, NULL, 0, 5);
	CHECK(msg[2] == 0x2A && msg[15] == 0x03, "disc");
}

/* Відповідь вузла кадрами Data FR: блоки по 8 кадрів (FN 0..7), BN -- 2 біти. */
static void feedReply(wxRx_t *rx, const uint8_t *msg, int len, int drop)
{
	uint8_t frame[120], d1[20], d2[20], csd[20];
	uint16_t surv[180];
	int off = 0, fn = 0, bn = 0, idx = 0;
	ysfFich_t fi;

	memset(&fi, 0, sizeof(fi));
	fi.cs = 2; fi.dt = YSF_DT_DATA_FR;
	memset(csd, ' ', 20);
	fi.fi = YSF_FI_HEADER;
	ysfWriteSyncFich(frame, &fi); ysfWriteCsd(frame, csd, csd);
	wxRxStart(rx);
	fi.fi = YSF_FI_COMMS;
	while (off < len)
	{
		memcpy(d1, csd, 20); memcpy(d2, csd, 20);
		if (fn == 1) { if (bn == 0) { memcpy(d2, &msg[off], 20); off += 20; } else { d2[0] = 0; memcpy(&d2[1], &msg[off], 19); off += 19; } }
		else if (fn >= 2) { memcpy(d1, &msg[off], 20); memcpy(d2, &msg[off + 20], 20); off += 40; }
		fi.fn = (uint8_t)fn; fi.bn = (uint8_t)(bn & 3);
		ysfWriteSyncFich(frame, &fi); ysfWriteCsd(frame, d1, d2);
		if (idx++ != drop)
		{
			ysfFich_t f; int ge; bool o1, o2;
			CHECK(ysfReadFich(frame, &f, &ge), "reply fich");
			o1 = ysfReadCsd(frame, 1, d1, surv); o2 = ysfReadCsd(frame, 2, d2, surv);
			wxRxComms(rx, f.bn, f.fn, d1, o1, d2, o2);
		}
		if (++fn >= 8) { fn = 0; bn++; }
	}
}

static void fill(uint8_t *p, const char *s, int n) { for (int i = 0; i < n; i++) p[i] = (s && *s) ? (uint8_t)*s++ : ' '; }

static void testReplies(void)
{
	static uint8_t msg[1200];
	static wxRx_t rx;
	wxReply_t r;

	memset(msg, ' ', 160); msg[0] = 1; memcpy(&msg[1], "\x5D\x51\x5F\x26", 4); fill(&msg[5], "12345", 5); fill(&msg[10], "UW5ELK-ND", 10);
	msg[34] = '1'; msg[35] = '3'; fill(&msg[36], "40208", 5); fill(&msg[41], "UA-UKRAINE", 16); fill(&msg[57], "012", 3);
	msg[127] = 0x03; msg[128] = sum8(msg, 128); memset(&msg[129], 0, 31);
	feedReply(&rx, msg, 140, -1);
	CHECK(wxRxFinish(&rx, &r) && r.kind == WX_REPLY_DX && r.state == WX_ST_LINKED, "dx reply");
	CHECK(!strcmp(r.room.id, "40208") && !strcmp(r.room.name, "UA-UKRAINE") && !strcmp(r.room.users, "012") && !strcmp(r.node, "UW5ELK-ND"), "dx fields");
	feedReply(&rx, msg, 140, 2);
	CHECK(!wxRxFinish(&rx, &r), "dx reply with a lost frame must fail");

	/* довга форма вузла ретранслятора Yaesu: ті самі поля на 18 байт далі, стан «15» */
	memset(msg, ' ', 160); msg[0] = 1; memcpy(&msg[1], "\x5D\x52\x5F\x26", 4); fill(&msg[23], "54321", 5); fill(&msg[28], "UR0RPT", 10);
	msg[52] = '1'; msg[53] = '5'; fill(&msg[54], "21080", 5); fill(&msg[59], "KYIV-ROOM", 16); fill(&msg[75], "003", 3);
	msg[140] = 0x03; msg[141] = sum8(msg, 141); memset(&msg[142], 0, 18);
	feedReply(&rx, msg, 160, -1);
	CHECK(wxRxFinish(&rx, &r) && r.kind == WX_REPLY_DX && r.state == WX_ST_LINKED && !strcmp(r.room.name, "KYIV-ROOM") && !strcmp(r.node, "UR0RPT") && !strcmp(r.nodeId, "54321"), "dx long form");
	msg[53] = '2'; msg[141] = sum8(msg, 141);
	feedReply(&rx, msg, 160, -1);
	CHECK(wxRxFinish(&rx, &r) && r.state == WX_ST_UNLINKED && r.room.name[0] == 0, "dx long form, no room");

	memset(msg, 0, sizeof(msg)); msg[0] = 2; memcpy(&msg[1], "\x5D\x46\x5F\x26", 4); msg[5] = '2'; msg[6] = '1';
	fill(&msg[7], "12345", 5); fill(&msg[12], "UW5ELK-ND", 10); memcpy(&msg[22], "020999", 6); msg[28] = 0x0D;
	int off = 29;
	for (int j = 0; j < 20; j++, off += 50)
	{
		char id[8], nm[20];
		memset(&msg[off], ' ', 50); msg[off] = '5'; sprintf(id, "%05d", 30000 + j); sprintf(nm, "ROOM-%02d", j);
		fill(&msg[off + 1], id, 5); fill(&msg[off + 6], nm, 16); fill(&msg[off + 22], "007", 3); msg[off + 49] = 0x0D;
	}
	msg[off] = 0x03; msg[off + 1] = sum8(msg, off + 1);
	feedReply(&rx, msg, off + 2 + 40, -1);
	CHECK(wxRxFinish(&rx, &r) && r.kind == WX_REPLY_LIST && r.count == 20 && r.total == 999, "list reply");
	CHECK(!strcmp(r.list[19].name, "ROOM-19") && !strcmp(r.list[19].id, "30019") && !strcmp(r.list[0].users, "007"), "list fields (blocks past BN 3)");
	memcpy(&msg[22], "003999", 6);   /* на сторінці 3 -- решта порожні */
	msg[off + 1] = sum8(msg, off + 1);
	feedReply(&rx, msg, off + 2 + 40, -1);
	CHECK(wxRxFinish(&rx, &r) && r.count == 3, "list page count");
}

int main(void)
{
	/* Group Monitor: маяк з позицією (тіло як у голосі DN, рід 0x47) і без неї; голос, кімнати й текст -- не маяк */
	{
		uint8_t m[24], n[8] = { 0x01, 0x47, 0x61, 0x5F, 0x2B, 0x03, 0 };
		wxGm_t g;
		int32_t lat = 504501000, lon = 305234000;

		memset(m, 0, sizeof(m));
		ysfPosPut(lat, lon, 3, m);
		m[1] = 0x47;
		m[19] = sum8(m, 19);
		CHECK(wxGmParse(m, 24, &g) && g.hasPos && g.type == 0x62 && g.model == 0x2B, "GM: маяк з позицією");
		CHECK((g.lat > lat - 2000) && (g.lat < lat + 2000) && (g.lon > lon - 2000) && (g.lon < lon + 2000), "GM: позиція");
		n[6] = sum8(n, 6);
		CHECK(wxGmParse(n, 8, &g) && !g.hasPos && g.type == 0x61, "GM: маяк без позиції");
		n[1] = 0x22; n[6] = sum8(n, 6);
		CHECK(!wxGmParse(n, 8, &g), "GM: голос DN -- не маяк");
		n[1] = 0x47; n[2] = 0x65; n[6] = sum8(n, 6);
		CHECK(!wxGmParse(n, 8, &g), "GM: текстове повідомлення -- не маяк");
		n[2] = 0x61; n[6] ^= 1;
		CHECK(!wxGmParse(n, 8, &g), "GM: зіпсована сума");
	}

	testRequests();
	testReplies();
	if (fails) { printf("test_ysf_wiresx: %d FAIL\n", fails); return 1; }
	printf("test_ysf_wiresx: OK\n");
	return 0;
}
