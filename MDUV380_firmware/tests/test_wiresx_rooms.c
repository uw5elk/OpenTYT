/*
 * test_wiresx_rooms.c -- обрані й останні кімнати WIRES-X (functions/wiresx_rooms.c): формат блоку, додати / прибрати,
 * межа 10 обраних, останні -- найновіший першим, без повторів, найстаріший виходить.
 */
#include <stdio.h>
#include <string.h>
#include "functions/wiresx_rooms.h"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } } while (0)

static wxRoom_t room(const char *id, const char *name)
{
	wxRoom_t r;
	memset(&r, 0, sizeof(r));
	strncpy(r.id, id, WX_ROOM_ID_LEN);
	strncpy(r.name, name, WX_ROOM_NAME_LEN);
	return r;
}

int main(void)
{
	uint8_t b[WXR_BYTES];
	wxRoom_t r;
	char id[6];

	CHECK(WXR_BYTES == 319, "розмір блоку 319");
	wxrInit(b);
	CHECK(wxrValid(b), "порожній блок дійсний");
	CHECK(wxrCount(b, WXR_FAV) == 0 && wxrCount(b, WXR_RECENT) == 0, "порожньо");

	r = room("40208", "UA-UKRAINE");
	CHECK(wxrFavToggle(b, &r) == WXR_ADDED, "додано");
	CHECK(wxrFind(b, WXR_FAV, "40208") == 0, "знайдено");
	r = room("27021", "UR-KYIV");
	CHECK(wxrFavToggle(b, &r) == WXR_ADDED, "додано 2");
	wxrGet(b, WXR_FAV, 1, &r);
	CHECK(!strcmp(r.id, "27021") && !strcmp(r.name, "UR-KYIV") && r.users[0] == 0, "читання запису");
	r = room("40208", "");
	CHECK(wxrFavToggle(b, &r) == WXR_REMOVED, "прибрано");
	CHECK(wxrCount(b, WXR_FAV) == 1 && wxrFind(b, WXR_FAV, "27021") == 0, "зсув після прибирання");
	for (int i = 0; i < 9; i++)
	{
		snprintf(id, sizeof(id), "1000%d", i);
		r = room(id, "ROOM");
		CHECK(wxrFavToggle(b, &r) == WXR_ADDED, "заповнення");
	}
	r = room("99999", "EXTRA");
	CHECK(wxrFavToggle(b, &r) == WXR_FULL, "більше 10 -- ні");
	CHECK(wxrCount(b, WXR_FAV) == 10, "10 обраних");

	for (int i = 0; i < 7; i++)
	{
		snprintf(id, sizeof(id), "2000%d", i);
		r = room(id, "R");
		wxrRecentPush(b, &r);
	}
	CHECK(wxrCount(b, WXR_RECENT) == 5, "останніх 5");
	wxrGet(b, WXR_RECENT, 0, &r);
	CHECK(!strcmp(r.id, "20006"), "найновіший першим");
	wxrGet(b, WXR_RECENT, 4, &r);
	CHECK(!strcmp(r.id, "20002"), "найстаріші вийшли");
	r = room("20004", "R");
	wxrRecentPush(b, &r);
	CHECK(wxrCount(b, WXR_RECENT) == 5, "повтор не додає запис");
	wxrGet(b, WXR_RECENT, 0, &r);
	CHECK(!strcmp(r.id, "20004"), "повтор -- на початок");
	wxrGet(b, WXR_RECENT, 1, &r);
	CHECK(!strcmp(r.id, "20006"), "решта зсунулась");
	CHECK(wxrFind(b, WXR_FAV, "27021") == 0, "обране не зачеплено останніми");

	r = room("12345", "ABCDEFGHIJKLMNOPQRST");   /* назва довша за 16 -- обрізається */
	wxrRecentPush(b, &r);
	wxrGet(b, WXR_RECENT, 0, &r);
	CHECK(!strcmp(r.name, "ABCDEFGHIJKLMNOP"), "16 знаків назви");

	b[1] = 11;
	CHECK(!wxrValid(b), "пошкоджений блок відкидається");

	printf("%s test_wiresx_rooms (%d fails)\n", fails ? "FAIL" : "PASS", fails);
	return fails ? 1 : 0;
}
