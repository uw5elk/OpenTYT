#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""gui_theme.py -- R26 V3: темна тема для всіх вікон прошивальника (головне, AES, RCTL, перегляд кодплага, діалоги).

ОДНА палітра -- словник PALETTE нижче. Жодного кольору в інших файлах прошивальника рядком «#rrggbb» бути не повинно
(тест test_gui_theme.py обходить файли й шукає літерали). Тема одна й завжди увімкнена: перемикача нема (брифом так задано).

Що покрито: ttk Frame / LabelFrame / Label / Button / Entry / Spinbox / Combobox / Checkbutton / Radiobutton / Notebook / Treeview /
Scrollbar / Progressbar / Separator + класичні tk Text / ScrolledText / Listbox / Menu / Toplevel (їх ttk-стиль не торкається).

ЩО ЛИШАЄТЬСЯ СВІТЛИМ (обмеження платформи, а не недогляд): системні діалоги messagebox.* і filedialog.* -- їх малює сама ОС
(Windows), Tk змінити їх колір не може. Підтвердження запису й довгі списки проблем показує НАШ діалог (gui_dialogs.py) -- він темний.

Контраст: кожна пара «текст / тло», що реально зустрічається, має відношення яскравостей не менше 4,5 : 1 (WCAG AA) --
CONTRAST_PAIRS нижче, перевіряє test_gui_theme.py. Стан не передається лише кольором: у кожного стану є слово (Готово / Помилка / ...).
"""

PALETTE = {
    "bg": "#171a21",            # тло вікон
    "surface": "#20242d",       # панелі, рамки, шапки таблиць, вкладки
    "field": "#11141a",         # поля вводу, таблиці, журнал
    "fg": "#e8eaef",            # основний текст
    "muted": "#a6acb8",         # другорядний текст (версія, автор, підказки)
    "border": "#3d4455",        # рамки й розділювачі
    "accent": "#7db4ff",        # посилання, фокус, індикатор
    "button_bg": "#2c3240",
    "button_hover": "#3a4256",
    "button_fg": "#e8eaef",
    "disabled_bg": "#1c2028",
    "disabled_fg": "#8d95a4",
    "select_bg": "#2f5597",     # виділення в таблицях і текстових полях
    "select_fg": "#ffffff",
    "ok": "#62d58f",            # статус «Готово»
    "info": "#82c4ff",          # статус «іде робота»
    "warn": "#e6b84a",          # попередження («заблоковано», «обережно»)
    "err": "#ff8279",           # помилка
    # R76: кнопки панелі документа -- по три відтінки (спокій / наведення / натиснуто); текст на них -- білий або майже чорний (див. CONTRAST_PAIRS)
    "read_bg": "#1a5fd1", "read_hover": "#1f6feb", "read_press": "#124a9e", "read_fg": "#ffffff",         # «Прочитати з рації»: яскравий синій
    "write_bg": "#b53a08", "write_hover": "#c2410c", "write_press": "#8f2f06", "write_fg": "#ffffff",     # «Записати в рацію»: теплий помаранчевий
    "dirty_bg": "#f59e0b", "dirty_hover": "#fbb02e", "dirty_press": "#d98a06", "dirty_fg": "#1a1204",     # те саме, коли є незбережені зміни: світлий акцент
    "file_bg": "#39435a", "file_hover": "#4a5878", "file_press": "#2a3347", "file_fg": "#f4f6fa",         # файлові кнопки: нейтральні, але яскравіші за звичайні
    "ghost_fg": "#c5cbd8", "ghost_hover": "#2c3240",                                                       # «Відкинути зміни»: стримана, без заливки
    "nav_select": "#2b64c4",    # вибраний пункт дерева (яскравіший за select_bg)
    "group_fg": "#7db4ff",      # заголовки груп дерева «Дані» / «Сервіс»
    # R150: новий вигляд (бічна панель темніша за робочу область, розділи -- картки з заокругленими кутами)
    "side": "#10131a",          # тло бічної панелі (меню розділів, кнопки документа)
    "side_fg": "#c5cbd8",       # пункти меню
    "group_muted": "#8d95a4",   # заголовки груп меню
    "card_border": "#343c4e",   # рамка картки (LabelFrame) і заокруглених кнопок
}

# Пари (текст, тло), контраст яких мусить бути >= 4,5. Тло -- із найгіршим для цього тексту набором.
CONTRAST_PAIRS = [
    ("fg", "bg"), ("fg", "surface"), ("fg", "field"),
    ("muted", "bg"), ("muted", "surface"), ("muted", "field"),
    ("button_fg", "button_bg"), ("button_fg", "button_hover"),
    ("disabled_fg", "disabled_bg"), ("disabled_fg", "bg"),
    ("select_fg", "select_bg"),
    ("ok", "bg"), ("ok", "surface"), ("ok", "field"),
    ("info", "bg"), ("info", "surface"), ("info", "field"),
    ("warn", "bg"), ("warn", "surface"), ("warn", "field"),
    ("err", "bg"), ("err", "surface"), ("err", "field"),
    ("accent", "bg"), ("accent", "surface"), ("accent", "field"),
    # R76
    ("read_fg", "read_bg"), ("read_fg", "read_hover"), ("read_fg", "read_press"),
    ("write_fg", "write_bg"), ("write_fg", "write_hover"), ("write_fg", "write_press"),
    ("dirty_fg", "dirty_bg"), ("dirty_fg", "dirty_hover"), ("dirty_fg", "dirty_press"),
    ("file_fg", "file_bg"), ("file_fg", "file_hover"), ("file_fg", "file_press"),
    ("ghost_fg", "bg"), ("ghost_fg", "ghost_hover"),
    ("select_fg", "nav_select"), ("group_fg", "bg"),
    # R150
    ("fg", "side"), ("muted", "side"), ("side_fg", "side"), ("group_muted", "side"), ("ok", "side"), ("err", "side"), ("info", "side"),
    ("warn", "side"),
]

P = PALETTE

# R36 B4: ОДНА шкала відступів на все вікно. Усі нові відступи -- кратні GAP; не писати у віджетах «магічні» числа, брати звідси.
GAP = 8                # проміжок між сусідніми елементами однієї групи (кнопки в рядку, підпис і поле)
PAD = 12               # поле панелі зліва/справа (заголовки, форми, таблиці)
SECTION_GAP = 10       # проміжок між блоками панелі по вертикалі
BTN_EXTRA = 2          # запас у «символах» до найдовшого підпису кнопок групи, коли їм задають однакову ширину
SASH = 6               # товщина рухомої межі між частинами вікна, px (зона захоплення мишкою; ttk додає курсор зміни розміру)
SASH_GRIP = 24         # R98-FIX9 Г3: «хват» -- крапки по центру межі (помітно, де її тягнути); 0 -- без крапок


def _lum(h):
    h = h.lstrip("#")
    out = []
    for i in (0, 2, 4):
        c = int(h[i:i + 2], 16) / 255.0
        out.append(c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4)
    return 0.2126 * out[0] + 0.7152 * out[1] + 0.0722 * out[2]


def contrast(a, b):
    """Відношення контрастності WCAG двох кольорів «#rrggbb»."""
    la, lb = _lum(a), _lum(b)
    if la < lb:
        la, lb = lb, la
    return (la + 0.05) / (lb + 0.05)


# R150: заокруглені картки й кнопки -- ttk image-елементи (9-slice). Картинки будуються з покриття підпікселями (згладжені кути) прямо в Tk.
CARD_RADIUS = 10       # радіус кута картки, px при 100 %
BTN_RADIUS = 7         # радіус кута кнопки
_MASKS = {}


def _hex(c):
    c = c.lstrip("#")
    return tuple(int(c[i:i + 2], 16) for i in (0, 2, 4))


def _mask(size, r, ss=4):
    """[(покриття зовнішнього контуру, покриття внутрішнього на 1 px)] для кожного пікселя size x size; кешується.
    Підпікселі рахуються лише в кутах (квадрати r+1); решта -- тло рамки (1 px по краю) або заливка."""
    key = (size, r)
    if key in _MASKS:
        return _MASKS[key]

    def inside(px, py, rr, off):
        lo, hi = off, size - off
        if not (lo <= px <= hi and lo <= py <= hi):
            return False
        cx, cy = min(max(px, lo + rr), hi - rr), min(max(py, lo + rr), hi - rr)
        return (px - cx) ** 2 + (py - cy) ** 2 <= rr * rr
    n = ss * ss
    c = r + 1
    out = []
    for y in range(size):
        row = []
        for x in range(size):
            corner = (x < c or x >= size - c) and (y < c or y >= size - c)
            if not corner:
                edge = x == 0 or y == 0 or x == size - 1 or y == size - 1
                row.append((1.0, 0.0 if edge else 1.0))
                continue
            co = ci = 0
            for sy in range(ss):
                for sx in range(ss):
                    px, py = x + (sx + 0.5) / ss, y + (sy + 0.5) / ss
                    co += inside(px, py, r, 0)
                    ci += inside(px, py, max(0.5, r - 1), 1)
            row.append((co / n, ci / n))
        out.append(row)
    _MASKS[key] = out
    return out


def rounded_image(root, size, r, fill, border, bg):
    """tk.PhotoImage size x size: заокруглений прямокутник (заливка fill, рамка 1 px border) на тлі bg. Кольори -- «#rrggbb»."""
    import tkinter as tk
    f, bd, b = _hex(fill), _hex(border), _hex(bg)
    rows = []
    for mrow in _mask(size, r):
        cells = []
        for co, ci in mrow:
            c = [b[i] * (1 - co) + bd[i] * co for i in range(3)]
            c = [c[i] * (1 - ci) + f[i] * ci for i in range(3)]
            cells.append("#%02x%02x%02x" % tuple(int(round(v)) for v in c))
        rows.append("{" + " ".join(cells) + "}")
    img = tk.PhotoImage(master=root, width=size, height=size)
    img.put(" ".join(rows))
    return img


def _scale(root):
    try:
        return max(1.0, float(root.tk.call("tk", "scaling")) / (96 / 72))
    except Exception:          # noqa: BLE001
        return 1.0


def _install_rounded(root, st):
    """Картки (TLabelframe) і заокруглені кнопки. Картинки тримаємо на root (інакше збирач сміття їх знищить)."""
    import tkinter.font as tkfont
    k = _scale(root)
    keep = root.__dict__.setdefault("_gt_images", [])
    cr, br = int(round(CARD_RADIUS * k)), int(round(BTN_RADIUS * k))
    csz, bsz = 2 * (cr + 2) + 96, 2 * (br + 1) + 24     # великий центр 9-slice: ttk заповнює площу копіями центру, малий центр = повільно

    # --- картка: рамка-обрис (заливка = тло, щоб підписи й поля всередині не мали «латок» іншого кольору) ---
    card = rounded_image(root, csz, cr, P["bg"], P["card_border"], P["bg"])
    keep.append(card)
    st.element_create("Card.border", "image", card, border=cr + 2, padding=2, sticky="nsew")
    st.layout("TLabelframe", [("Card.border", {"sticky": "nsew"})])
    title_font = tkfont.nametofont("TkDefaultFont").actual()
    title_font = (title_font["family"], title_font["size"], "bold")
    lh = tkfont.Font(root=root, font=title_font).metrics("linespace")
    top = int(round(6 * k))
    # заголовок -- УСЕРЕДИНІ картки: підпис «зовні» (labeloutside), а від'ємний нижній відступ піднімає рамку вище за підпис
    st.configure("TLabelframe", background=P["bg"], labeloutside=True, labelmargins=(int(12 * k), top, int(12 * k), -(top + lh)),
                 padding=(int(4 * k), top + lh + int(4 * k), int(4 * k), int(4 * k)))      # поля впритул до старих LabelFrame: тести розкладки R50/R53/R56
    st.configure("TLabelframe.Label", background=P["bg"], foreground=P["fg"], font=title_font)

    # --- кнопки: по картинці на стан ---
    def btn(name, bg, hover, press, border=None, fg_on=P["bg"], focus=True):
        imgs = {}
        for state, fill in (("normal", bg), ("hover", hover), ("press", press)):
            imgs[state] = rounded_image(root, bsz, br, P[fill], P[border or fill], fg_on)
        imgs["disabled"] = rounded_image(root, bsz, br, P["disabled_bg"], P["card_border"], fg_on)
        imgs["focus"] = rounded_image(root, bsz, br, P[bg], P["accent"], fg_on)
        keep.extend(imgs.values())
        el = name.replace(".", "_") + ".rborder"
        st.element_create(el, "image", imgs["normal"], ("disabled", imgs["disabled"]), ("pressed", imgs["press"]), ("active", imgs["hover"]),
                          ("focus", imgs["focus"]), border=br + 1, padding=(int(2 * k), int(1 * k)), sticky="nsew")
        st.layout(name, [(el, {"sticky": "nsew", "children": [("Button.padding", {"sticky": "nsew", "children": [
            ("Button.label", {"sticky": "nsew"})]})]})])
    btn("TButton", "button_bg", "button_hover", "select_bg", border="card_border")
    btn("Read.TButton", "read_bg", "read_hover", "read_press")
    btn("Write.TButton", "write_bg", "write_hover", "write_press")
    btn("WriteDirty.TButton", "dirty_bg", "dirty_hover", "dirty_press")
    btn("File.TButton", "file_bg", "file_hover", "file_press", border="card_border")
    btn("Ghost.TButton", "bg", "ghost_hover", "file_press", border="card_border")
    btn("Big.TButton", "button_bg", "button_hover", "select_bg", border="card_border")

    # --- бічна панель ---
    st.configure("Side.TFrame", background=P["side"])
    st.configure("Side.TLabel", background=P["side"], foreground=P["fg"])
    st.configure("SideMuted.TLabel", background=P["side"], foreground=P["muted"])


def apply(root):
    """Налаштувати тему для всього застосунку. Викликається ОДИН раз для кореневого вікна (до створення віджетів)."""
    from tkinter import ttk
    root.configure(bg=P["bg"])
    # запасний шлях для КЛАСИЧНИХ tk-віджетів, що створюються пізніше (Frame/Scrollbar/Label/Button/...): ttk-стиль на них не діє
    for pat, val in (("*Frame.background", P["bg"]), ("*Toplevel.background", P["bg"]), ("*Label.background", P["bg"]),
                     ("*Label.foreground", P["fg"]), ("*Scrollbar.background", P["button_bg"]), ("*Scrollbar.troughColor", P["field"]),
                     ("*Scrollbar.activeBackground", P["button_hover"]), ("*Scrollbar.highlightBackground", P["bg"]),
                     ("*Menu.background", P["surface"]), ("*Menu.foreground", P["fg"]), ("*Menu.activeBackground", P["select_bg"]),
                     ("*Menu.activeForeground", P["select_fg"]), ("*Text.background", P["field"]), ("*Text.foreground", P["fg"]),
                     ("*Listbox.background", P["field"]), ("*Listbox.foreground", P["fg"])):
        root.option_add(pat, val)
    st = ttk.Style(root)
    try:
        st.theme_use("clam")
    except Exception:          # noqa: BLE001 -- clam є в кожному Tk 8.5+, але лишаємо запас
        pass
    st.configure(".", background=P["bg"], foreground=P["fg"], fieldbackground=P["field"], bordercolor=P["border"],
                 lightcolor=P["border"], darkcolor=P["border"], troughcolor=P["field"], focuscolor=P["accent"],
                 insertcolor=P["fg"], selectbackground=P["select_bg"], selectforeground=P["select_fg"])
    st.map(".", foreground=[("disabled", P["disabled_fg"])], background=[("disabled", P["disabled_bg"])])

    st.configure("TFrame", background=P["bg"])
    st.configure("TLabel", background=P["bg"], foreground=P["fg"])
    st.configure("TLabelframe", background=P["bg"], bordercolor=P["border"], lightcolor=P["border"], darkcolor=P["border"])
    st.configure("TLabelframe.Label", background=P["bg"], foreground=P["fg"])
    st.configure("TSeparator", background=P["border"])

    st.configure("TButton", background=P["button_bg"], foreground=P["button_fg"], bordercolor=P["border"], lightcolor=P["button_bg"],
                 darkcolor=P["button_bg"], focusthickness=1, focuscolor=P["accent"], padding=(8, 3))
    st.map("TButton",
           background=[("disabled", P["disabled_bg"]), ("pressed", P["select_bg"]), ("active", P["button_hover"])],
           foreground=[("disabled", P["disabled_fg"])],
           lightcolor=[("disabled", P["disabled_bg"]), ("active", P["button_hover"])],
           darkcolor=[("disabled", P["disabled_bg"]), ("active", P["button_hover"])])

    # R76: виразні кнопки панелі документа. Вимкнена кнопка: пласка, без рамки й заливки кольору дії (відрізняється від активної нейтральної)
    def _action(name, bg, hover, press, fg, bold=False, border=None):
        kw = dict(background=P[bg], foreground=P[fg], bordercolor=P[border or bg], lightcolor=P[bg], darkcolor=P[bg], focuscolor=P["accent"],
                  padding=(6, 3) if bold else (4, 3))
        st.configure(name, **kw)
        st.map(name,
               background=[("disabled", P["disabled_bg"]), ("pressed", P[press]), ("active", P[hover])],
               foreground=[("disabled", P["disabled_fg"])],
               bordercolor=[("disabled", P["disabled_bg"]), ("pressed", P[press]), ("active", P[hover])],
               lightcolor=[("disabled", P["disabled_bg"]), ("pressed", P[press]), ("active", P[hover])],
               darkcolor=[("disabled", P["disabled_bg"]), ("pressed", P[press]), ("active", P[hover])])
    _action("Read.TButton", "read_bg", "read_hover", "read_press", "read_fg", bold=True)
    _action("Write.TButton", "write_bg", "write_hover", "write_press", "write_fg", bold=True)
    _action("WriteDirty.TButton", "dirty_bg", "dirty_hover", "dirty_press", "dirty_fg", bold=True)
    _action("File.TButton", "file_bg", "file_hover", "file_press", "file_fg", border="border")
    st.configure("Ghost.TButton", background=P["bg"], foreground=P["ghost_fg"], bordercolor=P["border"], lightcolor=P["bg"], darkcolor=P["bg"],
                 padding=(4, 3))
    st.map("Ghost.TButton",
           background=[("disabled", P["bg"]), ("pressed", P["file_press"]), ("active", P["ghost_hover"])],
           foreground=[("disabled", P["disabled_fg"])],
           bordercolor=[("disabled", P["bg"]), ("active", P["accent"])],
           lightcolor=[("disabled", P["bg"]), ("active", P["ghost_hover"])], darkcolor=[("disabled", P["bg"]), ("active", P["ghost_hover"])])

    st.configure("Big.TButton", font=("Segoe UI", 12, "bold"), padding=(20, 8))      # R56: головна дія розділу (одна велика кнопка)

    for name in ("TCheckbutton", "TRadiobutton"):
        st.configure(name, background=P["bg"], foreground=P["fg"], indicatorbackground=P["field"], indicatorforeground=P["accent"],
                     indicatorcolor=P["field"], focuscolor=P["accent"])
        st.map(name, background=[("active", P["bg"])], foreground=[("disabled", P["disabled_fg"])],
               indicatorcolor=[("selected", P["accent"]), ("disabled", P["disabled_bg"])],
               indicatorbackground=[("disabled", P["disabled_bg"])])

    for name in ("TEntry", "TSpinbox"):
        st.configure(name, fieldbackground=P["field"], foreground=P["fg"], insertcolor=P["fg"], bordercolor=P["border"],
                     lightcolor=P["border"], darkcolor=P["border"], selectbackground=P["select_bg"], selectforeground=P["select_fg"])
        st.map(name, fieldbackground=[("disabled", P["disabled_bg"]), ("readonly", P["surface"])],
               foreground=[("disabled", P["disabled_fg"])], bordercolor=[("focus", P["accent"])])
    st.configure("TSpinbox", arrowcolor=P["fg"], background=P["button_bg"])
    st.configure("TCombobox", fieldbackground=P["field"], background=P["button_bg"], foreground=P["fg"], arrowcolor=P["fg"],
                 bordercolor=P["border"], lightcolor=P["border"], darkcolor=P["border"], insertcolor=P["fg"],
                 selectbackground=P["select_bg"], selectforeground=P["select_fg"])
    st.map("TCombobox", fieldbackground=[("disabled", P["disabled_bg"]), ("readonly", P["surface"])],
           foreground=[("disabled", P["disabled_fg"]), ("readonly", P["fg"])],
           background=[("active", P["button_hover"]), ("disabled", P["disabled_bg"])],
           selectbackground=[("readonly", P["select_bg"])], selectforeground=[("readonly", P["select_fg"])],
           arrowcolor=[("disabled", P["disabled_fg"])], bordercolor=[("focus", P["accent"])])
    # випадний список Combobox -- це класичний tk.Listbox, ttk його не стилізує
    root.option_add("*TCombobox*Listbox.background", P["field"])
    root.option_add("*TCombobox*Listbox.foreground", P["fg"])
    root.option_add("*TCombobox*Listbox.selectBackground", P["select_bg"])
    root.option_add("*TCombobox*Listbox.selectForeground", P["select_fg"])
    root.option_add("*TCombobox*Listbox.borderWidth", 0)

    st.configure("TNotebook", background=P["bg"], bordercolor=P["border"], lightcolor=P["border"], darkcolor=P["border"], tabmargins=(2, 4, 2, 0))
    st.configure("TNotebook.Tab", background=P["surface"], foreground=P["muted"], bordercolor=P["border"], lightcolor=P["surface"],
                 darkcolor=P["surface"], padding=(10, 4))
    st.map("TNotebook.Tab", background=[("selected", P["button_bg"]), ("active", P["button_hover"])],
           foreground=[("selected", P["fg"]), ("active", P["fg"])],
           lightcolor=[("selected", P["button_bg"])], darkcolor=[("selected", P["button_bg"])])

    st.configure("Treeview", background=P["field"], fieldbackground=P["field"], foreground=P["fg"], bordercolor=P["border"],
                 lightcolor=P["border"], darkcolor=P["border"], rowheight=22)
    st.map("Treeview", background=[("selected", P["select_bg"])], foreground=[("selected", P["select_fg"])])
    st.configure("Treeview.Heading", background=P["surface"], foreground=P["fg"], bordercolor=P["border"], lightcolor=P["surface"],
                 darkcolor=P["surface"], relief="flat", padding=(6, 3))
    st.map("Treeview.Heading", background=[("active", P["button_hover"])], foreground=[("active", P["fg"])])

    for name in ("Vertical.TScrollbar", "Horizontal.TScrollbar", "TScrollbar"):
        st.configure(name, background=P["button_bg"], troughcolor=P["field"], bordercolor=P["border"], arrowcolor=P["fg"],
                     lightcolor=P["button_bg"], darkcolor=P["button_bg"], gripcount=0)
        st.map(name, background=[("active", P["button_hover"]), ("disabled", P["disabled_bg"])],
               arrowcolor=[("disabled", P["disabled_fg"])])

    for name in ("Horizontal.TProgressbar", "Vertical.TProgressbar", "TProgressbar"):
        st.configure(name, background=P["accent"], troughcolor=P["field"], bordercolor=P["border"], lightcolor=P["accent"],
                     darkcolor=P["accent"])
    st.configure("TPanedwindow", background=P["bg"])
    st.configure("Sash", background=P["border"], bordercolor=P["border"], lightcolor=P["muted"], darkcolor=P["muted"], sashthickness=SASH, gripcount=SASH_GRIP)
    st.map("Sash", background=[("active", P["accent"])])
    _install_rounded(root, st)


def style_window(win):
    """Тло для tk.Toplevel / tk.Tk (ttk-стиль на нього не діє)."""
    win.configure(bg=P["bg"])


def style_text(w, mono=True):
    """Класичний tk.Text / ScrolledText / Listbox."""
    opts = dict(bg=P["field"], fg=P["fg"], insertbackground=P["fg"], selectbackground=P["select_bg"], selectforeground=P["select_fg"],
                relief="flat", highlightthickness=1, highlightbackground=P["border"], highlightcolor=P["accent"], borderwidth=0)
    try:
        w.configure(**opts)
    except Exception:          # noqa: BLE001 -- Listbox не має insertbackground
        opts.pop("insertbackground", None)
        w.configure(**opts)
    # ScrolledText = Text + класичні Frame і Scrollbar: їх теж треба перефарбувати
    if hasattr(w, "frame"):
        w.frame.configure(bg=P["bg"])
    if hasattr(w, "vbar"):
        style_scrollbar(w.vbar)


def style_scrollbar(sb):
    sb.configure(bg=P["button_bg"], troughcolor=P["field"], activebackground=P["button_hover"], highlightbackground=P["bg"],
                 highlightthickness=0, relief="flat", borderwidth=0, elementborderwidth=1)


def style_menu(m):
    m.configure(bg=P["surface"], fg=P["fg"], activebackground=P["select_bg"], activeforeground=P["select_fg"], disabledforeground=P["disabled_fg"],
                borderwidth=0, relief="flat")


def walk(widget):
    """Усі нащадки віджета (включно з ним) -- для тесту, що обходить дерево."""
    yield widget
    for ch in widget.winfo_children():
        yield from walk(ch)


try:
    from tkinter import ttk as _ttk
except ImportError:          # хост без Tk: тема потрібна лише для розрахунків контрасту
    _ttk = None

if _ttk is not None:
    class AutoScrollbar(_ttk.Scrollbar):
        """Смуга прокрутки, що видима лише коли вміст не вміщується (CPS-fix2 S2). Розміщується через grid()."""

        def set(self, lo, hi):
            if float(lo) <= 0.0 and float(hi) >= 1.0:
                self.grid_remove()
            else:
                self.grid()
            super().set(lo, hi)
