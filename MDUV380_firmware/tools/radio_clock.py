#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""radio_clock.py -- R150: поставити годинник рації за часом комп'ютера (UTC) однією командою по USB.

Прошивка вже вміє: usb_com.c, cpsHandleCommand, 'C' 6 7 -- memcpy(&uiDataGlobal.dateTimeSecs, &com_requestbuffer[3], 4) (STM32 little-endian),
потім daytimeThemeChangeUpdate (денна/нічна тема), setRtc_custom (апаратний RTC) і скидання прогнозів супутників. dateTimeSecs -- секунди UTC
від 1970 (супутники рахують через gmtime). Місцевий час рація показує за власним часовим поясом з меню.
Команда нічого не пише у флеш кодплага й рацію не перезавантажує.

  python3 radio_clock.py [--port COMx]
"""
import argparse
import struct
import sys
import time
import os

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

CMD_SET_TIME = (6, 7)


def time_request(utc_secs):
    """Байти запиту: 'C', 6, 7, секунди UTC (uint32, little-endian)."""
    secs = int(utc_secs)
    if not 0 <= secs <= 0xFFFFFFFF:
        raise ValueError("час поза межами uint32: %r" % utc_secs)
    return bytes([ord("C")]) + bytes(CMD_SET_TIME) + struct.pack("<I", secs)


def set_radio_time(link, utc_secs=None, clock=time.time, wait=0.3):
    """Надіслати час у рацію (link -- cps_link.CpsLink). Повертає секунди UTC, що пішли в рацію.
    Відповідь на 'C' -- один байт; її відсутність не помилка (так само, як cps_restore._send_c)."""
    secs = int(clock() if utc_secs is None else utc_secs)
    ser = link.ser
    old = getattr(ser, "timeout", None)
    try:
        ser.timeout = wait
    except Exception:  # noqa: BLE001
        old = None
    try:
        ser.reset_input_buffer()
        ser.write(time_request(secs))
        ser.flush()
        ser.read(1)
    finally:
        if old is not None:
            ser.timeout = old
    return secs


def main(argv=None):
    import cps_link as cps
    ap = argparse.ArgumentParser(description="Поставити годинник рації за часом цього комп'ютера (UTC).")
    ap.add_argument("--port")
    a = ap.parse_args(argv)
    ser = cps.open_radio(a.port)
    try:
        secs = set_radio_time(cps.CpsLink(ser))
    finally:
        ser.close()
    print("Час у рації: %s UTC" % time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(secs)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
