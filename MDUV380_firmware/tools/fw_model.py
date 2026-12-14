#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R144-5W: під яку модель рації зібрано .bin прошивки (5 Вт чи 10 Вт Plus).

Ознака -- рядок USB-продукту, який прошивка несе в собі (USB_DEVICE/App/usbd_desc.c, USBD_PRODUCT_STRING_FS). Модель
підключеної рації звідси НЕ визначається: її вибирає людина (radioType 8/10 у usb_com.c -- це тип дисплея, не потужність).
Модуль без Tk і без залежностей: ним користуються CPS («Прошивка») і CI (перевірка вбудованих прошивок).

    python fw_model.py 5w openuv380-5w.bin 10w openuv380-10w.bin     # код 1, якщо файла нема або модель не та
"""
import sys

MODEL_5W = "5w"
MODEL_10W = "10w"
MODELS = (MODEL_5W, MODEL_10W)

NAMES = {MODEL_5W: "MD-UV390 5 Вт", MODEL_10W: "MD-UV390 Plus 10 Вт"}
CHOICE_LABELS = {MODEL_5W: "5 Вт", MODEL_10W: "10 Вт (Plus)"}
BUNDLED_PATTERNS = {MODEL_5W: "openuv380-5w*.bin", MODEL_10W: "openuv380-10w*.bin"}
# Рядки не є підрядками один одного: між «OpenMDUV380» і « Transceiver» у 10 Вт стоїть «Plus 10W».
USB_STRINGS = {MODEL_5W: b"OpenMDUV380 Transceiver", MODEL_10W: b"OpenMDUV380Plus 10W Transceiver"}

# Підсумок check(): чи можна прошивати .bin за вибраної моделі.
OK = "ok"                  # рядок у файлі відповідає вибору
NO_CHOICE = "no_choice"    # модель не вибрано -- не прошивати
WRONG = "wrong"            # файл зібрано під іншу модель (або в ньому обидва рядки) -- не прошивати
UNKNOWN = "unknown"        # жодного рядка -- лише з окремим явним підтвердженням


def models_in(data):
    """Моделі, рядки яких є у вмісті файла (порожньо, одна або -- для зіпсованого чи склеєного файла -- обидві)."""
    return tuple(m for m in MODELS if USB_STRINGS[m] in data)


def check(model, data):
    if model not in MODELS:
        return NO_CHOICE
    found = models_in(data)
    if not found:
        return UNKNOWN
    return OK if found == (model,) else WRONG


def describe(data):
    """Коротко, що за файл: «MD-UV390 5 Вт», «обидві моделі одразу» або «модель невідома»."""
    found = models_in(data)
    if not found:
        return "модель невідома"
    if len(found) > 1:
        return "обидві моделі одразу"
    return NAMES[found[0]]


def main(argv):
    if not argv or len(argv) % 2:
        print("використання: fw_model.py <5w|10w> <файл.bin> [<5w|10w> <файл.bin> ...]", file=sys.stderr)
        return 2
    bad = 0
    for model, path in zip(argv[0::2], argv[1::2]):
        try:
            with open(path, "rb") as f:
                data = f.read()
        except OSError as e:
            print("ПОМИЛКА: %s: %s" % (path, e), file=sys.stderr)
            bad += 1
            continue
        status = check(model, data)
        if status == OK:
            print("OK: %s -- %s" % (path, NAMES[model]))
        else:
            print("ПОМИЛКА: %s: очікувалась модель %s, у файлі: %s (%s)" % (path, model, describe(data), status), file=sys.stderr)
            bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    for _s in (sys.stdout, sys.stderr):     # Windows-раннер CI: типове кодування cp1252
        try:
            _s.reconfigure(encoding="utf-8")
        except (AttributeError, ValueError):
            pass
    sys.exit(main(sys.argv[1:]))
