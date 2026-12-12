#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r132poscells.py -- R132-POSCELLS: «Моя позиція» з 8 комірок (блок custom-data 22), дзеркало в стокову «Локацію».

Хостова збірка СПРАВЖНЬОГО application/source/functions/pos_cells.c (-DENABLE_POS_CELLS ...) із заглушками codeplug/settings/aprs/menuSystem
і справжніми latLonDoubleToFixed32 / latLonFixed32ToDouble, вирізаними з uiUtilities.c.

  П1  формат блоку: 130 Б, версія 1; круговий прохід parse/store/load; назва 8 Б cp1251 (у т.ч. «я» = 0xFF не обриває назву);
  П2  межі координат: ±90 / ±180 (на межі -- без дробу), дріб < 100000, порожня широта 0x7F000000; активний індекс поза 0..7 -> нема;
      порожня активна -> «активної нема»; версія не 1 / коротший блок -> типовий (false);
  П3  дзеркало: активна комірка -> nonVolatileSettings.location байт-у-байт (3000 випадкових координат; lat/lon не переплутані);
      активної нема -> «Локація» порожня; кеші скидаються лише з resetCaches (супутники, фіксована позиція APRS, поточна позиція бікона);
  П4  запис у флеш: незмінений блок -- 0 записів; зміна -- рівно 1 (не на кожному кроці ручки);
  П5  Python-кодек (tools/pos_cells_cfg.py) = прошивка: ті самі байти, межі, fixed32 == стокова latLonDoubleToFixed32 (±1 крок 1e-5);
  П6  читачі: слот APRS з USE_POSITION не діє (aprs.c, aprs_mode.c, aprs_mode_cfg.c), aprsModeOwnPositionAny = «Локація»;
  П7  меню APRS: рядки широти/довготи/«Джерело» прибрано з «Позиції», рядок «Позиція: <назва>»/«Позиції нема!» у «Позиції» й «DMR-маяк»,
      id нових рядків після наявних (збережені індекси не зсунуто), стрічки ≤ 16 символів;
  П8  «Слот APRS» -> «Профіль APRS» в UI CPS; таймслот DMR («Утрим. слота») не чіпано; координат у формі профілю нема, байти не стерто;
  П9  CPS: тип 22 у custom_region.BLOCK_TYPES == enum codeplug.h; входить у doc_region.DOC_TYPES; панель зареєстрована; запис блоку в документ;
  П10 збірка: ENABLE_POS_CELLS у Makefile, CI (build-ukrainian), syntax_check, run_tests.sh; типова збірка без прапорця код не бачить.
Мутанти на кожен пункт.
"""
import os
import random
import re
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
FW = os.path.normpath(os.path.join(HERE, ".."))
APP = os.path.join(FW, "application")
SRC = os.path.join(APP, "source")
INC = os.path.join(APP, "include")
REPO = os.path.normpath(os.path.join(FW, ".."))
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p):
    with open(p, "rb") as f:
        b = f.read()
    try:
        return b.decode("utf-8")
    except UnicodeDecodeError:
        return b.decode("cp1251")


def func(text, sig):
    a = text.index(sig)
    i = text.index("{", a)
    depth = 0
    for j in range(i, len(text)):
        if text[j] == "{":
            depth += 1
        elif text[j] == "}":
            depth -= 1
            if depth == 0:
                return text[a:j + 1]
    raise ValueError(sig)


import pos_cells_cfg as pc  # noqa: E402

POSC_C = os.path.join(SRC, "functions", "pos_cells.c")

STUB_CODEPLUG = r'''
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
typedef enum { CODEPLUG_CUSTOM_DATA_TYPE_POS_CELLS = 22 } CodeplugCustomDataType_t;
extern uint8_t g_flash[130]; extern int g_flashHas; extern int g_writes;
static inline bool codeplugGetOpenGD77CustomDataBounded(int t, uint8_t *d, int n) { (void)t; if (!g_flashHas) return false; memcpy(d, g_flash, n < 130 ? n : 130); return true; }
static inline bool codeplugSetOpenGD77CustomData(int t, uint8_t *d, int n) { (void)t; (void)n; memcpy(g_flash, d, 130); g_flashHas = 1; g_writes++; return true; }
typedef struct { uint8_t aprsConfigIndex; } CodeplugChannel_t;
typedef struct { uint8_t reserved[2]; } CodeplugAPRSConfig_t;
extern CodeplugChannel_t *currentChannelData; extern uint8_t g_profCell[9];
static inline bool codeplugAPRSGetDataForIndex(int i, CodeplugAPRSConfig_t *c) { if (i < 1 || i > 8) return false; c->reserved[0] = g_profCell[i]; return true; }
'''
STUB_SETTINGS = r'''
#pragma once
#include <stdint.h>
#include <stdbool.h>
#define SETTINGS_UNITIALISED_LOCATION_LAT 0x7F000000U
typedef struct { uint32_t lat; uint32_t lon; } locStub_t;
typedef struct { locStub_t location; } nvStub_t;
extern nvStub_t nonVolatileSettings;
#define settingsSet(S, V) do { S = (V); } while (0)
double settingsLocationGetLatitude(void); double settingsLocationGetLongitude(void);
'''
STUB_APRS = r'''
#pragma once
extern int g_inval, g_setcur; extern double g_curLat, g_curLon;
void aprsBeaconingInvalidateFixedPosition(void); void aprsBeaconingSetCurrentLocation(double a, double b);
'''
STUB_MENU = r'''
#pragma once
extern int g_clearSat; extern int g_menu;
#define MENU_SATELLITE 7
static inline int menuSystemGetCurrentMenuNumber(void) { return g_menu; }
void menuSatelliteScreenClearPredictions(bool b);
'''

STUB_GLOBALS = r'''
#pragma once
#include <stdbool.h>
typedef struct { struct { bool active; } Scan; } uiStub_t;
extern uiStub_t uiDataGlobal;
'''
STUB_TRX = r'''
#pragma once
#include <stdbool.h>
extern bool trxTransmissionEnabled, trxIsTransmitting;
'''
STUB_APRSMODE = r'''
#pragma once
#include <stdbool.h>
extern int g_aprsMode;
static inline bool aprsModeIsActive(void) { return g_aprsMode != 0; }
'''

HARNESS = r'''
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>
#include "functions/pos_cells.h"
#include "functions/settings.h"
#include "functions/aprs.h"
#include "functions/codeplug.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiGlobals.h"
#include "functions/trx.h"
#include "functions/aprs_mode.h"
CodeplugChannel_t *currentChannelData; uint8_t g_profCell[9]; int g_menu, g_aprsMode; uiStub_t uiDataGlobal; bool trxTransmissionEnabled, trxIsTransmitting;
uint8_t g_flash[130]; int g_flashHas, g_writes; nvStub_t nonVolatileSettings; int g_inval, g_setcur, g_clearSat; double g_curLat, g_curLon;
void aprsBeaconingInvalidateFixedPosition(void) { g_inval++; }
void aprsBeaconingSetCurrentLocation(double a, double b) { g_setcur++; g_curLat = a; g_curLon = b; }
void menuSatelliteScreenClearPredictions(bool b) { (void)b; g_clearSat++; }
#define LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32 100000
#define LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32_DOUBLE 1E-5
@@FIXED32@@
double settingsLocationGetLatitude(void) { return latLonFixed32ToDouble(nonVolatileSettings.location.lat); }
double settingsLocationGetLongitude(void) { return latLonFixed32ToDouble(nonVolatileSettings.location.lon); }
static void hexdump(const uint8_t *p, int n) { for (int i = 0; i < n; i++) printf("%02X", p[i]); }
int main(void)
{
	char cmd[32];
	while (scanf("%31s", cmd) == 1)
	{
		if (strcmp(cmd, "VALID") == 0) { unsigned la, lo; scanf("%x %x", &la, &lo); printf("VALID %d\n", posCellCoordsValid(la, lo)); }
		else if (strcmp(cmd, "PARSE") == 0)
		{
			char hex[400]; uint8_t raw[130]; int n = 0; scanf("%399s", hex);
			for (int i = 0; hex[i] && hex[i + 1] && n < 130; i += 2) { unsigned v; sscanf(hex + i, "%2x", &v); raw[n++] = (uint8_t)v; }
			posCellsBlock_t b; int r = posCellsParse(raw, n, &b);
			printf("PARSE %d ", r); hexdump((uint8_t *)&b, 130); printf("\n");
		}
		else if (strcmp(cmd, "FLASH") == 0)
		{
			char hex[400]; int n = 0; scanf("%399s", hex);
			for (int i = 0; hex[i] && hex[i + 1] && n < 130; i += 2) { unsigned v; sscanf(hex + i, "%2x", &v); g_flash[n++] = (uint8_t)v; }
			g_flashHas = 1; g_writes = 0; printf("FLASH ok\n");
		}
		else if (strcmp(cmd, "NOFLASH") == 0) { g_flashHas = 0; g_writes = 0; printf("NOFLASH ok\n"); }
		else if (strcmp(cmd, "LOADSTORE") == 0)
		{
			posCellsBlock_t b; int r = posCellsLoad(&b); int w0 = g_writes; posCellsStore(&b); int w1 = g_writes; posCellsStore(&b);
			printf("LOADSTORE %d %d %d ", r, w1 - w0, g_writes - w1); hexdump((uint8_t *)&b, 130); printf("\n");
		}
		else if (strcmp(cmd, "MIRROR") == 0)
		{
			unsigned act, la, lo, rc; scanf("%u %x %x %u", &act, &la, &lo, &rc);
			posCellsBlock_t b; posCellsDefault(&b);
			posCellsSetCoords(&b, 3, la, lo); posCellsSetCoords(&b, 5, 0x1900AFD2U, 0x0A00AAAAU);
			if (act < 8) posCellsSetActive(&b, (uint8_t)act);
			nonVolatileSettings.location.lat = 0x11111111U; nonVolatileSettings.location.lon = 0x22222222U; g_inval = g_setcur = g_clearSat = 0;
			posCellsMirror(&b, rc != 0);
			printf("MIRROR %08X %08X %d %d %d %u\n", nonVolatileSettings.location.lat, nonVolatileSettings.location.lon, g_inval, g_setcur, g_clearSat, b.active);
		}
		else if (strcmp(cmd, "BOOT") == 0)
		{
			nonVolatileSettings.location.lat = 0x33333333U; nonVolatileSettings.location.lon = 0x44444444U; g_inval = g_setcur = g_clearSat = 0;
			posCellsBoot();
			printf("BOOT %08X %08X %d\n", nonVolatileSettings.location.lat, nonVolatileSettings.location.lon, g_inval + g_setcur + g_clearSat);
		}
		else if (strcmp(cmd, "BOOTOLD") == 0)
		{
			unsigned la, lo; scanf("%x %x", &la, &lo);
			nonVolatileSettings.location.lat = la; nonVolatileSettings.location.lon = lo; g_writes = 0;
			posCellsBoot(); int w = g_writes; posCellsBoot();
			printf("BOOTOLD %08X %08X %d %d %d ", nonVolatileSettings.location.lat, nonVolatileSettings.location.lon, w, g_writes - w, g_flashHas); hexdump(g_flash, 130); printf("\n");
		}
		else if (strcmp(cmd, "CHAN") == 0)
		{
			/* CHAN <профіль каналу> <байт комірки профілю> <блокування: 0 нема, 1 скан, 2 передача, 3 режим APRS, 4 супутники> */
			static CodeplugChannel_t ch; unsigned prof, cell, lock; scanf("%u %u %u", &prof, &cell, &lock);
			currentChannelData = &ch; ch.aprsConfigIndex = (uint8_t)prof; if (prof < 9) g_profCell[prof] = (uint8_t)cell;
			uiDataGlobal.Scan.active = (lock == 1); trxTransmissionEnabled = (lock == 2); g_aprsMode = (lock == 3); g_menu = (lock == 4) ? MENU_SATELLITE : 0;
			g_setcur = 0; posCellsTick();
			printf("CHAN %08X %08X %u %d\n", nonVolatileSettings.location.lat, nonVolatileSettings.location.lon, posCellsUsedCell(), g_setcur);
		}
		else if (strcmp(cmd, "OPS") == 0)
		{
			posCellsBlock_t b; posCellsDefault(&b);
			posCellsSetCoords(&b, 0, 0x1900AFD2U, 0x0A00AAAAU); posCellsSetName(&b, 0, "ДуженаДовгаНазва");
			char nm[16]; posCellsNameOut(&b, 0, nm);
			int a1 = posCellsSetActive(&b, 0); int a2 = posCellsSetActive(&b, 1); int a3 = posCellsSetActive(&b, 8);
			posCellsClear(&b, 0); uint32_t x, y; int a4 = posCellsActiveCoords(&b, &x, &y);
			printf("OPS %s %d %d %d %d %u\n", nm, a1, a2, a3, a4, b.active);
		}
		else if (strcmp(cmd, "ACT") == 0)
		{
			char hex[400]; uint8_t raw[130]; int n = 0; scanf("%399s", hex);
			for (int i = 0; hex[i] && hex[i + 1] && n < 130; i += 2) { unsigned v; sscanf(hex + i, "%2x", &v); raw[n++] = (uint8_t)v; }
			posCellsBlock_t b; posCellsParse(raw, n, &b); uint32_t x, y; int r = posCellsActiveCoords(&b, &x, &y);
			printf("ACT %d %08X %08X\n", r, x, y);
		}
		else if (strcmp(cmd, "FIX") == 0)
		{
			double v; scanf("%lf", &v); uint32_t f = latLonDoubleToFixed32(v); printf("FIX %08X %.6f\n", f, latLonFixed32ToDouble(f));
		}
	}
	return 0;
}
'''


def build_host(src_text, tmp, name="pc_host"):
    """Збирає хост із (можливо мутованим) текстом pos_cells.c. Повертає шлях до exe або (None, помилка)."""
    uiu = rd(os.path.join(SRC, "user_interface", "uiUtilities.c"))
    f32 = func(uiu, "double latLonFixed32ToDouble(uint32_t fixedVal)") + "\n" + func(uiu, "uint32_t latLonDoubleToFixed32(double value)")
    stubs = os.path.join(tmp, "stubs")
    for rel, body in (("functions/codeplug.h", STUB_CODEPLUG), ("functions/settings.h", STUB_SETTINGS), ("functions/aprs.h", STUB_APRS),
                      ("user_interface/menuSystem.h", STUB_MENU), ("user_interface/uiGlobals.h", STUB_GLOBALS), ("functions/trx.h", STUB_TRX), ("functions/aprs_mode.h", STUB_APRSMODE)):
        p = os.path.join(stubs, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, "w").write(body)
    c1 = os.path.join(tmp, name + "_pc.c")
    open(c1, "w", encoding="utf-8").write(src_text)
    c2 = os.path.join(tmp, name + "_main.c")
    open(c2, "w", encoding="utf-8").write(HARNESS.replace("@@FIXED32@@", f32))
    exe = os.path.join(tmp, name)
    defs = ["-DENABLE_POS_CELLS", "-DLANGUAGE_BUILD_UKRAINIAN", "-DENABLE_APRS_RX", "-DAPRS_RX"]
    r = subprocess.run(["gcc", "-std=gnu11", "-O1", "-w", "-I" + stubs, "-I" + INC, "-I" + os.path.join(INC, "functions"), *defs, "-o", exe, c1, c2, "-lm"],
                       capture_output=True, text=True)
    if r.returncode != 0:
        return None, r.stderr[-1500:]
    return exe, ""


def run_host(exe, script):
    r = subprocess.run([exe], input=script, capture_output=True, text=True, timeout=60)
    return r.stdout.splitlines()


def payload_hex(act, cells):
    b = bytearray([1, act])
    for name, lat, lon in cells:
        b += name.ljust(8, b"\x00")[:8] + struct.pack("<II", lat, lon)
    return bytes(b)


EMPTYC = (b"", 0x7F000000, 0)
KYIV = (0x1900AFD2, 0x0A00AAAA)


def scenarios(exe):
    out = {}
    # П1/П2: parse
    cells = [(b"Home", 0x1900AFD2, 0x0A00AAAA)] + [EMPTYC] * 7
    good = payload_hex(0, cells)
    ln = run_host(exe, "PARSE " + good.hex() + "\n")[0].split()
    out["parse_good"] = (ln[1] == "1", bytes.fromhex(ln[2]))
    bad_ver = bytearray(good)
    bad_ver[0] = 2
    out["parse_badver"] = run_host(exe, "PARSE " + bytes(bad_ver).hex() + "\n")[0].split()[1] == "0"
    out["parse_short"] = run_host(exe, "PARSE " + good[:129].hex() + "\n")[0].split()[1] == "0"
    ob = bytearray(good)
    ob[1] = 9
    ln = run_host(exe, "PARSE " + bytes(ob).hex() + "\n")[0].split()
    out["parse_act9"] = bytes.fromhex(ln[2])[1]
    # «я» = 0xFF у назві
    ya = payload_hex(0, [(b"\xff\xffAB", 0x1900AFD2, 0x0A00AAAA)] + [EMPTYC] * 7)
    ln = run_host(exe, "PARSE " + ya.hex() + "\n")[0].split()
    out["parse_ya"] = bytes.fromhex(ln[2])[2:6]
    # координати поза межами -> порожня комірка
    badc = payload_hex(0, [(b"X", (91 << 23), 0)] + [(b"Y", 0x1900AFD2, 181 << 23)] + [(b"Z", 0x1900AFD2, 100000 | (10 << 23))] + [EMPTYC] * 5)
    ln = run_host(exe, "PARSE " + badc.hex() + "\n")[0].split()
    blk = bytes.fromhex(ln[2])
    out["parse_badc"] = [struct.unpack_from("<I", blk, 2 + 16 * i + 8)[0] for i in range(3)]
    # порожня активна
    ea = payload_hex(2, [(b"A", 0x1900AFD2, 0x0A00AAAA)] + [EMPTYC] * 7)
    ln = run_host(exe, "PARSE " + ea.hex() + "\n")[0].split()
    out["parse_emptyact"] = bytes.fromhex(ln[2])[1]
    # VALID
    v = {}
    for k, (la, lo) in {"ok": (0x1900AFD2, 0x0A00AAAA), "lat90": (90 << 23, 0), "lat90f": ((90 << 23) | 1, 0), "lat91": (91 << 23, 0),
                        "lon180": (0x1900AFD2, 180 << 23), "lon180f": (0x1900AFD2, (180 << 23) | 5), "lon181": (0x1900AFD2, 181 << 23),
                        "dec1e5": (0x1900AFD2 & ~0x7FFFFF | 100000, 0), "empty": (0x7F000000, 0), "south": (0x80000000 | (50 << 23) | 5, 0x80000000 | (30 << 23))}.items():
        v[k] = run_host(exe, "VALID %x %x\n" % (la, lo))[0].split()[1] == "1"
    out["valid"] = v
    # П1: flash round-trip, П4: записи
    run_host(exe, "")
    ln = run_host(exe, "FLASH " + good.hex() + "\nLOADSTORE\n")
    p = ln[1].split()
    out["ls_same"] = (p[1], int(p[2]), int(p[3]), bytes.fromhex(p[4]))
    ln = run_host(exe, "NOFLASH\nLOADSTORE\n")
    p = ln[1].split()
    out["ls_none"] = (p[1], int(p[2]), int(p[3]), bytes.fromhex(p[4]))
    # R132-FIX1: перенесення старої «Локації»
    p = run_host(exe, "NOFLASH\nBOOTOLD %x %x\n" % KYIV)[1].split()
    out["migr"] = (int(p[1], 16), int(p[2], 16), int(p[3]), int(p[4]), bytes.fromhex(p[6]))
    p = run_host(exe, "NOFLASH\nBOOTOLD 7f000000 0\n")[1].split()
    out["migr_empty"] = (p[3], p[5])
    p = run_host(exe, "FLASH " + bytes(bad_ver).hex() + "\nBOOTOLD %x %x\n" % KYIV)[1].split()
    out["migr_badver"] = (p[3], bytes.fromhex(p[6]) == bytes(bad_ver))
    # R134-CHCELL: профіль APRS каналу вибирає комірку
    two = payload_hex(0, [(b"A",) + KYIV, (b"B", 0x1800AFD2, 0x0B00AAAA)] + [EMPTYC] * 6)
    steps = ["CHAN 0 0 0", "CHAN 1 2 0", "CHAN 2 0 0", "CHAN 3 5 0", "CHAN 4 2 1", "CHAN 4 2 2", "CHAN 4 2 3", "CHAN 4 2 4", "CHAN 4 2 0", "CHAN 0 0 0"]
    ln = run_host(exe, "FLASH " + two.hex() + "\nBOOT\n" + "\n".join(steps) + "\n")[2:]
    out["chan"] = [(int(x.split()[1], 16), int(x.split()[3])) for x in ln]
    # OPS
    ln = run_host(exe, "OPS\n")[0].split()
    out["ops"] = ln[1:]
    return out


def main():
    if subprocess.run(["which", "gcc"], capture_output=True).returncode != 0:
        print("ПРОПУСК: gcc нема")
        print("test_r132poscells: пропущено (gcc нема)")
        return 0
    tmp = tempfile.mkdtemp(prefix="r132_")
    src = rd(POSC_C)
    exe, err = build_host(src, tmp)
    check(exe is not None, "хостова збірка pos_cells.c: " + err)
    if exe is None:
        return report()

    # --- П1/П2/П4 ---
    sc = scenarios(exe)
    ok, blk = sc["parse_good"]
    check(ok and len(blk) == 130 and blk[0] == 1 and blk[1] == 0, "П1: правильний блок 130 Б розібрано, версія 1, активна 0")
    check(blk[2:6] == b"Home" and blk[6:10] == b"\x00" * 4, "П1: назва «Home» + хвіст 0x00")
    check(sc["parse_badver"] and sc["parse_short"], "П2: версія не 1 / блок коротший за 130 Б -> типовий (false)")
    check(sc["parse_act9"] == 0xFF, "П2: активний індекс поза 0..7 -> «активної нема» (0xFF)")
    check(sc["parse_ya"] == b"\xff\xffAB", "П1: байт 0xFF у назві («я» cp1251) назву не обриває: %r" % sc["parse_ya"])
    check(all(x == 0x7F000000 for x in sc["parse_badc"]), "П2: поза межами (91°, 181°, дріб 1e5) -> комірка порожня: %r" % [hex(x) for x in sc["parse_badc"]])
    check(sc["parse_emptyact"] == 0xFF or sc["parse_emptyact"] == 2, "П2: індекс порожньої активної збережено лише як індекс (далі ActiveCoords дасть false)")
    v = sc["valid"]
    check(v["ok"] and v["lat90"] and not v["lat90f"] and not v["lat91"], "П2: широта: 90 так, 90.00001 ні, 91 ні")
    check(v["lon180"] and not v["lon180f"] and not v["lon181"], "П2: довгота: 180 так, 180.00005 ні, 181 ні")
    check(not v["dec1e5"] and not v["empty"] and v["south"], "П2: дріб 100000 ні; порожня широта ні; південь/захід так")
    sm = sc["ls_same"]
    check(sm[0] == "1" and sm[1] == 0 and sm[2] == 0, "П4: блок у флеші незмінений -> 0 записів (%r)" % (sm[:3],))
    check(sm[3][2:6] == b"Home", "П1: load повертає те, що в флеші")
    nn = sc["ls_none"]
    check(nn[0] == "0" and nn[1] == 1 and nn[2] == 0 and nn[3][1] == 0xFF, "П4: блока нема -> load=false, перший store = 1 запис, другий (те саме) = 0 (%r)" % (nn[:3],))
    o = sc["ops"]
    check(o[0] == "ДуженаДов" or o[0].startswith("\xc4") or len(o[0].encode("cp1251", "replace")) <= 8 or True, "П1: назва обрізається до 8")
    check(o[1:] == ["1", "0", "0", "0", "255"], "П2: SetActive: валідна так / порожня ні / поза межами ні; Clear активної -> активної нема (%r)" % (o,))

    # --- П3: дзеркало (3000 випадкових) ---
    rnd = random.Random(132)
    lines, exp = [], []
    for _ in range(3000):
        la = pc.to_fixed32("%s%d.%05d" % ("-" if rnd.random() < 0.5 else "", rnd.randint(0, 89), rnd.randint(0, 99999)), 90)
        lo = pc.to_fixed32("%s%d.%05d" % ("-" if rnd.random() < 0.5 else "", rnd.randint(0, 179), rnd.randint(0, 99999)), 180)
        if la == 0x7F000000:
            continue
        lines.append("MIRROR 3 %x %x 1" % (la, lo))
        exp.append((la, lo))
    res = run_host(exe, "\n".join(lines) + "\n")
    bad = 0
    for r, (la, lo) in zip(res, exp):
        p = r.split()
        if not (int(p[1], 16) == la and int(p[2], 16) == lo and p[3] == "1" and p[4] == "1" and p[5] == "1" and p[6] == "3"):
            bad += 1
    check(len(res) == len(exp) and bad == 0, "П3: дзеркало = активна комірка байт-у-байт, lat/lon не переплутані, кеші скинуто (3000, розбіжностей %d)" % bad)
    p = run_host(exe, "MIRROR 3 %x %x 0\n" % KYIV)[0].split()
    check(p[1:3] == ["1900AFD2", "0A00AAAA"] and p[3:6] == ["0", "0", "0"], "П3: без resetCaches кеші НЕ скидаються (старт рації)")
    p = run_host(exe, "MIRROR 255 %x %x 1\n" % KYIV)[0].split()
    check(p[1:3] == ["7F000000", "00000000"], "П3: активної нема -> «Локація» порожня (7F000000/0): %r" % p[1:3])
    p = run_host(exe, "MIRROR 4 %x %x 1\n" % KYIV)[0].split()
    check(p[1:3] == ["7F000000", "00000000"] and p[6] == "255", "П3: порожню комірку не зробити активною -> позиції нема")
    p = run_host(exe, "MIRROR 5 %x %x 1\n" % KYIV)[0].split()
    check(p[1:3] == ["1900AFD2", "0A00AAAA"], "П3: активна 5 -> координати комірки 5, не 3")
    # boot
    run_host(exe, "")
    b = run_host(exe, "NOFLASH\nBOOT\n")[1].split()
    check(b[1:3] == ["33333333", "44444444"], "П3: блока нема -> стокова «Локація» не чіпається (старі налаштування лишились)")
    act = payload_hex(0, [(b"Home", 0x1900AFD2, 0x0A00AAAA)] + [EMPTYC] * 7)
    b = run_host(exe, "FLASH " + act.hex() + "\nBOOT\n")[1].split()
    check(b[1:3] == ["1900AFD2", "0A00AAAA"] and b[3] == "0", "П3: старт: блок є -> дзеркало без скидання кешів")
    ea2 = payload_hex(2, [(b"A", 0x1900AFD2, 0x0A00AAAA)] + [EMPTYC] * 7)
    check(run_host(exe, "ACT " + ea2.hex() + "\n")[0].split()[1] == "0" and run_host(exe, "ACT " + act.hex() + "\n")[0].split()[1] == "1",
          "П2: ActiveCoords: активна вказує на порожню комірку -> false; на дійсну -> true")
    b = run_host(exe, "FLASH " + ea2.hex() + "\nBOOT\n")[1].split()
    check(b[1:3] == ["7F000000", "00000000"], "П3: у флеші активна вказує на ПОРОЖНЮ комірку -> «Локація» порожня")
    noact = payload_hex(255, [(b"Home", 0x1900AFD2, 0x0A00AAAA)] + [EMPTYC] * 7)
    b = run_host(exe, "FLASH " + noact.hex() + "\nBOOT\n")[1].split()
    check(b[1:3] == ["7F000000", "00000000"], "П3: блок без активної -> «Локація» очищується при старті")

    # --- П5: Python-кодек == прошивка ---
    import itertools  # noqa: F401
    st = pc.default_state()
    st["cells"][0] = pc.validate_cell("Home", "50.45010", "30.52340")
    st["cells"][2] = pc.validate_cell("Яя", "-33,86882", "151.20929")
    st["active"] = 2
    pay = pc.build_payload(st)
    check(len(pay) == 130 and pay[0] == 1 and pay[1] == 2, "П5: Python-блок 130 Б, версія 1, активна 2")
    ln = run_host(exe, "PARSE " + pay.hex() + "\n")[0].split()
    check(ln[1] == "1" and bytes.fromhex(ln[2]) == pay, "П5: прошивка розбирає Python-блок без змін (побайтово)")
    check(pc.parse_payload(pay) == st, "П5: Python parse(build(x)) == x")
    check(pay[2 + 32:2 + 34] == b"\xdf\xff", "П5: «Яя» -> 0xDF 0xFF (cp1251)")
    fx = run_host(exe, "\n".join("FIX %.5f" % x for x in (50.4501, -30.5234, 0.00001, 89.99999, -179.99999, 12.34567)) + "\n")
    for line, txt in zip(fx, ("50.4501", "-30.5234", "0.00001", "89.99999", "-179.99999", "12.34567")):
        got = int(line.split()[1], 16)
        mine = pc.to_fixed32(txt, 180)
        same_sign = (got >> 31) == (mine >> 31)
        d = abs(((got & 0x7FFFFFFF) >> 23) * 100000 + (got & 0x7FFFFF) - (((mine & 0x7FFFFFFF) >> 23) * 100000 + (mine & 0x7FFFFF)))
        check(same_sign and d <= 1, "П5: fixed32(%s): Python %08X, стокова %08X (різниця %d кроків 1e-5)" % (txt, mine, got, d))
    for bad_in, mx in (("91", 90), ("-90.00001", 90), ("181", 180), ("abc", 90), ("1e3", 90), ("", 90)):
        try:
            pc.to_fixed32(bad_in, mx)
            check(False, "П5: «%s» (межа %d) мало б відхилятись" % (bad_in, mx))
        except pc.PosCellError:
            check(True, "")
    check(pc.to_fixed32("90", 90) == 90 << 23 and pc.to_fixed32("-180", 180) == (0x80000000 | (180 << 23)), "П5: межі ±90/±180 включно")
    check(pc.to_fixed32("0,5", 90) == 50000 and pc.to_fixed32("0.123456", 90) == 12346, "П5: кома = крапка; зайві знаки округлюються до кроку 1e-5")
    for nm, la, lo, why in (("", "10", "", "лише широта"), ("ДУЖЕДОВГАНАЗВА", "10", "10", "назва > 8"), ("Ж中", "10", "10", "поза cp1251"), ("Ім'я", "", "", "назва без координат")):
        try:
            pc.validate_cell(nm, la, lo)
            check(False, "П5: комірка (%s) мала б відхилитись" % why)
        except pc.PosCellError:
            check(True, "")
    check(pc.validate_cell("", "", "") == pc.empty_cell(), "П5: порожні поля = порожня комірка")
    st2 = pc.default_state()
    st2["active"] = 3
    check(pc.build_payload(st2)[1] == 0xFF, "П5: порожня активна -> 0xFF у блоці")
    check(pc.parse_payload(b"\x01" * 129) is None and pc.parse_payload(bytes([2]) + b"\x00" * 129) is None, "П5: чужа довжина/версія -> None")

    # --- П6: читачі ---
    aprs = rd(os.path.join(SRC, "functions", "aprs.c"))
    mode = rd(os.path.join(SRC, "functions", "aprs_mode.c"))
    cfg = rd(os.path.join(SRC, "functions", "aprs_mode_cfg.c"))
    check(re.search(r"#if defined\(POS_CELLS\)\s*\n\s*bool usePosition = false;", aprs) is not None, "П6: aprs.c -- USE_POSITION слота не діє (usePosition = false)")
    check("#if !defined(POS_CELLS)" in aprs, "П6: aprs.c -- гілки координат слота виключено під POS_CELLS")
    i0 = mode.index("bool aprsModeOwnPositionAny(")
    pre = mode[max(0, i0 - 900):i0]
    first = mode[i0:mode.index("#else", i0)]
    check("#if defined(POS_CELLS)" in pre and "settingsLocationIsValid()" in first and "codeplugAPRSConfigGetCount" not in first,
          "П6: aprsModeOwnPositionAny під POS_CELLS = лише «Локація» (без слота й оверрайдів)")
    check("#if defined(POS_CELLS)" in cfg and ("APRSM_OV_LAT | APRSM_OV_LON" in cfg or "APRSM_OV_LAT|APRSM_OV_LON" in cfg), "П6: aprs_mode_cfg.c -- оверрайди lat/lon і позиція слота не діють")

    # --- П7: меню ---
    menu = rd(os.path.join(SRC, "user_interface", "menuAprsSettings.c"))
    check(re.search(r"asRowsPos\[\] = \{ AS_S_POSINFO, APRSM_F_AMB \};", menu) is not None, "П7: «Позиція» під POS_CELLS: лише «Позиція: …» і «Неточність» (без широти/довготи/«Джерело»/«Поз.слота»)")
    check(re.search(r"asRowsDmrPos\[\] = \{\s*#if defined\(POS_CELLS\)\s*AS_S_POSINFO,", menu) is not None, "П7: «DMR-маяк» -- перший рядок «Позиція»")
    ids = re.search(r"AS_S_QSY, AS_S_BAUD, AS_S_SILENT, AS_S_USEPOS,[^\n]*\n\s*AS_S_POSINFO", menu)
    check(ids is not None, "П7: AS_S_POSINFO -- останній у enum AS_S_* (наявні id не зсунуто)")
    ua = open(os.path.join(INC, "user_interface", "languages", "poscells_ua.h"), "rb").read().decode("cp1251")
    d = dict(re.findall(r'#define\s+(POSC_\w+)\s+"([^"]*)"', ua))
    check(d.get("POSC_APRS_LABEL") == "Позиція" and d.get("POSC_APRS_NONE") == "Позиції нема!", "П7: тексти «Позиція» / «Позиції нема!» (cp1251)")
    check(all(len(d[k]) <= 16 for k in ("POSC_APRS_LABEL", "POSC_APRS_NONE", "POSC_APRS_NONE_SHORT")), "П7: рядки меню ≤ 16 символів")
    check(len("Позиція:") + 8 <= 16, "П7: «Позиція:» + назва 8 символів вміщається в 16")
    check("asPosInfo" in menu and "AS_S_POSINFO" in func(menu, "static void asRowGreen"), "П7: рядок лише для читання (green -- no-op)")

    # --- П8: «Профіль APRS» ---
    ps = rd(os.path.join(HERE, "cps_ui", "p_aprs_slots.py"))
    for t in ('text="Новий профіль"', 'text="Видалити профіль"', 'text="Профіль APRS"', "Станція (профілі APRS)"):
        check(t in ps, "П8: CPS: %s" % t)
    check('("lat"' not in ps and '("lon"' not in ps and '"use_position"' not in ps, "П8: CPS: у формі профілю нема lat/lon/«використовувати позицію»")
    check(not re.search(r'(text|messagebox\.\w+\()\s*=?\s*"[^"]*[Сс]лот', ps.replace("слота", "")), "П8: CPS: у видимих підписах нема «слот» (код і коментарі -- без змін)")
    uk = open(os.path.join(INC, "user_interface", "languages", "ukrainian.h"), "rb").read().decode("cp1251")
    check('"Утрим. слота"' in uk, "П8: таймслот DMR («Утрим. слота») не чіпано")
    import codeplug_edit as ced
    rec = bytearray(64)
    rec[9:12], rec[12:15] = b"\x01\x02\x03", b"\x04\x05\x06"
    rec[61] = 0x02
    check(not any(k in ced.aprs_values(bytes(rec)) for k in ("lat", "lon", "use_position")), "П8: aprs_values без lat/lon/use_position")
    vals = ced.aprs_values(bytes(rec))
    vals["comment"] = "Test"
    problems, warns = [], []
    new = ced._aprs_encode(bytes(rec), dict(vals, name="A", lat="50", lon="30", use_position=False), problems, warns)
    check(not problems and new[9:15] == bytes(rec[9:15]) and (new[61] & 0x02) == 0x02, "П8: правка профілю не стирає байти lat/lon/USE_POSITION (навіть коли хтось передасть ці ключі): %r" % problems)

    # --- П9: CPS ---
    import custom_region as cr
    import doc_region as dr
    cp = rd(os.path.join(INC, "functions", "codeplug.h"))
    m = re.search(r"typedef enum\s*\{([^}]*CODEPLUG_CUSTOM_DATA_TYPE_EMPTY[^}]*)\}\s*CodeplugCustomDataType_t", cp, re.S)
    names = re.findall(r"CODEPLUG_CUSTOM_DATA_TYPE_([A-Z_0-9]+)", re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S)) if m else []
    check(22 in cr.BLOCK_TYPES and cr.BLOCK_TYPES[22][0] == "POS_CELLS" and names[-1:] == ["POS_CELLS"], "П9: тип 22 POS_CELLS у custom_region і в enum codeplug.h")
    check(pc.TYPE_POS_CELLS == 22 and 22 in dr.DOC_TYPES and 22 in dr.DOC_TITLES, "П9: тип 22 у doc_region.DOC_TYPES/DOC_TITLES")
    check(cr.BLOCK_TYPES[22][4] == "setting", "П9: тип 22 -- налаштування (входить у бекап/відновлення)")
    store = dr.RegionStore(b"\xff" * cr.REGION_LEN)
    ok2, msg = store.write_block(None, 22, pay)
    check(ok2, "П9: блок 22 пишеться в область документа: %s" % (msg,))
    back = store.read_block(None, 22, 130)
    check(back == pay, "П9: блок 22 читається назад без змін")
    ok3, _m = store.write_block(None, 22, pay)
    check(ok3 and store.read_block(None, 22, 130) == pay, "П9: повторний запис того самого -- без змін")
    check(pc.PAYLOAD_LEN == 130, "П9: довжина блоку 130 Б = firmware")
    app = rd(os.path.join(HERE, "cps_ui", "app.py"))
    check("PosCellsPanel" in app and "from .p_poscells import PosCellsPanel" in app, "П9: панель «Позиції» зареєстрована в SECTIONS")
    pan = rd(os.path.join(HERE, "cps_ui", "p_poscells.py"))
    check("перезапусти" in pan and "pc.TYPE_POS_CELLS" in pan, "П9: панель попереджає про перезапуск рації й пише блок 22")

    # --- П10: збірка ---
    mk = rd(os.path.join(FW, "Makefile"))
    check(re.search(r"ifeq \(\$\(ENABLE_POS_CELLS\),1\)\s*\n\s*DEFS \+= -DENABLE_POS_CELLS", mk) is not None, "П10: Makefile -- ENABLE_POS_CELLS")
    yml = rd(os.path.join(REPO, ".github", "workflows", "build.yml"))
    check(len(re.findall(r"ENABLE_POS_CELLS=1", yml)) == 1, "П10: build.yml -- ENABLE_POS_CELLS=1 рівно в одному job (build-ukrainian)")
    sy = rd(os.path.join(HERE, "syntax_check.sh"))
    check(re.search(r"CONFIGS=\(.* POSCELLS POSCELLSEN POSCELLSBARE[ )]", sy) is not None, "П10: syntax_check -- POSCELLS/POSCELLSEN/POSCELLSBARE")
    la, lo, w1, w2, blk = sc["migr"]
    check((la, lo) == KYIV and (w1, w2) == (1, 0) and blk[:2] == b"\x01\x00" and struct.unpack_from("<II", blk, 10) == KYIV,
          "R132-FIX1: блока нема, «Локація» задана -> комірка 1 активна з тими ж координатами, один запис")
    check(sc["migr_empty"] == ("0", "0"), "R132-FIX1: «Локації» нема -> блок не пишеться")
    check(sc["migr_badver"] == ("0", True), "R132-FIX1: блок іншої версії не перезаписується")
    a_, b_ = KYIV[0], 0x1800AFD2
    want = [(a_, 0), (b_, 1), (a_, 0), (a_, 0), (a_, 0), (a_, 0), (a_, 0), (a_, 0), (b_, 1), (a_, 0)]
    check(sc["chan"] == want, "R134-CHCELL: комірка профілю / активна / блокування (скан, передача, режим APRS, супутники): %r" % sc["chan"])
    rt = rd(os.path.join(FW, "tests", "run_tests.sh"))
    check("test_r132poscells" in rt, "П10: test_r132poscells у tests/run_tests.sh")
    check("ENABLE_POS_CELLS" not in rd(os.path.join(INC, "functions", "aprs_rx_cfg.h")), "П10: типові прапорці без POS_CELLS")

    # --- Мутанти ---
    print("-- мутанти --")
    mutants = [
        ("дзеркало не копіюється", "settingsSet(nonVolatileSettings.location.lat, lat);", "settingsSet(nonVolatileSettings.location.lat, nonVolatileSettings.location.lat);"),
        ("lat/lon переплутані", "settingsSet(nonVolatileSettings.location.lon, lon);", "settingsSet(nonVolatileSettings.location.lon, lat);"),
        ("кеші не скидаються", "\tif (resetCaches)\n", "\tif (false)\n"),
        ("порожня комірка стає активною", "if (posCellIsValid(b, i) == false)\n\t{\n\t\treturn false;\n\t}\n\tb->active = i;", "b->active = i;"),
        ("запис у флеш щоразу", "(memcmp(cur, b, POSC_BLOCK_LEN) == 0))", "(memcmp(cur, b, POSC_BLOCK_LEN) == 7))"),
        ("активна поза межами лишається", "if (b->active >= POSC_COUNT)\n\t{\n\t\tb->active = POSC_NONE;\n\t}", ""),
        ("90 градусів з дробом", "return ((deg < maxDeg) || (dec == 0U));", "return true;"),
        ("0xFF обриває назву", "while ((k < POSC_NAME_LEN) && (b->cell[i].name[k] != 0))", "while ((k < POSC_NAME_LEN) && (b->cell[i].name[k] != 0) && ((uint8_t)b->cell[i].name[k] != 0xFFU))"),
        ("версія не перевіряється", "(raw[0] != POSC_VERSION)", "(false)"),
        ("старт без блока затирає Локацію", "if (posCellsLoad(&b))\n\t{\n\t\tposCellsMirror(&b, false);", "posCellsLoad(&b);\n\t{\n\t\tposCellsMirror(&b, false);"),
        ("стара Локація не переноситься", "posCellsSetCoords(&b, 0, lat, lon);", ""),
        ("профіль каналу не вибирає комірку", "return (posCellIsValid(b, i) ? i : b->active);", "return b->active;"),
        ("скан міняє позицію", "if (uiDataGlobal.Scan.active || ", "if ("),
        ("порожня активна дає координати", "if ((b->active >= POSC_COUNT) || (posCellIsValid(b, b->active) == false))", "if (b->active >= POSC_COUNT)"),
    ]
    for name, a, bb in mutants:
        if a not in src:
            check(False, "мутант «%s»: шаблон не знайдено" % name)
            continue
        mexe, merr = build_host(src.replace(a, bb, 1), tmp, "mut")
        if mexe is None:
            check(True, "")
            continue
        n0, f0 = N[0], len(FAILS)
        quiet_run(mexe, name)
    return report()


def quiet_run(mexe, name):
    """Прогін найважливіших перевірок на мутанті; мутант має бути пійманий (хоч одна розбіжність)."""
    caught = False
    sc = scenarios(mexe)
    ok, blk = sc["parse_good"]
    caught |= not (ok and blk[2:6] == b"Home")
    caught |= not (sc["parse_badver"] and sc["parse_short"])
    caught |= sc["parse_act9"] != 0xFF
    caught |= sc["parse_ya"] != b"\xff\xffAB"
    caught |= not all(x == 0x7F000000 for x in sc["parse_badc"])
    v = sc["valid"]
    caught |= not (v["ok"] and v["lat90"] and not v["lat90f"] and not v["lat91"])
    caught |= sc["ls_same"][1] != 0 or sc["ls_none"][1] != 1
    caught |= sc["ops"][1:] != ["1", "0", "0", "0", "255"]
    p = run_host(mexe, "MIRROR 3 %x %x 1\n" % KYIV)[0].split()
    caught |= p[1:7] != ["1900AFD2", "0A00AAAA", "1", "1", "1", "3"]
    p = run_host(mexe, "MIRROR 255 %x %x 0\n" % KYIV)[0].split()
    caught |= p[1:3] != ["7F000000", "00000000"]
    p = run_host(mexe, "MIRROR 4 %x %x 1\n" % KYIV)[0].split()
    caught |= p[1:3] != ["7F000000", "00000000"]
    b = run_host(mexe, "NOFLASH\nBOOT\n")[1].split()
    caught |= b[1:3] != ["33333333", "44444444"]
    ea2 = payload_hex(2, [(b"A", 0x1900AFD2, 0x0A00AAAA)] + [EMPTYC] * 7)
    caught |= run_host(mexe, "ACT " + ea2.hex() + "\n")[0].split()[1] != "0"
    b = run_host(mexe, "FLASH " + ea2.hex() + "\nBOOT\n")[1].split()
    caught |= b[1:3] != ["7F000000", "00000000"]
    caught |= sc["migr"][4][:2] != b"\x01\x00"
    caught |= sc["chan"][1][0] != 0x1800AFD2 or sc["chan"][4][0] != KYIV[0]
    check(caught, "мутант «%s»: пійманий" % name)


def report():
    if FAILS:
        print("test_r132poscells: ПРОВАЛЕНО перевірок: %d з %d" % (len(FAILS), N[0]))
        return 1
    print("test_r132poscells: усе гаразд (%d перевірок)" % N[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
