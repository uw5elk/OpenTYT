#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""contacts_import.py -- R150: імпорт цифрових контактів з файлів інших CPS у документ кодплага. ЛОГІКА без Tk.

Підтримані формати (визначаються за заголовком, регістр і пробіли не важливі):
  * AnyTone CPS, «Digital Contact List» (D878UV / D578UV ...): No., Radio ID, Callsign, Name, City, State, Country, Remarks, Call Type, Call Alert.
  * TYT CPS (MD-380 / MD-UV390, експорт «Digital Contacts»): Contact Name, Call Type, Call ID[, Call Receive Tone].
Без дублів у CPS: формат OpenGD77 CPS (Contacts.csv) імпортує той самий розділ «CSV» звичайним імпортом, а RadioID.net user.csv
завантажує «База позивних» (імена й позивні для вхідних викликів). RadioID тут лише впізнається, щоб підказати, куди з ним іти.
Кнопка -- у розділі «CSV» (p_csv.py), окремої в «Контактах» нема.

Зразків файлів з реальних CPS AnyTone і TYT у репозиторії нема: колонки взято з їхніх загальновідомих експортів і підбираються за синонімами
(ALIASES нижче). Невідомий заголовок -> ContactImportError зі списком знайдених колонок, нічого не змінюється.

Правила:
  * назва контакту -- до 16 байтів у кодуванні кодплага (cps_csv.encode_new_name); довша -- обрізається по символах;
    для приватних з RadioID/AnyTone: «ПОЗИВНИЙ Ім'я», для груп -- назва групи з файлу;
  * контакт з тим самим ID і типом, що вже є в документі або вище у файлі, пропускається (дублікат);
  * назва, що вже зайнята, отримує суфікс « 2», « 3» ... (посилання в кодплазі йдуть за назвами);
  * вільних слотів 1024 мінус зайняті; решта рядків -- у звіт «не вмістилось», документ не переповнюється;
Імпорт іде однією правкою через table_edit (та сама перевірка, що в «Обмін CSV») -> одна зміна документа, «Відкинути зміни» її скасовує.
"""
import csv
import io
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cps_csv as cc  # noqa: E402
import cps_link as cl  # noqa: E402
import table_edit as te  # noqa: E402

NAME_LIMIT = 16
ID_MAX = 16777215

FORMAT_LABELS = {"anytone": "AnyTone CPS", "tyt": "TYT CPS"}
RADIOID_HINT = ("Це файл RadioID.net (user.csv). Його завантажує розділ «База позивних»: рація показує ім'я й позивний вхідного виклику "
                "без контактів. Контакти з цього файлу тут не імпортуються.")

# синоніми колонок (нормалізовані: малі літери, без пробілів, крапок і підкреслень)
ALIASES = {
    "id": ("radioid", "callid", "id", "dmrid", "contactid", "number"),
    "callsign": ("callsign", "call"),
    "name": ("name", "contactname", "firstname"),
    "type": ("calltype", "type"),
}


class ContactImportError(Exception):
    pass


def _norm(h):
    return "".join(ch for ch in (h or "").strip().lower() if ch.isalnum())


def _decode(data):
    """Байти файлу -> текст. UTF-8 (з BOM чи без), інакше cp1251 (старі CPS під Windows)."""
    for enc in ("utf-8-sig", "cp1251"):
        try:
            return data.decode(enc)
        except UnicodeDecodeError:
            pass
    return data.decode("latin-1")


def _sniff_rows(text):
    sample = text[:4096]
    try:
        dialect = csv.Sniffer().sniff(sample, delimiters=",;\t")
    except csv.Error:
        dialect = csv.excel
    return [r for r in csv.reader(io.StringIO(text), dialect) if any(c.strip() for c in r)]


def detect_format(header):
    """Формат за заголовком: 'radioid' | 'anytone' | 'tyt' | None."""
    h = {_norm(x) for x in header}
    if {"radioid", "callsign", "firstname"} <= h:
        return "radioid"
    if "radioid" in h and "callsign" in h and "calltype" in h:
        return "anytone"
    if "contactname" in h and "callid" in h:
        return "tyt"
    return None


def _col(header, key):
    names = [_norm(x) for x in header]
    for alias in ALIASES[key]:
        if alias in names:
            return names.index(alias)
    return None


def call_type(text, default=1):
    """Тип виклику з тексту CPS: 0 група, 1 приват, 2 всім."""
    t = _norm(text)
    if not t:
        return default
    if t.startswith("group") or t in ("g", "grp", "група", "tg"):
        return 0
    if t.startswith("all") or t == "всім":
        return 2
    if t.startswith("private") or t in ("p", "приват", "privat"):
        return 1
    return default


def fit_name(text, limit=NAME_LIMIT):
    """Обрізати назву так, щоб вона кодувалась у кодплаг не довше за limit байтів. Символи, що не кодуються, прибираються."""
    text = " ".join((text or "").split())
    ok = []
    for ch in text:
        try:
            cc.encode_new_name(ch)
            ok.append(ch)
        except ValueError:
            pass
    text = "".join(ok).strip()
    while text:
        try:
            raw, _enc = cc.encode_new_name(text)
        except ValueError:
            text = text[:-1]
            continue
        if len(raw) <= limit:
            return text.rstrip()
        text = text[:-1]
    return ""


def parse_file(data):
    """Прочитати файл (байти) -> {'format', 'rows': [(назва, id, тип)], 'bad': [(рядок, причина)]}."""
    rows = _sniff_rows(_decode(data))
    if not rows:
        raise ContactImportError("файл порожній")
    header, body = rows[0], rows[1:]
    fmt = detect_format(header)
    if fmt == "radioid":
        raise ContactImportError(RADIOID_HINT)
    if fmt is None:
        raise ContactImportError("формат не впізнано. Колонки у файлі: %s. Тут імпортуються контакти AnyTone CPS і TYT CPS; "
                                 "файли OpenGD77 CPS -- кнопкою «Імпорт CSV у документ...» вище." % ", ".join(h.strip() for h in header[:12]))
    ci, cs, cn, ct = (_col(header, k) for k in ("id", "callsign", "name", "type"))
    if ci is None:
        raise ContactImportError("у файлі нема колонки з номером (Radio ID / Call ID)")
    out, bad = [], []
    get = lambda r, i: r[i].strip() if (i is not None and i < len(r)) else ""   # noqa: E731
    for n, r in enumerate(body, start=2):
        raw_id = get(r, ci)
        try:
            ident = int(raw_id)
        except ValueError:
            bad.append((n, "номер «%s» не число" % raw_id))
            continue
        if not 1 <= ident <= ID_MAX:
            bad.append((n, "номер %d поза межами 1..%d" % (ident, ID_MAX)))
            continue
        ctype = call_type(get(r, ct))
        if fmt == "anytone":
            call, nm = get(r, cs), get(r, cn)
            name = nm if ctype != 1 else ("%s %s" % (call, nm) if call else nm)
        else:
            name = get(r, cn)
        name = fit_name(name) or fit_name(get(r, cs)) or str(ident)
        out.append((name, ident, ctype))
    return {"format": fmt, "rows": out, "bad": bad}


def plan(img, rows):
    """Що саме додамо: {'add': [(назва, id, тип)], 'dup': n, 'renamed': n, 'no_room': n, 'free': n}. Документ не змінюється."""
    existing = te.contact_rows(img)
    have = {(did, ty) for _s, _n, did, ty, _ts in existing}
    names = {n for _s, n, _d, _t, _ts in existing}
    free = cl.CP_CONTACTS_MAX - len(existing)
    add, dup, renamed, no_room = [], 0, 0, 0
    for name, ident, ctype in rows:
        if (ident, ctype) in have:
            dup += 1
            continue
        if len(add) >= free:
            no_room += 1
            continue
        final, k = name, 2
        while final in names:
            suffix = " %d" % k
            final = fit_name(name, NAME_LIMIT - len(suffix)) + suffix
            k += 1
        if final != name:
            renamed += 1
        have.add((ident, ctype))
        names.add(final)
        add.append((final, ident, ctype))
    return {"add": add, "dup": dup, "renamed": renamed, "no_room": no_room, "free": free}


def apply(img, add, dp):
    """Додати контакти однією правкою (table_edit -> cps_csv.import_csv). Повертає ImportResult; помилки -- te.TableEditError."""
    hdr, tab_rows = te.tables_of(img, dp)["contacts"]
    for name, ident, ctype in add:
        tab_rows.append(["", str(int(ident)), te.CONTACT_TYPE_NAMES[ctype], "Disabled", name])
    return te._run(img, {"contacts": (hdr, tab_rows)}, dp)


def summary(parsed, pl):
    """Короткий звіт для вікна підтвердження і журналу."""
    lines = ["Формат: %s. Рядків з контактами: %d." % (FORMAT_LABELS[parsed["format"]], len(parsed["rows"]))]
    lines.append("Буде додано: %d (вільних місць було %d)." % (len(pl["add"]), pl["free"]))
    if pl["dup"]:
        lines.append("Уже є в документі (той самий номер і тип): %d -- пропущено." % pl["dup"])
    if pl["renamed"]:
        lines.append("Назву зайнято, додано номер у кінці: %d." % pl["renamed"])
    if pl["no_room"]:
        lines.append("Не вмістилось (у кодплазі до %d контактів): %d." % (cl.CP_CONTACTS_MAX, pl["no_room"]))
    if parsed["bad"]:
        lines.append("Пропущено рядків з помилками: %d (перший: рядок %d, %s)." % (len(parsed["bad"]), parsed["bad"][0][0], parsed["bad"][0][1]))
    return "\n".join(lines)
