#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r116uifix.py -- R116-UIFIX: зсув у картці «Подвійного прийому» за фактичною шириною рядка 4 (а-г), значок -- у test_r115ui.py.

СПРАВЖНІ функції з uiChannelMode.c (dwOffsetText, dwFreqTrim, dwL4Fits, dwFreqOffsetText) і СПРАВЖНІЙ блок розкладки правої частини рядка 4
(від `if (mp[0] != 0)` до малювання -- вирізається з dualRenderRow) збираються хостовим gcc.
Таблиця: 439.30000/-7.6 (а); 171.255/-4.6875 без замка й із замком; 145.6125/+0.6; 430.0/+10.0125; 750mW + замок.
Перебір 2000 випадкових пар (з замком і без, різні потужності): лівий текст і права частина не перекриваються (зазор >= DW_ICON_GAP), потужність не обрізана,
зсув у тексті повний (крім кроку г), вибраний варіант -- ПЕРШИЙ з а, б, в, г, що вміщується (незалежна перевірка кожного кандидата тією самою розкладкою).
Мутанти: фіксований бюджет 14 символів, без кроку б, без кроку в -- ловляться.
Що НЕ доводить: вигляд на екрані рації -- TESTING.md, блок FUF.
"""
import os
import random
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
SRC = os.path.join(FW, "application", "source", "user_interface")
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def func(text, sig):
    a = text.index(sig)
    b = text.index("\n}\n", a) + 3
    return text[a:b]


ch = open(os.path.join(SRC, "uiChannelMode.c"), encoding="utf-8").read()
SIGS = ["static void dwOffsetText(char *out, size_t sz, uint32_t rx, uint32_t tx)",
        "static void dwFreqTrim(char *out, size_t sz, uint32_t rx)",
        "static bool dwL4Fits(size_t chars, int16_t lim, size_t mpChars)",
        "static size_t dwFreqOffsetText(char *out, size_t sz, uint32_t rx, uint32_t tx, int16_t lim, size_t mpFull, size_t mpNoWord)"]
FUNCS = {s: func(ch, s) for s in SIGS}
DEFS = "\n".join(re.sub(r"\s*//.*$", "", l) for l in ch.splitlines() if re.match(r"#define DW_\w+\s", l))

# блок розкладки правої частини рядка 4 з dualRenderRow
i0 = ch.index("\tif (mp[0] != 0)\n\t{\n\t\t// R115-UI")
i1 = ch.index("\t\tdisplayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);", i0)
LAYOUT_BLOCK = ch[i0:i1]
check("mpMinX" in LAYOUT_BLOCK and "mpMax" in LAYOUT_BLOCK, "Л0: блок розкладки знайдено у dualRenderRow")

HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
%(DEFS)s
#define DW_CARD_X 1
%(FUNCS)s
static void layout(const char *f4, char *mp, int aes, int *xOut, const char **mpTxtOut, int *endOut)
{
	bool active = false;
	const char *f4Tag = "RX";
	int16_t right4 = (DW_IN_R + 1);

	if (aes)
	{
		right4 -= DW_LOCK_W;
		right4 -= DW_ICON_GAP;
	}
	*mpTxtOut = mp;
	*xOut = 0;
%(BLOCK)s
		*mpTxtOut = mpTxt;
		*xOut = right4 - (int)(strlen(mpTxt) * 6);
	}
	*endOut = (DW_METER_X + (int)(strlen(f4) * 6));
}
int main(void)
{
	char line[128];
	while (fgets(line, sizeof(line), stdin))
	{
		unsigned rx, tx; int aes; char pw[16];
		if (sscanf(line, "%%u %%u %%d %%15s", &rx, &tx, &aes, pw) == 4)
		{
			char mpA[16], mpB[16], f4[24], off[12], tr[12], cand[4][24];
			const char *sp;
			const char *mt;
			int x, e, k;
			snprintf(mpA, sizeof(mpA), "DMR %%s", pw);
			sp = strchr(mpA, ' ');
			(void)dwFreqOffsetText(f4, sizeof(f4), rx, tx, (int16_t)((DW_IN_R + 1) - (aes ? (DW_LOCK_W + DW_ICON_GAP) : 0)), strlen(mpA), strlen(sp + 1));
			strcpy(mpB, mpA);
			layout(f4, mpB, aes, &x, &mt, &e);
			printf("F %%s|%%s|%%d|%%d\n", f4, mt, x, e);
			/* кандидати а, б, в(= б), г -- незалежна перевірка тією самою розкладкою */
			dwOffsetText(off, sizeof(off), rx, tx);
			dwFreqTrim(tr, sizeof(tr), rx);
			snprintf(cand[0], 24, "%%u.%%05u %%s", rx / 100000U, rx %% 100000U, off);
			snprintf(cand[1], 24, "%%s %%s", tr, off);
			snprintf(cand[2], 24, "%%s %%s", tr, off);
			snprintf(cand[3], 24, "%%s%%c", tr, off[0]);
			for (k = 0; k < 4; k++)
			{
				int ok;
				strcpy(mpB, mpA);
				layout(cand[k], mpB, aes, &x, &mt, &e);
				if (k == 3) ok = 1;
				else if (k == 2) ok = (strcmp(mt, sp + 1) == 0) && (e + DW_ICON_GAP <= x);
				else ok = (strcmp(mt, mpA) == 0) && (e + DW_ICON_GAP <= x);
				printf("C %%d|%%s|%%d\n", k, cand[k], ok);
			}
		}
	}
	return 0;
}
'''


def build(funcs):
    return HARNESS % {"DEFS": DEFS, "FUNCS": "\n".join(funcs[s] for s in SIGS), "BLOCK": LAYOUT_BLOCK}


def run(funcs, cases):
    """cases: (rx, tx, aes, power) -> список словників."""
    with tempfile.TemporaryDirectory() as d:
        c = os.path.join(d, "h.c")
        exe = os.path.join(d, "h")
        open(c, "w").write('#include "user_interface/uiFmtTrunc.h"   /* R122-AUDITFIX: dwFreqOffsetText викликає uiFmtKeepTail */\n' + build(funcs))
        r = subprocess.run(["gcc", "-O0", "-w", "-I", os.path.join(FW, "application", "include"), "-o", exe, c], capture_output=True, text=True)
        if r.returncode != 0:
            return None, r.stderr[:600]
        inp = "".join("%d %d %d %s\n" % t for t in cases)
        r = subprocess.run([exe], input=inp, capture_output=True, text=True, timeout=120)
    out = []
    cur = None
    for ln in r.stdout.splitlines():
        if ln.startswith("F "):
            f4, mt, x, e = ln[2:].split("|")
            cur = {"f4": f4, "mp": mt, "x": int(x), "end": int(e), "cand": []}
            out.append(cur)
        elif ln.startswith("C "):
            k, t, ok = ln[2:].split("|")
            cur["cand"].append((int(k), t, ok == "1"))
    return out, ""


M = 100000
LOCK, NOLOCK = 1, 0
TABLE = [
    # (rx, tx, aes, потужність, очікуваний f4, очікуваний блок режиму)
    (439 * M + 30000, 439 * M + 30000 - 760000, NOLOCK, "3W", "439.30000 -7.6", "DMR 3W"),            # а: як було (R96)
    (171 * M + 25500, 171 * M + 25500 - 468750, NOLOCK, "3W", "171.255 -4.6875", "DMR 3W"),          # б: нестандартний зсув (R2)
    (171 * M + 25500, 171 * M + 25500 - 468750, LOCK, "3W", "171.255 -4.6875", "3W"),                # в: із замком слово «DMR» відкидається
    (145 * M + 61250, 145 * M + 61250 + 60000, LOCK, "3W", "145.6125 +0.6", "DMR 3W"),                # б із замком, слово лишається
    (145 * M + 61250, 145 * M + 61250 + 60000, NOLOCK, "3W", "145.61250 +0.6", "DMR 3W"),            # а: без замка вміщується
    (430 * M, 430 * M + 1001250, NOLOCK, "3W", "430.000 +10.0125", "3W"),                             # в
    (430 * M, 430 * M + 1001250, LOCK, "750mW", "430.000+", "DMR 750mW"),                             # г: найгірший (ліва частина коротка -- слово лишається)
    (145 * M + 60000, 145 * M, LOCK, "750mW", "145.600 -0.6", "750mW"),                               # в: потужність і замок
]
cases = [t[:4] for t in TABLE]
got, err = run(FUNCS, cases)
check(got is not None, "Р0: harness не зібрався: %s" % err)
if got is not None:
    check(len(got) == len(TABLE), "Р0: результатів %d, очікується %d" % (len(got), len(TABLE)))
    for t, g in zip(TABLE, got):
        check(g["f4"] == t[4], "Р1: rx=%d tx=%d lock=%d %s -> %r, очікується %r" % (t[0], t[1], t[2], t[3], g["f4"], t[4]))
        check(g["mp"] == t[5], "Р2: rx=%d lock=%d %s -> блок режиму %r, очікується %r" % (t[0], t[2], t[3], g["mp"], t[5]))

# перебір
random.seed(116)
POW = ["1W", "3W", "5W", "10W", "50mW", "250mW", "500mW", "750mW"]
sweep = []
for _ in range(2000):
    rx = random.randint(13000000, 47000000)
    rx -= rx % random.choice([1, 125, 250, 500])   # різні кроки сітки
    d = random.choice([625, 1250, 5000, 15000, 60000, 76000, 500000, 600000, 1000000, 1001250, 468750, random.randint(1, 3000000)])
    tx = rx + random.choice([-1, 1]) * d
    if tx > 0 and tx != rx:
        sweep.append((rx, tx, random.randint(0, 1), random.choice(POW)))
got2, err = run(FUNCS, sweep)
if got2 is None:
    check(False, "Р3: harness (перебір) не зібрався: %s" % err)
else:
    first_bad, ov_bad, tr_bad, full_bad, g_cnt, a_cnt = [], [], [], [], 0, 0
    for s, g in zip(sweep, got2):
        power = s[3]
        valid = [c for c in g["cand"] if c[2]]
        want = valid[0][1]
        if g["f4"] != want:
            first_bad.append((s, g["f4"], want))
        if not (g["end"] + 2 <= g["x"]):
            ov_bad.append((s, g["f4"], g["end"], g["x"]))
        if not g["mp"].endswith(power):
            tr_bad.append((s, g["mp"]))
        off_full = g["cand"][0][1].split(" ")[1]
        is_g = re.fullmatch(r"\d+\.\d+[+-]", g["f4"]) is not None
        if is_g:
            g_cnt += 1
        elif not g["f4"].endswith(" " + off_full):
            full_bad.append((s, g["f4"], off_full))
        if g["f4"] == g["cand"][0][1]:
            a_cnt += 1
    check(not first_bad, "Р3: вибрано не перший варіант, що вміщується: %s" % first_bad[:3])
    check(not ov_bad, "Р4: ліва частина і блок режиму перекриваються (або зазор < 2 px): %s" % ov_bad[:3])
    check(not tr_bad, "Р5: потужність обрізана: %s" % tr_bad[:3])
    check(not full_bad, "Р6: зсув не повний (не крок г): %s" % full_bad[:3])
    check(a_cnt > 100 and g_cnt > 0, "Р7: перебір охоплює і крок а (%d), і крок г (%d)" % (a_cnt, g_cnt))


# мутанти
def mutant(name, funcs):
    g, err = run(funcs, cases + sweep[:300])
    if g is None:
        check(False, "М: мутант «%s» не зібрався: %s" % (name, err))
        return
    # таблиця
    bad = any((x["f4"] != t[4] or x["mp"] != t[5]) for x, t in zip(g, TABLE))
    # перебір
    bad2 = False
    for s, x in zip(sweep[:300], g[len(TABLE):]):
        valid = [c for c in x["cand"] if c[2]]
        if x["f4"] != valid[0][1] or not (x["end"] + 2 <= x["x"]):
            bad2 = True
            break
    check(bad or bad2, "М: мутант «%s» НЕ піймано" % name)


def with_sub(sig, a, b):
    f = dict(FUNCS)
    assert f[sig].count(a) == 1, (sig, a)
    f[sig] = f[sig].replace(a, b)
    return f


SF = SIGS[3]
mutant("фіксований бюджет 14 символів", with_sub(SIGS[2], "return (minX <= (lim - (int)(mpChars * 6U)));", "return (chars <= 14U);"))
mutant("без кроку б (частота завжди з 5 знаками)", with_sub(SF, "dwFreqTrim(tr, sizeof(tr), rx);", 'snprintf(tr, sizeof(tr), "%u.%05u", (unsigned)(rx / 100000U), (unsigned)(rx % 100000U));'))
mutant("без кроку в (слово «DMR» не відкидається)", with_sub(SF, "if (dwL4Fits(strlen(out), lim, mpFull) || dwL4Fits(strlen(out), lim, mpNoWord))", "if (dwL4Fits(strlen(out), lim, mpFull))"))
mutant("зазор 6 px замість DW_ICON_GAP", with_sub(SIGS[2], "int minX = (DW_METER_X + (int)(chars * 6U) + DW_ICON_GAP);", "int minX = (DW_METER_X + (int)(chars * 6U) + 6);"))
# (прибрати зазор зовсім -- еквівалентний мутант: ширини кратні 6 px, а lim - DW_METER_X дає залишок 5, тож зазор 2 px сам рішення не міняє)

print("test_r116uifix: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
