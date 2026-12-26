/*
 * test_call_replay_vw.c -- кільце «Переслухати» з групами YSF VW (2026-12-26): позначка VW ставиться лише групам,
 * записаним callReplayCaptureTickVw(), звичайна група DN на тому самому місці кільця позначку знімає, callReplayInit чистить.
 */
#include <stdio.h>
#include <string.h>
#include "functions/callReplay.h"

static int fails;
#define CHECK(c, m) do { if (!(c)) { printf("FAIL %s\n", m); fails++; } } while (0)

int main(void)
{
	uint8_t g[CALL_REPLAY_GROUP_BYTES];
	const uint8_t *out;
	bool over;
	uint16_t base;

	callReplayInit();
	base = callReplayOldestPhysIndex();
	memset(g, 0x11, sizeof(g));
	callReplayCaptureTick(g, false, 1000);          /* DN */
	memset(g, 0x22, sizeof(g));
	callReplayCaptureTickVw(g, 1060);               /* VW */
	callReplayCaptureTickVw(g, 1100);
	memset(g, 0x33, sizeof(g));
	callReplayCaptureTick(g, false, 1160);          /* знову DN */
	CHECK(callReplayGroupCount() == 4, "4 групи");
	CHECK(!callReplayRawGroupIsVw(base), "група DN без позначки");
	CHECK(callReplayRawGroupIsVw((uint16_t)(base + 1)), "VW 1");
	CHECK(callReplayRawGroupIsVw((uint16_t)(base + 2)), "VW 2");
	CHECK(!callReplayRawGroupIsVw((uint16_t)(base + 3)), "DN після VW без позначки");
	callReplayRawGroupAt((uint16_t)(base + 1), &out, &over);
	CHECK(out[0] == 0x22 && !over, "вміст VW, той самий захід");
	/* кільце обертається: на місце VW пишеться DN -- позначка знімається */
	for (unsigned i = 0; i < CALL_REPLAY_GROUPS; i++)
	{
		callReplayCaptureTick(g, false, 1200 + (i * 60));
	}
	for (unsigned i = 0; i < CALL_REPLAY_GROUPS; i++)
	{
		CHECK(!callReplayRawGroupIsVw((uint16_t)i), "після обертання позначок нема");
	}
	callReplayCaptureTickVw(g, 99999);
	callReplayInit();
	for (unsigned i = 0; i < CALL_REPLAY_GROUPS; i++)
	{
		CHECK(!callReplayRawGroupIsVw((uint16_t)i), "callReplayInit чистить позначки");
	}
	CHECK(!callReplayRawGroupIsVw(CALL_REPLAY_GROUPS), "індекс поза кільцем");
	printf("%s test_call_replay_vw (%d fails)\n", fails ? "FAIL" : "PASS", fails);
	return fails ? 1 : 0;
}
