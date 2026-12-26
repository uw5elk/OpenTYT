#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R133-CHANLOC (хост, без заліза й без Tk): координати каналу сховано в «Деталях каналу» (українська збірка) і в CPS; байти запису не змінюються.
  1  таблиця видимих пунктів: у UA нема трьох пунктів, решта в порядку enum і зі значеннями enum; позиція<->пункт взаємно однозначні; без UA таблиці нема;
  2  листання вгору/вниз (справжній код із handleEvent) -- по колу без пропусків і дублікатів;
  3  відмальовка (справжні chDetailsMenuOffset() і menuGetMenuOffset()): на екрані нема схованих, виділений пункт на середньому рядку;
  4  швидка клавіша (справжня гілка з handleEvent): на видимий пункт -- той самий номер; на сховану координату -- перший пункт, її дія не виконується;
  5  не-UA: у препроцесованому menuChannelDetails.c нема коду R133, стокові виклики меню на місці (без історії git);
  6  CPS: у формі каналу нема Latitude/Longitude/Use Location; правка кожного поля форми й копія каналу не міняють байтів координат і прапорця;
  7  мутанти: кожна перевірка ловить зламаний варіант.
Запуск: python3 tools/test_r133chanloc.py"""
import ast
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import check_menu_tables as cmt  # noqa: E402
import cps_csv as cc             # noqa: E402
import table_edit as te          # noqa: E402
import test_cps_edit as tce      # noqa: E402

APP = os.path.join(FW, "application")
REL = "application/source/user_interface/menuChannelDetails.c"
HIDDEN = ["CH_DETAILS_USE_LOCATION", "CH_DETAILS_LOCATION_LAT", "CH_DETAILS_LOCATION_LON"]
FORM_HIDDEN = ["Latitude", "Longitude", "Use Location"]
FAILS = []
N = [0]
DP = ","


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ: " + m)


def rd(p):
    with open(p, encoding="utf-8") as f:
        return f.read()


def braces(text, start):
    """Фрагмент від start до дужки, що закриває перший блок «{ ... }» після start."""
    i = text.index("{", start)
    d = 0
    for j in range(i, len(text)):
        d += {"{": 1, "}": -1}.get(text[j], 0)
        if d == 0:
            return text[start:j + 1]
    raise ValueError("незакритий блок")


def pieces(src):
    """Справжні фрагменти menuChannelDetails.c."""
    enum = src[src.index("enum\n{\n\tCH_DETAILS_NAME"):]
    enum = enum[:enum.index("};") + 2]
    a = src.index("#if defined(LANGUAGE_BUILD_UKRAINIAN)\n/* R133-CHANLOC")
    b = src.index("menuStatus_t menuChannelDetails(uiEvent_t *ev, bool isFirstRun)")
    table = src[a:b]
    draw = re.search(r"#if defined\(CH_DETAILS_HIDE_LOCATION\)\n\t+mNum = .*?#endif\n", src, re.S).group(0)
    steps = re.findall(r"#if defined\(CH_DETAILS_HIDE_LOCATION\)\n\t+menuDataGlobal\.currentItemIndex = chDetailsNeighbour.*?#endif\n", src, re.S)
    q0 = src.index("else if ((QUICKKEY_TYPE(ev->function) == QUICKKEY_MENU)")
    q1 = src.index("if ((QUICKKEY_FUNCTIONID(ev->function) != 0)", q0)
    return enum, table, draw, steps, src[q0:q1]


def harness(src):
    enum, table, draw, steps, quick = pieces(src)
    sysc = rd(os.path.join(APP, "source", "user_interface", "menuSystem.c"))
    sysh = rd(os.path.join(APP, "include", "user_interface", "menuSystem.h"))
    offset = braces(sysc, sysc.index("int menuGetMenuOffset(int maxMenuItems, int loopOffset)"))
    macros = "\n".join(l for l in sysh.splitlines() if re.match(r"#define (QUICKKEY_|MENU_OFFSET_|MENU_(START|END)_ITERATION)", l))
    return r"""
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#define MENU_MAX_DISPLAYED_ENTRIES ENTRIES
""" + macros + r"""
static struct { int32_t currentItemIndex; } menuDataGlobal;
typedef struct { uint16_t function; } uiEvent_t;
static void updateScreen(bool a, bool b) { (void)a; (void)b; }
""" + offset + "\n" + enum + "\n" + table + r"""
static int drawn(int i)
{
	int mNum = 0;
""" + draw + r"""
	return mNum;
}
static void down(void)
{
""" + steps[0] + r"""}
static void up(void)
{
""" + steps[1] + r"""}
static int tail;
static void quickKey(uiEvent_t *ev)
{
	if (0) { }
	""" + quick + r"""
	tail = 1;
}
int main(void)
{
	printf("total %d\n", (int)NUM_CH_DETAILS_ITEMS);
#if defined(CH_DETAILS_HIDE_LOCATION)
	for (int p = 0; p < CH_DETAILS_NUM_VISIBLE; p++) printf("vis %d %d %d\n", p, chDetailsItemAt(p), chDetailsItemPosition(chDetailsItemAt(p)));
#endif
	for (int e = 0; e < NUM_CH_DETAILS_ITEMS; e++)
	{
		int shown = 1;
#if defined(CH_DETAILS_HIDE_LOCATION)
		shown = (chDetailsItemPosition(e) >= 0);
#endif
		menuDataGlobal.currentItemIndex = 7;
		uiEvent_t ev = { QUICKKEY_MENUVALUE(3, e, 1) };
		tail = 0;
		quickKey(&ev);
		printf("quick %d %d %d\n", e, (int)menuDataGlobal.currentItemIndex, tail);
		if (!shown) continue;
		menuDataGlobal.currentItemIndex = e; down(); printf("down %d %d\n", e, (int)menuDataGlobal.currentItemIndex);
		menuDataGlobal.currentItemIndex = e; up(); printf("up %d %d\n", e, (int)menuDataGlobal.currentItemIndex);
		menuDataGlobal.currentItemIndex = e;
		for (int i = MENU_START_ITERATION_VALUE; i <= MENU_END_ITERATION_VALUE; i++) printf("row %d %d %d\n", e, i, drawn(i));
		printf("kept %d %d\n", e, (int)menuDataGlobal.currentItemIndex);
	}
	return 0;
}
"""


def run(src, defs, entries):
    with tempfile.TemporaryDirectory() as d:
        c, exe = os.path.join(d, "h.c"), os.path.join(d, "h")
        with open(c, "w", encoding="utf-8") as f:
            f.write(harness(src))
        r = subprocess.run(["gcc", "-std=gnu11", "-w", "-DENTRIES=%d" % entries, "-o", exe, c] + defs, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError("хост-збірка: " + r.stderr[:600])
        out = subprocess.run([exe], capture_output=True, text=True, check=True).stdout
    rows = {}
    for line in out.split("\n"):
        if line:
            k, *v = line.split()
            rows.setdefault(k, []).append(tuple(map(int, v)))
    return rows


def enum_names(src, defs):
    r = subprocess.run(["gcc", "-E", "-P", "-xc", "-"] + defs, input=pieces(src)[0], capture_output=True, text=True, check=True)
    return re.findall(r"\b(CH_DETAILS_\w+|NUM_CH_DETAILS_ITEMS)\b", r.stdout)[:-1]


def firmware_problems(src, defs, entries=5):
    """Список порушень поведінки для української конфігурації (порожній -- усе гаразд)."""
    bad = []
    names = enum_names(src, defs)
    hid = [names.index(h) for h in HIDDEN]
    want = [e for e in range(len(names)) if e not in hid]
    r = run(src, defs, entries)
    n = len(want)
    if r["total"][0][0] != len(names):
        bad.append("кількість пунктів enum")
    vis = r.get("vis", [])
    if [v[1] for v in vis] != want:
        bad.append("видимі пункти не «enum без трьох координат»")
    if [v[2] for v in vis] != list(range(len(vis))):
        bad.append("позиція<->пункт не взаємно однозначні")
    for e, cur, tail in r["quick"]:
        if (e in want) and not (cur == e and tail == 1):
            bad.append("швидка клавіша на видимий пункт %d веде на %d" % (e, cur))
        if (e in hid) and not (cur == want[0] and tail == 0):
            bad.append("швидка клавіша на сховану %d: пункт %d, дія %s" % (e, cur, "виконується" if tail else "ні"))
    for e, to in r["down"]:
        if e in want and to != want[(want.index(e) + 1) % n]:
            bad.append("вниз із %d -> %d" % (e, to))
    for e, to in r["up"]:
        if e in want and to != want[(want.index(e) - 1) % n]:
            bad.append("вгору з %d -> %d" % (e, to))
    for e, i, item in r["row"]:
        if e in want and (item in hid or (item >= 0 and item != want[(want.index(e) + i) % n])):
            bad.append("рядок %d при виділеному %d показує %d" % (i, e, item))
    if any(a != b for a, b in r["kept"]):
        bad.append("відмальовка не повернула currentItemIndex")
    return bad


def test_firmware(src):
    ua = ["-DLANGUAGE_BUILD_UKRAINIAN"]
    for extra in ([], ["-DENABLE_AES"], ["-DENABLE_ROAM_RETRY"], ["-DENABLE_AES", "-DENABLE_ROAM_RETRY"]):
        for entries in (3, 5, 7):
            bad = firmware_problems(src, ua + extra, entries)
            check(not bad, "UA %s, %d рядків: %s" % (" ".join(extra), entries, "; ".join(bad[:3])))
    names = enum_names(src, ua + ["-DENABLE_AES", "-DENABLE_ROAM_RETRY"])
    check([names.index(h) for h in HIDDEN] == [4, 5, 6] and names.index("CH_DETAILS_DMRID") == 7 and names.index("CH_DETAILS_ROAM_LIST") == len(names) - 1,
          "номери пунктів enum не зсунуто")
    check(len(names) <= 32, "номер пункту вміщається в 5 бітів швидкої клавіші")
    check(re.search(r"static const uint8_t chDetailsVisibleItems\[\]", src) is not None, "таблиця const (флеш), без .bss/CCM")


def non_ua_problems(src):
    """Без історії git (CI клонує лише останній коміт): у не-UA після препроцесора нема нічого нового, а стокові виклики на місці."""
    incs, cfgs = cmt.load_configs(FW)
    bad, done = [], 0
    for name, defs in cfgs:
        if any("LANGUAGE_BUILD_UKRAINIAN" in d for d in defs):
            continue
        p = subprocess.run(["gcc", "-E", "-P", "-std=gnu11", "-w"] + incs + defs + ["-xc", "-"], cwd=FW, input=src, capture_output=True, text=True)
        if p.returncode != 0:
            bad.append("%s: препроцесор: %s" % (name, p.stderr[:200]))
            continue
        done += 1
        if re.search(r"chDetails(VisibleItems|ItemAt|ItemPosition|MenuOffset|Neighbour)", p.stdout):
            bad.append("%s: у не-UA є код R133" % name)
        for call in ("menuGetMenuOffset(NUM_CH_DETAILS_ITEMS, i)", "menuSystemMenuIncrement(&menuDataGlobal.currentItemIndex, NUM_CH_DETAILS_ITEMS)",
                     "menuSystemMenuDecrement(&menuDataGlobal.currentItemIndex, NUM_CH_DETAILS_ITEMS)"):
            if call not in p.stdout:
                bad.append("%s: нема стокового виклику %s" % (name, call))
    if done == 0:
        bad.append("нема жодної не-UA конфігурації")
    return bad


def test_non_ua(src):
    bad = non_ua_problems(src)
    check(not bad, "не-UA: меню каналу стокове: %s" % "; ".join(bad[:3]))
    old = "#if defined(LANGUAGE_BUILD_UKRAINIAN)\n/* R133-CHANLOC"
    check(old in src and bool(non_ua_problems(src.replace(old, "#if 1\n/* R133-CHANLOC"))), "мутант «сховано й у не-UA» ловиться")


def form_columns(src):
    node = [n for n in ast.parse(src).body if isinstance(n, ast.Assign) and getattr(n.targets[0], "id", "") == "GROUPS"][0].value
    out = []
    for group in node.elts:
        for f in group.elts[1].elts:
            c = f.elts[0]
            out.append(c.value if isinstance(c, ast.Constant) else te.AES_KEY_COLUMN)
    return out


def loc_bytes(img, n):
    r = img.channel_rec(n)
    return (r[26], r[28], r[29], r[30], r[31], r[36], r[cc.O_FLAG1L] & cc.FL_USELOC)


# значення по одному на кожне поле форми (крім посилань, які беруться з образу, і ключа AES, що пишеться окремою функцією)
EDITS = {1: {"Channel Name": "Нова", "Rx Frequency": "433,5", "Tx Frequency": "433,5", "Colour Code": "7", "Timeslot": "1", "Contact": "None",
             "TG List": "None", "DMR ID": "None", "TS1_TA_Tx": "Off", "TS2_TA_Tx ID": "Off", "Power": "Master", "Rx Only": "Yes", "Zone Skip": "Yes",
             "All Skip": "Yes", "TOT": "Off", "VOX": "Yes", "No Beep": "Yes", "No Eco": "Yes", "RoamList": "2", "APRS": "None", "Channel Type": "Analogue"},
         2: {"Bandwidth (kHz)": "12,5", "RX Tone": "67,0", "TX Tone": "D023N", "Squelch": "Master", "Channel Type": "Digital"},
         3: {"DG-ID TX": "12", "DG-ID RX": "34", "YSF Voice": "VW", "AMS": "No", "GM": "Yes", "TX Tone": "88,5", "Channel Type": "Digital"}}   # YSF (2026-12-26): канал 3 -- YSF


def cps_problems(edit=te.channel_edit):
    bad = []
    doc, _s, _d = tce.fixture_doc()
    for n, loc in ((1, (0x62, 0x10, 0x19, 0x4D, 0x8F, 0x0F, True)), (2, (0x0F, 0x27, 0x90, 0x0F, 0x27, 0xC8, True))):   # друге -- південь/захід і найбільша дробова частина
        rec = bytearray(doc.image.channel_rec(n))
        for off, v in zip((26, 28, 29, 30, 31, 36), loc[:6]):
            rec[off] = v
        rec[cc.O_FLAG1L] |= cc.FL_USELOC
        doc.image.set_channel_rec(n, bytes(rec))
    rec = bytearray(doc.image.channel_rec(3))          # YSF: канал 3 -- YSF з координатами (поля YSF ділять байти з полями DMR)
    for off, v in zip((26, 28, 29, 30, 31, 36), (0x31, 0x22, 0x10, 0x18, 0x05, 0x44)):
        rec[off] = v
    rec[cc.O_FLAG1L] |= cc.FL_USELOC | cc.FL_YSF
    doc.image.set_channel_rec(3, bytes(rec))
    for n, edits in EDITS.items():
        before = loc_bytes(doc.image, n)
        for col, text in edits.items():
            res = edit(doc.image, n, {col: text}, DP)
            if loc_bytes(res.image, n) != before:
                bad.append("канал %d, поле «%s»: координати змінено" % (n, col))
        res = te.channel_duplicate(doc.image, n, "Копія %d" % n, DP)
        new = [k for k, _r in res.image.channels() if k not in [k2 for k2, _r2 in doc.image.channels()]]
        if len(new) != 1 or loc_bytes(res.image, new[0]) != before or loc_bytes(res.image, n) != before:
            bad.append("копія каналу %d: координати не ті" % n)
    return bad


def test_cps(panel):
    cols = form_columns(panel)
    check(not [c for c in FORM_HIDDEN if c in cols], "CPS: у формі каналу нема широти, довготи й «Використовувати позицію»")
    check("APRS" in cols and "APRS і позиція" not in panel and '("APRS", [("APRS"' in panel, "CPS: група зветься «APRS», «Конфіг APRS» лишився")
    used = set()
    for edits in EDITS.values():
        used |= set(edits)
    miss = [c for c in cols if c not in used and c not in (te.AES_KEY_COLUMN, "Channel Number")]
    check(not miss, "CPS: кожне поле форми перевірено правкою (пропущені: %s)" % miss)
    bad = cps_problems()
    check(not bad, "CPS: правки не чіпають байтів координат: %s" % "; ".join(bad[:3]))
    check(all(c in [x["name"] for x in cc.CH_COLUMNS] for c in FORM_HIDDEN), "CSV: колонки Latitude/Longitude/Use Location лишились")


def test_mutants(src, panel):
    defs = ["-DLANGUAGE_BUILD_UKRAINIAN", "-DENABLE_AES", "-DENABLE_ROAM_RETRY"]

    def mutant(name, old, new):
        check(old in src, "мутант «%s»: фрагмент знайдено" % name)
        check(bool(firmware_problems(src.replace(old, new, 1), defs)), "мутант «%s» ловиться" % name)

    mutant("сховані знову видимі", "\tCH_DETAILS_MODE,\n\tCH_DETAILS_DMRID,", "\tCH_DETAILS_MODE,\n\tCH_DETAILS_USE_LOCATION,\n\tCH_DETAILS_LOCATION_LAT,\n"
           "\tCH_DETAILS_LOCATION_LON,\n\tCH_DETAILS_DMRID,")
    mutant("номери решти зсунуто", "\t\t\tmenuDataGlobal.currentItemIndex = QUICKKEY_ENTRYID(ev->function);",
           "\t\t\tmenuDataGlobal.currentItemIndex = chDetailsItemAt(QUICKKEY_ENTRYID(ev->function));")
    mutant("клавіша на сховане без перевірки", "if (chDetailsItemPosition((int)QUICKKEY_ENTRYID(ev->function)) < 0)", "if (0)")
    mutant("дія клавіші на сховане виконується", "\t\t\t\tupdateScreen(false, true);\n\t\t\t\treturn;\n", "\t\t\t\tupdateScreen(false, true);\n")
    check(bool(cps_problems(lambda img, n, ch, dp: te.channel_edit(img, n, dict(ch, Latitude="0", Longitude="0"), dp))),
          "мутант «CPS переписує широту й довготу нулями» ловиться")
    check(bool(cps_problems(lambda img, n, ch, dp: te.channel_edit(img, n, dict(ch, **{"Use Location": "No"}), dp))),
          "мутант «прапорець позиції прибрано з запису» ловиться")
    old = '("APRS", [("APRS", "Конфіг APRS", "ref:aprs")]),'
    mut = panel.replace(old, '("APRS", [("APRS", "Конфіг APRS", "ref:aprs"), ("Latitude", "Широта, °", "entry")]),')
    check(mut != panel and "Latitude" in form_columns(mut), "мутант «поле повернулось у форму» ловиться")


def main():
    src = rd(os.path.join(FW, REL))
    panel = rd(os.path.join(HERE, "cps_ui", "p_channels.py"))
    test_firmware(src)
    test_non_ua(src)
    test_cps(panel)
    test_mutants(src, panel)
    print("test_r133chanloc: %d перевірок, %d провалів" % (N[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
