# -*- coding: utf-8 -*-
"""Кімнати WIRES-X (YSF, 2026-12-25): обрані (до 10) й останні (до 5) -- custom-data блок 24, ДЗЕРКАЛО wiresx_rooms.h / wiresx_rooms.c.

Формат блоку (319 Б): [0] версія 1; [1] скільки обраних 0..10; [2] скільки останніх 0..5; [3] 0;
далі 10 записів обраних і 5 записів останніх, кожен 21 Б: номер кімнати 5 Б ASCII + назва 16 Б ASCII, доповнені пропусками.
Прошивка: блок нема, версія не та або лічильники поза межами -- порожній блок (wxrValid / wxrLoad). Символи поза 0x20..0x7E читаються як пропуск.
Рація сама дописує «останні» при кожному підключенні до кімнати й міняє «обрані» кнопкою на екрані WIRES-X; тут -- ті самі дані в документі."""

TYPE_WIRESX_ROOMS = 24          # CODEPLUG_CUSTOM_DATA_TYPE_WIRESX_ROOMS (codeplug.h): явне число
VERSION = 1
FAV_MAX = 10
REC_MAX = 5
ID_LEN = 5                      # WX_ROOM_ID_LEN (ysf_wiresx.h)
NAME_LEN = 16                   # WX_ROOM_NAME_LEN
ENTRY = ID_LEN + NAME_LEN
HDR = 4
PAYLOAD_LEN = HDR + (FAV_MAX + REC_MAX) * ENTRY     # 319


class WiresxRoomsError(ValueError):
    pass


def default_state():
    return {"fav": [], "recent": []}


def _take(raw):
    """Як take() у прошивці: друковані ASCII, решта -- пропуск; хвостові пропуски геть."""
    return "".join(chr(c) if 0x20 <= c <= 0x7E else " " for c in raw).rstrip()


def parse_payload(payload):
    """Байти блоку -> {"fav": [(номер, назва)], "recent": [...]}. Пошкоджений / чужий блок -> порожній стан (так робить і прошивка)."""
    blk = bytes(payload or b"")
    if len(blk) < PAYLOAD_LEN or blk[0] != VERSION or blk[1] > FAV_MAX or blk[2] > REC_MAX:
        return default_state()

    def entries(start, n):
        out = []
        for i in range(n):
            e = blk[HDR + (start + i) * ENTRY:HDR + (start + i + 1) * ENTRY]
            out.append((_take(e[:ID_LEN]), _take(e[ID_LEN:])))
        return out
    return {"fav": entries(0, blk[1]), "recent": entries(FAV_MAX, blk[2])}


def check_room(room_id, name):
    """(номер, назва) після перевірки: номер -- 5 цифр (номер кімнати WIRES-X, напр. 21474), назва -- до 16 знаків латиницею / ASCII
    (рація показує назву кімнати так, як її дав вузол; кирилиці там нема). Помилка -- WiresxRoomsError."""
    rid = str(room_id).strip()
    nm = str(name).strip()
    if not (len(rid) == ID_LEN and rid.isdigit()):
        raise WiresxRoomsError("номер кімнати -- рівно %d цифр (напр. 21474), а не %r" % (ID_LEN, room_id))
    if len(nm) > NAME_LEN:
        raise WiresxRoomsError("назва -- до %d знаків, а не %d" % (NAME_LEN, len(nm)))
    if any(not (0x20 <= ord(c) <= 0x7E) for c in nm):
        raise WiresxRoomsError("назва -- лише латиниця, цифри й знаки ASCII (рація інших не покаже): %r" % nm)
    return rid, nm


def build_payload(state):
    """Стан -> 319 байтів блоку. Дублікати номерів серед обраних не допускаються (рація шукає обрану кімнату за номером)."""
    fav, rec = list(state.get("fav", [])), list(state.get("recent", []))
    if len(fav) > FAV_MAX:
        raise WiresxRoomsError("обраних кімнат -- до %d" % FAV_MAX)
    if len(rec) > REC_MAX:
        raise WiresxRoomsError("останніх кімнат -- до %d" % REC_MAX)
    seen = set()
    for rid, _nm in fav:
        if rid in seen:
            raise WiresxRoomsError("кімната %s серед обраних двічі" % rid)
        seen.add(rid)
    blk = bytearray(b" " * PAYLOAD_LEN)
    blk[0], blk[1], blk[2], blk[3] = VERSION, len(fav), len(rec), 0

    def put(i, rid, nm, strict):
        if strict:
            rid, nm = check_room(rid, nm)
        # «Останні» пише сама рація; CPS їх лише показує/очищає -- переносимо як є (лише друковані ASCII, як читає прошивка), без перевірки
        e = "".join(c if 0x20 <= ord(c) <= 0x7E else " " for c in (str(rid)[:ID_LEN].ljust(ID_LEN) + str(nm)[:NAME_LEN].ljust(NAME_LEN)))
        blk[HDR + i * ENTRY:HDR + (i + 1) * ENTRY] = e.encode("ascii")
    for i, (rid, nm) in enumerate(fav):
        put(i, rid, nm, True)
    for i, (rid, nm) in enumerate(rec):
        put(FAV_MAX + i, rid, nm, False)
    return bytes(blk)


def same_state(a, b):
    """Чи однакові два стани з погляду рації (обрані й останні, порядок важить; хвостові пропуски не важать)."""
    def norm(st):
        return ([(str(r).strip(), str(n).strip()) for r, n in st.get("fav", [])], [(str(r).strip(), str(n).strip()) for r, n in st.get("recent", [])])
    return norm(a) == norm(b)
