#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""YSF у CPS (2026-12-26): канали й VFO YSF, CSV, редактор таблиць, перестановки, видалення, кімнати WIRES-X.

Що перевіряє (кожен пункт -- окрема причина втратити дані без цього тесту):
  Y1  експорт -> імпорт без правок == кодплаг байт-у-байт (канали YSF зі сміттям у неописаних байтах, VW, AMS вимк., GM, тони);
  Y2  колонки CSV каналу YSF: тип, DG-ID TX/RX, YSF Voice, AMS, GM, тони; колонки DMR -- порожні;
  Y3  старий CSV (без колонок DG-ID / YSF Voice / AMS / GM) нічого не міняє в каналах YSF;
  Y4  правка кожного поля YSF через CSV міняє лише свої біти; решта запису -- як була;
  Y5  зміна типу YSF <-> DMR <-> FM: DG-ID не стає контактом DMR, контакт DMR не стає DG-ID;
  Y6  перестановка контактів і списків прийому НЕ чіпає байти DG-ID / GM каналів YSF (а посилання DMR -- перераховує);
  Y7  видалення контакту / списку з каскадом -- канали YSF не зачеплено (вони не посилаються на контакти);
  Y8  редактор: новий канал YSF, копія каналу YSF, правка полів YSF;
  Y9  VFO: тип YSF і поля YSF через vfo_edit, читання vfo_values;
  Y10 кімнати WIRES-X: формат блоку == прошивка (C-код wiresx_rooms.c зібраний на ПК), побудова / розбір / перевірки, «останні» без втрат;
  Y11 блок 24 -- у таблиці типів і в документі (пишеться разом із кодплагом)."""
import os
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cps_link as cl            # noqa: E402
import cps_csv as cc             # noqa: E402
import custom_region as cr       # noqa: E402
import doc_region as dr          # noqa: E402
import reorder as ro             # noqa: E402
import table_edit as te          # noqa: E402
import vfo_edit as ve            # noqa: E402
import wiresx_rooms_cfg as wx    # noqa: E402
import test_cps_csv as tc        # noqa: E402

FAILS = []
DP = ","
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def check(cond, msg):
    print(("ok   " if cond else "ПРОВАЛ: ") + msg)
    if not cond:
        FAILS.append(msg)


def ysf_rec(name, rx, tx, dg_tx, dg_rx, vw, ams, gm, **kw):
    r = bytearray(tc.chan(name, rx, tx, True, **kw))
    r[cc.O_FLAG1L] |= cc.FL_YSF
    r[cc.O_CONTACT] = (dg_tx & 0x7F) | (0x80 if vw else 0)
    r[cc.O_CONTACT + 1] = (dg_rx & 0x7F) | (0 if ams else 0x80)
    r[cc.O_GROUP] = 1 if gm else 0
    return bytes(r)


def make_img():
    spi = tc.make_fixture_spi()
    rng = cl.flash_backup_range()
    img = cc.Image(bytearray(spi[:cl.EEPROM_BACKUP_LEN]), bytearray(spi[rng["raw_start"]:rng["raw_start"] + rng["length"]]), rng["codeplug_start"])
    # 4: VW, DG-ID 23/0, AMS увімк., GM, TX-тон 88,5 -- 5: DN, DG-ID 0/45, AMS вимк., без GM, без тонів
    img.set_channel_rec(4, ysf_rec(b"C4FM VW", 43862500, 43862500, 23, 0, True, True, True, txtone=0x0885, power=7))
    img.set_channel_rec(5, ysf_rec(b"C4FM DN", 14560000, 14500000, 0, 45, False, False, False))
    # 6: DG-ID 1/0, DN, AMS увімк., GM -- байти поля contact == 1 (номер контакту №1!), GM == список №1: пастка для перерахунку посилань
    img.set_channel_rec(6, ysf_rec(b"C4FM DG1", 43862500, 43862500, 1, 0, False, True, True))
    for n in (4, 5, 6):
        img.set_channel_in_use(n, True)
    # «сміттєві» біти r[38] фікстури можуть зробити канал 1/3 «YSF»: лишаємо 1 і 3 явно DMR (інакше перевірки посилань DMR втрачають сенс)
    for n in (1, 3):
        r = bytearray(img.channel_rec(n))
        r[cc.O_FLAG1L] &= ~cc.FL_YSF & 0xFF
        img.set_channel_rec(n, bytes(r))
    return img


def rows_by_num(img):
    hdr, rows = te.tables_of(img, DP)["channels"]
    return hdr, {r[0]: r for r in rows}


def run_tables(img, tabs):
    t = {k: cc.Table(cc.FILE_NAMES[k], list(h), [(i + 2, list(r)) for i, r in enumerate(rows)]) for k, (h, rows) in tabs.items()}
    return cc.import_csv(img, t, DP, te._session())


def same(a, b):
    return bytes(a.eeprom) == bytes(b.eeprom) and bytes(a.flash) == bytes(b.flash)


def diff_bytes(a, b):
    return [i for i in range(len(a)) if a[i] != b[i]]


def test_csv(img):
    check(cc.rec_kind(img.channel_rec(4)) == "Y" and cc.rec_kind(img.channel_rec(5)) == "Y" and cc.rec_kind(img.channel_rec(1)) == "D"
          and cc.rec_kind(img.channel_rec(2)) == "A", "фікстура: 4, 5 -- YSF; 1 -- DMR; 2 -- FM")
    # Y1
    tabs = te.tables_of(img, DP)
    res = run_tables(img, tabs)
    check(same(res.image, img) and not res.any_change() and not res.warnings, "Y1: експорт -> імпорт без правок == байт-у-байт (%s %r)" % (res.summary(), res.warnings))
    with tempfile.TemporaryDirectory() as d:                    # те саме через файли (як кнопка «Експорт» / «Імпорт»)
        cc.export_files(img, d, DP, log=lambda *_: None)
        res = cc.import_csv(img, cc.read_dir(d), DP, te._session())
        check(same(res.image, img) and not res.any_change(), "Y1: те саме через файли CSV")
    # Y2
    hdr, by = rows_by_num(img)
    col = {n: hdr.index(n) for n in hdr}
    r4, r5 = by["4"], by["5"]
    check(r4[col["Channel Type"]] == "YSF" and r5[col["Channel Type"]] == "YSF", "Y2: тип «YSF»")
    check((r4[col["DG-ID TX"]], r4[col["DG-ID RX"]], r4[col["YSF Voice"]], r4[col["AMS"]], r4[col["GM"]]) == ("23", "0", "VW", "Yes", "Yes"),
          "Y2: канал 4 -- DG-ID 23/0, VW, AMS Yes, GM Yes: %r" % [r4[col[c]] for c in ("DG-ID TX", "DG-ID RX", "YSF Voice", "AMS", "GM")])
    check((r5[col["DG-ID TX"]], r5[col["DG-ID RX"]], r5[col["YSF Voice"]], r5[col["AMS"]], r5[col["GM"]]) == ("0", "45", "DN", "No", "No"),
          "Y2: канал 5 -- DG-ID 0/45, DN, AMS No, GM No: %r" % [r5[col[c]] for c in ("DG-ID TX", "DG-ID RX", "YSF Voice", "AMS", "GM")])
    check(r4[col["TX Tone"]] == "88,5" and r4[col["RX Tone"]] in ("", "None"), "Y2: тони каналу YSF експортуються (TX 88,5): %r / %r"
          % (r4[col["TX Tone"]], r4[col["RX Tone"]]))
    check(all(r4[col[c]] == "" for c in ("Colour Code", "Timeslot", "Contact", "TG List", "DMR ID", "TS1_TA_Tx", "TS2_TA_Tx ID", "Squelch",
                                          "Bandwidth (kHz)")), "Y2: колонки DMR і аналога для YSF порожні")
    r1 = by["1"]
    check(all(r1[col[c]] == "" for c in ("DG-ID TX", "DG-ID RX", "YSF Voice", "AMS", "GM")), "Y2: колонки YSF для DMR-каналу порожні")
    # Y3: старий CSV без колонок YSF
    hdr, rows = tabs["channels"]
    drop = [hdr.index(c) for c in ("DG-ID TX", "DG-ID RX", "YSF Voice", "AMS", "GM")]
    old_hdr = [h for i, h in enumerate(hdr) if i not in drop]
    old_rows = [[v for i, v in enumerate(r) if i not in drop] for r in rows]
    res = run_tables(img, dict(tabs, channels=(old_hdr, old_rows)))
    check(same(res.image, img), "Y3: CSV без колонок YSF (старий формат) не міняє каналів YSF (%s)" % res.summary())
    # Y4: кожне поле окремо
    base4 = img.channel_rec(4)
    for name, text, want in (("YSF Voice", "DN", lambda r: r[cc.O_CONTACT] == 23),
                             ("AMS", "No", lambda r: r[cc.O_CONTACT + 1] == 0x80),
                             ("GM", "No", lambda r: r[cc.O_GROUP] == 0),
                             ("DG-ID TX", "99", lambda r: r[cc.O_CONTACT] == 0x80 | 99),
                             ("DG-ID RX", "7", lambda r: r[cc.O_CONTACT + 1] == 7),
                             ("TX Tone", "None", lambda r: r[cc.O_TXTONE:cc.O_TXTONE + 2] == b"\xff\xff"),
                             ("RX Tone", "71,9", lambda r: struct.unpack("<H", r[cc.O_RXTONE:cc.O_RXTONE + 2])[0] == 0x0719)):
        h, rows = te.tables_of(img, DP)["channels"]
        for r in rows:
            if r[0] == "4":
                r[h.index(name)] = text
        res = run_tables(img, dict(te.tables_of(img, DP), channels=(h, rows)))
        new = res.image.channel_rec(4)
        allowed = {"YSF Voice": {cc.O_CONTACT}, "AMS": {cc.O_CONTACT + 1}, "GM": {cc.O_GROUP}, "DG-ID TX": {cc.O_CONTACT},
                   "DG-ID RX": {cc.O_CONTACT + 1}, "TX Tone": {cc.O_TXTONE, cc.O_TXTONE + 1}, "RX Tone": {cc.O_RXTONE, cc.O_RXTONE + 1}}[name]
        d = set(diff_bytes(base4, new))
        others = [n for n, _r in img.channels() if n != 4 and img.channel_rec(n) != res.image.channel_rec(n)]
        check(want(new) and d and d <= allowed and not others, "Y4: %s = %s -- лише свої байти (%s), інші канали не зачеплено %r"
              % (name, text, sorted(d), others))
    # невірні значення -- відмова / попередження, не тиха зміна
    for name, text in (("DG-ID TX", "100"), ("YSF Voice", "XX"), ("AMS", "maybe")):
        h, rows = te.tables_of(img, DP)["channels"]
        for r in rows:
            if r[0] == "4":
                r[h.index(name)] = text
        try:
            res = run_tables(img, dict(te.tables_of(img, DP), channels=(h, rows)))
            ok = res.image.channel_rec(4) == base4 and res.warnings
        except cc.CsvImportRefused:
            ok = True
        check(ok, "Y4: %s = %r -- відмова або попередження, запис не змінено" % (name, text))


def test_type_change(img):
    # Y5
    res = te.channel_edit(img, 4, {"Channel Type": "Digital"}, DP)
    r = res.image.channel_rec(4)
    check(cc.rec_kind(r) == "D" and r[cc.O_CONTACT] | (r[cc.O_CONTACT + 1] << 8) in (0,) + tuple(s + 1 for s, _r in img.contacts())
          and r[cc.O_GROUP] in (0,) + tuple(s + 1 for s, _r, _l in img.groups()),
          "Y5: YSF -> DMR: DG-ID не перетворився на номер контакту поза таблицею (contact=%d, group=%d)" % (r[cc.O_CONTACT] | (r[cc.O_CONTACT + 1] << 8), r[cc.O_GROUP]))
    check((r[cc.O_FLAG1L] & cc.FL_YSF) == 0, "Y5: YSF -> DMR знімає прапорець YSF")
    res = te.channel_edit(img, 1, {"Channel Type": "YSF"}, DP)
    r = res.image.channel_rec(1)
    check(cc.rec_kind(r) == "Y" and r[cc.O_CONTACT] == 0 and r[cc.O_CONTACT + 1] == 0 and r[cc.O_GROUP] == 0,
          "Y5: DMR -> YSF: DG-ID 0/0, GM вимк. (контакт DMR не стає DG-ID)")
    res = te.channel_edit(img, 2, {"Channel Type": "YSF"}, DP)
    r = res.image.channel_rec(2)
    check(cc.rec_kind(r) == "Y" and r[cc.O_RXTONE:cc.O_TXTONE + 2] == img.channel_rec(2)[cc.O_RXTONE:cc.O_TXTONE + 2],
          "Y5: FM -> YSF: тони каналу збережено")
    res = te.channel_edit(img, 5, {"Channel Type": "Analogue"}, DP)
    check(cc.rec_kind(res.image.channel_rec(5)) == "A", "Y5: YSF -> FM")
    # Y5b: імпорт приймає назви мод, як їх показує CPS (FM / DMR / YSF), і старі Analogue / Digital; експорт -- як у CPS OpenGD77
    for text, kind in (("FM", "A"), ("fm", "A"), ("DMR", "D"), ("dmr", "D"), ("YSF", "Y"), ("Analogue", "A"), ("Digital", "D")):
        res = te.channel_edit(img, 5, {"Channel Type": text}, DP)
        check(cc.rec_kind(res.image.channel_rec(5)) == kind and cc.kind_of_type_text(text) == kind, "Y5b: «%s» -> %s" % (text, kind))
    res = te.channel_edit(img, 1, {"Channel Type": "DMR"}, DP)
    check(te.channel_values(res.image, 1, DP)["Channel Type"] == "Digital", "Y5b: експорт DMR-каналу -- «Digital» (сумісність з OpenGD77)")
    try:
        te.channel_edit(img, 5, {"Channel Type": "AM"}, DP)
        msg = ""
    except te.TableEditError as e:
        msg = str(e)
    check("FM, DMR або YSF" in msg, "Y5b: невідомий тип -- відмова з підказкою FM / DMR / YSF: %r" % msg)


def test_reorder_delete(img):
    # Y6
    ysf_before = {n: img.channel_rec(n) for n in (4, 5, 6)}
    order = list(reversed(ro.idents(img, "contact")))
    res = ro.permute(img, "contact", order)
    check(all(res.image.channel_rec(n) == ysf_before[n] for n in (4, 5, 6)), "Y6: перестановка контактів не змінила каналів YSF")
    c1 = struct.unpack("<H", img.channel_rec(1)[cc.O_CONTACT:cc.O_CONTACT + 2])[0]
    c1n = struct.unpack("<H", res.image.channel_rec(1)[cc.O_CONTACT:cc.O_CONTACT + 2])[0]
    check(c1 != c1n, "Y6: а посилання DMR-каналу 1 на контакт перераховано (%d -> %d)" % (c1, c1n))
    order = list(reversed(ro.idents(img, "tg")))
    res = ro.permute(img, "tg", order)
    check(all(res.image.channel_rec(n) == ysf_before[n] for n in (4, 5, 6)), "Y6: перестановка списків прийому не змінила GM каналів YSF")
    order = ro.idents(img, "channel")
    i4, i5 = order.index(4), order.index(5)
    order[i4], order[i5] = order[i5], order[i4]
    res = ro.permute(img, "channel", order)
    check(res.image.channel_rec(5) == ysf_before[4] and res.image.channel_rec(4) == ysf_before[5], "Y6: перестановка самих каналів YSF -- записи цілі")
    # Y7
    refs = te.references(img, "contact", 0)
    check("C4FM" not in refs.text(), "Y7: канали YSF не значаться серед тих, хто посилається на контакт 1 (%s)" % refs.text().replace("\n", " | "))
    for kind in ("contact", "tg"):
        try:
            res = te.delete_entity(img, kind, 0, DP, cascade=True)
            check(all(res.image.channel_rec(n) == ysf_before[n] for n in (4, 5, 6)), "Y7: видалення (%s №1, каскад) не зачепило каналів YSF" % kind)
        except te.TableEditError as e:
            check(False, "Y7: видалення %s: %s" % (kind, e))


def test_editor(img):
    # Y8
    res = te.channel_new(img, "YSF New", "Y", DP)
    new = [n for n, _r in res.image.channels() if n not in dict(img.channels())]
    r = res.image.channel_rec(new[0]) if new else b""
    check(len(new) == 1 and cc.rec_kind(r) == "Y" and r[cc.O_CONTACT] == 0 and r[cc.O_CONTACT + 1] == 0 and r[cc.O_GROUP] == 0,
          "Y8: новий канал YSF: тип YSF, DG-ID 0/0, DN, AMS увімк., без GM")
    res = te.channel_duplicate(img, 4, "C4FM VW copy", DP)
    new = [n for n, _r in res.image.channels() if n not in dict(img.channels())]
    r = res.image.channel_rec(new[0]) if new else b""
    check(len(new) == 1 and cc.rec_kind(r) == "Y" and r[cc.O_CONTACT:cc.O_CONTACT + 2] == img.channel_rec(4)[cc.O_CONTACT:cc.O_CONTACT + 2]
          and r[cc.O_GROUP] == 1, "Y8: копія каналу YSF зберігає DG-ID, VW, AMS і GM")
    res = te.channel_edit(img, 5, {"YSF Voice": "VW", "AMS": "Yes", "GM": "Yes", "DG-ID TX": "12"}, DP)
    r = res.image.channel_rec(5)
    check(r[cc.O_CONTACT] == 0x80 | 12 and r[cc.O_CONTACT + 1] == 45 and r[cc.O_GROUP] == 1, "Y8: правка полів YSF у редакторі")
    check(te.applicable("AMS", "Y") and not te.applicable("AMS", "D") and te.applicable("TX Tone", "Y") and not te.applicable("Contact", "Y"),
          "Y8: актуальні колонки за видом каналу")


def test_vfo(img):
    # Y9
    res = ve.vfo_edit(img, 0, {"Channel Type": "YSF", "Rx Frequency": "438,625", "Tx Frequency": "438,625", "DG-ID TX": "20", "DG-ID RX": "0",
                               "YSF Voice": "VW", "AMS": "No", "GM": "Yes"}, DP)
    v = ve.vfo_values(res.image, 0, DP)
    check(v.get("Channel Type") == "YSF" and v.get("DG-ID TX") == "20" and v.get("YSF Voice") == "VW" and v.get("AMS") == "No" and v.get("GM") == "Yes",
          "Y9: VFO A -> YSF, DG-ID 20, VW, AMS вимк., GM: %r" % {k: v.get(k) for k in ("Channel Type", "DG-ID TX", "YSF Voice", "AMS", "GM")})
    rec = ve.vfo_rec(res.image, 0)
    check(rec[cc.O_CONTACT] == 0x80 | 20 and rec[cc.O_CONTACT + 1] == 0x80 and rec[cc.O_GROUP] == 1, "Y9: байти VFO як у каналу YSF")
    b = ve.vfo_rec(img, 1)
    check(ve.vfo_rec(res.image, 1) == b, "Y9: VFO B не зачеплено")
    res2 = ve.vfo_edit(res.image, 0, {"Channel Type": "Digital"}, DP)
    rec2 = ve.vfo_rec(res2.image, 0)
    check(cc.rec_kind(rec2) == "D", "Y9: VFO YSF -> DMR")


def _c_harness():
    """Зібрати на ПК wiresx_rooms.c (той самий код, що в рації) з невеликою обгорткою: stdin -- команди, stdout -- блок hex."""
    src = r'''
#include <stdio.h>
#include <string.h>
#include "functions/wiresx_rooms.h"
static uint8_t blk[WXR_BYTES];
int main(void) {
    char cmd[8], id[16], name[64];
    wxrInit(blk);
    while (scanf("%7s", cmd) == 1) {
        if (!strcmp(cmd, "load")) { for (int i = 0; i < WXR_BYTES; i++) { unsigned v; scanf("%2x", &v); blk[i] = (uint8_t)v; }
            printf("valid %d fav %d rec %d\n", wxrValid(blk), wxrValid(blk) ? wxrCount(blk, WXR_FAV) : -1, wxrValid(blk) ? wxrCount(blk, WXR_RECENT) : -1);
            if (wxrValid(blk)) for (int k = 0; k < 2; k++) for (int i = 0; i < wxrCount(blk, k); i++) { wxRoom_t r; wxrGet(blk, k, i, &r); printf("%d|%s|%s\n", k, r.id, r.name); } }
        else { wxRoom_t r; memset(&r, 0, sizeof r); scanf("%15s %63[^\n]", id, name); strncpy(r.id, id, WX_ROOM_ID_LEN); strncpy(r.name, name + (name[0] == ' '), WX_ROOM_NAME_LEN);
            if (!strcmp(cmd, "fav")) wxrFavToggle(blk, &r); else wxrRecentPush(blk, &r); }
    }
    if (!strcmp(cmd, "load")) return 0;
    for (int i = 0; i < WXR_BYTES; i++) printf("%02x", blk[i]);
    printf("\n");
    return 0;
}
'''
    d = tempfile.mkdtemp()
    c = os.path.join(d, "h.c")
    with open(c, "w") as f:
        f.write(src)
    exe = os.path.join(d, "h")
    cmd = ["gcc", "-std=gnu11", "-I", os.path.join(ROOT, "application", "include"), c, os.path.join(ROOT, "application", "source", "functions", "wiresx_rooms.c"),
           "-o", exe]
    try:
        p = subprocess.run(cmd, capture_output=True, text=True)
    except FileNotFoundError:
        return None
    return exe if p.returncode == 0 else ("ERR", p.stderr[-800:])


def test_wiresx():
    # Y10
    check(wx.PAYLOAD_LEN == 319 and wx.TYPE_WIRESX_ROOMS == 24, "Y10: блок 24, 319 Б")
    empty = wx.build_payload(wx.default_state())
    check(empty[:4] == bytes([1, 0, 0, 0]) and empty[4:] == b" " * 315, "Y10: порожній блок == wxrInit (версія 1, лічильники 0, решта пропуски)")
    st = {"fav": [("21474", "UA-UKRAINE"), ("40129", "YSF-UA ROOM")], "recent": [("12345", "Recent 1"), ("67890", "")]}
    p = wx.build_payload(st)
    check(wx.same_state(wx.parse_payload(p), st), "Y10: побудова -> розбір без втрат")
    check(wx.parse_payload(b"\x02" + p[1:]) == wx.default_state() and wx.parse_payload(p[:100]) == wx.default_state()
          and wx.parse_payload(bytes([1, 11, 0, 0]) + p[4:]) == wx.default_state(), "Y10: чужа версія / обрізаний / лічильник поза межами -> порожньо (як wxrValid)")
    for rid, nm in (("2147", "x"), ("2147a", "x"), ("21474", "Ж"), ("21474", "x" * 17)):
        try:
            wx.check_room(rid, nm)
            check(False, "Y10: %r/%r мало бути відхилено" % (rid, nm))
        except wx.WiresxRoomsError:
            check(True, "Y10: %r / %r відхилено" % (rid, nm[:20]))
    try:
        wx.build_payload({"fav": [("21474", "A"), ("21474", "B")], "recent": []})
        check(False, "Y10: дубль серед обраних мав бути відхилений")
    except wx.WiresxRoomsError:
        check(True, "Y10: дубль серед обраних відхилено")
    # «останні», які записала рація з дивним номером (не 5 цифр), переносяться як є, а не ламають застосування обраних
    st2 = {"fav": [("21474", "UA")], "recent": [("12 4", "weird\x01name")]}
    p2 = wx.build_payload(st2)
    check(wx.parse_payload(p2)["recent"] == [("12 4", "weird name")], "Y10: «останні» з рації переносяться без перевірки (непридатні знаки -> пропуск, як читає прошивка)")
    h = _c_harness()
    if h is None:
        print("-- Y10: gcc нема, звірку з C-кодом пропущено")
        return
    if isinstance(h, tuple):
        check(False, "Y10: збірка wiresx_rooms.c на ПК: %s" % h[1])
        return
    script = "fav 21474 UA-UKRAINE\nfav 40129 YSF-UA ROOM\nfav 11111 X\nfav 11111 X\nrec 12345 Recent 1\nrec 67890 R2\nrec 12345 Recent 1\n"
    out = subprocess.run([h], input=script, capture_output=True, text=True).stdout.strip()
    blk = bytes.fromhex(out)
    want = {"fav": [("21474", "UA-UKRAINE"), ("40129", "YSF-UA ROOM")], "recent": [("12345", "Recent 1"), ("67890", "R2")]}
    check(len(blk) == wx.PAYLOAD_LEN and wx.same_state(wx.parse_payload(blk), want), "Y10: блок, який склала прошивка, CPS читає так само: %r" % wx.parse_payload(blk))
    check(wx.build_payload(want) == blk, "Y10: CPS будує той самий блок байт-у-байт, що й прошивка")
    out = subprocess.run([h], input="load " + p.hex() + "\n", capture_output=True, text=True).stdout.splitlines()
    got = {"fav": [], "recent": []}
    for line in out[1:]:
        k, rid, nm = line.split("|", 2)
        got["fav" if k == "0" else "recent"].append((rid, nm))
    check(out[:1] == ["valid 1 fav 2 rec 2"] and wx.same_state(got, st), "Y10: блок, який склав CPS, прошивка читає так само: %r" % out)


def test_registry():
    # Y11
    check(cr.BLOCK_TYPES.get(24, (None,))[0] == "WIRESX_ROOMS" and cr.BLOCK_TYPES[24][4] == "setting", "Y11: тип 24 WIRESX_ROOMS -- налаштування")
    check(24 in dr.DOC_TYPES, "Y11: блок 24 -- у документі (пишеться разом із кодплагом, лише якщо змінено)")
    hdr = open(os.path.join(ROOT, "application", "include", "functions", "codeplug.h"), encoding="utf-8").read()
    check("CODEPLUG_CUSTOM_DATA_TYPE_WIRESX_ROOMS = 24" in hdr, "Y11: номер 24 == enum у codeplug.h")
    wh = open(os.path.join(ROOT, "application", "include", "functions", "wiresx_rooms.h"), encoding="utf-8").read()
    yh = open(os.path.join(ROOT, "application", "include", "functions", "ysf_wiresx.h"), encoding="utf-8").read()
    check("#define WXR_FAV_MAX  10" in wh and "#define WXR_REC_MAX  5" in wh and "#define WX_ROOM_ID_LEN   5" in yh and "#define WX_ROOM_NAME_LEN 16" in yh,
          "Y11: межі 10 / 5 / 5 / 16 == прошивка")


def main():
    img = make_img()
    test_csv(img)
    test_type_change(img)
    test_reorder_delete(img)
    test_editor(img)
    test_vfo(img)
    test_wiresx()
    test_registry()
    if FAILS:
        print("test_ysf_cps: ПРОВАЛЕНО перевірок: %d" % len(FAILS))
        sys.exit(1)
    print("test_ysf_cps: усе гаразд")


if __name__ == "__main__":
    main()
