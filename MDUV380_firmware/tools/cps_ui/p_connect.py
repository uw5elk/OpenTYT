# -*- coding: utf-8 -*-
"""Розділ «Рація → Підключення і стан»: порт, модель, версія прошивки, заряд; кнопка «Оновити» (повторний пошук).
R150: картка «Годинник рації» -- кнопка «Час з комп'ютера» (radio_clock.py, команда 'C' 6 7)."""
import time
from tkinter import ttk

import cps_link as cps
import gui_theme as gt
import radio_clock

from .panel import Panel


class ConnectionPanel(Panel):
    key = "conn"
    title = "Підключення і стан"

    def __init__(self, parent, shell):
        super().__init__(parent, shell)
        self.header("Підключення і стан",
                    "Рацію шукаємо автоматично; кнопка «Оновити» шукає негайно. "
                    "Порт відкривається тільки на час операції.")
        box = ttk.LabelFrame(self, text="Рація")
        box.pack(fill="x", padx=12, pady=6)
        self.vals = {}
        for i, (k, label) in enumerate((("state", "Стан"), ("port", "Порт"), ("model", "Модель"), ("fw", "Версія прошивки"),
                                        ("built", "Збірка прошивки"))):
            ttk.Label(box, text=label + ":", width=20).grid(row=i, column=0, sticky="w", padx=(8, 4), pady=2)
            v = ttk.Label(box, text="", wraplength=420, justify="left")
            v.grid(row=i, column=1, sticky="w", padx=4, pady=2)
            self.vals[k] = v
        box.columnconfigure(1, weight=1)
        # значення переносяться за шириною рамки (на вузькому вікні довгий рядок не вилазить за край)
        box.bind("<Configure>", lambda e: [v.config(wraplength=max(160, e.width - 200)) for v in self.vals.values()])
        self.refresh_btn = ttk.Button(self, text="Оновити", command=lambda: self.shell.refresh_connection(force=True))
        self.refresh_btn.pack(anchor="w", padx=12, pady=6)
        self.reg(self.refresh_btn, radio=False)
        ttk.Label(self, wraplength=640, justify="left", foreground=gt.P["muted"],
                  text=("Режим DFU (прошивка) тут не показується: рація в завантажувачі не відповідає CPS-протоколу, "
                        "тому розділ «Прошивка» доступний і без знайденої рації.")).pack(anchor="w", padx=12, pady=(0, 6))
        self.extra = ttk.Label(self, text="", wraplength=640, justify="left", foreground=gt.P["warn"])
        self.extra.pack(anchor="w", padx=12, pady=2)
        # R150: версія самої програми CPS і автор (раніше -- у лівій колонці під назвою)
        self.app_info = ttk.Label(self, text="Програма CPS: %s · автор UW5ELK" % getattr(shell, "build_info", ""), wraplength=640, justify="left",
                                  foreground=gt.P["muted"])
        self.app_info.pack(anchor="w", padx=12, pady=(2, 0))

        # R150: годинник рації з ПК (ідея з CPS «Волна»; прошивка команду вже приймала, кнопки не було)
        clock = ttk.LabelFrame(self, text="Годинник рації")
        clock.pack(fill="x", padx=12, pady=(10, 6))
        ttk.Label(clock, wraplength=640, justify="left", foreground=gt.P["muted"],
                  text=("Ставить у рацію час цього комп'ютера (UTC). Точний час потрібен для прогнозу супутників, денної й нічної теми "
                        "та часу в журналах APRS. Місцевий час рація показує за своїм часовим поясом із меню. Кодплаг не змінюється, "
                        "рація не перезавантажується.")).pack(anchor="w", padx=4, pady=(0, 6))
        row = ttk.Frame(clock)
        row.pack(fill="x", padx=4, pady=(0, 4))
        self.clock_btn = ttk.Button(row, text="Час з комп'ютера", command=self._on_set_clock)
        self.clock_btn.pack(side="left")
        self.reg(self.clock_btn)
        self.clock_info = ttk.Label(row, text="", foreground=gt.P["muted"])
        self.clock_info.pack(side="left", padx=10)

    def _on_set_clock(self):
        self.shell.run_task(self._clock_worker, "Ставлю годинник рації за часом комп'ютера...", on_done=self._clock_done, plain_errors=True,
                            ok_status=None)

    @staticmethod
    def _clock_worker():
        ser = cps.open_radio()
        try:
            secs = radio_clock.set_radio_time(cps.CpsLink(ser))
        finally:
            ser.close()
        print("Час у рації: %s UTC" % time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(secs)))
        return secs

    def _clock_done(self, secs):
        text = "Поставлено %s (UTC %s)" % (time.strftime("%d.%m.%Y %H:%M:%S", time.localtime(secs)), time.strftime("%H:%M:%S", time.gmtime(secs)))
        self.clock_info.config(text=text, foreground=gt.P["ok"])
        self.shell.set_status("Годинник рації поставлено за часом комп'ютера.", "ok")

    def after_refresh(self):
        c = self.shell.conn
        v = self.vals
        if c.state == "unknown":
            v["state"].config(text="Шукаю рацію...", foreground=gt.P["info"])
        elif c.state == "found":
            v["state"].config(text="Рацію знайдено", foreground=gt.P["ok"])
        else:
            v["state"].config(text="Рацію не знайдено", foreground=gt.P["err"])
        v["port"].config(text=c.port or "—")
        if c.info:
            v["model"].config(text=c.model_name() + ("" if c.is_expected_model() else " -- це НЕ MD-UV390: функції цього CPS розраховані на MDUV380"),
                              foreground=gt.P["fg"] if c.is_expected_model() else gt.P["warn"])
            v["fw"].config(text=c.info.get("gitRevision") or "—")
            v["built"].config(text=c.info.get("buildDateTime") or "—")
        else:
            for k in ("model", "fw", "built"):
                v[k].config(text="—", foreground=gt.P["fg"])
        self.extra.config(text=("Порт знайдено, але версію прочитати не вдалося: %s" % c.error) if (c.found and c.error and not c.info)
                          else (c.error if (c.state == "absent" and c.error) else ""))
