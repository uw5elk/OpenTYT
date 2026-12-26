/*
 * ysf_wiresx.c -- див. ysf_wiresx.h. Власна реалізація за описом формату (opentyt/wiresx/ANALYSIS.md).
 */
#if defined(WIRESX_ENABLED) || !defined(STM32F405xx)   /* прошивка -- лише з ENABLE_WIRESX=1; хост-тест -- завжди */
#include "functions/ysf_wiresx.h"
#include "functions/ysf_frame.h"
#include "functions/ysf_pos.h"   /* тіло позиції в маяку Group Monitor */
#include <string.h>

#if defined(STM32F405xx)
#define WX_FAR __attribute__((section(".sfr_test_text")))
#else
#define WX_FAR
#endif

static const uint8_t C_DX[3]     = { 0x5D, 0x71, 0x5F };
static const uint8_t C_CONN[3]   = { 0x5D, 0x23, 0x5F };
static const uint8_t C_DISC[3]   = { 0x5D, 0x2A, 0x5F };
static const uint8_t C_ALL[3]    = { 0x5D, 0x66, 0x5F };
static const uint8_t R_DX[4]     = { 0x5D, 0x51, 0x5F, 0x26 };   /* коротка форма (шлюз хотспота) */
static const uint8_t R_LINK[4]   = { 0x5D, 0x41, 0x5F, 0x26 };
static const uint8_t R_DXL[4]    = { 0x5D, 0x52, 0x5F, 0x26 };   /* довга форма (вузол ретранслятора Yaesu): ті самі поля на 18 байт далі */
static const uint8_t R_LINKL[4]  = { 0x5D, 0x42, 0x5F, 0x26 };
static const uint8_t R_LIST[4]   = { 0x5D, 0x46, 0x5F, 0x26 };

#define WX_MODEL_BYTE  0x27u    /* байт моделі після коду команди: так шле рація Yaesu (записи RadioFoundry); YSFGateway його не читає */

static WX_FAR uint8_t sum8(const uint8_t *p, int n)
{
	uint8_t s = 0;

	for (int i = 0; i < n; i++)
	{
		s = (uint8_t)(s + p[i]);
	}
	return s;
}

static WX_FAR void put3(uint8_t *p, uint16_t v)
{
	if (v > 999u)
	{
		v = 999u;
	}
	p[0] = (uint8_t)('0' + (v / 100u));
	p[1] = (uint8_t)('0' + ((v / 10u) % 10u));
	p[2] = (uint8_t)('0' + (v % 10u));
}

WX_FAR int wxMakeRequest(uint8_t out[WX_REQ_MAX], wxCmd_t cmd, const char *arg, uint16_t start, uint8_t seq)
{
	int len = 20;
	int end;

	memset(out, ' ', WX_REQ_MAX);
	out[0] = seq;
	out[4] = WX_MODEL_BYTE;
	switch (cmd)
	{
		case WX_CMD_DX:
			memcpy(&out[1], C_DX, 3);
			end = 15;
			break;
		case WX_CMD_CONNECT:
			memcpy(&out[1], C_CONN, 3);
			for (int i = 0; i < WX_ROOM_ID_LEN; i++)
			{
				out[5 + i] = (arg && arg[i]) ? (uint8_t)arg[i] : (uint8_t)'0';
			}
			end = 15;
			break;
		case WX_CMD_DISCONNECT:
			memcpy(&out[1], C_DISC, 3);
			end = 15;
			break;
		case WX_CMD_LIST:
			memcpy(&out[1], C_ALL, 3);
			out[5] = '0';
			out[6] = '1';
			put3(&out[7], start);
			end = 15;
			break;
		case WX_CMD_SEARCH:
		default:
			memcpy(&out[1], C_ALL, 3);
			out[5] = '1';
			out[6] = '1';
			if (start > 1u)
			{
				put3(&out[7], start);   /* перша сторінка -- три пропуски, як у рації Yaesu */
			}
			for (int i = 0; i < WX_ROOM_NAME_LEN; i++)   /* назва великими літерами, доповнена пропусками */
			{
				char c = (arg && arg[i]) ? arg[i] : ' ';

				if ((c >= 'a') && (c <= 'z'))
				{
					c = (char)(c - 'a' + 'A');
				}
				if ((unsigned char)c < 0x20u || (unsigned char)c > 0x7Eu)
				{
					c = ' ';
				}
				if (arg && !arg[i])
				{
					arg = NULL;
					c = ' ';
				}
				out[10 + i] = (uint8_t)c;
			}
			end = 26;
			len = 60;
			break;
	}
	out[end] = 0x03;
	out[end + 1] = sum8(out, end + 1);
	for (int i = end + 2; i < len; i++)
	{
		out[i] = 0x00;
	}
	return len;
}

static WX_FAR int lastFn(int len)
{
	return (len <= 20) ? 1 : (1 + ((len - 20 + 39) / 40));
}

WX_FAR int wxFrameCount(int len)
{
	return lastFn(len) + 3;   /* заголовок, FN 0..FT, термінатор */
}

static WX_FAR void padCall(uint8_t *d, const char *src)
{
	memset(d, ' ', 10);
	for (int i = 0; (i < 10) && src && src[i]; i++)
	{
		d[i] = (uint8_t)src[i];
	}
}

WX_FAR void wxMakeFrame(uint8_t f[120], const uint8_t *msg, int len, int idx, const char *myCall, const char rid[5], uint8_t dgid)
{
	ysfFich_t fi;
	uint8_t d1[20], d2[20];
	int ft = lastFn(len);

	memset(&fi, 0, sizeof(fi));
	fi.cs = 2;
	fi.cm = 1;
	fi.dt = YSF_DT_DATA_FR;
	fi.dgid = dgid;
	fi.ft = (uint8_t)ft;
	memcpy(d1, "*****", 5);          /* CSD1: адресат (група + Radio ID), джерело */
	memcpy(&d1[5], rid, 5);
	padCall(&d1[10], myCall);
	memset(d2, ' ', 20);             /* CSD2: downlink / uplink -- порожні */

	if (idx == 0)
	{
		fi.fi = YSF_FI_HEADER;
		fi.fn = 0;
	}
	else if (idx >= (ft + 2))
	{
		fi.fi = YSF_FI_TERMINATOR;
		fi.fn = (uint8_t)ft;
	}
	else
	{
		int fn = idx - 1;

		fi.fi = YSF_FI_COMMS;
		fi.fn = (uint8_t)fn;
		if (fn == 1)
		{
			memset(d1, ' ', 20);         /* CSD3: Radio ID */
			memcpy(d1, rid, 5);
			memcpy(d2, msg, 20);
		}
		else if (fn >= 2)
		{
			int off = 20 + ((fn - 2) * 40);

			memcpy(d1, &msg[off], 20);
			memcpy(d2, &msg[off + 20], 20);
		}
	}
	ysfWriteSyncFich(f, &fi);
	ysfWriteCsd(f, d1, d2);
}

WX_FAR void wxRxStart(wxRx_t *rx)
{
	memset(rx->buf, 0, sizeof(rx->buf));
	rx->len = 0;
	rx->frames = 0;
	rx->bad = 0;
	rx->lastBn = 0;
	rx->wrap = 0;
	rx->active = 1;
}

static WX_FAR void put(wxRx_t *rx, uint32_t off, const uint8_t *src, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++)
	{
		if ((off + i) < WX_RX_MAX)
		{
			rx->buf[off + i] = src[i];
		}
	}
	if ((off + n) > rx->len)
	{
		rx->len = (uint16_t)(((off + n) < WX_RX_MAX) ? (off + n) : WX_RX_MAX);
	}
}

/* Місце даних кадру (BN, FN) у повідомленні: у блоці 0 -- 20 + 6 x 40 = 260 байт, у кожному наступному -- 19 + 6 x 40 = 259. */
WX_FAR void wxRxComms(wxRx_t *rx, uint8_t bn, uint8_t fn, const uint8_t d1[20], bool ok1, const uint8_t d2[20], bool ok2)
{
	uint32_t base, first, blk;

	if ((rx->active == 0u) || (fn > 7u))
	{
		return;
	}
	if (bn < rx->lastBn)
	{
		rx->wrap = (uint8_t)(rx->wrap + 4u);
	}
	rx->lastBn = bn;
	if (fn == 0u)
	{
		return;
	}
	blk = (uint32_t)bn + rx->wrap;
	base = (blk == 0u) ? 0u : (260u + ((blk - 1u) * 259u));
	first = (blk == 0u) ? 20u : 19u;
	rx->frames++;
	if (fn == 1u)
	{
		if (ok2)
		{
			put(rx, base, (blk == 0u) ? d2 : &d2[1], first);
		}
		else
		{
			rx->bad++;
		}
		return;
	}
	if (ok1)
	{
		put(rx, base + first + ((uint32_t)(fn - 2u) * 40u), d1, 20);
	}
	if (ok2)
	{
		put(rx, base + first + ((uint32_t)(fn - 2u) * 40u) + 20u, d2, 20);
	}
	if (!ok1 || !ok2)
	{
		rx->bad++;
	}
}

WX_FAR bool wxRxFinish(wxRx_t *rx, wxReply_t *out)
{
	bool ok;

	if (rx->active == 0u)
	{
		return false;
	}
	rx->active = 0;
	ok = wxParse(rx->buf, rx->len, out);
	return ok;
}

static WX_FAR void copyStr(char *dst, const uint8_t *src, int n)
{
	int last = -1;

	for (int i = 0; i < n; i++)
	{
		uint8_t c = src[i];

		dst[i] = ((c >= 0x20u) && (c <= 0x7Eu)) ? (char)c : ' ';
		if (dst[i] != ' ')
		{
			last = i;
		}
	}
	dst[last + 1] = 0;   /* без пропусків у кінці */
}

/* Стан двома цифрами: «12» без кімнати, «13» (шлюз) і «15» (вузол Yaesu) -- у кімнаті, «10» -- кімнати нема / офлайн, «11» -- зайнято. */
static WX_FAR uint8_t stateOf(uint8_t c0, uint8_t c1)
{
	(void)c0;
	switch (c1)
	{
		case '0': return WX_ST_OFFLINE;
		case '1': return WX_ST_BUSY;
		case '2': return WX_ST_UNLINKED;
		case '3':
		case '5': return WX_ST_LINKED;
		default:  return WX_ST_UNKNOWN;
	}
}

static WX_FAR uint16_t num3(const uint8_t *p)
{
	uint16_t v = 0;

	for (int i = 0; i < 3; i++)
	{
		if ((p[i] < '0') || (p[i] > '9'))
		{
			return 0;
		}
		v = (uint16_t)(v * 10u + (p[i] - '0'));
	}
	return v;
}

WX_FAR int wxGmMake(uint8_t out[WX_REQ_MAX], uint8_t seq)
{
	memset(out, 0, WX_REQ_MAX);
	out[0] = seq;
	out[1] = 0x47u;
	out[2] = 0x61u;
	out[3] = 0x5Fu;
	out[4] = 0x2Bu;
	out[5] = '0';
	out[6] = 0x03u;
	out[7] = sum8(out, 7);
	return 8;
}

WX_FAR bool wxGmParse(const uint8_t *msg, int len, wxGm_t *out)
{
	int end = -1;

	memset(out, 0, sizeof(*out));
	if ((len < 7) || (msg[1] != 0x47u) || (msg[3] != 0x5Fu) || (msg[2] < 0x61u) || (msg[2] > 0x64u))
	{
		return false;
	}
	for (int i = len - 2; i >= 5; i--)
	{
		if ((msg[i] == 0x03u) && (sum8(msg, i + 1) == msg[i + 1]))
		{
			end = i;
			break;
		}
	}
	if (end < 0)
	{
		return false;
	}
	out->type = msg[2];
	out->model = msg[4];
	if (((msg[2] == 0x62u) || (msg[2] == 0x64u)) && (end >= 17))
	{
		out->hasPos = ysfPosBody(msg, &out->lat, &out->lon);
	}
	return true;
}

WX_FAR bool wxParse(const uint8_t *msg, int len, wxReply_t *out)
{
	int end = -1;

	memset(out, 0, sizeof(*out));
	out->kind = WX_REPLY_BAD;
	/* кінець: перший 0x03 з кінця, за яким іде правильна сума */
	for (int i = len - 2; i >= 4; i--)
	{
		if ((msg[i] == 0x03u) && (sum8(msg, i + 1) == msg[i + 1]))
		{
			end = i;
			break;
		}
	}
	if (end < 0)
	{
		return false;
	}

	{
		int o = -1;

		if ((memcmp(&msg[1], R_DX, 4) == 0) || (memcmp(&msg[1], R_LINK, 4) == 0))
		{
			o = 0;
		}
		else if ((memcmp(&msg[1], R_DXL, 4) == 0) || (memcmp(&msg[1], R_LINKL, 4) == 0))
		{
			o = 18;   /* [5..16] -- позиція вузла, [17..22] -- невідомо */
		}
		if (o >= 0)
		{
			if (end < (60 + o))
			{
				return false;
			}
			out->kind = ((msg[2] == R_DX[1]) || (msg[2] == R_DXL[1])) ? WX_REPLY_DX : WX_REPLY_LINK;
			copyStr(out->nodeId, &msg[5 + o], WX_ROOM_ID_LEN);
			copyStr(out->node, &msg[10 + o], WX_NODE_LEN);
			out->state = stateOf(msg[34 + o], msg[35 + o]);
			if (out->state == WX_ST_LINKED)
			{
				copyStr(out->room.id, &msg[36 + o], WX_ROOM_ID_LEN);
				copyStr(out->room.name, &msg[41 + o], WX_ROOM_NAME_LEN);
				copyStr(out->room.users, &msg[57 + o], 3);
			}
			return true;
		}
	}

	if (memcmp(&msg[1], R_LIST, 4) == 0)
	{
		int off = 29;

		if (end < 29)
		{
			return false;
		}
		out->kind = WX_REPLY_LIST;
		copyStr(out->nodeId, &msg[7], WX_ROOM_ID_LEN);
		copyStr(out->node, &msg[12], WX_NODE_LEN);
		if ((msg[5] == '0') && (msg[6] == '1'))
		{
			out->total = 0;   /* пошук: нічого не знайдено */
			return true;
		}
		out->total = num3(&msg[25]);
		{
			/* на сторінці: [23..24]; вузол може доповнити сторінку до 20 порожніми записами -- кінець на першому без номера */
			uint8_t onPage = (uint8_t)(((msg[23] >= '0') && (msg[23] <= '9') && (msg[24] >= '0') && (msg[24] <= '9')) ? (((msg[23] - '0') * 10) + (msg[24] - '0')) : WX_LIST_MAX);

			while (((off + 50) <= end) && (out->count < WX_LIST_MAX) && (out->count < onPage))
			{
				const uint8_t *e = &msg[off];
				wxRoom_t *r;

				if ((e[1] < '0') || (e[1] > '9'))
				{
					break;
				}
				r = &out->list[out->count++];
				copyStr(r->id, &e[1], WX_ROOM_ID_LEN);
				copyStr(r->name, &e[6], WX_ROOM_NAME_LEN);
				copyStr(r->users, &e[22], 3);
				off += 50;
			}
		}
		return true;
	}
	return false;
}

#endif
