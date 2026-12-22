#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r119fastscan.py -- R119-FASTSCAN: швидкий спектр у build-ukrainian.

Ч1. Кеш смуги AT1846S (AT1846sSetBandWidth під ENABLE_FAST_SCAN). СПРАВЖНІ таблиці й функції з AT1846S.c
    (radioWriteReg2byte/radioReadReg2byte з кешем значень регістрів, radioSetClearReg2byteWithMask, I2C_AT1846_set_register_with_mask,
    I2C_AT1846S_send_Settings, AT1846sInit, AT1846sSetMode, AT1846sSetBandWidth, AT1846sSelectVoiceChannel, AT1846sSetRxCTCSS,
    AT1846sSetRxCSSOff, AT1846sToneDevSave/Restore) збираються хостовим gcc з моделлю мікросхеми (дві сторінки регістрів, 0x7F).
    Шар trx відтворено в тому самому порядку, що trxSetModeAndBandwidth (radioSetMode -> radioSetIF; перевіряється статично)
    і trxSetFrequency (запис 0x30/0x05/0x29/0x2A/0x49 як radioSetFrequency, далі radioSetIF двічі).
    Збірки: без ENABLE_FAST_SCAN (еталон -- стокова поведінка) і з ним; кожна -- з ENABLE_TONE_DEV_FIX і без.
    Після КОЖНОЇ послідовності стан УСІХ регістрів обох сторінок з кешем == без кешу. Плюс: кеш справді працює
    (кроки скану в межах режиму не пишуть таблицю). Мутанти: без скидання при сторонньому записі -- ловиться;
    без прапорця «пише таблиця» -- ловиться (кеш нічого не економить); «без скидання в SetMode» окремо -- еквівалентний
    (див. висновок у виводі).
Ч2. settingsGetScanStepTimeMilliseconds: значення scanStepTime 0..255 -- без читання за межі SCAN_STEP_FAST_MS.
Ч3. Статика: «Відсів шуму» (BIT_SCAN_REJECT = біт 10 = BIT_UNUSED_1, ніким не використаний), типово 0 = вимкнено;
    пункт меню останнім; мовне поле останнім в українському блоці; прапорець лише в build-ukrainian; конфігурації syntax_check;
    stripBuf прибрано.
Що НЕ доводить: справжня мікросхема і слух -- TESTING.md, блок FS.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
ROOT = os.path.normpath(os.path.join(FW, ".."))
SRC = os.path.join(FW, "application", "source")
INC = os.path.join(FW, "application", "include")
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p, enc="utf-8"):
    return open(p, encoding=enc).read()


def func(text, sig):
    a = text.index(sig)
    b = text.index("\n}\n", a) + 3
    return text[a:b]


AT = rd(os.path.join(SRC, "hardware", "AT1846S.c"))
TRX = rd(os.path.join(SRC, "functions", "trx.c"))
RHI = rd(os.path.join(SRC, "hardware", "radioHardwareInterface.c"))

# ------------------------------------------------------------------------------------------------ Ч1: кеш смуги
REGION = AT[AT.index("typedef struct\n{\n\tbool cached[2];"):]
REGION = REGION[:REGION.index("\n};\n", REGION.index("const uint8_t AT1846DMRSettings")) + 4]
FUNCS = ["void AT1846sInit(void)", "void AT1846sPostInit(void)", "void AT1846sSetMode(int mode)", "void AT1846sSetBandWidth(bool Is25K)",
         "bool radioWriteReg2byte(uint8_t reg, uint8_t val1, uint8_t val2)", "bool radioReadReg2byte(uint8_t reg, uint8_t *val1, uint8_t *val2)",
         "bool radioSetClearReg2byteWithMask(", "void I2C_AT1846_set_register_with_mask(", "bool AT1846sToneDevSave(", "void AT1846sToneDevRestore(",
         "void I2C_AT1846S_send_Settings(", "void AT1846sSetRxCSSOff(", "void AT1846sSetRxCTCSS(", "void AT1846sSelectVoiceChannel("]

HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#define taskENTER_CRITICAL() ((void)0)
#define taskEXIT_CRITICAL() ((void)0)
#define UNUSED_PARAMETER(x) ((void)(x))
#define RADIO_DEVICE_MAX 1
#define AT1846_BYTES_PER_COMMAND 3
#define AT1846S_I2C_MASTER_SLAVE_ADDR_7BIT 0x5C
#define AT1846S_RSSI_COUNT_STOCK 3
#define HAL_OK 0
#define HAL_MAX_DELAY 0xFFFFFFFFU
#define RADIO_MODE_NONE 0
#define RADIO_MODE_ANALOG 1
#define RADIO_MODE_DIGITAL 2
#define AT1846_VOICE_CHANNEL_NONE  0x00
#define AT1846_VOICE_CHANNEL_TONE1 0x10
#define AT1846_VOICE_CHANNEL_TONE2 0x20
#define AT1846_VOICE_CHANNEL_DTMF  0x30
#define AT1846_VOICE_CHANNEL_MIC   0x40
#define ENABLE_TONE_REPLY 1
typedef int RadioDevice_t;
static RadioDevice_t currentRadioDeviceId = 0;
static int hi2c3;
static void osDelay(uint32_t ms) { (void)ms; }
bool radioWriteReg2byte(uint8_t reg, uint8_t val1, uint8_t val2); bool radioReadReg2byte(uint8_t reg, uint8_t *val1, uint8_t *val2);
bool radioSetClearReg2byteWithMask(uint8_t reg, uint8_t mask1, uint8_t mask2, uint8_t val1, uint8_t val2);
void I2C_AT1846_set_register_with_mask(uint8_t reg, uint16_t mask, uint16_t value, uint8_t shift);
void I2C_AT1846S_send_Settings(const uint8_t settings[][AT1846_BYTES_PER_COMMAND], int numSettings);
/* модель мікросхеми: дві сторінки регістрів, 0x7F перемикає сторінку */
static uint16_t CHIP[2][128]; static int chipPage = 0; static int chipPtr = 0; static long writes = 0; static long tableWrites = 0;
static int HAL_I2C_Master_Transmit(void *h, int a, uint8_t *d, int n, uint32_t t)
{ (void)h; (void)a; (void)t;
  if (n == 3) { writes++; if (d[0] == 0x7F) { chipPage = d[2] & 1; } else { CHIP[chipPage][d[0] & 0x7F] = (uint16_t)((d[1] << 8) | d[2]); } }
  else { chipPtr = d[0] & 0x7F; }
  return HAL_OK; }
static int HAL_I2C_Master_Receive(void *h, int a, uint8_t *d, int n, uint32_t t)
{ (void)h; (void)a; (void)n; (void)t; d[0] = CHIP[chipPage][chipPtr] >> 8; d[1] = CHIP[chipPage][chipPtr] & 0xFF; return HAL_OK; }
@@REGION@@
@@FUNCS@@
/* radioPowerOff() з radioHardwareInterface.c (ECO: вимкнення RX), GPIO -- заглушки */
#define HAL_GPIO_WritePin(...) ((void)0)
static struct { bool currentBandWidthIs25kHz; } devState; static typeof(devState) *currentRadioDevice = &devState;
static void trxInvalidateCurrentFrequency(void) {}
@@POWEROFF@@
/* ---- шар trx (порядок як у trxSetModeAndBandwidth / trxSetFrequency / radioSetTone1 / tone_reply) ---- */
static int curMode = RADIO_MODE_NONE; static bool curBw = false;
static uint8_t saveGain = 0xFF; static uint16_t saveDev = 0xFF;
static void modeBw(int mode, bool bw)
{
	if (mode == RADIO_MODE_DIGITAL) { bw = false; }
	if ((mode != curMode) || (bw != curBw))
	{
		curMode = mode; curBw = bw; devState.currentBandWidthIs25kHz = bw;
		AT1846sSetMode(mode);          /* radioSetMode() -> AT1846sSetMode() */
		AT1846sSetBandWidth(bw);       /* radioSetIF() -> radioSetBandwidth() -> AT1846sSetBandWidth() */
	}
}
static void step(uint32_t f)
{
	/* radioSetFrequency(): RX off, 0x05, частота, 0x49, RX on (біти смуги за currentBandWidthIs25kHz) */
	radioWriteReg2byte(0x30, curBw ? 0x70 : 0x60, 0x06);
	radioWriteReg2byte(0x05, 0x87, 0x63);
	radioWriteReg2byte(0x29, (f >> 24) & 0xFF, (f >> 16) & 0xFF);
	radioWriteReg2byte(0x2a, (f >> 8) & 0xFF, f & 0xFF);
	radioWriteReg2byte(0x49, 0x0C, 0x15);
	radioWriteReg2byte(0x30, curBw ? 0x70 : 0x60, 0x26);
	long w = writes;
	AT1846sSetBandWidth(curBw);        /* trxSetFrequency -> radioSetIF */
	AT1846sSetBandWidth(curBw);        /* trxSetRX -> trxActivateRx -> radioSetIF */
	tableWrites += (writes - w);
}
static void tone1750(bool on)
{
	if (on)
	{
		AT1846sSelectVoiceChannel(AT1846_VOICE_CHANNEL_TONE1, &saveGain, &saveDev);
#if defined(ENABLE_TONE_DEV_FIX)
		if (saveDev != 0xFF) { AT1846sToneDevRestore(saveDev); }   /* trxToneApplyChannelDeviation() */
#endif
	}
	else
	{
		AT1846sSelectVoiceChannel(AT1846_VOICE_CHANNEL_MIC, &saveGain, &saveDev);
	}
}
static void toneReply(void)
{
	uint16_t d; bool ok = AT1846sToneDevSave(&d);
	tone1750(true); if (ok) { AT1846sToneDevRestore(d); }
	tone1750(false); if (ok) { AT1846sToneDevRestore(d); }
}
static void aprsBeacon(void)   /* QSY на 25 кГц, AFSK (TONE1 напряму), гучність 0x44, повернення */
{
	int m = curMode; bool b = curBw;
	modeBw(RADIO_MODE_ANALOG, true); step(14480000U);
	AT1846sSelectVoiceChannel(AT1846_VOICE_CHANNEL_TONE1, &saveGain, &saveDev);
	radioSetClearReg2byteWithMask(0x44, 0xFF, 0x00, 0x00, 0x10);
	AT1846sSelectVoiceChannel(AT1846_VOICE_CHANNEL_MIC, &saveGain, &saveDev);
	modeBw(m, b); step(14550000U);
}
static void dump(const char *name)
{
	printf("S %s", name);
	for (int p = 0; p < 2; p++) for (int r = 0; r < 128; r++) printf(" %04X", CHIP[p][r]);
	printf(" P%d\n", chipPage);
}
static void boot(void)
{
	memset(CHIP, 0, sizeof CHIP); chipPage = 0; curMode = RADIO_MODE_NONE; curBw = false; saveGain = 0xFF; saveDev = 0xFF;
	AT1846sInit(); AT1846sPostInit();
}
int main(void)
{
	boot(); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); modeBw(RADIO_MODE_DIGITAL, false); step(43000000U); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); dump("FM12-DMR-FM12");
	boot(); modeBw(RADIO_MODE_ANALOG, true); step(14550000U); modeBw(RADIO_MODE_DIGITAL, false); step(43000000U); modeBw(RADIO_MODE_ANALOG, true); step(14550000U); dump("FM25-DMR-FM25");
	boot(); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); modeBw(RADIO_MODE_ANALOG, true); step(14550000U); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); dump("FM12-FM25-FM12");
	boot(); modeBw(RADIO_MODE_DIGITAL, false); for (int i = 0; i < 20; i++) step(43000000U + i * 1250U); dump("DMR-steps");
	boot(); modeBw(RADIO_MODE_ANALOG, false); tableWrites = 0; for (int i = 0; i < 20; i++) step(14500000U + i * 1250U); dump("FM-steps"); printf("T FM-steps %ld\n", tableWrites);
	boot(); modeBw(RADIO_MODE_ANALOG, true); for (int i = 0; i < 5; i++) step(14500000U + i * 2500U); dump("FM25-steps");
	boot(); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); tone1750(true); dump("tone-during"); tone1750(false); dump("tone-after"); step(14560000U); dump("tone-step");
	boot(); modeBw(RADIO_MODE_ANALOG, true); step(14550000U); tone1750(true); tone1750(false); step(14560000U); dump("tone25-step");
	boot(); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); toneReply(); dump("reply"); step(14560000U); dump("reply-step");
	boot(); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); aprsBeacon(); dump("aprs-FM12"); step(14560000U); dump("aprs-FM12-step");
	boot(); modeBw(RADIO_MODE_DIGITAL, false); step(43000000U); aprsBeacon(); dump("aprs-DMR");
	boot(); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); AT1846sSetRxCTCSS(0, 885); step(14560000U); dump("ctcss-step"); AT1846sSetRxCSSOff(0); step(14570000U); dump("cssoff-step");
	boot(); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); AT1846sSetRxCTCSS(0, 885); dump("ctcss");
	/* «Подвійний прийом»: FM 12,5 і DMR по черзі, з тоном між ними */
	boot(); for (int i = 0; i < 4; i++) { modeBw(RADIO_MODE_ANALOG, false); step(14550000U); modeBw(RADIO_MODE_DIGITAL, false); step(43000000U); if (i == 1) { tone1750(true); tone1750(false); } } modeBw(RADIO_MODE_ANALOG, false); step(14550000U); dump("dual");
	/* повторна ініціалізація посеред роботи (калібрування / вихід з CPS) */
	boot(); modeBw(RADIO_MODE_ANALOG, true); step(14550000U); AT1846sInit(); AT1846sPostInit(); curMode = RADIO_MODE_NONE; modeBw(RADIO_MODE_ANALOG, true); step(14550000U); dump("reinit");
	/* ECO: radioPowerOff() (RX і біт смуги в 0x30 вимкнено) -> пробудження radioPowerOn(); radioSetBandwidth() (trxPowerUpDownRxAndC6000) */
	boot(); modeBw(RADIO_MODE_ANALOG, false); step(14550000U); radioPowerOff(false, false); AT1846sSetBandWidth(curBw); dump("eco12");
	boot(); modeBw(RADIO_MODE_ANALOG, true); step(14550000U); radioPowerOff(false, false); AT1846sSetBandWidth(curBw); dump("eco25");
	boot(); modeBw(RADIO_MODE_DIGITAL, false); step(43000000U); radioPowerOff(false, false); AT1846sSetBandWidth(curBw); dump("ecoDMR");
	return 0;
}
'''


def build(at, defs):
    region = at[at.index("typedef struct\n{\n\tbool cached[2];"):]
    region = region[:region.index("\n};\n", region.index("const uint8_t AT1846DMRSettings")) + 4]
    fs = []
    for sig in FUNCS:
        f = func(at, sig)
        fs.append(f.replace("#warning REASON FOR HARDCODED VALUE ??\n", ""))
    inv = func(at, "void AT1846sBandwidthCacheInvalidate(void)")
    fs.append("#if defined(ENABLE_FAST_SCAN)\n" + inv + "#endif\n")
    po = func(RHI, "void radioPowerOff(bool invalidateFrequency, bool includeMic)")
    return HARNESS.replace("@@REGION@@", region).replace("@@FUNCS@@", "\n".join(fs)).replace("@@POWEROFF@@", po), defs


def run(at, defs, tag):
    src, defs = build(at, defs)
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "h.c")
        open(c, "w", encoding="utf-8").write(src)
        cmd = ["gcc", "-std=gnu11", "-w", "-o", os.path.join(t, "h"), c] + ["-D" + d for d in defs]
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            check(False, "%s: збірка harness: %s" % (tag, r.stderr[-900:]))
            return None
        r = subprocess.run([os.path.join(t, "h")], capture_output=True, text=True, timeout=60)
    st, tw = {}, {}
    for ln in r.stdout.splitlines():
        p = ln.split()
        if p and p[0] == "S":
            st[p[1]] = p[2:]
        elif p and p[0] == "T":
            tw[p[1]] = int(p[2])
    return st, tw


REGNAMES = ["p%d:%02X" % (p, r) for p in range(2) for r in range(128)] + ["page"]


def diff(a, b):
    return [REGNAMES[i] + " " + x + "!=" + y for i, (x, y) in enumerate(zip(a, b)) if x != y]


def compare(at_fast, at_stock, devfix, tag):
    base = ["ENABLE_TONE_DEV_FIX"] if devfix else []
    s0 = run(at_stock, base, tag + " без кешу")
    s1 = run(at_fast, base + ["ENABLE_FAST_SCAN"], tag + " з кешем")
    if s0 is None or s1 is None:
        return None
    (st0, tw0), (st1, tw1) = s0, s1
    bad = []
    for k in st0:
        d = diff(st0[k], st1.get(k, []))
        if d or (k not in st1):
            bad.append("%s: %s" % (k, ", ".join(d[:4]) if d else "нема"))
    return bad, len(st0), tw0, tw1


def mut(at, a, b):
    assert at.count(a) == 1, a[:60]
    return at.replace(a, b)


HOOK = "if ((bandwidthTableWriting == false) && (reg != 0x7F) && at1846sIsBandwidthTableReg(reg, currentRegisterBank[currentRadioDeviceId]))"
for devfix in (False, True):
    tag = "TONE_DEV_FIX=%d" % devfix
    r = compare(AT, AT, devfix, tag)
    if r is not None:
        bad, n, tw0, tw1 = r
        check(n == 23, "К0 %s: послідовностей %d (чекали 23)" % (tag, n))
        check(not bad, "К1 %s: стан регістрів з кешем != без кешу: %s" % (tag, "; ".join(bad[:4])))
        check(tw1.get("FM-steps", 99) == 0 and tw0.get("FM-steps", 0) > 0,
              "К2 %s: кеш працює -- 20 кроків FM без запису таблиці (з кешем %s записів, без кешу %s)" % (tag, tw1.get("FM-steps"), tw0.get("FM-steps")))
        print("%s: %d послідовностей, стан однаковий; записів I2C у таблицю за 20 кроків FM: без кешу %d, з кешем %d" % (tag, n, tw0.get("FM-steps", -1), tw1.get("FM-steps", -1)))
    # мутанти
    m1 = mut(AT, HOOK, "if (0)")
    r = compare(m1, AT, devfix, tag + " мутант без скидання")
    check(r is not None and len(r[0]) > 0, "М1 %s: мутант «без скидання при сторонньому записі» НЕ піймано" % tag)
    if r is not None and r[0]:
        print("  М1 %s піймано: %s" % (tag, "; ".join(r[0][:2])))
    rhi0 = RHI
    RHI = rhi0.replace("\tAT1846sBandwidthCacheInvalidate();\n#endif\n\n\tif (invalidateFrequency)", "\t;\n#endif\n\n\tif (invalidateFrequency)")
    r = compare(AT, AT, devfix, tag + " мутант без скидання в radioPowerOff")
    RHI = rhi0
    check(r is not None and any(x.startswith("eco") for x in r[0]), "М4 %s: мутант «без скидання в radioPowerOff» НЕ піймано" % tag)
    m2 = mut(AT, "\tbandwidthTableWriting = true;", "\tbandwidthTableWriting = false;")
    r = compare(m2, AT, devfix, tag + " мутант без прапорця таблиці")
    check(r is not None and r[3].get("FM-steps", 0) > 0, "М2 %s: мутант «таблиця теж скидає кеш» НЕ піймано (кеш мав би нічого не економити)" % tag)
    m3 = mut(AT, "\t// режиму таблиця смуги має писатися, як стоково (trxSetModeAndBandwidth: radioSetMode() -> radioSetIF()).\n\tbandwidthCached[currentRadioDeviceId] = false;",
             "\t// мутант\n\t;")
    r = compare(m3, AT, devfix, tag + " мутант без скидання в SetMode")
    m3eq = (r is not None and not r[0])
    m13 = mut(m3, HOOK, "if (0)")
    r = compare(m13, AT, devfix, tag + " мутант без обох скидань")
    check(r is not None and len(r[0]) > 0, "М3 %s: мутант «без скидання в SetMode і при сторонньому записі» НЕ піймано" % tag)
    if devfix:
        print("М3 «лише без скидання в SetMode»: %s -- таблиці режиму або пишуть значення, рівні таблиці 12,5 (DMR), або змінюють 0x3A,"
              " що вже скидає кеш загальним правилом у radioWriteReg2byte; скидання в SetMode -- явний запобіжник" %
              ("ЕКВІВАЛЕНТНИЙ" if m3eq else "піймано"))

# статика шару trx: порядок radioSetMode -> radioSetIF в обох гілках
f = func(TRX, "void trxSetModeAndBandwidth(int mode, bool bandwidthIs25kHz)")
for br in ("case RADIO_MODE_ANALOG:", "case RADIO_MODE_DIGITAL:"):
    seg = f[f.index(br):]
    seg = seg[:seg.index("break;")]
    check(seg.index("radioSetMode(") < seg.index("radioSetIF("), "К3: %s -- radioSetMode() перед radioSetIF()" % br)
check("radioSetBandwidth(wide);" in func(RHI, "void radioSetIF(int band, bool wide)"), "К4: radioSetIF -> radioSetBandwidth")
check("AT1846sSetMode(mode);" in func(RHI, "void radioSetMode(int mode)"), "К5: radioSetMode -> AT1846sSetMode")
check("//Nothing needed on the MDUV380" in func(RHI, "static void trxUpdateAT1846SCalibration(void)"),
      "К6: калібрування AT1846S на MDUV380 нічого не пише (trxUpdateAT1846SCalibration)")
sm = func(AT, "void AT1846sSetMode(int mode)")
check(sm.index("#if defined(ENABLE_FAST_SCAN)") < sm.index("bandwidthCached[currentRadioDeviceId] = false;") < sm.index("I2C_AT1846S_send_Settings"),
      "К7: скидання кешу в AT1846sSetMode -- під ENABLE_FAST_SCAN, перед таблицею режиму")
# усі записи регістрів AT1846S поза AT1846S.c / radioHardwareInterface.c -- не в регістри таблиць смуги
TABLE = {0x15, 0x32, 0x3A, 0x3C, 0x3F, 0x48, 0x59, 0x60, 0x62, 0x65, 0x66}
foreign = []
for dp, _, fs in os.walk(SRC):
    for fn in fs:
        if not fn.endswith(".c") or fn in ("AT1846S.c",):
            continue
        t = rd(os.path.join(dp, fn), "latin-1")
        for m in re.finditer(r"(radioWriteReg2byte|radioSetClearReg2byteWithMask|I2C_AT1846_set_register_with_mask)\s*\(\s*(0x[0-9A-Fa-f]+)", t):
            if int(m.group(2), 16) in TABLE:
                foreign.append("%s:%s" % (fn, m.group(2)))
check(not foreign, "К8: сторонні записи регістрів таблиць смуги поза AT1846S.c (мають скидати кеш загальним правилом -- перевірити): %s" % foreign)

# ------------------------------------------------------------------------------------------------ Ч2: scanStepTime
ST = rd(os.path.join(SRC, "functions", "settings.c"))
fstep = func(ST, "int settingsGetScanStepTimeMilliseconds(void)")
fast = re.search(r"const uint16_t SCAN_STEP_FAST_MS\[SCAN_STEP_TIME_NUM_FAST\] = \{[^}]*\};", ST).group(0)
H2 = r'''
#include <stdio.h>
#include <stdint.h>
#define ENABLE_FAST_SCAN 1
#define TIMESLOT_DURATION 30
#define SCAN_STEP_TIME_SLOWEST_INDEX 15
#define SCAN_STEP_TIME_NUM_FAST 4
#define SCAN_STEP_TIME_MAX_INDEX (SCAN_STEP_TIME_SLOWEST_INDEX + SCAN_STEP_TIME_NUM_FAST)
#define RADIO_MODE_DIGITAL 2
static struct { uint16_t guardLo[8]; } g1;
%s
static struct { uint16_t guardHi[8]; } g2 = { { 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF, 0xBEEF } };
static struct { uint8_t scanStepTime; } nonVolatileSettings;
static int trxGetMode(void) { return 1; }
%s
int main(void) { (void)g1; (void)g2; for (int v = 0; v < 256; v++) { nonVolatileSettings.scanStepTime = (uint8_t)v; printf("%%d %%d\n", v, settingsGetScanStepTimeMilliseconds()); } return 0; }
''' % (fast, fstep)
with tempfile.TemporaryDirectory() as t:
    c = os.path.join(t, "s.c")
    open(c, "w").write(H2)
    r = subprocess.run(["gcc", "-w", "-fsanitize=address", "-o", os.path.join(t, "s"), c], capture_output=True, text=True)
    if r.returncode != 0:
        r = subprocess.run(["gcc", "-w", "-o", os.path.join(t, "s"), c], capture_output=True, text=True)
    check(r.returncode == 0, "Т0: збірка settingsGetScanStepTimeMilliseconds: %s" % r.stderr[-400:])
    if r.returncode == 0:
        r = subprocess.run([os.path.join(t, "s")], capture_output=True, text=True, timeout=60)
        got = dict(tuple(map(int, l.split())) for l in r.stdout.splitlines() if l.strip())
        check(r.returncode == 0 and len(got) == 256, "Т1: усі 256 значень без збою (код %d)" % r.returncode)
        want = {v: 30 + v * 30 for v in range(16)}
        want.update({16: 20, 17: 15, 18: 10, 19: 6})
        check(all(got.get(v) == w for v, w in want.items()), "Т2: 0..19 -- як раніше (30..480 і 20/15/10/6 мс)")
        check(all(got.get(v) == 30 for v in range(20, 256)), "Т3: 20..255 -> 30 мс (безпечне значення): %s" % [(v, got.get(v)) for v in range(20, 24)])

# ------------------------------------------------------------------------------------------------ Ч3: статика
SH = rd(os.path.join(INC, "functions", "settings.h"))
check("BIT_SCAN_REJECT                 = (SETTINGS_BITS_BANK_0 | (1 << 10))" in SH and "BIT_UNUSED_1                    = (SETTINGS_BITS_BANK_0 | (1 << 10))" in SH,
      "С1: BIT_SCAN_REJECT -- біт 10 (той самий, що BIT_UNUSED_1)")
users = []
for dp, _, fs in os.walk(os.path.join(FW, "application")):
    for fn in fs:
        if fn.endswith((".c", ".h")):
            t = rd(os.path.join(dp, fn), "latin-1")
            for m in re.finditer(r"BIT_UNUSED_1\b(?!\s*=)", t):
                line = t[t.rfind("\n", 0, m.start()) + 1:t.find("\n", m.start())]
                if not line.lstrip().startswith(("//", "*", "/*")) and "коментар" not in line:
                    users.append(fn)
check(not users, "С2: BIT_UNUSED_1 у коді ніхто не читає/не пише: %s" % users)
check("memset(&nonVolatileSettings.bitfieldOptions, 0," in ST, "С3: типові налаштування обнуляють bitfieldOptions (0 = «Відсів шуму» вимкнено)")
VFO = rd(os.path.join(SRC, "user_interface", "uiVFOMode.c"))
check("#define SCAN_REJECT_ACTIVE()  ((scanRejectTicks != 0) && settingsIsOptionBitSet(BIT_SCAN_REJECT))" in VFO, "С4: відсів лише з BIT_SCAN_REJECT")
check(VFO.count("SCAN_REJECT_ACTIVE()") == 3 and   # CLEAN-11: друге визначення (розробницька збірка ENABLE_SPECTRUM) прибрано
       "if ((scanRejectTicks != 0) &&" not in VFO and "if (scanRejectTicks != 0)" not in VFO,
      "С5: обидва місця відсіву (rssi_ct_u на старті скану і сам відсів) -- через SCAN_REJECT_ACTIVE()")
MRO = rd(os.path.join(SRC, "user_interface", "menuRadioOptions.c"))
en = MRO[MRO.index("enum\n{\n\tRADIO_OPTIONS_MENU_TX_FREQ_LIMITS"):MRO.index("NUM_RADIO_OPTIONS_MENU_ITEMS")]
check(en.index("RADIO_OPTIONS_MENU_FORCE_10W") < en.index("RADIO_OPTIONS_MENU_SCAN_REJECT") < en.index("RADIO_OPTIONS_MENU_VOL_PROBE"),
      "С6: пункт «Відсів шуму» -- після всіх стокових пунктів (перед лише діагностичними)")
check(MRO.count("#if defined(ENABLE_FAST_SCAN) && defined(LANGUAGE_BUILD_UKRAINIAN)") == 4, "С7: пункт меню (enum, показ, ►, ◄) -- під FAST_SCAN && українська")
UL = rd(os.path.join(INC, "user_interface", "languages", "uiLanguage.h"))
tail = UL[UL.rindex("const char dual_zone_all"):UL.index("} stringsTable_t;")]   # CLEAN-6: dual_wait прибрано
check("const char scan_reject[LANGUAGE_TEXTS_LENGTH];" in tail and tail.rstrip().endswith("#endif\n#endif") or tail.rstrip().endswith("#endif"),
      "С8: мовне поле scan_reject -- останнім в українському блоці")
UA = open(os.path.join(INC, "user_interface", "languages", "ukrainian.h"), "rb").read().decode("cp1251")
m = re.search(r'^\.scan_reject\s*=\s*"([^"]*)"', UA, re.M)
check(m is not None and m.group(1) == "Відсів шуму" and len(m.group(1)) + 1 + 3 <= 16, "С9: ukrainian.h (cp1251) .scan_reject = «Відсів шуму», з «:Off» <= 16")
YML = rd(os.path.join(ROOT, ".github", "workflows", "build.yml"))
lines = [l for l in YML.splitlines() if "ENABLE_FAST_SCAN" in l and " RADIO=5w " not in l]   # R144-5W: рядок 5 Вт -- копія build-ukrainian (прапорці звіряє test_r109release)
check(len(lines) == 1 and "LANGUAGE_UKRAINIAN=1" in lines[0] and "ENABLE_TONE_DEV_FIX=1" in lines[0], "С10: ENABLE_FAST_SCAN=1 лише в рядку build-ukrainian: %d рядків" % len(lines))
SC = rd(os.path.join(HERE, "syntax_check.sh"))
check('DEFS_FASTSCAN=("${DEFS_TONEDEV[@]}" -DENABLE_FAST_SCAN)' in SC and 'DEFS_FASTSCANEN=("${DEFS_ENDATA[@]}" -DENABLE_FAST_SCAN)' in SC and
      re.search(r"^CONFIGS=\(.* FASTSCAN FASTSCANEN[ )]", SC, re.M) is not None, "С11: syntax_check -- FASTSCAN (як CI) і FASTSCANEN")
DISP = rd(os.path.join(SRC, "hardware", "HX8353E_display.c"))
code = "\n".join(l for l in DISP.splitlines() if not l.lstrip().startswith(("*", "//", "/*")))
check("stripBuf" not in code.replace("// R119-FASTSCAN: без stripBuf", ""), "С12: stripBuf (1024 Б RAM) прибрано")
fr = func(DISP, "void displayRenderColumns(int16_t startCol, int16_t endCol, int16_t startRow, int16_t endRow)")
check("static" not in fr and "[" not in fr.split("{", 1)[1].split("for (", 1)[0].replace("opts[]", ""), "С13: displayRenderColumns без статичних/локальних масивів пікселів")
check("*((volatile uint8_t*) LCD_FSMC_ADDR_DATA) = *src++;" in fr and "(nCols * sizeof(uint16_t))" in fr, "С14: смуга -- рядками напряму з screenBuf у FSMC")
check("#if defined(ENABLE_FAST_SCAN)" in DISP[:DISP.index("void displayRenderColumns(")][-3000:], "С15: displayRenderColumns -- під ENABLE_FAST_SCAN")

print("test_r119fastscan: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
