# -*- coding: utf-8 -*-
"""Розділ «Дані → Позиції» (R132-POSCELLS): 8 комірок «Моя позиція» (блок 22 у custom-data, частина документа).

Кожна комірка -- назва (до 8 символів cp1251), широта й довгота; одна комірка активна. Рація бере координати ЛИШЕ з активної
комірки (супутники, відстань до кореспондента, день/ніч, APRS, DMR-маяк, TA Tx). У прошивці активну комірку дзеркалено в стокову
«Локацію» під час ЗАПУСКУ рації -- тож після запису з ПК рацію треба перезапустити (вимкнути й увімкнути).
Правки вносяться в документ кнопкою «Застосувати до документа»; у рацію -- дією «Записати в рацію» (як і решта налаштувань)."""
import tkinter as tk
from tkinter import ttk, messagebox

import gui_theme as gt
import pos_cells_cfg as pc

from . import document as D
from .panel import Panel


class PosCellsPanel(Panel):
    key = "poscells"
    title = "Позиції"
    doc_panel = True

    def __init__(self, parent, shell):
        super().__init__(parent, shell)
        self.name_vars = [tk.StringVar() for _ in range(pc.COUNT)]
        self.lat_vars = [tk.StringVar() for _ in range(pc.COUNT)]
        self.lon_vars = [tk.StringVar() for _ in range(pc.COUNT)]
        self.active_var = tk.IntVar(value=-1)
        self._loading = False
        self._build_ui()

    def _build_ui(self):
        self.header("Позиції (Моя позиція)")
        ttk.Label(self, text=("8 комірок. Рація бере позицію з комірки, вибраної в профілі APRS каналу, а якщо не вибрано -- з активної: супутники, відстань до кореспондента, "
                              "день/ніч, FM APRS, DMR-маяк і TA Tx. Назва -- до 8 символів, координати -- у градусах "
                              "(крапка або кома, крок 0.00001°; широта ±90, довгота ±180). Порожні широта й довгота = порожня комірка. "
                              "Активною можна зробити лише комірку з координатами."),
                  wraplength=600, justify="left").pack(anchor="w", padx=12, pady=(0, 4))
        ttk.Label(self, text=("Рація перенесе активну комірку у свою «Локацію» під час запуску: після запису з ПК перезапусти її "
                              "(вимкни й увімкни). Старі координати з профілів APRS НЕ переносяться -- введи їх тут."),
                  wraplength=600, justify="left", foreground=gt.P["warn"]).pack(anchor="w", padx=12, pady=(0, 6))
        grid = ttk.Frame(self)
        grid.pack(anchor="w", padx=12)
        for c, t in enumerate(("№", "Назва (до 8)", "Широта, °", "Довгота, °", "Активна")):
            ttk.Label(grid, text=t).grid(row=0, column=c, padx=4, sticky="w")
        self.entries = []
        self.radios = []
        for i in range(pc.COUNT):
            ttk.Label(grid, text=str(i + 1)).grid(row=i + 1, column=0, padx=4)
            row = []
            for c, (var, w) in enumerate(((self.name_vars[i], 10), (self.lat_vars[i], 12), (self.lon_vars[i], 12)), start=1):
                e = ttk.Entry(grid, textvariable=var, width=w)
                e.grid(row=i + 1, column=c, padx=4, pady=1)
                var.trace_add("write", lambda *_a: self._validate())
                row.append(e)
            r = ttk.Radiobutton(grid, variable=self.active_var, value=i, command=self._validate)
            r.grid(row=i + 1, column=4, padx=4)
            self.entries.append(row)
            self.radios.append(r)
        self.none_radio = ttk.Radiobutton(self, text="Активної немає", variable=self.active_var, value=-1, command=self._validate)
        self.none_radio.pack(anchor="w", padx=12, pady=(4, 0))
        btn = ttk.Frame(self)
        btn.pack(fill="x", padx=12, pady=6)
        self.apply_btn = ttk.Button(btn, text="Застосувати до документа", command=self._on_apply)
        self.apply_btn.pack(side="left")
        self.reload_btn = ttk.Button(btn, text="Повернути значення з документа", command=self.on_document_changed)
        self.reload_btn.pack(side="left", padx=8)
        self.msg = ttk.Label(self, text="", wraplength=600, justify="left", foreground=gt.P["muted"])
        self.msg.pack(anchor="w", padx=12)
        self.on_document_changed()

    # --- стан <-> форма ---

    def _state_from_doc(self):
        d = self.doc
        payload = d.region.read_block(None, pc.TYPE_POS_CELLS, pc.PAYLOAD_LEN) if d is not None and d.region is not None else None
        return pc.parse_payload(payload) if payload else pc.default_state()

    def _set_form(self, st):
        self._loading = True
        try:
            for i, c in enumerate(st["cells"]):
                self.name_vars[i].set(c["name"])
                empty = c["lat"] == pc.EMPTY_LAT
                self.lat_vars[i].set("" if empty else pc.fixed32_text(c["lat"]))
                self.lon_vars[i].set("" if empty else pc.fixed32_text(c["lon"]))
            self.active_var.set(-1 if st["active"] == pc.NONE else st["active"])
        finally:
            self._loading = False

    def _form_state(self):
        """Стан із форми або (None, список проблем)."""
        cells, problems = [], []
        for i in range(pc.COUNT):
            try:
                cells.append(pc.validate_cell(self.name_vars[i].get(), self.lat_vars[i].get(), self.lon_vars[i].get()))
            except pc.PosCellError as e:
                problems.append("комірка №%d: %s" % (i + 1, e))
                cells.append(pc.empty_cell())
        act = self.active_var.get()
        if act >= 0 and cells[act]["lat"] == pc.EMPTY_LAT:
            problems.append("активною не може бути порожня комірка №%d" % (act + 1))
        if problems:
            return None, problems
        return {"active": pc.NONE if act < 0 else act, "cells": cells}, []

    def _validate(self):
        if self._loading:
            return
        d = self.doc
        ok = d is not None and d.region is not None and not self.shell.busy
        text, color, can = "", gt.P["muted"], False
        if d is not None and d.region is not None:
            st, problems = self._form_state()
            if problems:
                text, color = "\n".join(problems), gt.P["err"]
            else:
                try:
                    changed = pc.build_payload(st) != pc.build_payload(self._state_from_doc())
                except pc.PosCellError as e:
                    text, color, changed = str(e), gt.P["err"], False
                if changed:
                    can, text, color = True, "Готово до застосування.", gt.P["ok"]
                elif not text:
                    text = "Змін відносно документа немає."
        self._can_apply = can
        self.msg.config(text=text, foreground=color)
        self.apply_btn.config(state="normal" if (can and ok) else "disabled")
        self.reload_btn.config(state="normal" if ok else "disabled")
        for row in self.entries:
            for e in row:
                e.config(state="normal" if ok else "disabled")
        for r in self.radios + [self.none_radio]:
            r.config(state="normal" if ok else "disabled")

    def on_document_changed(self):
        self._can_apply = False
        self._set_form(self._state_from_doc())
        d = self.doc
        if d is None:
            self.msg.config(text="Відкрий кодплаг з рації або з файла.", foreground=gt.P["muted"])
        elif d.region is None:
            self.msg.config(text="У документа нема налаштувань рації (файл створено старою версією) -- відкрий кодплаг з рації.",
                            foreground=gt.P["muted"])
        self._validate_keep_note()

    def _validate_keep_note(self):
        d = self.doc
        if d is not None and d.region is not None:
            self._validate()
        else:
            for w in [self.apply_btn, self.reload_btn, self.none_radio] + self.radios + [e for r in self.entries for e in r]:
                w.config(state="disabled")

    def after_refresh(self):
        self._validate_keep_note()

    # --- дія ---

    def _on_apply(self):
        d = self.doc
        if d is None or d.region is None or self.shell.busy or not self._can_apply:
            return
        st, problems = self._form_state()
        if st is None:
            messagebox.showerror("Позиції", "\n".join(problems), parent=self.shell)
            return
        try:
            payload = pc.build_payload(st)
            scratch = d.scratch_region()
            ok, msg = scratch.write_block(None, pc.TYPE_POS_CELLS, payload)
            if not ok:
                raise D.DocumentError(msg)
            changed = d.apply_region(scratch, {pc.TYPE_POS_CELLS: "Позиції (Моя позиція)"})
        except (pc.PosCellError, D.DocumentError) as e:
            messagebox.showerror("Позиції", str(e), parent=self.shell)
            return
        self.shell.set_status("Позиції змінено в документі. Після запису в рацію перезапусти її." if changed else "Змін немає.",
                              "ok" if changed else "info")
