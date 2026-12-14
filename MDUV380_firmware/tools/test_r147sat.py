#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R147-SAT: орбіти з CSV (OMM) для шестизначних номерів NORAD (tools/sat_tle.py, sat_table.py, sat_update.py). Хост-тести, без рації, мережі й Tk.

C1  зразок CSV SO-131 (101101) -> ті самі 24 + 56 символів, що з відповідного TLE (рядки TLE записані тут літерально);
C2  п'ятизначний супутник: набір із CSV дає той самий БЛОК, що й набір із TLE (значення зі зразка ISS);
C3  SO-131 потрапляє в слот; після pack/unpack нахил, епоха й середній рух ті самі, вік TLE рахується;
C4  зіставлення за NORAD: «Додати з таблиці», «Додати вибрані», «Оновити супутники», пошук за номером;
C5  мережа: для номерів понад 99999 -- FORMAT=csv, решта -- tle; кеш, 404 і відповідь без даних -- як для TLE;
C6  крайні випадки: округлення епохи через межу доби й року, від'ємна похідна, Alpha-5, BOM/CRLF/лапки, непридатні рядки.
Запуск: python3 tools/test_r147sat.py"""
import datetime
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
FAILS = []
PASSED = [0]

import sat_table as stb          # noqa: E402
import sat_tle as st             # noqa: E402
import sat_update as su          # noqa: E402


def check(cond, msg):
    if not cond:
        FAILS.append(msg)
        print("ПРОВАЛ:", msg)
    else:
        PASSED[0] += 1


HEAD = ("OBJECT_NAME,OBJECT_ID,EPOCH,MEAN_MOTION,ECCENTRICITY,INCLINATION,RA_OF_ASC_NODE,ARG_OF_PERICENTER,MEAN_ANOMALY,EPHEMERIS_TYPE,"
        "CLASSIFICATION_TYPE,NORAD_CAT_ID,ELEMENT_SET_NO,REV_AT_EPOCH,BSTAR,MEAN_MOTION_DOT,MEAN_MOTION_DDOT")
# зразок із брифу R147 (Celestrak, 2026-12-14)
SO131 = "UNNE-1B (HADES-E2),2026-227CP,2026-12-14T03:25:14.703456,15.19870558,.0001075,97.4341,56.4930,21.3863,338.7417,0,U,101101,999,1114,.46335662E-3,.988E-4,0"
# той самий набір у вигляді TLE (записано руками; 101101 у Alpha-5 = A1101; 14 грудня 2026 -- 348-й день, 03:25:14.703456 = 0.14253129 доби)
SO131_F1 = "26" + "348.14253129" + " .00009880"
SO131_F2 = " 97.4341" + " 56.4930" + "0001075" + " 21.3863" + "338.7417" + "15.19870558" + " 1114" + " "
ISS_TLE = ("ISS (ZARYA)", "1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927",
           "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537")
ISS_CSV = "ISS (ZARYA),1998-067A,2008-09-20T12:25:40.104192,15.72125391,.0006703,51.6416,247.4627,130.5360,325.0288,0,U,25544,292,56353,-.11606E-4,-.00002182,0"


def csv_text(*rows):
    return "\n".join((HEAD,) + rows) + "\n"


def one(row):
    tles, notes = st.parse_tle_text(csv_text(row))
    assert len(tles) == 1 and tles[0].ok and not notes, (tles, notes)
    return tles[0]


def with_field(row, name, value):
    f = row.split(",")
    f[HEAD.split(",").index(name)] = value
    return ",".join(f)


def test_c1_same_text():
    t = one(SO131)
    check(st.fields1_text(t.line1) == SO131_F1 and len(SO131_F1) == 24, "C1: 24 символи рядка 1: %r" % st.fields1_text(t.line1))
    check(st.fields2_text(t.line2) == SO131_F2 and len(SO131_F2) == 56, "C1: 56 символів рядка 2: %r" % st.fields2_text(t.line2))
    check(t.norad == 101101 and stb.norad_of(t) == 101101, "C1: повний номер NORAD: %r" % t.norad)
    check(len(t.catalog) == 5 and t.catalog == "A1101" and t.number_text == "101101", "C1: catalog лишається 5 символів, для показу -- повний номер: %r %r" % (t.catalog, t.number_text))
    check(t.name == "UNNE-1B (HADES-E2)" and t.short_name() == "UNNE-1B", "C1: назва: %r %r" % (t.name, t.short_name()))


def test_c2_same_block():
    tles, _n = st.parse_tle_text("\n".join(ISS_TLE))
    a, b = tles[0], one(ISS_CSV)
    check(st.fields1_text(a.line1) == st.fields1_text(b.line1), "C2: рядок 1: %r != %r" % (st.fields1_text(a.line1), st.fields1_text(b.line1)))
    check(st.fields2_text(a.line2) == st.fields2_text(b.line2), "C2: рядок 2: %r != %r" % (st.fields2_text(a.line2), st.fields2_text(b.line2)))
    check(st.build_block([st.Slot.from_tle(a, name="ISS")]) == st.build_block([st.Slot.from_tle(b, name="ISS")]), "C2: блок 2520 Б побайтово той самий")
    check(stb.norad_of(a) == stb.norad_of(b) == 25544, "C2: номер той самий")


def test_c3_slot():
    s = st.Slot.from_tle(one(SO131), name="SO-131")
    stb.fill_slot(s, stb.by_norad(stb.default_rows()[0])[101101])
    u = st.Slot.unpack(s.pack())
    check(u.name == "SO-131" and u.rx1 == 436_888_000 and u.tx1 == 145_925_000 and u.ctcss == 0, "C3: назва й частоти: %r %d %d" % (u.name, u.rx1, u.tx1))
    check(abs(u.inclination - 97.4341) < 1e-9, "C3: нахил: %r" % u.inclination)
    check(abs(u.mean_motion - 15.19870558) < 1e-9, "C3: середній рух: %r" % u.mean_motion)
    check(abs((u.epoch - datetime.datetime(2026, 12, 14, 3, 25, 14, 703456)).total_seconds()) < 0.001, "C3: епоха: %r" % u.epoch)
    now = datetime.datetime(2026, 12, 16, 4, 0)
    check(st.age_level(u, now) == (2, st.AGE_OK) and st.age_text(u, now) == "2 дн.", "C3: вік TLE: %r" % (st.age_level(u, now),))


def test_c4_matching():
    rows = stb.default_rows()[0]
    t = one(SO131)
    now = datetime.datetime(2026, 12, 15)
    out, rep = stb.add_from_table([], rows, [t])
    check(rep.added == ["SO-131"] and out[0].tx1 == 145_925_000 and ("SO-131", 101101) not in rep.missing, "C4: «Додати з таблиці»: %r" % rep.added)
    slots, dropped = stb.merge_add_table([], [t], stb.by_norad(rows))
    check(not dropped and slots[0].name == "SO-131" and slots[0].rx1 == 436_888_000, "C4: «Додати вибрані»: %r" % slots[0].name)
    plan = su.build_plan([], rows, [t], now)
    check([n for n, _a, _w in plan.added] == ["SO-131"] and plan.added[0][1] == 0, "C4: «Оновити супутники» додає з віком: %r" % plan.added)
    newer = one(with_field(SO131, "EPOCH", "2026-12-15T03:25:14.703456"))
    plan2 = su.build_plan(plan.slots, rows, [newer], datetime.datetime(2026, 12, 16))
    check([n for n, _a, _b in plan2.updated] == ["SO-131"] and plan2.slots[0].rx1 == 436_888_000, "C4: оновлення елементів наявного слота: %r" % plan2.updated)
    check(st.filter_tles([t], "101101") == [t] and st.filter_tles([t], "a1101") == [t] and st.filter_tles([t], "999999") == [], "C4: пошук за номером")


def test_c5_net():
    rows = stb.default_rows()[0]
    check([r.name for r in rows if r.norad > 99999] == ["SO-131"], "C5: шестизначний у таблиці один")
    url6 = su.CELESTRAK_CATNR_CSV % 101101
    check(url6.endswith("CATNR=101101&FORMAT=csv"), "C5: адреса CSV: %s" % url6)
    group = ("\n".join(ISS_TLE) + "\n").encode()
    calls = []

    def fetch(url, timeout=30):
        calls.append(url)
        if url == st.CELESTRAK_AMATEUR:
            return group
        if url == url6:
            return csv_text(SO131).replace("\n", "\r\n").encode()
        raise su.NotFound("404", 404)

    base = datetime.datetime.now(datetime.timezone.utc).replace(tzinfo=None)
    d = tempfile.mkdtemp(prefix="r147_")
    res = su.fetch_tles(rows, base, d, fetch=fetch)
    check(url6 in calls and (su.CELESTRAK_CATNR % 101101) not in calls, "C5: для 101101 -- лише CSV: %r" % calls)
    check(all(u.endswith("FORMAT=tle") for u in calls if u != url6), "C5: решта номерів -- TLE")
    check(101101 in [stb.norad_of(t) for t in res.tles if t.ok] and not res.errors, "C5: набір отримано: %r" % res.errors)
    n = len(calls)
    res2 = su.fetch_tles(rows, base + datetime.timedelta(minutes=10), d, fetch=fetch)
    check(len(calls) == n and 101101 in [stb.norad_of(t) for t in res2.tles if t.ok], "C5: повторно -- з кешу, номер зберігся")
    for tag, answer in (("404", su.NotFound("404", 404)), ("No GP data found", b"No GP data found"), ("лише заголовок", (HEAD + "\n").encode())):
        def bad(url, timeout=30, answer=answer):
            if url == st.CELESTRAK_AMATEUR:
                return group
            if url == url6 and not isinstance(answer, Exception):
                return answer
            raise su.NotFound("404", 404)
        r = su.fetch_tles(rows, base, tempfile.mkdtemp(prefix="r147b_"), fetch=bad)
        check(101101 in r.not_found and not r.errors, "C5: %s -- «немає», не помилка: %r %r" % (tag, r.not_found, r.errors))


def test_c6_edges():
    t = one(with_field(SO131, "EPOCH", "2026-12-14T23:59:59.999999"))
    check(st.fields1_text(t.line1)[:14] == "26349.00000000", "C6: округлення переходить на наступну добу: %r" % st.fields1_text(t.line1)[:14])
    t = one(with_field(SO131, "EPOCH", "2026-12-31T23:59:59.999999"))
    check(st.fields1_text(t.line1)[:14] == "27001.00000000", "C6: і на наступний рік: %r" % st.fields1_text(t.line1)[:14])
    t = one(with_field(SO131, "EPOCH", "2026-01-05T00:00:00"))
    check(st.fields1_text(t.line1)[:14] == "26005.00000000", "C6: епоха без дробу секунд: %r" % st.fields1_text(t.line1)[:14])
    t = one(with_field(SO131, "MEAN_MOTION_DOT", "-.12E-5"))
    check(st.fields1_text(t.line1)[14:] == "-.00000120", "C6: від'ємна похідна: %r" % st.fields1_text(t.line1)[14:])
    t = one(with_field(SO131, "MEAN_MOTION_DOT", "0"))
    check(st.fields1_text(t.line1)[14:] == " .00000000", "C6: нульова похідна: %r" % st.fields1_text(t.line1)[14:])
    check(st.catalog5(99999) == "99999" and st.catalog5(100000) == "A0000" and st.catalog5(339999) == "Z9999" and st.catalog5(340000) == "00000", "C6: Alpha-5")
    check(st.catalog5(180000) == "J0000" and st.catalog5(230000) == "P0000", "C6: Alpha-5 без I та O")
    quoted = SO131.replace("UNNE-1B (HADES-E2)", '"UNNE-1B, (HADES-E2)"')
    tles, notes = st.parse_tle_text(("﻿" + csv_text(quoted).replace("\n", "\r\n")).encode("utf-8"))
    check(len(tles) == 1 and tles[0].name == "UNNE-1B, (HADES-E2)" and not notes, "C6: BOM, CRLF, назва з комою в лапках: %r %r" % (tles, notes))
    bad = (with_field(SO131, "MEAN_MOTION", ""), with_field(SO131, "ECCENTRICITY", "1.5"), with_field(SO131, "INCLINATION", "abc"),
           with_field(SO131, "EPOCH", "вчора"), with_field(SO131, "MEAN_MOTION_DOT", "1.5"), "обрізаний,рядок")
    tles, notes = st.parse_tle_text(csv_text(*(bad + (SO131,))))
    check(len(tles) == 1 and len(notes) == len(bad), "C6: непридатні рядки пропущено з поясненням, придатний прочитано: %d %r" % (len(tles), notes))
    check(not st.is_omm_csv("\n".join(ISS_TLE)) and st.is_omm_csv(csv_text(SO131)), "C6: TLE не приймається за CSV")


def main():
    for fn in (test_c1_same_text, test_c2_same_block, test_c3_slot, test_c4_matching, test_c5_net, test_c6_edges):
        fn()
    if FAILS:
        print("ПРОВАЛІВ: %d" % len(FAILS))
        return 1
    print("test_r147sat: усе гаразд (%d перевірок: CSV OMM, шестизначні номери NORAD)." % PASSED[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
