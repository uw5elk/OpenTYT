#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""R143 (хост, без заліза): перед кожним записом налаштувань форка в custom-data створюється регіон з магією «OpenGD77»
(dmrAesEnsureCustomDataRegion), інакше codeplugSetOpenGD77CustomData() мовчки повертає false. Поведінку справжнього pos_cells.c перевіряє
tests/test_pos_cells_ui.c; тут -- ВИХІДНИЙ КОД: усі місця запису, плюс мутанти.
Запуск: python3 tools/test_r143region.py"""
import os
import re
import sys

FW = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(FW, "application", "source")
# Файл -> скільки записів мають виклик прямо перед собою.
GUARDED = {"functions/pos_cells.c": 1, "functions/tone_reply.c": 1, "functions/dual_channel.c": 2, "functions/callReplayPlayback.c": 1,
           "functions/roam_cfg.c": 2, "functions/dmr_ta_pos.c": 1, "user_interface/uiVFOMode.c": 1,
           "functions/parrot.c": 1, "functions/wiresx_rooms.c": 1}
# Решта файлів із записом (регіон готують інакше): не більше стількох викликів -- новий запис має потрапити сюди свідомо.
OTHER = {"crypto/dmr_aes_hook.c": 1,           # menuAESKeys.c готує регіон перед dmrAesStoreKey()
         "hardware/HX8353E_display.c": 1,      # стокові теми
         "functions/codeplug.c": 0,            # лише сама функція
         "functions/aprs_mode.c": 2,           # власна ensureCustomRegion()
         "functions/dmr_rctl_cfg.c": 4,        # menuRCTLConfig.c / usb_com.c
         "functions/dmr_sms.c": 3}             # «Надіслані» (блок уже є), store_save() і режим TX
CALL = re.compile(r"\bcodeplugSetOpenGD77CustomData\(")
ENSURE = "(void)dmrAesEnsureCustomDataRegion();"
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ: " + m)


def calls(text):
    """[(номер рядка, чи є виклик ensure попереднім рядком)] для викликів запису (не коментарі й не означення)."""
    out = []
    lines = text.split("\n")
    for i, l in enumerate(lines):
        s = l.lstrip()
        if CALL.search(l) and not s.startswith(("*", "/*", "//", "bool codeplugSet")):
            out.append((i + 1, i > 0 and (ENSURE in lines[i - 1] or "dmrAesEnsureCustomDataRegion();" in lines[i - 1])))
    return out


def main():
    seen = {}
    for dp, _, fs in os.walk(SRC):
        for f in fs:
            if f.endswith(".c"):
                rel = os.path.relpath(os.path.join(dp, f), SRC).replace(os.sep, "/")
                t = open(os.path.join(dp, f), encoding="utf-8", errors="replace").read()
                c = calls(t)
                if c:
                    seen[rel] = (c, t)
    for rel, n in GUARDED.items():
        c, t = seen.get(rel, ([], ""))
        check(len(c) == n and all(ok for _, ok in c), "%s: %d записів, перед кожним -- регіон: %r" % (rel, n, c))
        check('#include "crypto/dmr_aes_hook.h"' in t, "%s: заголовок підключено" % rel)
        mutant = "\n".join(l for l in t.split("\n") if "dmrAesEnsureCustomDataRegion();" not in l)
        check(not all(ok for _, ok in calls(mutant)), "мутант %s: без виклику ловиться" % rel)
    for rel in seen:
        check(rel in GUARDED or rel in OTHER, "новий файл із записом custom-data без рішення про регіон: %s" % rel)
        if rel in OTHER:
            check(len(seen[rel][0]) <= OTHER[rel], "%s: записів %d, очікувалось не більше %d" % (rel, len(seen[rel][0]), OTHER[rel]))
    tx = seen.get("functions/dmr_sms.c", ([], ""))[1]
    check(re.search(re.escape(ENSURE) + r"[^\n]*\n\s*codeplugSetOpenGD77CustomData\(CODEPLUG_CUSTOM_DATA_TYPE_SMS_TX_MODE", tx) is not None,
          "dmr_sms.c: регіон перед записом режиму TX SMS")

    if FAILS:
        print("test_r143region: ПРОВАЛІВ: %d (з %d перевірок)" % (len(FAILS), N[0]))
        return 1
    print("test_r143region: усе гаразд (%d перевірок)" % N[0])
    return 0


if __name__ == "__main__":
    sys.exit(main())
