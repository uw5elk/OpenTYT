# -*- coding: utf-8 -*-
"""test_r148satui.py -- R148-SATUI: новий вигляд екранів супутників, відлік, сигнал на LOS (ENABLE_SAT_UI).

Хост: СПРАВЖНІЙ functions/satellite_ui.h і СПРАВЖНІЙ блок малювання з menuSatelliteScreen.c (стенд tools/satui_host.py).
  А  формат відліку на межах, пороги кольору, напрямки, будильник
  Б  сигнал на LOS: рівно один раз; увійшли після LOS -- тиша; список -- тиша; інший супутник; чекає кінця озвучки, але не довше 10 с
  В  список: відлік у заголовку, дзвіночок лише в потрібного прольоту, назва до 8 символів, «триває», порожній список
  Г  перемальовування за часом: озвучка не чіпається, на LCD лише змінені рядки; сповіщення не затирається
  Д  геометрія: нічого не виходить за екран, на радарі ніщо не заходить за x = 151; нульові частоти не показуються
  Е  прапорець: Makefile, користувацькі збірки build.yml; дані передпоказу відповідають коду
  Ж  мутанти
Запуск: python3 tools/test_r148satui.py"""
import math
import os, re, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
APP = os.path.join(FW, "application")
sys.path.insert(0, HERE)
import satui_host as h  # noqa: E402
import screen_sim as sim  # noqa: E402

FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ: " + m)


def rd(p, enc="utf-8"):
    with open(p, encoding=enc, errors="replace") as f:
        return f.read()


HEADER = rd(os.path.join(APP, "include", "functions", "satellite_ui.h"))
SCREEN = rd(h.SCREEN_C)

PURE = r'''
#include <stdlib.h>
#include <string.h>
#include "functions/satellite_ui.h"
int main(void)
{
	char b[32];
	const uint32_t secs[] = { 0, 1, 59, 60, 61, 1680, 3599, 3600, 3659, 3660, 7500 };
	const int el[] = { 0, 10, 19, 20, 39, 40, 90 };
	const int az[] = { 0, 22, 23, 67, 68, 90, 135, 180, 215, 225, 270, 315, 337, 338, 359, 360, -90 };
	for (unsigned i = 0; i < sizeof(secs) / sizeof(secs[0]); i++) { satUiCountdownText(b, sizeof(b), secs[i]); printf("cd %u %s\n", (unsigned)secs[i], b); satUiClockText(b, sizeof(b), secs[i]); printf("ck %u %s\n", (unsigned)secs[i], b); }
	for (unsigned i = 0; i < sizeof(el) / sizeof(el[0]); i++) { printf("el %d %d\n", el[i], (int)satUiElevationClass(el[i])); }
	for (unsigned i = 0; i < sizeof(az) / sizeof(az[0]); i++) { printf("az %d %s\n", az[i], satUiDirection(az[i])); }
	printf("al %d %d %d %d\n", satUiAlarmMatches(true, 940, 1000, 60), satUiAlarmMatches(false, 940, 1000, 60), satUiAlarmMatches(true, 941, 1000, 60), satUiAlarmMatches(true, 1000, 1000, 60));
	return 0;
}
'''


def pure(header):
    tmp = tempfile.mkdtemp(prefix="r148_")
    try:
        os.makedirs(os.path.join(tmp, "functions"))
        with open(os.path.join(tmp, "functions", "satellite_ui.h"), "w", encoding="utf-8") as f:
            f.write(header)
        with open(os.path.join(tmp, "t.c"), "w", encoding="utf-8") as f:
            f.write(PURE)
        exe = os.path.join(tmp, "t")
        subprocess.run(["gcc", "-std=gnu11", "-w", "-DLANGUAGE_BUILD_UKRAINIAN", "-I", tmp, "-I", os.path.join(APP, "include"), os.path.join(tmp, "t.c"), "-o", exe], check=True)
        out = subprocess.run([exe], capture_output=True, check=True).stdout.decode("cp1251")
    finally:
        shutil.rmtree(tmp, True)
    res = {}
    for line in out.splitlines():
        kind, rest = line.split(" ", 1)
        if kind == "al":
            res[("al", 0)] = rest
        else:
            key, val = rest.split(" ", 1)
            res[(kind, int(key))] = val
    return res


def test_pure(header, quiet=False):
    r = pure(header)
    errs = []
    want_cd = {0: "за 0 с", 59: "за 59 с", 60: "за 1 хв", 61: "за 1 хв", 1680: "за 28 хв", 3599: "за 59 хв", 3600: "за 1 год 0 хв", 7500: "за 2 год 5 хв"}
    want_ck = {0: "00:00", 59: "00:59", 60: "01:00", 3599: "59:59", 3600: "1:00:00", 3659: "1:00:59", 7500: "2:05:00"}
    want_el = {0: "0", 10: "0", 19: "0", 20: "1", 39: "1", 40: "2", 90: "2"}
    want_az = {0: "N", 22: "N", 23: "NE", 67: "NE", 68: "E", 90: "E", 135: "SE", 180: "S", 215: "SW", 225: "SW", 270: "W", 315: "NW", 337: "NW", 338: "N", 359: "N", 360: "N", -90: "W"}
    for kind, table in (("cd", want_cd), ("ck", want_ck), ("el", want_el), ("az", want_az)):
        errs += ["%s(%d) = %r, а не %r" % (kind, k, r[(kind, k)], v) for k, v in table.items() if r[(kind, k)] != v]
    if r[("al", 0)] != "1 0 0 0":
        errs.append("будильник: %s" % r[("al", 0)])
    if not quiet:
        check(not errs, "А: відлік/пороги/напрямки/будильник: " + "; ".join(errs))
    return not errs


# ---------------------------------------------------------------- сценарії стенда ------------------------------------------------------------
NOW = h.NOW
AOS = NOW + 100
LOS = NOW + 700
BASE = ["theme %d %d %d" % (h.MARK["dark"]["fg"], h.MARK["dark"]["bg"], h.MARK_SAT["dark"]), "tz %d" % h.TZ_UKRAINE_WINTER, "voice 0",
        "sat 0 SO-50 215 150", "pass 0 0 %d %d 62" % (AOS, LOS), "current 0", "mode 1", "freq 0 436795000 145850000"]


def melodies(cmds, exe):
    out, _d = h.run(cmds, exe)
    return out.count("melody 9")


def ticks(times, extra=()):
    cmds = list(BASE) + list(extra)
    for t in times:
        cmds += ["now %d" % t, "visible %d" % (1 if AOS <= t <= LOS else 0), "lostick"]
    return cmds


def test_los(exe, quiet=False):
    errs = []

    def eq(got, want, m):
        if got != want:
            errs.append("%s: %d, а не %d" % (m, got, want))

    around = range(LOS - 5, LOS + 30)
    eq(melodies(ticks(around), exe), 1, "проліт на очах -> рівно один сигнал")
    eq(melodies(ticks([AOS - 1, AOS, LOS - 1, LOS, LOS, LOS + 1, LOS + 1, LOS + 2]), exe), 1, "повторні тіки")
    eq(melodies(ticks(range(LOS + 1, LOS + 20)), exe), 0, "увійшли після LOS -> тиша")
    eq(melodies(ticks(range(AOS - 30, AOS - 1)), exe), 0, "проліт ще не почався")
    eq(melodies(ticks(around, ["mode 0"]), exe), 0, "список -> тиша")
    # прогноз перерахувався після LOS: у passes[0] вже наступний проліт
    shifted = list(BASE) + ["now %d" % (LOS - 2), "lostick", "pass 0 0 %d %d 30" % (LOS + 3000, LOS + 3600), "now %d" % (LOS + 1), "lostick", "now %d" % (LOS + 2), "lostick"]
    eq(melodies(shifted, exe), 1, "масив прольотів зсунувся до сигналу")
    other = list(BASE) + ["sat 1 ISS 0 90", "pass 1 0 %d %d 40" % (LOS + 5000, LOS + 5600), "now %d" % (LOS - 2), "lostick", "current 1", "now %d" % (LOS + 1), "lostick"]
    eq(melodies(other, exe), 0, "перемкнули супутник -> чужий LOS не сигналить")
    wait = list(BASE) + ["playing 1", "now %d" % (LOS - 1), "lostick", "now %d" % (LOS + 1), "lostick"]
    eq(melodies(wait, exe), 0, "поки триває озвучка -- чекаємо")
    eq(melodies(wait + ["playing 0", "now %d" % (LOS + 2), "lostick", "lostick"], exe), 1, "озвучка скінчилась -> сигнал один")
    visible = list(BASE) + ["visible 1", "now %d" % (LOS - 1), "lostick"]
    eq(melodies(visible + ["now %d" % (LOS + 5), "lostick"], exe), 0, "чекаємо «Супутник off»")
    eq(melodies(visible + ["now %d" % (LOS + 11), "lostick", "lostick"], exe), 1, "але не довше 10 с")
    if not quiet:
        check(not errs, "Б: сигнал на LOS: " + "; ".join(errs))
    return not errs


def draw(cmds, exe):
    _o, draws = h.run(cmds, exe)
    return draws


def two_sats(alarm_type=1, alarm_time=None, now=NOW, name="NOAA-19X9"):
    t = (AOS + 500 - 60) if alarm_time is None else alarm_time
    return BASE + ["sat 1 %s 0 90" % name, "pass 1 0 %d %d 34" % (AOS + 500, AOS + 900), "alarm %d %d" % (alarm_type, t), "now %d" % now, "mode 0"]


def bells(log):
    return [int(x.split(" ")[2]) for x in log if x.startswith("xbitmap ")]


def test_list(exe, quiet=False):
    errs = []

    def need(c, m):
        if not c:
            errs.append(m)

    a = draw(two_sats() + ["draw list 0 0"], exe)[0]
    need(bells(a) == [17 + 18 + 2], "дзвіночок лише в другого прольоту, а не %s" % bells(a))
    need("NOAA-19X" in h.texts(a) and "NOAA-19X9" not in h.texts(a), "назва поруч із дзвіночком -- 8 символів")
    need("SO-50 за 1 хв" in h.texts(a), "заголовок з відліком: %s" % h.texts(a)[-2:])
    need("14:00" in h.texts(a), "поточний час у заголовку (UTC+2)")
    need(not bells(draw(two_sats(alarm_type=0) + ["draw list 0 0"], exe)[0]), "будильник вимкнено -> без дзвіночка")
    need(not bells(draw(two_sats(alarm_time=12345) + ["draw list 0 0"], exe)[0]), "будильник на інший час -> без дзвіночка")
    b = draw(two_sats(alarm_type=0) + ["draw list 0 0"], exe)[0]
    need("NOAA-19X9" in h.texts(b), "без дзвіночка -- 9 символів")
    c = draw(two_sats(now=AOS + 5) + ["tz 0", "draw list 0 0"], exe)[0]
    need("SO-50 триває" in h.texts(c) and any(x.endswith(" UTC") for x in h.texts(c)), "«триває» й UTC: %s" % h.texts(c))
    need("theme FG_SATELLITE_COLOUR BG" in c, "час прольоту, що триває, -- колір супутника")
    colours = [x for x in a if x.startswith("colour ")]
    need(any(x.startswith("colour 30D060") for x in colours) and any(x.startswith("colour F8C830") or x.startswith("colour FFC830") for x in colours), "кольори за кутом: %s" % sorted(set(colours))[:8])
    e = draw(BASE + ["valid 0 0 0", "mode 0", "draw list 0 0"], exe)[0]
    need("Список пустий" in h.texts(e), "порожній список")
    if not quiet:
        check(not errs, "В: список: " + "; ".join(errs))
    return not errs


def has_voice(log):
    return [x for x in log if x.startswith(("vp ", "vp_string"))]


def shown(log):
    return [x for x in log if x == "render" or x.startswith("rows ")]


def test_redraw(exe, quiet=False):
    errs = []

    def need(c, m):
        if not c:
            errs.append(m)

    voice = two_sats(alarm_type=0) + ["voice 2"]
    a, b = draw(voice + ["draw list 1 0", "now %d" % (NOW + 1), "draw list 0 1"], exe)
    need("vp init" in a and "vp play" in a and shown(a) == ["render"], "вхід на список: озвучка й повний кадр")
    need(not has_voice(b), "список за часом: озвучку не чіпати (%s)" % has_voice(b))
    need(shown(b) == ["rows 0 2"], "список за часом без змін: лише заголовок (%s)" % shown(b))
    _a, c = draw(voice + ["draw list 0 0", "now %d" % (AOS + 1), "draw list 0 1"], exe)
    need(shown(c) == ["render"], "проліт почався -> повний кадр (%s)" % shown(c))
    n = draw(voice + ["draw list 0 0", "notification 1", "draw list 0 1"], exe)[1]
    need(shown(n) == ["render"], "зі сповіщенням -- displayRender, щоб картку не затерти")

    base = BASE + ["voice 2", "mode 3", "now %d" % NOW]
    a, b = draw(base + ["draw pass 1 0", "now %d" % (NOW + 1), "draw pass 0 1"], exe)
    need("vp init" in a and "vp play" in a and shown(a) == ["render"], "вхід на «Проліт»")
    need(not has_voice(b), "«Проліт» за часом: озвучку не чіпати (%s)" % has_voice(b))
    need(shown(b) == ["rows 13 16"], "«Проліт» за часом: лише низ (%s)" % shown(b))
    need(not any(x.startswith(("draw_line", "clearbuf")) for x in b), "«Проліт» за часом: дугу не перераховувати")
    need("за 1 хв" in h.texts(a) and "за 1 хв" in h.texts(b), "відлік унизу")
    need("10:20 хв" not in h.texts(a) and "10:00 хв" in h.texts(a), "тривалість: %s" % h.texts(a))
    _a, c = draw(base + ["draw pass 0 0", "selected 1", "pass 0 1 %d %d 15" % (LOS + 900, LOS + 1300), "draw pass 0 1"], exe)
    need(shown(c) == ["render"] and "2 з 2" in h.texts(c), "інший проліт -> повний кадр")
    _a, c = draw(base + ["draw pass 0 0", "pass 0 0 %d %d 33" % (LOS + 900, LOS + 1300), "draw pass 0 1"], exe)
    need(shown(c) == ["render"] and not has_voice(c), "прогноз змінився сам (за часом): повний кадр без озвучки (%s)" % has_voice(c))

    main = BASE + ["voice 2", "recalculated 1", "now %d" % NOW]   # прошивка перераховує положення щосекунди
    a, b = draw(main + ["draw main 1 0", "now %d" % (NOW + 1), "draw main 0 1"], exe)
    need("vp play" in a and shown(a) == ["render"], "вхід на головний")
    need(not has_voice(b) and shown(b) == ["rows 0 2", "rows 4 16"], "головний за часом: лише змінені рядки (%s)" % shown(b))
    need("до AOS 01:40" in h.texts(a) and "до AOS 01:39" in h.texts(b), "відлік до AOS: %s" % h.texts(b))
    d = draw(main + ["now %d" % (AOS + 10), "position 270 45", "draw main 0 0"], exe)[0]
    need("LOS за 09:50" in h.texts(d) and "Az 270°" in h.texts(d) and "El 45°" in h.texts(d), "під час прольоту: %s" % h.texts(d))
    need(not has_voice(d), "без announceVP озвучки нема")
    if not quiet:
        check(not errs, "Г: перемальовування: " + "; ".join(errs))
    return not errs


def extent(line):
    """(x0, y0, x1, y1) пікселів, які зачіпає виклик."""
    p = line.split(" ")
    op, a = p[0], p[1:]
    if op in ("text", "centred"):
        x, y, font = int(a[0]), int(a[1]), int(a[2])
        w = (8 if font >= 3 else 6) * len(bytes.fromhex(a[3]) if len(a) > 3 else b"")
        if op == "centred":
            x = (160 - w) // 2
        return x, y, x + w - 1, y + (15 if font == 4 else 7)
    if op in ("fill_rect", "draw_rect"):
        x, y, w, hh = [int(v) for v in a[:4]]
        return (x, y, x + w - 1, y + hh - 1) if (w and hh) else None
    if op in ("draw_line", "fill_triangle"):
        v = [int(x) for x in a[:-1]]
        return min(v[0::2]), min(v[1::2]), max(v[0::2]), max(v[1::2])
    if op in ("draw_circle", "fill_circle"):
        x, y, r = [int(v) for v in a[:3]]
        return x - r, y - r, x + r, y + r
    if op == "fast_hline":
        x, y, w = [int(v) for v in a[:3]]
        return x, y, x + w - 1, y
    if op == "fast_vline":
        x, y, hh = [int(v) for v in a[:3]]
        return x, y, x, y + hh - 1
    if op == "xbitmap":
        x, y, w, hh = [int(v) for v in a[:4]]
        return x, y, x + w - 1, y + hh - 1
    return None


def test_geometry(exe, quiet=False):
    errs = []
    scenes = []
    # усі напрямки траєкторії, найдовші назви, дуже довгий відлік, 90 градусів
    for az0 in range(0, 360, 45):
        for now in (NOW, AOS + 300, NOW - 23 * 3600):
            cmds = BASE + ["sat 0 WWWWWWWWWWWWWWWW %d 180" % az0, "pass 0 0 %d %d 90" % (AOS, LOS), "now %d" % now, "position %d 30" % az0,
                           "draw radar 0 0", "draw pass 0 0", "draw main 0 0", "draw list 0 0"]
            scenes.append((az0, now, draw(cmds, exe)))
    for az0, now, (radar, pas, main, lst) in scenes:
        for name, log in (("радар", radar), ("проліт", pas), ("головний", main), ("список", lst)):
            for line in log:
                e = extent(line)
                if e is None:
                    continue
                if line.startswith("text ") and line.split(" ")[3] == "1" and e[2] == 160:
                    continue
                if e[0] < 0 or e[1] < 0 or e[2] > 159 or e[3] > 127:
                    errs.append("%s (az %d): поза екраном %s -> %s" % (name, az0, line[:50], e))
        # справжні пікселі: без самого S-метра правіше x = 151 нічого не намальовано
        d = h.replay([x for x in radar if not x.startswith("fill_rect 152 ")], sim.Display())
        ink = [(x, y) for y in range(128) for x in range(152, 160) if d.px[y * 160 + x] != sim.IT["BG"] and d.px[y * 160 + x] < sim.FIXED_BASE]
        if ink:
            errs.append("радар (az %d): заходить на S-метр: %s" % (az0, ink[:4]))
        errs += ["радар: нема S-метра"] if not any(x.startswith("fill_rect 152 ") for x in radar) else []
    zero = draw(BASE + ["freq 0 0 145850000", "now %d" % NOW, "draw main 0 0"], exe)[0]
    if any(t in ("RX", "TX") for t in h.texts(zero)):
        errs.append("нульова частота RX -- рядки частот не показуються, як раніше")
    zero = draw(BASE + ["freq 0 436795000 0", "now %d" % NOW, "draw main 0 0"], exe)[0]
    if "RX" not in h.texts(zero) or "TX" in h.texts(zero):
        errs.append("нульова TX не показується")
    if not quiet:
        check(not errs, "Д: геометрія: " + "; ".join(sorted(set(errs))[:6]))
    return not errs


def arrow_fraction(log):
    """Де на траєкторії стоїть стрілка: частка довжини ліній від AOS (за викликами малювання)."""
    i = next(n for n, x in enumerate(log) if x.startswith("fill_triangle "))
    v = [int(x) for x in log[i].split(" ")[1:7]]
    tip, back = (v[0], v[1]), ((v[2] + v[4]) / 2.0, (v[3] + v[5]) / 2.0)
    at = (back[0] + (tip[0] - back[0]) * 3 / 8.0, back[1] + (tip[1] - back[1]) * 3 / 8.0)
    blue = next(n for n, x in enumerate(log) if x.startswith("fill_circle ")) - 1
    seg = []                                   # лінії траєкторії: пара ліній на відрізок (2 px), беремо першу
    for x in log[:i]:
        p = x.split(" ")
        if p[0] == "draw_line":
            a = [int(q) for q in p[1:5]]
            seg.append(((a[0], a[1]), (a[2], a[3])))
    seg = seg[-2 * arrow_fraction.segments::2]
    total, best, run_len = 0.0, (1e9, 0.0), 0.0
    for (x0, y0), (x1, y1) in seg:
        dx, dy = x1 - x0, y1 - y0
        ln = math.hypot(dx, dy)
        if ln:
            k = max(0.0, min(1.0, ((at[0] - x0) * dx + (at[1] - y0) * dy) / (ln * ln)))
            dist = math.hypot(x0 + dx * k - at[0], y0 + dy * k - at[1])
            if dist < best[0]:
                best = (dist, run_len + ln * k)
        run_len += ln
    assert blue >= 0
    return best[1] / run_len


def test_arrow(exe, quiet=False):
    errs = []
    arrow_fraction.segments = (825 + 29) // 30
    for az0, span, el in ((215, 150, 62), (160, 180, 85), (300, -170, 34), (20, 140, 12), (0, 180, 90)):
        log = draw(BASE + ["sat 0 SO-50 %d %d" % (az0, span), "pass 0 0 %d %d %d" % (AOS, AOS + 825, el), "now %d" % NOW, "draw radar 0 0"], exe)[0]
        f = arrow_fraction(log)
        if not 0.66 <= f <= 0.74:
            errs.append("az %d, макс %d: стрілка на %.0f%% довжини" % (az0, el, f * 100))
    if not quiet:
        check(not errs, "Є: стрілка на 70% довжини траєкторії: " + "; ".join(errs))
    return not errs


def test_wiring():
    mk = rd(os.path.join(FW, "Makefile"))
    check(re.search(r"ifeq \(\$\(ENABLE_SAT_UI\),1\)\nDEFS \+= -DENABLE_SAT_UI\nendif", mk) is not None, "Е: прапорець у Makefile")
    lines = [x for x in rd(os.path.join(FW, "..", ".github", "workflows", "build.yml")).splitlines() if "make -j" in x and "ENABLE_AES=1" in x]
    user = [x for x in lines if "ENABLE_USB_DIAG=0" in x and "ENABLE_SAT_MIN_ELEVATION=1" in x]
    check(len(user) == 2 and all("ENABLE_SAT_UI=1" in x for x in user), "Е: обидві користувацькі збірки з ENABLE_SAT_UI=1")
    check(sum("ENABLE_SAT_UI=1" in x for x in lines) == 2, "Е: більше ніде прапорця нема")
    import satui_views_data
    check(rd(satui_views_data.__file__) == h.views_data_text(), "Е: satui_views_data.py відстав від коду -- python3 tools/satui_host.py")


MUTANTS = (
    ("header", test_pure, "(maxElevation >= 40)", "(maxElevation >= 41)"),
    ("header", test_pure, "(secs < 60U)", "(secs <= 60U)"),
    ("header", test_pure, "(satelliteAlarm && (alarmTime", "((alarmTime"),
    ("header", test_los, "state->los = 0U;\n\t\t\treturn true;", "return true;"),
    ("header", test_los, "if (voiceIdle && ", "if ("),
    ("header", test_los, "|| (state->satellite != satellite)", ""),
    ("screen", test_redraw, "if (!satUiTimerRedraw)\n\t{\n\t\tvoicePromptsInit();", "if (true)\n\t{\n\t\tvoicePromptsInit();"),
    ("screen", test_redraw, "satUiPush(0, 2);    // змінився", "displayRender();    // змінився"),
    ("screen", test_redraw, "satUiPush(13, 16);", "displayRender();"),
    ("screen", test_redraw, "if (uiNotificationIsVisible())", "if (false)"),
    ("screen", test_list, "snprintf(name, (bell ? 9 : 10)", "snprintf(name, 10"),
    ("screen", test_arrow, "length * SAT_UI_ARROW_AT", "length * 0.9"),
)


def test_mutants():
    for i, (kind, test, old, new) in enumerate(MUTANTS):
        src = HEADER if kind == "header" else SCREEN
        if src.count(old) != 1:
            check(False, "Ж: мутант %d: фрагмент %r знайдено %d разів" % (i, old, src.count(old)))
            continue
        mutated = src.replace(old, new)
        if test is test_pure:
            passed = test(mutated, quiet=True)
        else:
            exe = h.build(header_source=mutated) if kind == "header" else h.build(screen_source=mutated)
            passed = test(exe, quiet=True)
        check(not passed, "Ж: мутант %d (%r) не впійманий" % (i, old))


if __name__ == "__main__":
    test_pure(HEADER)
    exe = h.build()
    for t in (test_los, test_list, test_redraw, test_geometry, test_arrow):
        t(exe)
    test_wiring()
    test_mutants()
    print("test_r148satui: перевірок %d, провалів %d" % (N[0], len(FAILS)))
    sys.exit(1 if FAILS else 0)
