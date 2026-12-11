#!/usr/bin/env python3
# R129-CRC: еталонна перевірка CRC-9 / CRC-32 блоків confirmed rate-3/4 за формулою RadioFoundry
# (ETSI TS 102 361-1 B.3.9, B.3.10 -- поділом поліномів, незалежно від C-коду прошивки).
#
# Функції polymod / crc9 / crc32 / ccitt нижче взято з RadioFoundry:
#   SPDX-License-Identifier: MIT
#   Copyright (c) 2026 The RadioFoundry Authors
#   https://github.com/RadioFoundry/RadioFoundry/blob/642ef6c9ae74/tests/host/dmr_ip_vectors.py
#
# Запуск: python3 MDUV380_firmware/tools/crc_ref_check.py
#   -- звіряє ефірні блоки стокової TYT із запису BBD_0004 (2026-10-04, ті самі байти, що в
#      tests/test_dmr_sms_replay.c) з формулою RF і показує, яке пакування CRC-9 у стокової.
#   Код виходу 0 -- заголовок і CRC-32 стокової сходяться з формулою RF. CRC-9 стокової не за ETSI (R129-CRC) -- показується, не провал.
#   --mmdvm ЛОГ -- розбір логу MMDVMHost (FileLevel=1): як запаковано CRC-9 у кожному confirmed-блоці (за RF / реверс / жодне).

import sys


# ---- запозичено з RadioFoundry (MIT), без змін логіки ---------------------------------------
def polymod(m, g, gdeg):
    while m.bit_length() > gdeg:
        m ^= g << (m.bit_length() - 1 - gdeg)
    return m


def crc9(data, serial):
    bits = ''.join(f'{b:08b}' for b in data) + f'{serial:07b}'
    M = int(bits, 2)
    G = (1 << 9) | (1 << 6) | (1 << 4) | (1 << 3) | 1
    r = polymod(M << 9, G, 9)
    return r ^ 0x1FF


def crc32(data):
    d = bytearray(data)
    if len(d) % 2:
        d.append(0)
    sw = bytearray()
    for i in range(0, len(d), 2):
        sw += bytes([d[i + 1], d[i]])
    M = int.from_bytes(sw, 'big') if sw else 0
    G = 0x104C11DB7
    return polymod(M << 32, G, 32)


def ccitt(b10, mask):
    M = int.from_bytes(b10, 'big')
    r = polymod(M << 16, 0x11021, 16)
    return (r ^ 0xFFFF) ^ mask
# ---- кінець запозиченого ------------------------------------------------------------------


MASK_R12 = 0x0F0
MASK_R34 = 0x1FF


def crc9_masked(data, serial, mask):
    """CRC-9 блока за B.3.10: інверсія (уже в crc9) і маска швидкості."""
    return crc9(data, serial) ^ mask


def rev9(v):
    """9-бітний реверс (так пакує наша прошивка до R129: «БІТ-РЕВЕРСНУТИЙ»)."""
    return int(f'{v:09b}'[::-1], 2)


def pack_rf(serial, c9):
    """Пакування RF / ETSI: octet0 = DBSN<<1 | crc9>>8, octet1 = crc9 & 0xFF."""
    return bytes([((serial & 0x7F) << 1) | ((c9 >> 8) & 1), c9 & 0xFF])


def pack_old(serial, c9):
    """Пакування прошивки до R129 (confirmed_block_fill_r34): біти CRC-9 реверсовані."""
    return pack_rf(serial, rev9(c9))


def r34_packet(payload, serial0=0):
    """Блоки rate-3/4 за RF: дані + pad до (16*n - 4), CRC-32 LE в кінці, CRC-9 маска 0x1FF.
    Повертає (pad, список 18-байтних блоків)."""
    dl = 16
    nb = (len(payload) + 4 + dl - 1) // dl
    pad = nb * dl - 4 - len(payload)
    data = bytes(payload) + bytes(pad)
    data += crc32(data).to_bytes(4, 'little')
    out = []
    for k in range(nb):
        d = data[k * dl:(k + 1) * dl]
        out.append(pack_rf(serial0 + k, crc9_masked(d, serial0 + k, MASK_R34)) + d)
    return pad, out


# ---- вектори RF (вивід tests/host/dmr_ip_vectors.py на 642ef6c9ae74) ----------------------
# crc9: 5 наборів (без маски, лише інверсія -- як друкує dmr_ip_vectors.py)
RF_CRC9 = [
    (bytes(10), 0),
    (bytes(range(10)), 0),
    (bytes(range(10)), 5),
    (bytes([0xFF] * 16), 127),
    (bytes(range(22)), 3),
]

# ---- BBD_0004: стокова 0x26EA29 -> форк 0x26EA0F, CONFIRMED rate-3/4, 4 блоки, pad 12 -------
BBD0004_HDR = bytes([0x43, 0x4c, 0x26, 0xea, 0x0f, 0x26, 0xea, 0x29, 0x84, 0x08, 0xa8, 0x51])
BBD0004_BLOCKS = [
    bytes([0x01, 0xee, 0x45, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00, 0x00, 0x40, 0x11, 0x8e, 0x38, 0x0c, 0x26, 0xea, 0x29]),
    bytes([0x02, 0x3a, 0x0c, 0x26, 0xea, 0x0f, 0x0f, 0xa7, 0x0f, 0xa7, 0x00, 0x1c, 0x6f, 0xc9, 0x00, 0x12, 0xe0, 0x00]),
    bytes([0x05, 0x7a, 0x99, 0x04, 0x0d, 0x00, 0x0a, 0x00, 0x48, 0x00, 0x65, 0x00, 0x6c, 0x00, 0x6c, 0x00, 0x6f, 0x00]),
    bytes([0x07, 0xb2, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xec, 0xfc, 0x3c, 0xeb]),
]


def check_bbd0004(verbose=True):
    ok = True
    hdr_ok = ccitt(BBD0004_HDR[:10], 0xCCCC) == int.from_bytes(BBD0004_HDR[10:12], 'big')
    if verbose:
        print(f'BBD_0004 заголовок: CRC-CCITT {"OK" if hdr_ok else "НЕ ЗБІГ"}; '
              f'pad={BBD0004_HDR[1] & 0x0F} блоків={BBD0004_HDR[8] & 0x7F} N(S)={(BBD0004_HDR[9] >> 4) & 7}')
    ok &= hdr_ok
    rf9 = old9 = 0
    for k, blk in enumerate(BBD0004_BLOCKS):
        serial = blk[0] >> 1
        air9 = ((blk[0] & 1) << 8) | blk[1]
        want = crc9_masked(blk[2:], serial, MASK_R34)
        m_rf = pack_rf(serial, want) == blk[:2]
        m_old = pack_old(serial, want) == blk[:2]
        rf9 += m_rf
        old9 += m_old
        if verbose:
            print(f'  блок {k}: DBSN={serial} CRC-9 в ефірі 0x{air9:03x}; RF (маска 0x1FF, без реверсу) 0x{want:03x} '
                  f'{"ЗБІГ" if m_rf else "НІ"}; пакування до R129 (реверс) {"ЗБІГ" if m_old else "НІ"}')
    data = b''.join(b[2:] for b in BBD0004_BLOCKS)
    c32_air = int.from_bytes(data[-4:], 'little')
    c32_rf = crc32(data[:-4])
    c32_ok = c32_air == c32_rf
    if verbose:
        print(f'  CRC-32 (пари переставлені, init 0, без інверсії, LE, разом із pad): ефір 0x{c32_air:08x}, '
              f'RF 0x{c32_rf:08x} {"ЗБІГ" if c32_ok else "НІ"}')
        print(f'  Підсумок: CRC-9 за RF -- {rf9}/{len(BBD0004_BLOCKS)}, за пакуванням до R129 -- {old9}/{len(BBD0004_BLOCKS)}; '
              f'CRC-32 -- {"так" if c32_ok else "ні"}')
    ok &= c32_ok
    # CRC-9 стокової не за ETSI (R129-CRC: не зводиться до «CRC-9 ^ стала» з жодним поліномом 9-го степеня) -- лише показуємо, не провал.
    # Відтворити дані + CRC-32 стокової за RF -- байт-у-байт (октети 2..17 кожного блока).
    payload = data[:-4 - (BBD0004_HDR[1] & 0x0F)]
    pad, rebuilt = r34_packet(payload)
    same = (pad == (BBD0004_HDR[1] & 0x0F)) and [b[2:] for b in rebuilt] == [b[2:] for b in BBD0004_BLOCKS]
    if verbose:
        print(f'  Дані й CRC-32, зібрані за RF із тексту стокової: {"байт-у-байт як в ефірі" if same else "ВІДРІЗНЯЮТЬСЯ"}')
        if rf9 == 0 and old9 == 0:
            print('  CRC-9 стокової TYT не за ETSI і не за нашим старим реверсом -- стокова як еталон CRC-9 не годиться (інформація).')
    ok &= same
    return ok


def check_mmdvm_log(path):
    """Розбір логу MMDVMHost (FileLevel=1): для блоків confirmed-пакетів перевірити CRC-9 за RF
    (без реверсу) і за пакуванням до R129 (реверс). Unconfirmed rate-1/2 блоки CRC-9 не мають -- пропуск."""
    import re
    hexre = re.compile(r'\b[0-9A-F]{4}:\s+((?:[0-9A-F]{2} )+)')
    lines = open(path, encoding='utf-8', errors='replace').read().splitlines()
    direction, confirmed, i = '?', False, 0
    stats = {}
    while i < len(lines):
        ln = lines[i]
        m = re.search(r'received (RF|network) data header from (\S+) to (\S+)', ln)
        if m:
            direction = f'{m.group(1)} {m.group(2)}->{m.group(3)}'
        if 'Confirmed Data Header' in ln:
            confirmed = True
        elif 'Unconfirmed Data Header' in ln or 'Response Data Header' in ln:
            confirmed = False
        m = re.search(r'Data (1/2|3/4)\s*$', ln)
        if m:
            n = 12 if m.group(1) == '1/2' else 18
            raw = []
            j = i + 1
            while j < len(lines) and len(raw) < n:
                h = hexre.search(lines[j])
                if not h:
                    break
                raw += [int(x, 16) for x in h.group(1).split()]
                j += 1
            i = j
            if len(raw) < n or not confirmed:
                continue
            blk = bytes(raw[:n])
            mask = MASK_R12 if n == 12 else MASK_R34
            serial = blk[0] >> 1
            want = crc9_masked(blk[2:], serial, mask)
            kind = 'RF' if pack_rf(serial, want) == blk[:2] else ('реверс' if pack_old(serial, want) == blk[:2] else 'жодне')
            key = (direction, m.group(1))
            stats.setdefault(key, {'RF': 0, 'реверс': 0, 'жодне': 0})[kind] += 1
            print(f'  {direction:32s} {m.group(1)} DBSN={serial:3d} {blk.hex()} -> {kind}')
            continue
        i += 1
    print('Підсумок по напрямках (confirmed-блоки):')
    for (d, r), s in stats.items():
        print(f'  {d} rate {r}: за RF {s["RF"]}, за реверсом {s["реверс"]}, жодне {s["жодне"]}')
    return stats


def main():
    if len(sys.argv) == 3 and sys.argv[1] == '--mmdvm':
        check_mmdvm_log(sys.argv[2])
        return 0
    print('Вектори RF (crc9, як друкує dmr_ip_vectors.py):')
    for d, s in RF_CRC9:
        print('  crc9', d.hex(), s, hex(crc9(d, s)))
    good = check_bbd0004()
    print('РЕЗУЛЬТАТ:', 'заголовок і CRC-32 стокової = формула RF' if good else 'РОЗБІЖНІСТЬ CRC-32 / заголовка зі стоковою')
    return 0 if good else 1


if __name__ == '__main__':
    sys.exit(main())
