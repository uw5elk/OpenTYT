# -*- coding: utf-8 -*-
"""test_r147elev.py -- R147-SAT, частина C: прольоти з максимальним кутом нижче 10° не показуються (ENABLE_SAT_MIN_ELEVATION).

Хост: СПРАВЖНІ calculatePredictionsForSatelliteIndex і цикл перебору супутників із menuSatelliteScreen.c (вирізаються з тексту).
  А  зі сценарієм замість прогнозатора: 3°, 9°, 10°, 40° -> лишаються 10° і 40°; відкинутий проліт не зациклює; супутник лише з низькими прольотами
     доходить до LIMIT і перераховується через годину; відсів одного супутника не зсуває пошук іншого; зсув минулих прольотів і вибраний проліт;
     проліт, що вже триває; очищення прогнозів
  Б  зі СПРАВЖНІМ functions/satellite.c: список із прапорцем = список без прапорця мінус прольоти нижче 10°
  В  мутанти: без пошуку після LOS; поріг «<=»; нема повторного перерахунку; стан не скидається на LIMIT
Запуск: python3 tools/test_r147elev.py"""
import os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
APP = os.path.join(FW, "application")
sys.path.insert(0, HERE)
import sat_tle  # noqa: E402

FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ: " + m)


def rd(p):
    with open(p, encoding="utf-8", errors="replace") as f:
        return f.read()


def cut(s, start, end):
    a = s.index(start)
    return s[a:s.index(end, a)]


MENU = rd(os.path.join(APP, "source", "user_interface", "menuSatelliteScreen.c"))


def pieces(menu):
    return {
        "consts.inc": cut(menu, "static predictionStateMachineData_t currentPrediction;", "static int currentlyDisplayedListPosition"),
        # Індекс passes[numPassBeingPredicted - 1] при numPassBeingPredicted == 0 (стан != NONE, значення не використовується) на 32-бітному ARM
        # читає сусідні поля структури; на 64-бітному хості uint32 -1 вийшов би за пам'ять. (int) відтворює поведінку заліза.
        "calc.inc": cut(menu, "static bool findSelectedPass = false;", "static void loadKeps(void)\n{").replace(
            "passes[satellite->predictions.numPassBeingPredicted - 1]", "passes[(int)satellite->predictions.numPassBeingPredicted - 1]"),
        "loop.inc": cut(menu, "\t\t\twhile (!calculatePredictionsForSatelliteIndex(currentlyPredictingSatellite))", "\t\t\tif (ev->time > nextCalculationTime)"),
        "clear.inc": cut(menu, "void menuSatelliteScreenClearPredictions(bool reloadKeps)\n{", "\n}\n") + "\n}\n",
    }


STUBS = {
    "user_interface/uiGlobals.h": """#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <time.h>
typedef uint32_t time_t_custom;
#define ALARM_TYPE_NONE 0
struct uiDataGlobalStub { time_t_custom dateTimeSecs; struct { int alarmType; } SatelliteAndAlarmData; };
extern struct uiDataGlobalStub uiDataGlobal;
""",
    "user_interface/menuSystem.h": "#pragma once\n",
    "user_interface/uiUtilities.h": "#pragma once\n#include <time.h>\nstruct tm *gmtime_r_Custom(const time_t_custom *t, struct tm *r);\n",
    "interfaces/pit.h": "#pragma once\n",
    "SeggerRTT/RTT/SEGGER_RTT.h": "#pragma once\n",
}

COMMON = r'''
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "functions/satellite.h"
struct uiDataGlobalStub uiDataGlobal;
struct tm *gmtime_r_Custom(const time_t_custom *t, struct tm *r) { time_t v = *t; return gmtime_r(&v, r); }
#define SATELLITE_SCREEN_ALL_PREDICTIONS_LIST 0
#define BIT_SATELLITE_MANUAL_AUTO 0
#define portTICK_PERIOD_MS 1U
#define vTaskDelay(x) guard()
#define updateScreen(a, b, c) ((void)0)
#define settingsIsOptionBitSet(x) (0)
#define menuSatelliteFindNextSatellite() (-1)
#define selectSatellite(x) ((void)0)
#define clockManagerSetRunMode(a, b) ((void)0)
static long guardCount = 0;
static void guard(void) { if (++guardCount > 2000000L) { printf("LOOP\n"); exit(0); } }
static int displayMode = 1;
static uint32_t menuSatelliteScreenNextUpdateTime;
static uint32_t numSatellitesLoaded;
static int currentlyPredictingSatellite = 0;
static int numTotalSatellitesPredicted = 0;
static satelliteData_t *predictingSat;
#include "consts.inc"
static int currentlyDisplayedListPosition = 0;
#include "calc.inc"
static bool hasSatelliteKeps;
static bool hasRecalculated;
static void loadKeps(void) { }
#include "clear.inc"
static void step(void)                    /* один прохід головного циклу екрана */
{
#include "loop.inc"
}
static void run(int frames) { for (int i = 0; i < frames; i++) step(); }
static void dump(const char *tag)
{
	for (uint32_t s = 0; s < numSatellitesLoaded; s++)
	{
		satellitePredictions_t *p = &satelliteDataNative[s].predictions;
		printf("%s sat %u n %u total %d sel %u |", tag, (unsigned)s, (unsigned)p->numPasses, numTotalSatellitesPredicted, (unsigned)p->selectedPassNumber);
		for (uint32_t i = 0; i < p->numPasses; i++)
		{
			printf(" %u:%u:%d:%d", (unsigned)p->passes[i].satelliteAOS, (unsigned)p->passes[i].satelliteLOS,
					(int)(int16_t)satelliteGetMaximumElevation(&satelliteDataNative[s], i), (int)p->passes[i].valid);
		}
		printf("\n");
	}
}
'''

SCRIPTED = COMMON + r'''
satelliteData_t satelliteDataNative[NUM_SATELLITES];
satelliteData_t *currentActiveSatellite;
#define T0 2000000000U
#define H 3600U
typedef struct { uint32_t aos; int el; } sp_t;            /* зсув AOS від T0; тривалість 600 с */
static sp_t script[NUM_SATELLITES][64];
static int scriptN[NUM_SATELLITES];
static int searches;
static uint32_t pendingStart;
bool satellitePredictNextPassFromDateTimeSecs(predictionStateMachineData_t *st, const satelliteData_t *sat, time_t_custom start, time_t_custom limit, int it, satellitePass_t *out)
{
	int s = (int)(sat - satelliteDataNative); (void)it;
	if (st->state == PREDICTION_STATE_INIT_AOS) { pendingStart = start; out->valid = PREDICTION_RESULT_NONE; out->satelliteMaxElevation = -1; st->state = PREDICTION_STATE_FIND_AOS; searches++; return true; }
	for (int i = 0; i < scriptN[s]; i++)
	{
		uint32_t a = T0 + script[s][i].aos;
		if (((a + 600U) > pendingStart) && (a < limit))
		{
			out->satelliteAOS = a; out->satelliteLOS = a + 600U; out->satellitePassDuration = 600U;
			st->state = PREDICTION_STATE_COMPLETE; return true;
		}
	}
	st->state = PREDICTION_STATE_LIMIT; return false;
}
uint16_t satelliteGetMaximumElevation(satelliteData_t *sat, uint32_t n)
{
	int s = (int)(sat - satelliteDataNative);
	for (int i = 0; i < scriptN[s]; i++) { if ((T0 + script[s][i].aos) == sat->predictions.passes[n].satelliteAOS) { return (uint16_t)script[s][i].el; } }
	return 0;
}
void satelliteCalculateForDateTimeSecs(const satelliteData_t *d, time_t_custom t, satelliteResults_t *r, satellitePredictionLevel_t l) { (void)d; (void)t; (void)l; r->elevation = -5.0f; }
static void add(int s, uint32_t aos, int el) { script[s][scriptN[s]].aos = aos; script[s][scriptN[s]].el = el; scriptN[s]++; }
static void reset(int nsat)
{
	memset(satelliteDataNative, 0, sizeof satelliteDataNative); memset(scriptN, 0, sizeof scriptN);
	numSatellitesLoaded = nsat; numTotalSatellitesPredicted = 0; currentlyPredictingSatellite = 0;
	currentPrediction.state = PREDICTION_STATE_NONE; uiDataGlobal.dateTimeSecs = T0; searches = 0; guardCount = 0;
	menuSatelliteScreenClearPredictions(false);
}
int main(void)
{
	/* 1: 3°, 9°, 10°, 40° */
	reset(1); add(0, 1*H, 3); add(0, 3*H, 9); add(0, 5*H, 10); add(0, 7*H, 40); run(20); dump("mix");
	printf("mix searches %d\n", searches);
	/* 2: лише низькі + другий супутник, чий проліт РАНІШЕ за відкинуті першого */
	reset(2); add(0, 2*H, 5); add(0, 9*H, 9); add(1, 1*H, 30); run(20); dump("low");
	{ int before = searches; uiDataGlobal.dateTimeSecs = T0 + 1800U; run(20); printf("low early %d\n", searches - before); }
	add(0, 12*H, 55); uiDataGlobal.dateTimeSecs = T0 + 3601U + 1800U; run(20); dump("retry");
	/* 3: зсув минулих: вибраний проліт лишається вибраним, низький між ними не з'являється */
	reset(1); add(0, 1*H, 20); add(0, 3*H, 4); add(0, 5*H, 30); add(0, 7*H, 50); add(0, 25*H, 60); run(20);
	satelliteDataNative[0].predictions.selectedPassNumber = 2; dump("pre");
	uiDataGlobal.dateTimeSecs = T0 + 2*H; run(20); dump("shift");
	/* 4: проліт, що вже триває (високий і низький) */
	reset(1); add(0, 0, 25); add(0, 4*H, 15); uiDataGlobal.dateTimeSecs = T0 + 100U; run(20); dump("now");
	reset(1); add(0, 0, 5); add(0, 4*H, 15); uiDataGlobal.dateTimeSecs = T0 + 100U; run(20); dump("nowlow");
	/* 5: багато пролетів -- низькі не займають місць у масиві */
	reset(1); for (int i = 0; i < 40; i++) { add(0, (uint32_t)(i * 2100 + 600), (i % 2) ? 45 : 2); } run(60); dump("cap");
	/* 6: очищення посеред відсіву -- без залишку */
	reset(2); add(0, 2*H, 5); add(0, 4*H, 50); add(1, 1*H, 30); step(); menuSatelliteScreenClearPredictions(false);
	currentlyPredictingSatellite = 1; currentPrediction.state = PREDICTION_STATE_NONE;
	while (!calculatePredictionsForSatelliteIndex(1)) { } dump("clear");
	return 0;
}
'''

REAL = COMMON + r'''
#include "slots.inc"
int main(void)
{
	for (uint32_t s = 0; s < NSLOTS; s++) { satelliteTLE2Native(slots[s].name, slots[s].l1, slots[s].l2, &satelliteDataNative[s]); }
	numSatellitesLoaded = NSLOTS;
	satelliteSetObserverLocation(50.45f, 30.52f, 180);
	for (uint32_t d = 0; d < 6; d++)
	{
		char tag[8]; snprintf(tag, sizeof tag, "d%u", (unsigned)d);
		uiDataGlobal.dateTimeSecs = slotsT0 + d * 29000U; numTotalSatellitesPredicted = 0; currentlyPredictingSatellite = 0; guardCount = 0;
		currentPrediction.state = PREDICTION_STATE_NONE;
		menuSatelliteScreenClearPredictions(false);
		run(400); dump(tag);
	}
	return 0;
}
'''


def slots_inc():
    """Шість орбіт низьких супутників (МКС-подібна та сонячно-синхронні) у форматі блока -- тим самим пакуванням, що й CPS."""
    rows = [("A", 51.64, 30.0, 6000, 40.0, 10.0, 15.49), ("B", 51.64, 190.0, 6000, 200.0, 100.0, 15.49),
            ("C", 97.43, 56.0, 1075, 21.0, 338.0, 15.198), ("D", 97.90, 200.0, 12000, 90.0, 250.0, 14.80),
            ("E", 64.56, 300.0, 30000, 10.0, 80.0, 14.75), ("F", 97.60, 120.0, 2000, 300.0, 30.0, 15.05)]
    out = []
    for name, inc, raan, ecc, argp, ma, mm in rows:
        l1 = "26" + "340.50000000" + " .00005000"
        l2 = "%8.4f%8.4f%07d%8.4f%8.4f%11.8f%5d " % (inc, raan, ecc, argp, ma, mm, 1000)
        b1 = ",".join(str(b) for b in sat_tle.pack_chars(l1, 12))
        b2 = ",".join(str(b) for b in sat_tle.pack_chars(l2, 28))
        out.append('{ "%s", { %s }, { %s } }' % (name, b1, b2))
    t0 = 1796600000      # 2026-12-07, поруч з епохою наборів
    return ("static const struct { char name[9]; uint8_t l1[12]; uint8_t l2[28]; } slots[] = {\n%s\n};\n#define NSLOTS %d\n#define slotsT0 %uU\n"
            % (",\n".join(out), len(rows), t0))


def build_run(tmp, main_c, menu, flag, extra_src=()):
    d = tempfile.mkdtemp(dir=tmp)
    for name, text in STUBS.items():
        p = os.path.join(d, name)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w", encoding="utf-8") as f:
            f.write(text)
    files = dict(pieces(menu))
    files["slots.inc"] = slots_inc()
    files["main.c"] = main_c
    for name, text in files.items():
        with open(os.path.join(d, name), "w", encoding="utf-8") as f:
            f.write(text)
    exe = os.path.join(d, "t")
    cmd = ["gcc", "-std=gnu11", "-O1", "-w", "-I", d, "-I", os.path.join(APP, "include")] + (["-DENABLE_SAT_MIN_ELEVATION"] if flag else [])
    cmd += [os.path.join(d, "main.c")] + list(extra_src) + ["-o", exe, "-lm"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(r.stderr[:3000])
    return subprocess.run([exe], capture_output=True, text=True, timeout=120).stdout


def parse(out):
    res = {}
    for line in out.splitlines():
        if "|" not in line:
            continue
        head, _, tail = line.partition("|")
        w = head.split()
        res[(w[0], int(w[2]))] = {"n": int(w[4]), "total": int(w[6]), "sel": int(w[8]),
                                  "p": [tuple(int(v) for v in x.split(":")) for x in tail.split()]}
    return res


def scripted_ok(out):
    """Список порушень сценарію (порожній -- усе гаразд)."""
    bad = []
    if "LOOP" in out:
        return ["зациклення"]
    r = parse(out)
    t0, h = 2000000000, 3600

    def got(tag, s=0):
        v = r.get((tag, s))
        return None if v is None else [(p[0] - t0, p[2]) for p in v["p"]]

    want = [("mix", 0, [(5 * h, 10), (7 * h, 40)]), ("low", 0, []), ("low", 1, [(h, 30)]), ("retry", 0, [(12 * h, 55)]),
            ("pre", 0, [(h, 20), (5 * h, 30), (7 * h, 50)]), ("shift", 0, [(5 * h, 30), (7 * h, 50), (25 * h, 60)]),
            ("now", 0, [(0, 25), (4 * h, 15)]), ("nowlow", 0, [(4 * h, 15)]), ("clear", 1, [(h, 30)])]
    for tag, s, w in want:
        if got(tag, s) != w:
            bad.append("%s/%d: %r замість %r" % (tag, s, got(tag, s), w))
    if ("low", 0) in r and r[("low", 0)]["total"] != 2:
        bad.append("супутник лише з низькими не дійшов до LIMIT (пораховано %d із 2)" % r[("low", 0)]["total"])
    if ("retry", 0) in r and r[("retry", 0)]["total"] != 2:
        bad.append("після повтору пораховано %d із 2" % r[("retry", 0)]["total"])
    if "low early 0\n" not in out:
        bad.append("перерахунок порожнього супутника раніше ніж за годину")
    if ("shift", 0) in r and r[("shift", 0)]["sel"] != 0:
        bad.append("вибраний проліт після зсуву: %d (очікувано 0 -- той самий проліт тепер перший)" % r[("shift", 0)]["sel"])
    cap = got("cap")
    if not cap or len(cap) != 13 and len(cap) != 14 or any(el < 10 for _, el in cap):
        bad.append("багато пролетів: %r" % (cap,))
    return bad


def main():
    if not shutil.which("gcc"):
        print("ПРОВАЛ: нема gcc")
        return 1
    tmp = tempfile.mkdtemp(prefix="r147elev_")
    try:
        out = build_run(tmp, SCRIPTED, MENU, True)
        bad = scripted_ok(out)
        for b in bad:
            check(False, "А: " + b)
        check(not bad, "А: сценарії")
        N[0] += 10

        # Б: справжній прогнозатор
        sat = os.path.join(APP, "source", "functions", "satellite.c")
        base = build_run(tmp, REAL, MENU, False, [sat])
        filt = build_run(tmp, REAL, MENU, True, [sat])
        check("LOOP" not in base and "LOOP" not in filt, "Б: зациклення")
        rb, rf = parse(base), parse(filt)
        check(set(rb) == set(rf) and len(rb) == 36, "Б: 6 моментів × 6 супутників (%d/%d)" % (len(rb), len(rf)))
        low = kept = 0
        for key in sorted(rb):
            b, f = rb[key], rf.get(key, {"p": [], "total": -1})
            want = [p for p in b["p"] if p[2] >= 10]
            low += len(b["p"]) - len(want)
            kept += len(f["p"])
            check(f["total"] == 6, "Б %s: пораховано %d із 6" % (key, f["total"]))
            check(all(p[2] >= 10 for p in f["p"]), "Б %s: є проліт нижче 10°" % (key,))
            if len(b["p"]) < 13:                         # без стелі масиву списки мають збігатися повністю
                check([p[:3] for p in f["p"]] == [p[:3] for p in want], "Б %s: %r != %r" % (key, f["p"], want))
        check(low > 0 and kept > 0, "Б: вибірка без низьких (%d) або без високих (%d) прольотів" % (low, kept))
        print("Б: відсіяно %d, лишилось %d" % (low, kept))

        # В: мутанти
        mutants = [
            ("без пошуку після LOS", "predictionStartTime = lowPassLOS + 30 * 60;", "(void)0;"),
            ("поріг <=", "< SATELLITE_MIN_PASS_ELEVATION)", "<= SATELLITE_MIN_PASS_ELEVATION)"),
            ("нема повтору", "(uiDataGlobal.dateTimeSecs > satellite->predictions.passes[0].satellitePassDuration))", "0)"),
            ("не скидається на LIMIT", "lowPassLOS = 0;// R147: супутник пораховано", ""),
        ]
        for name, old, new in mutants:
            check(MENU.count(old) == 1, "В «%s»: місце мутації не знайдено" % name)
            m = build_run(tmp, SCRIPTED, MENU.replace(old, new), True)
            check(bool(scripted_ok(m)), "В: мутант «%s» не спійманий" % name)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("test_r147elev: перевірок %d, провалів %d" % (N[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
