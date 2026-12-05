/*
 * dmr_pos_pdu.c -- R127-DMRPOS: пакування й розбір Motorola ARS і LRRP (див. dmr_pos_pdu.h).
 *
 * Запозичено (MIT, з атрибуцією -- THIRD_PARTY_NOTICES.md):
 *  - RadioFoundry, core/dmr/dmrLrrp.c (Copyright (c) 2026 The RadioFoundry Authors): uintvar, перелік токенів запиту й те, що
 *    невідомий токен закінчує розбір, echo request-id токеном 22, цілочисельне кодування координат з насиченням, радіус «0A 00»;
 *    core/dmr/dmrData.c dmrDataBuildARS*: розкладка реєстрації.
 *  - dmrgo (MIT, Copyright 2023-2026 Jacob McSwain), v2/mototrbo/ars, lrrp, internal/wire: поле довжини ARS = октети після нього, події Initial/Refresh,
 *    час оновлення в одиницях 30 хв, пакування часу (токен 34).
 * Код переписано під OpenGD77 (C99, без float, без глобального стану); поведінка перевірена еталонами з r126b у tests/test_dmr_pos_pdu.c.
 */
#include "functions/dmr_pos_pdu.h"
#include "functions/dmr_pos.h"

/* Лише в збірці з маяком (DMR_POS) і в хостових тестах: типова й інші збірки цього файла не бачать. */
#if defined(DMR_POS) || defined(DMR_POS_HOST_TEST)
#include <string.h>

/* ---------- uintvar ---------- */

int dmrPosUintvarPut(uint8_t *out, uint32_t v)
{
	uint8_t tmp[5];
	int n = 0;

	do
	{
		tmp[n++] = (uint8_t)(v & 0x7FU);
		v >>= 7;
	} while (v != 0U);

	for (int i = 0; i < n; i++)
	{
		out[i] = (uint8_t)(tmp[n - 1 - i] | ((i < (n - 1)) ? 0x80U : 0x00U));
	}
	return n;
}

int dmrPosUintvarGet(const uint8_t *p, int len, int *i, uint32_t *v)
{
	uint32_t r = 0U;

	for (int n = 0; n < 5; n++)
	{
		if (*i >= len)
		{
			break;
		}
		uint8_t b = p[(*i)++];
		r = (r << 7) | (uint32_t)(b & 0x7FU);
		if ((b & 0x80U) == 0U)
		{
			*v = r;
			return 1;
		}
	}
	*v = 0U;
	return 0;
}

/* ---------- ARS ---------- */

int dmrPosArsBuildReg(uint32_t id, uint8_t event, uint8_t *out)
{
	char dig[10];
	int nd = 0;
	int n;

	if ((id == 0U) || ((event != DMR_POS_ARS_EVENT_INITIAL) && (event != DMR_POS_ARS_EVENT_REFRESH)))
	{
		return 0;
	}
	while ((id != 0U) && (nd < (int)sizeof dig))
	{
		dig[nd++] = (char)('0' + (id % 10U));
		id /= 10U;
	}

	n = 2;                                            /* [0..1] довжина -- нижче */
	out[n++] = 0xF0U;                                 /* Extension | AckRequired | Priority | Control | тип 0 (реєстрація) */
	out[n++] = (uint8_t)(event << 5);                 /* Event (біти 6-5), Encoding 0 = ASCII */
	out[n++] = (uint8_t)nd;                           /* lv8 Device: ID десятковими цифрами */
	for (int i = nd - 1; i >= 0; i--)
	{
		out[n++] = (uint8_t)dig[i];
	}
	out[n++] = 0x00U;                                 /* lv8 User -- порожньо */
	out[n++] = 0x00U;                                 /* lv8 Password -- порожньо */
	out[0] = (uint8_t)(((n - 2) >> 8) & 0xFF);        /* довжина -- октети ПІСЛЯ поля довжини */
	out[1] = (uint8_t)((n - 2) & 0xFF);
	return n;
}

int dmrPosArsParse(const uint8_t *p, int len, uint8_t *type, uint8_t *refused, uint16_t *refreshMin)
{
	int plen;
	uint8_t hdr;

	if (len < 3)
	{
		return 0;
	}
	plen = ((int)p[0] << 8) | p[1];
	if ((plen < 1) || ((plen + 2) > len))
	{
		if (plen < 1)
		{
			return 0;
		}
		plen = len - 2;                               /* обрізане в дорозі -- до кінця датаграми */
	}
	hdr = p[2];
	*type = (uint8_t)(hdr & 0x0FU);
	*refused = 0U;
	*refreshMin = 30U;
	if (*type == DMR_POS_ARS_T_ACK)
	{
		*refused = ((hdr & 0x40U) != 0U) ? 1U : 0U;
		if (((hdr & 0x80U) != 0U) && (plen >= 2))     /* Extension: октет часу оновлення в одиницях 30 хв */
		{
			*refreshMin = (uint16_t)(p[3] * 30U);
		}
	}
	return 1;
}

/* ---------- LRRP: запит ---------- */

int dmrPosLrrpParseRequest(const uint8_t *p, int len, dmrPosLrrpReq_t *req)
{
	int i = 0;
	int end;
	uint32_t doc, dlen, tok, v;
	int haveRid = 0;

	memset(req, 0, sizeof(*req));
	if (!dmrPosUintvarGet(p, len, &i, &doc) || !dmrPosUintvarGet(p, len, &i, &dlen))
	{
		return 0;
	}
	end = len;
	if (dlen < (uint32_t)(len - i))                   /* документ коротший за датаграму -- кінець на ньому */
	{
		end = i + (int)dlen;
	}

	switch (doc)
	{
		case 0x04U: case 0x05U: req->kind = DMR_POS_REQ_IMMEDIATE; break;
		case 0x08U: case 0x09U: req->kind = DMR_POS_REQ_START;     break;
		case 0x0EU: case 0x0FU: req->kind = DMR_POS_REQ_STOP;      break;
		case 0x14U:             req->kind = DMR_POS_REQ_PROTOCOL;  break;
		default:                return 0;             /* відповідь або щось інше */
	}

	while (i < end)
	{
		if (!dmrPosUintvarGet(p, end, &i, &tok))
		{
			break;
		}
		switch (tok)
		{
			case 0x22U:                               /* request-id: довжина + байти */
				if (!dmrPosUintvarGet(p, end, &i, &v) || (v == 0U) || (v > (uint32_t)(end - i)))
				{
					i = end;                          /* обрізано -- кінець */
					break;
				}
				if (v > DMR_POS_RID_MAX)
				{
					req->flags |= DMR_POS_REQF_RID_LONG;
					req->ridLen = 0U;
				}
				else
				{
					memcpy(req->rid, &p[i], v);
					req->ridLen = (uint8_t)v;
				}
				i += (int)v;
				haveRid = 1;
				break;
			case 0x23U:                               /* короткий request-id, 1 Б */
				if (i >= end) { i = end; break; }
				req->rid[0] = p[i++];
				req->ridLen = 1U;
				haveRid = 1;
				break;
			case 0x24U:                               /* request-id числом -> 4 Б big-endian */
				if (!dmrPosUintvarGet(p, end, &i, &v)) { i = end; break; }
				req->rid[0] = (uint8_t)(v >> 24); req->rid[1] = (uint8_t)(v >> 16);
				req->rid[2] = (uint8_t)(v >> 8);  req->rid[3] = (uint8_t)v;
				req->ridLen = 4U;
				haveRid = 1;
				break;
			case 0x34U: req->flags |= DMR_POS_REQF_PERIODIC; break;
			case 0x33U: req->flags |= DMR_POS_REQF_ONESHOT;  break;
			case 0x31U:
				if (!dmrPosUintvarGet(p, end, &i, &v)) { i = end; break; }
				req->intervalS = v;
				break;
			case 0x78U:
				if (!dmrPosUintvarGet(p, end, &i, &v)) { i = end; break; }
				req->flags |= DMR_POS_REQF_DISTANCE;
				break;
			case 0x4AU:
				if (!dmrPosUintvarGet(p, end, &i, &v)) { i = end; break; }
				if (v == 2U) { req->flags |= DMR_POS_REQF_EMERGENCY; }
				break;
			case 0x3FU: case 0x42U: case 0x55U: case 0x5FU: case 0x67U: case 0x71U:   /* uintvar-значення, нам не потрібні */
				if (!dmrPosUintvarGet(p, end, &i, &v)) { i = end; }
				break;
			case 0x56U: case 0x60U: case 0x68U: case 0x72U:                           /* ufloatvar -- два uintvar */
				if (!dmrPosUintvarGet(p, end, &i, &v) || !dmrPosUintvarGet(p, end, &i, &v)) { i = end; }
				break;
			case 0x61U: case 0x73U:                                                    /* 1 Б */
				if (i >= end) { i = end; } else { i++; }
				break;
			case 0x50U: case 0x51U: case 0x52U: case 0x53U: case 0x54U: case 0x57U:
			case 0x62U: case 0x64U: case 0x66U: case 0x69U: case 0x74U: case 0x76U:   /* прапорці «що слати» */
				break;
			default:
				i = end;                              /* невідомий токен: прочитане до нього -- чинне */
				break;
		}
	}
	return haveRid;
}

/* ---------- LRRP: відповіді ---------- */

/* Документ навколо токенів: ID, довжина, токени (токени вже лежать з out[2]; довжина < 128 -- одним октетом). */
static int finishDoc(uint8_t doc, uint8_t *out, int tokLen)
{
	out[0] = doc;
	out[1] = (uint8_t)tokLen;
	return 2 + tokLen;
}

static int putRid(uint8_t *t, const uint8_t *rid, int ridLen)
{
	if ((ridLen <= 0) || (ridLen > DMR_POS_RID_MAX))
	{
		return 0;
	}
	t[0] = 0x22U;
	t[1] = (uint8_t)ridLen;
	memcpy(&t[2], rid, (size_t)ridLen);
	return 2 + ridLen;
}

static int putResult(uint8_t *t, uint32_t result)
{
	if (result == DMR_POS_RES_OK)
	{
		t[0] = 0x38U;
		return 1;
	}
	t[0] = 0x37U;
	return 1 + dmrPosUintvarPut(&t[1], result);
}

int dmrPosLrrpBuildAnswer(uint8_t doc, const uint8_t *rid, int ridLen, uint32_t result, uint8_t *out)
{
	uint8_t *t = &out[2];
	int n = putRid(t, rid, ridLen);

	n += putResult(&t[n], result);
	return finishDoc(doc, out, n);
}

uint32_t dmrPosLatRaw(int32_t latMicro)
{
	uint32_t a = (latMicro < 0) ? (0U - (uint32_t)latMicro) : (uint32_t)latMicro;
	/* |µ°| x 2^31 / 90e6 = |µ°| x 2^24 / 703125 (90e6 = 2^7 x 703125), округлення до найближчого: знаменник непарний -- рівно половини нема */
	uint64_t m = (((uint64_t)a << 24) + 351562U) / 703125U;
	uint32_t raw = (m > 0x7FFFFFFFU) ? 0x7FFFFFFFU : (uint32_t)m;

	if ((latMicro < 0) && (raw != 0U))
	{
		raw |= 0x80000000U;                           /* південь */
	}
	return raw;
}

uint32_t dmrPosLonRaw(int32_t lonMicro)
{
	uint32_t a = (lonMicro < 0) ? (0U - (uint32_t)lonMicro) : (uint32_t)lonMicro;
	/* |µ°| x 2^32 / 360e6 = |µ°| x 2^23 / 703125 */
	uint64_t m = (((uint64_t)a << 23) + 351562U) / 703125U;

	if (lonMicro >= 0)
	{
		return (m > 0x7FFFFFFFU) ? 0x7FFFFFFFU : (uint32_t)m;          /* схід: +180° насичується, як у RadioFoundry */
	}
	return (m > 0x80000000U) ? 0x80000000U : (uint32_t)(0U - (uint32_t)m);   /* захід: доповнювальний код */
}

int32_t dmrPosLatMicro(uint32_t raw)
{
	uint64_t m = (uint64_t)(raw & 0x7FFFFFFFU) * 703125U;
	int32_t v = (int32_t)((m + (1U << 23)) >> 24);

	return ((raw & 0x80000000U) != 0U) ? -v : v;
}

int32_t dmrPosLonMicro(uint32_t raw)
{
	int32_t s = (int32_t)raw;
	uint32_t a = (s < 0) ? (0U - raw) : raw;
	uint64_t m = (uint64_t)a * 703125U;
	int32_t v = (int32_t)((m + (1U << 22)) >> 23);

	return (s < 0) ? -v : v;
}

void dmrPosTimePack(uint32_t utc, uint8_t out[5])
{
	uint32_t days = utc / 86400U;
	uint32_t sod = utc % 86400U;
	/* Дні від 1970-01-01 -> дата (алгоритм civil_from_days, Howard Hinnant, суспільне надбання), лише цілі без знаку (utc >= 0) */
	uint32_t z = days + 719468U;
	uint32_t era = z / 146097U;
	uint32_t doe = z - era * 146097U;
	uint32_t yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
	uint32_t y = yoe + era * 400U;
	uint32_t doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
	uint32_t mp = (5U * doy + 2U) / 153U;
	uint32_t d = doy - (153U * mp + 2U) / 5U + 1U;
	uint32_t m = (mp < 10U) ? (mp + 3U) : (mp - 9U);
	uint64_t t;

	if (m <= 2U)
	{
		y++;
	}
	t = ((uint64_t)(y & 0x3FFFU) << 26) | ((uint64_t)m << 22) | ((uint64_t)d << 17) |
			((uint64_t)(sod / 3600U) << 12) | ((uint64_t)((sod / 60U) % 60U) << 6) | (uint64_t)(sod % 60U);
	for (int i = 0; i < 5; i++)
	{
		out[i] = (uint8_t)(t >> ((4 - i) * 8));
	}
}

int dmrPosLrrpBuildReport(uint8_t doc, const uint8_t *rid, int ridLen, int havePos, int32_t latMicro, int32_t lonMicro,
		uint32_t utc, uint8_t *out)
{
	uint8_t *t = &out[2];
	int n = putRid(t, rid, ridLen);

	if (!havePos)
	{
		n += putResult(&t[n], DMR_POS_RES_NO_FIX);
		return finishDoc(doc, out, n);
	}
	if (utc != 0U)
	{
		t[n++] = 0x34U;                               /* час UTC, 5 Б */
		dmrPosTimePack(utc, &t[n]);
		n += 5;
	}
	{
		uint32_t la = dmrPosLatRaw(latMicro);
		uint32_t lo = dmrPosLonRaw(lonMicro);

		t[n++] = 0x51U;                               /* широта, довгота, радіус (ufloatvar) */
		for (int i = 3; i >= 0; i--) { t[n++] = (uint8_t)(la >> (i * 8)); }
		for (int i = 3; i >= 0; i--) { t[n++] = (uint8_t)(lo >> (i * 8)); }
		t[n++] = 0x0AU;                               /* радіус 10 м */
		t[n++] = 0x00U;                               /* без дробової частини */
	}
	return finishDoc(doc, out, n);
}

int dmrPosLrrpParseReport(const uint8_t *p, int len, uint8_t *doc, int32_t *latMicro, int32_t *lonMicro)
{
	int i = 0;
	int end;
	uint32_t d, dlen, tok, v;

	if (!dmrPosUintvarGet(p, len, &i, &d) || !dmrPosUintvarGet(p, len, &i, &dlen))
	{
		return 0;
	}
	*doc = (uint8_t)d;
	end = (dlen < (uint32_t)(len - i)) ? (i + (int)dlen) : len;
	while (i < end)
	{
		if (!dmrPosUintvarGet(p, end, &i, &tok))
		{
			return 0;
		}
		switch (tok)
		{
			case 0x22U:
				if (!dmrPosUintvarGet(p, end, &i, &v) || (v > (uint32_t)(end - i))) { return 0; }
				i += (int)v;
				break;
			case 0x23U: i++; break;
			case 0x34U: i += 5; break;
			case 0x51U: case 0x66U:
				if ((i + 8) > end) { return 0; }
				*latMicro = dmrPosLatMicro(((uint32_t)p[i] << 24) | ((uint32_t)p[i + 1] << 16) | ((uint32_t)p[i + 2] << 8) | p[i + 3]);
				*lonMicro = dmrPosLonMicro(((uint32_t)p[i + 4] << 24) | ((uint32_t)p[i + 5] << 16) | ((uint32_t)p[i + 6] << 8) | p[i + 7]);
				return 1;
			default:
				return 0;
		}
	}
	return 0;
}

/* ---------- блок 21 (dmr_pos.h) ---------- */

static const uint8_t INTERVAL_MIN[DMR_POS_INT_NUM] = { 5, 10, 15, 30, 60 };

uint16_t dmrPosIntervalMin(uint8_t intIdx)
{
	return INTERVAL_MIN[(intIdx < DMR_POS_INT_NUM) ? intIdx : DMR_POS_INT_DEFAULT];
}

void dmrPosCfgParse(const uint8_t *raw, int rawValid, uint8_t *flags, uint8_t *intIdx, uint32_t *server)
{
	*flags = DMR_POS_CFG_F_AFTER_PTT;                 /* типово: вимкнено, після PTT -- так */
	*intIdx = DMR_POS_INT_DEFAULT;
	*server = DMR_POS_SERVER_DEFAULT;
	if ((raw == NULL) || !rawValid || (raw[0] != DMR_POS_CFG_VERSION))
	{
		return;
	}
	*flags = (uint8_t)(raw[1] & (DMR_POS_CFG_F_ENABLED | DMR_POS_CFG_F_AFTER_PTT));
	if (raw[2] < DMR_POS_INT_NUM)
	{
		*intIdx = raw[2];
	}
	{
		uint32_t id = (uint32_t)raw[4] | ((uint32_t)raw[5] << 8) | ((uint32_t)raw[6] << 16) | ((uint32_t)raw[7] << 24);

		if ((id != 0U) && (id <= DMR_POS_SERVER_MAX))
		{
			*server = id;
		}
	}
}

void dmrPosCfgBuild(uint8_t raw[DMR_POS_CFG_LEN], uint8_t flags, uint8_t intIdx, uint32_t server)
{
	raw[0] = DMR_POS_CFG_VERSION;
	raw[1] = (uint8_t)(flags & (DMR_POS_CFG_F_ENABLED | DMR_POS_CFG_F_AFTER_PTT));
	raw[2] = (intIdx < DMR_POS_INT_NUM) ? intIdx : DMR_POS_INT_DEFAULT;
	raw[3] = 0U;
	if ((server == 0U) || (server > DMR_POS_SERVER_MAX))
	{
		server = DMR_POS_SERVER_DEFAULT;
	}
	raw[4] = (uint8_t)server;
	raw[5] = (uint8_t)(server >> 8);
	raw[6] = (uint8_t)(server >> 16);
	raw[7] = (uint8_t)(server >> 24);
}

#endif /* DMR_POS || DMR_POS_HOST_TEST */
