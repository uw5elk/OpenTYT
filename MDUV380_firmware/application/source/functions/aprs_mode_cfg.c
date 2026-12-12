/*
 * aprs_mode_cfg.c -- налаштування «Режиму APRS» (R10). Опис -- у aprs_mode_cfg.h.
 * Чистий C без заліза; у типовій збірці (без ENABLE_APRS_RX) порожній translation unit.
 */
#include "functions/aprs_mode_cfg.h"

#if defined(ENABLE_APRS_RX)

#include <string.h>
#include <stdio.h>
#include "user_interface/languages/aprsmode_ua.h"
#include "functions/pos_cells_cfg.h"   /* R132-POSCELLS: координати профілів і оверрайд позиції не діють (позиція -- «Локація») */

#define APRSM_MAGIC0      'A'
#define APRSM_MAGIC1      'M'
#define APRSM_VERSION     1U
#define APRSM_SUM_SEED    0x5AU

static const uint8_t intervalMin[APRSM_INTERVALS] = { 0U, 5U, 10U, 15U, 30U, 60U };

uint8_t aprsModeIntervalMinutes(uint8_t idx)
{
	return (idx < APRSM_INTERVALS) ? intervalMin[idx] : 0U;
}

/* ---- позивні й шляхи ------------------------------------------------------------------------------- */

static bool isCallChar(char c)
{
	return (((c >= 'A') && (c <= 'Z')) || ((c >= '0') && (c <= '9')));
}

bool aprsModeCallValid(const char *s)
{
	size_t n = 0;

	if (s == NULL)
	{
		return false;
	}
	while (s[n] != 0)
	{
		if ((n >= 6U) || (isCallChar(s[n]) == false))
		{
			return false;
		}
		n++;
	}
	return (n >= 1U);
}

bool aprsModePathValid(const char *s)
{
	return (s != NULL) && ((s[0] == 0) || aprsModeCallValid(s));
}

size_t aprsModeNormCall(char *dst, size_t dstSize, const char *src)
{
	size_t n = 0;

	if ((dst == NULL) || (dstSize == 0U))
	{
		return 0;
	}
	while ((src != NULL) && (*src != 0) && (n < 6U) && ((n + 1U) < dstSize))
	{
		char c = *src++;

		if ((c >= 'a') && (c <= 'z'))
		{
			c = (char)(c - 'a' + 'A');
		}
		if (isCallChar(c) == false)
		{
			continue;   /* пропуски, дефіси тощо відкидаємо */
		}
		dst[n++] = c;
	}
	dst[n] = 0;
	return n;
}

/* ---- частота ------------------------------------------------------------------------------------------ */

bool aprsModeFreqValid(uint32_t f)
{
	return (((f >= 13500000UL) && (f <= 17400000UL)) || ((f >= 40000000UL) && (f <= 48000000UL)));
}

bool aprsModeParseFreq(const char *s, uint32_t *f10Hz)
{
	uint32_t ip = 0, fp = 0;
	int ni = 0, nf = 0;
	bool dot = false;

	if ((s == NULL) || (f10Hz == NULL))
	{
		return false;
	}
	for (; *s != 0; s++)
	{
		if ((*s >= '0') && (*s <= '9'))
		{
			if (dot == false)
			{
				if (++ni > 3)
				{
					return false;
				}
				ip = ip * 10U + (uint32_t)(*s - '0');
			}
			else
			{
				if (++nf > 5)
				{
					return false;   /* крок 10 Гц: 5 знаків після крапки в МГц */
				}
				fp = fp * 10U + (uint32_t)(*s - '0');
			}
		}
		else if (((*s == '.') || (*s == ',')) && (dot == false))
		{
			dot = true;
		}
		else
		{
			return false;
		}
	}
	if (ni == 0)
	{
		return false;
	}
	for (int i = nf; i < 5; i++)
	{
		fp *= 10U;
	}
	uint32_t f = ip * 100000UL + fp;
	if (aprsModeFreqValid(f) == false)
	{
		return false;
	}
	*f10Hz = f;
	return true;
}

void aprsModeFormatFreq(char *b, size_t n, uint32_t f10Hz)
{
	uint32_t ip = f10Hz / 100000UL;
	uint32_t fp = f10Hz % 100000UL;
	char frac[8];
	int len;

	snprintf(frac, sizeof(frac), "%05lu", (unsigned long)fp);
	len = 5;
	while ((len > 3) && (frac[len - 1] == '0'))
	{
		len--;
	}
	frac[len] = 0;
	snprintf(b, n, "%lu.%s", (unsigned long)ip, frac);
}

/* ---- координати ---------------------------------------------------------------------------------------- */

bool aprsModeParseCoord(const char *s, bool isLat, int32_t *u)
{
	bool neg = false, dot = false;
	int ni = 0, nf = 0;
	int64_t ip = 0, fp = 0;

	if ((s == NULL) || (u == NULL))
	{
		return false;
	}
	if (*s == '-')
	{
		neg = true;
		s++;
	}
	for (; *s != 0; s++)
	{
		if ((*s >= '0') && (*s <= '9'))
		{
			if (dot == false)
			{
				if (++ni > 3)
				{
					return false;
				}
				ip = ip * 10 + (*s - '0');
			}
			else
			{
				if (++nf > 6)
				{
					return false;
				}
				fp = fp * 10 + (*s - '0');
			}
		}
		else if (((*s == '.') || (*s == ',')) && (dot == false))
		{
			dot = true;
		}
		else
		{
			return false;
		}
	}
	if (ni == 0)
	{
		return false;
	}
	for (int i = nf; i < 6; i++)
	{
		fp *= 10;
	}
	int64_t v = ip * 1000000 + fp;
	int64_t lim = isLat ? 90000000 : 180000000;
	if (v > lim)
	{
		return false;
	}
	*u = (int32_t)(neg ? -v : v);
	return true;
}

void aprsModeFormatCoord(char *b, size_t n, int32_t u)
{
	uint32_t a = (u < 0) ? (uint32_t)(-(int64_t)u) : (uint32_t)u;
	char frac[8];
	int len;

	snprintf(frac, sizeof(frac), "%06lu", (unsigned long)(a % 1000000UL));
	len = 6;
	while ((len > 4) && (frac[len - 1] == '0'))
	{
		len--;
	}
	frac[len] = 0;
	snprintf(b, n, "%s%lu.%s", (u < 0) ? "-" : "", (unsigned long)(a / 1000000UL), frac);
}

int32_t aprsModeFixed24ToMicro(const uint8_t b[3])
{
	uint32_t v = ((uint32_t)b[2] << 16) | ((uint32_t)b[1] << 8) | (uint32_t)b[0];
	int32_t ip = (int32_t)((v & 0x7FFFFFU) >> 15);
	int32_t dp = (int32_t)(v & 0x7FFFU);
	int32_t r = ip * 1000000 + dp * 100;   /* частка -- у 1E-4 градуса = 100 мікроградусів */

	return (v & 0x800000U) ? -r : r;
}

/* ---- коментар: cp1251 -> UTF-8 ------------------------------------------------------------------------- */

/* cp1251 -> Unicode для коментаря. Власна компактна таблиця (кирилиця й українські літери), а не dmrSmsCp1251ToUcs2():
 * та існує лише в збірці з AES + DMR_DATA, а «Режим APRS» збирається і без них. Усе, чого шрифт рації й так не має, -- '?'. */
uint16_t aprsModeCp1251ToUcs2(uint8_t c)   /* R11: не static -- нею користується aprs_msg.c (повідомлення) */
{
	if (c >= 0xC0U)
	{
		return (uint16_t)(0x0410U + (c - 0xC0U));   /* А..Я, а..я */
	}
	switch (c)
	{
		case 0xA8: return 0x0401U;   /* Ё */
		case 0xB8: return 0x0451U;   /* ё */
		case 0xA5: return 0x0490U;   /* Ґ */
		case 0xB4: return 0x0491U;   /* ґ */
		case 0xAA: return 0x0404U;   /* Є */
		case 0xBA: return 0x0454U;   /* є */
		case 0xB2: return 0x0406U;   /* І */
		case 0xB3: return 0x0456U;   /* і */
		case 0xAF: return 0x0407U;   /* Ї */
		case 0xBF: return 0x0457U;   /* ї */
		case 0xB9: return 0x2116U;   /* № */
		default:   return (uint16_t)'?';
	}
}

#if defined(APRS_R21_QSY)
size_t aprsModeQsyFormat(char *out, size_t cap, uint32_t rxFreq, uint32_t txFreq, char toneKind, unsigned toneVal, bool wide)
{
	uint32_t rxK = rxFreq / 100U;   /* 10 Гц -> кГц */
	int32_t off = (int32_t)(txFreq / 100U) - (int32_t)rxK;
	char tone[6];
	char sgn = '+';

	if ((out == NULL) || (cap == 0U))
	{
		return 0;
	}
	out[0] = 0;
	if ((cap < APRSM_QSY_LEN) || (rxK == 0U) || (rxK >= 1000000U))
	{
		return 0;
	}
	if ((off > 9900) || (off < -9900))
	{
		off = 0;   /* як у стокової: понад 9,9 МГц -- зсув не передається */
	}
	if (off < 0)
	{
		sgn = '-';
		off = -off;
	}
	if (toneKind == 'C')
	{
		snprintf(tone, sizeof(tone), "%c%03u", wide ? 'T' : 't', toneVal % 1000U);   /* специфікація: «Tnnn» -- тон PL, ціле число Гц; малі літери -- вузька смуга */
	}
	else if (toneKind == 'D')
	{
		snprintf(tone, sizeof(tone), "%c%03X", wide ? 'D' : 'd', toneVal & 0xFFFU);
	}
	else
	{
		snprintf(tone, sizeof(tone), "%s", wide ? "Toff" : "toff");
	}
	snprintf(out, cap, "%03u.%03uMHz %s %c%03d", (unsigned)(rxK / 1000U), (unsigned)(rxK % 1000U), tone, sgn, (int)(off / 10));
	return strlen(out);
}

size_t aprsModeCommentWithQsy(const char *cp1251, const char *qsy, char *out, size_t cap)
{
	size_t l;
	size_t n;

	if ((out == NULL) || (cap == 0U))
	{
		return 0;
	}
	if ((qsy == NULL) || (qsy[0] == 0))
	{
		return aprsModeCommentToUtf8(cp1251, out, cap);
	}
	l = strlen(qsy);
	if (l >= cap)
	{
		l = cap - 1U;   /* на практиці не буває: QSY 20 байт, cap 44 */
	}
	memcpy(out, qsy, l);
	out[l] = 0;
	if ((l + 2U) >= cap)
	{
		return l;
	}
	n = aprsModeCommentToUtf8(cp1251, out + l + 1U, cap - l - 1U);
	if (n == 0U)
	{
		return l;   /* тексту нема -- без кінцевого пробілу */
	}
	out[l] = ' ';
	return l + 1U + n;
}

#endif /* APRS_R21_QSY */

size_t aprsModeCommentToUtf8(const char *cp1251, char *out, size_t cap)
{
	size_t n = 0;

	if ((out == NULL) || (cap == 0U))
	{
		return 0;
	}
	for (; (cp1251 != NULL) && (*cp1251 != 0); cp1251++)
	{
		uint8_t c = (uint8_t)*cp1251;
		uint16_t u;
		uint8_t enc[3];
		size_t el;

		if (c < 0x20U)
		{
			c = ' ';   /* керівні в ефір не пускаємо */
		}
		u = (c < 0x80U) ? (uint16_t)c : aprsModeCp1251ToUcs2(c);
		if (u < 0x80U)
		{
			enc[0] = (uint8_t)u;
			el = 1;
		}
		else if (u < 0x800U)
		{
			enc[0] = (uint8_t)(0xC0U | (u >> 6));
			enc[1] = (uint8_t)(0x80U | (u & 0x3FU));
			el = 2;
		}
		else
		{
			enc[0] = (uint8_t)(0xE0U | (u >> 12));
			enc[1] = (uint8_t)(0x80U | ((u >> 6) & 0x3FU));
			enc[2] = (uint8_t)(0x80U | (u & 0x3FU));
			el = 3;
		}
		if (((n + el) > APRSM_COMMENT_AIR_MAX) || ((n + el + 1U) > cap))
		{
			break;   /* символ не влазить -- не рвемо його посередині */
		}
		memcpy(out + n, enc, el);
		n += el;
	}
	out[n] = 0;
	return n;
}

/* ---- символи ------------------------------------------------------------------------------------------- */

typedef struct { char code; const char *name; } namedSym_t;

static const namedSym_t named[] =
{
	{ '>', APRSM_SYM_CAR },
	{ '[', APRSM_SYM_HUMAN },
	{ '-', APRSM_SYM_HOUSE },
	{ 'b', APRSM_SYM_BIKE },
	{ '<', APRSM_SYM_MOTO },
	{ 'k', APRSM_SYM_TRUCK },
	{ 'v', APRSM_SYM_VAN },
	{ '#', APRSM_SYM_DIGI },
	{ 'r', APRSM_SYM_REPEATER },
	{ 'Y', APRSM_SYM_YACHT },
	/* R14: решта первинної таблиці (лише для показу на вікні маяка; перебір власного символу -- перші NAMED_CYCLE). R20: усі символи, що мають піктограму */
	{ '!', APRSM_SYM_P_21 },
	{ '$', APRSM_SYM_P_24 },
	{ '%', APRSM_SYM_P_25 },
	{ '&', APRSM_SYM_P_26 },
	{ '\'', APRSM_SYM_P_27 },
	{ '(', APRSM_SYM_P_28 },
	{ ')', APRSM_SYM_P_29 },
	{ '*', APRSM_SYM_P_2A },
	{ '+', APRSM_SYM_P_2B },
	{ ',', APRSM_SYM_P_2C },
	{ '.', APRSM_SYM_P_2E },
	{ '/', APRSM_SYM_P_2F },
	{ '0', APRSM_SYM_P_30 },
	{ '1', APRSM_SYM_P_31 },
	{ '2', APRSM_SYM_P_32 },
	{ '3', APRSM_SYM_P_33 },
	{ '4', APRSM_SYM_P_34 },
	{ '5', APRSM_SYM_P_35 },
	{ '6', APRSM_SYM_P_36 },
	{ '7', APRSM_SYM_P_37 },
	{ '8', APRSM_SYM_P_38 },
	{ '9', APRSM_SYM_P_39 },
	{ ':', APRSM_SYM_P_3A },
	{ ';', APRSM_SYM_P_3B },
	{ '=', APRSM_SYM_P_3D },
	{ '?', APRSM_SYM_P_3F },
	{ '@', APRSM_SYM_P_40 },
	{ 'A', APRSM_SYM_P_41 },
	{ 'B', APRSM_SYM_P_42 },
	{ 'C', APRSM_SYM_P_43 },
	{ 'E', APRSM_SYM_P_45 },
	{ 'F', APRSM_SYM_P_46 },
	{ 'G', APRSM_SYM_P_47 },
	{ 'H', APRSM_SYM_P_48 },
	{ 'I', APRSM_SYM_P_49 },
	{ 'K', APRSM_SYM_P_4B },
	{ 'L', APRSM_SYM_P_4C },
	{ 'M', APRSM_SYM_P_4D },
	{ 'N', APRSM_SYM_P_4E },
	{ 'O', APRSM_SYM_P_4F },
	{ 'P', APRSM_SYM_P_50 },
	{ 'R', APRSM_SYM_P_52 },
	{ 'S', APRSM_SYM_P_53 },
	{ 'T', APRSM_SYM_P_54 },
	{ 'U', APRSM_SYM_P_55 },
	{ 'V', APRSM_SYM_P_56 },
	{ 'W', APRSM_SYM_P_57 },
	{ 'X', APRSM_SYM_P_58 },
	{ 'Z', APRSM_SYM_P_5A },
	{ '\\', APRSM_SYM_P_5C },
	{ ']', APRSM_SYM_P_5D },
	{ '^', APRSM_SYM_P_5E },
	{ '_', APRSM_SYM_P_5F },
	{ '`', APRSM_SYM_P_60 },
	{ 'a', APRSM_SYM_P_61 },
	{ 'c', APRSM_SYM_P_63 },
	{ 'd', APRSM_SYM_P_64 },
	{ 'e', APRSM_SYM_P_65 },
	{ 'f', APRSM_SYM_P_66 },
	{ 'g', APRSM_SYM_P_67 },
	{ 'h', APRSM_SYM_P_68 },
	{ 'i', APRSM_SYM_P_69 },
	{ 'j', APRSM_SYM_P_6A },
	{ 'l', APRSM_SYM_P_6C },
	{ 'm', APRSM_SYM_P_6D },
	{ 'n', APRSM_SYM_P_6E },
	{ 'o', APRSM_SYM_P_6F },
	{ 'p', APRSM_SYM_P_70 },
	{ 'q', APRSM_SYM_P_71 },
	{ 's', APRSM_SYM_P_73 },
	{ 't', APRSM_SYM_P_74 },
	{ 'u', APRSM_SYM_P_75 },
	{ 'w', APRSM_SYM_P_77 },
	{ 'x', APRSM_SYM_P_78 },
	{ 'y', APRSM_SYM_P_79 },
	{ 'z', APRSM_SYM_P_7A },
	{ '|', APRSM_SYM_P_7C },
	{ '~', APRSM_SYM_P_7E },
};
#define NAMED_COUNT  (sizeof(named) / sizeof(named[0]))
#define NAMED_CYCLE  10U   /* власний символ крутиться по перших десяти -- як до R14 */

/* R14: додаткова таблиця '\\' (накладка -- знак таблиці -- на назву не впливає) */
static const namedSym_t namedAlt[] =
{
	{ '!', APRSM_SYM_A_21 },
	{ '#', APRSM_SYM_A_23 },
	{ '$', APRSM_SYM_A_24 },
	{ '%', APRSM_SYM_A_25 },
	{ '&', APRSM_SYM_A_26 },
	{ '\'', APRSM_SYM_A_27 },
	{ '(', APRSM_SYM_A_28 },
	{ ')', APRSM_SYM_A_29 },
	{ '*', APRSM_SYM_A_2A },
	{ '+', APRSM_SYM_A_2B },
	{ ',', APRSM_SYM_A_2C },
	{ '-', APRSM_SYM_A_2D },
	{ '.', APRSM_SYM_A_2E },
	{ '/', APRSM_SYM_A_2F },
	{ '0', APRSM_SYM_A_30 },
	{ '8', APRSM_SYM_A_38 },
	{ '9', APRSM_SYM_A_39 },
	{ ':', APRSM_SYM_A_3A },
	{ ';', APRSM_SYM_A_3B },
	{ '<', APRSM_SYM_A_3C },
	{ '=', APRSM_SYM_A_3D },
	{ '>', APRSM_SYM_A_3E },
	{ '?', APRSM_SYM_A_3F },
	{ '@', APRSM_SYM_A_40 },
	{ 'A', APRSM_SYM_A_41 },
	{ 'B', APRSM_SYM_A_42 },
	{ 'C', APRSM_SYM_A_43 },
	{ 'D', APRSM_SYM_A_44 },
	{ 'E', APRSM_SYM_A_45 },
	{ 'F', APRSM_SYM_A_46 },
	{ 'G', APRSM_SYM_A_47 },
	{ 'H', APRSM_SYM_A_48 },
	{ 'I', APRSM_SYM_A_49 },
	{ 'J', APRSM_SYM_A_4A },
	{ 'K', APRSM_SYM_A_4B },
	{ 'L', APRSM_SYM_A_4C },
	{ 'M', APRSM_SYM_A_4D },
	{ 'N', APRSM_SYM_A_4E },
	{ 'O', APRSM_SYM_A_4F },
	{ 'P', APRSM_SYM_A_50 },
	{ 'Q', APRSM_SYM_A_51 },
	{ 'R', APRSM_SYM_A_52 },
	{ 'S', APRSM_SYM_A_53 },
	{ 'T', APRSM_SYM_A_54 },
	{ 'U', APRSM_SYM_A_55 },
	{ 'V', APRSM_SYM_A_56 },
	{ 'W', APRSM_SYM_A_57 },
	{ 'X', APRSM_SYM_A_58 },
	{ 'Y', APRSM_SYM_A_59 },
	{ '[', APRSM_SYM_A_5B },
	{ '\\', APRSM_SYM_A_5C },
	{ '^', APRSM_SYM_A_5E },
	{ '_', APRSM_SYM_A_5F },
	{ '`', APRSM_SYM_A_60 },
	{ 'a', APRSM_SYM_A_61 },
	{ 'b', APRSM_SYM_A_62 },
	{ 'c', APRSM_SYM_A_63 },
	{ 'd', APRSM_SYM_A_64 },
	{ 'e', APRSM_SYM_A_65 },
	{ 'f', APRSM_SYM_A_66 },
	{ 'g', APRSM_SYM_A_67 },
	{ 'h', APRSM_SYM_A_68 },
	{ 'i', APRSM_SYM_A_69 },
	{ 'j', APRSM_SYM_A_6A },
	{ 'k', APRSM_SYM_A_6B },
	{ 'l', APRSM_SYM_A_6C },
	{ 'm', APRSM_SYM_A_6D },
	{ 'n', APRSM_SYM_A_6E },
	{ 'o', APRSM_SYM_A_6F },
	{ 'p', APRSM_SYM_A_70 },
	{ 'r', APRSM_SYM_A_72 },
	{ 's', APRSM_SYM_A_73 },
	{ 't', APRSM_SYM_A_74 },
	{ 'u', APRSM_SYM_A_75 },
	{ 'v', APRSM_SYM_A_76 },
	{ 'w', APRSM_SYM_A_77 },
	{ 'x', APRSM_SYM_A_78 },
	{ 'y', APRSM_SYM_A_79 },
	{ 'z', APRSM_SYM_A_7A },
	{ '{', APRSM_SYM_A_7B },
	{ '|', APRSM_SYM_A_7C },
	{ '~', APRSM_SYM_A_7E },
};
#define NAMEDALT_COUNT  (sizeof(namedAlt) / sizeof(namedAlt[0]))

const char *aprsSymbolNameEx(char table, char code)
{
	const namedSym_t *t = (table == '/') ? named : namedAlt;
	size_t n = (table == '/') ? NAMED_COUNT : NAMEDALT_COUNT;

	for (size_t i = 0; i < n; i++)
	{
		if (t[i].code == code)
		{
			return t[i].name;
		}
	}
	return NULL;
}

/* ---- R17: вибір символу в налаштуваннях ----------------------------------------------------------------- */

unsigned aprsSymbolListCount(void)
{
	return (unsigned)(NAMED_COUNT + NAMEDALT_COUNT);
}

bool aprsSymbolListGet(unsigned i, uint8_t *table, uint8_t *index, const char **name)
{
	const namedSym_t *t;

	if (i >= aprsSymbolListCount())
	{
		return false;
	}
	if (i < NAMED_COUNT)
	{
		t = &named[i];
		*table = 0U;
	}
	else
	{
		t = &namedAlt[i - NAMED_COUNT];
		*table = 1U;
	}
	*index = (uint8_t)(t->code - '!');
	if (name != NULL)
	{
		*name = t->name;
	}
	return true;
}

int aprsSymbolListFind(uint8_t table, uint8_t index)
{
	for (unsigned i = 0; i < aprsSymbolListCount(); i++)
	{
		uint8_t t, x;

		if (aprsSymbolListGet(i, &t, &x, NULL) && (t == ((table == 0U) ? 0U : 1U)) && (x == index))
		{
			return (int)i;
		}
	}
	return -1;
}

void aprsSymPickInit(aprsSymPick_t *p, uint8_t table, uint8_t index)
{
	int f = aprsSymbolListFind(table, index);

	memset(p, 0, sizeof(*p));
	p->table = (table == 0U) ? 0U : 1U;
	p->index = (index > APRSM_ICON_MAX) ? APRSM_ICON_MAX : index;
	if (f >= 0)
	{
		p->pos = (uint8_t)f;   /* названий -- одразу в переліку */
	}
	else
	{
		p->manual = 1U;        /* без назви (напр. '\\' + 'Z') -- лише вручну: таблиця й код */
	}
}

void aprsSymPickStep(aprsSymPick_t *p, int dir)
{
	if (p->manual)
	{
		int v = (int)p->index + dir;

		p->index = (uint8_t)((v < 0) ? APRSM_ICON_MAX : ((v > APRSM_ICON_MAX) ? 0 : v));
	}
	else
	{
		int n = (int)aprsSymbolListCount();
		int v = (int)p->pos + dir;

		p->pos = (uint8_t)((v < 0) ? (n - 1) : ((v >= n) ? 0 : v));
	}
}

void aprsSymPickTable(aprsSymPick_t *p)
{
	if (p->manual)
	{
		p->table ^= 1U;
	}
}

void aprsSymPickToggle(aprsSymPick_t *p)
{
	if (p->manual)
	{
		int f = aprsSymbolListFind(p->table, p->index);

		if (f >= 0)
		{
			p->pos = (uint8_t)f;
		}
		p->manual = 0U;
	}
	else
	{
		uint8_t t, x;

		if (aprsSymbolListGet(p->pos, &t, &x, NULL))
		{
			p->table = t;
			p->index = x;
		}
		p->manual = 1U;
	}
}

void aprsSymPickResult(const aprsSymPick_t *p, uint8_t *table, uint8_t *index)
{
	if (p->manual == 0U)
	{
		uint8_t t, x;

		if (aprsSymbolListGet(p->pos, &t, &x, NULL))
		{
			*table = t;
			*index = x;
			return;
		}
	}
	*table = (p->table == 0U) ? 0U : 1U;
	*index = (p->index > APRSM_ICON_MAX) ? APRSM_ICON_MAX : p->index;
}

const char *aprsModeSymbolName(uint8_t table, uint8_t index)
{
	return aprsSymbolNameEx((table == 0U) ? '/' : '\\', (char)('!' + index));
}

void aprsModeSymbolNextNamed(uint8_t *table, uint8_t *index)
{
	/* з будь-якого символу -- до першого названого, що йде ПІСЛЯ нього в списку; не названий -- до першого */
	size_t cur = NAMED_CYCLE;

	if (*table == 0U)
	{
		for (size_t i = 0; i < NAMED_CYCLE; i++)
		{
			if (named[i].code == (char)('!' + *index))
			{
				cur = i;
				break;
			}
		}
	}
	size_t next = (cur == NAMED_CYCLE) ? 0U : ((cur + 1U) % NAMED_CYCLE);
	*table = 0U;
	*index = (uint8_t)(named[next].code - '!');
}

/* ---- збереження -------------------------------------------------------------------------------------------- */

void aprsModeCfgInit(aprsModeCfg_t *c)
{
	memset(c, 0, sizeof(*c));
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint8_t sum8(const uint8_t *b, size_t n)
{
	uint8_t s = APRSM_SUM_SEED;

	for (size_t i = 0; i < n; i++)
	{
		s = (uint8_t)(s + b[i]);
	}
	return s;
}

/* Розкладка блоку (APRSM_BLOCK_LEN = 72):
 *  0..1 'A','M'   2 версія   3 interval   4 sql   5..6 ov   7 ambiguity (біт 7 -- qsyOff, R21)
 *  8..11 freq   12..18 call   19 ssid   20..26 path1   27 path1Ssid   28..34 path2   35 path2Ssid
 *  36 iconTable   37 iconIndex   38..62 comment(25)   63..66 latU   67..70 lonU   71 контрольна сума (байти 0..70) */
void aprsModeCfgToBytes(const aprsModeCfg_t *c, uint8_t out[APRSM_BLOCK_LEN])
{
	memset(out, 0, APRSM_BLOCK_LEN);
	out[0] = APRSM_MAGIC0;
	out[1] = APRSM_MAGIC1;
	out[2] = APRSM_VERSION;
	/* APRS-unify: байт 3 (інтервал), біт 7 байта 7 (qsyOff) і байти 12..18 (позивний) ЗАРЕЗЕРВОВАНІ -- нулі; їх значення переїхали в кодплаг (див. aprsModeMigrate()) */
	out[4] = c->sql;
	out[5] = (uint8_t)(c->ov & (APRSM_OV_ALL | APRSM_OV_MIGRATED) & (uint16_t)~APRSM_OV_LEGACY_CALL);
	out[6] = (uint8_t)((c->ov & (APRSM_OV_ALL | APRSM_OV_MIGRATED) & (uint16_t)~APRSM_OV_LEGACY_CALL) >> 8);
	out[7] = (uint8_t)(c->ambiguity & 0x7FU);
	put32(&out[8], c->freq);
	out[19] = c->ssid;
	memcpy(&out[20], c->path[0], APRSM_CALL_LEN);
	out[27] = c->pathSsid[0];
	memcpy(&out[28], c->path[1], APRSM_CALL_LEN);
	out[35] = c->pathSsid[1];
	out[36] = c->iconTable;
	out[37] = c->iconIndex;
	memcpy(&out[38], c->comment, APRSM_COMMENT_LEN);
	put32(&out[63], (uint32_t)c->latU);
	put32(&out[67], (uint32_t)c->lonU);
	out[71] = sum8(out, 71);
}

bool aprsModeCfgFromBytes(aprsModeCfg_t *c, const uint8_t *b, size_t len)
{
	aprsModeCfgInit(c);
	if ((b == NULL) || (len != APRSM_BLOCK_LEN) || (b[0] != APRSM_MAGIC0) || (b[1] != APRSM_MAGIC1) ||
			(b[2] != APRSM_VERSION) || (b[71] != sum8(b, 71)))
	{
		return false;
	}
	c->interval = (b[3] < APRSM_INTERVALS) ? b[3] : 0U;
	c->sql = (b[4] <= APRSM_SQL_MAX) ? b[4] : 0U;
	c->ov = (uint16_t)(b[5] | ((uint16_t)b[6] << 8)) & (APRSM_OV_ALL | APRSM_OV_MIGRATED);
	c->ambiguity = b[7] & 0x7FU;   /* значення 8..127, як і раніше, знімають оверрайд */
	c->qsyOff = (uint8_t)((b[7] >> 7) & 1U);   /* лише для міграції */
	c->freq = get32(&b[8]);
	memcpy(c->legacyCall, &b[12], APRSM_CALL_LEN);
	c->legacyCall[APRSM_CALL_LEN - 1U] = 0;
	c->ssid = b[19];
	memcpy(c->path[0], &b[20], APRSM_CALL_LEN);
	c->path[0][APRSM_CALL_LEN - 1U] = 0;
	c->pathSsid[0] = b[27];
	memcpy(c->path[1], &b[28], APRSM_CALL_LEN);
	c->path[1][APRSM_CALL_LEN - 1U] = 0;
	c->pathSsid[1] = b[35];
	c->iconTable = b[36];
	c->iconIndex = b[37];
	memcpy(c->comment, &b[38], APRSM_COMMENT_LEN);
	c->comment[APRSM_COMMENT_LEN - 1U] = 0;
	c->latU = (int32_t)get32(&b[63]);
	c->lonU = (int32_t)get32(&b[67]);

	/* Поля, що не пройшли перевірку, знімаються з оверрайдів (береться типове значення). */
	if ((c->ov & APRSM_OV_FREQ) && (aprsModeFreqValid(c->freq) == false))
	{
		c->ov &= (uint16_t)~APRSM_OV_FREQ;
	}
	if ((c->ov & APRSM_OV_LEGACY_CALL) && (aprsModeCallValid(c->legacyCall) == false))
	{
		c->ov &= (uint16_t)~APRSM_OV_LEGACY_CALL;
	}
	if ((c->ov & APRSM_OV_SSID) && (c->ssid > 15U))
	{
		c->ov &= (uint16_t)~APRSM_OV_SSID;
	}
	if ((c->ov & APRSM_OV_PATH1) && ((aprsModePathValid(c->path[0]) == false) || (c->pathSsid[0] > 7U)))
	{
		c->ov &= (uint16_t)~APRSM_OV_PATH1;
	}
	if ((c->ov & APRSM_OV_PATH2) && ((aprsModePathValid(c->path[1]) == false) || (c->pathSsid[1] > 7U)))
	{
		c->ov &= (uint16_t)~APRSM_OV_PATH2;
	}
	if ((c->ov & APRSM_OV_ICON) && ((c->iconTable > 1U) || (c->iconIndex > APRSM_ICON_MAX)))
	{
		c->ov &= (uint16_t)~APRSM_OV_ICON;
	}
	if ((c->ov & APRSM_OV_LAT) && ((c->latU < -90000000L) || (c->latU > 90000000L)))
	{
		c->ov &= (uint16_t)~APRSM_OV_LAT;
	}
	if ((c->ov & APRSM_OV_LON) && ((c->lonU < -180000000L) || (c->lonU > 180000000L)))
	{
		c->ov &= (uint16_t)~APRSM_OV_LON;
	}
	if ((c->ov & APRSM_OV_AMB) && (c->ambiguity > 7U))
	{
		c->ov &= (uint16_t)~APRSM_OV_AMB;
	}
	return true;
}

/* ---- APRS-unify (L5.3): блок налаштувань бікона ------------------------------------------------------------------- */

void aprsBeaconCfgToBytes(const aprsBeaconCfg_t *c, uint8_t out[APRSB_BLOCK_LEN])
{
	memset(out, 0, APRSB_BLOCK_LEN);
	out[0] = 'A';
	out[1] = 'B';
	out[2] = 1U;
	out[3] = c->mode;
	out[4] = c->power;
	out[5] = c->initialInterval;
	out[6] = c->stateBits;
	out[7] = c->slowRate;
	out[8] = c->fastRate;
	out[9] = c->lowSpeed;
	out[10] = c->highSpeed;
	out[11] = c->turnAngle;
	out[12] = c->turnSlope;
	out[13] = c->turnTime;
	out[14] = c->bcnWin;
	out[15] = sum8(out, 15);
}

bool aprsBeaconCfgFromBytes(aprsBeaconCfg_t *c, const uint8_t *b, size_t len)
{
	memset(c, 0, sizeof(*c));
	if ((b == NULL) || (len != APRSB_BLOCK_LEN) || (b[0] != 'A') || (b[1] != 'B') || (b[2] != 1U) || (b[15] != sum8(b, 15)))
	{
		return false;
	}
	if ((b[3] > 4U) || (b[4] > 15U) || (b[5] > 9U) || (b[14] > 2U) || (((b[6] & 3U) != 1U) && ((b[6] & 3U) != 2U)))
	{
		return false;
	}
	c->mode = b[3];
	c->power = b[4];
	c->initialInterval = b[5];
	c->stateBits = b[6] & 0x0FU;
	c->slowRate = b[7];
	c->fastRate = b[8];
	c->lowSpeed = b[9];
	c->highSpeed = b[10];
	c->turnAngle = b[11];
	c->turnSlope = b[12];
	c->turnTime = b[13];
	c->bcnWin = b[14];
	return true;
}

/* ---- типові значення ---------------------------------------------------------------------------------------- */

/* Рядок кодплага (name[n]) -> позивний/шлях: до NUL/0xFF/пробілу, лише допустимі символи. */
static void rawToCall(char *dst, const char *src, size_t n)
{
	size_t k = 0;

	for (size_t i = 0; (i < n) && (k < 6U); i++)
	{
		uint8_t c = (uint8_t)src[i];

		if ((c == 0U) || (c == 0xFFU) || (c == ' '))
		{
			break;
		}
		if ((c >= 'a') && (c <= 'z'))
		{
			c = (uint8_t)(c - 'a' + 'A');
		}
		if (isCallChar((char)c) == false)
		{
			break;
		}
		dst[k++] = (char)c;
	}
	dst[k] = 0;
}

void aprsModeDefaultsBuild(aprsModeDefaults_t *d, const aprsModeRawCfg_t *raw, bool rawValid,
		const char *radioName, bool settingsPosValid, int32_t settingsLatU, int32_t settingsLonU)
{
	memset(d, 0, sizeof(*d));

	/* запасні значення: WIDE1-1, WIDE2-1, автомобіль, 144.800 МГц */
	d->freq = 0;
	snprintf(d->path[0], sizeof(d->path[0]), "WIDE1");
	d->pathSsid[0] = 1;
	snprintf(d->path[1], sizeof(d->path[1]), "WIDE2");
	d->pathSsid[1] = 1;
	d->iconTable = 0;
	d->iconIndex = (uint8_t)('>' - '!');
	d->ssid = 0;
	d->ambiguity = 0;
	if (settingsPosValid)
	{
		d->hasPos = true;
		d->latU = settingsLatU;
		d->lonU = settingsLonU;
	}
	if (radioName != NULL)
	{
		rawToCall(d->call, radioName, 6);
	}

	if ((raw == NULL) || (rawValid == false))
	{
		return;
	}
	d->hasCfg = true;
	d->freq = raw->txFrequency;
	d->ssid = (raw->senderSSID <= 15U) ? raw->senderSSID : 0U;
	for (int p = 0; p < 2; p++)
	{
		char tmp[APRSM_CALL_LEN];

		rawToCall(tmp, raw->paths[p].name, 6);
		if ((p == 1) && (tmp[0] == 0))
		{
			d->path[1][0] = 0;   /* другий шлях у конфігу порожній -- його і нема */
			d->pathSsid[1] = 0;
		}
		else if (tmp[0] != 0)
		{
			memcpy(d->path[p], tmp, sizeof(tmp));
			d->pathSsid[p] = (raw->paths[p].ssid <= 7U) ? raw->paths[p].ssid : 0U;
		}
		else if (p == 0)
		{
			d->path[0][0] = 0;   /* у конфігу першого шляху нема -- без шляху */
			d->pathSsid[0] = 0;
		}
	}
	d->iconTable = (raw->iconTable == 0U) ? 0U : 1U;
	d->iconIndex = (raw->iconIndex <= APRSM_ICON_MAX) ? raw->iconIndex : (uint8_t)('>' - '!');
	{
		size_t k = 0;

		for (size_t i = 0; (i < 24U) && (k < APRSM_COMMENT_MAX); i++)
		{
			uint8_t c = (uint8_t)raw->comment[i];

			if ((c == 0U) || (c == 0xFFU))
			{
				break;
			}
			d->comment[k++] = (char)c;
		}
		d->comment[k] = 0;
	}
	d->ambiguity = (uint8_t)((raw->flags & APRSM_RAW_FLAG_AMB_MASK) >> 5);
	d->flags = (uint8_t)(raw->flags & APRSM_RAW_FLAG_MASK);
#if !defined(POS_CELLS)   /* R132-POSCELLS: координати профілю й USE_POSITION ігноруються (байти в профілі лишаються як є) */
	if (raw->flags & APRSM_RAW_FLAG_USE_POSITION)
	{
		d->hasPos = true;
		d->latU = aprsModeFixed24ToMicro(raw->latitude);
		d->lonU = aprsModeFixed24ToMicro(raw->longitude);
	}
#endif
}

void aprsModeEffective(const aprsModeCfg_t *c, const aprsModeDefaults_t *d, aprsModeEff_t *e)
{
	memset(e, 0, sizeof(*e));

	e->freq = (c->ov & APRSM_OV_FREQ) ? c->freq : ((d->freq != 0U) ? d->freq : APRSM_FREQ_DEFAULT);
	if (aprsModeFreqValid(e->freq) == false)
	{
		e->freq = APRSM_FREQ_DEFAULT;
	}
	memcpy(e->call, d->call, APRSM_CALL_LEN);
	e->ssid = (c->ov & APRSM_OV_SSID) ? c->ssid : d->ssid;
	memcpy(e->path[0], (c->ov & APRSM_OV_PATH1) ? c->path[0] : d->path[0], APRSM_CALL_LEN);
	e->pathSsid[0] = (c->ov & APRSM_OV_PATH1) ? c->pathSsid[0] : d->pathSsid[0];
	memcpy(e->path[1], (c->ov & APRSM_OV_PATH2) ? c->path[1] : d->path[1], APRSM_CALL_LEN);
	e->pathSsid[1] = (c->ov & APRSM_OV_PATH2) ? c->pathSsid[1] : d->pathSsid[1];
	e->iconTable = (c->ov & APRSM_OV_ICON) ? c->iconTable : d->iconTable;
	e->iconIndex = (c->ov & APRSM_OV_ICON) ? c->iconIndex : d->iconIndex;
	memcpy(e->comment, (c->ov & APRSM_OV_COMMENT) ? c->comment : d->comment, APRSM_COMMENT_LEN);
	e->ambiguity = (c->ov & APRSM_OV_AMB) ? c->ambiguity : d->ambiguity;
	e->flags = d->flags;
	e->sql = c->sql;

	/* Позиція: широта й довгота можуть бути задані окремо; відсутню беремо з типової. */
#if defined(POS_CELLS)
	/* R132-POSCELLS: оверрайд lat/lon з блока «Режиму APRS» (старі кодплаги) ігнорується -- позиція лише з «Локації» (d->hasPos з налаштувань рації) */
	if (d->hasPos)
	{
		e->hasPos = true;
		e->latU = d->latU;
		e->lonU = d->lonU;
	}
#else
	bool latOv = ((c->ov & APRSM_OV_LAT) != 0U), lonOv = ((c->ov & APRSM_OV_LON) != 0U);
	if ((latOv || d->hasPos) && (lonOv || d->hasPos))
	{
		e->hasPos = true;
		e->latU = latOv ? c->latU : d->latU;
		e->lonU = lonOv ? c->lonU : d->lonU;
	}
#endif
}


/* ---- APRS-unify: єдине джерело істини ------------------------------------------------------------------------ */

#define APRSM_MAGIC_VER_RAW  0x4153U   /* APRS_MAGIC_VERSION (codeplug.c) */

void aprsModeMicroToFixed24(int32_t u, uint8_t b[3])
{
	uint32_t a = (u < 0) ? (0U - (uint32_t)u) : (uint32_t)u;
	uint32_t ip = a / 1000000UL;
	uint32_t dp = ((a % 1000000UL) + 50UL) / 100UL;   /* частка -- у 1E-4 градуса (100 мікроградусів), округлення до найближчого */
	uint32_t v;

	if (dp >= 10000UL)
	{
		ip++;
		dp -= 10000UL;
	}
	v = (ip << 15) | dp;
	if ((u < 0) && (v != 0U))
	{
		v |= 0x800000UL;
	}
	b[0] = (uint8_t)v;
	b[1] = (uint8_t)(v >> 8);
	b[2] = (uint8_t)(v >> 16);
}

/* Заготовка нового слота (коли в кодплазі конфігів APRS нема зовсім): запасні значення режиму (WIDE1-1, WIDE2-1, автомобіль), QSY ввімкнено --
 * як було до unify, коли QSY у режимі був увімкнений типово. Назву слота -- «APRS», дописка 0xFF (імена в кодплазі 0xFF); шляхи й коментар -- дописка 0. */
void aprsModeStoreBlank(aprsModeStore_t *s)
{
	memset(&s->raw, 0, sizeof(s->raw));
	memset(s->raw.name, 0xFF, sizeof(s->raw.name));
	memcpy(s->raw.name, "APRS", 4);
	memcpy(s->raw.paths[0].name, "WIDE1", 5);
	s->raw.paths[0].ssid = 1;
	memcpy(s->raw.paths[1].name, "WIDE2", 5);
	s->raw.paths[1].ssid = 1;
	s->raw.iconIndex = (uint8_t)('>' - '!');
	s->raw.flags = APRSM_RAW_FLAG_QSY;
	s->raw.magicVer = APRSM_MAGIC_VER_RAW;
	s->rawValid = false;
}

/* Позивний -> ім'я рації (8 байт, дописка 0xFF -- як codeplugUtilConvertStringToBuf()). true -- змінилося. */
bool aprsModeStoreSetCall(aprsModeStore_t *s, const char *call, bool *valid)
{
	char n[APRSM_CALL_LEN];
	uint8_t nb[APRSM_NAME_RAW_LEN];

	if (valid != NULL)
	{
		*valid = false;
	}
	if (call == NULL)
	{
		return false;
	}
	(void)aprsModeNormCall(n, sizeof(n), call);
	if (aprsModeCallValid(n) == false)
	{
		return false;
	}
	if (valid != NULL)
	{
		*valid = true;
	}
	memset(nb, 0xFF, sizeof(nb));
	memcpy(nb, n, strlen(n));
	if (memcmp(nb, s->name, sizeof(nb)) == 0)
	{
		return false;
	}
	memcpy(s->name, nb, sizeof(nb));
	return true;
}

void aprsModeStoreSetFlag(aprsModeStore_t *s, uint8_t mask, bool on)
{
	s->raw.flags = (uint8_t)(on ? (s->raw.flags | mask) : (s->raw.flags & (uint8_t)~mask));
}

static void putStr(char *dst, size_t n, const char *src)
{
	size_t k = strnlen(src, n);

	memset(dst, 0, n);
	memcpy(dst, src, k);
}

unsigned aprsModeFold(aprsModeCfg_t *c, aprsModeStore_t *s, const aprsModeDefaults_t *d)
{
	aprsModeRawCfg_t before;
	aprsModeRawCfg_t *w = &s->raw;
	uint16_t ov = (uint16_t)(c->ov & APRSM_OV_ALL & (uint16_t)~APRSM_OV_LEGACY_CALL);

#if defined(POS_CELLS)
	ov &= (uint16_t)~(APRSM_OV_LAT | APRSM_OV_LON);   /* R132-POSCELLS: старий оверрайд позиції НЕ згортається в профіль і не стирається з блока (байти лишаються як є) */
#endif
	if (ov == 0U)
	{
		return 0U;
	}
	memcpy(&before, w, sizeof(before));
	if (ov & APRSM_OV_FREQ)
	{
		w->txFrequency = c->freq;
	}
	if (ov & APRSM_OV_SSID)
	{
		w->senderSSID = c->ssid;
	}
	for (int p = 0; p < 2; p++)
	{
		if (ov & ((p == 0) ? APRSM_OV_PATH1 : APRSM_OV_PATH2))
		{
			putStr(w->paths[p].name, sizeof(w->paths[p].name), c->path[p]);
			w->paths[p].ssid = c->pathSsid[p];
		}
	}
	if (ov & APRSM_OV_ICON)
	{
		w->iconTable = c->iconTable;
		w->iconIndex = c->iconIndex;
	}
	if (ov & APRSM_OV_COMMENT)
	{
		putStr(w->comment, sizeof(w->comment), c->comment);
	}
	if (ov & APRSM_OV_AMB)
	{
		w->flags = (uint8_t)((w->flags & (uint8_t)~APRSM_RAW_FLAG_AMB_MASK) | (uint8_t)((c->ambiguity & 7U) << 5));
	}
	if (ov & (APRSM_OV_LAT | APRSM_OV_LON))
	{
		/* Широта й довгота в слоті ЗАВЖДИ парою (прапорець USE_POSITION). Задано лише одну, а другої звідки взяти нема (слот без позиції й позиції в
		 * налаштуваннях рації нема) -- біт лишається в блоці, поки не задано другу. */
		bool useSlot = ((w->flags & APRSM_RAW_FLAG_USE_POSITION) != 0U);
		bool haveOther = useSlot || ((d != NULL) && d->hasPos);
		bool both = ((ov & APRSM_OV_LAT) != 0U) && ((ov & APRSM_OV_LON) != 0U);

		if (both || haveOther)
		{
			int32_t la = (ov & APRSM_OV_LAT) ? c->latU : (useSlot ? aprsModeFixed24ToMicro(w->latitude) : d->latU);
			int32_t lo = (ov & APRSM_OV_LON) ? c->lonU : (useSlot ? aprsModeFixed24ToMicro(w->longitude) : d->lonU);

			aprsModeMicroToFixed24(la, w->latitude);
			aprsModeMicroToFixed24(lo, w->longitude);
			w->flags |= APRSM_RAW_FLAG_USE_POSITION;
		}
		else
		{
			ov &= (uint16_t)~(APRSM_OV_LAT | APRSM_OV_LON);
		}
	}
	c->ov &= (uint16_t)~ov;
	return ((memcmp(&before, w, sizeof(before)) != 0) || (s->rawValid == false)) ? APRSM_FOLD_RAW : 0U;
}

uint8_t aprsModeNearestInitial(uint8_t oldIdx, const uint16_t *secs, unsigned n)
{
	uint32_t target = (uint32_t)aprsModeIntervalMinutes(oldIdx) * 60UL;
	unsigned best = 0U;
	uint32_t bestD = 0xFFFFFFFFUL;

	for (unsigned i = 0; i < n; i++)
	{
		uint32_t dd = (secs[i] > target) ? (secs[i] - target) : (target - secs[i]);

		if ((dd < bestD) || ((dd == bestD) && (secs[i] > secs[best])))   /* порівну -- довший інтервал (менше ефіру) */
		{
			bestD = dd;
			best = i;
		}
	}
	return (uint8_t)best;
}

unsigned aprsModeMigrate(aprsModeCfg_t *c, aprsModeStore_t *s, const aprsModeDefaults_t *d,
		uint8_t *initialInterval, const uint16_t *secs, unsigned n)
{
	unsigned r = 0U;

	if (c->ov & APRSM_OV_MIGRATED)
	{
		return 0U;
	}
	if ((c->ov & APRSM_OV_LEGACY_CALL) && aprsModeStoreSetCall(s, c->legacyCall, NULL))
	{
		r |= APRSM_FOLD_NAME;
	}
	c->ov &= (uint16_t)~APRSM_OV_LEGACY_CALL;
	memset(c->legacyCall, 0, sizeof(c->legacyCall));
	r |= aprsModeFold(c, s, d);
	if ((c->interval != 0U) && (initialInterval != NULL) && (secs != NULL))
	{
		uint8_t t = aprsModeNearestInitial(c->interval, secs, n);

		if (t != *initialInterval)
		{
			*initialInterval = t;
			r |= APRSM_FOLD_INIT;
		}
	}
	c->interval = 0U;
	if (c->qsyOff != 0U)
	{
		if (s->raw.flags & APRSM_RAW_FLAG_QSY)
		{
			s->raw.flags &= (uint8_t)~APRSM_RAW_FLAG_QSY;
			r |= APRSM_FOLD_RAW;
		}
		c->qsyOff = 0U;
	}
	c->ov |= APRSM_OV_MIGRATED;
	return r | APRSM_FOLD_BLOCK;
}

void aprsModeToBeaconCfg(const aprsModeEff_t *e, aprsModeRawCfg_t *out)
{
	memset(out, 0, sizeof(*out));
	snprintf(out->name, sizeof(out->name), "APRSM");
	out->senderSSID = e->ssid;
	/* aprsSendPacket() завжди кладе в заголовок щонайменше один шлях (другий -- лише якщо strlen(name) != 0).
	 * Перший шлях порожній, а другий є -- другий стає першим; обидва порожні -- WIDE1-1 (повністю без
	 * шляху прошивка передати не вміє). */
	int src0 = 0, src1 = 1;
	if (e->path[0][0] == 0)
	{
		src0 = 1;
		src1 = -1;
	}
	for (int p = 0; p < 2; p++)
	{
		int s = (p == 0) ? src0 : src1;

		if ((s >= 0) && (e->path[s][0] != 0))
		{
			memcpy(out->paths[p].name, e->path[s], strnlen(e->path[s], 6U));
			out->paths[p].ssid = e->pathSsid[s];
		}
	}
	if (out->paths[0].name[0] == 0)
	{
		memcpy(out->paths[0].name, "WIDE1", 5);
		out->paths[0].ssid = 1;
	}
	out->iconTable = e->iconTable;
	out->iconIndex = e->iconIndex;
	out->txFrequency = 0U;   /* QSY не потрібен: режим уже стоїть на частоті APRS */
	/* без USE_POSITION: позиція йде окремо; без QSY: частоти QSY нема (txFrequency 0), QSY іде в коментарі (aprsModeCommentWithQsy()). 300 бод і «тихо» -- зі слота */
	out->flags = (uint8_t)(((e->ambiguity & 0x07U) << 5) | (e->flags & (APRSM_RAW_FLAG_300_BAUDS | APRSM_RAW_FLAG_SILENT)));
}

#endif /* ENABLE_APRS_RX */
