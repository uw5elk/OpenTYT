#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r115ui.py -- R115-UI: переклади швидкого меню VFO, значок «Тон-відгук» «•))» у шапці, зсув числом у картці «Подвійного прийому».

1. Рядки languages/ukrainian.h (cp1251): vfoToNewChannel, dual_watch, vfo_freq_bind_mode -- нові тексти, довжина <= MaxLen 16; решта мов не змінена.
2. Значок: drawToneReplyIcon під TONE_REPLY_ENABLED; рядки -- 8 x 12, розмір і форма «•))»; в шапці більше не друкується TONEREPLY_HDR;
   інверсія під час тону (displayFillRect + колір фону).
3. Формат зсуву: СПРАВЖНЯ dwOffsetText з uiChannelMode.c збирається хостовим gcc; таблиця значень, перебір. Вибір довжини за шириною рядка (R116-UIFIX) -- test_r116uifix.py.
4. Мутанти: без округлення, перевернутий знак, без відрізання нулів -- кожен ловиться.
Що НЕ доводить: вигляд на екрані рації -- TESTING.md, блок FUI.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.normpath(os.path.join(HERE, ".."))
APP = os.path.join(FW, "application")
SRC = os.path.join(APP, "source", "user_interface")
LANG = os.path.join(APP, "include", "user_interface", "languages")
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)


def rd(p):
    return open(p, encoding="utf-8").read()


def func(text, sig):
    a = text.index(sig)
    b = text.index("\n}\n", a) + 3
    return text[a:b]


# ---------------------------------------------------------------- 1. рядки
raw = open(os.path.join(LANG, "ukrainian.h"), "rb").read()
try:
    raw.decode("utf-8")
    check(False, "С0: ukrainian.h -- валідний UTF-8 (має бути cp1251)")
except UnicodeDecodeError:
    check(True, "")
lang = raw.decode("cp1251")


def field(name):
    m = re.search(r"^\." + name + r"\s*=\s*\"([^\"]*)\"", lang, re.M)
    return m.group(1) if m else None


WANT = {
    "vfoToNewChannel": "VFO у новий кан.",
    "dual_watch": "Подв. прийом",
    "vfo_freq_bind_mode": "TX за RX",
}
for k, v in WANT.items():
    got = field(k)
    check(got == v, "С1: %s = %r, очікується %r" % (k, got, v))
    check(got is not None and len(got) <= 16, "С1: %s довше MaxLen 16" % k)

# інші мови (окрім ukrainian.h і tonereply_ua.h) не змінені відносно HEAD
try:
    out = subprocess.run(["git", "diff", "--name-only", "HEAD", "--", LANG], cwd=FW,
                         capture_output=True, text=True, timeout=60).stdout.split()
    others = [x for x in out if not x.endswith("ukrainian.h")]
    check(others == [], "С2: змінено інші мовні файли: %s" % others)
except Exception as e:  # git може бути недоступний у вилученому дереві
    print("УВАГА: git diff недоступний (%s) -- С2 пропущено" % e)

# ---------------------------------------------------------------- 2. значок
uu = rd(os.path.join(SRC, "uiUtilities.c"))
check("static void drawToneReplyIcon(int16_t cx, bool inverted)" in uu, "З1: drawToneReplyIcon є")
i0 = uu.index("static void drawToneReplyIcon(")
pre = uu[max(0, i0 - 900):i0]
check("#if defined(TONE_REPLY_ENABLED)" in pre, "З2: значок під #if defined(TONE_REPLY_ENABLED)")
body = func(uu, "static void drawToneReplyIcon(int16_t cx, bool inverted)")
rows = re.findall(r'"([.#]+)"', body)
check(len(rows) == 8, "З3: рядків значка %d, очікується 8" % len(rows))
check(all(len(r) == 12 for r in rows), "З4: ширина рядків значка != 12")
dots = sum(r.count("#") for r in rows)
check(0 < dots <= 32, "З5: пікселів у значку %d (очікується 1..32)" % dots)
# форма (R116-UIFIX, варіант А): точка 2x2 зліва (стовпчики 0-1), внутрішня дуга 2 px з проміжком від точки, зовнішня дуга; симетрія за вертикаллю
A = ["......##....", "...#....#...", "....#...##..", "##..##...##.", "##..##...##.", "....#...##..", "...#....#...", "......##...."]
check(rows == A, "З6: рядки значка = варіант А (R116): %s" % rows)
check(rows[3][0:2] == "##" and rows[4][0:2] == "##", "З7: точка (2x2) зліва")
check(rows == rows[::-1], "З8: значок дзеркальний за вертикаллю")
check("displayFillRect(" in body and "inverted" in body, "З9: інверсія (заливка) під час тону")
check("(inverted == false)" in body, "З10: колір пікселя залежить від inverted")
check("rows[TR_ICON_H]" in body and "static const char *const" in body, "З11: рядки -- const (флеш), не RAM")
hdr = uu[uu.index("drawToneReplyIcon((int16_t)(COLOR_CODE_X_CENTER"):]
check("toneReplyIsTransmitting()" in hdr.split("\n", 1)[0], "З12: виклик у шапці інвертується під час тону")
nocomment = "\n".join(re.sub(r"//.*$", "", l) for l in uu.splitlines())
check("TONEREPLY_HDR" not in nocomment, "З13: шапка більше не друкує TONEREPLY_HDR")

# ---------------------------------------------------------------- 3. зсув числом
ch = rd(os.path.join(SRC, "uiChannelMode.c"))
F_OFF = func(ch, "static void dwOffsetText(char *out, size_t sz, uint32_t rx, uint32_t tx)")

HARNESS = r'''
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
%(OFF)s
int main(void)
{
	char b[32];
	char line[64];
	while (fgets(line, sizeof(line), stdin))
	{
		unsigned rx, tx;
		if (sscanf(line, "%%u %%u", &rx, &tx) == 2)
		{
			dwOffsetText(b, sizeof(b), rx, tx);
			printf("%%s\n", b);
		}
	}
	return 0;
}
'''


def run_cases(off_src, cases):
    with tempfile.TemporaryDirectory() as d:
        c = os.path.join(d, "h.c")
        exe = os.path.join(d, "h")
        open(c, "w").write(HARNESS % {"OFF": off_src})
        r = subprocess.run(["gcc", "-O0", "-Wall", "-o", exe, c], capture_output=True, text=True)
        if r.returncode != 0:
            return None, r.stderr
        inp = "".join("%d %d\n" % (a, b) for a, b in cases)
        r = subprocess.run([exe], input=inp, capture_output=True, text=True, timeout=60)
        return r.stdout.splitlines(), ""


M = 100000  # 1 МГц в одиницях 10 Гц
R6 = 145 * M + 60000
TABLE = [
    # (rx, tx, очікуваний зсув)
    (R6, 145 * M, "-0.6"),
    (430 * M, 437 * M + 60000, "+7.6"),
    (R6, 135 * M + 60000, "-10"),
    (430 * M, 440 * M, "+10"),
    (R6, R6 + 1250, "+0.0125"),
    (R6 + 1250, R6, "-0.0125"),
    (R6, R6 - 15000, "-0.15"),
    (R6, R6 + 5000, "+0.05"),
    (R6, R6 + 625, "+0.0063"),
    (R6, R6 + 1000010, "+10.0001"),
    (R6, R6 - 59995, "-0.6"),            # 59995 -> 0.6000 (округлення вгору)
    (R6, R6 + 62500, "+0.625"),
    (R6, R6 - 468750, "-4.6875"),
]
cases = [(a, b) for a, b, _ in TABLE]
got, err = run_cases(F_OFF, cases)
check(got is not None, "Р0: harness не зібрався: %s" % err)
if got is not None:
    check(len(got) == len(TABLE), "Р0: рядків виводу %d, очікується %d" % (len(got), len(TABLE)))
    for (a, b, want), g in zip(TABLE, got):
        check(g == want, "Р1: rx=%d tx=%d -> %r, очікується %r" % (a, b, g, want))

# перебір: знак правильний, не більше 4 знаків після крапки
import random
random.seed(115)
sweep = []
for _ in range(2000):
    rx = random.randint(13000000, 47000000)
    tx = rx + random.choice([-1, 1]) * random.choice([625, 1250, 5000, 15000, 60000, 76000, 500000, 1000000, 1001250, random.randint(1, 3000000)])
    if tx > 0 and tx != rx:
        sweep.append((rx, tx))
got2, err = run_cases(F_OFF, sweep)
if got2 is None:
    check(False, "Р2: harness (перебір) не зібрався: %s" % err)
else:
    bad_sign = [(s_, g) for s_, g in zip(sweep, got2) if (g[0] != ("+" if s_[1] > s_[0] else "-"))]
    check(not bad_sign, "Р3: знак не збігається: %s" % bad_sign[:3])
    bad_fmt = [(s_, g) for s_, g in zip(sweep, got2) if re.fullmatch(r"[+-]\d+(\.\d{1,4})?", g) is None or g.endswith("0") and "." in g]
    check(not bad_fmt, "Р4: формат (до 4 знаків, без кінцевих нулів): %s" % bad_fmt[:3])


# мутанти
def mutant(name, off_src):
    g, err = run_cases(off_src, cases)
    if g is None:
        check(False, "М: мутант «%s» не зібрався: %s" % (name, err[:200]))
        return
    same = (len(g) == len(TABLE)) and all(x == t[2] for x, t in zip(g, TABLE))
    check(not same, "М: мутант «%s» НЕ піймано" % name)


mutant("без округлення", F_OFF.replace("((d + 5U) / 10U)", "(d / 10U)"))
mutant("перевернутий знак", F_OFF.replace("(tx > rx)", "(tx < rx)"))
mutant("без відрізання нулів", F_OFF.replace("(frac[i] == '0')", "(0)"))

print("test_r115ui: %d перевірок, %d провалів" % (N[0], len(FAILS)))
sys.exit(1 if FAILS else 0)
