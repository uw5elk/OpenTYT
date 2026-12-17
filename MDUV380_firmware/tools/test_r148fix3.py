# -*- coding: utf-8 -*-
"""test_r148fix3.py -- R148-FIX3: набір 3 супутника («CW Rx», маяк) прибрано з прошивки (ENABLE_SAT_UI) і з CPS.

  А  прошивка: клавіша 3 на екрані супутника нічого не перемикає з ENABLE_SAT_UI (без нього -- як було, типова збірка без змін);
     рядок клавіш -- дві клавіші (сам рядок перевіряє test_r148fix2.py на справжньому коді малювання)
  Б  CPS: у формі слота нема полів «Маяк RX/TX»; застосування форми стирає набір 3 зі старого кодплага
  В  таблиця частот: стовпці Rx3/Tx3 лишились у форматі (сумісність з офіційним CPS і старими файлами), старий файл з Rx3 читається без зауважень,
     але в слот іде 0; стартова таблиця -- набір 3 порожній
  Г  слот зі старого кодплага (набір 3 заповнений): запис 100 Б розпаковується й пакується байт у байт, перевірка частот і підпис його не бачать,
     оновлення з таблиці не вважає його відмінністю
  Д  мутанти
Запуск: python3 tools/test_r148fix3.py"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import sat_table as stb  # noqa: E402
import sat_tle as st  # noqa: E402
import sat_update as su  # noqa: E402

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


SCREEN_C = os.path.join(FW, "application", "source", "user_interface", "menuSatelliteScreen.c")
FORM_PY = os.path.join(HERE, "cps_ui", "p_satellites.py")
OLD_TXT = os.path.join(HERE, "testdata", "satellites_user_2026-11-01.txt")


def fw_errors(src):
    errs = []
    m = re.search(r"else if \(KEYCHECK_SHORTUP\(ev->keys, KEY_2\)\).*?\n(.*?)\n\t\tif \(needsUpdate\)", src, re.S)
    if not m:
        return ["обробку клавіш наборів не знайдено"]
    body = m.group(1)
    k3 = re.search(r"#if !defined\(SATELLITE_UI_ENABLED\)(.*?)#endif", body, re.S)
    if not k3 or "KEY_3" not in k3.group(1) or "SATELLITE_OTHER_FREQ" not in k3.group(1):
        errs.append("клавіша 3 не під #if !defined(SATELLITE_UI_ENABLED)")
    elif "KEY_3" in body.replace(k3.group(0), ""):
        errs.append("клавіша 3 обробляється ще й поза #if")
    if not re.search(r"#define SAT_UI_KEYS_N\s+2\b", src) or "i < SAT_UI_KEYS_N" not in src:
        errs.append("рядок клавіш не на дві клавіші (SAT_UI_KEYS_N)")
    if not re.search(r"#define SAT_UI_KEYS_W\s+78\b", src):
        errs.append("ширина клавіші не 78 (дві клавіші на 160 px)")
    return errs


def form_errors(src):
    errs = []
    if "Маяк" in src or "маяк" in src:
        errs.append("у формі ще є «маяк»")
    if "rx3_var" in src or "tx3_var" in src:
        errs.append("у формі ще є поля rx3_var / tx3_var")
    m = re.search(r"def apply_form\(.*?\n(.*?)\n    def ", src, re.S)
    if not m or not re.search(r"s\.rx3 = s\.tx3 = 0", m.group(1)):
        errs.append("apply_form не стирає набір 3")
    return errs


def logic_errors():
    errs = []
    rows, notes = stb.read_table_file(OLD_TXT)
    by = {r.norad: r for r in rows}
    if notes or len(rows) != 11 or by[25544].rx3 != 145_800_000:
        errs.append("старий файл з Rx3 читається не так: %d рядків, %r" % (len(rows), notes))
    iss = stb.fill_slot(st.Slot("ISS", rx3=1, tx3=2), by[25544])
    if (iss.rx3, iss.tx3) != (0, 0) or iss.rx2 != 145_825_000:
        errs.append("fill_slot: набір 3 (%d, %d) у слоті, має бути 0" % (iss.rx3, iss.tx3))
    start = stb.default_rows()[0]
    if any(r.rx3 or r.tx3 for r in start):
        errs.append("стартова таблиця: набір 3 не порожній")
    old = st.Slot("ISS", rx1=437_800_000, tx1=145_990_000, ctcss=670, rx2=145_825_000, tx2=145_825_000, rx3=900_000_000, tx3=150_000_000)
    raw = old.pack()
    if len(raw) != 100 or st.Slot.unpack(raw).pack() != raw or st.Slot.unpack(raw).rx3 != 900_000_000:
        errs.append("запис слота зі старого кодплага не кругообертається байт у байт")
    if stb.check_slot(old):
        errs.append("перевірка частот бачить набір 3: %r" % stb.check_slot(old))
    if "маяк" in old.freq_text():
        errs.append("підпис слота згадує маяк: %s" % old.freq_text())
    if st.Slot("X", rx3=145_800_000).freq_text() != "без частот" or stb.slot_has_freqs(st.Slot("X", rx3=145_800_000)):
        errs.append("слот лише з набором 3 -- має бути «без частот»")
    row = stb.Row(25544, "ISS", 437_800_000, 145_990_000, 670, 0, 145_825_000, 145_825_000, 0, 0, "", 1)
    if any("маяк" in d for d in su._differences(old, row)):
        errs.append("оновлення з таблиці вважає набір 3 відмінністю: %r" % su._differences(old, row))
    if any(n == "маяк" for n, _r, _t in stb.SET_NAMES):
        errs.append("SET_NAMES ще з маяком")
    return errs


def main():
    screen = rd(SCREEN_C)
    form = rd(FORM_PY)
    for e in fw_errors(screen):
        check(False, "А: " + e)
    check(True, "А: прошивка")
    for e in form_errors(form):
        check(False, "Б: " + e)
    check(True, "Б: форма CPS")
    for e in logic_errors():
        check(False, "В/Г: " + e)
    check(True, "В/Г: таблиця й слоти")
    # Д: мутанти
    mut_fw = (
        ("#if !defined(SATELLITE_UI_ENABLED)\n\t\t// R148-FIX3", "#if 1\n\t\t// R148-FIX3"),
        ("#define SAT_UI_KEYS_N         2", "#define SAT_UI_KEYS_N         3"),
    )
    for i, (a, b) in enumerate(mut_fw):
        check(screen.count(a) == 1 and fw_errors(screen.replace(a, b)), "Д: мутант прошивки %d не впійманий" % i)
    mut_form = (
        ("        s.rx3 = s.tx3 = 0", "        pass"),
        ("(2, 2, \"APRS TX, МГц\", self.tx2_var, 10))", "(2, 2, \"APRS TX, МГц\", self.tx2_var, 10), (2, 3, \"Маяк RX, МГц\", self.rx2_var, 10))"),
    )
    for i, (a, b) in enumerate(mut_form):
        check(form.count(a) == 1 and form_errors(form.replace(a, b)), "Д: мутант форми %d не впійманий" % i)
    orig_fill = stb.fill_slot

    def bad_fill(slot, row):
        orig_fill(slot, row)
        slot.rx3, slot.tx3 = row.rx3, row.tx3
        return slot
    stb.fill_slot = bad_fill
    check(bool(logic_errors()), "Д: мутант fill_slot (набір 3 у слот) не впійманий")
    stb.fill_slot = orig_fill
    print("test_r148fix3: перевірок %d, провалів %d" % (N[0], len(FAILS)))
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
