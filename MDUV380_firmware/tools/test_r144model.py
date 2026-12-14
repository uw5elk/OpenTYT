#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R144-5W: дві моделі рації -- збірка, визначення моделі за вмістом .bin і обов'язковий вибір у CPS.

  М1  fw_model: визначення моделі за вмістом .bin, рішення check(); рядки збігаються з USB_DEVICE/App/usbd_desc.c.
  М2  fw_model як скрипт (так його кличе CI): правильна пара -- код 0; не та модель, нема файла, нема рядка -- код 1.
  М3  Makefile: типово 10 Вт (build/), RADIO=5w -- без 10W-прапорця (build-5w/), інше значення -- помилка.
  М4  CPS «Прошивка» (Tk під xvfb): без вибору не прошиває; .bin іншої моделі відхиляє; без рядка -- окреме підтвердження;
      вбудована прошивка за вибором; підтвердження називає модель; після успіху -- нагадування про калібрування; вибір не зберігається.

Рацію не чіпає: запис по USB замінено заглушкою. На залізі це нічого не доводить.
"""
import contextlib
import io
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
sys.path.insert(0, HERE)
import fw_model as fwm   # noqa: E402

FAILS = []
N = [0]
B5 = b"\x00" * 64 + b"OpenMDUV380 Transceiver\x00" + b"\xff" * 64
B10 = b"\x00" * 64 + b"OpenMDUV380Plus 10W Transceiver\x00" + b"\xff" * 64
BNONE = b"\x00" * 200
BBOTH = B5 + B10


def check(cond, msg):
    N[0] += 1
    if not cond:
        FAILS.append(msg)
        print("ПРОВАЛ:", msg)


def test_detect():
    check(fwm.models_in(B5) == ("5w",), "М1: 5 Вт за вмістом: %r" % (fwm.models_in(B5),))
    check(fwm.models_in(B10) == ("10w",), "М1: 10 Вт за вмістом: %r" % (fwm.models_in(B10),))
    check(fwm.models_in(BNONE) == (), "М1: без рядка -- порожньо")
    check(fwm.models_in(BBOTH) == ("5w", "10w"), "М1: обидва рядки")
    want = {("5w", B5): fwm.OK, ("10w", B10): fwm.OK, ("5w", B10): fwm.WRONG, ("10w", B5): fwm.WRONG,
            ("5w", BNONE): fwm.UNKNOWN, ("10w", BNONE): fwm.UNKNOWN, ("5w", BBOTH): fwm.WRONG, ("10w", BBOTH): fwm.WRONG}
    for (model, data), st in want.items():
        check(fwm.check(model, data) == st, "М1: check(%s, %s) = %s, є %s" % (model, fwm.describe(data), st, fwm.check(model, data)))
    for nothing in (None, "", "-", "10W", "5"):
        check(fwm.check(nothing, B10) == fwm.NO_CHOICE, "М1: без вибору (%r) -- не прошивати" % (nothing,))
    src = open(os.path.join(FW, "USB_DEVICE", "App", "usbd_desc.c"), encoding="utf-8", errors="replace").read()
    block = src.split("#if defined(PLATFORM_MDUV380)", 1)[1].split("#elif defined(PLATFORM_MD9600)", 1)[0]
    plus, plain = block.split("#else", 1)
    check('"%s"' % fwm.USB_STRINGS["10w"].decode() in plus, "М1: рядок 10 Вт збігається з usbd_desc.c")
    check('"%s"' % fwm.USB_STRINGS["5w"].decode() in plain, "М1: рядок 5 Вт збігається з usbd_desc.c")


def test_cli():
    with tempfile.TemporaryDirectory() as t:
        paths = {}
        for name, data in (("a5.bin", B5), ("a10.bin", B10), ("none.bin", BNONE)):
            paths[name] = os.path.join(t, name)
            with open(paths[name], "wb") as f:
                f.write(data)

        def rc(*argv):
            return subprocess.run([sys.executable, os.path.join(HERE, "fw_model.py")] + list(argv), capture_output=True).returncode

        check(rc("5w", paths["a5.bin"], "10w", paths["a10.bin"]) == 0, "М2: обидві на місці -- код 0")
        check(rc("5w", paths["a10.bin"], "10w", paths["a5.bin"]) == 1, "М2: переплутані -- код 1")
        check(rc("5w", paths["a5.bin"], "10w", os.path.join(t, "нема.bin")) == 1, "М2: однієї нема -- код 1")
        check(rc("10w", paths["none.bin"]) == 1, "М2: без рядка -- код 1")
        check(rc() == 2 and rc("5w") == 2, "М2: без аргументів -- код 2")


def test_makefile():
    if shutil.which("make") is None:
        print("ПРОПУСК: нема make -- М3 не виконано")
        return

    def dry(*args):
        env = {k: v for k, v in os.environ.items() if k not in ("RADIO", "MAKEFLAGS", "MFLAGS", "MAKELEVEL")}
        # -B: показати всі команди, навіть коли об'єкти вже зібрані
        r = subprocess.run(["make", "-n", "-B"] + list(args), cwd=FW, capture_output=True, text=True, errors="replace", env=env)
        return r.returncode, r.stdout + r.stderr

    flag = "-DPLATFORM_VARIANT_UV380_PLUS_10W"
    for args, has, build, target in (((), True, "build/", "openuv380-10w"), (("RADIO=10w",), True, "build/", "openuv380-10w"),
                                     (("RADIO=5w",), False, "build-5w/", "openuv380-5w")):
        code, out = dry(*args)
        cc = [l for l in out.splitlines() if l.startswith("arm-none-eabi-gcc") and " -c application/" in l and ".c -o " in l]     # .S -- без -D
        check(code == 0 and len(cc) > 50, "М3: make %s: код %d, команд компіляції %d" % (" ".join(args), code, len(cc)))
        check(bool(cc) and all((flag in l) == has for l in cc), "М3: make %s: 10W-прапорець %s" % (" ".join(args), "є" if has else "відсутній"))
        check(bool(cc) and all(("-o " + build) in l for l in cc), "М3: make %s: каталог %s" % (" ".join(args), build))
        check("%s%s.bin" % (build, target) in out, "М3: make %s: ціль %s%s.bin" % (" ".join(args), build, target))
    for bad in ("RADIO=7w", "RADIO=", "RADIO=5W"):
        code, out = dry(bad)
        check(code != 0 and "невідома модель рації" in out, "М3: %s -- помилка (код %d)" % (bad, code))


class Boxes:
    """Заглушка tkinter.messagebox: записує виклики й відповідає за заданим списком."""

    def __init__(self, yes=True, ok=True):
        self.calls, self.yes, self.ok = [], yes, ok

    def showerror(self, title, text, **kw):
        self.calls.append(("error", title, text, kw))

    def showinfo(self, title, text, **kw):
        self.calls.append(("info", title, text, kw))

    def askyesno(self, title, text, **kw):
        self.calls.append(("yesno", title, text, kw))
        return self.yes

    def askokcancel(self, title, text, **kw):
        self.calls.append(("okcancel", title, text, kw))
        return self.ok


def test_gui():
    try:
        import tkinter  # noqa: F401
    except ImportError:
        print("ПРОПУЩЕНО: нема tkinter")
        return
    if not os.environ.get("DISPLAY"):
        print("ПРОПУЩЕНО: нема DISPLAY (запусти через xvfb-run)")
        return
    tmp = tempfile.mkdtemp(prefix="r144_")
    os.environ["TYT_CPS_SETTINGS"] = os.path.join(tmp, "ui.json")
    try:
        from cps_ui.app import CpsApp
        from cps_ui.settings import Settings
        from cps_ui import common, p_flash
    except ImportError as e:
        print("ПРОПУЩЕНО: нема залежностей для вікна (%s)" % e)
        return

    def put(name, data):
        path = os.path.join(tmp, name)
        with open(path, "wb") as f:
            f.write(data)
        return path

    bundled5, bundled10 = put("openuv380-5w.bin", B5), put("openuv380-10w.bin", B10)
    other5, other10 = put("x5.bin", B5), put("x10.bin", B10)
    unknown, both = put("unknown.bin", BNONE), put("both.bin", BBOTH)

    saved = (common.resource_path, p_flash.messagebox, p_flash.loader.patch_and_download_firmware)
    common.resource_path = lambda name: os.path.join(tmp, name)
    flashed = []
    p_flash.loader.patch_and_download_firmware = lambda path, lang, platform, cb: flashed.append(path)

    def open_app():
        app = CpsApp(settings=Settings(os.environ["TYT_CPS_SETTINGS"]), autoprobe=False)
        app.show("flash")
        app.update()
        return app, app.get_panel("flash")

    app = None
    try:
        app, panel = open_app()
        panel.donor_path = put("donor.bin", b"x")
        started = []
        app.run_task = lambda fn, *a, **kw: started.append((fn, kw))

        def press(model, path=None, yes=True, ok=True):
            """Натиснути «ПРОШИТИ»; повертає (вікна, список прошитих файлів)."""
            box = Boxes(yes, ok)
            p_flash.messagebox = box
            panel.model_var.set(model or p_flash.NO_MODEL)
            panel.manual_path = path
            panel._refresh_firmware_label()
            del started[:], flashed[:]
            panel._try_connect = lambda: True
            panel.flash_button.invoke()
            app.update()
            for fn, _kw in started:
                with contextlib.redirect_stdout(io.StringIO()):
                    fn()
            return box.calls, list(flashed)

        # --- нічого не вибрано ---
        check(panel.selected_model() is None, "М4: типового вибору нема")
        for m, btn in panel.model_buttons.items():
            check(not btn.instate(["selected"]) and not btn.instate(["alternate"]), "М4: перемикач %s не позначений" % m)
        check([b.cget("text") for b in panel.model_buttons.values()] == ["5 Вт", "10 Вт (Plus)"], "М4: підписи перемикача")
        check(panel.current_firmware() is None and "оберіть модель" in panel.firmware_label.cget("text"), "М4: без вибору вбудованої прошивки нема")
        for path in (None, other10, other5, unknown):
            calls, done = press(None, path)
            check(not done and len(calls) == 1 and calls[0][:2] == ("error", "Не обрано модель"), "М4: без вибору (%s) -- помилка, не прошито: %r" % (path, calls))
        # --- вбудована за вибором ---
        for model, want in (("5w", bundled5), ("10w", bundled10)):
            panel.model_buttons[model].invoke()
            check(panel.selected_model() == model and panel.current_firmware() is not None, "М4: перемикач %s вибирає модель" % model)
            calls, done = press(model)
            check(done == [want], "М4: %s: прошито вбудовану %s, є %r" % (model, os.path.basename(want), done))
            confirm = [c for c in calls if c[0] == "okcancel"]
            check(len(confirm) == 1 and fwm.NAMES[model] in confirm[0][2], "М4: %s: підтвердження називає модель: %r" % (model, confirm))
        # --- інша модель: відмова і для обраного вручну, і для вбудованого ---
        for model, path in (("5w", other10), ("10w", other5), ("5w", both), ("10w", both)):
            calls, done = press(model, path)
            check(not done and [c[:2] for c in calls] == [("error", "Не та модель")], "М4: %s + %s -- відмова: %r" % (model, os.path.basename(path), calls))
        put("openuv380-5w.bin", B10)
        calls, done = press("5w")
        check(not done and [c[:2] for c in calls] == [("error", "Не та модель")], "М4: вбудована не тієї моделі -- теж відмова")
        put("openuv380-5w.bin", B5)
        for model, path in (("5w", other5), ("10w", other10)):
            calls, done = press(model, path)
            check(done == [path], "М4: %s + свій .bin тієї самої моделі -- прошито його" % model)
        # --- без рядка: окреме явне підтвердження ---
        calls, done = press("5w", unknown, yes=False)
        check(not done and [c[:2] for c in calls] == [("yesno", "Модель прошивки невідома")], "М4: невідома, «ні» -- не прошито: %r" % calls)
        check(bool(calls) and calls[0][3].get("default") == "no", "М4: типова відповідь -- «ні»")
        calls, done = press("5w", unknown, yes=True)
        check(done == [unknown] and [c[1] for c in calls] == ["Модель прошивки невідома", "Прошити рацію?"], "М4: невідома, «так» -- прошито: %r" % calls)
        calls, done = press("10w", None, ok=False)
        check(not done and not started, "М4: «Скасувати» в підтвердженні -- не прошито")
        # --- «Взяти вбудовану» ---
        panel.manual_path = other10
        panel.bundled_btn.invoke()
        check(panel.manual_path is None, "М4: «Взяти вбудовану» прибирає обраний файл")
        # --- після успіху ---
        box = Boxes()
        p_flash.messagebox = box
        panel._on_flash_finished((True, None))
        check(len(box.calls) == 1 and "калібрування" in box.calls[0][2] and "SK2 + зелена" in box.calls[0][2], "М4: нагадування про скидання калібрування")
        # --- вибір не зберігається між запусками ---
        panel.model_buttons["10w"].invoke()
        app.destroy()
        app, panel = open_app()
        check(panel.selected_model() is None, "М4: після перезапуску вибору знову нема")
    finally:
        common.resource_path, p_flash.messagebox, p_flash.loader.patch_and_download_firmware = saved
        if app is not None:
            with contextlib.suppress(Exception):
                app.destroy()
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    test_detect()
    test_cli()
    test_makefile()
    test_gui()
    print("test_r144model: перевірок %d, провалів %d" % (N[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
