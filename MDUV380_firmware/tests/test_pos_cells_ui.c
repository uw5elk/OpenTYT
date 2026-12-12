/*
 * test_pos_cells_ui.c -- R137-POSMENU: екран «APRS -> Налаштування -> Позиція» на хості. СПРАВЖНІ menuAprsSettings.c, uiPosCells.c і pos_cells.c
 * (світ заглушок -- з test_aprs_settings_ui.c, підключеного цілком, але без його main). Клавіші проходять тим самим шляхом, що на рації
 * (menuAprsSettingsTick). Перевіряє: вхід і вихід, виділення, активацію й стирання комірки, набір 13 цифр, «Неточність», назву, рядки «DMR-позиція».
 */
#define APRS_SETTINGS_UI_NO_MAIN
#include "test_aprs_settings_ui.c"
#include "user_interface/uiLocalisation.h"
#include "user_interface/uiNameEditor.h"

#define PUI (uiDataGlobal.MessageBox.message)

/* ---- заглушки, яких нема в базовому тесті ---- */
settingsStruct_t nonVolatileSettings;
menuDataGlobal_t menuDataGlobal;
static uint8_t s_dposIdx = 2;
static int s_dposSaves;
uint8_t dmrPosGetIntervalIdx(void) { return s_dposIdx; }
void dmrPosSetIntervalIdx(uint8_t v) { if (v < 5U) { s_dposIdx = v; } }
uint16_t dmrPosIntervalMin(uint8_t i) { static const uint16_t m[] = { 5, 10, 15, 30, 60 }; return m[(i < 5U) ? i : 2U]; }
void dmrPosCfgSave(void) { s_dposSaves++; }
void settingsSetUINT32(uint32_t *p, uint32_t v) { *p = v; }
uint32_t trxTalkGroupOrPcId;
const int16_t MELODY_KEY_BEEP[] = { 0 };
const int16_t MELODY_ACK_BEEP[] = { 0 };
const int16_t MELODY_NACK_BEEP[] = { 0 };
int16_t *nextKeyBeepMelody;
void voicePromptsInit(void) { }
void voicePromptsAppendPrompt(voicePrompt_t p) { (void)p; }
void voicePromptsAppendString(const char *t) { (void)t; }
void voicePromptsPlay(void) { }
/* як у menuSystem.c для digitsOnly: коротке відпускання цифрової клавіші -> її значення, інакше 99 */
int menuGetKeypadKeyValue(uiEvent_t *ev, bool digitsOnly)
{
	(void)digitsOnly;
	if (KEYCHECK_SHORTUP(ev->keys, ev->keys.key) && (ev->keys.key >= '0') && (ev->keys.key <= '9')) { return ev->keys.key - '0'; }
	return 99;
}
/* редактор назви -- модель: назва в [0..15], [20] -- відкрито (справжній перевіряють тести R64) */
void nameEdInit(char *b, const char *n) { memset(b, 0, 28); if (n != NULL) { strncpy(b, n, 16); } b[20] = 1; }
void nameEdClose(char *b) { b[20] = 0; }
void nameEdCommit(char *b) { (void)b; }
void nameEdDraw(const char *b, const char *title) { s_nrows = 0; snprintf(s_title, sizeof(s_title), "%s", title); displayPrintAt(0, 0, b, FONT_SIZE_1); }
bool nameEdHandleKey(char *b, const char *title, uiEvent_t *ev) { (void)b; (void)title; (void)ev; return false; }
bool nameEdSheetEvent(char *b, const char *title, uiEvent_t *ev) { (void)b; (void)title; (void)ev; return false; }
static const stringsTable_t s_lang = { .not_set = "НЕ ВСТАН." };
const stringsTable_t *currentLanguage = &s_lang;
char currentLanguageGetSymbol(LanguageSymbol_t x) { return (x == SYMBOLS_NORTH) ? 'N' : (x == SYMBOLS_SOUTH) ? 'S' : (x == SYMBOLS_EAST) ? 'E' : 'W'; }
void displayThemeApply(themeItem_t a, themeItem_t b) { (void)a; (void)b; }
void displayThemeResetToDefault(void) { }
void displayPrintCenteredDoubleHeight(uint16_t y, const char *t, ucFont_t f, bool d) { (void)d; displayPrintAt(0, y, t, f); }
void aprsBeaconingInvalidateFixedPosition(void) { }
void aprsBeaconingSetCurrentLocation(double a, double b) { (void)a; (void)b; }
static int s_mirrors, s_ticks, s_lastKeypad;
void menuSatelliteScreenClearPredictions(bool b) { (void)b; s_mirrors++; }
void uiDrawTickMark(int16_t cx, int16_t cy, themeItem_t fg, bool focused) { (void)cx; (void)cy; (void)fg; (void)focused; s_ticks++; }
void menuDisplayEntry(int loopOffset, int focusedItem, const char *t, int32_t optStart, themeItem_t a, themeItem_t b, themeItem_t c)
{
	(void)loopOffset; (void)optStart; (void)a; (void)b; (void)c;
	if (s_nrows < 64) { snprintf(s_rows[s_nrows++], 80, "%s%s", (focusedItem == menuDataGlobal.currentItemIndex) ? ">" : " ", t); }
}

static posCellsBlock_t blk(void) { posCellsBlock_t b; (void)posCellsLoad(&b); return b; }
static void sk2click(char k)
{
	uiEvent_t e; memset(&e, 0, sizeof(e));
	e.hasEvent = true; e.events = KEY_EVENT; e.buttons = BUTTON_SK2; e.keys.key = k;
	e.keys.event = KEY_MOD_PRESS; (void)menuAprsSettingsTick(&e);
	e.keys.event = KEY_MOD_UP; (void)menuAprsSettingsTick(&e);
}
static void typeDigits(const char *d) { for (; *d != 0; d++) { click(*d); } }

static void start(void)
{
	posCellsBlock_t b;

	resetWorld();
	posCellsDefault(&b);
	posCellsSetCoords(&b, 2, 0x1900AFD2U, 0x0A00AAAAU); posCellsSetName(&b, 2, "Дім");
	posCellsSetCoords(&b, 4, 0x1800AFD2U, 0x0B00AAAAU); posCellsSetName(&b, 4, "Дача");
	(void)posCellsSetActive(&b, 2);
	s_pflashValid = false;
	(void)posCellsStore(&b);
	posCellsMirror(&b, false);
	s_locValid = true;
	memset(&uiDataGlobal.MessageBox, 0, sizeof(uiDataGlobal.MessageBox));
}

static void testList(void)
{
	aprsModeUi_t *u;

	start();
	CHECK(menuAprsSettingsEnterPosition(), "вхід одразу на «Позицію»");
	u = aprsModeUi();
	CHECK(AS_LEVEL(u) == AS_LEVEL_ROWS && u->scroll == AS_G_POS, "рівень -- рядки групи «Позиція»");
	CHECK(PUI[29] == 2, "виділена активна комірка (%d)", PUI[29]);
	CHECK(rowHas(">3 Дім:") && s_ticks == 1, "активна виділена, галочка одна (%d)", s_ticks);
	CHECK(strlen(s_title) <= 20 && strstr(s_title, ".") != NULL, "у заголовку координати: «%s»", s_title);
	click(KEY_RIGHT); CHECK(PUI[29] == 3 && rowHas(">4 :---"), "ручка вправо; порожня комірка «---»");
	for (int i = 0; i < 12; i++) { click(KEY_RIGHT); }
	{ char want[40]; snprintf(want, sizeof(want), ">%s:", fieldLabel(APRSM_F_AMB)); CHECK(PUI[29] == 8 && rowHas(want), "ручка впирається в «Неточність» (%d)", PUI[29]); }
	click(KEY_DOWN); CHECK(PUI[29] == 0, "▼ з останнього -- на першу");
	click(KEY_UP);   CHECK(PUI[29] == 8, "▲ з першої -- на «Неточність»");
	click(KEY_UP);   CHECK(PUI[29] == 7, "▲");
	for (int i = 0; i < 12; i++) { click(KEY_LEFT); }
	CHECK(PUI[29] == 0, "ручка впирається в першу");
	click(KEY_RED);
	CHECK(AS_LEVEL(u) == AS_LEVEL_GROUPS && aprsModeCfgSessionActive(), "червона -- назад до груп");
	click(KEY_GREEN);
	CHECK(AS_LEVEL(u) == AS_LEVEL_ROWS && u->scroll == AS_G_POS && PUI[29] == 2, "повторний вхід із груп відкриває список на активній");
	aprsModeMsgSessionClose();
}

static void testActivate(void)
{
	start();
	CHECK(menuAprsSettingsEnterPosition(), "вхід");
	PUI[29] = 3; click(KEY_GREEN);
	CHECK(blk().active == 2, "порожню не зробити активною");
	PUI[29] = 4; click(KEY_GREEN);
	CHECK(blk().active == 4 && nonVolatileSettings.location.lat == 0x1800AFD2U && nonVolatileSettings.location.lon == 0x0B00AAAAU, "активна 5-та, «Локація» = її координати");
	sk2click(KEY_GREEN);
	CHECK(blk().active == POSC_NONE && nonVolatileSettings.location.lat == 0x7F000000U, "SK2+зелена стерла активну -- позиції нема");
	aprsModeMsgSessionClose();
}

static void testDigits(void)
{
	posCellsBlock_t b;

	start();
	CHECK(menuAprsSettingsEnterPosition(), "вхід");
	PUI[29] = 0;
	typeDigits("50450");
	CHECK(PUI[28] == 2 && PUI[14] == 5 && strstr(s_title, "1") != NULL, "набір відкрито (%d цифр)", PUI[14]);
	click(KEY_GREEN); CHECK(PUI[28] == 2 && blk().cell[0].lat == 0x7F000000U, "неповний набір зелена не приймає");
	typeDigits("10305234");
	CHECK(PUI[14] == 13, "13 цифр (%d)", PUI[14]);
	click(KEY_DOWN); sk2click(KEY_DOWN);
	click(KEY_GREEN);
	b = blk();
	CHECK(PUI[28] == 0 && b.cell[0].lat == (0x80000000U | (50U << 23) | 45010U) && b.cell[0].lon == (0x80000000U | (30U << 23) | 52340U),
			"записано S/W: %08X %08X", (unsigned)b.cell[0].lat, (unsigned)b.cell[0].lon);
	CHECK(b.active == 2 && nonVolatileSettings.location.lat == 0x1900AFD2U, "правка неактивної не міняє позицію");
	PUI[29] = 2;
	typeDigits("490000" "0240000");
	click(KEY_GREEN);
	CHECK(nonVolatileSettings.location.lat == (49U << 23) && nonVolatileSettings.location.lon == (24U << 23), "правка активної одразу в «Локації»: %08X %08X",
			(unsigned)nonVolatileSettings.location.lat, (unsigned)nonVolatileSettings.location.lon);
	PUI[29] = 1;
	click('9'); click('5'); CHECK(PUI[14] == 1, "після 9 у широті лише 0");
	click('0'); CHECK(PUI[14] == 2, "90 приймається");
	click(KEY_LEFT); click(KEY_LEFT); CHECK(PUI[28] == 0 && PUI[29] == 1, "ручка назад стерла все -- знову список, виділення на місці");
	typeDigits("12"); click(KEY_RED);
	CHECK(PUI[28] == 0 && blk().cell[1].lat == 0x7F000000U && AS_LEVEL(aprsModeUi()) == AS_LEVEL_ROWS, "червона скасовує набір і лишає на списку");
	aprsModeMsgSessionClose();
}

static void testAmbiguityAndName(void)
{
	posCellsBlock_t before;
	int amb0, amb1;

	start();
	CHECK(menuAprsSettingsEnterPosition(), "вхід");
	PUI[29] = 8;
	before = blk();
	amb0 = aprsModeEff()->ambiguity;
	click(KEY_GREEN);
	amb1 = aprsModeEff()->ambiguity;
	CHECK(amb1 == amb0 + 1, "зелена на «Неточн.» -- наступне значення (%d -> %d)", amb0, amb1);
	click('5'); click(KEY_HASH); sk2click(KEY_GREEN);
	CHECK(aprsModeEff()->ambiguity == amb1 && PUI[28] == 0, "цифри, «#», SK2+зелена тут нічого не роблять");
	{ posCellsBlock_t after = blk(); CHECK(memcmp(&before, &after, sizeof(before)) == 0, "комірки не змінено"); }
	for (int i = 0; i < 8; i++) { click(KEY_GREEN); }
	CHECK(aprsModeEff()->ambiguity == amb1, "8 натискань -- значення пройшло коло (%d)", aprsModeEff()->ambiguity);
	click(KEY_LEFT); CHECK(PUI[29] == 7, "ручка повертає до комірок і значення не міняє");
#if defined(UI_NAME_EDITOR)
	PUI[29] = 4;
	click(KEY_HASH);
	CHECK(NAME_ED_ACTIVE(PUI) == 1, "«#» відкрив редактор назви");
	click(KEY_GREEN);
	{
		char nm[POSC_NAME_LEN + 1U];
		posCellsBlock_t b = blk();
		posCellsNameOut(&b, 4, nm);
		CHECK(NAME_ED_ACTIVE(PUI) == 0 && strcmp(nm, "Дача") == 0 && AS_LEVEL(aprsModeUi()) == AS_LEVEL_ROWS, "назву збережено, лишаємось на списку");
	}
	click(KEY_HASH); click(KEY_RED);
	CHECK(NAME_ED_ACTIVE(PUI) == 0 && AS_LEVEL(aprsModeUi()) == AS_LEVEL_ROWS, "червона в редакторі не виходить із «Позиції»");
#else
	CHECK(false, "збірка тесту без редактора назви");
#endif
	aprsModeMsgSessionClose();
}

/* мовні поля -- у cp1251, тому рядок складається з тих самих макросів, що й меню */
static bool rowHasMin(unsigned m)
{
	char v[16], w[48];
	snprintf(v, sizeof(v), APRSM_V_MIN, m);
	snprintf(w, sizeof(w), "%s:%s", DPOS_L_INT, v);
	return rowHas(w);
}

static void testDmrRows(void)
{
	aprsModeUi_t *u;
	int n;

	start();
	CHECK(menuAprsSettingsEnter(), "налаштування");
	u = aprsModeUi();
#if defined(DMR_POS)
	{
		const uint8_t *r = asGroupRows(AS_G_DMRPOS, &n);
		CHECK(n == 1 && r[0] == AS_D_INT, "R138-TAONLY: позиція є -- у групі лише «Не частіше»");
		u->scroll = AS_G_DMRPOS; click(KEY_GREEN);
		CHECK(!rowHas(POSC_APRS_NONE), "і на екрані його нема");
		CHECK(rowHasMin(15), "рядок «Не частіше:15 хв»");
		click(KEY_GREEN);
		CHECK(s_dposIdx == 3 && rowHasMin(30), "зелена -- наступне значення, 30 хв (індекс %d)", s_dposIdx);
		click(KEY_RIGHT);
		CHECK(s_dposIdx == 4 && rowHasMin(60), "вправо -- 60 хв (індекс %d)", s_dposIdx);
		click(KEY_RIGHT);
		CHECK(s_dposIdx == 0 && rowHasMin(5), "далі по колу -- 5 хв (індекс %d)", s_dposIdx);
		click(KEY_LEFT);
		CHECK(s_dposIdx == 4 && rowHasMin(60), "вліво по колу -- 60 хв (індекс %d)", s_dposIdx);
		click(KEY_RED);
		CHECK(s_dposSaves > 0, "вихід із групи / налаштувань -- збереження (%d)", s_dposSaves);
		s_locValid = false;
		r = asGroupRows(AS_G_DMRPOS, &n);
		CHECK(r[0] == AS_S_NOPOS, "позиції нема -- перший рядок «Позиції нема!»");
		click(KEY_GREEN);
		CHECK(rowHas(POSC_APRS_NONE), "видно на екрані");
		click(KEY_GREEN);
		CHECK(AS_LEVEL(u) == AS_LEVEL_ROWS && u->sel == 0 && !u->edit.active, "рядок лише для читання");
	}
#else
	CHECK(false, "збірка тесту без DMR-позиції");
#endif
	(void)n;
	aprsModeMsgSessionClose();
}

int main(void)
{
	testList();
	testActivate();
	testDigits();
	testAmbiguityAndName();
	testDmrRows();
	if (s_fail != 0)
	{
		printf("test_pos_cells_ui: ПРОВАЛІВ %d з %d перевірок\n", s_fail, s_checks);
		return 1;
	}
	printf("test_pos_cells_ui: усі %d перевірок пройшли\n", s_checks);
	return 0;
}
