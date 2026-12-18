# -*- coding: utf-8 -*-
"""test_r149quickgrid.py -- R149-QUICKGRID: швидке меню плитками 3x3 на SK1 + зелена (ENABLE_QUICK_GRID).

Перевірки за текстом коду (без рації):
  А  жоден пункт старих швидких меню (канал, VFO) не загубився: кожен або видимий у списку під цифрою 0, або прихований
     І має свою плитку (канал: «Канал -> VFO» -- 4, «Подв. прийом» -- 7, «Без репітера» лише в DMR -- 8;
     VFO: «VFO у новий кан.» -- 4, «Dual Watch» -- 7); «Roaming» -- прихований ще з R74
  Б  без прапорця все стокове: виклики UI_CHANNEL_QUICK_MENU / UI_VFO_QUICK_MENU у #else, винесені дії always_inline
  В  прапорець: Makefile, обидві українські збірки CI, syntax_check.sh; рядки quickgrid_ua.h у cp1251 і вміщуються в плитку
  Г  меню: MENU_QUICK_GRID останній перед NUM_MENU_ENTRIES, у таблицях menuSystem.c під тим самим #if
  Д  монітор з плитки: фіксація лише під QUICK_GRID_ENABLED, скидається на обох шляхах
  Е  мутанти: зламана перевірка А ловиться
Запуск: python3 tools/test_r149quickgrid.py"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
REPO = os.path.dirname(FW)
APP = os.path.join(FW, "application")
INC = os.path.join(APP, "include")
UI = os.path.join(APP, "source", "user_interface")

FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ: " + m)


def rd(p, enc="utf-8"):
    with open(p, encoding=enc) as f:
        return f.read()


SH = rd(os.path.join(INC, "user_interface", "menuSystem.h"))
SC = rd(os.path.join(UI, "menuSystem.c"))
CH = rd(os.path.join(UI, "uiChannelMode.c"))
VF = rd(os.path.join(UI, "uiVFOMode.c"))
UT = rd(os.path.join(UI, "uiUtilities.c"))
QG = rd(os.path.join(UI, "uiQuickGrid.c"))
QH = rd(os.path.join(INC, "user_interface", "quick_grid.h"))
MK = rd(os.path.join(FW, "Makefile"))
CI = rd(os.path.join(REPO, ".github", "workflows", "build.yml"))
SX = rd(os.path.join(FW, "tools", "syntax_check.sh"))


def enum_items(text, first):
    """Імена пунктів enum, що починається з `first` (усі гілки #if -- повний перелік для української UV380)."""
    i = text.index(first)
    body = text[i:text.index("};", i)]
    names = re.findall(r"^\s*((?:CH|VFO)_SCREEN_QUICK_MENU_[A-Z0-9_]+)", body, re.M)
    out = []
    for n in names:
        if n.startswith("NUM_"):
            continue
        if n not in out:
            out.append(n)
    return out


def hidden_set(src, fname):
    i = src.index(fname + "(int item)\n{")
    body = src[i:src.index("\n}\n", i)]
    return set(re.findall(r"item == ((?:CH|VFO)_SCREEN_QUICK_MENU_[A-Z0-9_]+)", body))


# які приховані пункти мають плитку (і на якій)
TILE_OF = {
    "CH_SCREEN_QUICK_MENU_COPY2VFO": "4",
    "CH_SCREEN_QUICK_MENU_DUAL_CHANNEL": "7",
    "CH_SCREEN_QUICK_MENU_TALKAROUND": "8 (DMR)",
    "VFO_SCREEN_QUICK_MENU_VFO_TO_NEW": "4",
    "VFO_SCREEN_QUICK_MENU_DUAL_SCAN": "7",
}
HIDDEN_BEFORE = {"CH_SCREEN_QUICK_MENU_ROAMING"}   # R74, стоково приховано


def check_no_loss(ch_items, vf_items, ch_hidden, vf_hidden, tag=""):
    lost = []
    for it in ch_items + vf_items:
        hid = it in ch_hidden or it in vf_hidden
        if hid and it not in TILE_OF and it not in HIDDEN_BEFORE:
            lost.append(it)
    return lost


def main():
    # ---- А
    ch_items = enum_items(SH, "CH_SCREEN_QUICK_MENU_COPY2VFO = 0")
    vf_items = enum_items(SH, "VFO_SCREEN_QUICK_MENU_VFO_A_B = 0")
    check(len(ch_items) >= 12, "А0: перелік пунктів швидкого меню каналу прочитано (%d)" % len(ch_items))
    check(len(vf_items) >= 13, "А0: перелік пунктів швидкого меню VFO прочитано (%d)" % len(vf_items))
    ch_hidden = hidden_set(CH, "bool uiChannelModeQgListItemHidden")
    vf_hidden = hidden_set(VF, "bool uiVFOModeQgListItemHidden")
    check(ch_hidden == {"CH_SCREEN_QUICK_MENU_ROAMING", "CH_SCREEN_QUICK_MENU_DUAL_CHANNEL", "CH_SCREEN_QUICK_MENU_COPY2VFO",
                        "CH_SCREEN_QUICK_MENU_TALKAROUND"}, "А1: у списку каналу приховано рівно Roaming, Канал->VFO, Подв. прийом, Без репітера: %s" % sorted(ch_hidden))
    check(vf_hidden == {"VFO_SCREEN_QUICK_MENU_VFO_TO_NEW", "VFO_SCREEN_QUICK_MENU_DUAL_SCAN"},
          "А2: у списку VFO приховано рівно «VFO у новий кан.» і «Dual Watch»: %s" % sorted(vf_hidden))
    check(re.search(r"\(item == CH_SCREEN_QUICK_MENU_TALKAROUND\) && \(currentChannelData->chMode == RADIO_MODE_DIGITAL\)", CH) is not None,
          "А3: «Без репітера» приховано ЛИШЕ в DMR (у FM плитка 8 -- смуга, пункт лишається в списку)")
    check(re.search(r"#if defined\(DUAL_CHANNEL_ENABLED\)\n\t+\(item == CH_SCREEN_QUICK_MENU_DUAL_CHANNEL\)", CH) is not None and
          re.search(r"#if defined\(DUAL_CHANNEL_ENABLED\)\n\t+\(item == VFO_SCREEN_QUICK_MENU_DUAL_SCAN\)", VF) is not None,
          "А4: «Подв. прийом» / «Dual Watch» приховано лише там, де плитка 7 його вмикає (DUAL_CHANNEL_ENABLED)")
    lost = check_no_loss(ch_items, vf_items, ch_hidden, vf_hidden)
    check(lost == [], "А5: жоден пункт не загубився (прихований без плитки): %s" % lost)
    # плитки справді викликають ці дії
    check("uiChannelModeQgCopyToVfo();" in QG and "uiVFOModeQgNewChannel();" in QG, "А6: плитка 4 -- «Канал -> VFO» / «VFO у новий кан.»")
    check("uiVFOModeQgDualStart();" in QG and "uiChannelModeQgDualToggle();" in QG, "А7: плитка 7 -- «Подвійний прийом»")
    check("qgTalkaroundToggle();" in QG and "uiDataGlobal.talkaround = !uiDataGlobal.talkaround;" in QG, "А8: плитка 8 у DMR -- «Без репітера»")
    check("menuSystemPushNewMenu(qgFromVfo ? UI_VFO_QUICK_MENU : UI_CHANNEL_QUICK_MENU);" in QG, "А9: цифра 0 -- стоковий список")
    # навігація списку не зупиняється на прихованих
    for src, fn, num, tag in ((CH, "uiChannelModeQgListItemHidden", "NUM_CH_SCREEN_QUICK_MENU_ITEMS", "канал"),
                              (VF, "uiVFOModeQgListItemHidden", "NUM_VFO_SCREEN_QUICK_MENU_ITEMS", "VFO")):
        check(len(re.findall(r"while \(%s\(menuDataGlobal\.currentItemIndex\)\)" % fn, src)) == 3,
              "А10 (%s): перший показ, ▼ і ▲ перестрибують приховані (3 цикли)" % tag)
        check(re.search(r"\} while \(%s\(idx\)\);" % fn, src) is not None, "А11 (%s): сусідні рядки списку теж пропускають приховані" % tag)

    # ---- Б
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+uiQuickGridOpen\(false\);[^\n]*\n#else\n\t+menuSystemPushNewMenu\(UI_CHANNEL_QUICK_MENU\);\n#endif", CH) is not None,
          "Б1: канал -- SK1 + зелена відкриває плитки, без прапорця стоковий список")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+uiQuickGridOpen\(true\);[^\n]*\n#else\n\t+menuSystemPushNewMenu\(UI_VFO_QUICK_MENU\);\n#endif", VF) is not None,
          "Б2: VFO -- SK1 + зелена відкриває плитки, без прапорця стоковий список")
    check("static inline __attribute__((always_inline)) void quickMenuCopyChannelToVfo(void)" in CH and
          "static inline __attribute__((always_inline)) void vfoQuickMenuNewChannelAsk(void)" in VF,
          "Б3: винесені дії -- always_inline (збірка без прапорця байт-у-байт та сама)")
    for src, tag in ((CH, "канал"), (VF, "VFO")):
        check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\tif \(menuSystemGetCurrentMenuNumber\(\) == MENU_QUICK_GRID\)\n\t\{\n\t\treturn;", src) is not None,
              "Б4 (%s): екран під плитками не перемальовується" % tag)
    check(QH.count("#if defined(ENABLE_QUICK_GRID) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380)") == 1,
          "Б5: QUICK_GRID_ENABLED -- лише українська UV380 з прапорцем")
    check(QG.index("#if defined(QUICK_GRID_ENABLED)") < QG.index("#include \"user_interface/uiGlobals.h\""), "Б6: uiQuickGrid.c без прапорця порожній")

    # ---- В
    check(re.search(r"ifeq \(\$\(ENABLE_QUICK_GRID\),1\)\nDEFS \+= -DENABLE_QUICK_GRID\nendif", MK) is not None, "В1: Makefile")
    check(CI.count("ENABLE_MENU_GRID=1 ENABLE_QUICK_GRID=1") == 2, "В2: обидві українські збірки CI (10 і 5 Вт)")
    check("DEFS_QUICKGRID=" in SX and " QUICKGRID " in SX and "QUICKGRID_5W" in SX, "В3: syntax_check.sh перевіряє конфігурації з прапорцем")
    raw = open(os.path.join(INC, "user_interface", "languages", "quickgrid_ua.h"), "rb").read()
    try:
        raw.decode("utf-8")
        is_utf8 = any(b >= 0x80 for b in raw)
    except UnicodeDecodeError:
        is_utf8 = False
    check(not is_utf8, "В4: quickgrid_ua.h у cp1251, не UTF-8")
    txt = raw.decode("cp1251")
    strs = dict(re.findall(r'#define\s+(QG_[A-Z_]+)\s+"([^"]*)"', txt))
    for k in ("QG_POWER", "QG_SQL", "QG_TG", "QG_TONE", "QG_SLOT", "QG_COPY", "QG_NEWCH", "QG_MON", "QG_VOX", "QG_DUAL", "QG_WIDTH",
              "QG_TALKAROUND", "QG_BRIGHT"):
        check(k in strs and len(strs[k]) <= 13, "В5: назва %s вміщується в нижній рядок поруч із «0 Інші» (13 знаків по 8 px): %r" % (k, strs.get(k)))
    for k in ("QG_ON", "QG_OFF", "QG_NA", "QG_NONE", "QG_COPY_VAL", "QG_NEWCH_VAL"):
        check(k in strs and len(strs[k]) <= 5, "В6: значення %s вміщується в плитку великим шрифтом (5 знаків по 8 px): %r" % (k, strs.get(k)))
    check("QG_REST" in strs and len(strs["QG_REST"]) <= 6, "В7: «0 Інші» вміщується праворуч у нижньому рядку")
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import quickgrid_icons_gen
    check(quickgrid_icons_gen.main(["--check"]) == 0, "В8: quickgrid_icons.h збігається з tools/quickgrid_icons.txt")
    cols = re.search(r"QG_TILE_RGB\[QG_TILES\] = \{([^}]*)\}", QG)
    rgbs = [int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{6})U?", cols.group(1))] if cols else []

    def lum565(rgb):
        r, g, b = (rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF
        r, g, b = (r >> 3) * 255 // 31, (g >> 2) * 255 // 63, (b >> 3) * 255 // 31
        lin = [c / 255.0 / 12.92 if c <= 10 else ((c / 255.0 + 0.055) / 1.055) ** 2.4 for c in (r, g, b)]
        return 0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2]
    check(len(rgbs) == 9, "В9: дев'ять кольорів плиток")
    for i, c in enumerate(rgbs):
        ratio = (1.05) / (lum565(c) + 0.05)
        check(ratio >= 4.5, "В10: білий текст на плитці %d (0x%06X) читається, контраст %.1f:1 (треба не менше 4.5)" % (i + 1, c, ratio))

    # ---- Г
    en = SH[SH.index("enum MENU_SCREENS"):]
    en = en[:en.index("NUM_MENU_ENTRIES")]
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\tMENU_QUICK_GRID,[^\n]*\n#endif\n\t$", en) is not None, "Г1: MENU_QUICK_GRID -- останній")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+\[MENU_QUICK_GRID\] = NULL,", SC) is not None, "Г2: явний індекс у data[]")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n\t+\{ uiQuickGrid,", SC) is not None, "Г3: функція в menuFunctions[]")
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\nmenuStatus_t uiQuickGrid\(", SH) is not None, "Г4: оголошення під власним #if")

    # ---- Д
    check(re.search(r"#if defined\(QUICK_GRID_ENABLED\)\n[^\n]*\nstatic bool monitorLatched = false;\n#endif", UT) is not None, "Д1: фіксація монітора лише з прапорцем")
    check(UT.count("monitorLatched = false;") == 3, "Д2: фіксація скидається при вимкненні й при звичайному вмиканні SK2")
    check("ev->buttons == (BUTTON_SK2_EXTRA_LONG_DOWN | BUTTON_SK2)" in UT and
          ".buttons = (BUTTON_SK2_EXTRA_LONG_DOWN | BUTTON_SK2)" in UT, "Д3: плитка запускає монітор тим самим шляхом, що утримання SK2")
    i = QG.index("case QG_T_MON:\n\t\t\tmenuSystemPopPreviousMenu();")
    check(i > 0 and QG.index("uiUtilityQgMonitorStart()", i) > i, "Д4: спершу закрити плитки, потім монітор (реверс ретранслятора бачить екран каналу/VFO)")

    # ---- Е мутанти
    m_lost = check_no_loss(ch_items, vf_items, ch_hidden | {"CH_SCREEN_QUICK_MENU_AUDIO_MUTE"}, vf_hidden)
    check(m_lost == ["CH_SCREEN_QUICK_MENU_AUDIO_MUTE"], "Е1: мутант (приховано «Без звуку») ловиться перевіркою А5")
    m_lost = check_no_loss(ch_items, vf_items, ch_hidden, vf_hidden | {"VFO_SCREEN_QUICK_MENU_TONE_SCAN"})
    check(m_lost == ["VFO_SCREEN_QUICK_MENU_TONE_SCAN"], "Е2: мутант (приховано «Скан тонів») ловиться перевіркою А5")

    print("test_r149quickgrid: %s (%d перевірок)" % ("ПРОВАЛІВ: %d" % len(FAILS) if FAILS else "усе гаразд", N[0]))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
