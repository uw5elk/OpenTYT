# -*- coding: utf-8 -*-
"""Розділ «Дані → WIRES-X» (YSF, 2026-12-26): обрані (10) й останні (5) кімнати WIRES-X -- custom-data блок 24, частина документа.

На рації: «#» на каналі чи VFO YSF -- екран WIRES-X (список кімнат вузла, пошук, обрані, останні). Обрані рація змінює кнопкою на тому екрані, останні
дописує сама при кожному підключенні до кімнати. Тут -- ті самі списки в документі: обрані можна вписати заздалегідь (номер кімнати і назву),
останні -- лише переглянути або очистити. Правки -- кнопкою «Застосувати до документа», у рацію -- дією «Записати в рацію»."""
import tkinter as tk
from tkinter import ttk, messagebox

import gui_theme as gt
import wiresx_rooms_cfg as wx

from . import document as D
from .panel import Panel


class WiresxPanel(Panel):
    key = "wiresx"
    title = "WIRES-X (YSF)"
    doc_panel = True

    def __init__(self, parent, shell):
        super().__init__(parent, shell)
        self.id_vars = [tk.StringVar() for _ in range(wx.FAV_MAX)]
        self.name_vars = [tk.StringVar() for _ in range(wx.FAV_MAX)]
        self.recent = []
        self._clear_recent = False
        self._loading = False
        self._can_apply = False
        self._build_ui()

    def _build_ui(self):
        self.header("Кімнати WIRES-X (YSF)")
        ttk.Label(self, text=("На рації: «#» на каналі чи VFO YSF відкриває екран WIRES-X вузла (через Pi-Star або вузол WIRES-X). Обрані кімнати рація "
                              "показує першими; номер кімнати -- 5 цифр, назва -- до 16 знаків латиницею (як її дає вузол). Порожній рядок -- вільне місце."),
                  wraplength=640, justify="left").pack(anchor="w", padx=12, pady=(0, 6))
        fav = ttk.LabelFrame(self, text="Обрані кімнати (до %d)" % wx.FAV_MAX)
        fav.pack(anchor="w", padx=12, pady=4, fill="x")
        grid = ttk.Frame(fav)
        grid.pack(anchor="w", padx=8, pady=4)
        for c, t in enumerate(("№", "Номер кімнати", "Назва (до 16)")):
            ttk.Label(grid, text=t).grid(row=0, column=c, padx=4, sticky="w")
        self.entries = []
        for i in range(wx.FAV_MAX):
            ttk.Label(grid, text=str(i + 1)).grid(row=i + 1, column=0, padx=4)
            row = []
            for c, (var, w) in enumerate(((self.id_vars[i], 8), (self.name_vars[i], 22)), start=1):
                e = ttk.Entry(grid, textvariable=var, width=w)
                e.grid(row=i + 1, column=c, padx=4, pady=1, sticky="w")
                var.trace_add("write", lambda *_a: self._validate())
                row.append(e)
            self.entries.append(row)
        rec = ttk.LabelFrame(self, text="Останні кімнати (рація дописує сама, до %d)" % wx.REC_MAX)
        rec.pack(anchor="w", padx=12, pady=4, fill="x")
        self.recent_label = ttk.Label(rec, text="", justify="left")
        self.recent_label.pack(anchor="w", padx=8, pady=4)
        self.clear_btn = ttk.Button(rec, text="Очистити останні", command=self._on_clear_recent)
        self.clear_btn.pack(anchor="w", padx=8, pady=(0, 6))
        btn = self.action_bar()
        btn.pack(fill="x", padx=12, pady=6)
        self.apply_btn = ttk.Button(btn, text="Застосувати до документа", command=self._on_apply)
        self.apply_btn.pack(side="left")
        self.reload_btn = ttk.Button(btn, text="Повернути значення з документа", command=self.on_document_changed)
        self.reload_btn.pack(side="left", padx=8)
        self.msg = ttk.Label(self, text="", wraplength=640, justify="left", foreground=gt.P["muted"])
        self.msg.pack(anchor="w", padx=12)
        self.on_document_changed()

    # --- стан <-> форма ---

    def _state_from_doc(self):
        d = self.doc
        payload = d.region.read_block(None, wx.TYPE_WIRESX_ROOMS, wx.PAYLOAD_LEN) if d is not None and d.region is not None else None
        return wx.parse_payload(payload) if payload else wx.default_state()

    def _set_form(self, st):
        self._loading = True
        try:
            for i in range(wx.FAV_MAX):
                rid, nm = st["fav"][i] if i < len(st["fav"]) else ("", "")
                self.id_vars[i].set(rid)
                self.name_vars[i].set(nm)
            self.recent = list(st["recent"])
            self._clear_recent = False
            self._show_recent()
        finally:
            self._loading = False

    def _show_recent(self):
        rec = [] if self._clear_recent else self.recent
        if not rec:
            text = "Порожньо." + (" (буде очищено після «Застосувати до документа»)" if self._clear_recent and self.recent else "")
        else:
            text = "\n".join("%d. %s  %s" % (i + 1, rid, nm) for i, (rid, nm) in enumerate(rec))
        self.recent_label.config(text=text)

    def _form_state(self):
        """Стан із форми або (None, список проблем). Порожні рядки пропускаються (обрані йдуть підряд, як у рації)."""
        fav, problems = [], []
        for i in range(wx.FAV_MAX):
            rid, nm = self.id_vars[i].get().strip(), self.name_vars[i].get().strip()
            if not rid and not nm:
                continue
            try:
                fav.append(wx.check_room(rid, nm))
            except wx.WiresxRoomsError as e:
                problems.append("рядок №%d: %s" % (i + 1, e))
        ids = [r for r, _n in fav]
        for r in sorted(set(x for x in ids if ids.count(x) > 1)):
            problems.append("кімната %s серед обраних двічі" % r)
        if problems:
            return None, problems
        return {"fav": fav, "recent": [] if self._clear_recent else list(self.recent)}, []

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
                changed = not wx.same_state(st, self._state_from_doc())
                if changed:
                    can, text, color = True, "Готово до застосування.", gt.P["ok"]
                else:
                    text = "Змін відносно документа немає."
        self._can_apply = can
        self.msg.config(text=text, foreground=color)
        self.apply_btn.config(state="normal" if (can and ok) else "disabled")
        self.reload_btn.config(state="normal" if ok else "disabled")
        self.clear_btn.config(state="normal" if (ok and self.recent and not self._clear_recent) else "disabled")
        for row in self.entries:
            for e in row:
                e.config(state="normal" if ok else "disabled")

    def on_document_changed(self):
        self._can_apply = False
        self._set_form(self._state_from_doc())
        d = self.doc
        if d is None:
            self.msg.config(text="Відкрий кодплаг з рації або з файла.", foreground=gt.P["muted"])
        elif d.region is None:
            self.msg.config(text="У документа нема налаштувань рації (файл створено старою версією) -- відкрий кодплаг з рації.",
                            foreground=gt.P["muted"])
        if d is not None and d.region is not None:
            self._validate()
        else:
            for w in [self.apply_btn, self.reload_btn, self.clear_btn] + [e for r in self.entries for e in r]:
                w.config(state="disabled")

    def after_refresh(self):
        if self.doc is not None and self.doc.region is not None:
            self._validate()

    # --- дії ---

    def _on_clear_recent(self):
        self._clear_recent = True
        self._show_recent()
        self._validate()

    def _on_apply(self):
        d = self.doc
        if d is None or d.region is None or self.shell.busy or not self._can_apply:
            return
        st, problems = self._form_state()
        if st is None:
            messagebox.showerror("WIRES-X", "\n".join(problems), parent=self.shell)
            return
        try:
            payload = wx.build_payload(st)
            scratch = d.scratch_region()
            ok, msg = scratch.write_block(None, wx.TYPE_WIRESX_ROOMS, payload)
            if not ok:
                raise D.DocumentError(msg)
            changed = d.apply_region(scratch, {wx.TYPE_WIRESX_ROOMS: "Кімнати WIRES-X"})
        except (wx.WiresxRoomsError, D.DocumentError) as e:
            messagebox.showerror("WIRES-X", str(e), parent=self.shell)
            return
        self.shell.set_status("Кімнати WIRES-X змінено в документі." if changed else "Змін немає.", "ok" if changed else "info")
        self.on_document_changed()
