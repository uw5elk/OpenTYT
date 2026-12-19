# -*- coding: utf-8 -*-
"""Розділ «Кодплаг → CSV» (R26, CPS-doc): експорт ДОКУМЕНТА в шість CSV і імпорт CSV У ДОКУМЕНТ. Формат CSV не змінено.

Імпорт має ту саму сувору перевірку (усі проблеми одним списком ДО будь-якої зміни; при проблемі документ лишається як був). Після
успішного імпорту таблиці перегляду оновлюються одразу, а рація не чіпається: у неї документ пишеться окремою дією «Записати в рацію»
(страхова копія -> діалог зі списком змін -> лише відмінні сектори -> перечитування -> SHA-256).
R150: картка «Контакти з інших CPS» -- контакти з файлів AnyTone CPS і TYT CPS (contacts_import.py) у той самий документ. Окремої кнопки
в «Контактах» нема (без дублів); RadioID user.csv -- у «Базі позивних»."""
import os
import tkinter as tk
from tkinter import ttk, filedialog, messagebox

import contacts_import as ci
import cps_csv
import cps_link as cps
import gui_dialogs as gd
import gui_theme as gt

from .common import output_dir
from .panel import HINT_NO_DOC, Panel


class CsvPanel(Panel):
    key = "csv"
    title = "CSV"
    CSV_DECIMAL_CHOICES = ("за системою", "кома", "крапка")
    doc_panel = True

    def __init__(self, parent, shell):
        super().__init__(parent, shell)
        self.csv_session = cps_csv.Session()      # R26: «про cp1251 вже попередили» -- один раз за сеанс
        self.header("CSV", "Обмін відкритого кодплага з CSV у форматі OpenGD77 CPS -- для масових правок у таблиці; точкові -- у відповідних розділах. "
                           "Працює з документом (кодплаг відкривається з рації або з файлу кнопками внизу ліворуч); рація тут не чіпається.")
        self.hint = ttk.Label(self, text=HINT_NO_DOC, foreground=gt.P["muted"])

        ex = ttk.LabelFrame(self, text="Експорт (лише читання)")
        ex.pack(fill="x", padx=12, pady=6)
        self.csv_export_button = ttk.Button(ex, text="Зберегти документ у CSV...", command=self._on_export_clicked)
        self.csv_export_button.pack(side="left", padx=8, pady=8)
        self.reg(self.csv_export_button, radio=False, doc=True)

        im = ttk.LabelFrame(self, text="Імпорт (у ДОКУМЕНТ, не в рацію)")
        im.pack(fill="x", padx=12, pady=6)
        self.csv_import_button = ttk.Button(im, text="Імпорт CSV у документ...", command=self._on_import_clicked)
        self.csv_import_button.pack(anchor="w", padx=8, pady=(8, 4))
        self.reg(self.csv_import_button, radio=False, doc=True)
        ttk.Label(im, text=("Спершу перевіряється ВЕСЬ CSV: якщо є проблеми, їх буде показано списком, а документ не зміниться. "
                            "У рацію зміни потраплять лише за дією «Записати в рацію» (унизу ліворуч)."),
                  wraplength=600, justify="left", foreground=gt.P["muted"]).pack(anchor="w", padx=8, pady=(0, 8))

        # R150: контакти з файлів інших CPS (ідея з CPS «Волна»)
        oc = ttk.LabelFrame(self, text="Контакти з інших CPS (AnyTone, TYT)")
        oc.pack(fill="x", padx=12, pady=6)
        self.contacts_import_button = ttk.Button(oc, text="Імпорт контактів з файлу...", command=self._on_contacts_import)
        self.contacts_import_button.pack(anchor="w", padx=8, pady=(8, 4))
        self.reg(self.contacts_import_button, radio=False, doc=True)
        ttk.Label(oc, text=("Файл CSV, збережений у CPS AnyTone (Digital Contact List) або TYT (Digital Contacts). Контакти, що вже є "
                            "(той самий номер і тип), пропускаються; назви довші за 16 байтів обрізаються. Перед додаванням буде підсумок. "
                            "Імена й позивні з RadioID для вхідних викликів завантажує розділ «База позивних»."),
                  wraplength=600, justify="left", foreground=gt.P["muted"]).pack(anchor="w", padx=8, pady=(0, 8))

        opt = ttk.LabelFrame(self, text="Формат чисел")
        opt.pack(fill="x", padx=12, pady=6)
        ttk.Label(opt, text="десятковий знак:").pack(side="left", padx=(8, 4), pady=8)
        self.csv_decimal_var = tk.StringVar(value=self.CSV_DECIMAL_CHOICES[0])
        self.csv_decimal_box = ttk.Combobox(opt, textvariable=self.csv_decimal_var, values=self.CSV_DECIMAL_CHOICES, state="readonly", width=14)
        self.csv_decimal_box.pack(side="left", pady=8)
        self.flow_cards(ex, im, oc, opt)        # R151: на широкому вікні -- дві колонки
        self.on_document_changed()

    def on_document_changed(self):
        if self.doc is None:
            self.hint.pack(anchor="w", padx=12, pady=(0, 4), after=self._note_box)
        else:
            self.hint.pack_forget()

    def _csv_decimal(self):
        return {"кома": ",", "крапка": ".", "за системою": None}.get(self.csv_decimal_var.get())

    def _on_export_clicked(self):
        d = self.doc
        if d is None or self.shell.busy:
            return
        parent_dir = filedialog.askdirectory(parent=self.shell, title="Куди покласти теку з CSV", initialdir=output_dir())
        if not parent_dir:
            return
        out = cps.unique_path(parent_dir, cps.timestamp_name("codeplug_csv", ""))
        try:
            paths = d.export_csv(out, self._csv_decimal(), log=self.shell.log)
        except (OSError, cps.CpsError) as e:
            messagebox.showerror("Помилка", "Файли CSV не створено:\n{}".format(e), parent=self.shell)
            return
        folder = os.path.dirname(paths[0]) if paths else out
        messagebox.showinfo("CSV створено", "Шість файлів CSV (формат OpenGD77 CPS + додаткова колонка «Name (readable)»):\n{}".format(folder),
                            parent=self.shell)

    def _on_import_clicked(self):
        d = self.doc
        if d is None or self.shell.busy:
            return
        folder = filedialog.askdirectory(parent=self.shell, title="Тека з CSV (Channels.csv, Contacts.csv, ...)", initialdir=output_dir())
        if not folder:
            return
        self.import_folder(folder)

    def import_folder(self, folder):
        """Імпортувати CSV з теки У документ. Повертає ImportResult або None (відмова/нічого)."""
        d = self.doc
        try:
            tables = cps_csv.read_dir(folder)
            if not tables:
                raise cps_csv.CsvError("у теці %s немає жодного з файлів: %s" % (folder, ", ".join(cps_csv.FILE_NAMES.values())))
            res = d.import_csv(tables, self._csv_decimal(), self.csv_session)
        except cps_csv.CsvImportRefused as e:
            self.shell.log("!!! Імпорт CSV відхилено (проблем: {}). Документ не змінено.".format(len(e.problems)))
            gd.text_dialog(self.shell, "Імпорт CSV відхилено", str(e))
            return None
        except (OSError, cps.CpsError) as e:
            messagebox.showerror("Помилка", "Імпорт CSV не вдався. Документ не змінено.\n\n{}".format(e), parent=self.shell)
            return None
        if not res.any_change():
            messagebox.showinfo("Нічого імпортувати", "CSV не відрізняється від відкритого кодплага. Документ не змінено.", parent=self.shell)
            return res
        self.shell.log("Імпорт CSV у документ: {}".format(res.summary()))
        gd.text_dialog(self.shell, "CSV імпортовано в документ",
                       "\n".join(res.report_lines()) + "\n\n" + res.summary() + "\n\nДокумент змінено; рацію НЕ чіпали. "
                       "Щоб записати зміни в рацію, натисни «Записати в рацію» (унизу ліворуч).")
        return res

    def _on_contacts_import(self):
        d = self.doc
        if d is None or self.shell.busy:
            return
        path = filedialog.askopenfilename(parent=self.shell, title="Контакти з CPS AnyTone або TYT (CSV)", initialdir=output_dir(),
                                          filetypes=[("CSV", "*.csv *.CSV"), ("Усі файли", "*.*")])
        if path:
            self.import_contacts_file(path)

    def import_contacts_file(self, path):
        """Контакти з файлу іншого CPS у документ: підсумок -> підтвердження -> одна правка. Повертає ImportResult або None."""
        d = self.doc
        try:
            with open(path, "rb") as f:
                parsed = ci.parse_file(f.read())
        except OSError as e:
            messagebox.showerror("Імпорт контактів", "Файл не прочитано: {}".format(e), parent=self.shell)
            return None
        except ci.ContactImportError as e:
            messagebox.showerror("Імпорт контактів", str(e), parent=self.shell)
            return None
        pl = ci.plan(d.image, parsed["rows"])
        text = "Файл: {}\n{}".format(os.path.basename(path), ci.summary(parsed, pl))
        self.shell.log("Імпорт контактів: " + text.replace("\n", " "))
        if not pl["add"]:
            messagebox.showinfo("Імпорт контактів", text + "\n\nДодавати нічого. Документ не змінено.", parent=self.shell)
            return None
        if not gd.confirm_dialog(self.shell, "Імпорт контактів", text + "\n\nДодати в документ? Рацію змінить лише «Записати в рацію».",
                                 yes="Додати", no="Скасувати"):
            return None
        try:
            res = ci.apply(d.image, pl["add"], self._csv_decimal())
        except Exception as e:  # noqa: BLE001 -- te.TableEditError або збій перевірки імпорту: документ не змінено
            problems = getattr(e, "problems", None)
            messagebox.showerror("Імпорт контактів", "Документ не змінено.\n\n{}".format("\n".join(problems) if problems else e), parent=self.shell)
            return None
        d.apply(res)
        self.shell.set_status("Документ змінено: додано контактів {}.".format(len(pl["add"])), "ok")
        return res
