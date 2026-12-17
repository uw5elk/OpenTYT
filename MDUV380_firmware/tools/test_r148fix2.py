# -*- coding: utf-8 -*-
"""test_r148fix2.py -- R148-FIX2: підказка клавіш наборів і напис «Нема шляху APRS» (ENABLE_SAT_UI).

Хост: СПРАВЖНІЙ блок малювання з menuSatelliteScreen.c (стенд tools/satui_host.py).
  А  головний екран: нижній рядок «1 Голос  2 APRS» (R148-FIX3: набір 3 «CW Rx» прибрано), поточний набір на панелі, набір без частоти -- сірим;
     R148-FIX4: на кожному супутнику «1 Голос  2 APRS» (режим PTT); сіра -- лише коли в режимі нема на чому передавати
  Б  нічого не налазить: рядок клавіш нижче TX (y 93..108) і нижче «LOS за» (тепер y 109..116), у межах екрана
  В  uiTxScreen: клавіша 2 + PTT без шляху APRS -- сповіщення й сигнал помилки, лише під SATELLITE_UI_ENABLED; рядок у cp1251
  Г  мутанти
Запуск: python3 tools/test_r148fix2.py"""
import os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
APP = os.path.join(FW, "application")
sys.path.insert(0, HERE)
import satui_host as h  # noqa: E402

FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ: " + m)


def rd(p, enc="utf-8"):
    with open(p, encoding=enc) as f:
        return f.read()


SCREEN = rd(h.SCREEN_C)
TX_C = os.path.join(APP, "source", "user_interface", "uiTxScreen.c")
TX = rd(TX_C)
SATUI_UA = os.path.join(APP, "include", "user_interface", "languages", "satui_ua.h")
NOW = h.NOW
AOS = NOW + 600
LOS = AOS + 915
THEME = ["theme %d %d %d" % (h.MARK["dark"]["fg"], h.MARK["dark"]["bg"], h.MARK_SAT["dark"]), "tz %d" % h.TZ_UKRAINE_WINTER, "voice 0"]
PANEL = "183448"   # 0x18344C після RGB565
GREY = ("98a0a8", "606870")


def main_log(exe, freqs, idx, now, extra=()):
    cmds = THEME + ["sat 0 ISS 300 -160", "pass 0 0 %d %d 74" % (AOS, LOS), "current 0", "now %d" % now]
    cmds += ["freq %d %d %d" % (i, rx, tx) for i, (rx, tx) in enumerate(freqs)]
    cmds += list(extra) + ["freqindex %d" % idx, "recalculated 1", "draw main 0 0"]
    return h.run(cmds, exe)[1][0]


def key_texts(log):
    """-> [(текст, y, колір_тексту, чи_на_панелі)] для рядка клавіш (шрифт 1, y >= 110)."""
    out, colour, panel_rects = [], None, []
    for line in log:
        p = line.split(" ")
        if p[0] == "colour":
            colour = (p[1].lower(), p[2].lower())
        elif p[0] == "reset":
            colour = None
        elif p[0] == "fill_rect" and colour and colour[0] == PANEL and int(p[2]) >= 110:
            panel_rects.append((int(p[1]), int(p[2]), int(p[3]), int(p[4])))
        elif p[0] == "text" and int(p[2]) >= 110 and p[3] == "1":
            x, y = int(p[1]), int(p[2])
            on = any(rx <= x < rx + rw and ry <= y < ry + rh for rx, ry, rw, rh in panel_rects)
            out.append((h.text_of(line), x, y, colour, on))
    return out


ISS = [(437800000, 145990000), (145825000, 145825000), (145800000, 0)]   # набір 3 у кодплазі може лишитись -- екран його не показує
NO44 = [(145825000, 0), (145825000, 145825000), (0, 0)]
SO50 = [(436795000, 145850000), (0, 0), (436795000, 0)]                 # без набору APRS: пакет -- на частоту ретранслятора (R148-FIX4)
RXONLY = [(145800000, 0), (0, 0), (0, 0)]                              # передавати нема на чому: обидві клавіші сірі


def test_keys(exe, quiet=False):
    errs = []
    for idx in range(2):
        k = key_texts(main_log(exe, ISS, idx, AOS - 44))
        names = [t for t, *_ in k]
        if names != ["1 Голос", "2 APRS"]:
            errs.append("ISS, набір %d: рядок клавіш %r" % (idx + 1, names))
            continue
        on = [o for *_, o in k]
        if on != [i == idx for i in range(2)]:
            errs.append("ISS, набір %d: на панелі %r" % (idx + 1, on))
        if any(c is not None and c[0] in GREY for _t, _x, _y, c, _o in k):
            errs.append("ISS: сірим без причини (обидва набори з частотою)")
    # R148-FIX4: клавіші -- режими PTT, однакові на кожному супутнику; сіра лише та, для якої нема жодного набору з TX
    for name, freqs, grey in (("NO-44", NO44, [False, False]), ("SO-50", SO50, [False, False]), ("лише прийом", RXONLY, [True, True])):
        k = key_texts(main_log(exe, freqs, 0, AOS - 44))
        names = [t for t, *_ in k]
        if names != ["1 Голос", "2 APRS"]:
            errs.append("%s: рядок клавіш %r" % (name, names))
        elif [c is not None and c[0] in GREY for _t, _x, _y, c, _o in k] != grey:
            errs.append("%s: сірим має бути %r" % (name, grey))
    if not quiet:
        for e in errs:
            check(False, "А: " + e)
        check(True, "А: рядок клавіш")
    return not errs


def test_layout(exe, quiet=False):
    errs = []
    for now, extra in ((AOS - 44, ()), (AOS + 160, ("position 298 15",))):
        log = main_log(exe, ISS, 0, now, extra)
        keys = key_texts(log)
        if not keys:
            errs.append("рядка клавіш нема (now=%d)" % (now - AOS))
            continue
        ky = min(y for _t, _x, y, _c, _o in keys)
        for line in log:
            p = line.split(" ")
            if p[0] in ("text", "centred") and int(p[2]) < 110:
                bottom = int(p[2]) + (16 if p[3] == "4" else 8)   # шрифт 3 логується як «4», шрифти 1 і 2 -- 8 px
                if bottom > ky:
                    errs.append("«%s» (y %s..%d) налазить на рядок клавіш (y %d)" % (h.text_of(line), p[2], bottom - 1, ky))
            if p[0] == "text" and int(p[2]) >= 110 and int(p[1]) + 6 * len(h.text_of(line)) > 160:
                errs.append("«%s» виходить за край" % h.text_of(line))
        los = [x for x in log if x.startswith("centred ") and h.text_of(x).startswith("LOS")]
        if now > AOS:
            if not los or int(los[0].split(" ")[2]) < 109 or int(los[0].split(" ")[2]) + 8 > ky:
                errs.append("«LOS за» має стояти між TX (до y 108) і рядком клавіш (y %d): %r" % (ky, los))
        if any(y + 8 > 128 for _t, _x, y, _c, _o in keys):
            errs.append("рядок клавіш виходить за низ екрана")
    if not quiet:
        for e in errs:
            check(False, "Б: " + e)
        check(True, "Б: розкладка")
    return not errs


def test_tx(src, quiet=False):
    errs = []
    m = re.search(r"if \(isSatelliteAPRS && \(aprsBeaconingHasSatelliteConfiguration\(\) == false\)\)\s*\{(.*?)menuSystemPopPreviousMenu\(\);", src, re.S)
    if not m:
        errs.append("гілку «нема конфігурації APRS» не знайдено")
    else:
        body = m.group(1)
        g = re.search(r"#if defined\(SATELLITE_UI_ENABLED\)(.*?)#endif", body, re.S)
        if not g:
            errs.append("сповіщення не під SATELLITE_UI_ENABLED (типова збірка змінилась би)")
        else:
            if "uiNotificationShowShort(" not in g.group(1) or "SATUI_NO_APRS_PATH" not in g.group(1):
                errs.append("нема сповіщення SATUI_NO_APRS_PATH")
            if "MELODY_ERROR_BEEP" not in g.group(1):
                errs.append("нема сигналу помилки")
    if '#include "functions/satellite_ui.h"' not in src:
        errs.append("uiTxScreen.c не підключає satellite_ui.h")
    if not quiet:
        for e in errs:
            check(False, "В: " + e)
        raw = open(SATUI_UA, "rb").read()
        check("Нема шляху APRS".encode("cp1251") in raw, "В: рядок «Нема шляху APRS» у cp1251")
        check("Нема шляху APRS".encode("utf-8") not in raw, "В: satui_ua.h не в UTF-8")
        check(True, "В: uiTxScreen")
    return not errs


MUTANTS = [
    ("const bool current = ((satelliteFreq_t)i == currentSatelliteFreqIndex);", "const bool current = (i == 0);", test_keys),
    ("const bool empty = (currentSatelliteResults.freqs[satUiFreqSetFor(i,", "const bool empty = false && (currentSatelliteResults.freqs[satUiFreqSetFor(i,", test_keys),
    ('snprintf(buffer, sizeof(buffer), "%d %s", (i + 1), names[i]);', 'snprintf(buffer, sizeof(buffer), "%d %s", (i + 1), names[(int)menuSatelliteFreqSet()]);', test_keys),
    ("#define SAT_UI_LOS_Y          109", "#define SAT_UI_LOS_Y          116", test_layout),
    ("#define SAT_UI_KEYS_Y         118", "#define SAT_UI_KEYS_Y         104", test_layout),
]


def main():
    exe = h.build()
    test_keys(exe)
    test_layout(exe)
    test_tx(TX)
    for i, (old, new, fn) in enumerate(MUTANTS):
        if SCREEN.count(old) != 1:
            check(False, "Г: мутант %d: фрагмент знайдено %d разів" % (i, SCREEN.count(old)))
            continue
        check(not fn(h.build(screen_source=SCREEN.replace(old, new)), quiet=True), "Г: мутант %d (%r) не впійманий" % (i, old[:50]))
    for i, (old, new) in enumerate((("\t\t\t\tuiNotificationShowShort(1500, SATUI_NO_APRS_PATH, true);\n", ""),
                                    ("#if defined(SATELLITE_UI_ENABLED)\n\t\t\t\t// R148-FIX2", "#if 1\n\t\t\t\t// R148-FIX2"))):
        check(TX.count(old) == 1 and not test_tx(TX.replace(old, new), quiet=True), "Г: мутант uiTxScreen %d не впійманий" % i)
    print("test_r148fix2: перевірок %d, провалів %d" % (N[0], len(FAILS)))
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
