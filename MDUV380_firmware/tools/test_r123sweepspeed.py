#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r123sweepspeed.py -- R123-SWEEPSPEED: крок огляду спектра 6 мс на ВСІХ ширинах.

П1  СПРАВЖНЯ vfoSweepStepTime() з uiVFOMode.c (хостовий gcc): 6 мс і для звичайного (vfoSweepWide=false), і для широкого огляду;
    мутант «6 мс лише для широкого» (R122) ловиться.
П2  Хто користується кроком (статично, за текстом справжніх функцій):
    - VFO_SWEEP_STEP_TIME лишається 25, VFO_SWEEP_WIDE_STEP_TIME = 6;
    - тік прослуховування (sweepScanStep, гілка vfoSweepListening) -- СИРА константа VFO_SWEEP_STEP_TIME (25 мс), не _ACTIVE;
    - огляд (головний тік), vfoSweepStopListening і перебудова вікна (vfoSweepUpdateSamples) -- VFO_SWEEP_STEP_TIME_ACTIVE;
    - підтвердження R120 (vfoSweepDetect) від часу не залежить: повторний вимір наступним тіком;
    - без ENABLE_FAST_SCAN: VFO_SWEEP_STEP_TIME_BASE = VFO_SWEEP_STEP_TIME (25 мс як у стоку); ENABLE_SPECTRUM (dev): перевизначення
      spectrumSweepStepTimeMs -- як було.
    - тривалість проходу: 160 x 6 мс = 0,96 с (звичайний); 160 x 10 x 6 мс = 9,6 с (широкий).
П3  Фільтр RSSI: radioSetRssiCount(VFO_SWEEP_RSSI_COUNT = 1) -- один раз, у sweepScanInit(), безумовно щодо ширини; 0x5A пише лише
    AT1846sSetRssiCount (і таблиця ініціалізації); на виході -- radioSetRssiCountDefault().
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
SRC = os.path.join(FW, "application", "source")
UV = os.path.join(SRC, "user_interface", "uiVFOMode.c")
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p):
    with open(p, encoding="utf-8", errors="replace") as f:
        return f.read()


def func(text, sig):
    a = text.index(sig + "\n{")
    b = text.index("\n}\n", a) + 3
    return text[a:b]


SRC_UV = rd(UV)

# ---------------------------------------------------------------------------------------------------- константи
check(re.search(r"static const int VFO_SWEEP_STEP_TIME\s*=\s*25;", SRC_UV) is not None, "П2: VFO_SWEEP_STEP_TIME = 25 (стокове значення не змінено)")
check(re.search(r"#define VFO_SWEEP_WIDE_STEP_TIME\s+6\b", SRC_UV) is not None, "П1: VFO_SWEEP_WIDE_STEP_TIME = 6")
check(re.search(r"#define VFO_SWEEP_RSSI_COUNT\s+1\b", SRC_UV) is not None, "П3: VFO_SWEEP_RSSI_COUNT = 1")
GL = rd(os.path.join(FW, "application", "include", "user_interface", "uiGlobals.h"))
m = re.search(r"PLATFORM_MDUV380[^\n]*\n#define VFO_SWEEP_NUM_SAMPLES\s+(\d+)", GL)
check(m is not None and m.group(1) == "160", "П2: на MD-UV390 VFO_SWEEP_NUM_SAMPLES = 160 (%s)" % (m.group(1) if m else "?"))
cols = int(m.group(1)) if m else 160
sub = re.search(r"#define VFO_SWEEP_WIDE_SUBSAMPLES\s+(\d+)", SRC_UV)
check(sub is not None and sub.group(1) == "10", "П2: широкий огляд -- 10 вимірів на стовпчик (без змін)")
narrow_ms = cols * 6
wide_ms = cols * int(sub.group(1)) * 6 if sub else 0
check(narrow_ms <= 1000, "П2: звичайний прохід %d x 6 = %d мс (<= 1 с)" % (cols, narrow_ms))
check(9000 <= wide_ms <= 10000, "П2: широкий прохід %d мс (~10 с, без змін)" % wide_ms)

# ---------------------------------------------------------------------------------------------------- П1: справжня функція
FN = func(SRC_UV, "static int vfoSweepStepTime(void)")
HARNESS = r'''
#include <stdio.h>
#include <stdbool.h>
static const int VFO_SWEEP_STEP_TIME = 25;
#define VFO_SWEEP_WIDE_STEP_TIME 6
static bool vfoSweepWide = false;
%s
int main(void)
{
	vfoSweepWide = false; printf("narrow %%d\n", vfoSweepStepTime());
	vfoSweepWide = true;  printf("wide %%d\n", vfoSweepStepTime());
	return 0;
}
'''


def run_harness(fn_text):
    if shutil.which("gcc") is None:
        return None
    d = tempfile.mkdtemp(prefix="r123_")
    try:
        c = os.path.join(d, "h.c")
        exe = os.path.join(d, "h")
        open(c, "w").write(HARNESS % fn_text)
        r = subprocess.run(["gcc", "-O0", "-Wall", "-Wno-unused-const-variable", "-o", exe, c], capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stderr[-400:])
            return "збірка не вдалась"
        return subprocess.run([exe], capture_output=True, text=True).stdout
    finally:
        shutil.rmtree(d, ignore_errors=True)


out = run_harness(FN)
if out is None:
    print("test_r123sweepspeed: gcc немає -- хостову перевірку пропущено")
    SKIPPED = True
else:
    SKIPPED = False
    check("narrow 6" in out and "wide 6" in out, "П1: справжня vfoSweepStepTime(): 6 мс і для звичайного, і для широкого (%r)" % out)

# мутант: поведінка R122 -- 6 мс лише для широкого
OLD = FN.replace("return VFO_SWEEP_WIDE_STEP_TIME;", "return (vfoSweepWide ? VFO_SWEEP_WIDE_STEP_TIME : VFO_SWEEP_STEP_TIME);")
check(OLD != FN, "П1: мутант побудовано")
if not SKIPPED:
    mo = run_harness(OLD)
    check(mo is not None and "narrow 25" in mo and not ("narrow 6" in mo), "П1: мутант «6 мс лише для широкого» ловиться (%r)" % mo)

# ---------------------------------------------------------------------------------------------------- П2: користувачі кроку
check("#define VFO_SWEEP_STEP_TIME_BASE  vfoSweepStepTime()" in SRC_UV, "П2: з ENABLE_FAST_SCAN база кроку -- vfoSweepStepTime()")
a = SRC_UV.index("#define VFO_SWEEP_STEP_TIME_BASE  vfoSweepStepTime()")
tail = SRC_UV[a:a + 400]
check("#else\n#define VFO_SWEEP_STEP_TIME_BASE  VFO_SWEEP_STEP_TIME\n#endif" in tail, "П2: без ENABLE_FAST_SCAN база кроку -- стокові 25 мс")
check("((spectrumSweepStepTimeMs != 0) ? (int)spectrumSweepStepTimeMs : VFO_SWEEP_STEP_TIME_BASE)" in SRC_UV,
      "П2: ENABLE_SPECTRUM (dev) -- перевизначення spectrumSweepStepTimeMs як було")
check("#define VFO_SWEEP_STEP_TIME_ACTIVE  VFO_SWEEP_STEP_TIME_BASE" in SRC_UV, "П2: без ENABLE_SPECTRUM активний крок = база")

scan = func(SRC_UV, "static void sweepScanStep(void)")
listen_part = scan[:scan.index("if (uiDataGlobal.Scan.state != SCAN_STATE_SCANNING)")]
check("ticksTimerStart(&uiDataGlobal.Scan.timer, VFO_SWEEP_STEP_TIME);" in listen_part and "STEP_TIME_ACTIVE" not in listen_part,
      "П2: тік прослуховування -- сира константа VFO_SWEEP_STEP_TIME (25 мс), не крок огляду")
main_part = scan[scan.index("if (uiDataGlobal.Scan.state != SCAN_STATE_SCANNING)"):]
check("ticksTimerStart(&uiDataGlobal.Scan.timer, VFO_SWEEP_STEP_TIME_ACTIVE);" in main_part, "П2: головний тік огляду -- VFO_SWEEP_STEP_TIME_ACTIVE")
stop = func(SRC_UV, "static void vfoSweepStopListening(void)")
check("ticksTimerStart(&uiDataGlobal.Scan.timer, VFO_SWEEP_STEP_TIME_ACTIVE);" in stop, "П2: після прослуховування -- VFO_SWEEP_STEP_TIME_ACTIVE")
upd = func(SRC_UV, "static void vfoSweepUpdateSamples(int offset, bool forceRedraw, int bandwidthRescale)")
check("ticksTimerStart(&uiDataGlobal.Scan.timer, VFO_SWEEP_STEP_TIME_ACTIVE);" in upd, "П2: vfoSweepUpdateSamples (зсув/масштаб вікна) -- VFO_SWEEP_STEP_TIME_ACTIVE")
# усі використання в коді (поза #define і коментарями)
code_lines = [ln for ln in SRC_UV.split("\n") if not ln.strip().startswith(("//", "/*", "*", "#define"))]
raw_uses = [ln for ln in code_lines if re.search(r"\bVFO_SWEEP_STEP_TIME\b", ln) and "static const int" not in ln]
active_uses = [ln for ln in code_lines if "VFO_SWEEP_STEP_TIME_ACTIVE" in ln]
check(len(raw_uses) == 1, "П2: рівно одне використання сирої VFO_SWEEP_STEP_TIME (тік прослуховування): %d" % len(raw_uses))
check(len(active_uses) == 3, "П2: рівно три використання VFO_SWEEP_STEP_TIME_ACTIVE (огляд, після прослуховування, перебудова вікна): %d" % len(active_uses))
check("VFO_SWEEP_STEP_TIME_BASE" not in "\n".join(code_lines).replace("VFO_SWEEP_STEP_TIME_BASE)", ""), "П2: база кроку вживається лише в макросі ACTIVE")
# підтвердження R120 -- від часу не залежить
det = func(SRC_UV, "static bool vfoSweepDetect(uint8_t level)")
check("STEP_TIME" not in det and "ticksTimer" not in det, "П2: vfoSweepDetect (підтвердження) від кроку не залежить")
lt = func(SRC_UV, "static void vfoSweepListenTick(uint8_t level)")
# R125-SPECTRUM: хвіст -- з таблиці VFO_SWEEP_TAIL_MS (мін. час прослуховування), типове значення таблиці -- VFO_SWEEP_LISTEN_HANG_MS (800 мс)
check("STEP_TIME" not in lt and "VFO_SWEEP_TAIL_MS[vfoSweepCfgTail]" in lt, "П2: vfoSweepListenTick -- хвіст із налаштувань (R125), крок огляду не використовує")
check(re.search(r"VFO_SWEEP_TAIL_MS\[\] = \{ 500, VFO_SWEEP_LISTEN_HANG_MS,", SRC_UV) is not None and re.search(r"#define VFO_SWEEP_TAIL_DEFAULT\s+1\b", SRC_UV) is not None,
      "П2: типовий хвіст (індекс 1) = VFO_SWEEP_LISTEN_HANG_MS")
check(re.search(r"#define VFO_SWEEP_LISTEN_HANG_MS\s+800\b", SRC_UV) is not None, "П2: хвіст прослуховування 800 мс без змін")
# автопрокручування/dwell -- за проходами, не за часом
adv = func(SRC_UV, "static void vfoSweepAdvanceWindow(void)") if "static void vfoSweepAdvanceWindow(void)\n{" in SRC_UV else ""
check("STEP_TIME" not in adv, "П2: автопрокручування/dwell (vfoSweepAdvanceWindow) крок не використовує")
# CPS 0xB1 і шапка -- без часу
usb = rd(os.path.join(SRC, "usb", "usb_com.c"))
check("VFO_SWEEP_STEP_TIME" not in usb, "П2: CPS 0xB1 (usb_com.c) не залежить від кроку")
ut = rd(os.path.join(SRC, "user_interface", "uiUtilities.c"))
check("VFO_SWEEP_STEP_TIME" not in ut and "vfoSweepStepTime" not in ut, "П2: шапка спектра (uiUtilities.c) не залежить від кроку")
spec = rd(os.path.join(SRC, "functions", "spectrum.c"))
check("VFO_SWEEP_STEP_TIME" not in spec, "П2: spectrum.c (dev) не залежить від VFO_SWEEP_STEP_TIME")

# ---------------------------------------------------------------------------------------------------- П3: фільтр RSSI
init = func(SRC_UV, "static void sweepScanInit(void)")
check(init.count("radioSetRssiCount(VFO_SWEEP_RSSI_COUNT);") == 1, "П3: sweepScanInit() ставить rssi_ct_u = VFO_SWEEP_RSSI_COUNT один раз")
i = init.index("radioSetRssiCount(VFO_SWEEP_RSSI_COUNT);")
pre = init[:i]
check(pre.count("#if defined(ENABLE_FAST_SCAN)") == pre.count("#endif") + 1 or "#if defined(ENABLE_FAST_SCAN)" in pre[-300:],
      "П3: виклик у блоці ENABLE_FAST_SCAN")
check("vfoSweepWide" not in init[max(0, i - 120):i + 120].replace("vfoSweepWide = ((nonVolatile", ""),
      "П3: встановлення фільтра не залежить від ширини огляду (немає умови vfoSweepWide навколо)")
sets = [ln for ln in SRC_UV.split("\n") if "radioSetRssiCount(" in ln and not ln.strip().startswith(("//", "*", "/*"))]
check(len(sets) == 2 and any("SCAN_REJECT_RSSI_COUNT" in s for s in sets) and any("VFO_SWEEP_RSSI_COUNT" in s for s in sets),
      "П3: у uiVFOMode.c фільтр ставлять лише огляд (VFO_SWEEP_RSSI_COUNT) і відсів шуму скану (SCAN_REJECT_RSSI_COUNT): %d" % len(sets))
check("radioSetRssiCountDefault();" in SRC_UV, "П3: на виході радіо повертається стоковий фільтр (radioSetRssiCountDefault)")
hw = rd(os.path.join(SRC, "hardware", "AT1846S.c"))
writes_5a = re.findall(r"0x5A", hw)
check("I2C_AT1846_set_register_with_mask(0x5A, 0xF1FF, (count & 0x07), 9);" in hw, "П3: AT1846sSetRssiCount -- маскований запис rssi_ct_u у 0x5A")
check(len([w for w in writes_5a]) >= 1, "П3: 0x5A згадано в AT1846S.c")
others = []
for root, _, files in os.walk(SRC):
    for f in files:
        # spectrum.c -- розробницький (ENABLE_SPECTRUM) вимір огляду-огинаючої за командою CPS: сам зберігає й відновлює 0x5A, до VFO-огляду не належить
        if f.endswith(".c") and f not in ("AT1846S.c", "spectrum.c"):
            t = rd(os.path.join(root, f))
            if re.search(r"register[^;\n]*\(\s*0x5A\b", t) or re.search(r"Reg2byte\s*\(\s*0x5A\b", t):
                others.append(f)
check(others == [], "П3: ніхто, крім AT1846S.c, не пише 0x5A під час огляду: %s" % others)

print("test_r123sweepspeed: %d перевірок, %d провалів%s" % (N[0], len(FAILS), " (хостову частину пропущено: немає gcc)" if SKIPPED else ""))
sys.exit(1 if FAILS else 0)
