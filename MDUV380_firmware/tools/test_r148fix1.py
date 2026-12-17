# -*- coding: utf-8 -*-
"""test_r148fix1.py -- R148-FIX1: правки екранів супутників за фото з рації (ENABLE_SAT_UI, ENABLE_SAT_TONE_SYNC).

Хост: СПРАВЖНІЙ functions/satellite_ui.h і СПРАВЖНІЙ блок малювання з menuSatelliteScreen.c (стенд tools/satui_host.py).
  А  радар: «E» на одній висоті з «W», радар на 4 px лівіше, сторони світу не під точками AOS/LOS,
     нічого не заходить на S-метр; відлік від години -- дрібним шрифтом, щоб не налазив на коло
  Б  satUiVoiceSetIsAprs (чиста функція); підпис угорі -- режим PTT (R148-FIX4: клавіша 1 -- «Голос» і на NO-44, клавіша 2 -- «APRS»)
  В  проліт: підпис «10°» біля пунктиру, зелена точка AOS і червона LOS на кривій, точка супутника лише під час прольоту,
     під час прольоту крива перемальовується щосекунди
  Г  субтон: «без тону» (0) зводиться до «немає» лише під ENABLE_SAT_TONE_SYNC, передача з тоном не змінюється
  Д  мутанти
Запуск: python3 tools/test_r148fix1.py"""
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


def rd(p):
    with open(p, encoding="utf-8") as f:
        return f.read()


HEADER = rd(os.path.join(APP, "include", "functions", "satellite_ui.h"))
SCREEN = rd(h.SCREEN_C)
NOW = h.NOW
AOS = NOW + 600
LOS = AOS + 915
THEME = ["theme %d %d %d" % (h.MARK["dark"]["fg"], h.MARK["dark"]["bg"], h.MARK_SAT["dark"]), "tz %d" % h.TZ_UKRAINE_WINTER, "voice 0"]
SAT_COLOUR = "%06x" % h.MARK_SAT["dark"]


def draws(cmds, exe):
    return h.run(THEME + cmds, exe)[1]


def text_lines(log, text):
    return [x for x in log if x.startswith("text ") and h.text_of(x) == text]


# ---------------------------------------------------------------- А
def test_radar(exe, quiet=False):
    errs = []
    for az0 in (0, 90, 180, 270):
        log = draws(["sat 0 ISS %d 180" % az0, "pass 0 0 %d %d 89" % (AOS, LOS), "current 0", "now %d" % (AOS + 400),
                     "position %d 60" % ((az0 + 90) % 360), "recalculated 1", "draw radar 0 0"], exe)[0]
        w, e = text_lines(log, "W"), text_lines(log, "E")
        if len(w) != 1 or len(e) != 1:
            errs.append("радар: нема W/E")
            continue
        wx, wy = int(w[0].split(" ")[1]), int(w[0].split(" ")[2])
        ex, ey = int(e[0].split(" ")[1]), int(e[0].split(" ")[2])
        if wy != ey:
            errs.append("радар: E (y %d) і W (y %d) на різній висоті" % (ey, wy))
        circles = [[int(v) for v in x.split(" ")[1:4]] for x in log if x.startswith("draw_circle ")]
        cx, cy, r = max(circles, key=lambda c: c[2])
        if cx != 96:
            errs.append("радар: центр x %d, очікувано 96" % cx)
        # точки AOS/LOS (радіус 3) на колі не накривають підпис
        if ex <= cx + r + 3 or wx + 6 > cx - r - 3:
            errs.append("радар: E/W під точками AOS/LOS (E x %d, W x %d)" % (ex, wx))
        if ex + 5 > 151:
            errs.append("радар: E заходить на S-метр (x %d)" % ex)
        d = h.replay([x for x in log if not x.startswith("fill_rect 152 ")], sim.Display())
        ink = [(x, y) for y in range(128) for x in range(152, 160) if d.px[y * 160 + x] != sim.IT["BG"] and d.px[y * 160 + x] < sim.FIXED_BASE]
        if ink:
            errs.append("радар (az %d): заходить на S-метр: %s" % (az0, ink[:3]))
    # відлік до AOS: менше години -- великий, від години -- дрібний, і не налазить на коло
    for secs, font in ((44, "4"), (59 * 60 + 59, "4"), (3600, "1"), (9 * 3600 + 3599, "1")):   # 4 -- FONT_SIZE_3, 1 -- FONT_SIZE_1
        log = draws(["sat 0 ISS 300 -160", "pass 0 0 %d %d 74" % (NOW + secs, NOW + secs + 915), "current 0", "now %d" % NOW,
                     "position 263 -5", "recalculated 1", "draw radar 0 0"], exe)[0]
        clocks = [x for x in log if x.startswith("text 1 ") and re.fullmatch(r"\d+:\d\d(:\d\d)?", h.text_of(x))]
        if not clocks or clocks[0].split(" ")[3] != font:
            errs.append("відлік %d с: шрифт %s, очікувано %s" % (secs, clocks[0].split(" ")[3] if clocks else "-", font))
            continue
        p = clocks[0].split(" ")
        x1 = int(p[1]) + (8 if p[3] == "4" else 6) * len(h.text_of(clocks[0])) - 1
        y0, y1 = int(p[2]), int(p[2]) + (15 if p[3] == "4" else 7)
        # найлівіша точка кола радара в межах рядка
        left = min(96 - int((46 ** 2 - (y - 64) ** 2) ** 0.5) for y in range(y0, y1 + 1) if abs(y - 64) <= 46)
        if x1 >= left - 1:
            errs.append("відлік %d с налазить на коло (x до %d, коло з %d)" % (secs, x1, left))
    if not quiet:
        check(not errs, "А: радар: " + "; ".join(errs))
    return not errs


# ---------------------------------------------------------------- Б
def main_label(exe, f0, f1, idx=0):
    log = draws(["sat 0 NO-44 328 152", "pass 0 0 %d %d 36" % (AOS, LOS), "current 0", "now %d" % (AOS - 44),
                 "freq 0 %s" % f0, "freq 1 %s" % f1, "freqindex %d" % idx, "recalculated 1", "draw main 0 0"], exe)[0]
    # R148-FIX4: «Голос»/«APRS» є й у рядку клавіш -- дивимось лише підпис режиму праворуч угорі (y = 19)
    t = [h.text_of(x) for x in log if x.split(" ")[0] == "text" and x.split(" ")[2] == "19" and int(x.split(" ")[1]) > 80]
    return ("APRS" in t), ("Голос" in t)


def pure(header):
    tmp = tempfile.mkdtemp(prefix="r148f1_")
    try:
        os.makedirs(os.path.join(tmp, "functions"))
        with open(os.path.join(tmp, "functions", "satellite_ui.h"), "w", encoding="utf-8") as f:
            f.write(header)
        with open(os.path.join(tmp, "t.c"), "w", encoding="utf-8") as f:
            f.write('#include <stdio.h>\n#include "functions/satellite_ui.h"\nint main(void){const unsigned v[][2]={'
                    '{0,0},{0,145825000},{145825000,145825000},{145828000,0},{145821500,145830000},{145831000,145831000},'
                    '{145800000,145825000},{145831500,145825000},{437800000,145825000},{145990000,0}};'
                    'for(unsigned i=0;i<sizeof(v)/sizeof(v[0]);i++)printf("%d",(int)satUiVoiceSetIsAprs(v[i][0],v[i][1]));return 0;}\n')
        exe = os.path.join(tmp, "t")
        subprocess.run(["gcc", "-std=gnu11", "-w", "-DLANGUAGE_BUILD_UKRAINIAN", "-I", tmp, "-I", os.path.join(APP, "include"),
                        os.path.join(tmp, "t.c"), "-o", exe], check=True)
        return subprocess.run([exe], capture_output=True, check=True).stdout.decode()
    finally:
        shutil.rmtree(tmp, True)


def test_label(exe, header, quiet=False):
    errs = []
    got = pure(header)
    if got != "0011110000":
        errs.append("satUiVoiceSetIsAprs: %s, очікувано 0011110000" % got)
    # R148-FIX4: підпис -- режим PTT клавіш 1/2 (Богдан: «перемикання не перемикає режим»); на NO-44 клавіша 1 -- «Голос» (FM на 145,825)
    if main_label(exe, "145825000 0", "145825000 145825000") != (False, True):
        errs.append("NO-44, клавіша 1: має бути «Голос» (режим PTT)")
    if main_label(exe, "145826500 0", "145825000 145825000") != (False, True):
        errs.append("NO-44 з доплером, клавіша 1: має бути «Голос»")
    if main_label(exe, "437800000 145990000", "145825000 145825000") != (False, True):
        errs.append("ISS (голос 437,8): має бути «Голос»")
    if main_label(exe, "145800000 145990000", "145825000 145825000") != (False, True):
        errs.append("голос 145,800: має бути «Голос»")
    if main_label(exe, "145825000 0", "145825000 145825000", 1) != (True, False):
        errs.append("набір 2: «APRS»")
    if not quiet:
        check(not errs, "Б: підпис набору: " + "; ".join(errs))
    return not errs


# ---------------------------------------------------------------- В
def sat_dots(log):
    """Точки кольору супутника (fill_circle після colour з кольором супутника)."""
    out, colour = [], ""
    for x in log:
        p = x.split(" ")
        if p[0] == "colour":
            colour = p[1].lower()
        elif p[0] in ("theme", "reset"):
            colour = p[1] if p[0] == "theme" else ""
        elif p[0] == "fill_circle" and (colour == SAT_COLOUR or colour == "FG_SATELLITE_COLOUR"):
            out.append([int(v) for v in p[1:4]])
    return out


def test_pass(exe, quiet=False):
    errs = []
    base = ["sat 0 NO-44 328 152", "pass 0 0 %d %d 36" % (AOS, LOS), "numpasses 0 7", "current 0"]
    before = draws(base + ["now %d" % (AOS - 44), "recalculated 1", "draw pass 0 0"], exe)[0]
    during = draws(base + ["now %d" % (AOS + 300), "position 300 20", "recalculated 1", "draw pass 0 0"], exe)[0]
    if not text_lines(before, "10" + chr(176)):
        errs.append("нема підпису «10°» біля пунктиру")
    if sat_dots(before):
        errs.append("до AOS точки супутника на кривій бути не повинно")
    dots = sat_dots(during)
    if len(dots) != 1:
        errs.append("під час прольоту -- рівно одна точка супутника (%d)" % len(dots))
    else:
        x = dots[0][0]
        expect = 22 + (300 * 129) // 915
        if abs(x - expect) > 1 or not (50 <= dots[0][1] <= 100):
            errs.append("точка супутника не там: %s, очікувано x %d" % (dots[0], expect))
    ends = [[int(v) for v in x.split(" ")[1:4]] for x in before if x.startswith("fill_circle ")]
    if [22, 100, 2] not in ends or [151, 100, 2] not in ends:
        errs.append("нема точок AOS/LOS на кінцях кривої: %s" % ends)
    for log, name in ((before, "до AOS"), (during, "проліт")):
        for x in log:
            p = x.split(" ")
            if p[0] in ("fill_circle", "draw_line", "fast_hline") and int(p[1]) + (int(p[3]) if p[0] == "fast_hline" else 0) > 160:
                errs.append("%s: поза екраном %s" % (name, x[:40]))
    # перемальовування за часом: під час прольоту крива щосекунди (рядки 6..15), до AOS -- лише відлік
    o1, d1 = h.run(THEME + base + ["now %d" % (AOS + 300), "position 300 20", "recalculated 1", "draw pass 0 0", "now %d" % (AOS + 301), "draw pass 0 1"], exe)
    rows = [x for x in d1[-1] if x.startswith("rows ")]
    if not sat_dots(d1[-1]) or not any(x.split(" ")[1] == "6" for x in rows):
        errs.append("під час прольоту щосекунди не перемальовано криву з точкою: %s" % rows)
    o2, d2 = h.run(THEME + base + ["now %d" % (AOS - 44), "recalculated 1", "draw pass 0 0", "now %d" % (AOS - 43), "draw pass 0 1"], exe)
    rows2 = [x for x in d2[-1] if x.startswith("rows ")]
    if sat_dots(d2[-1]) or any(x.split(" ")[1] == "6" for x in rows2):
        errs.append("до AOS щосекунди має оновлюватися лише відлік: %s" % rows2)
    if not quiet:
        check(not errs, "В: проліт: " + "; ".join(errs))
    return not errs


# ---------------------------------------------------------------- Г
def test_tone(src, quiet=False):
    errs = []
    m = re.search(r"#if defined\(ENABLE_SAT_TONE_SYNC\)\n//[^\n]*\n//[^\n]*\nstatic inline void satToneNoneIfZero\(void\)\n\{\n\tif \(currentChannelData->txTone == 0U\)\n\t\{\n\t\tcurrentChannelData->txTone = CODEPLUG_CSS_TONE_NONE;\n\t\}\n\}\n#endif", src)
    if not m:
        errs.append("нема satToneNoneIfZero під ENABLE_SAT_TONE_SYNC")
    # після кожного присвоєння тону в супутниковому екрані -- зведення нуля, і все це під прапорцем
    for a in re.finditer(r"currentChannelData->txTone = (?!CODEPLUG_CSS_TONE_NONE)[^\n]*\n", src):
        nxt = src[a.end():a.end() + 120]
        if not re.match(r"(#if defined\(ENABLE_SAT_TONE_SYNC\)\n)?\t*satToneNoneIfZero\(\);\n", nxt):
            errs.append("після «%s» нема satToneNoneIfZero()" % a.group(0).strip()[:60])
    calls = [c.start() for c in re.finditer(r"\tsatToneNoneIfZero\(\);", src)]
    for c in calls:
        opened = src.rfind("#if defined(ENABLE_SAT_TONE_SYNC)", 0, c)
        closed = src.rfind("#endif", 0, c)
        if opened < 0 or closed > opened:
            errs.append("satToneNoneIfZero() поза ENABLE_SAT_TONE_SYNC")
    if len(calls) != 4:   # R148-FIX4: +1 у selectSatellite (тон з набору передачі під SATELLITE_UI_ENABLED)
        errs.append("викликів satToneNoneIfZero %d, очікувано 4" % len(calls))
    tx = rd(os.path.join(APP, "source", "user_interface", "uiTxScreen.c"))
    if "trxSetTxCSS(currentChannelData->txTone);" not in tx or "satToneNoneIfZero" in tx:
        errs.append("uiTxScreen: передача має брати тон каналу, як і раніше")
    if not quiet:
        check(not errs, "Г: субтон: " + "; ".join(errs))
    return not errs


# ---------------------------------------------------------------- Д
MUTANTS_SCREEN = [
    ('displayPrintAt(SAT_UI_RADAR_X + SAT_UI_RADAR_R + 4, SAT_UI_RADAR_Y - 4, "E"', 'displayPrintAt(SAT_UI_RADAR_X + SAT_UI_RADAR_R + 4, SAT_UI_RADAR_Y - 9, "E"', "radar"),
    ('displayPrintAt(SAT_UI_RADAR_X + SAT_UI_RADAR_R + 4, SAT_UI_RADAR_Y - 4, "E"', 'displayPrintAt(SAT_UI_RADAR_X + SAT_UI_RADAR_R + 1, SAT_UI_RADAR_Y - 4, "E"', "radar"),
    ("#define SAT_UI_RADAR_X        96", "#define SAT_UI_RADAR_X        100", "radar"),
    ("if (strlen(clock) > 5)", "if (strlen(clock) > 7)", "radar"),
    ("freqNames[nameIndex], FONT_SIZE_3), 19, freqNames[nameIndex]", "freqNames[freqSet], FONT_SIZE_3), 19, freqNames[freqSet]", "label"),
    ('snprintf(label, sizeof(label), "10%c", 176);', 'label[0] = 0;', "pass"),
    ("if ((duration != 0) && (now >= pass->satelliteAOS) && (now <= pass->satelliteLOS))", "if (duration != 0)", "pass"),
    ("\t\t\t\tsatUiPassArc(pass, now);\n", "", "pass"),
    ("displayFillCircle(SAT_UI_ARC_X + SAT_UI_ARC_W, SAT_UI_ARC_BASE_Y, 2, true);", "", "pass"),
]
MUTANTS_HEADER = [
    ("(voiceRx == aprsRx) ||", "(0) ||"),
    ("<= SAT_UI_APRS_TOLERANCE_HZ", "< 0U"),
    ("if (voiceRx == 0U)\n", "if (0)\n"),
]


def test_mutants(exe0):
    for i, (old, new, part) in enumerate(MUTANTS_SCREEN):
        if SCREEN.count(old) != 1:
            check(False, "Д: мутант %d: фрагмент знайдено %d разів" % (i, SCREEN.count(old)))
            continue
        exe = h.build(screen_source=SCREEN.replace(old, new))
        ok = {"radar": test_radar, "label": lambda e, quiet: test_label(e, HEADER, quiet), "pass": test_pass}[part](exe, quiet=True)
        check(not ok, "Д: мутант %d (%r) не впійманий" % (i, old[:50]))
    for i, (old, new) in enumerate(MUTANTS_HEADER):
        if HEADER.count(old) != 1:
            check(False, "Д: мутант заголовка %d: фрагмент знайдено %d разів" % (i, HEADER.count(old)))
            continue
        hdr = HEADER.replace(old, new)
        check(not test_label(h.build(header_source=hdr), hdr, quiet=True), "Д: мутант заголовка %d (%r) не впійманий" % (i, old))
    for i, (old, new) in enumerate((("\t\t\tsatToneNoneIfZero();\n", ""), ("txTone == 0U)\n", "txTone == 1U)\n"))):
        check(SCREEN.count(old) >= 1 and not test_tone(SCREEN.replace(old, new, 1), quiet=True), "Д: мутант тону %d не впійманий" % i)


def main():
    exe = h.build()
    test_radar(exe)
    test_label(exe, HEADER)
    test_pass(exe)
    test_tone(SCREEN)
    test_mutants(exe)
    print("test_r148fix1: перевірок %d, провалів %d" % (N[0], len(FAILS)))
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
