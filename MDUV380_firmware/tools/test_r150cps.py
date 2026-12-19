#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R150: годинник рації з ПК (radio_clock.py) і імпорт контактів AnyTone / TYT / RadioID (contacts_import.py). Логіка без Tk.
Частина з вікном CPS (кнопки на сторінках «Підключення і стан» і «Контакти») -- у test_r150cps_ui.py."""
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cps_csv as cc               # noqa: E402
import cps_link as cl              # noqa: E402
import contacts_import as ci       # noqa: E402
import radio_clock as rc           # noqa: E402
import table_edit as te            # noqa: E402
import test_cps_csv as tc          # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
FAILS = []


def check(cond, msg):
    if not cond:
        FAILS.append(msg)
        print("ПРОВАЛ:", msg)


class FakeSer:
    def __init__(self):
        self.out = b""
        self.timeout = 1.0

    def reset_input_buffer(self):
        pass

    def write(self, b):
        self.out += bytes(b)

    def flush(self):
        pass

    def read(self, n):
        return b"-"


def test_clock():
    req = rc.time_request(0x5F5E1234)
    check(req[:3] == b"C\x06\x07" and struct.unpack("<I", req[3:7])[0] == 0x5F5E1234 and len(req) == 7, "Г1: запит 'C' 6 7 + uint32 LE: %r" % req)
    try:
        rc.time_request(-1)
        check(False, "Г2: від'ємний час має відхилятись")
    except ValueError:
        pass

    class L:
        pass
    link = L()
    link.ser = FakeSer()
    secs = rc.set_radio_time(link, clock=lambda: 1797638400.7)
    check(secs == 1797638400 and link.ser.out == rc.time_request(1797638400) and link.ser.timeout == 1.0,
          "Г3: надіслано секунди UTC з годинника ПК, тайм-аут порту повернуто: %r" % link.ser.out)
    # прошивка: 'C' 6 7 бере 4 байти з [3] і ставить RTC (якщо цей шматок зникне -- кнопка CPS нічого не робитиме)
    src = open(os.path.join(HERE, "..", "application", "source", "usb", "usb_com.c"), encoding="utf-8", errors="replace").read()
    m = re.search(r"case 7:\s*memcpy\(&uiDataGlobal\.dateTimeSecs, \(uint8_t \*\)&com_requestbuffer\[3\], sizeof\(uint32_t\)\);(.{0,400})", src, re.S)
    check(m is not None and "setRtc_custom" in m.group(1), "Г4: прошивка приймає 'C' 6 7 і ставить RTC")


def fixture_img():
    spi = tc.make_fixture_spi()
    cp, _data = tc.codeplug_of(spi)
    return cc.Image.from_codeplug(cp)


ANYTONE = ("No.,Radio ID,Callsign,Name,City,State,Country,Remarks,Call Type,Call Alert\r\n"
           "1,2550001,UR1AAA,Ivan,Kyiv,Kyiv,Ukraine,,Private Call,None\r\n"
           "2,91,,World Wide,,,,,Group Call,None\r\n"
           "3,16777215,,All,,,,,All Call,None\r\n"
           "4,abc,,Bad,,,,,Private Call,None\r\n"
           "5,2550001,UR1AAA,Ivan,Kyiv,Kyiv,Ukraine,,Private Call,None\r\n")
TYT = ("Contact Name;Call Type;Call ID;Call Receive Tone\n"
       "Local 9;Group Call;9;No\n"
       "Україна;Group Call;255;No\n"
       "Дуже довга назва контакту тут;Private Call;2550099;No\n")


def test_parse():
    p = ci.parse_file(ANYTONE.encode("utf-8"))
    check(p["format"] == "anytone", "К1: AnyTone впізнано")
    check(p["rows"][:3] == [("UR1AAA Ivan", 2550001, 1), ("World Wide", 91, 0), ("All", 16777215, 2)], "К2: AnyTone рядки: %r" % p["rows"][:3])
    check(len(p["bad"]) == 1 and p["bad"][0][0] == 5, "К3: рядок з нечисловим ID у звіті помилок: %r" % p["bad"])
    t = ci.parse_file(TYT.encode("cp1251"))
    check(t["format"] == "tyt" and t["rows"][0] == ("Local 9", 9, 0) and t["rows"][1] == ("Україна", 255, 0), "К4: TYT (;, cp1251): %r" % t["rows"])
    long_name = t["rows"][2][0]
    check(len(cc.encode_new_name(long_name)[0]) <= 16 and long_name.startswith("Дуже"), "К5: довга назва обрізана до 16 байтів: %r" % long_name)
    data = open(os.path.join(HERE, "testdata", "radioid_user.csv"), "rb").read()
    try:
        ci.parse_file(data)
        check(False, "К6: RadioID має відхилятись (його завантажує «База позивних»)")
    except ci.ContactImportError as e:
        check("База позивних" in str(e), "К6: RadioID -> підказка про «Базу позивних»: %s" % e)
    try:
        ci.parse_file(b"a,b,c\n1,2,3\n")
        check(False, "К9: невідомий формат має відхилятись")
    except ci.ContactImportError as e:
        check("a, b, c" in str(e), "К9: у помилці перелічено колонки файлу: %s" % e)


def test_apply():
    img = fixture_img()
    before = te.contact_rows(img)
    first = before[0]
    rows = [(first[1], first[2], first[3]),                  # той самий номер і тип -- дублікат
            (first[1], 7777777, 1),                          # зайнята назва -- суфікс
            ("Новий 1", 2559001, 1), ("Новий 2", 912345, 0)]
    pl = ci.plan(img, rows)
    check(pl["dup"] == 1 and len(pl["add"]) == 3 and pl["renamed"] == 1, "П1: план: %r" % {k: v for k, v in pl.items() if k != "add"})
    check(pl["add"][0][0] != first[1] and pl["add"][0][0].endswith(" 2"), "П2: зайнята назва отримала суфікс: %r" % pl["add"][0][0])
    res = ci.apply(img, pl["add"], ",")
    after = te.contact_rows(res.image)
    check(len(after) == len(before) + 3, "П3: додано 3 контакти (%d -> %d)" % (len(before), len(after)))
    got = {(n, d, t) for _s, n, d, t, _ts in after}
    check(all(a in got for a in pl["add"]), "П4: усі додані контакти в документі")
    check(bytes(img.eeprom) == bytes(fixture_img().eeprom), "П5: вихідний образ не змінено (зміни лише в результаті)")
    # місця нема
    many = [("Т%d" % i, 3000000 + i, 1) for i in range(cl.CP_CONTACTS_MAX)]
    pl2 = ci.plan(img, many)
    check(len(pl2["add"]) == cl.CP_CONTACTS_MAX - len(before) and pl2["no_room"] == len(before), "П6: не більше вільних місць: %r" % pl2["no_room"])
    s = ci.summary({"format": "tyt", "rows": rows, "bad": []}, pl)
    check("Буде додано: 3" in s and "пропущено" in s, "П7: підсумок: %s" % s)


def test_art():
    """Згенеровані значки/логотип збігаються з генератором (якщо є Pillow)."""
    try:
        import PIL  # noqa: F401
    except ImportError:
        print("пропуск cps_art_gen --check: нема Pillow")
        return
    import cps_art_gen
    cur = open(os.path.join(HERE, "cps_ui", "cps_art.py"), encoding="utf-8").read()
    check(cur == cps_art_gen.render(), "А1: cps_ui/cps_art.py застарів -- запустіть tools/cps_art_gen.py")


def test_ui():
    try:
        import tkinter as tk
        tk.Tk().destroy()
    except Exception:  # noqa: BLE001
        print("пропуск Tk-частини: нема tkinter або дисплея (xvfb-run)")
        return
    import tempfile
    from tkinter import filedialog, messagebox
    import gui_dialogs as gd
    import cps_ui.document as D
    from cps_ui import cps_art
    from cps_ui.app import CpsApp
    from cps_ui.settings import Settings
    tmp = tempfile.mkdtemp(prefix="r150_")
    spath = os.path.join(tmp, "ui.json")
    os.environ["TYT_CPS_SETTINGS"] = spath
    os.environ["HOME"] = tmp
    app = CpsApp(settings=Settings(spath), autoprobe=False)
    orig = (filedialog.askopenfilename, gd.confirm_dialog, messagebox.showinfo, messagebox.showerror)
    try:
        app.update()
        # бічна панель: логотип, значки розділів, кнопки документа внизу
        check(app._logo is not None and app.docbtn["open_radio"].winfo_toplevel() is app, "У1: логотип у верхній панелі")
        check(all(app.tree.item(k, "image") for k in cps_art.SECTION_ICONS if app.tree.exists(k)), "У2: у кожного розділу є значок")
        check(str(app.docbtn["open_radio"].master) == str(app._docbtn_row) and str(app._docbtn_row.master) == str(app.topbar),
              "У3: кнопки документа -- у верхній панелі (R151)")
        # годинник: кнопка є і без рації вимкнена
        app.show("conn")
        app.update()
        cp_ = app.get_panel("conn")
        check(cp_.clock_btn.cget("text") == "Час з комп'ютера" and str(cp_.clock_btn.cget("state")) == "disabled", "У4: «Час з комп'ютера» без рації вимкнена")
        cp_._clock_done(1797638400)
        check("UTC" in cp_.clock_info.cget("text"), "У5: після запису показано поставлений час")
        # імпорт контактів у документ
        spi = tc.make_fixture_spi()
        cpl, _data = tc.codeplug_of(spi)
        app.set_document(D.Document(cpl, D.ORIGIN_FILE, source_file="r150.zip"))
        app.show("contacts")
        app.update()
        cpn = app.get_panel("contacts")
        check(not any(str(w.cget("text")).startswith("Імпорт") for w in cpn._bars.winfo_children()), "У6: у «Контактах» нема другої кнопки імпорту")
        app.show("csv")
        app.update()
        p = app.get_panel("csv")
        check(str(p.contacts_import_button.cget("state")) == "normal", "У6: «Імпорт контактів з файлу...» у розділі CSV доступна з документом")
        f = os.path.join(tmp, "any.csv")
        open(f, "w", encoding="utf-8").write(ANYTONE.replace("2550001", "2559001").replace(",91,", ",912345,"))
        n0 = len(te.contact_rows(app.doc.image))
        asked = []
        gd.confirm_dialog = lambda parent, title, text, **k: asked.append(text) or True
        messagebox.showinfo = messagebox.showerror = lambda *a, **k: asked.append(a)
        p.import_contacts_file(f)
        app.update()
        n1 = len(te.contact_rows(app.doc.image))
        check(n1 == n0 + 2 and app.doc.modified and asked and "Буде додано: 2" in asked[0] and "Уже є в документі" in asked[0],
              "У7: імпорт AnyTone: %d -> %d, %r" % (n0, n1, asked[:1]))
        app.show("contacts")
        app.update()
        check(len(cpn.tree.get_children()) == n1, "У8: таблиця «Контакти» оновилась")
        # кирилиця: назва з файлу TYT дійшла в документ тими ж байтами, що й при ручному додаванні (cp1251)
        ft = os.path.join(tmp, "tyt.csv")
        open(ft, "wb").write(TYT.encode("cp1251"))
        asked.clear()
        p.import_contacts_file(ft)
        names = {n: d for _s, n, d, _t, _ts in te.contact_rows(app.doc.image)}
        check(names.get("Україна") == 255 and any(n.startswith("Дуже") for n in names), "У9: кирилиця в назвах контактів збережена: %r" % sorted(names)[:8])
        raw = next(r for s, r in app.doc.image.contacts() if cc.readable_text(r[:16]) == "Україна")
        check(raw[:7] == "Україна".encode("cp1251"), "У10: назва в образі кодплага -- cp1251: %r" % raw[:16])
        # RadioID сюди не йде
        asked.clear()
        p.import_contacts_file(os.path.join(HERE, "testdata", "radioid_user.csv"))
        check(asked and "База позивних" in str(asked[0]), "У11: RadioID -> підказка про «Базу позивних»")
        # У12: малі діалоги змінюють розмір, а мінімум не менший за вміст (не стиснути так, щоб обрізались поле чи кнопки)
        filedialog.askopenfilename, gd.confirm_dialog, messagebox.showinfo, messagebox.showerror = orig
        for name, opener in (("name", lambda: gd.name_dialog(app, "Нова зона", "Назва зони:", initial="Київщина")),
                             ("two_field", lambda: gd.two_field_dialog(app, "Контакт", "Назва:", "DMR ID:", None, None, "Їжак", "2550213")),
                             ("pick", lambda: gd.pick_dialog(app, "Новий список", "Назва:", [(i, "Контакт %d" % i) for i in range(40)], 32)),
                             ("new_channel", lambda: gd.new_channel_dialog(app, "Новий канал", base_label="Київ 145.500 FM"))):
            seen = {}

            def probe(seen=seen):
                tops = [w for w in app.winfo_children() if isinstance(w, tk.Toplevel) and w.winfo_ismapped() and w.title() not in ("", "tooltip")]
                if not tops:
                    app.after(50, probe)
                    return
                win = tops[-1]
                win.update_idletasks()
                seen["r"] = win.resizable()
                seen["min"] = win.minsize()
                seen["req"] = (win.winfo_reqwidth(), win.winfo_reqheight())
                win.destroy()
            app.after(100, probe)
            opener()
            ok12 = seen.get("r") == (1, 1) and seen["min"][0] >= seen["req"][0] - 2 and seen["min"][1] >= seen["req"][1] - 2
            check(ok12, "У12: діалог %s змінює розмір, мінімум за вмістом: %r" % (name, seen))
    finally:
        filedialog.askopenfilename, gd.confirm_dialog, messagebox.showinfo, messagebox.showerror = orig
        app.destroy()


def main():
    test_clock()
    test_parse()
    test_apply()
    test_art()
    test_ui()
    if FAILS:
        print("R150: провалів %d" % len(FAILS))
        return 1
    print("R150: усі перевірки пройдено")
    return 0


if __name__ == "__main__":
    sys.exit(main())
