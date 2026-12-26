# -*- coding: utf-8 -*-
"""CpsApp -- головне вікно: ліворуч дерево розділів, праворуч панель обраного розділу, внизу рядок стану й журнал, що згортається.

Оболонка дає панелям спільні сервіси (панелі їх не дублюють):
  log / set_status / set_progress     -- журнал, рядок стану, смуга прогресу (одні на все вікно);
  run_task(...)                       -- фонова операція: stdout -> журнал, одна операція за раз (один USB), блокування кнопок;
  confirm_from_worker(text, plan)     -- запитати підтвердження з робочого потоку (діалог показує головний потік);
  post(fn) / post_progress / cps_progress -- безпечне оновлення інтерфейсу з робочого потоку;
  conn                                -- єдине підключення до рації (пошук один раз + кеш);
  show(key) / get_panel(key)          -- перейти до розділу / отримати його панель;
  doc                                 -- ДОКУМЕНТ кодплага (cps_ui/document.py) або None: один образ у пам'яті, з якого працюють усі
                                         панелі групи «Кодплаг»; дії над ним (відкрити / зберегти / записати / відкинути) -- doc_actions.py.

Тема лише темна (gui_theme). Розмір вікна, останній розділ і видимість журналу запам'ятовуються між запусками (settings.py).
"""
import queue
import sys
import threading
import time
import traceback

import tkinter as tk
from tkinter import ttk, messagebox, scrolledtext
from tkinter import font as tkfont

import cps_link as cps
import custom_compact
import custom_data
import io_stats
import gui_clipboard
import gui_dialogs as gd
import gui_theme as gt

from . import cps_art

from .common import APP_TITLE, QueueWriter, load_usb_backend, read_build_info
from . import autodetect, reconnect
from .tooltip import Tooltip
from .connection import RadioConnection
from .doc_actions import DocActions
from .p_aes import AesPanel
from .p_allsettings import AllSettingsPanel
from .p_dmrdb import DmrDbPanel
from .p_melody import MelodyPanel
from .p_aprs import AprsPanel
from .p_backup import BackupPanel
from .p_basic import BasicInfoPanel
from .p_channels import ChannelsPanel
from .p_connect import ConnectionPanel
from .p_csv import CsvPanel
from .p_dtmf import DtmfPanel
from .p_flash import FlashPanel
from .p_general import GeneralPanel
from .p_rctl import RctlPanel
from .p_poscells import PosCellsPanel
from .p_roam import RoamPanel
from .p_tonereply import ToneReplyPanel
from .p_screenshot import ScreenshotPanel
from .p_tglists import TgListsPanel
from .p_satellites import SatellitesPanel
from .p_splash import SplashPanel
from .p_themes import ThemesPanel
from .p_vfo import VfoPanel
from .p_wiresx import WiresxPanel
from .p_contacts import ContactsPanel
from .p_zones import ZonesPanel
from .layout import FlowFrame, PaneMemory, ui_scale
from .panel import BUSY_REASON, HINT_NO_DOC, ScrollFrame
from .settings import Settings

# Дерево розділів (R75): дві групи. «Дані» -- усе, що входить у ДОКУМЕНТ (кодплаг і малі налаштування рації): панелі лише правлять документ,
# у рацію він іде кнопками «Прочитати з рації» / «Записати в рацію» над розділами. «Сервіс» -- рідкі й важкі операції зі своїми кнопками, що
# пишуть у рацію ОКРЕМО (прошивка, бекап, база позивних, теми/заставка/мелодія/супутники -- великі області флешу; AES-ключі -- секретні дані;
# «Усі налаштування» -- файл усіх блоків області). Новий розділ = новий клас Panel + рядок тут.
SECTIONS = [
    ("grp_data", "Дані", [BasicInfoPanel, GeneralPanel, ChannelsPanel, RoamPanel, VfoPanel, ZonesPanel, ContactsPanel, TgListsPanel,
                          DtmfPanel, AprsPanel, RctlPanel, ToneReplyPanel, CsvPanel]),
    ("grp_service", "Сервіс", [ConnectionPanel, FlashPanel, ScreenshotPanel, BackupPanel, DmrDbPanel, SatellitesPanel, ThemesPanel, SplashPanel,
                               MelodyPanel, AesPanel, AllSettingsPanel]),
]
DEFAULT_SECTION = "conn"
# R151: розділи-вкладки -- у дереві один пункт (ключ першої вкладки), праворуч вкладки. «Позиції» й APRS -- одне місце (позиції беруть і APRS, і супутники).
# YSF (2026-12-26): кімнати WIRES-X -- вкладка «Каналів» (меню на 1366x768 уже заповнене впритул; YSF налаштовується саме в каналах).
TAB_GROUPS = {"aprs": (("aprs", "Станція APRS"), ("poscells", "Мої позиції (8 комірок)")),
              "channels": (("channels", "Канали"), ("wiresx", "Кімнати WIRES-X (YSF)"))}
TAB_OF = {k: g for g, tabs in TAB_GROUPS.items() for k, _t in tabs}
NAV_TITLES = {"aprs": "APRS і позиції", "rctl": "Віддалене керування", "allsettings": "Усі налаштування"}   # підпис у меню, якщо коротший за заголовок розділу
STATUS_COLORS = {"ok": "ok", "info": "info", "err": "err", "warn": "warn", "muted": "muted"}


# R76 B1: стилі головних кнопок панелі документа (палітра -- у gui_theme.py)
DOCBTN_STYLE = {"open_radio": "Read.TButton", "write": "Write.TButton", "open_file": "File.TButton", "save_as": "File.TButton",
                "discard": "Ghost.TButton"}


class CpsApp(DocActions, tk.Tk):
    def __init__(self, settings=None, autoprobe=True):
        super().__init__()
        gt.apply(self)            # темна тема -- до створення будь-яких віджетів
        gui_clipboard.install(self)    # R36 B3: Ctrl+C/V/X/A за кодом клавіші в усіх полях і таблицях + контекстні меню (до створення віджетів)
        self.title(APP_TITLE)
        self.apply_min_size()
        self.settings = settings or Settings()
        gd.GEOMETRY_STORE = self.settings          # R50: діалоги запам'ятовують розмір у тих самих налаштуваннях
        gd.install_message_boxes()                 # R50: короткі повідомлення теж зміннорозмірні (і довгий підсумок запису прокручується)
        self.queue = queue.Queue()
        custom_data.ROOM_HOOK = self._room_hook          # R37 U3: нестача місця в області custom-data -> пропозиція ущільнення замість глухої помилки
        self.backend = load_usb_backend()
        self.build_info = read_build_info()
        self.conn = RadioConnection()
        self.busy = False
        self._rc_active = False        # R76: іде повторний пошук рації після перезавантаження (R73) -- автовиявлення не втручається
        self._ad_pending = False       # R76: підключення запущене автовиявленням -- після пошуку напишемо «Рацію підключено»
        self.aes_slots = None         # {"occupied": (номери,)} після «Оновити список зайнятих слотів»; матеріалу ключів тут нема
        self._task = None
        self.init_document()
        self._panels = {}
        self._hosts = {}
        self._current = None
        self._normal_size = None
        self._normal_pos = None
        self._panes = {}                 # R36 B2: назва -> PaneMemory (межі всередині панелей; положення зберігаються в налаштуваннях)
        self._defs = {}
        for gkey, gtitle, classes in SECTIONS:
            self._defs[gkey] = {"cls": None, "title": gtitle, "children": classes}
            for cls in classes:
                self._defs[cls.key] = {"cls": cls, "title": cls.title, "group": gkey}
        self._defs["poscells"] = {"cls": PosCellsPanel, "title": PosCellsPanel.title, "group": "grp_data"}    # R151: вкладка «APRS і позицій»
        self._defs["wiresx"] = {"cls": WiresxPanel, "title": WiresxPanel.title, "group": "grp_data"}          # YSF: вкладка «Каналів»
        self._tabbooks = {}

        self._build_ui()
        self.update_doc_ui()
        self._apply_saved_window()
        self.protocol("WM_DELETE_WINDOW", self._on_close)
        self.bind("<Configure>", self._on_configure)
        self._poll_id = self.after(50, self._poll_queue)
        start = self.settings.get("section")
        self.show(start if start in self._defs else DEFAULT_SECTION)
        self._sash_done = False
        self.bind("<Map>", self._on_first_map)
        if autoprobe:
            self.after(150, lambda: self.refresh_connection(force=False))
            self._autodetect_start()

    # --- вікно: розмір, закриття ----------------------------------------------------------

    MIN_SIZE = (760, 520)            # мінімальний розмір вікна при масштабі екрана 100 % (96 dpi), px

    def min_window_size(self):
        """Мінімальний розмір вікна = MIN_SIZE × масштаб екрана (R51: раніше число 760x520 не росло, і на 150 % під панель документа, журнал й рядок стану
        лишалось ~165-205 px). Не більший за екран (мінус запас під рамку й панель завдань)."""
        k = ui_scale(self)
        try:
            sw, sh = self.winfo_screenwidth(), self.winfo_screenheight()
        except tk.TclError:
            sw, sh = 10 ** 6, 10 ** 6
        return (min(int(round(self.MIN_SIZE[0] * k)), max(self.MIN_SIZE[0], sw - 40)), min(int(round(self.MIN_SIZE[1] * k)), max(self.MIN_SIZE[1], sh - 80)))

    def apply_min_size(self):
        """Виставити мінімальний розмір за поточним масштабом (викликається при запуску; тести викликають після зміни масштабу)."""
        self.minsize(*self.min_window_size())


    def _maximize(self):
        """Вікно відкривається розгорнутим на весь екран. «zoomed» є лише в Windows/macOS-Tk, на Linux -- атрибут «-zoomed»; якщо немає
        ні того, ні іншого -- розмір екрана вручну. Обгорнуто в try/except: збій тут не має заважати запуску."""
        try:
            self.state("zoomed")
            return
        except tk.TclError:
            pass
        try:
            self.attributes("-zoomed", True)
            return
        except tk.TclError:
            pass
        try:
            self.geometry("%dx%d+0+0" % (self.winfo_screenwidth(), self.winfo_screenheight()))
        except tk.TclError:
            pass

    def _is_maximized(self):
        try:
            return self.state() == "zoomed"
        except tk.TclError:
            pass
        try:
            return bool(self.attributes("-zoomed"))
        except tk.TclError:
            return False

    def _apply_saved_window(self):
        w, h = self.settings.get("width"), self.settings.get("height")
        if isinstance(w, int) and isinstance(h, int) and w >= 600 and h >= 400:
            sw, sh = self.winfo_screenwidth(), self.winfo_screenheight()
            w, h = min(w, sw), min(h, sh)
            pos = self._saved_position(w, h, sw, sh)
            self.geometry("%dx%d%s" % (w, h, pos))
            self._normal_size = (w, h)
            if self.settings.get("zoomed"):
                self._maximize()
        else:
            self.geometry("1000x680")        # перший запуск: на весь екран, як було завжди
            self._maximize()

    def _saved_position(self, w, h, sw, sh):
        """R50: збережене положення вікна ('+x+y') або порожній рядок. Положення, за якого вікно (майже) не видно -- наприклад, друга екранна
        пара вже відключена, -- відкидається, і система ставить вікно сама."""
        x, y = self.settings.get("x"), self.settings.get("y")
        if not (isinstance(x, int) and isinstance(y, int)):
            return ""
        if x > sw - 120 or y > sh - 80 or x < -(w - 120) or y < 0:
            return ""
        return "%+d%+d" % (x, y)

    def _on_configure(self, e):
        if e.widget is self and not self._is_maximized():
            self._normal_size = (e.width, e.height)
            self._normal_pos = (self.winfo_x(), self.winfo_y())

    def save_settings(self):
        w, h = self._normal_size or (self.winfo_width(), self.winfo_height())
        if w >= 600 and h >= 400:         # згорнуте вікно дає безглуздий розмір -- його не запам'ятовуємо
            self.settings.set("width", int(w))
            self.settings.set("height", int(h))
        pos = self._normal_pos
        if pos and not self._is_maximized():
            self.settings.set("x", int(pos[0]))
            self.settings.set("y", int(pos[1]))
        self.settings.set("zoomed", bool(self._is_maximized()))
        self.settings.set("section", self._current)
        self.settings.set("log_open", bool(self._log_open))
        lw, lh = self._measure_sashes()
        if lw and lw >= 120:
            self.settings.set("left_width", lw)
        if lh and lh >= 40:
            self._log_h = lh
        if self._log_h >= 40:
            self.settings.set("log_height", int(self._log_h))
        for pm in self._panes.values():
            pm.store(self.settings)
        return self.settings.save()

    def _on_close(self):
        if self.busy and not messagebox.askyesno(
                "Іде операція", "Операція з рацією ще триває. Закрити програму зараз? Це може перервати запис.", default="no"):
            return
        if not self.confirm_leave_document("закрити програму"):
            return
        self.save_settings()
        self.destroy()

    # --- побудова ---------------------------------------------------------------------

    def _build_ui(self):
        self.columnconfigure(0, weight=1)
        self.rowconfigure(1, weight=1)
        style = ttk.Style(self)
        style.configure("Sash", sashthickness=gt.SASH, gripcount=gt.SASH_GRIP)   # R98-FIX9 Г3: межа з «хватом» (крапки по центру)
        # Дерево зливається з лівою колонкою (без власної рамки й окремого тла): порожнє місце під пунктами не виглядає «коробкою».
        self._icon_px = self._art_size()
        self._tile_px = self._tile_size()
        style.configure("Nav.Treeview", rowheight=self._tile_px + 2, background=gt.P["side"], fieldbackground=gt.P["side"],
                        foreground=gt.P["side_fg"], bordercolor=gt.P["side"], lightcolor=gt.P["side"], darkcolor=gt.P["side"], borderwidth=0,
                        indent=0)
        style.map("Nav.Treeview", background=[("selected", gt.P["nav_select"])], foreground=[("selected", gt.P["select_fg"])])
        style.layout("Nav.Treeview", [("Treeview.treearea", {"sticky": "nswe"})])

        # Вертикальна межа: зверху дерево + панель, знизу журнал (перетягується). Горизонтальна: дерево | панель (перетягується).
        self._build_topbar()
        self.vpane = ttk.PanedWindow(self, orient="vertical")
        self.vpane.grid(row=1, column=0, sticky="nsew")
        self.hpane = ttk.PanedWindow(self.vpane, orient="horizontal")
        self.vpane.add(self.hpane, weight=1)

        left = ttk.Frame(self.hpane, width=int(self.settings.get("left_width", 300) or 300), style="Side.TFrame")
        self.hpane.add(left, weight=0)
        self.left = left
        # R151: у бічній панелі лише меню розділів (кнопки документа, логотип і стан рації -- у верхній панелі), щоб на ноутбуці 1366x768 було видно всі пункти
        # R79: дерево зі смугами прокрутки, що з'являються лише коли пунктів більше, ніж місця (раніше нижні пункти просто зрізались)
        tree_box = ttk.Frame(left, style="Side.TFrame")
        tree_box.pack(fill="both", expand=True, padx=(6, 0), pady=(6, 0))
        self._tree_box = tree_box
        tree_box.columnconfigure(0, weight=1)
        tree_box.rowconfigure(0, weight=1)
        self.tree = ttk.Treeview(tree_box, show="tree", selectmode="browse", style="Nav.Treeview")
        self.tree.column("#0", width=200, stretch=True)
        self.tree.grid(row=0, column=0, sticky="nsew")
        self.tree_vsb = ttk.Scrollbar(tree_box, orient="vertical", command=self.tree.yview)
        self.tree_hsb = ttk.Scrollbar(tree_box, orient="horizontal", command=self.tree.xview)
        self.tree.configure(yscrollcommand=lambda a, b: self._tree_scroll(self.tree_vsb, a, b, 0, 1, "ns"),
                            xscrollcommand=lambda a, b: self._tree_scroll(self.tree_hsb, a, b, 1, 0, "ew"))
        self.tree.tag_configure("dim", foreground=gt.P["muted"])
        self.tree.tag_configure("grp", foreground=gt.P["group_muted"], font=("Segoe UI", 9, "bold"))      # R76 B3 / R150: заголовки груп «Дані» / «Сервіс»
        self._nav_icons = {}
        for gkey, gtitle, classes in SECTIONS:
            self.tree.insert("", "end", iid=gkey, text=gtitle, open=True, tags=("grp",))
            for cls in classes:
                img = self._nav_tile(cls.key)
                self.tree.insert(gkey, "end", iid=cls.key, text=NAV_TITLES.get(cls.key, cls.title), **({"image": img} if img is not None else {}))
        self.tree.bind("<<TreeviewSelect>>", self._on_tree_select)
        self.after(400, self._fit_tree_column)     # R79B: після першої розкладки, щоб minwidth не розпирав ліву колонку (інакше права частина вужчає й кнопки йдуть у 3 рядки)

        self.right = ttk.Frame(self.hpane)
        self.hpane.add(self.right, weight=1)
        self.right.columnconfigure(0, weight=1)
        self.right.rowconfigure(1, weight=1)
        self._build_docbar()

        # журнал (згортається; висота за замовчуванням -- 4 рядки, межу можна тягнути)
        self.log_frame = ttk.Frame(self.vpane)
        self.log_frame.columnconfigure(0, weight=1)
        self.log_frame.rowconfigure(1, weight=1)
        head = ttk.Frame(self.log_frame)
        head.grid(row=0, column=0, sticky="ew", padx=8, pady=(2, 0))
        ttk.Label(head, text="Журнал").pack(side="left")
        self.clear_btn = ttk.Button(head, text="Очистити", command=self.clear_log)
        self.clear_btn.pack(side="right")
        ttk.Label(head, text="(межу над журналом можна тягнути)", foreground=gt.P["muted"]).pack(side="left", padx=8)
        self.log_text = scrolledtext.ScrolledText(self.log_frame, height=4, state="disabled", font=("Consolas", 9))
        gt.style_text(self.log_text)
        self.log_text.grid(row=1, column=0, sticky="nsew", padx=8, pady=(2, 4))
        self._log_open = bool(self.settings.get("log_open", False))     # R151: журнал схований -- останнє повідомлення в рядку стану, «Журнал» відкриває
        self._log_h = int(self.settings.get("log_height", 0) or 0)
        if self._log_open:
            self.vpane.add(self.log_frame, weight=0)
        # R36 B2: подвійне клацання по межі повертає типове положення; мінімуми не дають стиснути частини до нечитабельності
        self.pane_tree = PaneMemory(self.hpane, "tree", default=lambda: 300, min_first=lambda: int(165 * ui_scale(self)),
                                    min_second=lambda: 360)      # R150: бічна панель тримає кнопки документа й стан рації -- не вужча за 165 px × масштаб
        self.pane_log = PaneMemory(self.vpane, "log", default=lambda: max(100, self.vpane.winfo_height() - self._default_log_height()),
                                   min_first=lambda: 160, min_second=self._min_log_height)

        # рядок стану: текст зліва; смужка прогресу з'являється ЛИШЕ на час операції; кнопка журналу справа
        bar = ttk.Frame(self)
        bar.grid(row=2, column=0, sticky="ew")
        ttk.Separator(bar, orient="horizontal").pack(fill="x")
        inner = ttk.Frame(bar)
        inner.pack(fill="x", padx=8, pady=4)
        self.status_label = ttk.Label(inner, text="Готово до роботи.", foreground=gt.P["ok"])
        self.status_label.pack(side="left")
        self.log_toggle = ttk.Button(inner, text="", command=self.toggle_log)
        self.log_toggle.pack(side="right")
        self.doc_label = ttk.Label(inner, text="Нічого не прочитано", foreground=gt.P["muted"])
        self.doc_label.pack(side="right", padx=12)
        self.progress = ttk.Progressbar(inner, mode="determinate", maximum=100, length=220)    # не пакується, доки нема операції
        self._progress_shown = False
        self._update_log_toggle()

    # --- межі панелей: збереження й відновлення ---------------------------------------------------

    def _on_first_map(self, e):
        """Межі панелей можна ставити лише коли вікно вже показано (до цього віджети мають розмір 1x1): одразу й ще раз за мить,
        коли вікно встигло розгорнутись на весь екран."""
        if e.widget is not self or self._sash_done:
            return
        self._sash_done = True
        self.after_idle(self._restore_sashes)
        self.after(250, self._restore_sashes)

    def _restore_sashes(self):
        """Після першого показу вікна: ширина лівої колонки й висота журналу з налаштувань (або типові)."""
        try:
            self.update_idletasks()
            lw = self.settings.get("left_width")
            if isinstance(lw, int) and not isinstance(lw, bool) and lw >= 120:
                self.hpane.sashpos(0, min(lw, max(160, self.hpane.winfo_width() - 360)))
            self._place_log_sash()
        except tk.TclError:
            pass

    def _min_log_height(self):
        """R79: найменша висота журналу = заголовок + два рядки тексту (за шрифтом і масштабом), щоб журнал не зникав, коли межу тягнуть донизу."""
        try:
            import tkinter.font as tkfont
            line = tkfont.Font(root=self, font=self.log_text.cget("font")).metrics("linespace")
            return max(40, self.log_frame.winfo_children()[0].winfo_reqheight() + 2 * line + 16)
        except (tk.TclError, IndexError):
            return 40

    def _default_log_height(self):
        return 100        # заголовок + 4 рядки. R79: збільшувати типове не можна -- test_cps_ui Q1 / test_r56_ui W7 фіксують запас під панель на 760x520; більший журнал -- кнопкою «Збільшити» або межею

    def _place_log_sash(self):
        if not self._log_open:
            return
        try:
            h = self.vpane.winfo_height()
            if h <= 1:
                return
            want = self._log_h if self._log_h >= 40 else self._default_log_height()
            self.vpane.sashpos(0, max(100, h - want))
        except tk.TclError:
            pass

    def _measure_sashes(self):
        """(ширина лівої колонки, висота журналу) за поточним положенням меж; None, якщо не виміряти."""
        left_w = log_h = None
        try:
            left_w = int(self.hpane.sashpos(0))
        except tk.TclError:
            pass
        if self._log_open:
            try:
                log_h = int(self.vpane.winfo_height() - self.vpane.sashpos(0))
            except tk.TclError:
                pass
        return left_w, log_h

    def register_pane(self, name, pane, default, min_first=None, min_second=None, request=True):
        """R36 B2: межа всередині панелі. Положення береться з налаштувань (або типове) щойно панель показано, подвійне клацання по межі повертає
        типове, а при закритті програми положення записується (save_settings). Повертає PaneMemory."""
        pm = PaneMemory(pane, name, default, min_first, min_second, request=request)
        self._panes[name] = pm
        pm.update_request()

        def _try(_e=None):
            if not pm.restored:
                pm.restore(self.settings)
        pane.bind("<Map>", lambda e: pane.after_idle(_try) if e.widget is pane else None, add="+")
        pane.bind("<Configure>", lambda e: _try() if e.widget is pane else None, add="+")
        pane.after(250, _try)
        return pm

    # --- панель документа -------------------------------------------------------------------

    @staticmethod
    def _tree_scroll(sb, first, last, row, col, sticky):
        """Смуга прокрутки з'являється, лише коли вміст не вміщується (R79)."""
        sb.set(first, last)
        if float(first) <= 0.0 and float(last) >= 1.0:
            sb.grid_remove()
        else:
            sb.grid(row=row, column=col, sticky=sticky)

    def _fit_tree_column(self):
        """R79: мінімальна ширина стовпця дерева = найдовша назва (з відступом і заголовками груп жирним), виміряна шрифтами, -- довга назва не обрізається,
        а за браком місця з'являється горизонтальна смуга."""
        try:
            f = tkfont.Font(root=self, font=("Segoe UI", 10))
            fb = tkfont.Font(root=self, font=("Segoe UI", 10, "bold"))
            px = 0
            for gkey, gtitle, classes in SECTIONS:
                px = max(px, fb.measure(gtitle) + 16)
                for cls in classes:
                    # R150: у пунктів є значок (ширина картинки з прозорим запасом), відступу дерева нема (indent=0)
                    img = self._nav_tile(cls.key)
                    iw = img.width() if img is not None else 0
                    px = max(px, f.measure(NAV_TITLES.get(cls.key, cls.title)) + iw + 20)
            self._tree_need = int(px)
            self.tree.column("#0", minwidth=int(px), width=int(px))
            # R150: при запуску бічна панель така, щоб назви з значками вміщались без горизонтальної смуги (на вузькому вікні межа сама
            # не дасть правій частині стати вужчою за мінімум, тоді смуга лишається); далі ширину задає користувач, тягнучи межу
            self.update_idletasks()
            want = int(px) + 8 + max(1, self.tree_vsb.winfo_reqwidth()) + 4
            want = min(want, int(self.winfo_width() * 0.26))      # не більше чверті вікна: на великому масштабі -- смуга під меню, а не тісні розділи
            if self.pane_tree.position() < want:
                self.pane_tree.set(want)
        except tk.TclError:
            pass

    def _art_size(self):
        """R150: розмір значків меню за масштабом екрана (16 px при 100 %)."""
        want = 16 * ui_scale(self)
        return min(cps_art.ICONS["list"], key=lambda s: abs(s - want))

    def _art_image(self, table, base):
        """tk.PhotoImage з PNG у base64 найближчого до base × масштаб розміру; None, якщо Tk не читає PNG."""
        want = base * ui_scale(self)
        size = min(table, key=lambda s: abs(s - want))
        try:
            return tk.PhotoImage(master=self, data=table[size])
        except tk.TclError:
            return None

    def _tile_size(self):
        """R151: розмір плитки меню за масштабом екрана (20 px при 100 %: усі пункти вміщаються на ноутбуці 1366x768)."""
        want = 20 * ui_scale(self)
        return min(cps_art.TILES["channels"], key=lambda s: abs(s - want))

    def _nav_tile(self, key):
        """Кольорова плитка розділу (як у головному меню рації) з прозорим відступом праворуч від назви; None, якщо Tk не читає PNG."""
        if key not in cps_art.TILES:
            return self._nav_icon(cps_art.SECTION_ICONS.get(key))
        name = "tile:" + key
        if name not in self._nav_icons:
            try:
                icon = tk.PhotoImage(master=self, data=cps_art.TILES[key][self._tile_px])
                gap = max(6, self._tile_px // 3)
                img = tk.PhotoImage(master=self, width=icon.width() + gap, height=icon.height())
                img.tk.call(img, "copy", icon, "-to", 0, 0)
                self._nav_icons[name] = img
            except tk.TclError:
                self._nav_icons[name] = None
        return self._nav_icons[name]

    def _nav_icon(self, name):
        if not name or name not in cps_art.ICONS:
            return None
        if name not in self._nav_icons:
            try:
                icon = tk.PhotoImage(master=self, data=cps_art.ICONS[name][self._icon_px])
                # у Treeview між значком і назвою відступу нема -- даємо прозорий запас праворуч
                gap = max(4, self._icon_px // 3)
                img = tk.PhotoImage(master=self, width=icon.width() + gap, height=icon.height())
                img.tk.call(img, "copy", icon, "-to", 0, 0)
                self._nav_icons[name] = img
            except tk.TclError:
                self._nav_icons[name] = None
        return self._nav_icons[name]

    def _build_topbar(self):
        """R151: верхня панель -- логотип і назва, дії над документом (як були в бічній панелі), праворуч стан рації. Бічна панель лишається
        для меню, тож на ноутбуці 1366x768 видно всі розділи без прокрутки."""
        top = ttk.Frame(self, style="Side.TFrame")
        top.grid(row=0, column=0, sticky="ew")
        self.topbar = top
        k = ui_scale(self)
        head = ttk.Frame(top, style="Side.TFrame")
        head.pack(side="left", padx=(int(12 * k), int(18 * k)), pady=int(8 * k))
        self._logo = self._art_image(cps_art.LOGO, 32)
        if self._logo is not None:
            ttk.Label(head, image=self._logo, style="Side.TLabel").pack(side="left", padx=(0, int(8 * k)))
        title = ttk.Label(head, text="OpenTYT CPS", font=("Segoe UI", 13, "bold"), style="Side.TLabel")
        title.pack(side="left")
        self._top_title = title
        Tooltip(title, lambda: "%s\n%s · автор UW5ELK" % (APP_TITLE, self.build_info))
        self.docbar_radio = ttk.Label(top, text="", style="Side.TLabel", font=("Segoe UI", 10, "bold"))
        self.docbar_radio.pack(side="right", padx=(8, int(14 * k)))
        self._build_side_actions(top)
        ttk.Separator(self, orient="horizontal").grid(row=0, column=0, sticky="sew")

    def _build_side_actions(self, top):
        """Дії над документом у верхній панелі: «Прочитати з рації» і «Записати в рацію» -- головні (з назвою завжди), далі файл і «Відкинути».
        На вузькому вікні файлові кнопки -- лише значки (назва в підказці). Недоступне не зникає, а вимкнено з причиною (docbar_note над розділом)."""
        box = ttk.Frame(top, style="Side.TFrame")
        box.pack(side="left", fill="y", pady=int(8 * ui_scale(self)))
        self._docbtn_row = box
        self.docbtn = {}
        self._btn_icons = {}
        for key, icon in (("open_radio", "download"), ("write", "upload"), ("open_file", "folder"), ("save_as", "save"), ("discard", "refresh")):
            img = self._art_image(cps_art.ICONS[icon], 16)
            if img is not None:
                self._btn_icons[key] = img
        dark = self._art_image(cps_art.ICONS_DARK["upload"], 16)
        if dark is not None:
            self._btn_icons["write_dirty"] = dark
        for key, text, cmd in (("open_radio", "Прочитати з рації", lambda: self.doc_open_radio()),
                               ("write", "Записати в рацію", lambda: self.doc_write()),
                               ("open_file", "Відкрити файл...", lambda: self.doc_open_file()),
                               ("save_as", "Зберегти у файл...", lambda: self.doc_save_as()),
                               ("discard", "Відкинути зміни", lambda: self.doc_discard())):
            b = ttk.Button(box, text=text, command=cmd, style=DOCBTN_STYLE[key])
            self.docbtn[key] = b
            if key in ("open_radio", "write"):
                Tooltip(b, lambda k=key: self.doc_reasons().get(k) if self.docbtn[k].instate(["disabled"]) else "")
            else:
                Tooltip(b, lambda k=key, tx=text: tx if self._side_compact else (self.doc_reasons().get(k) or "" if self.docbtn[k].instate(["disabled"]) else ""))
        self._side_compact = None
        self._layout_side_actions(False)
        top.bind("<Configure>", self._on_top_resize, add="+")

    def _layout_side_actions(self, compact):
        """Звичайний вигляд -- усі кнопки з назвами; компактний (вузьке вікно) -- «Відкрити / Зберегти / Відкинути» лише значками."""
        if compact == self._side_compact:
            return
        self._side_compact = compact
        k = ui_scale(self)
        for b in self.docbtn.values():
            b.pack_forget()
        for key in ("open_radio", "write", "open_file", "save_as", "discard"):
            img = self._btn_icons.get(key)
            icon_only = compact and key not in ("open_radio", "write")
            self.docbtn[key].config(compound=("image" if icon_only else "left") if img is not None else "text", image=img or "")
            gap = int(18 * k) if key == "write" else int(6 * k)
            self.docbtn[key].pack(side="left", padx=(0, gap))
        if hasattr(self, "tree"):
            self.refresh_docbar()

    def _on_top_resize(self, e):
        if e.widget is self.topbar:
            self._top_relayout()

    TOP_LEVELS = ((False, True, 0), (True, True, 0), (True, False, 0), (True, False, 1), (True, False, 2))   # (файли значками, назва програми, стан: 0 повно / 1 коротко / 2 лише крапка)

    def _top_relayout(self):
        """Вузьке вікно: спершу файлові кнопки -- лише значками, далі від назви програми лишається логотип, а якщо й так тісно -- стан рації коротко
        (повний -- у підказці). Рівень обирається за тим, чи влазить уміст верхньої панелі (її запитана ширина) у її справжню ширину --
        міряються самі віджети, тож це однаково працює з будь-яким шрифтом і масштабом. Викликається при зміні ширини й тексту стану рації."""
        if getattr(self, "_top_busy", False):
            return
        self._top_busy = True
        try:
            width = self.topbar.winfo_width()
            if width <= 1:
                return
            for level in self.TOP_LEVELS:
                self._top_apply(*level)
                self.update_idletasks()
                if self.topbar.winfo_reqwidth() <= width:
                    break
        except tk.TclError:
            pass
        finally:
            self._top_busy = False

    def _top_apply(self, compact, title, short):
        if short != self._radio_short:
            self._radio_short = short
            full, sh, kind = self._radio_texts()
            self.docbar_radio.config(text=(full, sh, "●")[short], foreground=gt.P[kind])
        self._layout_side_actions(compact)
        if title != bool(self._top_title.winfo_manager()):
            if title:
                self._top_title.pack(side="left")
            else:
                self._top_title.pack_forget()

    def _build_docbar(self):
        """Над усіма розділами: причина, чому дія над документом недоступна (кнопки документа -- у бічній панелі, R150)."""
        bar = ttk.Frame(self.right)
        bar.grid(row=0, column=0, sticky="ew")
        self.docbar = bar
        self.docbar_note = gd.autowrap(ttk.Label(bar, text="", wraplength=700, justify="left", foreground=gt.P["warn"]), bar, margin=28)
        self._docbar_note_shown = False

    def refresh_docbar(self):
        """Стан кнопок документа й підпис-причина поруч (кодплаг заблоковано, рації нема, тип рації не той тощо)."""
        if not hasattr(self, "docbtn"):
            return
        reasons = self.doc_reasons()
        dirty = bool(self.doc is not None and self.doc.modified)
        for key, b in self.docbtn.items():
            try:
                b.config(state="disabled" if reasons.get(key) else "normal")
                if key == "write":                       # світлий акцент, коли є що записувати
                    b.config(style="WriteDirty.TButton" if dirty else DOCBTN_STYLE[key])
                    img = self._btn_icons.get("write_dirty" if dirty else "write")
                    if img is not None and str(b.cget("image")):
                        b.config(image=img)
            except tk.TclError:
                pass
        self._refresh_docbar_line(dirty)
        # причина показується один раз: насамперед для «Записати», далі для «Відкрити з рації»; «Відкрийте кодплаг…» -- не причина, а підказка
        shown = ""
        for key in ("write", "open_radio"):
            r = reasons.get(key)
            if r and r not in (HINT_NO_DOC, BUSY_REASON):
                shown = ("Запис у рацію: " if key == "write" else "") + r
                break
        self.docbar_note.config(text=shown)
        if shown and not self._docbar_note_shown:
            self.docbar_note.pack(anchor="w", padx=12, pady=(8, 2))
            self._docbar_note_shown = True
            self._rewrap_docbar_note()
        elif not shown and self._docbar_note_shown:
            self.docbar_note.pack_forget()
            self._docbar_note_shown = False

    def _rewrap_docbar_note(self):
        """R79: wraplength жовтогарячого рядка = ширина панелі мінус поля (а не 700 за замовчуванням), у т.ч. одразу після появи рядка."""
        try:
            w = self.docbar.winfo_width()
            if w <= 1:
                w = self.right.winfo_width()
            if w > 1:
                self.docbar_note.config(wraplength=max(180, w - 28))
        except tk.TclError:
            pass

    _radio_short = 0          # R151: на дуже вузькому вікні (великий масштаб) стан рації -- коротко, повний текст у підказці

    def _radio_texts(self):
        c = self.conn
        if c.state == "found":
            return "● рація: %s" % (c.port or "є"), "● %s" % (c.port or "рація"), "ok"
        if c.state == "unknown":
            return "● пошук рації...", "● пошук...", "info"
        return "● рації нема", "● нема", "err"

    def _refresh_docbar_line(self, dirty):
        full, short, kind = self._radio_texts()
        self.docbar_radio.config(text=(full, short, "●")[int(self._radio_short)], foreground=gt.P[kind])
        if full != getattr(self, "_radio_last", None):          # інший стан -- інша ширина підпису: перерахувати верхню панель
            self._radio_last = full
            if hasattr(self, "topbar") and not getattr(self, "_top_busy", False):
                self.after_idle(self._top_relayout)
        if not getattr(self, "_radio_tip", False):
            self._radio_tip = True
            Tooltip(self.docbar_radio, lambda: self._radio_texts()[0] if self._radio_short else "")

    # --- дерево і розділи -------------------------------------------------------------------

    def _on_tree_select(self, _e):
        sel = self.tree.selection()
        if sel:
            want = getattr(self, "_tab_wanted", None)
            self._tab_wanted = None
            self._show(want if want and TAB_OF.get(want) == sel[0] else sel[0])

    def _tabbook(self, group):
        """R151: вкладки розділу-групи (ttk.Notebook у правій області); панелі вкладок створюються при першому показі."""
        nb = self._tabbooks.get(group)
        if nb is None:
            nb = ttk.Notebook(self.right)
            self._tabbooks[group] = nb
            self._tab_frames = getattr(self, "_tab_frames", {})
            for key, text in TAB_GROUPS[group]:
                f = ttk.Frame(nb)
                f.rowconfigure(0, weight=1)
                f.columnconfigure(0, weight=1)
                nb.add(f, text="  %s  " % text)
                self._tab_frames[key] = f
            nb.bind("<<NotebookTabChanged>>", lambda _e, g=group: self._on_tab_changed(g), add="+")
        return nb

    def _on_tab_changed(self, group):
        nb = self._tabbooks[group]
        try:
            idx = nb.index("current")
        except tk.TclError:
            return
        key = TAB_GROUPS[group][idx][0]
        if self._current in TAB_OF and TAB_OF[self._current] == group and key != self._current:
            self._show(key)

    def get_panel(self, key):
        """Панель розділу (створюється при першому зверненні)."""
        if key not in self._panels:
            d = self._defs[key]
            parent = self.right
            if key in TAB_OF:
                self._tabbook(TAB_OF[key])
                parent = self._tab_frames[key]
            if d["cls"].scroll:
                host = ScrollFrame(parent)
                panel = d["cls"](host.inner, self)
                panel.pack(fill="both", expand=True)
            else:
                panel = d["cls"](parent, self)
                host = panel
            if key in TAB_OF:
                host.grid(row=0, column=0, sticky="nsew")
                host = self._tabbooks[TAB_OF[key]]
            self._panels[key] = panel
            self._hosts[key] = host
        return self._panels[key]

    def show(self, key):
        """Перейти до розділу (так само, як клацнути його в дереві). Ключ групи веде до її ПЕРШОГО розділу."""
        key = self._resolve(key)
        item = TAB_OF.get(key, key)               # вкладка -- пункт її групи в дереві
        if self.tree.selection() != (item,):
            self._tab_wanted = key
            self.tree.selection_set(item)
        self.tree.see(item)
        self._show(key)

    def _resolve(self, key):
        """Група дерева -> її перший розділ (і розгортається); невідомий ключ -> стандартний розділ."""
        if key not in self._defs:
            return DEFAULT_SECTION
        d = self._defs[key]
        if d["cls"] is None:
            self.tree.item(key, open=True)
            return d["children"][0].key
        return key

    def _show(self, key):
        if key not in self._defs:
            return
        if self._defs[key]["cls"] is None:       # клік по групі: розгорнути її й відкрити перший розділ
            self.show(key)
            return
        panel = self.get_panel(key)
        if self._current is not None and self._current != key and self._hosts[self._current] is not self._hosts[key]:
            self._hosts[self._current].grid_remove()
        self._hosts[key].grid(row=1, column=0, sticky="nsew")
        if key in TAB_OF:
            nb = self._tabbooks[TAB_OF[key]]
            want = [k for k, _t in TAB_GROUPS[TAB_OF[key]]].index(key)
            if nb.index("current") != want:
                self._current = key          # щоб <<NotebookTabChanged>> не перемикав назад
                nb.select(want)
        changed = key != self._current
        self._current = key
        panel.on_show()
        if changed:
            self.settings.set("section", key)
            self.settings.save()

    @property
    def current_key(self):
        return self._current

    def section_keys(self):
        return list(self._defs)

    def _refresh_all(self):
        """Оновити стан кнопок поточної панелі, панелі документа й приглушення пунктів дерева."""
        self.refresh_docbar()
        if self._current is not None and self._current in self._panels:
            self._panels[self._current].refresh_state()
        for key, d in self._defs.items():
            cls = d["cls"]
            if not self.tree.exists(key):
                continue                      # R151: вкладка розділу-групи (напр. «Мої позиції» в «APRS і позиціях»)
            dim = bool(cls is not None and cls.radio_only and not self.conn.found)
            self.tree.item(key, tags=("grp",) if cls is None else (("dim",) if dim else ()))

    # --- журнал, стан, прогрес -----------------------------------------------------------------

    def log(self, text):
        if threading.current_thread() is not threading.main_thread():
            self.queue.put(("log", text))
            return
        self.log_text.config(state="normal")
        self.log_text.insert("end", text + "\n")
        self.log_text.see("end")
        self.log_text.config(state="disabled")

    def clear_log(self):
        self.log_text.config(state="normal")
        self.log_text.delete("1.0", "end")
        self.log_text.config(state="disabled")

    def _update_log_toggle(self):
        self.log_toggle.config(text="Журнал ▼" if self._log_open else "Журнал ▲")

    def toggle_log(self):
        if self._log_open:
            _lw, lh = self._measure_sashes()
            if lh and lh >= 40:
                self._log_h = lh               # висота, яку лишив користувач, -- для наступного показу
            self.vpane.forget(self.log_frame)
            self._log_open = False
        else:
            self._log_open = True
            self.vpane.add(self.log_frame, weight=0)
            self.update_idletasks()
            self._place_log_sash()
        self._update_log_toggle()
        self.settings.set("log_open", self._log_open)
        self.settings.save()

    def set_status(self, text, kind="info"):
        self.status_label.config(text=text, foreground=gt.P[STATUS_COLORS.get(kind, "info")])
        if kind == "err" and not self._log_open and self.settings.get("log_auto_open", True):
            self.toggle_log()          # R151: журнал схований -- при помилці відкривається сам (подробиці там)

    def set_progress(self, value):
        self.progress["value"] = value

    def _show_progress(self, on):
        """Смужка прогресу видна лише під час операції (після завершення й після помилки ховається)."""
        if on and not self._progress_shown:
            self.progress.pack(side="right", padx=8)
            self._progress_shown = True
        elif not on and self._progress_shown:
            self.progress.pack_forget()
            self._progress_shown = False

    def on_aes_slots_changed(self):
        """Головний потік: панель «AES-ключі» оновила список зайнятих слотів -- редактор каналу перемальовує підказки."""
        for p in self._panels.values():
            if hasattr(p, "on_aes_slots"):
                p.on_aes_slots()

    def post(self, fn):
        """Виконати fn() у головному потоці (безпечно викликати з робочого)."""
        self.queue.put(("call", fn))

    def post_progress(self, pct):
        self.queue.put(("progress", pct))

    def cps_progress(self, pct, text):
        self.queue.put(("progress", pct))
        self.queue.put(("status", text))

    def _poll_queue(self):
        try:
            while True:
                kind, payload = self.queue.get_nowait()
                try:
                    if kind == "log":
                        self.log(payload)
                    elif kind == "progress":
                        self.progress["value"] = payload
                    elif kind == "status":
                        self.set_status(payload, "info")
                    elif kind == "call":
                        payload()
                    elif kind == "confirm":
                        self._on_confirm_request(*payload)
                    elif kind == "taskdone":
                        self._on_task_done(*payload)
                except Exception:  # noqa: BLE001 -- помилка в обробнику не повинна зупиняти опитування черги
                    self.log("!!! Внутрішня помилка інтерфейсу:\n" + traceback.format_exc())
        except queue.Empty:
            pass
        self._poll_id = self.after(50, self._poll_queue)

    def destroy(self):
        if getattr(custom_data.ROOM_HOOK, "__self__", None) is self:
            custom_data.ROOM_HOOK = None
        if gd.GEOMETRY_STORE is self.settings:          # R50: пам'ять розмірів діалогів належить цьому застосунку
            gd.GEOMETRY_STORE = None
            gd.uninstall_message_boxes()
        for attr in ("_poll_id", "_ad_id"):
            try:
                self.after_cancel(getattr(self, attr))
            except (AttributeError, tk.TclError):
                pass
        super().destroy()

    # --- підтвердження з робочого потоку ----------------------------------------------------------

    def _room_hook(self, ser, data_type, new_len):
        """Для custom_data.write_block (робочий потік): місця для нового блока нема -> запропонувати ущільнення області й виконати його."""
        from .common import output_dir
        return custom_compact.ensure_room(ser, data_type, new_len, confirm=self.confirm_from_worker, safety_dir=output_dir(),
                                          progress=self.cps_progress, log=print)

    def confirm_from_worker(self, text, _plan=None):
        """Викликається з робочого потоку: питання показує головний потік, цей потік чекає на відповідь."""
        done = threading.Event()
        answer = {"yes": False}
        self.queue.put(("confirm", (text, done, answer)))
        done.wait()
        return answer["yes"]

    def _on_confirm_request(self, text, done, answer):
        try:
            answer["yes"] = bool(gd.confirm_dialog(self, "Підтвердження запису в рацію", text, yes="Записати в рацію", no="Скасувати"))
        finally:
            done.set()

    # --- підключення ---------------------------------------------------------------------------------

    def refresh_connection(self, force=False):
        """Знайти рацію й прочитати її RADIO_INFO (у фоні). Не плутається під ногами іншої операції: чекає, поки вона закінчиться."""
        if self.busy:
            if force:
                self.set_status("Зачекай завершення поточної операції, тоді натисни «Оновити».", "warn")
            else:
                self.after(1500, self.refresh_connection)
            return
        self.conn.invalidate()
        self._refresh_all()
        self.run_task(self.conn.probe, "Шукаю рацію...", quiet=True, ok_status=None, on_done=self._probe_done)

    # --- R73: повторний пошук рації після перезавантаження опитуванням (замість сліпих reconnect_ms) ---------------------------------

    def _reconnect_start(self, limit_ms):
        self._rc = reconnect.ReconnectPolicy(limit_ms, time.monotonic)
        self._rc_active = True
        self.after(int(self._rc.first_delay_ms()), self._reconnect_tick)

    def _reconnect_tick(self):
        if self.busy:                                   # інша операція йде -- не втручаємось, спробуємо трохи згодом
            self.after(reconnect.STEP_MS, self._reconnect_tick)
            return
        self.conn.invalidate()
        if not self.run_task(self.conn.probe, "Шукаю рацію...", quiet=True, ok_status=None, on_done=self._reconnect_probed):
            self.after(reconnect.STEP_MS, self._reconnect_tick)

    def _reconnect_probed(self, conn):
        verdict, delay = self._rc.feed(bool(conn.found and conn.info))
        if verdict == "retry":
            self.after(int(delay), self._reconnect_tick)
            return
        self._rc_active = False
        self._probe_done(conn)

    def _probe_done(self, conn):
        announce, self._ad_pending = self._ad_pending, False
        if conn.found:
            self.set_status("Рацію знайдено: {}.".format(conn.port), "ok")
            if announce:
                self.log("Рацію підключено на {}.".format(conn.port))
        else:
            if announce:
                self.log("Порт рації з'явився, але рацію підключити не вдалося.")
            self.set_status("Рацію не знайдено.", "warn")
        self.set_progress(0)

    # --- R76: автовиявлення рації за списком портів (порт не відкривається; пошук -- той самий, що «Оновити») ---------------------------

    def _autodetect_blocked(self):
        """Не втручатись: іде операція, повторний пошук після запису (R73) або відкрито модальне вікно."""
        if self.busy or self._rc_active:
            return True
        try:
            return self.grab_current() is not None
        except tk.TclError:
            return False

    def _autodetect_start(self):
        self._ad = autodetect.PortDetector(autodetect.scan_radio_ports, self._autodetect_blocked, log=self.log)
        self._ad_id = self.after(autodetect.SCAN_MS, self._autodetect_tick)

    def _autodetect_tick(self):
        delay = self._ad.next_delay_ms()
        try:
            if self._ad.begin():
                threading.Thread(target=self._autodetect_scan, daemon=True).start()
        except Exception:  # noqa: BLE001 -- автовиявлення не повинно ламати застосунок
            self.log("!!! Автопошук рації:\n" + traceback.format_exc())
        self._ad_id = self.after(delay, self._autodetect_tick)

    def _autodetect_scan(self):
        res = self._ad.scan_safely()
        self.queue.put(("call", lambda: self._autodetect_done(res)))

    def _autodetect_done(self, res):
        action = self._ad.finish(res, self.conn.found, self.conn.port)
        if action == "appeared":
            self.log("Виявлено порт рації: {}. Підключаюсь...".format(", ".join(self._ad.stable)))
            self._ad_pending = True
            self.refresh_connection(force=False)
        elif action == "vanished":
            old = self.conn.port
            self.conn.mark_absent()
            self.log("Рацію не знайдено (порт {} зник).".format(old or "?"))
            self.set_status("Рацію не знайдено.", "warn")
            self._refresh_all()

    # --- виконавець фонових операцій -------------------------------------------------------------------

    def run_task(self, fn, status_text, on_done=None, fail_suffix="\n\nФайл не збережено.", plain_errors=False, ok_status="Готово.",
                 quiet=False, reconnect_ms=None):
        """Запустити fn() у потоці (stdout -> журнал). Одна операція за раз.
        on_done(result)  -- після успіху (у головному потоці); без неї для звичайних (не plain) завдань показується «Збережено: ...».
        fail_suffix      -- дописується до тексту помилки у вікні;
        plain_errors     -- помилка = str(виняток) у вікні «Щось пішло не так: ...» (так було в AES, RCTL, APRS);
        ok_status        -- текст рядка стану після успіху (None -- не чіпати, його виставить on_done);
        quiet            -- без розділювача в журналі й без вікон помилок (фонове опитування);
        reconnect_ms     -- після завершення повторно знайти рацію (вона перезавантажується / змінила порт)."""
        if self.busy:
            return False
        self.busy = True
        self._task = {"on_done": on_done, "fail_suffix": fail_suffix, "plain": plain_errors, "ok_status": ok_status, "quiet": quiet,
                      "reconnect_ms": reconnect_ms}
        self.progress["value"] = 0
        self._show_progress(not quiet)
        self.set_status(status_text, "info")
        if not quiet:
            self.log("=" * 30)
            self.log(status_text)
        self._refresh_all()

        def worker():
            old_stdout = sys.stdout
            sys.stdout = QueueWriter(self.queue)
            ok, reason, result = False, None, None
            try:
                # R71: КОЖНА операція з рацією міряється справжнім годинником ПК і лічильниками обміну; рядок «Вимір ...» іде в журнал (фонові опитування -- без нього)
                if quiet:
                    result = fn()
                else:
                    with io_stats.measure(status_text.rstrip(".")):
                        result = fn()
                ok = True
            except cps.CpsError as e:
                reason = str(e)
            except SystemExit as e:
                reason = "exit_{}".format(e.code)
            except Exception as e:  # noqa: BLE001 -- показуємо будь-яку помилку, не ховаємо
                reason = str(e) if plain_errors else "несподівана помилка: {}".format(e)
            finally:
                sys.stdout = old_stdout
                self.queue.put(("taskdone", (ok, reason, result)))

        threading.Thread(target=worker, daemon=True).start()
        return True

    def _on_task_done(self, ok, reason, result):
        t, self._task = self._task, None
        self.busy = False
        self._show_progress(False)        # і після успіху, і після помилки
        if not ok and reason and "рацію не знайдено" in reason.lower():
            self.conn.mark_absent()
        self._refresh_all()
        if t["reconnect_ms"]:
            self._reconnect_start(t["reconnect_ms"])
        if ok:
            if t["ok_status"]:
                self.progress["value"] = 100
                self.set_status(t["ok_status"], "ok")
            if t["on_done"] is not None:
                t["on_done"](result)
            elif not t["plain"] and not t["quiet"]:
                messagebox.showinfo("Готово", "Збережено:\n" + "\n".join(result or []))
            return
        self.set_status("Помилка." if t["plain"] else "Не вдалося.", "err")
        self.log("!!! Помилка: {}".format(reason))
        if t["quiet"]:
            return
        if t["plain"]:
            messagebox.showerror("Помилка", "Щось пішло не так: {}".format(reason))
            return
        full = "{}{}".format(reason, t["fail_suffix"])
        if full.count("\n") > 8 or len(full) > 700:          # довгий перелік проблем імпорту -- у темному вікні з прокруткою
            gd.text_dialog(self, "Помилка", full)
        else:
            messagebox.showerror("Помилка", full)


def main():
    try:
        app = CpsApp()
        app.mainloop()
    except Exception as e:  # noqa: BLE001 -- останній рубіж: показати хоч щось, а не мовчки згаснути
        detail = traceback.format_exc()
        try:
            messagebox.showerror("Помилка запуску", "{}\n\n{}".format(e, detail))
        except Exception:
            try:
                import ctypes
                ctypes.windll.user32.MessageBoxW(0, "{}\n\n{}".format(e, detail), "TYT MD-UV390UKR -- Помилка запуску", 0x10)
            except Exception:
                pass
        sys.exit(1)
