# -*- coding: utf-8 -*-
"""test_r148fix4.py -- R148-FIX4: «Передача APRS» на панелі головного екрана супутника і симетрична велика «O» (ENABLE_SAT_UI).

Хост: СПРАВЖНІЙ блок малювання з menuSatelliteScreen.c (стенд tools/satui_host.py, команда «draw aprstx»).
  А  під час пакета напис «Передача APRS» -- на панелі відліку (y 38..70), червоним, нічого не лишається від «до AOS» / Az El;
     назва супутника (y 19..34) і частоти не зачеплені; на дисплей іде вся панель (рядки 4..8)
  Б  aprs.c: з екрана супутника під SATELLITE_UI_ENABLED -- menuSatelliteAprsTxLabel() замість стокового «APRS Tx» на y = 32;
     заголовок підключено лише з ENABLE_SAT_UI (типова збірка без змін); рядок у cp1251
  В  шрифт 8x16 української збірки: «O» дзеркально симетрична й не схожа на «D»; font_data.py (передпоказ CPS) збігається
  Д  клавіші 1/2 -- режим PTT на БУДЬ-ЯКОМУ супутнику (Богдан: «працює або APRS або FM, перемикання не перемикає режим»):
     satUiFreqSetFor() бере частоти з набору режиму або, якщо в ньому нема TX, з другого; екран: підпис = режим, RX/TX -- з цього набору;
     прошивка: частоти, тон (і SK2-тон в uiTxScreen) -- з SAT_FREQ_SET, пакет -- лише в режимі 2; без нового екрана все як було
  Г  мутанти
Запуск: python3 tools/test_r148fix4.py"""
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
APRS_C = rd(os.path.join(APP, "source", "functions", "aprs.c"))
SATUI_UA = os.path.join(APP, "include", "user_interface", "languages", "satui_ua.h")
CHARSET = os.path.join(APP, "include", "hardware", "HX8353E_charset_UA.h")
NOW = h.NOW
THEME = ["theme %d %d %d" % (h.MARK["dark"]["fg"], h.MARK["dark"]["bg"], h.MARK_SAT["dark"]), "tz %d" % h.TZ_UKRAINE_WINTER, "voice 0"]
PANEL = "183448"
LABEL = "Передача APRS"


def tx_log(exe, during):
    aos = (NOW + 600) if during else (NOW + 12 * 3600 + 250)
    cmds = THEME + ["sat 0 NO-44 328 152", "pass 0 0 %d %d 41" % (aos, aos + 915), "current 0", "freq 0 145825000 145825000",
                    "freq 1 145824880 145825120", "freqindex 1", "now %d" % ((aos + 300) if during else NOW)]
    if during:
        cmds += ["position 354 26", "visible 1"]
    return h.run(cmds + ["recalculated 1", "draw aprstx 0 0"], exe)[1][0]


def label_part(log):
    """Рядки журналу після повного малювання головного екрана (render) -- те, що малює menuSatelliteAprsTxLabel()."""
    idx = [i for i, x in enumerate(log) if x == "render"]
    return log[idx[0] + 1:] if idx else []


def test_label(exe, quiet=False):
    errs = []
    for during in (False, True):
        log = tx_log(exe, during)
        part = label_part(log)
        colour, panel, texts, rows = None, [], [], []
        for line in part:
            p = line.split(" ")
            if p[0] == "colour":
                colour = (p[1].lower(), p[2].lower())
            elif p[0] == "fill_rect" and colour and colour[0] == PANEL:
                panel.append(tuple(int(v) for v in p[1:5]))
            elif p[0] in ("text", "centred"):
                texts.append((h.text_of(line), int(p[2]), p[3], colour))
            elif p[0] == "rows":
                rows.append((int(p[1]), int(p[2])))
        if (0, 38, 160, 33) not in panel:
            errs.append("А: під час пакета (%s) панель 0,38,160x33 не залита: %r" % (during, panel))
        if [t[0] for t in texts] != [LABEL]:
            errs.append("А: під час пакета (%s) малюється не лише «%s»: %r" % (during, LABEL, texts))
        else:
            t, y, font, c = texts[0]
            if not (38 <= y and y + 16 <= 71) or font != "4":
                errs.append("А: «%s» не на панелі (y=%d, шрифт %s)" % (LABEL, y, font))
            if not c or c[0] in ("f8fcf8", "ffffff") or c[0] == PANEL:
                errs.append("А: «%s» не виділено кольором: %r" % (LABEL, c))
        if rows != [(4, 9)]:
            errs.append("А: на дисплей іде не вся панель (рядки 4..8): %r" % rows)
        # повний головний екран перед пакетом має назву й частоти -- напис їх не чіпає (нічого поза y 38..70)
        for line in part:
            p = line.split(" ")
            if p[0] == "fill_rect" and not (int(p[2]) >= 38 and int(p[2]) + int(p[4]) <= 71):
                errs.append("А: напис зачіпає щось поза панеллю: %s" % line)
    if not quiet:
        for e in errs:
            check(False, e)
        check(True, "А")
    return not errs


def test_aprs(src, quiet=False):
    errs = []
    m = re.search(r"#if defined\(SATELLITE_UI_ENABLED\)\n(.*?)#endif\n", src[src.find("R21 З6"):], re.S)
    if not m or "if (fromSatScreen)" not in m.group(1) or "menuSatelliteAprsTxLabel();" not in m.group(1):
        errs.append("Б: aprs.c -- з екрана супутника не кличе menuSatelliteAprsTxLabel() під SATELLITE_UI_ENABLED")
    else:
        rest = src[src.find("R21 З6"):][m.end():]
        if not rest.lstrip().startswith("{") or "DISPLAY_SIZE_Y / 4" not in rest[:800]:
            errs.append("Б: стоковий шлях («APRS Tx» на y = 32) має лишитися гілкою else для інших збірок")
    inc = re.search(r"#if defined\(ENABLE_SAT_UI\)\n#include \"functions/satellite_ui.h\"", src)
    if not inc:
        errs.append("Б: satellite_ui.h у aprs.c не під ENABLE_SAT_UI (типова збірка мусить лишитись байт-у-байт)")
    hdr = rd(os.path.join(APP, "include", "functions", "satellite_ui.h"))
    if not re.search(r"#if defined\(SATELLITE_UI_ENABLED\)\n(?://[^\n]*\n)*void menuSatelliteAprsTxLabel\(void\);", hdr):
        errs.append("Б: прототип menuSatelliteAprsTxLabel() не під SATELLITE_UI_ENABLED")
    ua = rd(SATUI_UA, "cp1251")
    if '#define SATUI_APRS_TX       "%s"' % LABEL not in ua or '#define SATUI_APRS_TX       "APRS Tx"' not in ua:
        errs.append("Б: SATUI_APRS_TX у satui_ua.h (cp1251) немає в обох гілках мови")
    if not quiet:
        for e in errs:
            check(False, e)
        check(True, "Б")
    return not errs


def glyph(text, code):
    m = re.search(r"const\s+uint8_t\s+font_8x16\s*\[\s*\]\s*=\s*\{(.*?)\n\};", text, re.S)
    for line in m.group(1).splitlines():
        if re.search(r"//\s*\[\s*%d\]" % code, line):
            b = [int(x, 16) for x in re.findall(r"0x([0-9A-Fa-f]{2})", line.split("//")[0])]
            return [[(b[x + (8 if y >= 8 else 0)] >> (y % 8)) & 1 for x in range(8)] for y in range(16)]
    return None


def test_font(text, quiet=False):
    errs = []
    o, d = glyph(text, 79), glyph(text, 68)
    if not o or not d:
        errs.append("В: гліфи O/D не знайдено")
    else:
        if any(row[:7] != row[:7][::-1] for row in o):
            errs.append("В: велика «O» (8x16) не симетрична:\n" + "\n".join("".join("#" if v else "." for v in r) for r in o))
        diff = sum(o[y][x] != d[y][x] for y in range(16) for x in range(8))
        if diff < 6:
            errs.append("В: «O» майже не відрізняється від «D» (%d пікселів)" % diff)
        if any(o[y][x] for y in (0, 1, 13, 14, 15) for x in range(8)) or any(row[7] for row in o):
            errs.append("В: «O» вийшла за звичні межі великих літер (рядки 2..12, стовпці 0..6)")
    if not quiet:
        out = os_run([sys.executable, os.path.join(HERE, "font_gen.py"), "--check"])
        if out != 0:
            errs.append("В: tools/font_data.py застарів (python3 tools/font_gen.py)")
        for e in errs:
            check(False, e)
        check(True, "В")
    return not errs


def os_run(cmd):
    import subprocess
    return subprocess.run(cmd, capture_output=True).returncode


# ---------------------------------------------------------------- Д
CASES = [   # (режим, голос RX, голос TX, APRS RX, APRS TX) -> набір
    ((0, 437800000, 145990000, 145825000, 145825000), 0), ((1, 437800000, 145990000, 145825000, 145825000), 1),   # ISS
    ((0, 145825000, 0, 145825000, 145825000), 1), ((1, 145825000, 0, 145825000, 145825000), 1),                   # NO-44: голос -- на 145,825
    ((0, 436795000, 145850000, 0, 0), 0), ((1, 436795000, 145850000, 0, 0), 0),                                   # SO-50: пакет -- на ретранслятор
    ((0, 145800000, 0, 0, 0), 0), ((1, 145800000, 0, 0, 0), 0),                                                   # лише прийом
    ((0, 0, 0, 145825000, 0), 1), ((2, 1, 1, 1, 1), 2),
]


def pure_sets(header):
    import tempfile, shutil, subprocess
    tmp = tempfile.mkdtemp(prefix="r148f4_")
    try:
        os.makedirs(os.path.join(tmp, "functions"))
        with open(os.path.join(tmp, "functions", "satellite_ui.h"), "w", encoding="utf-8") as f:
            f.write(header)
        body = "".join('printf("%%d", satUiFreqSetFor(%d, %uU, %uU, %uU, %uU));' % c for c, _ in CASES)
        with open(os.path.join(tmp, "t.c"), "w", encoding="utf-8") as f:
            f.write('#include <stdio.h>\n#include "functions/satellite_ui.h"\nint main(void){%s return 0;}\n' % body)
        exe = os.path.join(tmp, "t")
        subprocess.run(["gcc", "-std=gnu11", "-w", "-DLANGUAGE_BUILD_UKRAINIAN", "-I", tmp, "-I", os.path.join(APP, "include"),
                        os.path.join(tmp, "t.c"), "-o", exe], check=True)
        return subprocess.run([exe], capture_output=True, check=True).stdout.decode()
    finally:
        shutil.rmtree(tmp, True)


def mode_screen(exe, freqs, idx):
    aos = NOW + 600
    cmds = THEME + ["sat 0 SAT 328 152", "pass 0 0 %d %d 41" % (aos, aos + 915), "current 0", "now %d" % (aos - 44)]
    cmds += ["freq %d %d %d" % (i, rx, tx) for i, (rx, tx) in enumerate(freqs)] + ["freqindex %d" % idx, "recalculated 1", "draw main 0 0"]
    log = h.run(cmds, exe)[1][0]
    label = [h.text_of(x) for x in log if x.split(" ")[0] == "text" and x.split(" ")[2] == "19" and int(x.split(" ")[1]) > 80]
    rx = [h.text_of(x) for x in log if x.split(" ")[0] == "text" and x.split(" ")[2] == "73" and x.split(" ")[1] == "36"]
    tx = [h.text_of(x) for x in log if x.split(" ")[0] == "text" and x.split(" ")[2] == "93" and x.split(" ")[1] == "36"]
    return label, rx, tx


def test_modes(exe, header, screen, quiet=False):
    errs = []
    want = "".join(str(v) for _c, v in CASES)
    got = pure_sets(header)
    if got != want:
        errs.append("Д: satUiFreqSetFor: %s, очікувано %s" % (got, want))
    no44 = [(145825000, 0), (145825000, 145825000)]
    so50 = [(436795000, 145850000), (0, 0)]
    iss = [(437800000, 145990000), (145825000, 145825000)]
    for name, freqs, idx, exp in (("NO-44 клавіша 1", no44, 0, (["Голос"], ["145.82500"], ["145.82500"])),
                                  ("NO-44 клавіша 2", no44, 1, (["APRS"], ["145.82500"], ["145.82500"])),
                                  ("SO-50 клавіша 2", so50, 1, (["APRS"], ["436.79500"], ["145.85000"])),
                                  ("ISS клавіша 1", iss, 0, (["Голос"], ["437.80000"], ["145.99000"])),
                                  ("ISS клавіша 2", iss, 1, (["APRS"], ["145.82500"], ["145.82500"]))):
        got = mode_screen(exe, freqs, idx)
        if got != exp:
            errs.append("Д: %s: підпис/RX/TX %r, очікувано %r" % (name, got, exp))
    # прошивка поза блоком малювання
    if not re.search(r"#if defined\(SATELLITE_UI_ENABLED\)\n#define SAT_FREQ_SET \(\(satelliteFreq_t\)menuSatelliteFreqSet\(\)\)[^\n]*\n#else\n#define SAT_FREQ_SET currentSatelliteFreqIndex\n#endif", screen):
        errs.append("Д: SAT_FREQ_SET не визначено (з новим екраном -- набір режиму, без нього -- currentSatelliteFreqIndex)")
    calc = screen[screen.index("static void calculateActiveSatelliteData"):]
    calc = calc[:calc.index("trxSetFrequency")]
    if "freqs[SAT_FREQ_SET].rxFreq" not in calc or "freqs[SAT_FREQ_SET].txFreq" not in calc or "satelliteTxToneFor(currentActiveSatellite, SAT_FREQ_SET)" not in calc:
        errs.append("Д: calculateActiveSatelliteData бере частоти/тон не з SAT_FREQ_SET")
    tx = rd(os.path.join(APP, "source", "user_interface", "uiTxScreen.c"))
    if tx.count("freqs[SAT_TX_FREQ_SET].armCTCSS") != 3 or "freqs[currentSatelliteFreqIndex].armCTCSS" in tx:
        errs.append("Д: uiTxScreen: тон SK2 не з набору передачі")
    if "isSatelliteAPRS = (isSatelliteScreen && (currentSatelliteFreqIndex == SATELLITE_APRS_FREQ));" not in tx:
        errs.append("Д: uiTxScreen: пакет має йти рівно в режимі клавіші 2")
    if not quiet:
        for e in errs:
            check(False, e)
        check(True, "Д")
    return not errs


SCREEN_MUTANTS = [
    ("\tsatUiPanel(0, 38, DISPLAY_SIZE_X, 33);\n\tsatUiAccent(SAT_UI_RED, true);", "\tsatUiPanel(0, 32, DISPLAY_SIZE_X, 16);\n\tsatUiAccent(SAT_UI_RED, true);"),
    ("\tdisplayPrintCentered(47, SATUI_APRS_TX, FONT_SIZE_3);", "\tdisplayPrintCentered(32, SATUI_APRS_TX, FONT_SIZE_3);"),
    ("\tsatUiAccent(SAT_UI_RED, true);\n\tdisplayPrintCentered(47", "\tdisplayPrintCentered(47"),
    ("\tsatUiPush(4, 9);    // рядки 4..8", "\tsatUiPush(4, 5);    // рядки 4..8"),
]
OLD_O = "0xF8, 0xFC, 0x0C, 0x0C, 0x0C, 0xF8, 0xF0, 0x00, 0x0F, 0x1F, 0x18, 0x18, 0x18, 0x1F, 0x07, 0x00, // [ 79] 'O'"


def main():
    exe = h.build()
    test_label(exe)
    test_aprs(APRS_C)
    charset = rd(CHARSET)
    test_font(charset)
    for i, (old, new) in enumerate(SCREEN_MUTANTS):
        if SCREEN.count(old) != 1:
            check(False, "Г: мутант %d: фрагмент знайдено %d разів" % (i, SCREEN.count(old)))
            continue
        check(not test_label(h.build(screen_source=SCREEN.replace(old, new)), quiet=True), "Г: мутант %d (%r) не впійманий" % (i, old[:50]))
    for i, (old, new) in enumerate((("\t\t\t\tmenuSatelliteAprsTxLabel();\n", ""),
                                    ("#if defined(SATELLITE_UI_ENABLED)\n\t\t\t/* R148-FIX4", "#if 0\n\t\t\t/* R148-FIX4"),
                                    ("#if defined(ENABLE_SAT_UI)\n#include \"functions/satellite_ui.h\"", "#include \"functions/satellite_ui.h\""))):
        check(APRS_C.count(old) == 1 and not test_aprs(APRS_C.replace(old, new), quiet=True), "Г: мутант aprs.c %d не впійманий" % i)
    hdr = rd(os.path.join(APP, "include", "functions", "satellite_ui.h"))
    test_modes(exe, hdr, SCREEN)
    for i, (old, new) in enumerate((("\tif (tx[mode] != 0U)\n\t{\n\t\treturn mode;\n\t}\n", "\treturn mode;\n"),
                                    ("\tif (tx[1 - mode] != 0U)", "\tif (0)"))):
        check(hdr.count(old) == 1 and not test_modes(exe, hdr.replace(old, new), SCREEN, quiet=True), "Г: мутант satUiFreqSetFor %d не впійманий" % i)
    for i, (old, new) in enumerate((("satUiFrequency(73, \"RX\", currentSatelliteResults.freqs[freqSet].rxFreq);", "satUiFrequency(73, \"RX\", currentSatelliteResults.freqs[currentSatelliteFreqIndex].rxFreq);"),
                                    ("\tconst satelliteFreq_t nameIndex = currentSatelliteFreqIndex;", "\tconst satelliteFreq_t nameIndex = (satelliteFreq_t)menuSatelliteFreqSet();"))):
        check(SCREEN.count(old) == 1 and not test_modes(h.build(screen_source=SCREEN.replace(old, new)), hdr, SCREEN, quiet=True), "Г: мутант екрана (режим) %d не впійманий" % i)
    new_o = re.search(r"0x[0-9A-F, x]+// \[ 79\] 'O' R148-FIX4", charset)
    check(new_o is not None and not test_font(charset.replace(new_o.group(0), OLD_O), quiet=True), "Г: стара «O» не впіймана")
    print("test_r148fix4: перевірок %d, провалів %d" % (N[0], len(FAILS)))
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
