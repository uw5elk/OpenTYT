/*
 * menuAprsSettings.c -- «Налаштування» меню «APRS» (R17 Г1): групи (Моя станція / Маяк / Розумний маяк / Позиція / Приймач / Скинути),
 * редактор полів (текст / число / вибір символу), стокові параметри бікона. Логіка збереження -- functions/aprs_mode.c
 * (aprsModeSettingsSessionOpen() / aprsModeMsgSessionClose()), екран не залежить від того, чи увімкнено «Слухати APRS».
 */
#include "functions/aprs_rx_cfg.h"
#include "user_interface/menuAprsSettings.h"
#include "user_interface/menuAprsStations.h"   /* R19: спільний малювальник списків у стоковому шрифті */

#if defined(APRS_RX)

#include "functions/aprs.h"
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/uiUtilities.h"
#include "functions/aprs_rx.h"
#include "functions/trx.h"
#include "functions/ticks.h"
#include "functions/sound.h"
#include "functions/aprs_icons.h"   /* R17: піктограми в переліку символів */
#include "user_interface/languages/aprsmode_ua.h"
#include "user_interface/languages/aprsrx_ua.h"
#include "user_interface/uiSmsKeys.h"   /* підказка літер і шпаргалка розкладки -- спільні з SMS */
#include "functions/dmr_pos.h"   /* R127-DMRPOS: група «DMR-маяк» (лише DMR_POS) */
#include "user_interface/uiPosCells.h"   /* R137-POSMENU: група «Позиція» -- список 8 комірок (лише POS_CELLS) */
#if defined(POS_CELLS)
#include "user_interface/languages/poscells_ua.h"
#endif
#if defined(DMR_POS)
#include "functions/dmr_sms.h"       /* R127-FIX2: dmrSmsPosRxCounts() */
#include "functions/dmr_data_txr.h"  /* R127-FIX2: DMR_DATA_WAKE_* */
#include "functions/dmr_sms_pdu.h"  /* R127-FIX3: DMR_SMS_RESP_* -- рядок «Відп.» */
#endif
#if defined(APRS_R66_SHEET)
#include "user_interface/languages/nameed_ua.h"   /* R66B: NAMED_* (підказка про шпаргалку) */
#endif
#include <stdio.h>
#include <stddef.h>
#include <string.h>

extern const uint16_t initialIntervalsInSecs[];

#define AM_ROW(n)           (16 + ((n) * 10))
#define AM_FREQ_STEP        1250UL         /* 12,5 кГц в одиницях 10 Гц */

#if defined(DMR_POS)
/* R127-DMRPOS: рядки групи «DMR-маяк» -- номери від 56 (після стокових AS_S_*, 32..49). AS_D_SRV відкривається числовим редактором полів. */
#define AS_D_ON             56
#define AS_D_INT            57
#define AS_D_PTT            58
#define AS_D_SRV            59
#define AS_D_ARS            60
#define AS_D_REQ            61
#define AS_D_DTX            62   /* R127-FIX1: «Відпр.:N зб.M» */
#define AS_D_WHY            63   /* R127-FIX1: «Причина:...» */
#define AS_D_RX             64   /* R127-FIX1: «Від:ID тип[!]» */
#define AS_D_WAKE           65   /* R127-FIX2: «Пробудж.:без / N мс / FAILED» */
#define AS_D_RESP           66   /* R127-FIX3: «Відп.:ACK / NACK:CRC / SACK...» (замість R127-FIX2 «Квит.») */
#define AS_D_NAM            67   /* R127-FIX2: «Нам:заг.N кв.M» */
#define AS_D_EVT            68   /* R130-EVBCN: «Звіт:після ARS / лише канал / подія / чекає PTT / PTT за N хв» */
#define AS_D_C9             69   /* R129-CRC: «CRC9:ЕN РM ?K» -- як запаковано CRC-9 у вхідних confirmed-блоках */
#define AS_D_IS_SRV(f)      ((f) == AS_D_SRV)
#else
#define AS_D_IS_SRV(f)      0
#endif

/* ---- допоміжне ----------------------------------------------------------------------------------------------- */

static void printRow(int row, const char *text)
{
	displayPrintAt(0, AM_ROW(row), text, FONT_SIZE_1);
}

/* R17: зміну відхилено, бо маяк іде зараз. Раніше settingsStep()/settingsGreen() мовчки виходили -- якщо aprsTxProgress ніколи не вертався в IDLE,
 * УСІ налаштування «не змінювались» без жодного пояснення. Тепер це видно: сповіщення + звук. */
static void notifyTxBusy(void)
{
	uiNotificationShowShort(1500, APRSM_TX_BUSY, true);
	soundSetMelody(MELODY_ERROR_BEEP);
}

static const char *fieldLabel(int f)
{
	switch (f)
	{
		case APRSM_F_FREQ:       return APRSM_L_FREQ;
		case APRSM_F_CALL:       return APRSM_L_CALL;
		case APRSM_F_SSID:       return APRSM_L_SSID;
		case APRSM_F_PATH1:      return APRSM_L_PATH1;
		case APRSM_F_PATH2:      return APRSM_L_PATH2;
		case APRSM_F_SYMBOL:     return APRSM_L_SYMBOL;
		case APRSM_F_COMMENT:    return APRSM_L_COMMENT;
		case APRSM_F_LAT:        return APRSM_L_LAT;
		case APRSM_F_LON:        return APRSM_L_LON;
		case APRSM_F_AMB:        return APRSM_L_AMB;
		case APRSM_F_SQL:        return APRSM_L_SQL;
#if defined(DMR_POS)
		case AS_D_SRV:           return DPOS_T_SRV;
#endif
		default:                 return APRSM_L_RESET;
	}
}

static bool fieldIsNumeric(int f)
{
	return ((f == APRSM_F_FREQ) || (f == APRSM_F_LAT) || (f == APRSM_F_LON) || AS_D_IS_SRV(f));
}

static bool fieldHasEditor(int f)
{
	return ((f == APRSM_F_FREQ) || (f == APRSM_F_CALL) || (f == APRSM_F_PATH1) || (f == APRSM_F_PATH2) || (f == APRSM_F_SYMBOL) ||
			(f == APRSM_F_COMMENT) || (f == APRSM_F_LAT) || (f == APRSM_F_LON));
}

static void pathStr(char *b, size_t n, const char *name, uint8_t ssid)
{
	if (name[0] == 0)
	{
		snprintf(b, n, "%s", APRSM_V_EMPTY);
	}
	else
	{
		if (ssid == 0U)
		{
			snprintf(b, n, "%s", name);   /* SSID 0 -- без «-0» (R11-fix) */
		}
		else
		{
			snprintf(b, n, APRSM_V_PATH_FMT, name, (unsigned)ssid);
		}
	}
}

static void symbolStr(char *b, size_t n, const aprsModeEff_t *e)
{
	const char *name = aprsModeSymbolName(e->iconTable, e->iconIndex);
	char t = (e->iconTable == 0U) ? '/' : '\\';
	char c = (char)('!' + e->iconIndex);

	if (name == NULL)
	{
		name = aprsSymbolNameEx(t, c);   /* R17: і назви додаткової таблиці */
	}
	if (name != NULL)
	{
		snprintf(b, n, APRSM_PK_VAL, t, c, name);
	}
	else
	{
		snprintf(b, n, APRSM_PK_VAL_RAW, t, c, (unsigned)e->iconIndex);
	}
}

/* Значення поля налаштувань для рядка списку (до 15 символів, далі обрізається у printf). */
static void fieldValue(int f, char *b, size_t n)
{
	const aprsModeEff_t *e = aprsModeEff();
	const aprsModeCfg_t *c = aprsModeCfg();
	char t[20];

	switch (f)
	{
		case APRSM_F_FREQ:
			aprsModeFormatFreq(t, sizeof(t), e->freq);
			snprintf(b, n, APRSM_V_FREQ, t);
			break;
		case APRSM_F_CALL:
			snprintf(b, n, APRSM_V_CALL_FMT, (e->call[0] != 0) ? e->call : APRSM_V_NONE);
			break;
		case APRSM_F_SSID:
			snprintf(b, n, "%u", (unsigned)e->ssid);
			break;
		case APRSM_F_PATH1:
			pathStr(b, n, e->path[0], e->pathSsid[0]);
			break;
		case APRSM_F_PATH2:
			pathStr(b, n, e->path[1], e->pathSsid[1]);
			break;
		case APRSM_F_SYMBOL:
			symbolStr(b, n, e);
			break;
		case APRSM_F_COMMENT:
			snprintf(b, n, "%s", (e->comment[0] != 0) ? e->comment : APRSM_V_EMPTY);
			break;
		case APRSM_F_LAT:
		case APRSM_F_LON:
			if (e->hasPos)
			{
				aprsModeFormatCoord(b, n, (f == APRSM_F_LAT) ? e->latU : e->lonU);
			}
			else
			{
				snprintf(b, n, "%s", APRSM_V_NONE);
			}
			break;
		case APRSM_F_AMB:
			snprintf(b, n, "%u", (unsigned)e->ambiguity);
			break;
		case APRSM_F_SQL:
			if (c->sql == 0U)
			{
				snprintf(b, n, "%s", APRSM_V_SQL_DEF);
			}
			else
			{
				snprintf(b, n, APRSM_V_SQL_FMT, (unsigned)((c->sql - 1U) * 5U));
			}
			break;
#if defined(DMR_POS)
		case AS_D_SRV:
			snprintf(b, n, "%lu", (unsigned long)dmrPosGetServer());
			break;
#endif
		default:
			snprintf(b, n, "%s", aprsModeUi()->resetArmed ? APRSM_V_RESET_ASK : APRSM_V_RESET);
			break;
	}
}

/* ---- редактор поля ------------------------------------------------------------------------------------------- */

/* ---- R17: вибір символу (один пункт «Символ»: перелік назв із піктограмою; для символів без назви -- «вручну»: таблиця + код) ----------------- */

#define AM_SYM_VISIBLE   3     /* R17 Г5: піктограми 24x24 -- три рядки в списку */
#define AM_SYM_ROW_H     27    /* піктограма 24x24 + проміжок 3 px */

/* Стан вибору лежить у полях редактора (розмір aprsModeUi_t не росте): mtMode -- вручну, cap -- таблиця, err -- код, pos -- номер у переліку. */
static void symPickLoad(const aprsModeEdit_t *ed, aprsSymPick_t *p)
{
	p->manual = ed->mtMode;
	p->table = ed->cap;
	p->index = ed->err;
	p->pos = (uint8_t)ed->pos;
}

static void symPickStore(aprsModeEdit_t *ed, const aprsSymPick_t *p)
{
	ed->mtMode = p->manual;
	ed->cap = p->table;
	ed->err = p->index;
	ed->pos = (int16_t)p->pos;
}

/* Піктограма 24x24; символу без піктограми -- рамка зі знаком. onBar -- малюємо на смузі вибору (кольори навпаки). */
static void symDrawIcon(int16_t x, int16_t y, uint8_t table, uint8_t index, bool onBar)
{
	char t = (table == 0U) ? '/' : '\\';
	char c = (char)('!' + index);
	bool ov = false;
	const uint8_t *ic = aprsIconFind(t, c, &ov);
	char one[2];

	if (ic != NULL)
	{
		displayDrawXBitmap(x, y, ic, APRS_ICON_W, APRS_ICON_H, (onBar == false));
	}
	else
	{
		one[0] = c;
		one[1] = 0;
		displayDrawRect(x, y, APRS_ICON_W, APRS_ICON_H, (onBar == false));
		displayPrintCore((int16_t)(x + 8), (int16_t)(y + 4), one, FONT_SIZE_3, TEXT_ALIGN_LEFT, onBar);   /* R20 Ж2.6: знак 8x16 по центру рамки */
	}
}

#if defined(ENABLE_APRS_RX_PROBE)
/* R20 Ж2: діагностичний екран «Таблиця символів» (лише diag): сітка 6x4 піктограм 24x24, сторінка 0..7 (0..3 -- первинна '/', 4..7 -- додаткова '\\').
 * Символ без піктограми -- рамка зі знаком (Ж2.6): так видно, яких піктограм бракує. Стану не має (сторінку тримає викликач) -- RAM 0. */
void menuAprsSymTableDraw(unsigned page)
{
	char title[24];
	uint8_t table = (page < MENU_APRS_SYMTAB_PAGES / 2U) ? 0U : 1U;
	unsigned base = (page % (MENU_APRS_SYMTAB_PAGES / 2U)) * MENU_APRS_SYMTAB_PER_PAGE;
	unsigned i;

	displayClearBuf();
	snprintf(title, sizeof(title), APRSM_DIAG_SYMTAB_T, (table == 0U) ? '/' : '\\', (page % (MENU_APRS_SYMTAB_PAGES / 2U)) + 1U);
	menuDisplayTitle(title);
	for (i = 0U; i < MENU_APRS_SYMTAB_PER_PAGE; i++)
	{
		unsigned idx = base + i;

		if (idx >= 94U)
		{
			break;
		}
		symDrawIcon((int16_t)(2 + ((i % 6U) * 26U)), (int16_t)(AM_ROW(0) + ((i / 6U) * 26U)), table, (uint8_t)idx, false);
	}
	displayRender();
}
#endif

static void symEditDraw(void)
{
	const aprsModeEdit_t *ed = &aprsModeUi()->edit;
	aprsSymPick_t p;
	char buf[40];

	symPickLoad(ed, &p);
	displayClearBuf();
	if (p.manual)
	{
		const char *nm;
		uint8_t tt, ii;

		menuDisplayTitle(APRSM_PK_T_MAN);
		snprintf(buf, sizeof(buf), APRSM_PK_TBL, (p.table == 0U) ? APRSM_V_TBL_PRI : APRSM_V_TBL_SEC);
		printRow(0, buf);
		snprintf(buf, sizeof(buf), APRSM_PK_CODE, (char)('!' + p.index), (unsigned)p.index);
		printRow(1, buf);
		aprsSymPickResult(&p, &tt, &ii);
		symDrawIcon(4, AM_ROW(3), tt, ii, false);
		nm = aprsSymbolNameEx((tt == 0U) ? '/' : '\\', (char)('!' + ii));
		displayPrintCore(32, (int16_t)(AM_ROW(3) + 8), (nm != NULL) ? nm : APRSM_PK_NONAME, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
		printRow(10, APRSM_PK_H_MAN);
	}
	else
	{
		int n = (int)aprsSymbolListCount();
		int top = (int)p.pos - (AM_SYM_VISIBLE / 2);

		if (top > (n - AM_SYM_VISIBLE))
		{
			top = n - AM_SYM_VISIBLE;
		}
		if (top < 0)
		{
			top = 0;
		}
		snprintf(buf, sizeof(buf), APRSM_PK_T_LIST, (unsigned)p.pos + 1U, (unsigned)n);
		menuDisplayTitle(buf);
		for (int r = 0; (r < AM_SYM_VISIBLE) && ((top + r) < n); r++)
		{
			uint8_t tt, ii;
			const char *nm = NULL;
			bool sel = ((top + r) == (int)p.pos);
			int16_t y = (int16_t)(19 + (r * AM_SYM_ROW_H));

			if (aprsSymbolListGet((unsigned)(top + r), &tt, &ii, &nm) == false)
			{
				break;
			}
			if (sel)
			{
				displayFillRect(0, (int16_t)(y - 1), DISPLAY_SIZE_X, 26, false);   /* смуга вибору */
			}
			symDrawIcon(3, y, tt, ii, sel);
			snprintf(buf, sizeof(buf), APRSM_PK_VAL, (tt == 0U) ? '/' : '\\', (char)('!' + ii), nm);
			displayPrintCore(32, (int16_t)(y + 8), buf, FONT_SIZE_1, TEXT_ALIGN_LEFT, sel);
		}
		printRow(10, APRSM_PK_H_LIST);
	}
	displayRender();
}

/* Події вибору символу. Перелік: ручка/стрілки гортають, GREEN -- вибрати, # -- вручну, RED -- скасувати.
 * Вручну: ручка/←→ -- код, ↑↓ -- таблиця, # -- назад до переліку. */
static bool symEditEvent(uiEvent_t *ev)
{
	aprsModeEdit_t *ed = &aprsModeUi()->edit;
	aprsSymPick_t p;

	if ((ev->hasEvent == false) || ((ev->events & KEY_EVENT) == 0))
	{
		return false;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		ed->active = 0U;
		return true;
	}
	symPickLoad(ed, &p);
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		aprsModeCfg_t *c = aprsModeCfg();
		uint8_t t, i;

		aprsSymPickResult(&p, &t, &i);
		c->iconTable = t;
		c->iconIndex = i;
		c->ov |= APRSM_OV_ICON;
		aprsModeCfgChanged(APRSM_OV_ICON);
		ed->active = 0U;
		return true;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_HASH))
	{
		aprsSymPickToggle(&p);
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT))
	{
		aprsSymPickStep(&p, 1);
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		aprsSymPickStep(&p, -1);
	}
	else if (KEYCHECK_PRESS(ev->keys, KEY_DOWN) || KEYCHECK_PRESS(ev->keys, KEY_UP))
	{
		if (p.manual)
		{
			aprsSymPickTable(&p);
		}
		else
		{
			aprsSymPickStep(&p, KEYCHECK_PRESS(ev->keys, KEY_DOWN) ? 1 : -1);
		}
	}
	else
	{
		return false;
	}
	symPickStore(ed, &p);
	return true;
}


static void editOpen(int field)
{
	aprsModeUi_t *u = aprsModeUi();
	aprsModeEdit_t *ed = &u->edit;
	const aprsModeEff_t *e = aprsModeEff();

	memset(ed, 0, sizeof(*ed));
#if defined(APRS_R66_SHEET)
	u->msg.layout = 0U;      /* R66B: шпаргалка розкладки закрита (msg.layout спільне з набором повідомлення APRS -- вони не відкриті разом) */
	u->msg.swallowUp = 0U;
#endif
	ed->active = 1U;
	ed->field = (uint8_t)field;
	if (field == APRSM_F_SYMBOL)
	{
		aprsSymPick_t p;

		aprsSymPickInit(&p, e->iconTable, e->iconIndex);
		symPickStore(ed, &p);
		return;
	}
	switch (field)
	{
		case APRSM_F_FREQ:
			ed->cap = 10U;
			break;   /* числові поля -- з порожнього рядка */
		case APRSM_F_LAT:
		case APRSM_F_LON:
			ed->cap = 11U;
			break;
#if defined(DMR_POS)
		case AS_D_SRV:
			ed->cap = 8U;    /* до 16777215 -- 8 цифр, з порожнього рядка, як інші числові */
			break;
#endif
		case APRSM_F_CALL:
			ed->cap = 6U;
			ed->mtMode = SMS_MT_LAT_UP;
			snprintf(ed->buf, sizeof(ed->buf), "%s", e->call);
			break;
		case APRSM_F_PATH1:
		case APRSM_F_PATH2:
		{
			int p = (field == APRSM_F_PATH1) ? 0 : 1;

			ed->cap = 8U;   /* «WIDE1-1» */
			ed->mtMode = SMS_MT_LAT_UP;
			if (e->path[p][0] != 0)
			{
				if (e->pathSsid[p] == 0U)
				{
					snprintf(ed->buf, sizeof(ed->buf), "%s", e->path[p]);   /* SSID 0 -- без «-0» (R11-fix) */
				}
				else
				{
					snprintf(ed->buf, sizeof(ed->buf), "%s-%u", e->path[p], (unsigned)e->pathSsid[p]);
				}
			}
			break;
		}
		default:   /* COMMENT */
			ed->cap = APRSM_COMMENT_MAX;
			ed->mtMode = SMS_MT_DEFAULT;
			snprintf(ed->buf, sizeof(ed->buf), "%s", e->comment);
			break;
	}
	ed->pos = (int16_t)strlen(ed->buf);
}

static void editDraw(void)
{
	aprsModeEdit_t *ed = &aprsModeUi()->edit;
	char buf[40], t[24];
	bool numeric = fieldIsNumeric(ed->field);
	int row = 1;

	if (ed->field == APRSM_F_SYMBOL)
	{
		symEditDraw();
		return;
	}
#if defined(APRS_R66_SHEET)
	if (aprsModeUi()->msg.layout && (numeric == false))
	{
		/* R66B: шпаргалка розкладки (ВНИЗ) -- та сама, що в «Повідомленнях» і при наборі повідомлення APRS */
		char sheetTitle[24];

		snprintf(sheetTitle, sizeof(sheetTitle), NAMED_SHEET_TITLE_FMT, smsMtModeLabel(ed->mtMode));
		uiSmsKeyLayoutDraw(ed->mtMode, sheetTitle, NAMED_SHEET_HINT);
		displayRender();
		return;
	}
#endif
	displayClearBuf();
	menuDisplayTitle(fieldLabel(ed->field));
	if (numeric)
	{
		fieldValue(ed->field, t, sizeof(t));
		snprintf(buf, sizeof(buf), APRSM_E_NOW, t);
		printRow(row++, buf);
	}
	/* Рядок введення з курсором; поточний символ, що гортається, вже в buf. */
	snprintf(buf, sizeof(buf), "%s%s", ed->buf, (ed->mt.key == 0) ? "_" : "");
	displayPrintAt(0, AM_ROW(row + 1), buf, (ed->cap <= 12U) ? FONT_SIZE_2 : FONT_SIZE_1);
	row += 3;
	if (numeric == false)
	{
		snprintf(buf, sizeof(buf), APRSM_E_MODE, smsMtModeLabel(ed->mtMode));
		printRow(row++, buf);
	}
	switch (ed->field)
	{
		case APRSM_F_FREQ:    printRow(row++, APRSM_E_RANGE_FREQ);  break;
		case APRSM_F_LAT:     printRow(row++, APRSM_E_RANGE_LAT);   break;
		case APRSM_F_LON:     printRow(row++, APRSM_E_RANGE_LON);   break;
		case APRSM_F_CALL:    printRow(row++, APRSM_E_FMT_CALL);    break;
		case APRSM_F_COMMENT: printRow(row++, APRSM_E_FMT_COMMENT); break;
#if defined(DMR_POS)
		case AS_D_SRV:        printRow(row++, DPOS_E_RANGE_SRV);    break;
#endif
		default:              printRow(row++, APRSM_E_FMT_PATH);    break;
	}
	if (numeric)
	{
		printRow(row++, APRSM_E_EMPTY_CANCEL);
	}
#if defined(APRS_R66_SHEET)
	else
	{
		printRow(row++, NAMED_DOWN_HINT);   /* R66B: підказка про шпаргалку (ВНИЗ) */
	}
#endif
	if (ed->err)
	{
		printRow(8, APRSM_E_ERR);
	}
	if (ed->field == APRSM_F_LAT || ed->field == APRSM_F_LON)
	{
		printRow(9, APRSM_E_HINT_COORD);
	}
	else if (numeric)
	{
		printRow(9, APRSM_E_HINT_NUM);
	}
	else
	{
		printRow(9, APRSM_E_HINT_TEXT);
	}
	printRow(10, numeric ? APRSM_E_HINT_BS : APRSM_E_HINT1);
	displayRender();
}

/* Текст редактора без хвостових пробілів. */
static void editTrimmed(const aprsModeEdit_t *ed, char *out, size_t n)
{
	size_t len = strlen(ed->buf);

	if (len >= n)
	{
		len = n - 1U;
	}
	memcpy(out, ed->buf, len);
	out[len] = 0;
	while ((len > 0U) && (out[len - 1U] == ' '))
	{
		out[--len] = 0;
	}
}

/* «NAME-S» -> ім'я (A-Z0-9, до 6) і SSID 0..7; порожній рядок -- «шляху нема». */
static bool parsePath(const char *txt, char name[APRSM_CALL_LEN], uint8_t *ssid)
{
	const char *dash = strchr(txt, '-');
	size_t nl = (dash != NULL) ? (size_t)(dash - txt) : strlen(txt);
	char raw[8];

	name[0] = 0;
	*ssid = 0U;
	if (txt[0] == 0)
	{
		return true;
	}
	if ((nl == 0U) || (nl > 6U))
	{
		return false;
	}
	memcpy(raw, txt, nl);
	raw[nl] = 0;
	if ((aprsModeNormCall(name, APRSM_CALL_LEN, raw) != nl) || (aprsModeCallValid(name) == false))
	{
		return false;
	}
	if (dash != NULL)
	{
		dash++;
		if ((dash[0] < '0') || (dash[0] > '9') || (dash[1] != 0) || ((dash[0] - '0') > 7))
		{
			return false;
		}
		*ssid = (uint8_t)(dash[0] - '0');
	}
	return true;
}

/* Прийняти введене. 0 -- збережено, 1 -- невірне значення, 2 -- порожньо в числовому полі (без змін). */
static int editApply(aprsModeEdit_t *ed)
{
	aprsModeCfg_t *c = aprsModeCfg();
	char txt[APRSM_COMMENT_LEN + 2];
	uint16_t bit = 0;

	editTrimmed(ed, txt, sizeof(txt));
	switch (ed->field)
	{
		case APRSM_F_FREQ:
		{
			uint32_t f;

			if (txt[0] == 0)
			{
				return 2;
			}
			if ((aprsModeParseFreq(txt, &f) == false) || (aprsModeFreqValid(f) == false))
			{
				return 1;
			}
			if (aprsModeIsTransmitting())
			{
				notifyTxBusy();   /* R17: частоту посеред маяка не міняємо (радіо не перебудувати) -- і кажемо про це */
				return 2;
			}
			c->freq = f;
			bit = APRSM_OV_FREQ;
			break;
		}
		case APRSM_F_LAT:
		case APRSM_F_LON:
		{
			int32_t u;
			bool isLat = (ed->field == APRSM_F_LAT);

			if (txt[0] == 0)
			{
				return 2;
			}
			if (aprsModeParseCoord(txt, isLat, &u) == false)
			{
				return 1;
			}
			if (isLat)
			{
				c->latU = u;
				bit = APRSM_OV_LAT;
			}
			else
			{
				c->lonU = u;
				bit = APRSM_OV_LON;
			}
			break;
		}
#if defined(DMR_POS)
		case AS_D_SRV:
		{
			uint32_t id = 0U;

			if (txt[0] == 0)
			{
				return 2;
			}
			for (const char *q = txt; *q != 0; q++)
			{
				if ((*q < '0') || (*q > '9'))
				{
					return 1;
				}
				id = (id * 10U) + (uint32_t)(*q - '0');
			}
			if ((id == 0U) || (id > DMR_POS_SERVER_MAX))
			{
				return 1;
			}
			dmrPosSetServer(id);   /* запис блоку 21 -- при виході з групи / з «Налаштувань» */
			return 0;
		}
#endif
		case APRSM_F_CALL:
		{
			char call[APRSM_CALL_LEN];

			if ((aprsModeNormCall(call, sizeof(call), txt) != strlen(txt)) || (aprsModeCallValid(call) == false))
			{
				return 1;
			}
			/* APRS-unify: позивний -- одне поле, ім'я рації (EEPROM 0x00E0); пишеться після паузи, як і слот */
			return aprsModeSetCall(call) ? 0 : 1;
		}
		case APRSM_F_PATH1:
		case APRSM_F_PATH2:
		{
			int p = (ed->field == APRSM_F_PATH1) ? 0 : 1;
			char name[APRSM_CALL_LEN];
			uint8_t ssid;

			if (parsePath(txt, name, &ssid) == false)
			{
				return 1;
			}
			memcpy(c->path[p], name, sizeof(c->path[p]));
			c->pathSsid[p] = ssid;
			bit = (p == 0) ? APRSM_OV_PATH1 : APRSM_OV_PATH2;
			break;
		}
		default:   /* COMMENT: cp1251 як є; до 24 символів */
			memset(c->comment, 0, sizeof(c->comment));
			memcpy(c->comment, txt, strnlen(txt, APRSM_COMMENT_MAX));
			bit = APRSM_OV_COMMENT;
			break;
	}
	c->ov |= bit;
	aprsModeCfgChanged(bit);
	return 0;
}

/* Подія редактора. Повертає true, якщо екран треба перемалювати. */
static bool editEvent(uiEvent_t *ev)
{
	aprsModeEdit_t *ed = &aprsModeUi()->edit;
	uint32_t now = ticksGetMillis();
	bool numeric = fieldIsNumeric(ed->field);

	if (ed->field == APRSM_F_SYMBOL)
	{
		return symEditEvent(ev);
	}
	if ((ev->hasEvent == false) || ((ev->events & KEY_EVENT) == 0))
	{
		return false;
	}
#if defined(APRS_R66_SHEET)
	if (numeric == false)
	{
		/* R66B: шпаргалка розкладки. Відкрита -- лише нове НАТИСКАННЯ закриває її (відпускання ВНИЗ -- ні) і ніщо не доходить до зеленої/червоної;
		 * клавіша, що закрила, -- її відпускання ковтаємо (як у menuAprsMode.c). */
		aprsModeUi_t *u = aprsModeUi();

		if (u->msg.layout)
		{
			if ((ev->keys.event & KEY_MOD_PRESS) && ((ev->keys.event & KEY_MOD_LONG) == 0))
			{
				u->msg.layout = 0U;
				u->msg.swallowUp = (ev->keys.event & KEY_MOD_UP) ? 0U : (uint8_t)ev->keys.key;
			}
			return true;
		}
		if (u->msg.swallowUp != 0U)
		{
			if ((ev->keys.key == (char)u->msg.swallowUp) && (ev->keys.event & KEY_MOD_UP))
			{
				u->msg.swallowUp = 0U;
				return false;
			}
			if (ev->keys.event & KEY_MOD_PRESS)
			{
				u->msg.swallowUp = 0U;
			}
		}
		if (KEYCHECK_PRESS(ev->keys, KEY_DOWN))
		{
			smsMtCommit(&ed->mt, &ed->pos);   /* символ, що гортається, -- у текст */
			u->msg.layout = 1U;
			return true;
		}
	}
#endif
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		ed->active = 0U;
		return true;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		smsMtCommit(&ed->mt, &ed->pos);
		int r = editApply(ed);

		if (r == 1)
		{
			ed->err = 1U;
			soundSetMelody(MELODY_ERROR_BEEP);
		}
		else
		{
			ed->active = 0U;
		}
		return true;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_LEFT))
	{
		ed->err = 0U;
		if (numeric)
		{
			if (ed->pos > 0)
			{
				ed->buf[--ed->pos] = 0;
			}
		}
		else
		{
			smsMtBackspace(&ed->mt, ed->buf, &ed->pos);
		}
		return true;
	}
	if ((ev->keys.event & KEY_MOD_LONG) || ((ev->keys.event & KEY_MOD_PRESS) == 0))
	{
		return false;
	}

	if (numeric)
	{
		char ch = 0;

		if ((ev->keys.key >= '0') && (ev->keys.key <= '9'))
		{
			ch = (char)ev->keys.key;
		}
		else if (ev->keys.key == KEY_STAR)
		{
			ch = '.';
		}
		else if ((ev->keys.key == KEY_HASH) && (ed->field != APRSM_F_FREQ))
		{
			ch = '-';
		}
		if ((ch != 0) && (ed->pos < (int16_t)ed->cap))
		{
			ed->buf[ed->pos++] = ch;
			ed->buf[ed->pos] = 0;
			ed->err = 0U;
		}
		return true;
	}

	if (ev->keys.key == KEY_HASH)
	{
		smsMtCommit(&ed->mt, &ed->pos);
		ed->mtMode = smsMtModeNext(ed->mtMode);
		return true;
	}
	{
		char k = (char)ev->keys.key;

		if (smsMtKeyMap(ed->mtMode, k) != NULL)
		{
			bool same = (ed->mt.key == k) && ((now - ed->keyMs) < SMS_MT_TIMEOUT_MS);

			ed->err = 0U;
			if (smsMtKey(&ed->mt, ed->mtMode, k, same, ed->buf, &ed->pos, (int)ed->cap) == 1)
			{
				ed->keyMs = now;
			}
			return true;
		}
	}
	return false;
}



static int wrapStep(int v, int dir, int max)   /* 0..max, по колу */
{
	v += dir;
	if (v < 0)
	{
		v = max;
	}
	else if (v > max)
	{
		v = 0;
	}
	return v;
}

/* ←→ у налаштуваннях: перелічувані поля. */
static void settingsStep(int f, int dir)
{
	aprsModeCfg_t *c = aprsModeCfg();
	const aprsModeEff_t *e = aprsModeEff();
	uint16_t bit = 0;

	switch (f)
	{
		case APRSM_F_FREQ:
		{
			uint32_t f = (dir > 0) ? (e->freq + AM_FREQ_STEP) : (e->freq - AM_FREQ_STEP);

			if (aprsModeIsTransmitting())
			{
				notifyTxBusy();   /* R17: перебудова радіо посеред маяка неможлива; решту налаштувань можна міняти й під час маяка (кадр уже складено) */
				return;
			}
			if (aprsModeFreqValid(f))
			{
				c->freq = f;
				bit = APRSM_OV_FREQ;
			}
			break;
		}
		case APRSM_F_SSID:
			c->ssid = (uint8_t)wrapStep(e->ssid, dir, 15);
			bit = APRSM_OV_SSID;
			break;
		case APRSM_F_SYMBOL:
		{
			/* ручка на пункті «Символ»: крок по переліку названих (а для символу без назви -- по коду) без відкриття вибору */
			aprsSymPick_t p;
			uint8_t t, i;

			aprsSymPickInit(&p, e->iconTable, e->iconIndex);
			aprsSymPickStep(&p, dir);
			aprsSymPickResult(&p, &t, &i);
			c->iconTable = t;
			c->iconIndex = i;
			bit = APRSM_OV_ICON;
			break;
		}
		case APRSM_F_AMB:
			c->ambiguity = (uint8_t)wrapStep(e->ambiguity, dir, 7);
			bit = APRSM_OV_AMB;
			break;
		case APRSM_F_SQL:
			c->sql = (uint8_t)wrapStep(c->sql, dir, APRSM_SQL_MAX);
			bit = 0x8000U;
			break;
		default:
			return;
	}
	if (bit != 0x8000U)
	{
		c->ov |= bit;
	}
	aprsModeCfgChanged(bit);
}


/* ================================================================================================================ */
/* R17 Г1: меню «Налаштування» -- групи (Моя станція / Маяк / Розумний маяк / Позиція / Приймач / Скинути).           */
/*                                                                                                                  */
/* Рядки двох видів:                                                                                                */
/*  - поля «Режиму APRS» (APRSM_F_*: позивний, SSID, символ, коментар, шляхи, позиція, частота, шумодав...) -- лежать у */
/*    aprsModeCfg() і пишуться у флеш після паузи в редагуванні (aprsModeCfgSessionTick()) або при закритті сесії;     */
/*  - стокові налаштування бікона (AS_S_*: режим, потужність, інтервал, стиснення, розумний маяк, джерело позиції) -- */
/*    редагуються в aprsSettingsCopy, як у стоковому меню «Налаштування APRS», і застосовуються при закритті сесії   */
/*    (aprsModeMsgSessionClose()); «Вікно маяка» застосовується одразу (aprsRxBcnWinSetMode() побічних дій не має).   */
/* Стан екрана -- у aprsModeUi() (блок сесії, нових змінних нема): u->msg.view -- рівень (0 групи, 1 рядки),          */
/* u->scroll -- група, u->sel -- рядок у групі, u->resetArmed -- «Скинути»: перше GREEN натиснуто.                    */
/* ================================================================================================================ */

#define AS_LEVEL(u)      ((u)->msg.view)
#define AS_LEVEL_GROUPS  0U
#define AS_LEVEL_ROWS    1U

/* Стокові рядки: номери від 32, щоб не збігатися з APRSM_F_*. */
enum
{
	AS_S_MODE = 32, AS_S_POWER, AS_S_BINT, AS_S_COMPR, AS_S_SLOW, AS_S_FAST, AS_S_LOWSPD, AS_S_HISPD, AS_S_ANGLE, AS_S_SLOPE,
	AS_S_TIME, AS_S_DECAY, AS_S_SOURCE, AS_S_BCNWIN,
	AS_S_QSY, AS_S_BAUD, AS_S_SILENT, AS_S_USEPOS,   /* R21 З4 / APRS-unify: прапорці СЛОТА конфігу APRS (QSY, 300 бод, «тихо», «використовувати позицію»), лише при APRS_R21_QSY */
	AS_S_NOPOS     /* R137-POSMENU: рядок ЛИШЕ ДЛЯ ЧИТАННЯ «Позиції нема!» у «DMR-маяк» (< AS_D_ON); нові рядки -- в кінці, номери наявних не зсунуто */
};

#if defined(FORK_NO_GPS_MENU)
/* APRS-fix N1.5: без GPS у групі «Розумний маяк» не лишається жодного видимого рядка -- групу зі списку прибрано (AS_G_SMART навмисно не визначено). */
#if defined(DMR_POS)
enum { AS_G_STATION = 0, AS_G_BEACON, AS_G_POS, AS_G_RX, AS_G_DMRPOS, AS_G_RESET, AS_G_COUNT };   /* R127-DMRPOS: «DMR-маяк» -- перед «Скинути» */
#else
enum { AS_G_STATION = 0, AS_G_BEACON, AS_G_POS, AS_G_RX, AS_G_RESET, AS_G_COUNT };
#endif
#else
#if defined(DMR_POS)
enum { AS_G_STATION = 0, AS_G_BEACON, AS_G_SMART, AS_G_POS, AS_G_RX, AS_G_DMRPOS, AS_G_RESET, AS_G_COUNT };
#else
enum { AS_G_STATION = 0, AS_G_BEACON, AS_G_SMART, AS_G_POS, AS_G_RX, AS_G_RESET, AS_G_COUNT };
#endif
#endif

static const uint8_t asRowsStation[] = { APRSM_F_CALL, APRSM_F_SSID, APRSM_F_SYMBOL, APRSM_F_COMMENT };
static const uint8_t asRowsBeacon[] = { AS_S_MODE, AS_S_POWER, AS_S_BINT, APRSM_F_PATH1, APRSM_F_PATH2, AS_S_COMPR
#if defined(APRS_R21_QSY)
		, AS_S_QSY, AS_S_BAUD, AS_S_SILENT
#endif
		};
#if !defined(FORK_NO_GPS_MENU)
/* APRS-fix N1: без GPS (FORK_NO_GPS_MENU) група «Розумний маяк» прихована ЦІЛКОМ: швидкість і курс завжди «стоїмо», тож швидкий період, пороги, кут/нахил/час
 * повороту, «Повільний» (частина розумного маяка), «Затухання» (без зсуву позиції скидання не настає, інтервал розтягується до максимуму) і пресети цифрами
 * (задають саме ці параметри) сенсу не мають. Логіка й значення в налаштуваннях не чіпаються; повернути все -- прибрати FORK_NO_GPS_MENU (applicationMain.h). */
static const uint8_t asRowsSmart[] = { AS_S_SLOW, AS_S_FAST, AS_S_LOWSPD, AS_S_HISPD, AS_S_ANGLE, AS_S_SLOPE, AS_S_TIME, AS_S_DECAY };
#endif
#if defined(POS_CELLS)
/* R137-POSMENU: екран групи «Позиція» -- список 8 комірок і «Неточність» під ними (uiPosCells.c, гілки AS_G_POS у asDraw() / asLevelEvent());
 * звичайні рядки групи тут не малюються. QSY-частота профілю -- у групі «Приймач» (APRSM_F_FREQ), не чіпано. */
static const uint8_t asRowsPos[] = { APRSM_F_AMB };
#else
static const uint8_t asRowsPos[] = {
#if !defined(FORK_NO_GPS_MENU)
		AS_S_SOURCE,   /* APRS-ui M5: «Джерело» (канал / GPS) -- без GPS єдине джерело «канал/вручну», рядок прихований; поле в блоці бікона лишається */
#endif
		APRSM_F_LAT, APRSM_F_LON, APRSM_F_AMB
#if defined(APRS_R21_QSY)
		, AS_S_USEPOS
#endif
		};
#endif /* POS_CELLS */
static const uint8_t asRowsRx[] = { APRSM_F_FREQ, APRSM_F_SQL, AS_S_BCNWIN };
#if defined(DMR_POS)
/* R127-DMRPOS (рішення 6, 8): без «формату» і «типу виклику»; два останні рядки -- лише показ стану. */
static const uint8_t asRowsDmrPos[] = {
#if defined(POS_CELLS)
		AS_S_NOPOS,     /* R137-POSMENU: ПЕРШИЙ рядок; показується лише коли позиції нема (asGroupRows()) */
#endif
		AS_D_ON, AS_D_INT, AS_D_PTT, AS_D_SRV, AS_D_ARS, AS_D_REQ, AS_D_EVT, AS_D_DTX, AS_D_WHY, AS_D_RX, AS_D_WAKE, AS_D_RESP, AS_D_NAM, AS_D_C9 };   /* R127-FIX1: + 3 рядки діагностики; R127-FIX2: + 3; R127-FIX3: «Квит.» -> «Відп.»; R130-EVBCN: + «Звіт»; R129-CRC: + «CRC9» */
#endif

typedef struct
{
	const uint8_t *rows;
	uint8_t        n;
	const char    *name;
} asGroup_t;

#define AS_N(a)  ((uint8_t)(sizeof(a) / sizeof((a)[0])))

static const asGroup_t asGroups[AS_G_COUNT] =
{
	{ asRowsStation, AS_N(asRowsStation), APRSM_G_STATION },
	{ asRowsBeacon,  AS_N(asRowsBeacon),  APRSM_G_BEACON },
#if !defined(FORK_NO_GPS_MENU)
	{ asRowsSmart,   AS_N(asRowsSmart),   APRSM_G_SMART },
#endif
	{ asRowsPos,     AS_N(asRowsPos),     APRSM_G_POS },
	{ asRowsRx,      AS_N(asRowsRx),      APRSM_G_RX },
#if defined(DMR_POS)
	{ asRowsDmrPos,  AS_N(asRowsDmrPos),  DPOS_G_TITLE },
#endif
	{ NULL,          0U,                  APRSM_G_RESET }
};

/* Видимі рядки групи g. R137-POSMENU: у «DMR-маяк» перший рядок («Позиції нема!») -- лише коли позиції нема. */
static const uint8_t *asGroupRows(int g, int *n)
{
	const asGroup_t *grp = &asGroups[((g >= 0) && (g < AS_G_COUNT)) ? g : 0];
	const uint8_t *rows = grp->rows;

	*n = (int)grp->n;
#if defined(POS_CELLS) && defined(DMR_POS)
	if ((g == AS_G_DMRPOS) && settingsLocationIsValid())
	{
		rows++;
		(*n)--;
	}
#endif
	return rows;
}

static int asRowId(const aprsModeUi_t *u)
{
	int n;
	const uint8_t *rows = asGroupRows((int)u->scroll, &n);

	return ((int)u->sel < n) ? (int)rows[u->sel] : -1;
}

/* Стокові рядки -- таблицями (менше коду: діагностична збірка впритул до фіксованої адреси кодека). Числові: поле aprsSettingsCopy.smart.* (зсув, межі
 * стокового меню, крок із SK2); перелічувані: індекс 0..count-1 (режим бікона, джерело позиції, вікно маяка, стиснення, затухання). */
typedef struct
{
	uint8_t     id;
	uint8_t     off;     /* зсув поля в aprsBeaconingSettings_t */
	uint8_t     lo;
	uint8_t     hi;
	uint8_t     step;    /* крок при утриманні SK2 */
	uint8_t     mul;     /* множник показу (нахил: 10) */
	const char *label;
	const char *fmt;
} asNum_t;

#define AS_NUM(i, f, lo, hi, st, mul, lb, fm)  { (i), (uint8_t)offsetof(aprsBeaconingSettings_t, f), (lo), (hi), (st), (mul), (lb), (fm) }
static const asNum_t asNums[] =
{
	AS_NUM(AS_S_SLOW,   smart.slowRate,  APRS_SMART_BEACON_SLOW_RATE_MIN,  APRS_SMART_BEACON_SLOW_RATE_MAX,  10U, 1U,  APRSM_L_SLOW,   APRSM_V_MIN),
	AS_NUM(AS_S_FAST,   smart.fastRate,  APRS_SMART_BEACON_FAST_RATE_MIN,  APRS_SMART_BEACON_FAST_RATE_MAX,  10U, 1U,  APRSM_L_FAST,   APRSM_V_SEC),
	AS_NUM(AS_S_LOWSPD, smart.lowSpeed,  APRS_SMART_BEACON_LOW_SPEED_MIN,  APRS_SMART_BEACON_LOW_SPEED_MAX,  4U,  1U,  APRSM_L_LOWSPD, APRSM_V_KMH),
	AS_NUM(AS_S_HISPD,  smart.highSpeed, APRS_SMART_BEACON_HIGH_SPEED_MIN, APRS_SMART_BEACON_HIGH_SPEED_MAX, 10U, 1U,  APRSM_L_HISPD,  APRSM_V_KMH),
	AS_NUM(AS_S_ANGLE,  smart.turnAngle, APRS_SMART_BEACON_TURN_ANGLE_MIN, APRS_SMART_BEACON_TURN_ANGLE_MAX, 10U, 1U,  APRSM_L_ANGLE,  APRSM_V_DEG),
	AS_NUM(AS_S_SLOPE,  smart.turnSlope, APRS_SMART_BEACON_TURN_SLOPE_MIN, APRS_SMART_BEACON_TURN_SLOPE_MAX, 10U, 10U, APRSM_L_SLOPE,  APRSM_V_PLAIN),
	AS_NUM(AS_S_TIME,   smart.turnTime,  APRS_SMART_BEACON_TURN_TIME_MIN,  APRS_SMART_BEACON_TURN_TIME_MAX,  10U, 1U,  APRSM_L_TIME,   APRSM_V_SEC),
	AS_NUM(AS_S_BINT,   initialInterval, APRS_BEACON_INITIAL_INTERVAL_MIN, APRS_BEACON_INITIAL_INTERVAL_MAX, 1U,  1U,  APRSM_L_BINT,   NULL),   /* показ -- asStockValue() */
	AS_NUM(AS_S_POWER,  power,           0U,                               0U,                               1U,  1U,  APRSM_L_POWER,  NULL)    /* верхня межа -- у asStockStep() (залежить від кодплага) */
};

typedef struct
{
	uint8_t     id;
	uint8_t     count;
	const char *label;
	const char *names[5];
} asEnum_t;

static const asEnum_t asEnums[] =
{
#if defined(FORK_NO_GPS_MENU)
	/* APRS-fix N1.2: «Розумний маяк» -- останнє значення переліку (APRS_BEACONING_MODE_SMART_BEACONING, 4) зі списку вибору прибрано; саме значення енуму й поле
	 * блока бікона не змінено (нумерація стабільна, блок пишеться й з ПК) */
	{ AS_S_MODE,   4U, APRSM_L_BMODE,  { APRSM_V_BM0, APRSM_V_BM1, APRSM_V_BM2, APRSM_V_BM3, APRSM_V_BM4 } },
#else
	{ AS_S_MODE,   5U, APRSM_L_BMODE,  { APRSM_V_BM0, APRSM_V_BM1, APRSM_V_BM2, APRSM_V_BM3, APRSM_V_BM4 } },
#endif
	{ AS_S_COMPR,  2U, APRSM_L_COMPR,  { APRSM_V_OFF, APRSM_V_ON } },
	{ AS_S_DECAY,  2U, APRSM_L_DECAY,  { APRSM_V_OFF, APRSM_V_ON } },
	{ AS_S_SOURCE, 2U, APRSM_L_SOURCE, { APRSM_V_SRC_CH, APRSM_V_SRC_GPS } },
#if defined(APRS_R21_QSY)
	{ AS_S_QSY,    2U, APRSM_L_QSY,    { APRSM_V_OFF, APRSM_V_ON } },
	{ AS_S_BAUD,   2U, APRSM_L_BAUD,   { APRSM_V_BAUD0, APRSM_V_BAUD1 } },
	{ AS_S_SILENT, 2U, APRSM_L_SILENT, { APRSM_V_OFF, APRSM_V_ON } },
#if defined(HAS_GPS) && defined(FORK_NO_GPS_MENU) && defined(LANGUAGE_BUILD_UKRAINIAN)
	/* R74B: прапорець USE_POSITION слота: вимк = позиція рації, увімк = позиція зі слота (широта/довгота цього ж меню); підпис «Джерело» -- власні рядки, спільні «Вимк/Увімк» не чіпаємо */
	{ AS_S_USEPOS, 2U, APRSM_L_USEPOS_SRC, { APRSM_V_USEPOS_RADIO, APRSM_V_USEPOS_SLOT } },
#else
	{ AS_S_USEPOS, 2U, APRSM_L_USEPOS, { APRSM_V_OFF, APRSM_V_ON } },
#endif
#endif
	{ AS_S_BCNWIN, 3U, APRSM_L_BCNWIN, { APRSRX_OPT_BCNWIN_ALL, APRSRX_OPT_BCNWIN_NEW, APRSRX_OPT_BCNWIN_OFF } }
};

static const asNum_t *asNumOf(int r)
{
	for (unsigned i = 0; i < (sizeof(asNums) / sizeof(asNums[0])); i++)
	{
		if (asNums[i].id == r)
		{
			return &asNums[i];
		}
	}
	return NULL;
}

static const asEnum_t *asEnumOf(int r)
{
	for (unsigned i = 0; i < (sizeof(asEnums) / sizeof(asEnums[0])); i++)
	{
		if (asEnums[i].id == r)
		{
			return &asEnums[i];
		}
	}
	return NULL;
}

static const char *asLabel(int r)
{
	const asNum_t *n;
	const asEnum_t *e;

	if (r < AS_S_MODE)
	{
		return fieldLabel(r);
	}
#if defined(DMR_POS)
	switch (r)
	{
		case AS_D_ON:  return DPOS_L_ON;
		case AS_D_INT: return DPOS_L_INT;     /* R130-EVBCN: «Не частіше» -- звіт після PTT (розкладу нема) */
		case AS_D_PTT: return DPOS_L_PTT;
		case AS_D_SRV: return DPOS_L_SRV;
		case AS_D_ARS: return DPOS_L_ARS;
		case AS_D_REQ: return DPOS_L_REQ;
		case AS_D_DTX: return DPOS_L_DTX;
		case AS_D_WHY: return DPOS_L_WHY;
		case AS_D_RX:  return DPOS_L_RX;
		case AS_D_WAKE: return DPOS_L_WAKE;
		case AS_D_RESP: return DPOS_L_RESP;
		case AS_D_NAM: return DPOS_L_NAM;
		case AS_D_EVT: return DPOS_L_EVT;
		case AS_D_C9:  return DPOS_L_C9;
		default:       break;
	}
#endif
	n = asNumOf(r);
	if (n != NULL)
	{
		return n->label;
	}
	e = asEnumOf(r);
	return (e != NULL) ? e->label : "";
}

#if defined(APRS_R21_QSY)
static uint8_t flagGet(uint8_t mask)
{
	return ((aprsModeEff()->flags & mask) != 0U) ? 1U : 0U;
}
#endif

static uint8_t asEnumGet(int r)
{
	const aprsBeaconingSettings_t *s = &aprsSettingsCopy;

	switch (r)
	{
		case AS_S_MODE:   return (uint8_t)s->mode;
		case AS_S_COMPR:  return ((s->state & APRS_BEACONING_STATE_COMPRESSED_FORMAT) != 0U) ? 1U : 0U;
		case AS_S_DECAY:  return ((s->state & APRS_BEACONING_STATE_DECAY_ALGO_ENABLED) != 0U) ? 1U : 0U;
		case AS_S_SOURCE: return ((s->state & APRS_BEACONING_STATE_LOCATION_FROM_GPS) != 0U) ? 1U : 0U;
#if defined(APRS_R21_QSY)
		case AS_S_QSY:    return flagGet(APRSM_RAW_FLAG_QSY);   /* APRS-unify: єдиний прапорець -- у слоті конфігу APRS */
		case AS_S_BAUD:   return flagGet(APRSM_RAW_FLAG_300_BAUDS);
		case AS_S_SILENT: return flagGet(APRSM_RAW_FLAG_SILENT);
		case AS_S_USEPOS: return flagGet(APRSM_RAW_FLAG_USE_POSITION);
#endif
		default:          return aprsRxBcnWinMode();
	}
}

static void asEnumSet(int r, uint8_t v)
{
	aprsBeaconingSettings_t *s = &aprsSettingsCopy;
	uint8_t bit = 0U;

	switch (r)
	{
		case AS_S_MODE:
			s->mode = (aprsBeaconingMode_t)v;
			return;
		case AS_S_BCNWIN:
			aprsRxBcnWinSetMode(v);
			return;
#if defined(APRS_R21_QSY)
		case AS_S_QSY:    aprsModeSetFlag(APRSM_RAW_FLAG_QSY, (v != 0U)); return;
		case AS_S_BAUD:   aprsModeSetFlag(APRSM_RAW_FLAG_300_BAUDS, (v != 0U)); return;
		case AS_S_SILENT: aprsModeSetFlag(APRSM_RAW_FLAG_SILENT, (v != 0U)); return;
		case AS_S_USEPOS: aprsModeSetFlag(APRSM_RAW_FLAG_USE_POSITION, (v != 0U)); return;
#endif
		case AS_S_COMPR:  bit = (uint8_t)APRS_BEACONING_STATE_COMPRESSED_FORMAT; break;
		case AS_S_DECAY:  bit = (uint8_t)APRS_BEACONING_STATE_DECAY_ALGO_ENABLED; break;
		default:          /* AS_S_SOURCE: канал / GPS -- два біти стану (інший скидається) */
			s->state = (aprsBeaconingStates_t)(((uint8_t)s->state & (uint8_t)~(APRS_BEACONING_STATE_LOCATION_FROM_CHANNEL | APRS_BEACONING_STATE_LOCATION_FROM_GPS)) |
					(uint8_t)((v != 0U) ? APRS_BEACONING_STATE_LOCATION_FROM_GPS : APRS_BEACONING_STATE_LOCATION_FROM_CHANNEL));
			return;
	}
	s->state = (aprsBeaconingStates_t)((v != 0U) ? ((uint8_t)s->state | bit) : ((uint8_t)s->state & (uint8_t)~bit));
}

static void asStockValue(int r, char *b, size_t n)
{
	const aprsBeaconingSettings_t *s = &aprsSettingsCopy;
	const asNum_t *nm = asNumOf(r);

	if (nm == NULL)
	{
		const asEnum_t *e = asEnumOf(r);
		uint8_t v = asEnumGet(r);

		snprintf(b, n, "%s", ((e != NULL) && (v < e->count)) ? e->names[v] : APRSM_V_NONE);
		return;
	}
	if (r == AS_S_POWER)
	{
		if (s->power == 0U)
		{
			snprintf(b, n, "%s", APRSM_V_PWR_CH);
		}
		else
		{
			snprintf(b, n, "%s%s", getPowerLevel((uint8_t)(s->power - 1U)), getPowerLevelUnit((uint8_t)(s->power - 1U)));
		}
		return;
	}
	if (r == AS_S_BINT)
	{
		unsigned tenths = (unsigned)(((uint32_t)initialIntervalsInSecs[(s->initialInterval <= APRS_BEACON_INITIAL_INTERVAL_MAX) ? s->initialInterval : 0U] * 10U) / 60U);

		if ((tenths % 10U) != 0U)
		{
			snprintf(b, n, APRSM_V_MIN_D, tenths / 10U, tenths % 10U);
		}
		else
		{
			snprintf(b, n, APRSM_V_MIN, tenths / 10U);
		}
		return;
	}
	snprintf(b, n, nm->fmt, (unsigned)(((const uint8_t *)s)[nm->off]) * (unsigned)nm->mul, 176);   /* 176 -- знак градуса для APRSM_V_DEG */
}

#if defined(DMR_POS)
/* R127-DMRPOS: значення рядків групи «DMR-маяк». */
static void dposValue(int r, char *b, size_t n)
{
	static const char *const ARS[] = { DPOS_V_ARS_OFF, DPOS_V_ARS_WAIT, DPOS_V_ARS_REG, DPOS_V_ARS_NORESP, DPOS_V_ARS_REFUSED };
	uint8_t fl = dmrPosGetFlags();

	switch (r)
	{
		case AS_D_ON:
			snprintf(b, n, "%s", (fl & DMR_POS_CFG_F_ENABLED) ? APRSM_V_ON : APRSM_V_OFF);
			break;
		case AS_D_INT:
			snprintf(b, n, APRSM_V_MIN, (unsigned)dmrPosIntervalMin(dmrPosGetIntervalIdx()));
			break;
		case AS_D_PTT:
			snprintf(b, n, "%s", (fl & DMR_POS_CFG_F_AFTER_PTT) ? DPOS_V_YES : DPOS_V_NO);
			break;
		case AS_D_SRV:
			fieldValue(AS_D_SRV, b, n);
			break;
		case AS_D_ARS:
		{
			uint8_t a = dmrPosArsState();

			snprintf(b, n, "%s", ARS[(a < 5U) ? a : 0U]);
			break;
		}
		case AS_D_DTX:
		case AS_D_WHY:
		case AS_D_RX:
		{
			/* R127-FIX1 (рішення 10): діагностика -- див. dmr_pos.h dmrPosDiag() і USAGE §9.7 */
			static const char *const WHY[] = { DPOS_V_WHY_NONE, DPOS_V_WHY_BUSY, DPOS_V_WHY_VOICE, DPOS_V_WHY_TX, DPOS_V_WHY_BAT, DPOS_V_WHY_NONE,
					DPOS_V_WHY_WAKE, DPOS_V_WHY_TXTO, DPOS_V_WHY_BUSYTS };   /* індекс 5 (_ERR) -- окремим форматом нижче */
			static const char *const RXT[] = { DPOS_V_RX_NONE, DPOS_V_RX_ACK, DPOS_V_RX_REFUSED, DPOS_V_RX_QUERY, DPOS_V_RX_LRRP, DPOS_V_RX_OTHER };
			uint8_t tx, fail, why, rx;
			uint32_t peer;

			dmrPosDiag(&tx, &fail, &why, &rx, &peer);
			if (r == AS_D_DTX)
			{
				snprintf(b, n, DPOS_V_DTX_FMT, (unsigned)tx, (unsigned)fail);
			}
			else if (r == AS_D_WHY)
			{
				if ((why & 0x0FU) == DMR_POS_WHY_ERR)
				{
					snprintf(b, n, DPOS_V_WHY_ERR_FMT, (unsigned)(why >> 4));
				}
				else
				{
					snprintf(b, n, "%s", WHY[((why & 0x0FU) < (sizeof(WHY) / sizeof(WHY[0]))) ? (why & 0x0FU) : 0U]);
				}
			}
			else if ((rx & 0x7FU) == DMR_POS_RX_NONE)
			{
				snprintf(b, n, "%s", DPOS_V_RX_NONE);
			}
			else
			{
				snprintf(b, n, DPOS_V_RX_FMT, (unsigned long)(peer & 0x00FFFFFFU), RXT[((rx & 0x7FU) <= DMR_POS_RX_OTHER) ? (rx & 0x7FU) : DMR_POS_RX_OTHER],
						(rx & DMR_POS_RX_DROPPED) ? DPOS_V_RX_DROPPED : "");
			}
			break;
		}
		case AS_D_EVT:
		{
			/* R130-EVBCN: чого чекає звіт за подією -- dmr_pos.h dmrPosEvtState(), USAGE §9.7 */
			static const char *const EVT[] = { DPOS_V_WHY_NONE, DPOS_V_EVT_CHG, DPOS_V_EVT_NOPTT, DPOS_V_EVT_EVENT, DPOS_V_EVT_READY };
			uint8_t mins;
			uint8_t e = dmrPosEvtState(&mins);

			if (e == DMR_POS_EVT_WAIT)
			{
				snprintf(b, n, DPOS_V_EVT_WAIT, (unsigned)mins);
			}
			else
			{
				snprintf(b, n, "%s", EVT[(e < (sizeof(EVT) / sizeof(EVT[0]))) ? e : 0U]);
			}
			break;
		}
		case AS_D_C9:
		{
			/* R129-CRC: як запаковано CRC-9 у вхідних confirmed-блоках -- dmr_sms.h dmrSmsRxCrc9Counts(), USAGE §9.7 */
			uint8_t ce, cr, cx;

			dmrSmsRxCrc9Counts(&ce, &cr, &cx);
			snprintf(b, n, DPOS_V_C9_FMT, (unsigned)ce, (unsigned)cr, (unsigned)cx);
			break;
		}
		case AS_D_RESP:
		{
			/* R127-FIX3: тип останньої відповіді (Response) нам -- dmr_sms_pdu.h DMR_SMS_RESP_*, USAGE §9.7 */
			static const char *const RESP[] = { DPOS_V_WHY_NONE, DPOS_V_RESP_ACK, DPOS_V_RESP_FMT, DPOS_V_RESP_CRC, DPOS_V_RESP_MEM, DPOS_V_RESP_FSN,
					DPOS_V_RESP_UNDLV, DPOS_V_RESP_SEQ, DPOS_V_RESP_USER, DPOS_V_RESP_SACK, DPOS_V_RESP_OTHER };
			uint8_t c = dmrSmsLastResp();

			snprintf(b, n, "%s", RESP[(c < (sizeof(RESP) / sizeof(RESP[0]))) ? c : DMR_SMS_RESP_OTHER]);
			break;
		}
		case AS_D_WAKE:
		case AS_D_NAM:
		{
			/* R127-FIX2: результат передачі останнього пакета маяка і що прийшло нам -- див. dmr_pos.h dmrPosDiagTx(), USAGE §9.7 */
			uint16_t w;
			uint8_t ack, hdr, resp;

			dmrPosDiagTx(&w, &ack);
			if (r == AS_D_NAM)
			{
				dmrSmsPosRxCounts(&hdr, &resp);
				snprintf(b, n, DPOS_V_NAM_FMT, (unsigned)hdr, (unsigned)resp);
			}
			else if (ack == DMR_POS_ACK_NOTYET)
			{
				snprintf(b, n, "%s", DPOS_V_WHY_NONE);
			}
			else if (w == DMR_DATA_WAKE_NONE)
			{
				snprintf(b, n, "%s", DPOS_V_WAKE_NO);
			}
			else if (w == DMR_DATA_WAKE_FAILED)
			{
				snprintf(b, n, "%s", DPOS_V_WAKE_FAILED);
			}
			else if (w == DMR_DATA_WAKE_UNKNOWN)
			{
				snprintf(b, n, "%s", DPOS_V_WAKE_UNK);
			}
			else
			{
				snprintf(b, n, DPOS_V_WAKE_FMT, (unsigned)w);
			}
			break;
		}
		default:   /* AS_D_REQ */
		{
			uint8_t q = dmrPosReqState();
			unsigned sec = dmrPosServerIntervalS();

			if (q == DMR_POS_REQ_ACTIVE)
			{
				if (sec < 100U)
				{
					snprintf(b, n, DPOS_V_REQ_SEC, sec);
				}
				else
				{
					snprintf(b, n, DPOS_V_REQ_MIN, (sec >= (99U * 60U)) ? 99U : ((sec + 30U) / 60U));
				}
			}
			else
			{
				snprintf(b, n, "%s", (q == DMR_POS_REQ_FALLBACK) ? DPOS_V_REQ_FB : DPOS_V_REQ_NONE);
			}
			break;
		}
	}
}

/* ←→ / GREEN на рядку «DMR-маяк»: перемикачі й інтервал (по колу); стан -- лише показ. */
static void dposStep(int r, int dir)
{
	uint8_t fl = dmrPosGetFlags();

	switch (r)
	{
		case AS_D_ON:
			dmrPosSetFlags((uint8_t)(fl ^ DMR_POS_CFG_F_ENABLED));
			break;
		case AS_D_PTT:
			dmrPosSetFlags((uint8_t)(fl ^ DMR_POS_CFG_F_AFTER_PTT));
			break;
		case AS_D_INT:
			dmrPosSetIntervalIdx((uint8_t)wrapStep((int)dmrPosGetIntervalIdx(), dir, DMR_POS_INT_NUM - 1));
			break;
		default:
			break;
	}
}
#endif

static void asValue(int r, char *b, size_t n)
{
#if defined(DMR_POS)
	if (r >= AS_D_ON)
	{
		dposValue(r, b, n);
		return;
	}
#endif
	if (r >= AS_S_MODE)
	{
		asStockValue(r, b, n);
	}
	else
	{
		fieldValue(r, b, n);
	}
}

/* ←→ на стоковому рядку. big -- SK2 утримується: крок як у стоковому меню. */
static void asStockStep(int r, int dir, bool big)
{
	const asNum_t *nm;

	nm = asNumOf(r);

	if (nm == NULL)
	{
		const asEnum_t *e = asEnumOf(r);
		int v = (int)asEnumGet(r) + dir;

		if ((e != NULL) && (v >= 0) && (v < (int)e->count))
		{
#if !defined(HAS_GPS) || defined(FORK_NO_GPS_MENU)
			if (r == AS_S_SOURCE)
			{
				return;   /* GPS нема -- єдине джерело: позиція каналу */
			}
#endif
			asEnumSet(r, (uint8_t)v);
		}
		return;
	}
	{
		uint8_t *f = &((uint8_t *)&aprsSettingsCopy)[nm->off];
		int hi = (r == AS_S_POWER) ? (MAX_POWER_SETTING_NUM + CODEPLUG_MIN_PER_CHANNEL_POWER) : (int)nm->hi;
		int v = (int)*f + (dir * ((big && (r != AS_S_POWER)) ? (int)nm->step : 1));

		*f = (uint8_t)((v < (int)nm->lo) ? nm->lo : ((v > hi) ? hi : v));
	}
}

/* «Скинути налаштування»: поля режиму -- типові (aprsModeCfgReset()), стокові параметри бікона, що є в цьому меню, -- типові значення прошивки.
 * «Режим» бікона НЕ чіпаємо (тихо вимкнути чи ввімкнути передачу користувачу не обіцяли). */
static void asResetAll(void)
{
	aprsBeaconingSettings_t *s = &aprsSettingsCopy;

	aprsModeCfgReset();
	s->power = 0U;
	s->initialInterval = APRS_BEACON_INITIAL_INTERVAL_DEFAULT;
	s->state = (aprsBeaconingStates_t)(((uint8_t)s->state & (uint8_t)~(APRS_BEACONING_STATE_LOCATION_FROM_GPS)) |
			(uint8_t)(APRS_BEACONING_STATE_LOCATION_FROM_CHANNEL |
#if !defined(FORK_NO_GPS_MENU)
			APRS_BEACONING_STATE_DECAY_ALGO_ENABLED |   /* APRS-fix N1.4: без GPS затухання примусово вимкнено */
#endif
			APRS_BEACONING_STATE_COMPRESSED_FORMAT));
	s->smart.slowRate = APRS_SMART_BEACON_SLOW_RATE_DEFAULT;
	s->smart.fastRate = APRS_SMART_BEACON_FAST_RATE_DEFAULT;
	s->smart.lowSpeed = APRS_SMART_BEACON_LOW_SPEED_DEFAULT;
	s->smart.highSpeed = APRS_SMART_BEACON_HIGH_SPEED_DEFAULT;
	s->smart.turnAngle = APRS_SMART_BEACON_TURN_ANGLE_DEFAULT;
	s->smart.turnSlope = APRS_SMART_BEACON_TURN_SLOPE_DEFAULT;
	s->smart.turnTime = APRS_SMART_BEACON_TURN_TIME_DEFAULT;
	aprsRxBcnWinSetMode(0U);
}

/* Рядок списку груп: «Скинути налаштув.» у режимі підтвердження показує запит. */
static void asGroupText(int g, char *buf, size_t cap, int *opt)
{
	const aprsModeUi_t *u = aprsModeUi();
	const char *name = asGroups[g].name;

	(void)opt;
	if ((g == AS_G_RESET) && u->resetArmed)
	{
		name = APRSM_G_RESET_ASK;
	}
	snprintf(buf, cap, "%s", name);
}

/* Рядок поля групи: «мітка:значення», значення -- кольором опцій. Частота без « МГц» -- щоб влізла в 18 стовпців. */
static void asRowText(int r, char *buf, size_t cap, int *opt)
{
	const aprsModeUi_t *u = aprsModeUi();
	int rowsNum;
	int id = asGroupRows((int)u->scroll, &rowsNum)[r];
	const char *lbl;
	char val[32];

#if defined(POS_CELLS)
	if (id == AS_S_NOPOS)
	{
		snprintf(buf, cap, "%s", POSC_APRS_NONE);   /* «Позиції нема!» -- весь рядок кольором значення (виділено) */
		*opt = -1;
		return;
	}
#endif
	lbl = asLabel(id);
	if (id == APRSM_F_FREQ)
	{
		aprsModeFormatFreq(val, sizeof(val), aprsModeEff()->freq);
	}
	else
	{
		asValue(id, val, sizeof(val));
	}
	snprintf(buf, cap, "%s:%s", lbl, val);
	*opt = (int)strlen(lbl) + 1;
}

#if defined(POS_CELLS)
/* R137-POSMENU: екран групи «Позиція»: комірки + «Неточність» під ними. */
static void asPosDraw(void)
{
	char val[8], row[APRS_LIST_COLS + 8];

	fieldValue(APRSM_F_AMB, val, sizeof(val));
	snprintf(row, sizeof(row), "%s:%s", fieldLabel(APRSM_F_AMB), val);
	posCellsUiDraw(row, (int)strlen(fieldLabel(APRSM_F_AMB)) + 1);
}

/* 1 -- перемалювати, 0 -- нічого. */
static int asPosEvent(uiEvent_t *ev)
{
	switch (posCellsUiEvent(ev))
	{
		case POSUI_EXIT:
			AS_LEVEL(aprsModeUi()) = AS_LEVEL_GROUPS;
			return 1;
		case POSUI_EXTRA:
			settingsStep(APRSM_F_AMB, 1);   /* по колу; під час передачі -- відмова зі сповіщенням, як в інших полях */
			return 1;
		case POSUI_REDRAW:
			return 1;
		default:
			return 0;
	}
}
#endif

static void asDraw(void)
{
	aprsModeUi_t *u = aprsModeUi();

	u->lastDrawMs = ticksGetMillis();
	if (u->edit.active)
	{
		editDraw();
		return;
	}
#if defined(POS_CELLS)
	if ((AS_LEVEL(u) == AS_LEVEL_ROWS) && (u->scroll == AS_G_POS))
	{
		asPosDraw();
		displayRender();
		return;
	}
#endif
	displayClearBuf();
	if (AS_LEVEL(u) == AS_LEVEL_GROUPS)
	{
		/* APRS-unify: у шапці -- назва слота конфігу APRS, який редагують (станційні поля живуть у ньому, а не в окремому сховищі) */
		char ttl[20];
		char sn[9];

		aprsModeSlotName(sn);
		snprintf(ttl, sizeof(ttl), "APRS:%s", (sn[0] != 0) ? sn : "-");
		menuDisplayTitle(ttl);
		menuAprsListDraw(AS_G_COUNT, (int)u->scroll, asGroupText);
		printRow(10, APRSM_S_HINT_G);
	}
	else
	{
		const asGroup_t *g = &asGroups[(u->scroll < AS_G_COUNT) ? u->scroll : 0U];

		int rowsNum;

		(void)asGroupRows((int)u->scroll, &rowsNum);
		menuDisplayTitle(g->name);
		menuAprsListDraw(rowsNum, (int)u->sel, asRowText);
		printRow(10, APRSM_S_HINT_R);
	}
	displayRender();
}

/* GREEN на рядку: редактор (текст/число/символ) або перемикач. */
static void asRowGreen(int r)
{
	if (r < 0)
	{
		return;
	}
#if defined(POS_CELLS)
	if (r == AS_S_NOPOS)
	{
		return;   /* R137-POSMENU: рядок «Позиції нема!» лише для читання */
	}
#endif
#if defined(DMR_POS)
	if (r >= AS_D_ON)
	{
		if (r == AS_D_SRV)
		{
			editOpen(r);   /* числовий редактор полів (з порожнього рядка) */
		}
		else
		{
			dposStep(r, 1);
		}
		return;
	}
#endif
	if (r >= AS_S_MODE)
	{
		if ((r == AS_S_COMPR) || (r == AS_S_DECAY)
#if defined(APRS_R21_QSY)
				|| (r == AS_S_QSY) || (r == AS_S_BAUD) || (r == AS_S_SILENT) || (r == AS_S_USEPOS)
#endif
				)
		{
			asEnumSet(r, (uint8_t)(asEnumGet(r) ^ 1U));
		}
		return;
	}
	if (fieldHasEditor(r))
	{
		editOpen(r);
	}
}

/* Подія списку (поза редактором). -1 -- вийти з «Налаштувань», 0 -- нічого, 1 -- перемалювати. */
static int asLevelEvent(uiEvent_t *ev)
{
	aprsModeUi_t *u = aprsModeUi();
	bool up, down;

	if ((ev->hasEvent == false) || ((ev->events & KEY_EVENT) == 0))
	{
		return 0;
	}
	/* ручка (LEFT/RIGHT) і ↑↓ -- обидва гортають список груп; у рядках ↑↓ -- рядки, ручка -- значення */
	up = KEYCHECK_PRESS(ev->keys, KEY_UP);
	down = KEYCHECK_PRESS(ev->keys, KEY_DOWN);
	if (AS_LEVEL(u) == AS_LEVEL_GROUPS)
	{
		if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
		{
			return -1;
		}
		up = up || KEYCHECK_PRESS(ev->keys, KEY_LEFT);
		down = down || KEYCHECK_PRESS(ev->keys, KEY_RIGHT);
		if (up || down)
		{
			u->scroll = (uint8_t)wrapStep(u->scroll, down ? 1 : -1, AS_G_COUNT - 1);
			u->resetArmed = 0U;
			return 1;
		}
		if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
		{
			if (u->scroll == AS_G_RESET)
			{
				if (u->resetArmed)
				{
					u->resetArmed = 0U;
					if (aprsModeIsTransmitting())
					{
						notifyTxBusy();
					}
					else
					{
						asResetAll();
					}
				}
				else
				{
					u->resetArmed = 1U;
				}
				return 1;
			}
			AS_LEVEL(u) = AS_LEVEL_ROWS;
			u->sel = 0U;
#if defined(POS_CELLS)
			if (u->scroll == AS_G_POS)
			{
				posCellsUiOpen();
			}
#endif
			return 1;
		}
		return 0;
	}

	/* рівень рядків */
#if defined(POS_CELLS)
	if (u->scroll == AS_G_POS)
	{
		return asPosEvent(ev);
	}
#endif
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		AS_LEVEL(u) = AS_LEVEL_GROUPS;
#if defined(DMR_POS)
		if (u->scroll == AS_G_DMRPOS)
		{
			dmrPosCfgSave();   /* R127-DMRPOS: блок 21 -- лише якщо змінено */
		}
#endif
		return 1;
	}
	if (up || down)
	{
		int rowsNum;

		(void)asGroupRows((int)u->scroll, &rowsNum);
		u->sel = (uint8_t)wrapStep(u->sel, down ? 1 : -1, rowsNum - 1);
		return 1;
	}
	if (KEYCHECK_PRESS(ev->keys, KEY_RIGHT) || KEYCHECK_PRESS(ev->keys, KEY_LEFT))
	{
		int r = asRowId(u);
		int dir = KEYCHECK_PRESS(ev->keys, KEY_RIGHT) ? 1 : -1;

#if defined(DMR_POS)
		if (r >= AS_D_ON)
		{
			dposStep(r, dir);
		}
		else
#endif
		if (r >= AS_S_MODE)
		{
			asStockStep(r, dir, BUTTONCHECK_DOWN(ev, BUTTON_SK2));
		}
		else if (r >= 0)
		{
			settingsStep(r, dir);
		}
		return 1;
	}
	if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		asRowGreen(asRowId(u));
		return 1;
	}
#if defined(APRS_R21_PRESETS) && !defined(FORK_NO_GPS_MENU)   /* APRS-fix N1.1: без GPS пресети розумного маяка приховано разом із групою */
	/* R21 З5: пресети розумного маяка -- цифри 0..6, як у стоковому екрані (Default, Car, e-Bike, Bike, Walking, Sailing, APRSdroid); лише в групі «Розумний маяк» */
	if ((u->scroll == AS_G_SMART) && KEYCHECK_SHORTUP_NUMBER(ev->keys) && (BUTTONCHECK_DOWN(ev, (BUTTON_SK1 | BUTTON_SK2)) == 0))
	{
		const char *nm = NULL;
		const aprsSmartBeaconingSettings_t *pr = aprsSmartPresetGet((unsigned)(ev->keys.key - '0'), &nm);

		if (pr != NULL)
		{
			memcpy(&aprsSettingsCopy.smart, pr, sizeof(aprsSmartBeaconingSettings_t));
			uiNotificationShowShort(1000, nm, false);
			return 1;
		}
	}
#endif
	return 0;
}

/* ---- публічне ---------------------------------------------------------------------------------------------------- */

bool menuAprsSettingsEnter(void)
{
	aprsModeUi_t *u;

	if (aprsModeSettingsSessionOpen() == false)
	{
		uiNotificationShowShort(1500, APRSM_NOT_NOW, true);
		soundSetMelody(MELODY_ERROR_BEEP);
		return false;
	}
	u = aprsModeUi();
	AS_LEVEL(u) = AS_LEVEL_GROUPS;
	u->scroll = 0U;
	u->sel = 0U;
	asDraw();
	return true;
}

#if defined(POS_CELLS)
/* R137-POSMENU: «Налаштування» одразу на екрані «Позиція» (стара швидка клавіша «Локації», супутники без позиції). */
bool menuAprsSettingsEnterPosition(void)
{
	aprsModeUi_t *u;

	if (menuAprsSettingsEnter() == false)
	{
		return false;
	}
	u = aprsModeUi();
	u->scroll = (uint8_t)AS_G_POS;
	AS_LEVEL(u) = AS_LEVEL_ROWS;
	posCellsUiOpen();
	asDraw();
	return true;
}
#endif

/* Кожен тік меню «APRS», поки відкрито «Налаштування». false -- користувач вийшов (RED з групп): сесію закрито (записано), треба перемалювати меню. */
bool menuAprsSettingsTick(uiEvent_t *ev)
{
	aprsModeUi_t *u = aprsModeUi();
	uint32_t now = ticksGetMillis();
	bool redraw = false;

	if (aprsModeCfgSessionActive() == false)
	{
		return false;
	}
	aprsModeCfgSessionTick();   /* запис у флеш після паузи в редагуванні */
	if (u->edit.active)
	{
		redraw = editEvent(ev);
		/* символ, що гортається, підтверджується сам через ~1 с */
		if (u->edit.active && (u->edit.mt.key != 0) && ((now - u->edit.keyMs) >= SMS_MT_TIMEOUT_MS))
		{
			smsMtCommit(&u->edit.mt, &u->edit.pos);
			redraw = true;
		}
	}
	else
	{
		int r = asLevelEvent(ev);

		if (r < 0)
		{
#if defined(DMR_POS)
			dmrPosCfgSave();             /* R127-DMRPOS: блок 21 -- лише якщо змінено */
#endif
			aprsModeMsgSessionClose();   /* записати налаштування режиму, застосувати стокові, віддати кільце */
			return false;
		}
		redraw = (r > 0);
	}
#if defined(DMR_POS)
	/* рядки стану «DMR-маяк» змінюються самі -- раз на секунду перемалювати */
	if ((u->edit.active == 0U) && (AS_LEVEL(u) == AS_LEVEL_ROWS) && (u->scroll == AS_G_DMRPOS) && ((now - u->lastDrawMs) >= 1000U))
	{
		redraw = true;
	}
#endif
	if ((ev->hasEvent) && (ev->events & FUNCTION_EVENT) && (ev->function == FUNC_REDRAW))
	{
		redraw = true;
	}
	if (redraw)
	{
		asDraw();
	}
	return true;
}

#endif /* APRS_RX */
