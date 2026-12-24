#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""YSF етап 0: керування вимірювальною прошивкою (ENABLE_YSF_PROBE) з ПК.

Рація підключена USB-кабелем як для CPS (порт 1FC9:0094). На рації -- канал DMR (для передачі -- симплекс),
SFR вимкнено, кнопок не чіпати. PTT або зміна каналу зупиняють пробу.

    python3 ysf_probe.py status
    python3 ysf_probe.py rx -s 20                  # запис прийому 20 с -> ysf_rx_ГГГГММДД_ГГХХСС.wav + .txt
    python3 ysf_probe.py tx --call UR0ABC -s 5     # тестова передача YSF DN 5 с (тиша, позивний, DG-ID 0)
    python3 ysf_probe.py tx --call UR0ABC --dgid 10 --dev 2600
    python3 ysf_probe.py tx --call UR0ABC --dry    # без PA і без передачі AT1846S: лише перевірка слотів
    python3 ysf_probe.py stop
    python3 ysf_probe.py rid                       # Radio ID цієї рації

Протокол -- опкод CPS 'C' 0xB9, формат -- application/source/functions/ysf_probe.c.
Скрипт НЕ шле ['C', 0] («показати CPS»).
"""
import argparse
import struct
import sys
import time
import wave

APP_VID, APP_PID = 0x1FC9, 0x0094
OPCODE = 0xB9
HDR = 64
HALF = 512
FS = 8000

RES = {0: "гаразд", 1: "зайнято", 2: "канал не DMR -- вибери DMR-канал", 3: "канал не симплекс (RX != TX)",
       4: "рація передає", 5: "неправильні параметри", 6: "проба вже працює (спершу stop)", 7: "не задано позивний"}
STATE = {0: "чекає", 1: "запис прийому", 2: "передача", 3: "кінець передачі"}
WHY = {0: "-", 1: "час вийшов", 2: "стоп з ПК", 3: "PTT", 4: "змінено канал/режим", 5: "сторож (немає переривань HR-C6000)",
       6: "передачу завершено"}


class ProbeError(Exception):
    pass


def find_port():
    from serial.tools import list_ports
    for p in list_ports.comports():
        if p.vid == APP_VID and p.pid == APP_PID:
            return p.device
    return None


def _read_exact(ser, n, timeout=1.0):
    out = b""
    t0 = time.time()
    while len(out) < n:
        chunk = ser.read(n - len(out))
        if chunk:
            out += chunk
        elif time.time() - t0 > timeout:
            break
    return out


def parse_hdr(b):
    h = {}
    h["ver"], h["sub"], h["res"], h["state"], h["why"], h["nrec"], h["phase"], h["dry"] = b[0:8]
    (h["halves"], h["overruns"], h["half_fixes"], h["restarts"], h["isr_cyc_max"], h["isr_cyc_avg"],
     h["tx_slots"], h["tx_underruns"], h["tx_n"]) = struct.unpack_from("<9I", b, 8)
    h["frames_made"], h["frames_total"] = struct.unpack_from("<HH", b, 44)
    h["reg34"], h["reg81"], h["mod2"], h["mod1"], h["txmod2"], h["txmod1"], h["pa"], h["ring"] = b[48:56]
    h["freq"], h["elapsed_ms"] = struct.unpack_from("<II", b, 56)
    return h


def cmd(ser, payload):
    ser.write(bytes([ord("C"), OPCODE]) + bytes(payload))
    ser.flush()
    first = _read_exact(ser, 1)
    if not first:
        raise ProbeError("рація не відповідає (кабель? прошивка?)")
    if first == b"-":
        raise ProbeError("рація не знає опкоду 0xB9 -- потрібна вимірювальна прошивка YSF (ENABLE_YSF_PROBE)")
    if first != b"C":
        raise ProbeError("несподівана відповідь: %s" % (first + ser.read(64)).hex())
    ln = _read_exact(ser, 2)
    n = (ln[0] << 8) | ln[1]
    body = _read_exact(ser, n, timeout=2.0)
    if len(body) < n or n < HDR:
        raise ProbeError("обірвана відповідь: %d з %d Б" % (len(body), n))
    return parse_hdr(body), body[HDR:]


def show(h):
    print("стан: %s, причина зупинки: %s, частота %.5f МГц, минуло %.1f с" % (
        STATE.get(h["state"], h["state"]), WHY.get(h["why"], h["why"]), h["freq"] / 1e5, h["elapsed_ms"] / 1000))
    print("прийом: половин %d, втрачено %d, виправлень половини %d, перезапусків копії %d, читання половини %.2f мс макс / %.2f мс сер." % (
        h["halves"], h["overruns"], h["half_fixes"], h["restarts"], h["isr_cyc_max"] / 72000, h["isr_cyc_avg"] / 72000))
    print("передача: кадрів %d з %d, слотів %d, недоливів %d, переривань слота %d, PA %d, суха %d" % (
        h["frames_made"], h["frames_total"], h["tx_slots"], h["tx_underruns"], h["tx_n"], h["pa"], h["dry"]))
    print("регістри: 0x34=%02X 0x81=%02X  MOD2/MOD1 DMR %02X/%02X -> YSF %02X/%02X" % (
        h["reg34"], h["reg81"], h["mod2"], h["mod1"], h["txmod2"], h["txmod1"]))


def open_port(port):
    import serial
    port = port or find_port()
    if not port:
        raise ProbeError("рацію не знайдено (USB 1FC9:0094)")
    return serial.Serial(port, 115200, timeout=0.2)


def do_rx(ser, secs, out):
    h, _ = cmd(ser, [1, (secs >> 8) & 0xFF, secs & 0xFF])
    if h["res"] != 0:
        raise ProbeError(RES.get(h["res"], h["res"]))
    halves = {}
    t_end = time.time() + secs + 5
    started = False
    while time.time() < t_end:
        h, data = cmd(ser, [2])
        off = 0
        for _ in range(h["nrec"]):
            seq = struct.unpack_from("<H", data, off)[0]
            halves[seq] = data[off + 2: off + 2 + HALF]
            off += 2 + HALF
        if h["state"] == 1:
            started = True
        elif started and h["ring"] == 0 and h["nrec"] == 0:
            break
        if h["nrec"] == 0:
            time.sleep(0.03)
        sys.stdout.write("\rзаписано половин: %d   " % len(halves))
        sys.stdout.flush()
    print()
    if not halves:
        show(h)
        raise ProbeError("нічого не записано")
    first, last = min(halves), max(halves)
    pcm = bytearray()
    lost = 0
    for q in range(first, last + 1):
        blk = halves.get(q)
        if blk is None:
            lost += 1
            pcm += b"\x00\x00" * (HALF // 2)
            continue
        vals = struct.unpack(">%dh" % (HALF // 2), blk)
        pcm += struct.pack("<%dh" % (HALF // 2), *vals)
    with wave.open(out, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(FS)
        w.writeframes(bytes(pcm))
    with open(out.rsplit(".", 1)[0] + ".txt", "w", encoding="utf-8") as f:
        f.write("halves=%d first=%d last=%d lost_on_pc=%d\n" % (len(halves), first, last, lost))
        for k, v in h.items():
            f.write("%s=%s\n" % (k, v))
    show(h)
    print("WAV: %s (%.1f с), втрачено на ПК: %d половин" % (out, len(pcm) / 2 / FS, lost))


def do_tx(ser, a):
    call = a.call.upper().encode("ascii")[:10].ljust(10, b" ")
    dev = a.dev
    flags = 1 if a.dry else 0
    h, _ = cmd(ser, [4, a.secs, a.dgid, (dev >> 8) & 0xFF, dev & 0xFF, flags] + list(call))
    if h["res"] != 0:
        raise ProbeError(RES.get(h["res"], h["res"]))
    t_end = time.time() + a.secs + 6
    seen = False
    while time.time() < t_end:
        time.sleep(0.25)
        h, _ = cmd(ser, [0])
        if h["state"] in (2, 3):
            seen = True
        elif seen and h["state"] == 0:
            break
        sys.stdout.write("\rкадрів %d з %d, слотів %d   " % (h["frames_made"], h["frames_total"], h["tx_slots"]))
        sys.stdout.flush()
    print()
    show(h)


def main():
    ap = argparse.ArgumentParser(description="YSF етап 0: запис прийому і тестова передача")
    ap.add_argument("--port")
    sp = ap.add_subparsers(dest="cmd", required=True)
    sp.add_parser("status")
    sp.add_parser("stop")
    sp.add_parser("rid")
    r = sp.add_parser("rx")
    r.add_argument("-s", "--secs", type=int, default=20)
    r.add_argument("-o", "--out")
    t = sp.add_parser("tx")
    t.add_argument("--call", required=True)
    t.add_argument("-s", "--secs", type=int, default=5)
    t.add_argument("--dgid", type=int, default=0)
    t.add_argument("--dev", type=int, default=2700)
    t.add_argument("--dry", action="store_true")
    a = ap.parse_args()
    try:
        with open_port(a.port) as ser:
            if a.cmd == "status":
                show(cmd(ser, [0])[0])
            elif a.cmd == "stop":
                show(cmd(ser, [3])[0])
            elif a.cmd == "rid":
                h, d = cmd(ser, [5])
                print("Radio ID:", d[:5].decode("ascii", "replace"))
            elif a.cmd == "rx":
                out = a.out or time.strftime("ysf_rx_%Y%m%d_%H%M%S.wav")
                do_rx(ser, a.secs, out)
            elif a.cmd == "tx":
                do_tx(ser, a)
    except ProbeError as e:
        print("Помилка:", e)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
