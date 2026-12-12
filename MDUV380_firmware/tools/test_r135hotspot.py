#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R135-HOTSPOT (хост, без заліза й без Tk): три баги Hotspot, новий екран і потужність із SK2.
  1  ключ AES у Hotspot -- 0, поза ним -- слот каналу (справжня hrc6000ResolveAesTxKeyId());
  2  SMS/RCTL: хук виходить одразу; інших шляхів прийому нема; квитанція з черги скидається без передачі;
     відкладені ключування (монітор, стокові команди, повтор SMS) у Hotspot не виходять;
  3  вбудований LC TG/PC оновлює групу й джерело, блоки Talker Alias і GPS -- ні (справжня функція з hotspot.c);
  4  екран: справжній код малювання на всіх станах -- у межах 160x128, тексти не налазять один на одного й на рамки;
  5  потужність: SK2 + вгору/вниз, збережений рівень для hotspotExit() -- новий;
  6  мутанти: кожна перевірка ловить зламаний варіант.
Запуск: python3 tools/test_r135hotspot.py [--png КАТАЛОГ]  (PNG усіх станів у денній і нічній темах)"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import screen_sim as ss   # noqa: E402
import theme_edit as te   # noqa: E402

SRC = os.path.join(FW, "application", "source")
UAH = os.path.join(FW, "application", "include", "user_interface", "languages", "hotspot_ua.h")
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ: " + m)


def rd(rel):
    with open(os.path.join(SRC, rel), "rb") as f:
        return f.read().decode("utf-8", "surrogateescape").replace("\r\n", "\n")


def func(src, head):
    """Текст функції від рядка з head (на початку рядка) до її закривної дужки «\\n}»."""
    m = re.search(r"(?m)^" + re.escape(head), src)
    if not m:
        raise ValueError("нема функції: " + head)
    return src[m.start():src.index("\n}\n", m.start()) + 3]


def nocomm(t):
    return re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", "", t, flags=re.S))


def cc_run(code, name):
    """Компілює C (cp1251) і повертає stdout; None -- не скомпілювалось."""
    with tempfile.TemporaryDirectory() as d:
        c, exe = os.path.join(d, name + ".c"), os.path.join(d, name)
        with open(c, "wb") as f:
            f.write(code.encode("cp1251", "replace"))
        p = subprocess.run(["gcc", "-std=gnu11", "-funsigned-char", "-w", c, "-o", exe], capture_output=True)
        if p.returncode:
            print(p.stderr.decode("utf-8", "replace")[:3000])
            return None
        return subprocess.run([exe], capture_output=True, check=True).stdout.decode("cp1251")


PRE = """#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#define USB_MODE_HOTSPOT 2
#define TG_CALL_FLAG 0x00
#define PC_CALL_FLAG 0x03
"""


# ------------------------------------------------------------------ 1: ключ AES ------------------------------------------------
def t_key(hrc):
    body = func(hrc, "static uint8_t hrc6000ResolveAesTxKeyId(void)\n{")
    out = cc_run(PRE + """#define DMR_AES_MAX_KEYS 16
volatile int settingsUsbMode; int ch; int *currentChannelData = &ch;
uint8_t codeplugChannelGetAesKeySlot(int *c) { return (uint8_t)*c; }
""" + body + """
int main(void) { for (int m = 0; m < 3; m++) { for (ch = 0; ch < 256; ch++) { settingsUsbMode = m; printf("%d %d %d\\n", m, ch, hrc6000ResolveAesTxKeyId()); } } }
""", "key")
    if out is None:
        return False
    return all(k == (0 if m == 2 or not 1 <= c < 16 else c) for m, c, k in (map(int, x.split()) for x in out.splitlines()))


# ------------------------------------------------------------------ 2: SMS / RCTL ----------------------------------------------
GUARD = r"if\s*\(\s*settingsUsbMode == USB_MODE_HOTSPOT\s*\)"


def t_hook(hrc):
    body = nocomm(func(hrc, "static void hrc6000SmsDataHook(int rxDataType)\n{"))
    return re.match(r"[^{]*\{\s*" + GUARD + r"\s*\{\s*return;\s*\}", body) is not None


def t_only_hook(hrc):
    """Функції прийому data-PDU викликаються лише з хука."""
    hook = func(hrc, "static void hrc6000SmsDataHook(int rxDataType)\n{")
    rest = nocomm(hrc.replace(hook, ""))
    others = ""
    for root, _d, files in os.walk(SRC):
        for n in files:
            if n.endswith(".c") and n != "HR-C6000.c":
                others += nocomm(rd(os.path.relpath(os.path.join(root, n), SRC)))
    ok = True
    for fn in ("dmrSmsRxBurst", "dmrRctlRxBurst", "dmrSmsRxDiagBurst"):
        calls = re.findall(r"(?<!void )(?<!int )(?<!bool )\b" + fn + r"\s*\(", rest + others)
        ok = ok and (re.search(r"\b" + fn + r"\s*\(", hook) is not None) and not calls
    return ok


def t_ack(sms):
    body = func(sms, "static void dmrSmsAckTick(void)\n{")
    out = cc_run(PRE + """#define SMS_ACK_PAUSE_MS() 100
#define SMS_ACK_KEY_DELAY_MS 20
#define SMS_DG(x)
volatile int settingsUsbMode; int s_ackPending; uint32_t s_ackDeadlineMs, s_lastRxBurstMs, s_ackTo; int trxIsTransmitting, sent;
uint32_t ticksGetMillis(void) { return 5000; }
int dmrDataTxActive(void) { return 0; }
void buildAndLoadSmsAck(uint32_t to) { sent++; s_ackPending = 0; }
""" + body + """
int main(void) { for (int m = 0; m < 3; m++) { settingsUsbMode = m; s_ackPending = 1; s_ackDeadlineMs = 9000; sent = 0; dmrSmsAckTick();
 printf("%d %d %d\\n", m, sent, s_ackPending); } }
""", "ack")
    return out is not None and out.split() == "0 1 0 1 1 0 2 0 0".split()


def t_monitor(rctl):
    body = nocomm(func(rctl, "static void monitorKeyVoice(void)\n{"))
    return re.match(r"[^{]*\{\s*" + GUARD + r"\s*\{\s*s_monSkipped\+\+;\s*return;\s*\}", body) is not None


def t_tick(rctl):
    body = func(rctl, "void dmrRctlTick(void)\n{")
    out = cc_run(PRE + """volatile int settingsUsbMode; int s_stockPending, s_rxReady, stops, stock, mon;
void monitorStop(void) { stops++; }
void dmrRctlStockProcessPending(void) { stock++; }
void monitorTick(void) { mon++; }
""" + re.sub(r"(?s)monitorTick\(\);[^\n]*\n.*\n}\n$", "monitorTick();\n}\n", body) + """
int main(void) { for (int m = 0; m < 3; m++) { settingsUsbMode = m; s_stockPending = s_rxReady = 1; stops = stock = mon = 0; dmrRctlTick();
 printf("%d %d %d %d %d\\n", s_stockPending, s_rxReady, stops, stock, mon); } }
""", "tick")
    return out is not None and out.split() == "1 1 0 1 1 1 1 0 1 1 0 0 1 0 0".split()


def t_retry(sms):
    body = nocomm(func(sms, "void dmrSmsRxTick(void)\n{"))
    return re.search(r"if\s*\(\(settingsUsbMode != USB_MODE_HOTSPOT\)\s*&&\s*\(s_txKind == SMS_TXK_SMS\)", body) is not None


# ------------------------------------------------------------------ 3: вбудований LC --------------------------------------------
def t_lc(hot):
    body = func(hot, "static bool hotspotSyncIdsFromEmbeddedLC(const uint8_t *lc)\n{")
    out = cc_run(PRE + "uint32_t trxTalkGroupOrPcId, trxDMRID;\n" + body + """
static void run(int flco, int dst, int src) {
 uint8_t lc[9] = { (uint8_t)flco, 0, 0, dst >> 16, dst >> 8, dst, src >> 16, src >> 8, src };
 trxTalkGroupOrPcId = 9; trxDMRID = 111; int a = hotspotSyncIdsFromEmbeddedLC(lc), b = hotspotSyncIdsFromEmbeddedLC(lc);
 printf("%d %d %u %u\\n", a, b, trxTalkGroupOrPcId, trxDMRID); }
int main(void) { run(0, 91, 2550213); run(3, 3222903, 2550213); for (int f = 4; f <= 8; f++) { run(f, 0x555731, 0x454C4B); }
 run(0, 0, 2550213); run(0, 91, 0); }
""", "lc")
    if out is None:
        return False
    keep = "0 0 9 111"
    return out.splitlines() == ["1 0 91 2550213", "1 0 %u 2550213" % (3222903 | (3 << 24))] + [keep] * 7


def t_lc_wiring(hot):
    body = nocomm(func(hot, "static bool getEmbeddedData(volatile const uint8_t *comBuffer)\n{"))
    a, b = body.find("hotspotSyncIdsFromEmbeddedLC(hotspotTxLC)"), body.find("overriddenLCAvailable")
    return 0 <= a < b and re.search(r"if \(idsChanged\)\s*\{\s*uiDataGlobal\.displayQSOState = QSO_DISPLAY_CALLER_DATA_UPDATE;", body) is not None


# ------------------------------------------------------------------ 4: екран ----------------------------------------------------
THEME = ["THEME_ITEM_" + k for k in ("BG", "FG_DEFAULT", "FG_DECORATION", "FG_MENU_NAME", "BG_MENU_NAME", "FG_WARNING_NOTIFICATION",
                                       "FG_RSSI_BAR", "FG_ZONE_NAME", "FG_RX_FREQ", "FG_CHANNEL_CONTACT")]


def ui_block(ui):
    a = ui.index("#define HSUI_W1 ")
    b = ui.index("\n#else\n", ui.index("static void hsuiPowerChanged(void)\n{", a))
    return ui[a:b]


def ui_harness(ui):
    with open(UAH, "rb") as f:
        strings = f.read().decode("cp1251")
    version = re.search(r'HOTSPOT_VERSION_STRING\s+"([^"]+)"', open(os.path.join(FW, "application", "include", "functions",
                        "hotspot.h"), "rb").read().decode("latin-1") + rd("functions/hotspot.c"))
    version = version.group(1) if version else "OpenGD77_HS v0.1.18"
    themes = ", ".join(THEME)
    return PRE + strings + """
typedef enum { %s, THEME_ITEM_COLOUR_NONE } themeItem_t;
typedef enum { FONT_SIZE_1, FONT_SIZE_1_BOLD, FONT_SIZE_2, FONT_SIZE_3, FONT_SIZE_4 } ucFont_t;
enum { TEXT_ALIGN_LEFT, TEXT_ALIGN_CENTER, TEXT_ALIGN_RIGHT };
enum { CONTACT_DISPLAY_PRIO_CC_DB_TA, CONTACT_DISPLAY_PRIO_DB_CC_TA, CONTACT_DISPLAY_PRIO_TA_CC_DB, CONTACT_DISPLAY_PRIO_TA_DB_CC };
enum { HOTSPOT_TYPE_OFF, HOTSPOT_TYPE_MMDVM, HOTSPOT_TYPE_BLUEDV };
enum { HOTSPOT_RX_IDLE, HOTSPOT_RX_START, HOTSPOT_RX_START_LATE, HOTSPOT_STATE_TX_START_BUFFERING };
enum { STATE_IDLE, STATE_POCSAG };
#define DISPLAY_SIZE_X 160
#define SCREEN_LINE_BUFFER_SIZE 22
#define MAX_DMR_ID_CONTACT_TEXT_LENGTH 51
#define BIT_BATTERY_VOLTAGE_IN_HEADER 1
#define POWER_UNSET 255
#define HOTSPOT_VERSION_STRING "%s"
typedef struct { char text[51]; } dmrIdDataStruct_t;
typedef struct { uint32_t id, talkGroupOrPcId; char contact[51]; char talkerAlias[32]; } LinkItem_t;
typedef struct { uint32_t srcId, dstId; uint8_t FLCO; } DMRLC_t;
struct { int contactDisplayPriority, hotspotType; uint8_t txPowerLevel; } nonVolatileSettings;
struct { bool displayFWVersion; uint32_t lastSrcId, lastTgOrPcId; uint8_t shownPower; int batteryAverageMillivolts; uint32_t batteryUpdateTimeout; } hotspotData;
struct { const char *pc, *tg; } lang = { "PC", "TG" }, *currentLanguage = &lang;
LinkItem_t head, *LinkHead = &head; DMRLC_t hotspotRxedDMR_LC;
uint32_t trxTalkGroupOrPcId, trxDMRID, hotspotFreqRx = 43810000, hotspotFreqTx = 43810000;
bool trxTransmissionEnabled, hotspotCwKeying, volts; int hotspotModemState; char hotspotMmdvmQSOInfoIP[22];
uint8_t hotspotCurrentRxCommandState, hotspotPowerLevel, hotspotSavedPowerLevel = POWER_UNSET, radioPower = 5;
static int colour;
void displayThemeApply(themeItem_t fg, themeItem_t bg) { colour = fg; }
void displayThemeResetToDefault(void) { colour = THEME_ITEM_FG_DEFAULT; }
void displayClearBuf(void) { printf("CLEAR\\n"); }
void displayRender(void) { printf("RENDER\\n"); }
void displayLightTrigger(bool b) {}
void displayFillRect(int x, int y, int w, int h, bool inv) { printf("FILL\\t%%d\\t%%d\\t%%d\\t%%d\\t%%d\\t%%d\\n", x, y, w, h, inv, colour); }
void displayDrawRect(int x, int y, int w, int h, bool inv) { printf("RECT\\t%%d\\t%%d\\t%%d\\t%%d\\t%%d\\t%%d\\n", x, y, w, h, inv, colour); }
void displayPrintCore(int x, int y, const char *s, ucFont_t f, int align, bool inv)
{ printf("TEXT\\t%%d\\t%%d\\t%%d\\t%%d\\t%%d\\t%%s\\n", x, y, f, align, colour, s); }
bool settingsIsOptionBitSet(int b) { return volts; }
void getBatteryVoltage(int *v, int *m) { *v = 8; *m = 1; }
int getBatteryPercentage(void) { return 100; }
uint32_t ticksGetMillis(void) { return 1; }
static int getBatteryAverageInMillivolts(void) { return 8100; }
static const char *dbText;
bool dmrIDLookup(uint32_t id, dmrIdDataStruct_t *r) { if (!dbText) { return false; } snprintf(r->text, sizeof(r->text), "%%s", dbText); return true; }
char *chomp(char *s) { int n = strlen(s); while (n > 0 && s[n - 1] == ' ') { s[--n] = 0; } return s; }
uint8_t trxGetPowerLevel(void) { return radioPower; }
int trxGetDMRColourCode(void) { return 1; }
static const char *PW[] = { "50", "250", "500", "750", "1", "2", "3", "4", "5", "+W" }, *PU[] = { "mW", "mW", "mW", "mW", "W", "W", "W", "W", "W", "-" };
const char *getPowerLevel(int l) { return PW[l]; }
const char *getPowerLevelUnit(int l) { return (l == 9) ? "" : PU[l]; }
void uiHotspotUpdateScreen(uint8_t rxCommandState);
""" % (themes, version) + ui_block(ui) + """
static void reset(void)
{
 memset(&hotspotData, 0, sizeof(hotspotData)); memset(&head, 0, sizeof(head)); memset(&hotspotRxedDMR_LC, 0, sizeof(hotspotRxedDMR_LC));
 trxTalkGroupOrPcId = 0; trxDMRID = 2550213; trxTransmissionEnabled = hotspotCwKeying = volts = false; hotspotModemState = STATE_IDLE;
 hotspotMmdvmQSOInfoIP[0] = 0; dbText = NULL; radioPower = 5; hotspotSavedPowerLevel = POWER_UNSET;
 nonVolatileSettings.contactDisplayPriority = 0; nonVolatileSettings.hotspotType = HOTSPOT_TYPE_BLUEDV; nonVolatileSettings.txPowerLevel = 5;
}
static void scene(const char *n) { printf("SCENE\\t%s\\n", n); reset(); }
static void net(uint32_t src, uint32_t tg, const char *contact)
{ trxTransmissionEnabled = true; trxDMRID = src; trxTalkGroupOrPcId = tg; head.id = src; head.talkGroupOrPcId = tg;
 snprintf(head.contact, sizeof(head.contact), "%s", contact); uiHotspotUpdateScreen(HOTSPOT_STATE_TX_START_BUFFERING); }
static void rf(uint32_t src, uint32_t dst, int flco)
{ hotspotRxedDMR_LC.srcId = src; hotspotRxedDMR_LC.dstId = dst; hotspotRxedDMR_LC.FLCO = flco; uiHotspotUpdateScreen(HOTSPOT_RX_START); }
int main(void)
{
 scene("start_bluedv"); hsuiStartScreen();
 scene("start_pistar"); nonVolatileSettings.hotspotType = HOTSPOT_TYPE_MMDVM; hsuiStartScreen();
 scene("idle_empty"); uiHotspotUpdateScreen(HOTSPOT_RX_IDLE);
 scene("idle_last"); hotspotData.lastSrcId = 2550001; hotspotData.lastTgOrPcId = 91; dbText = "UT3UUU Петро"; uiHotspotUpdateScreen(HOTSPOT_RX_IDLE);
 scene("idle_last_long"); hotspotData.lastSrcId = 1; hotspotData.lastTgOrPcId = 16777215; dbText = "ABCDEFGHIJ12345 X"; uiHotspotUpdateScreen(HOTSPOT_RX_IDLE);
 scene("idle_last_unknown_pc"); hotspotData.lastSrcId = 16777215; hotspotData.lastTgOrPcId = 16777215 | (3 << 24); uiHotspotUpdateScreen(HOTSPOT_RX_IDLE);
 scene("idle_ip"); nonVolatileSettings.hotspotType = HOTSPOT_TYPE_MMDVM; strcpy(hotspotMmdvmQSOInfoIP, "192.168.100.200"); uiHotspotUpdateScreen(HOTSPOT_RX_IDLE);
 scene("idle_pocsag_volts"); hotspotModemState = STATE_POCSAG; volts = true; radioPower = 9; uiHotspotUpdateScreen(HOTSPOT_RX_IDLE);
 scene("idle_version"); hotspotData.displayFWVersion = true; uiHotspotUpdateScreen(HOTSPOT_RX_IDLE);
 scene("net_tg"); net(2550001, 91, "UT3UUU Петро");
 scene("net_short_name_volts"); volts = true; net(2550001, 91, "R1A Ян");
 scene("net_long"); radioPower = 0; net(2550001, 16777215, "ABCDEFGHIJK12 Володимир-Олександр Д");
 scene("net_pc_unknown"); net(3222903, 2550213 | (3 << 24), "ID:3222903");
 scene("net_unknown_long"); radioPower = 3; net(16777215, 91, "ID:16777215");
 scene("net_talkeralias"); strcpy(head.talkerAlias, "VK3KYY Roger"); net(5053238, 91, "ID:5053238");
 scene("net_tg0"); net(2550001, 0, "UT3UUU Петро");
 scene("net_no_header"); trxTransmissionEnabled = true; uiHotspotUpdateScreen(HOTSPOT_STATE_TX_START_BUFFERING);
 scene("net_cwid"); hotspotCwKeying = true; net(2550213, 0, "");
 scene("net_version"); hotspotData.displayFWVersion = true; net(2550001, 91, "UT3UUU Петро");
 scene("rf_tg"); dbText = "UW5ELK Богдан"; rf(2550213, 91, 0);
 scene("rf_pc_long"); radioPower = 1; rf(2550213, 16777215, 3);
 scene("rf_volts"); volts = true; dbText = "UW5ELK Богдан"; rf(2550213, 9990, 0);
 scene("power_saved"); nonVolatileSettings.txPowerLevel = 7; radioPower = 7; hotspotSavedPowerLevel = 2; hotspotCurrentRxCommandState = HOTSPOT_RX_IDLE; hsuiPowerChanged();
 printf("POWER\\t%d\\t%d\\n", hotspotPowerLevel, hotspotSavedPowerLevel);
 scene("power_unset"); nonVolatileSettings.txPowerLevel = 7; radioPower = 7; hsuiPowerChanged();
 printf("POWER\\t%d\\t%d\\n", hotspotPowerLevel, hotspotSavedPowerLevel);
 return 0;
}
"""


def scenes(ui):
    """{назва: [операції малювання]} і {назва: (hotspotPowerLevel, hotspotSavedPowerLevel)}; None -- не скомпілювалось."""
    out = cc_run(ui_harness(ui), "ui")
    if out is None:
        return None, None
    res, power, cur = {}, {}, None
    for line in out.splitlines():
        p = line.split("\t")
        if p[0] == "SCENE":
            cur = p[1]
            res[cur] = []
        elif p[0] == "POWER":
            power[cur] = (int(p[1]), int(p[2]))
        else:
            res[cur].append(p)
    return res, power


FW_W = {0: 6, 1: 6, 2: 8, 3: 8, 4: 16}
FW_H = {0: 8, 1: 8, 2: 8, 3: 16, 4: 32}


def texts(ops):
    res = []
    for p in ops:
        if p[0] == "TEXT":
            x, y, f, al = (int(v) for v in p[1:5])
            w = len(p[6]) * FW_W[f]
            if al == 1:
                x = (160 - w) // 2
            res.append((x, y, w, FW_H[f], p[6], f, int(p[5])))
    return res


def layout_errors(name, ops):
    err = []
    t = texts(ops)
    frames = [tuple(int(v) for v in p[1:5]) for p in ops if p[0] == "RECT" and int(p[3]) > 20]
    for x, y, w, h, s, f, _c in t:
        if x < 0 or y < 0 or x + w > 160 or y + h > 128:
            err.append("%s: «%s» виходить за екран (%d,%d %dx%d)" % (name, s, x, y, w, h))
        if f == 1 and any(ord(ch) > 127 for ch in s):
            err.append("%s: кирилиця жирним FONT_SIZE_1" % name)
        for fx, fy, fw, fh in frames:
            # гліфи мають порожні крайні рядки: допускаємо торкання рамки на 1 рядок
            top, bot = y + 1, y + h - 1
            if x < fx + fw and x + w > fx and ((top <= fy < bot) or (top <= fy + fh - 1 < bot)):
                err.append("%s: «%s» перетинає рамку" % (name, s))
    for i, a in enumerate(t):
        for b in t[i + 1:]:
            if a[0] < b[0] + b[2] and b[0] < a[0] + a[2] and a[1] + 1 < b[1] + b[3] - 1 and b[1] + 1 < a[1] + a[3] - 1:
                err.append("%s: «%s» налазить на «%s»" % (name, a[4], b[4]))
    return err


def all_text(ops):
    return [x[4] for x in texts(ops)]


def t_screen(ui, verbose=True):
    sc, _p = scenes(ui)
    if sc is None:
        return False
    errs = [e for n, ops in sc.items() for e in layout_errors(n, ops)]
    want = {
        "start_bluedv": ["HOTSPOT", "Очікую з'єднання", "BlueDV"], "start_pistar": ["Pi-Star"],
        "idle_empty": ["HOTSPOT", "Очікую виклик", "438.10000", "МГц  CC 1  2W", "Останній", "BlueDV"],
        "idle_last": ["UT3UUU", "TG 91"], "idle_ip": ["192.168.100.200"], "idle_pocsag_volts": ["<POCSAG>"],
        "net_tg": ["В ЕФІР", "UT3UUU", "Петро", "2550001", "TG 91", "T 438.100", "CC1  2W"],
        "net_pc_unknown": ["ID 3222903", "PC 2550213"], "net_talkeralias": ["VK3KYY", "Roger"], "net_cwid": ["<Tx CW ID>"],
        "rf_tg": ["З РАЦІЇ", "UW5ELK", "Богдан", "TG 91", "R 438.100"], "rf_pc_long": ["PC 16777215"],
    }
    for n, lst in want.items():
        for s in lst:
            if s not in all_text(sc[n]):
                errs.append("%s: нема тексту «%s» (є %s)" % (n, s, all_text(sc[n])))
    for n in ("idle_empty", "net_tg0", "net_no_header", "net_cwid"):
        if any(s.startswith(("TG ", "PC ")) for s in all_text(sc[n])):
            errs.append("%s: зайва група" % n)
    if "UW5ELK" in all_text(sc["net_no_header"]) or "ID 2550213" in all_text(sc["net_no_header"]):
        errs.append("net_no_header: показано власний ID")
    for n, ops in sc.items():
        kinds = [p[0] for p in ops]
        if kinds.count("RENDER") != 1:
            errs.append("%s: не один displayRender()" % n)
        if "BlueDV" in all_text(ops) and "Pi-Star" in all_text(ops):
            errs.append("%s: і BlueDV, і Pi-Star" % n)
    if verbose:
        for e in errs:
            print("  " + e)
    return not errs


def t_power(ui):
    _sc, p = scenes(ui)
    return p is not None and p.get("power_saved") == (7, 7) and p.get("power_unset") == (7, 255)


def t_keys(ui):
    body = nocomm(func(ui, "static bool handleEvent(uiEvent_t *ev)\n{"))
    m = re.search(r"(?s)BUTTONCHECK_DOWN\(ev, BUTTON_SK2\)\)\s*\{(.*?)hsuiPowerChanged\(\);", body)
    return bool(m) and all(s in m.group(1) for s in ("increasePowerLevel(true)", "increasePowerLevel(false)", "decreasePowerLevel()",
                                                     "KEYCHECK_LONGDOWN(ev->keys, KEY_INCREASE)", "KEYCHECK_SHORTUP(ev->keys, KEY_DECREASE)"))


def write_pngs(ui, outdir):
    """PNG усіх станів: операції справжнього коду, намальовані screen_sim (денна й нічна стокові теми)."""
    sc, _p = scenes(ui)
    os.makedirs(outdir, exist_ok=True)
    for name, ops in sc.items():
        d = ss.Display()
        for p in ops:
            if p[0] == "CLEAR":
                d.theme_reset()
                d.clear_buf()
            elif p[0] in ("FILL", "RECT"):
                x, y, w, h, inv, col = (int(v) for v in p[1:7])
                d.theme_apply(ss.IT[THEME[col][len("THEME_ITEM_"):]])
                (d.fill_rect if p[0] == "FILL" else d.draw_rect)(x, y, w, h, bool(inv))
            elif p[0] == "TEXT":
                x, y, f, al, col = (int(v) for v in p[1:6])
                d.theme_apply(ss.IT[THEME[col][len("THEME_ITEM_"):]])
                d.print_core(x, y, p[6], {0: ss.FONT_1, 3: ss.FONT_3, 4: ss.FONT_4}[f], {0: ss.ALIGN_LEFT, 1: ss.ALIGN_CENTER}[al])
        for tag in te.DAYTIMES:
            ss.write_ppm(os.path.join(outdir, "%s_%s.ppm" % (name, tag)), d, te.stock_colors(tag, "ua"), scale=2)
    return sorted(sc)


def main():
    hrc, sms, rctl, hot, ui = (rd(p) for p in ("hardware/HR-C6000.c", "functions/dmr_sms.c", "functions/dmr_rctl_tx.c",
                                                 "functions/hotspot.c", "user_interface/uiHotspot.c"))
    if len(sys.argv) > 2 and sys.argv[1] == "--png":
        print(" ".join(write_pngs(ui, sys.argv[2])))
        return 0

    check(t_key(hrc), "1: ключ AES у Hotspot має бути 0, поза ним -- слот каналу")
    check(t_hook(hrc), "2: хук SMS/RCTL не виходить одразу в Hotspot")
    check(t_only_hook(hrc), "2: є шлях прийому data-PDU повз хук")
    check(t_ack(sms), "2: квитанція з черги в Hotspot не скидається без передачі")
    check(t_monitor(rctl), "2: відкладений монітор може ключувати в Hotspot")
    check(t_tick(rctl), "2: dmrRctlTick() працює в Hotspot")
    check(t_retry(sms), "2: повтор SMS можливий у Hotspot")
    check(t_lc(hot), "3: вбудований LC: оновлення групи/джерела")
    check(t_lc_wiring(hot), "3: вбудований LC: виклик до підміни TA і перемальовування")
    check(t_screen(ui), "4: екран")
    check(t_power(ui), "5: збережений рівень потужності")
    check(t_keys(ui), "5: SK2 + вгору/вниз")

    # ---- мутанти: (назва, перевірка, файл, що замінити, на що) ----
    g = "if (settingsUsbMode == USB_MODE_HOTSPOT)\n\t{\n\t\treturn 0;\n\t}"
    mutants = [
        ("без перевірки ключа", t_key, hrc, g, ""),
        ("перевірка ключа навпаки", t_key, hrc, g, g.replace("==", "!=")),
        ("хук без перевірки", t_hook, hrc, "if (settingsUsbMode == USB_MODE_HOTSPOT)\n\t{\n\t\treturn;\n\t}", ""),
        ("хук навпаки", t_hook, hrc, "settingsUsbMode == USB_MODE_HOTSPOT)\n\t{\n\t\treturn;", "settingsUsbMode != USB_MODE_HOTSPOT)\n\t{\n\t\treturn;"),
        ("квитанція без скидання", t_ack, sms, "if (settingsUsbMode == USB_MODE_HOTSPOT) { s_ackPending = 0; return; }", ""),
        ("квитанція навпаки", t_ack, sms, "settingsUsbMode == USB_MODE_HOTSPOT) { s_ackPending", "settingsUsbMode != USB_MODE_HOTSPOT) { s_ackPending"),
        ("монітор без перевірки", t_monitor, rctl, "if (settingsUsbMode == USB_MODE_HOTSPOT) { s_monSkipped++; return; }", ""),
        ("tick без скидання", t_tick, rctl, "s_stockPending = 0;\n\t\ts_rxReady = 0;\n\t\tmonitorStop();\n\t\treturn;", ""),
        ("повтор без перевірки", t_retry, sms, "(settingsUsbMode != USB_MODE_HOTSPOT) &&", ""),
        ("група з блоків TA", t_lc, hot, "if ((lc[0] != TG_CALL_FLAG) && (lc[0] != PC_CALL_FLAG))", "if (0)"),
        ("LC не оновлює джерело", t_lc, hot, "\ttrxDMRID = srcId;\n", ""),
        ("LC без перемальовування", t_lc_wiring, hot, "uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA_UPDATE; // hotspotStateMachine()", "; //"),
        ("TG 0 показано", t_screen, ui, "if (id != 0)\n\t{\n\t\tsnprintf", "if (1)\n\t{\n\t\tsnprintf"),
        ("великий шрифт для довгого", t_screen, ui, "if ((strlen(right) * HSUI_W4) <= 150)", "if (1)"),
        ("ім'я й ID завжди поруч", t_screen, ui, "if (width <= DISPLAY_SIZE_X)", "if (1)"),
        ("збережений рівень не оновлено", t_power, ui, "hotspotSavedPowerLevel = nonVolatileSettings.txPowerLevel;\n\t}\n\n\tuiHotspot", ";\n\t}\n\n\tuiHotspot"),
        ("без довгого натискання", t_keys, ui, "increasePowerLevel(true)", "increasePowerLevel(false)"),
    ]
    for name, fn, src, old, new in mutants:
        if old not in src:
            check(False, "6: мутант «%s»: фрагмент не знайдено" % name)
            continue
        bad = src.replace(old, new, 1)
        res = fn(bad, verbose=False) if fn is t_screen else fn(bad)
        check(not res, "6: мутант «%s» не спійманий" % name)

    print("%s: %d перевірок, провалів %d" % ("test_r135hotspot", N[0], len(FAILS)))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
