#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r122auditfix.py -- R122-AUDITFIX: пункти Р2 з аудиту R121.

Р2-1  uiFmtTrunc.h (хостовий gcc + ASan/UBSan): для коротких рядків збігається з snprintf; для довгих -- хвіст (число/значення) цілий,
      довжина <= sz-1, завжди NUL; фазинг довжин. Статика: у переліку місць R121 нема старих необмежених snprintf-форматів
      («%s %d», «%d %s», «%s:%s», «%s%u», «(код %d)» тощо) у буфери меншої довжини, а нові виклики на місці.
Р2-4  Збірка БЕЗ DUAL_CHANNEL_ENABLED (конфігурація ENDATA): конверт «D ✉ N» -- через headerEnvelopeX(); СПРАВЖНІ uiAesLockShown(),
      headerEnvelopeX(), msgEnvelopeWidth() з uiUtilities.c: передача/канал/VFO × ключ так/ні × 1/9/10/99 SMS -- без перекриття із замком
      (x=147..156, y=14..22); мутант «стокове місце» (x = 158 - ширина) ловиться.
Р2-6  codeplug.c: cacheOffset ініціалізовано (статика); на хості -O2 -Wall для конфігурації CHDEL -- 0 попереджень про cacheOffset.
Р2-13 TESTING.md: блоки й номери кроків унікальні; блок R105 (§14a) називається FSR, R119 -- FS.
Р2-3  BUILD.md: нотатка про ENABLE_SMS_DIAG + повний набір, з переліком наборів, що лінкуються.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
ROOT = os.path.normpath(os.path.join(FW, ".."))
APP = os.path.join(FW, "application")
SRC = os.path.join(APP, "source")
INC = os.path.join(APP, "include")
FAILS = []
N = [0]
sys.path.insert(0, HERE)


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p, enc="utf-8"):
    with open(p, encoding=enc, errors="replace") as f:
        return f.read()


def func(text, sig):
    a = text.index(sig + "\n{")
    b = text.index("\n}\n", a) + 3
    return text[a:b]


HAVE_GCC = shutil.which("gcc") is not None

# ============================================================================================================== Р2-1
HDR = os.path.join(INC, "user_interface", "uiFmtTrunc.h")
check(os.path.isfile(HDR), "Р2-1: uiFmtTrunc.h існує")

FUZZ = r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "user_interface/uiFmtTrunc.h"
static int fails;
#define CK(c, ...) do { if (!(c)) { fails++; printf("ПРОВАЛ: " __VA_ARGS__); printf("\n"); } } while (0)
static void rnd(char *d, int n, int base) { for (int i = 0; i < n; i++) d[i] = (char)(base + (rand() % 26)); d[n] = 0; }
int main(void)
{
	char head[40], tail[40], ref[96], *out;
	char n12[12];
	srand(7);
	/* 1. короткі: збігається з snprintf */
	for (int sz = 8; sz <= 40; sz++)
		for (int hl = 0; hl <= 12; hl++)
			for (int tl = 0; tl <= 12; tl++)
			{
				rnd(head, hl, 'a'); rnd(tail, tl, 'A');
				if (hl + 1 + tl <= sz - 1)
				{
					out = malloc((size_t)sz);
					uiFmtKeepTail(out, (size_t)sz, head, ' ', tail);
					snprintf(ref, sizeof ref, "%s %s", head, tail);
					CK(strcmp(out, ref) == 0, "KeepTail коротке sz=%d [%s] != [%s]", sz, out, ref);
					uiFmtKeepHead(out, (size_t)sz, head, ':', tail);
					snprintf(ref, sizeof ref, "%s:%s", head, tail);
					CK(strcmp(out, ref) == 0, "KeepHead коротке sz=%d [%s] != [%s]", sz, out, ref);
					uiFmtKeepTail(out, (size_t)sz, head, 0, tail);
					snprintf(ref, sizeof ref, "%s%s", head, tail);
					CK(strcmp(out, ref) == 0, "KeepTail sep=0 коротке [%s] != [%s]", out, ref);
					free(out);
				}
			}
	/* 2. довгі: межа sz-1, NUL, хвіст/голова цілі там, де вміщуються (буфер у купі -- ASan ловить вихід за межі) */
	for (int sz = 1; sz <= 24; sz++)
		for (int hl = 0; hl <= 30; hl++)
			for (int tl = 0; tl <= 30; tl++)
			{
				rnd(head, hl, 'a'); rnd(tail, tl, 'A');
				for (int pass = 0; pass < 2; pass++)
				{
					out = malloc((size_t)sz);
					memset(out, 'Z', (size_t)sz);
					if (pass == 0) uiFmtKeepTail(out, (size_t)sz, head, ' ', tail); else uiFmtKeepHead(out, (size_t)sz, head, ':', tail);
					int l = -1;
					for (int i = 0; i < sz; i++) if (out[i] == 0) { l = i; break; }
					CK(l >= 0 && l <= sz - 1, "немає NUL у межах sz=%d hl=%d tl=%d pass=%d", sz, hl, tl, pass);
					if (pass == 0 && tl <= sz - 1 && l >= 0)
					{
						CK(l >= tl && strcmp(out + l - tl, tail) == 0, "KeepTail: хвіст не цілий sz=%d hl=%d tl=%d [%s]", sz, hl, tl, out);
					}
					if (pass == 1 && hl <= sz - 1 && l >= 0)
					{
						CK(strncmp(out, head, (size_t)hl) == 0, "KeepHead: голова не ціла sz=%d hl=%d tl=%d [%s]", sz, hl, tl, out);
					}
					free(out);
				}
			}
	/* 3. uiFmtI */
	uiFmtI(n12, -2147483647L - 1L); CK(strcmp(n12, "-2147483648") == 0, "uiFmtI мін [%s]", n12);
	uiFmtI(n12, 1024); CK(strcmp(n12, "1024") == 0, "uiFmtI 1024");
	printf("fuzz: %d провалів\n", fails);
	return fails ? 1 : 0;
}
'''

if HAVE_GCC and os.path.isfile(HDR):
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "f.c")
        open(c, "w").write(FUZZ)
        r = subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I", INC, "-o", os.path.join(t, "f"), c], capture_output=True, text=True)
        if r.returncode != 0:
            # без sanitizer-ів (напр. немає libasan) -- звичайна збірка
            r = subprocess.run(["gcc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-I", INC, "-o", os.path.join(t, "f"), c], capture_output=True, text=True)
            if r.returncode == 0:
                print("ІНФО: без ASan/UBSan (недоступні) -- фазинг у звичайній збірці")
        check(r.returncode == 0, "Р2-1: гарнес uiFmtTrunc.h збирається (-Wall -Wextra -Werror): %s" % r.stderr[-400:])
        if r.returncode == 0:
            p = subprocess.run([os.path.join(t, "f")], capture_output=True, text=True, timeout=120)
            check(p.returncode == 0, "Р2-1: фазинг uiFmtTrunc.h: %s" % (p.stdout + p.stderr)[-500:])
else:
    print("ПРОПУСК: Р2-1 фазинг -- нема gcc")

# статика: старі необмежені формати прибрано, нові виклики на місці
UI = os.path.join(SRC, "user_interface")
LANG = os.path.join(INC, "user_interface", "languages")
OLD = [
    ("menuCodeplug.c", 'snprintf(buf, sizeof(buf), "%s %d", currentLanguage->in_zones'),
    ("menuCodeplug.c", 'snprintf(buf, sizeof(buf), "%d %s", ccChannel(), nameBuf);'),
    ("menuCodeplug.c", 'snprintf(buf, sizeof(buf), "%d %s", ch, nameBuf);'),
    ("menuContactList.c", 'snprintf(usedLine, sizeof(usedLine), "%s %d"'),
    ("menuMessages.c", 'snprintf(buf, sizeof buf, "%s:%s", MSGS_SET_MONITOR'),
    ("menuMessages.c", 'snprintf(buf, sizeof buf, "%s:%s", MSGS_SET_TXCONF'),
    ("menuRCTLConfig.c", 'snprintf(buf, sizeof buf, "%s:%s", names[mNum]'),
    ("menuZoneList.c", 'snprintf(buf, sizeof(buf), "%s %d", currentLanguage->zone_chans'),
    ("menuZoneList.c", 'snprintf(buf, sizeof(buf), "%d %s", mvChan, nameBuf);'),
    ("menuZoneList.c", 'snprintf(buf, sizeof(buf), "%d %s", zChan, nameBuf);'),
    ("menuZoneList.c", 'snprintf(buf, sizeof(buf), "%s%d %s",'),
    ("uiChannelMode.c", 'snprintf(out, sz, "%u.%05u %s"'),
    ("uiChannelMode.c", 'snprintf(out, sz, "%s %s", tr, off);'),
    ("uiChannelMode.c", 'snprintf(out, 17, "%s %u"'),
    ("uiChannelMode.c", 'snprintf(num, sizeof(num), "%s%u"'),
    ("uiNameEditor.c", 'snprintf(cnt, sizeof(cnt), "%d/%d", (int)strlen(buf), NAME_ED_CAP);'),
    ("menuRCTLRemote.c", "snprintf(buf, sizeof buf, RCTL_FAIL_FMT"),
]
for fn, pat in OLD:
    txt = rd(os.path.join(UI, fn))
    check(pat not in txt, "Р2-1: %s -- старий необмежений формат ще є: %s" % (fn, pat[:60]))
NEW = [
    ("menuCodeplug.c", ["uiFmtKeepTail(buf, sizeof(buf), currentLanguage->in_zones", "uiFmtKeepHead(buf, sizeof(buf), uiFmtI(nn, ccChannel())", "uiFmtKeepHead(buf, sizeof(buf), uiFmtI(nn, ch)"]),
    ("menuContactList.c", ["uiFmtKeepTail(usedLine, sizeof(usedLine), currentLanguage->cp_in_channels"]),
    ("menuMessages.c", ["uiFmtKeepHead(buf, sizeof buf, MSGS_SET_MONITOR, ':'", "uiFmtKeepHead(buf, sizeof buf, MSGS_SET_TXCONF, ':'"]),
    ("menuRCTLConfig.c", ["uiFmtKeepHead(buf, sizeof buf, names[mNum], ':'"]),
    ("menuZoneList.c", ["uiFmtKeepTail(buf, sizeof(buf), currentLanguage->zone_chans", "uiFmtKeepHead(buf, sizeof(buf), uiFmtI(nn, mvChan)", "uiFmtKeepHead(buf, sizeof(buf), uiFmtI(nn, zChan)", "uiFmtKeepHead(buf, sizeof(buf), hd, ' ', nameBuf)"]),
    ("uiChannelMode.c", ["uiFmtKeepTail(out, sz, fr, ' ', off)", "uiFmtKeepTail(out, sz, tr, ' ', off)", "uiFmtKeepTail(out, 17,", "uiFmtKeepTail(num, sizeof(num),"]),
    ("menuRCTLRemote.c", ["uiFmtKeepTail(buf, sizeof buf, why, 0, tail)"]),
]
for fn, pats in NEW:
    txt = rd(os.path.join(UI, fn))
    check('#include "user_interface/uiFmtTrunc.h"' in txt, "Р2-1: %s підключає uiFmtTrunc.h" % fn)
    # include -- на верхньому рівні (поза #if): виклик є і в збірках без української мови (syntax_check: ENDATA, APRSRXEN тощо)
    depth = 0
    inc_depth = None
    for ln in txt.splitlines():
        t = ln.strip()
        if t.startswith("#if"):
            depth += 1
        elif t.startswith("#endif"):
            depth -= 1
        elif t.startswith('#include "user_interface/uiFmtTrunc.h"'):
            inc_depth = depth
    check(inc_depth == 0, "Р2-1: %s -- #include uiFmtTrunc.h поза #if (глибина %s)" % (fn, inc_depth))
    for pat in pats:
        check(pat in txt, "Р2-1: %s -- немає виклику %s" % (fn, pat[:60]))
check("RCTL_FAIL_TAIL_FMT" in rd(os.path.join(LANG, "rctl_ua.h"), "cp1251") and "RCTL_FAIL_TAIL_FMT" in rd(os.path.join(UI, "menuRCTLRemote.c")),
      "Р2-1: RCTL_FAIL_TAIL_FMT -- у обох мовних варіантах")
# довжина рядка помилки RCTL: найдовша причина + « (код -4)» більше не губить код (реальний вимір на cp1251-рядках)
rc = rd(os.path.join(LANG, "rctl_ua.h"), "cp1251")
why = re.search(r'RCTL_ERR_FRAME\s+"([^"]*)"', rc).group(1)
check(len(why) + len(" (код -4)") > 23, "Р2-1: підстава перевірки -- «причина + код» справді не вміщувалась у 24 Б (%d)" % (len(why) + 9))
# номер ТГ не губиться: «TG 16777215» вміщується у 16 символів, мітки -- короткі
lt = rd(os.path.join(LANG, "ukrainian.h"), "cp1251")
for k in ("tg", "pc", "in_zones", "cp_in_channels", "zone_chans"):
    m = re.search(r'^\.%s\s*=\s*"([^"]*)"' % k, lt, re.M)
    check(m is not None and len(m.group(1)) + 1 + 4 <= 16, "Р2-1: підпис «%s» (UA) + число вміщується в 16 символів" % k)

# ============================================================================================================== Р2-4
UU = rd(os.path.join(UI, "uiUtilities.c"))
F_LOCK = func(UU, "bool uiAesLockShown(void)")
F_ENVX = func(UU, "static int16_t headerEnvelopeX(unsigned count)")
F_ENVW = func(UU, "static int16_t msgEnvelopeWidth(unsigned count)")
DEFS = "\n".join(l.split("//")[0] for l in UU.splitlines() if re.match(r"#define (MSG_ENV_\w+|UI_AES_PADLOCK_[WH]|UI_ICON_GAP)\s", l))

check("#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)   // R122-AUDITFIX Р2-4" in UU and
      re.search(r"R122-AUDITFIX Р2-4[^\n]*\n// R98-FIX11 А1: порядок значків[^\n]*\n(?:[^\n]*\n){0,3}?#define UI_ICON_GAP 2\nstatic int16_t headerEnvelopeX\(", UU) is not None,
      "Р2-4: headerEnvelopeX() -- під ENABLE_AES && ENABLE_DMR_DATA (без DUAL_CHANNEL_ENABLED)")
m = re.search(r"#else\n(?:[^\n]*\n){0,2}?\t*drawMsgEnvelope\(headerEnvelopeX\(\(unsigned\)unread\), (DISPLAY_Y_POS_BAR \+ 6), 'D', \(unsigned\)unread\);\n#endif", UU)
check(m is not None, "Р2-4: у гілці без DUAL_CHANNEL_ENABLED конверт «D» -- через headerEnvelopeX(), висота стокова (y=16)")
check("DISPLAY_SIZE_X - 2 - msgEnvelopeWidth((unsigned)unread)" not in UU, "Р2-4: стокове місце конверта (x = 158 - ширина) прибрано")

# препроцесор у конфігурації без DW: виклик справді в тексті, headerEnvelopeX визначено
if HAVE_GCC:
    try:
        import check_menu_tables as cmt
        import test_r97 as T97
        incs, cfgs = cmt.load_configs(FW)
        cf = dict(cfgs)
        if "ENDATA" in cf:
            pp = T97.pp(FW, incs, cf["ENDATA"], "application/source/user_interface/uiUtilities.c")
            check(pp is not None, "Р2-4: препроцесування uiUtilities.c (ENDATA -- без DW)")
            if pp is not None:
                check("-DDUAL_CHANNEL_ENABLED" not in " ".join(cf["ENDATA"]), "Р2-4: ENDATA -- без DUAL_CHANNEL_ENABLED")
                check(re.search(r"static int16_t headerEnvelopeX\(unsigned count\)", pp) is not None, "Р2-4: у ENDATA headerEnvelopeX() визначено")
                mm = re.search(r"drawMsgEnvelope\(headerEnvelopeX\(\(unsigned\)unread\), ([^,]+), 'D'", pp)
                check(mm is not None, "Р2-4: у ENDATA виклик конверта «D» через headerEnvelopeX()")
                if mm:
                    check(int(eval(mm.group(1))) == 16, "Р2-4: у ENDATA висота конверта 16 (стокова), а не %s" % mm.group(1))
        else:
            check(False, "Р2-4: конфігурація ENDATA є в syntax_check.sh")
    except Exception as e:   # noqa: BLE001
        check(False, "Р2-4: препроцесування конфігурації без DW: %r" % (e,))

HARNESS = r'''
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#define DISPLAY_SIZE_X 160
#define DISPLAY_Y_POS_BAR 10
enum { UI_CHANNEL_MODE = 1, UI_VFO_MODE, UI_TX_SCREEN, MENU_SATELLITE, MENU_MAIN };
%(DEFS)s
static int CUR, PREV, AES;
static int menuSystemGetCurrentMenuNumber(void) { return CUR; }
static int menuSystemGetPreviousMenuNumber(void) { return PREV; }
static bool uiVFOModeSweepScanning(bool p) { (void)p; return false; }
static int uiChannelHasAesEnabled(void) { return AES; }
%(LOCK)s
%(ENVW)s
%(ENVX)s
int main(void)
{
	static const int scr[][2] = { { UI_CHANNEL_MODE, MENU_MAIN }, { UI_VFO_MODE, MENU_MAIN }, { UI_TX_SCREEN, UI_CHANNEL_MODE }, { UI_TX_SCREEN, UI_VFO_MODE } };
	static const unsigned cnt[] = { 1, 9, 10, 99 };
	for (unsigned s = 0; s < 4; s++)
		for (AES = 0; AES < 2; AES++)
			for (unsigned c = 0; c < 4; c++)
			{
				CUR = scr[s][0]; PREV = scr[s][1];
				int x = headerEnvelopeX(cnt[c]);
				int xold = DISPLAY_SIZE_X - 2 - msgEnvelopeWidth(cnt[c]);   /* стокове місце (мутант) */
				printf("%%u %%d %%u %%d %%d %%d\n", s, AES, cnt[c], x, x + msgEnvelopeWidth(cnt[c]), xold + msgEnvelopeWidth(cnt[c]));
			}
	return 0;
}
'''
LOCK_X0, LOCK_X1 = 160 - 10 - 3, 160 - 10 - 3 + 9
ENV_Y0, ENV_Y1 = 16, 16 + 9 - 1      # без DW: DISPLAY_Y_POS_BAR + 6, висота корпуса 9
LOCK_Y0, LOCK_Y1 = 14, 14 + 9 - 1
if HAVE_GCC:
    with tempfile.TemporaryDirectory() as t:
        c = os.path.join(t, "h.c")
        open(c, "w").write(HARNESS % {"DEFS": DEFS, "LOCK": F_LOCK, "ENVW": F_ENVW, "ENVX": F_ENVX})
        r = subprocess.run(["gcc", "-std=gnu11", "-w", "-o", os.path.join(t, "h"), c], capture_output=True, text=True)
        check(r.returncode == 0, "Р2-4: гарнес збирається: %s" % r.stderr[-400:])
        if r.returncode == 0:
            rows = [tuple(int(v) for v in l.split()) for l in subprocess.run([os.path.join(t, "h")], capture_output=True, text=True, timeout=30).stdout.splitlines()]
            check(len(rows) == 4 * 2 * 4, "Р2-4: рядків %d" % len(rows))
            bad, bad_old = [], 0
            for s, aes, cnt, x0, x1, xold1 in rows:
                ylap = not (ENV_Y1 < LOCK_Y0 or ENV_Y0 > LOCK_Y1)
                xlap = (x1 - 1) >= LOCK_X0 and x0 <= LOCK_X1
                if aes and ylap and xlap:
                    bad.append((s, cnt, x0, x1))
                if aes and ylap and (xold1 - 1) >= LOCK_X0:
                    bad_old += 1
                if (not aes) and x1 != 158:
                    bad.append(("без ключа не до краю", s, cnt, x1))
            check(not bad, "Р2-4: конверт накладається на замок / не до краю: %s" % bad[:4])
            check(bad_old > 0, "Р2-4: мутант «стокове місце конверта» НЕ піймано")
else:
    print("ПРОПУСК: Р2-4 гарнес -- нема gcc")

# ============================================================================================================== Р2-6
CP = rd(os.path.join(SRC, "functions", "codeplug.c"))
check("int cacheOffset = 0;" in CP and "int cacheOffset;" not in CP, "Р2-6: cacheOffset ініціалізовано")
if HAVE_GCC:
    try:
        import check_menu_tables as cmt
        incs, cfgs = cmt.load_configs(FW)
        cf = dict(cfgs)
        if "CHDEL" in cf:
            def warn_count(path):
                r = subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wmaybe-uninitialized", "-c", "-o", os.devnull] + incs + cf["CHDEL"] + [path], cwd=FW, capture_output=True, text=True)
                return r.returncode, len(re.findall(r"cacheOffset.*may be used uninitialized|may be used uninitialized.*cacheOffset", r.stderr))
            rc0, n0 = warn_count("application/source/functions/codeplug.c")
            check(rc0 == 0, "Р2-6: codeplug.c (CHDEL) компілюється на хості -O2")
            check(n0 == 0, "Р2-6: 0 попереджень maybe-uninitialized про cacheOffset (%d)" % n0)
            with tempfile.TemporaryDirectory() as t:
                mut = os.path.join(FW, "application", "source", "functions", "_r122_mut_codeplug.c")
                open(mut, "w", encoding="utf-8").write(CP.replace("int cacheOffset = 0;", "int cacheOffset;", 1))
                try:
                    rc1, n1 = warn_count("application/source/functions/_r122_mut_codeplug.c")
                finally:
                    os.remove(mut)
                if rc1 == 0 and n1 > 0:
                    print("Р2-6: мутант без «= 0» дає попередження на хості (%d) -- ловиться" % n1)
                else:
                    print("ІНФО: Р2-6 -- на хості -O2 мутант попередження не дає (воно з'являється на ARM -Os); перевірка лише статична")
    except Exception as e:   # noqa: BLE001
        check(False, "Р2-6: хостова компіляція: %r" % (e,))

# ============================================================================================================== Р2-13
TS = rd(os.path.join(ROOT, "TESTING.md"))
blocks = re.findall(r"^## (\w+)\.? +Блок (\w+) ", TS, re.M)
names = [b for _, b in blocks]
dups = sorted({b for b in names if names.count(b) > 1})
check(not dups, "Р2-13: повторювані літери блоків у TESTING.md: %s" % dups)
steps = re.findall(r"^- ([A-Z]+[0-9]+)\.", TS, re.M)
sd = sorted({s for s in steps if steps.count(s) > 1})
check(not sd, "Р2-13: повторювані номери кроків у TESTING.md: %s" % sd[:10])
check(re.search(r"^## 14a\. Блок FSR — R105-RELDOCS", TS, re.M) is not None, "Р2-13: §14a називається «Блок FSR»")
check(re.search(r"^## 13FS\. Блок FS — R119-FASTSCAN", TS, re.M) is not None, "Р2-13: блок R119 лишається «FS»")
i14 = TS.index("## 14a. Блок FSR"); j14 = TS.index("## 15. ", i14)
check(all(("- FSR%d." % k) in TS[i14:j14] for k in range(1, 6)) and re.search(r"^- FS[1-5]\.", TS[i14:j14], re.M) is None, "Р2-13: у §14a кроки FSR1–FSR5, без FS1–FS5")
check("FSR (R105-RELDOCS" in TS and "| FS (R105-RELDOCS" not in TS, "Р2-13: рядок таблиці статусів перейменовано")

# ============================================================================================================== Р2-3
BD = rd(os.path.join(ROOT, "BUILD.md"))
check("ENABLE_SMS_DIAG" in BD and "overflowed by 392" in BD and "ENABLE_CALL_REPLAY" in BD, "Р2-3: BUILD.md -- нотатка про ENABLE_SMS_DIAG з повним набором")
check("не лінкується" in rd(os.path.join(ROOT, "README.md")), "Р2-3: README -- коротка згадка в таблиці прапорців")

print("test_r122auditfix: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
