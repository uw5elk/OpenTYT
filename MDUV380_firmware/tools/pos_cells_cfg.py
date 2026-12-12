# -*- coding: utf-8 -*-
"""R132-POSCELLS: блок «Позиції» (custom-data тип 22) -- 8 комірок «Моя позиція». Без Tk і без рації.

Формат дзеркалить application/include/functions/pos_cells.h (130 Б):
  [0]      версія (1)
  [1]      індекс активної комірки 0..7, 0xFF -- активної нема
  [2..129] 8 x { char name[8] (cp1251, хвіст 0x00); uint32 lat LE; uint32 lon LE }
Координата -- «fixed32» стокового OpenGD77: біт 31 -- знак, біти 30..23 -- цілі градуси, біти 22..0 -- дробова
частина в кроках 1e-5 градуса (0..99999). Порожня комірка: lat = 0x7F000000, lon = 0.
Прошивка дзеркалить активну комірку у стокову «Локацію» при запуску рації (тож після запису з ПК потрібен перезапуск).
"""
import re
import struct

TYPE_POS_CELLS = 22          # CODEPLUG_CUSTOM_DATA_TYPE_POS_CELLS (codeplug.h)
VERSION = 1
COUNT = 8
NAME_LEN = 8
NONE = 0xFF
EMPTY_LAT = 0x7F000000
PAYLOAD_LEN = 2 + COUNT * (NAME_LEN + 8)      # = 130
SCALE = 100000


class PosCellError(ValueError):
    """Значення комірки не годиться -- пояснення словами."""


def to_fixed32(value, max_deg):
    """Градуси (рядок з крапкою/комою або число) -> fixed32. Крок 1e-5°; ±max_deg включно (на межі -- без дробу)."""
    if isinstance(value, str):
        t = value.strip().replace(",", ".")
        if not re.fullmatch(r"[+-]?\d+(\.\d*)?|[+-]?\.\d+", t):
            raise PosCellError("«%s» -- не число" % value)
        neg = t.startswith("-")
        t = t.lstrip("+-")
        whole, _, frac = t.partition(".")
        whole = int(whole or "0")
        frac = (frac + "00000")[:5] if frac else "00000"
        # зайві знаки після 5-го відкидаємо з округленням до найближчого кроку
        full = (t.partition(".")[2] or "")
        dec = int(frac)
        if len(full) > 5 and int(full[5]) >= 5:
            dec += 1
            if dec >= SCALE:
                dec -= SCALE
                whole += 1
    else:
        v = float(value)
        neg = v < 0
        a = round(abs(v) * SCALE)
        whole, dec = divmod(int(a), SCALE)
    if whole > max_deg or (whole == max_deg and dec != 0):
        raise PosCellError("значення поза межами ±%d°" % max_deg)
    if neg and whole == 0 and dec == 0:
        neg = False
    return (0x80000000 if neg else 0) | (whole << 23) | dec


def from_fixed32(v):
    """fixed32 -> (знак, цілі, дріб у кроках 1e-5)."""
    return (-1 if v & 0x80000000 else 1), (v & 0x7FFFFFFF) >> 23, v & 0x7FFFFF


def fixed32_text(v, decimals=5):
    sign, whole, dec = from_fixed32(v)
    s = "%d.%05d" % (whole, dec)
    if decimals < 5:
        s = s[:len(s) - (5 - decimals)]
    return ("-" if sign < 0 and (whole or dec) else "") + s


def _part_valid(v, max_deg):
    whole, dec = (v & 0x7FFFFFFF) >> 23, v & 0x7FFFFF
    if dec >= SCALE or whole > max_deg:
        return False
    return whole < max_deg or dec == 0


def coords_valid(lat, lon):
    return lat != EMPTY_LAT and _part_valid(lat, 90) and _part_valid(lon, 180)


def empty_cell():
    return {"name": "", "lat": EMPTY_LAT, "lon": 0}


def default_state():
    return {"active": NONE, "cells": [empty_cell() for _ in range(COUNT)]}


def parse_payload(payload):
    """Байти блоку -> {"active": 0..7|0xFF, "cells": [{"name","lat","lon"} x8]}; None -- довжина/версія не та."""
    if payload is None or len(payload) != PAYLOAD_LEN or payload[0] != VERSION:
        return None
    st = {"active": payload[1] if payload[1] < COUNT else NONE, "cells": []}
    for i in range(COUNT):
        o = 2 + i * 16
        raw = bytes(payload[o:o + NAME_LEN])
        lat, lon = struct.unpack_from("<II", payload, o + NAME_LEN)
        if not coords_valid(lat, lon):
            lat, lon = EMPTY_LAT, 0
        end = raw.find(b"\x00")
        name = raw[:end if end >= 0 else NAME_LEN].decode("cp1251", errors="replace")
        st["cells"].append({"name": name, "lat": lat, "lon": lon})
    if st["active"] != NONE and st["cells"][st["active"]]["lat"] == EMPTY_LAT:
        st["active"] = NONE
    return st


def build_payload(state):
    """Стан -> 130 байтів. Порожня активна комірка або індекс поза 0..7 -> «активної нема»."""
    cells = state["cells"]
    if len(cells) != COUNT:
        raise PosCellError("комірок має бути %d" % COUNT)
    act = state.get("active", NONE)
    out = bytearray([VERSION, act if (isinstance(act, int) and 0 <= act < COUNT and cells[act]["lat"] != EMPTY_LAT) else NONE])
    for c in cells:
        try:
            raw = c["name"].encode("cp1251")
        except UnicodeEncodeError:
            raise PosCellError("назва «%s»: є символ, якого нема в cp1251" % c["name"])
        if len(raw) > NAME_LEN:
            raise PosCellError("назва «%s»: %d байт(ів), ліміт %d" % (c["name"], len(raw), NAME_LEN))
        if c["lat"] == EMPTY_LAT:
            lat, lon = EMPTY_LAT, 0
        else:
            if not coords_valid(c["lat"], c["lon"]):
                raise PosCellError("координати комірки «%s» поза межами" % c["name"])
            lat, lon = c["lat"], c["lon"]
        out += raw.ljust(NAME_LEN, b"\x00") + struct.pack("<II", lat, lon)
    assert len(out) == PAYLOAD_LEN
    return bytes(out)


def validate_cell(name, lat_text, lon_text):
    """Поля рядка панелі -> {"name","lat","lon"}; порожні широта й довгота = порожня комірка. Кидає PosCellError."""
    lat_t, lon_t = (lat_text or "").strip(), (lon_text or "").strip()
    if not lat_t and not lon_t:
        if name.strip():
            raise PosCellError("назва без координат: заповни широту й довготу або очисти назву")
        return empty_cell()
    if not lat_t or not lon_t:
        raise PosCellError("потрібні і широта, і довгота")
    try:
        lat = to_fixed32(lat_t, 90)
    except PosCellError as e:
        raise PosCellError("широта: %s" % e)
    try:
        lon = to_fixed32(lon_t, 180)
    except PosCellError as e:
        raise PosCellError("довгота: %s" % e)
    if lat == EMPTY_LAT:
        raise PosCellError("широта: недопустиме значення")
    name = name.strip()
    try:
        raw = name.encode("cp1251")
    except UnicodeEncodeError:
        raise PosCellError("назва «%s»: є символ, якого нема в cp1251" % name)
    if len(raw) > NAME_LEN:
        raise PosCellError("назва «%s»: %d байт(ів), ліміт %d" % (name, len(raw), NAME_LEN))
    return {"name": name, "lat": lat, "lon": lon}
