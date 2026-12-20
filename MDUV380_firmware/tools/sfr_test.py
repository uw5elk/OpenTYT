#!/usr/bin/env python3
"""
sfr_test.py -- SFR-TEST (етапи 1-3 і прототип П1): проби у вільному слоті під час DMO-прийому й лічильники (USB CPS, опкод 0xB8).

Працює лише з тестовою збіркою `make SFR_TEST=1` прототипу П1 (формат відповіді v5). Звичайна прошивка відповість "-".
ЛИШЕ СТЕНД: антена рації B -- еквівалент навантаження, потужність каналу 50 мВт (вище 250 мВт рація проби з
випромінюванням пропускає сама).

Проби (--probe), робляться у вільному слоті між прийомними:
    none     нічого, лише лічильники прийому
    tx       як в етапі 0: HR-C6000 передає пакет, AT1846S і PA вмикаються, потім повернення в прийом
    c6k      HR-C6000 передає, а радіочастину (AT1846S, PA, LNA) не чіпаємо взагалі
    rfdry    HR-C6000 не передає; AT1846S перестроюється на передачу, але PA не вмикається, далі повернення
    carrier  HR-C6000 не передає; повне вмикання передавача з PA (несуча 30 мс), далі повернення
    restore  без передачі: на початку прийомного слота повне повернення в прийом (trxActivateRx)
    setdmr   без передачі: лише HRC6000SetDMR() на початку прийомного слота
    retune   без передачі: лише перестройка AT1846S на частоту прийому на початку прийомного слота
  етап 2:
    rxcycle  без передачі: лише «приймач AT1846S вимк. -> увімк.» (регістр 0x30) на початку прийомного слота
    freqregs без передачі: лише запис регістрів частоти AT1846S тим самим значенням
    fastdry  легке перемикання AT1846S на передачу й назад (без вимк./увімк. приймача), PA вимкнено
    fasttx   справжній пакет HR-C6000 з PA, але з легким перемиканням -- кандидат для ретранслятора
  етап 3 (дві рації, обидві з цією прошивкою):
    sfrtx    рація Б: у звичайному виклику між пакетами повертається на частоту прийому з увімкненим LNA, як
             ретранслятор; --alt -- лише в кожному другому виклику (1-й звичайний, 2-й з перемиканням, ...)
    rxparity рація А: лише ділить прийняті виклики на групи за парністю (1-й, 3-й ... / 2-й, 4-й ...)
  прототип П1 (три пристрої: А говорить, Б повторює, В слухає):
    repeat   рація Б: кожен прийнятий пакет DMO-виклику передає ще раз у вільному слоті на тій самій частоті;
             --copy -- ще й переписувати прийняті AMBE/LC на сторінки передачі HR-C6000;
             --mark (П1б) -- повторювати з груповим TG 99 замість справжнього: приймач, що показує TG 99, чує саме Б;
             --retune (П1в) -- повне перелаштування AT1846S (прийом вимк., частота, прийом увімк.) перед кожним
             пакетом повтору й після нього; стан показує ЦАП потужності й частоти передачі/прийому;
             --txcc N (П1г) -- пакети повтору з CC N (0..15): приймач В з CC N чує лише Б, навіть на одній частоті з А;
             --copy у П1г пише звук перед своїм пакетом (затримка на пакет); --copynow -- як у П1в, одразу по прийому;
             --ccearly -- ставити CC повтору раніше, разом із замовленням передачі

Опції: --every N (проба в кожному N-му вільному слоті; 2 = чергування, порівняння всередині одного прогону),
       --lean (швидке повернення), --hwend (tx: вимикати PA по кінцю пакета HR-C6000), --early (restore/setdmr/retune
       робити на 30 мс раніше, на початку вільного слота), --nofreq (fastdry/fasttx: не міняти частоту на +3 кГц),
       --keeplna (fastdry: не вимикати LNA), --alt (sfrtx: лише кожен другий виклик), --copy (repeat).

    python sfr_test.py                          # стан і лічильники
    python sfr_test.py --reset --probe c6k --every 2
    python sfr_test.py --probe off              # вимкнути
    python sfr_test.py --plan --csv stage3.csv  # покроковий план етапу 3 з двома раціями
    python sfr_test.py --proto --csv proto1.csv # покроковий план прототипу П1 (кабель лише на рації Б)
    python sfr_test.py --compat --csv compat.csv # етап 2: сумісність, кілька приймачів В одночасно
    python sfr_test.py --compat --mark --from 2 --csv mark.csv  # П1б: повтор з TG 99 -- доказ, що В чує Б
    python sfr_test.py --reset --probe repeat --mark --retune --minutes 30  # П1в: Б з повним перелаштуванням
    python sfr_test.py --reset --probe repeat --mark --copy --txcc 2 --minutes 30  # П1г: одна частота, повтор з CC 2
    python sfr_test.py --selftest               # перевірка без рації

Запит: 'C', 0xB8, прапорці (біт0 скинути, біт1 задати режим, біт2 увімк.), проба, хвилин, N, опції.
Відповідь: 'C', len_hi, len_lo, ver=7, on, probe, opts, everyN, 0, хвилин u16 LE, полів u16 LE, поля uint32 LE
(порядок -- sfrTestCounters_t у application/include/functions/sfr_test.h).
"""
import os
import struct
import sys
import time

APP_VID, APP_PID = 0x1FC9, 0x0094
OPCODE = 0xB8
HDR = 10
FORMAT_VERSION = 7

PROBES = ["none", "tx", "c6k", "rfdry", "carrier", "restore", "setdmr", "retune", "rxcycle", "freqregs", "fastdry", "fasttx",
          "sfrtx", "rxparity", "repeat"]
OPT_LEAN, OPT_HWEND, OPT_EARLY, OPT_NOFREQ, OPT_KEEPLNA, OPT_ALT, OPT_COPY, OPT_MARK = 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80
OPT_RETUNE = OPT_LEAN  # для repeat той самий біт означає повне перелаштування AT1846S (П1в)
OPT_COPYNOW = OPT_HWEND  # repeat (П1г): писати звук одразу по прийому, як у П1в
OPT_CCEARLY = OPT_EARLY  # repeat (П1г): CC повтору ставити разом із замовленням передачі
MARK_TG = 99

TOP_FIELDS = [
    "calls", "callMs", "missedBySeq", "missedByTime",
    "actRequested", "actStarted", "actEndedAtTs", "actEndedHw", "actWatchdog", "skipPower", "skipNotReady",
    "restoreUsSum", "restoreUsMax", "restoreCount",
    "txIsrDelayUsSum", "txIsrDelayUsMax", "txIsrCount", "activateUsSum", "activateUsMax",
    "riseCount", "riseMissing", "riseUsMin", "riseUsMax", "riseUsSum", "riseShort", "riseMid", "riseLong", "riseOver",
    "riseToTsUsSum", "riseToTsCount",
]
GROUP_FIELDS = [
    "rxSlots", "bursts", "frames", "errC0", "errC1", "errF0", "errF1", "errF2", "zero", "bad",
    "rxDelayUsSum", "rxDelayUsMin", "rxDelayUsMax", "rxDelayCount",
]
TX_FIELDS = [
    "txCalls0", "txCalls1", "txBursts0", "txBursts1",
    "swapRxCount", "swapRxUsSum", "swapRxUsMax", "swapTxCount", "swapTxUsSum", "swapTxUsMax",
]
RPT_FIELDS = [
    "rptCalls", "rptHeaders", "rptVoice", "rptTerm", "rptStale", "rptStopLost", "rptCopied", "rptLcCopied",
    "rptRetuneTx", "rptRetuneRx", "rptDac", "rptTxFreq", "rptRxFreq", "rptCcTx", "rptAmbeQueued",
]
FIELDS = TOP_FIELDS + ["g0_" + f for f in GROUP_FIELDS] + ["g1_" + f for f in GROUP_FIELDS] + TX_FIELDS + RPT_FIELDS
NONE_U32 = 0xFFFFFFFF


def decode(body):
    """Тіло відповіді (після 'C', len_hi, len_lo) -> (стан dict, лічильники dict)."""
    if len(body) < HDR:
        raise ValueError("відповідь коротша за заголовок (%d Б)" % len(body))
    ver, on, probe, opts, every, txcc, minutes, nf = struct.unpack_from("<BBBBBBHH", body, 0)
    if ver != FORMAT_VERSION:
        raise ValueError("версія формату %d, а цей скрипт для %d (прототип П1г). Інша прошивка? Візьми sfr_test.py з тієї ж теки, що й прошивку."
                         % (ver, FORMAT_VERSION))
    if len(body) < HDR + nf * 4:
        raise ValueError("обірвана відповідь: %d полів потребують %d Б, є %d" % (nf, HDR + nf * 4, len(body)))
    vals = struct.unpack_from("<%dI" % nf, body, HDR)
    c = {}
    for i, v in enumerate(vals):
        c[FIELDS[i] if i < len(FIELDS) else "f%d" % i] = v
    for name in FIELDS:
        c.setdefault(name, 0)
    st = dict(on=bool(on), probe=probe, opts=opts, every=every, minutes=minutes, txcc=(txcc - 1) if txcc else None)
    return st, c


def probe_name(p):
    return PROBES[p] if 0 <= p < len(PROBES) else "?%d" % p


def opts_text(o, probe=None):
    t = []
    rep = probe == PROBES.index("repeat")
    if o & OPT_LEAN:
        t.append("retune" if rep else "lean")
    if o & OPT_HWEND:
        t.append("copynow" if rep else "hwend")
    if o & OPT_EARLY:
        t.append("ccearly" if rep else "early")
    if o & OPT_NOFREQ:
        t.append("nofreq")
    if o & OPT_KEEPLNA:
        t.append("keeplna")
    if o & OPT_ALT:
        t.append("alt")
    if o & OPT_COPY:
        t.append("copy")
    if o & OPT_MARK:
        t.append("mark")
    return "+".join(t)


def pct(a, b):
    return "%.1f%%" % (100.0 * a / b) if b else "-"


def ratio(a, b, fmt="%.2f"):
    return fmt % (float(a) / b) if b else "-"


def group(c, i):
    return {f: c["g%d_%s" % (i, f)] for f in GROUP_FIELDS}


def gstats(g):
    lost = max(g["rxSlots"] - g["bursts"], 0)
    return dict(
        slots=g["rxSlots"], bursts=g["bursts"], lost=lost,
        lostPct=(100.0 * lost / g["rxSlots"]) if g["rxSlots"] else None,
        badPct=(100.0 * g["bad"] / g["frames"]) if g["frames"] else None,
        errPerFrame=(float(g["errC0"] + g["errC1"]) / g["frames"]) if g["frames"] else None,
        f0=(float(g["errF0"]) / g["bursts"]) if g["bursts"] else None,
        f1=(float(g["errF1"]) / g["bursts"]) if g["bursts"] else None,
        f2=(float(g["errF2"]) / g["bursts"]) if g["bursts"] else None,
        zeroPct=(100.0 * g["zero"] / g["frames"]) if g["frames"] else None,
        delayAvg=(g["rxDelayUsSum"] // g["rxDelayCount"]) if g["rxDelayCount"] else None,
        delayMin=g["rxDelayUsMin"] if g["rxDelayCount"] else None,
        delayMax=g["rxDelayUsMax"] if g["rxDelayCount"] else None,
    )


def fmt(v, f="%.1f"):
    return "-" if v is None else (f % v)


def render_group(title, g):
    s = gstats(g)
    return [
        title,
        "  прийомних слотів: %d, прийнято пакетів: %d, втрачено: %d (%s)" % (
            s["slots"], s["bursts"], s["lost"], fmt(s["lostPct"], "%.1f%%")),
        "  кадрів AMBE: %d, зіпсованих: %d (%s), без жодної помилки: %s" % (
            g["frames"], g["bad"], fmt(s["badPct"], "%.1f%%"), fmt(s["zeroPct"], "%.0f%%")),
        "  помилок на кадр: %s; на пакет за місцем кадру: початок %s, середина %s, кінець %s" % (
            fmt(s["errPerFrame"], "%.2f"), fmt(s["f0"], "%.2f"), fmt(s["f1"], "%.2f"), fmt(s["f2"], "%.2f")),
        "  від початку слота до прийнятого пакета: середнє %s мкс (від %s до %s)" % (
            fmt(s["delayAvg"], "%d"), fmt(s["delayMin"], "%d"), fmt(s["delayMax"], "%d")),
    ]


def tx_line(c):
    return ("Передача (рація Б): викликів звичайних %d, з перемиканням %d; пакетів %d / %d; "
            "повернень у прийом %d (сер. %s мкс, макс. %d), на передачу %d (сер. %s мкс, макс. %d)") % (
        c["txCalls0"], c["txCalls1"], c["txBursts0"], c["txBursts1"],
        c["swapRxCount"], ratio(c["swapRxUsSum"], c["swapRxCount"], "%d"), c["swapRxUsMax"],
        c["swapTxCount"], ratio(c["swapTxUsSum"], c["swapTxCount"], "%d"), c["swapTxUsMax"])


def rpt_line(c):
    return ("Повтор (рація Б): викликів %d; замовлено заголовків %d, голосових %d (з них без нового прийнятого %d), "
            "термінаторів %d; передач почалось %d з %d; зупинено через тишу %d; записано AMBE %d, LC %d") % (
        c["rptCalls"], c["rptHeaders"], c["rptVoice"], c["rptStale"], c["rptTerm"], c["actStarted"], c["actRequested"],
        c["rptStopLost"], c["rptCopied"], c["rptLcCopied"]) + (
        "\nП1в: повних перелаштувань на передачу %d, назад на прийом %d; ЦАП потужності %d; передача %s МГц, прийом %s МГц" % (
        c["rptRetuneTx"], c["rptRetuneRx"], c["rptDac"], mhz(c["rptTxFreq"]), mhz(c["rptRxFreq"])) +
        "\nП1г: пакетів з окремим CC %d; звук записано перед передачею %d" % (c["rptCcTx"], c["rptAmbeQueued"]))


def mhz(f):
    return "%.4f" % (f / 100000.0) if f else "-"


def render(st, c):
    o = opts_text(st["opts"], st["probe"])
    lines = [
        "Проба: %s%s, кожен %d-й вільний слот; %s" % (
            probe_name(st["probe"]), ((" (" + o + ")") if o else "") + (", CC повтору %d" % st["txcc"] if st.get("txcc") is not None else ""), st["every"] or 1,
            ("УВІМКНЕНО, ще %d хв" % st["minutes"]) if st["on"] else "вимкнено"),
        "Викликів: %d, тривалість %.1f с; пропуски за номером A..F: %d, за часом: %d" % (
            c["calls"], c["callMs"] / 1000.0, c["missedBySeq"], c["missedByTime"]),
        "",
    ]
    if st["probe"] == PROBES.index("rxparity"):
        lines += render_group("Виклики 1-й, 3-й, 5-й ... (з --alt на Б -- звичайні)", group(c, 0))
        lines.append("")
        lines += render_group("Виклики 2-й, 4-й, 6-й ... (з --alt на Б -- з перемиканням)", group(c, 1))
    else:
        lines += render_group("Слоти без проби перед ними", group(c, 0))
        lines.append("")
        lines += render_group("Слоти одразу після проби", group(c, 1))
    if c["txCalls0"] or c["txCalls1"] or st["probe"] == PROBES.index("sfrtx"):
        lines += ["", tx_line(c)]
    if c["rptCalls"] or st["probe"] == PROBES.index("repeat"):
        lines += ["", rpt_line(c)]
    lines += [
        "",
        "Проба: заплановано %d, почалось %d; вимкнено таймслотом %d, кінцем пакета %d, аварійним таймером %d" % (
            c["actRequested"], c["actStarted"], c["actEndedAtTs"], c["actEndedHw"], c["actWatchdog"]),
        "  пропущено: потужність > 250 мВт: %d, попередня ще йшла: %d" % (c["skipPower"], c["skipNotReady"]),
    ]
    if c["restoreCount"]:
        lines.append("  повернення в прийом / дія проби: середнє %d мкс, найдовше %d мкс" % (
            c["restoreUsSum"] // c["restoreCount"], c["restoreUsMax"]))
    if c["txIsrCount"]:
        lines.append("  від початку вільного слота до RF_TX / вмикання: середнє %d мкс (макс. %d); вмикання передавача %d мкс (макс. %d)" % (
            c["txIsrDelayUsSum"] // c["txIsrCount"], c["txIsrDelayUsMax"],
            c["activateUsSum"] // c["txIsrCount"], c["activateUsMax"]))
    if c["riseCount"] or c["riseMissing"]:
        lines.append("  RF_TX: задніх фронтів %d, без заднього фронту %d; низький рівень %s..%s мкс, середнє %s" % (
            c["riseCount"], c["riseMissing"],
            fmt(c["riseUsMin"] if c["riseCount"] else None, "%d"), fmt(c["riseUsMax"] if c["riseCount"] else None, "%d"),
            fmt((c["riseUsSum"] // c["riseCount"]) if c["riseCount"] else None, "%d")))
        lines.append("    < 1 мс: %d, 1-20 мс: %d, 20-29 мс: %d, >= 29 мс: %d" % (
            c["riseShort"], c["riseMid"], c["riseLong"], c["riseOver"]))
        if c["riseToTsCount"]:
            lines.append("    від кінця пакета HR-C6000 до прийомного слота: середнє %d мкс" % (c["riseToTsUsSum"] // c["riseToTsCount"]))
    if c["actRequested"] and not c["actStarted"]:
        lines.append("")
        lines.append("УВАГА: пробу планували, але жодна не почалась.")
    if c["skipPower"]:
        lines.append("")
        lines.append("УВАГА: потужність каналу вища за 250 мВт -- проби з передачею пропускались. Постав 50 мВт.")
    return "\n".join(lines)


CSV_EXTRA = ["g0_lostPct", "g0_badPct", "g0_errPerFrame", "g1_lostPct", "g1_badPct", "g1_errPerFrame"]


def to_csv_row(st, c, label):
    cols = ["time", "label", "on", "probe", "opts", "every", "txcc"] + FIELDS + CSV_EXTRA
    s0, s1 = gstats(group(c, 0)), gstats(group(c, 1))
    extra = [s0["lostPct"], s0["badPct"], s0["errPerFrame"], s1["lostPct"], s1["badPct"], s1["errPerFrame"]]
    vals = [time.strftime("%Y-%m-%d %H:%M:%S"), label, int(st["on"]), probe_name(st["probe"]), opts_text(st["opts"], st["probe"]), st["every"], "" if st.get("txcc") is None else st["txcc"]] + \
        [c[f] for f in FIELDS] + ["" if v is None else ("%.3f" % v) for v in extra]
    return ",".join(cols), ",".join(str(v).replace(",", ";") for v in vals)


def append_csv(path, st, c, label):
    hdr, row = to_csv_row(st, c, label)
    new = not os.path.exists(path)
    with open(path, "a", encoding="utf-8") as fh:
        if new:
            fh.write(hdr + "\n")
        fh.write(row + "\n")


def find_ports():
    from serial.tools import list_ports
    return [p.device for p in list_ports.comports() if p.vid == APP_VID and p.pid == APP_PID]


def read_exact(ser, n, timeout=2.0):
    out = b""
    t0 = time.time()
    while len(out) < n and (time.time() - t0) < timeout:
        out += ser.read(n - len(out))
    return out


def build_request(flags, probe=0, minutes=0, every=1, opts=0, txcc=None):
    return bytes([ord("C"), OPCODE, flags, probe, minutes, every, opts, 0 if txcc is None else txcc + 1])


def request(ser, flags, probe=0, minutes=0, every=1, opts=0, txcc=None):
    ser.reset_input_buffer()
    ser.write(build_request(flags, probe, minutes, every, opts, txcc))
    ser.flush()
    first = read_exact(ser, 1)
    if not first:
        raise RuntimeError("рація не відповідає (кабель? порт зайнятий CPS?)")
    if first == b"-":
        raise RuntimeError("рація не знає опкоду 0xB8 -- потрібна тестова збірка SFR_TEST=1")
    if first != b"C":
        raise RuntimeError("несподівана відповідь: %s" % (first + ser.read(64)).hex())
    ln = read_exact(ser, 2)
    if len(ln) < 2:
        raise RuntimeError("обірвана відповідь (довжина)")
    n = (ln[0] << 8) | ln[1]
    body = read_exact(ser, n)
    if len(body) < n:
        raise RuntimeError("обірвана відповідь: очікувалось %d Б, прийшло %d" % (n, len(body)))
    return body


def parse_args(argv):
    a = dict(reset=False, probe=None, every=1, opts=0, minutes=0, csv=None, label="", selftest=False, txcc=None,
             plan=False, proto=False, compat=False, start=1, calls=8, seconds=20)
    i = 1
    while i < len(argv):
        k = argv[i]
        if k == "--reset":
            a["reset"] = True
        elif k == "--lean":
            a["opts"] |= OPT_LEAN
        elif k == "--hwend":
            a["opts"] |= OPT_HWEND
        elif k == "--early":
            a["opts"] |= OPT_EARLY
        elif k == "--nofreq":
            a["opts"] |= OPT_NOFREQ
        elif k == "--keeplna":
            a["opts"] |= OPT_KEEPLNA
        elif k == "--alt":
            a["opts"] |= OPT_ALT
        elif k == "--copy":
            a["opts"] |= OPT_COPY
        elif k == "--mark":
            a["opts"] |= OPT_MARK
        elif k == "--retune":
            a["opts"] |= OPT_RETUNE
        elif k == "--copynow":
            a["opts"] |= OPT_COPYNOW | OPT_COPY
        elif k == "--ccearly":
            a["opts"] |= OPT_CCEARLY
        elif k == "--proto":
            a["proto"] = True
        elif k == "--compat":
            a["compat"] = True
        elif k == "--selftest":
            a["selftest"] = True
        elif k == "--plan":
            a["plan"] = True
        elif k in ("--probe", "--every", "--minutes", "--csv", "--label", "--from", "--calls", "--seconds", "--txcc") and i + 1 < len(argv):
            v = argv[i + 1]
            i += 1
            if k == "--probe":
                if v == "off":
                    a["probe"] = -1
                elif v in PROBES:
                    a["probe"] = PROBES.index(v)
                else:
                    raise ValueError("--probe: одне з %s або off" % ", ".join(PROBES))
            elif k == "--every":
                a["every"] = int(v)
                if not 1 <= a["every"] <= 8:
                    raise ValueError("--every: від 1 до 8")
            elif k == "--minutes":
                a["minutes"] = int(v)
                if not 1 <= a["minutes"] <= 60:
                    raise ValueError("--minutes: від 1 до 60")
            elif k == "--csv":
                a["csv"] = v
            elif k == "--txcc":
                a["txcc"] = int(v)
                if not 0 <= a["txcc"] <= 15:
                    raise ValueError("--txcc: від 0 до 15")
            elif k == "--label":
                a["label"] = v
            elif k == "--from":
                a["start"] = int(v)
            elif k == "--calls":
                a["calls"] = int(v)
            else:
                a["seconds"] = int(v)
        else:
            raise ValueError("невідомий ключ: %s" % k)
        i += 1
    return a


def flags_for(a):
    f = 0x01 if a["reset"] else 0
    if a["probe"] is not None:
        f |= 0x02
        if a["probe"] >= 0:
            f |= 0x04
    return f


# План етапу 3: (мітка, опції рації Б, пояснення). Рація А -- rxparity, рація Б -- sfrtx з --alt:
# непарні виклики Б звичайні, парні -- з перемиканням між пакетами. Порівняння всередині одного прогону.
PLAN = [
    ("1-sfr", OPT_ALT, "між пакетами Б повертається на частоту прийому й вмикає LNA, як ретранслятор"),
    ("2-sfr-nofreq", OPT_ALT | OPT_NOFREQ, "те саме, але частоту не міняє (лише LNA і ЦАП)"),
]


def one_line(label, c):
    s0, s1 = gstats(group(c, 0)), gstats(group(c, 1))
    return "%-14s | звичайні: втрати %6s, зіпс. %6s, помил./кадр %5s | з перемиканням: втрати %6s, зіпс. %6s, помил./кадр %5s, поч./сер./кін. %s/%s/%s" % (
        label, fmt(s0["lostPct"], "%.1f%%"), fmt(s0["badPct"], "%.1f%%"), fmt(s0["errPerFrame"], "%.2f"),
        fmt(s1["lostPct"], "%.1f%%"), fmt(s1["badPct"], "%.1f%%"), fmt(s1["errPerFrame"], "%.2f"),
        fmt(s1["f0"], "%.1f"), fmt(s1["f1"], "%.1f"), fmt(s1["f2"], "%.1f"))


def connect(name, serial_mod, finder=None):
    """Чекає, поки під'єднають рівно одну рацію, і відкриває її порт."""
    finder = finder or find_ports
    input("\n>>> Під'єднай кабель до рації %s (лише до неї) і натисни Enter... " % name)
    while True:
        ports = finder()
        if len(ports) == 1:
            return serial_mod.Serial(ports[0], 115200, timeout=0.5)
        if not ports:
            input("Рацію не знайдено (USB 1FC9:0094). Перевір кабель, закрий CPS і натисни Enter... ")
        else:
            input("Під'єднано %d рації. Залиш кабель лише на рації %s і натисни Enter... " % (len(ports), name))


def run_plan(a, serial_mod, finder=None):
    csv = a["csv"] or "stage3.csv"
    n = a["calls"]
    plan = PLAN[a["start"] - 1:]
    print("План етапу 3: %d прогони. Обидві рації з цією прошивкою, канал DMO той самий, Б -- 50 мВт на еквіваленті." % len(plan))
    print("На кожному прогоні: налаштувати Б, налаштувати А, %d викликів з Б по ~%d с, прочитати А, прочитати Б." % (n, a["seconds"]))
    print("Один кабель: скрипт сам скаже, коли перекинути його на іншу рацію. Результати -- у %s." % csv)
    results = []
    ser = connect("Б", serial_mod, finder)
    try:
        for k, (label, opts, why) in enumerate(plan):
            idx = a["start"] + k
            print("\n=== Прогін %d: %s -- %s" % (idx, label, why))
            st, c = decode(request(ser, 0x01 | 0x02 | 0x04, PROBES.index("sfrtx"), 30, 1, opts))
            if st["probe"] != PROBES.index("sfrtx") or not st["on"]:
                raise RuntimeError("рація Б не прийняла режим sfrtx")
            print("Б налаштовано (%s). Поки що НЕ натискай PTT." % opts_text(opts))
            ser.close()
            ser = connect("А", serial_mod, finder)
            st, c = decode(request(ser, 0x01 | 0x02 | 0x04, PROBES.index("rxparity"), 30, 1, 0))
            input("А готова. Зроби %d викликів з рації Б по ~%d с, паузи між ними 3-5 с. "
                  "Кабель лишай на А. Потім натисни Enter... " % (n, a["seconds"]))
            st, ca = decode(request(ser, 0))
            append_csv(csv, st, ca, label + "-A")
            print(one_line(label, ca))
            if ca["calls"] != n:
                print("УВАГА: А прийняла %d викликів замість %d -- групи могли зсунутись. Повтори прогін: --plan --from %d" % (ca["calls"], n, idx))
            if k == len(plan) - 1:
                request(ser, 0x02)   # А: вимкнути тестовий режим
            ser.close()
            ser = connect("Б", serial_mod, finder)
            st, cb = decode(request(ser, 0))
            append_csv(csv, st, cb, label + "-B")
            print(tx_line(cb))
            if (cb["txCalls0"] + cb["txCalls1"]) != ca["calls"]:
                print("УВАГА: Б передала %d викликів, А прийняла %d." % (cb["txCalls0"] + cb["txCalls1"], ca["calls"]))
            if cb["txCalls1"] and not cb["swapRxCount"]:
                print("УВАГА: виклики з перемиканням були, але перемикань не зафіксовано.")
            results.append((label, ca, cb))
        request(ser, 0x02)   # Б: вимкнути тестовий режим
    except KeyboardInterrupt:
        try:
            request(ser, 0x02)
        except Exception:
            pass
        print("\nПерервано. Тестовий режим на під'єднаній рації вимкнено; на іншій він вимкнеться сам за 30 хв або після вимкнення рації.")
        return
    finally:
        ser.close()
    print("\nГотово, тестовий режим вимкнено на обох раціях. Підсумок:")
    for label, ca, cb in results:
        print(one_line(label, ca))
        print("               " + tx_line(cb))
    print("\nНадішли файл %s." % csv)


# План прототипу П1: (мітка, опції рації Б, пояснення). Кабель увесь час лише на Б.
PROTO = [
    ("1-repeat", 0, "Б повторює, вміст -- те, що HR-C6000 тримає після прийому. А, Б і В поруч"),
    ("2-repeat-copy", OPT_COPY, "те саме, але Б ще й переписує прийняті AMBE і LC на сторінки передачі. А, Б і В поруч"),
    ("3-repeat-far", None, "кращий із прогонів 1-2, але А далеко (інша кімната, еквівалент), В поруч із Б"),
]
VERDICTS = {"1": "чисто", "2": "хрипить або обривається", "3": "двоїться або луна", "4": "повтору не чути"}


def ask_verdict():
    print("Як звучали виклики на приймачі В?")
    for k in sorted(VERDICTS):
        print("  %s -- %s" % (k, VERDICTS[k]))
    v = input("Цифра або кілька слів: ").strip()
    v = VERDICTS.get(v, v)
    return v.replace(",", ";").replace("\n", " ")[:60]


def run_proto(a, serial_mod, finder=None):
    csv = a["csv"] or "proto1.csv"
    n = a["calls"]
    plan = PROTO[a["start"] - 1:]
    print("Прототип П1: %d прогони. Б -- з цією прошивкою, 50 мВт, еквівалент навантаження; А і В -- той самий DMO-канал." % len(plan))
    print("А говорить (%d викликів по ~%d с на прогін), Б повторює, В слухає. Кабель увесь час на Б. Результати -- у %s." % (
        n, a["seconds"], csv))
    print("Рацію Б не вимикай до кінця плану: налаштування тесту живе лише в її пам'яті.")
    ser = connect("Б", serial_mod, finder)
    try:
        for k, (label, opts, why) in enumerate(plan):
            idx = a["start"] + k
            if opts is None:
                b = input("Котрий прогін звучав на В краще, 1 чи 2? [1] ").strip()
                opts = PROTO[1][1] if b == "2" else PROTO[0][1]
                label = label + ("-copy" if opts & OPT_COPY else "")
                input("Віднеси рацію А далеко (інша кімната, антена -- еквівалент), В лиши поруч із Б. Потім Enter... ")
            print("\n=== Прогін %d: %s -- %s" % (idx, label, why))
            st, c = decode(request(ser, 0x01 | 0x02 | 0x04, PROBES.index("repeat"), 30, 1, opts))
            if st["probe"] != PROBES.index("repeat") or not st["on"]:
                raise RuntimeError("рація Б не прийняла режим repeat")
            input("Б готова. Зроби %d викликів з А по ~%d с, паузи 3-5 с; слухай на В. Потім натисни Enter... " % (n, a["seconds"]))
            st, c = decode(request(ser, 0))
            note = ask_verdict()
            append_csv(csv, st, c, "%s|%s" % (label, note))
            print(rpt_line(c))
            s0 = gstats(group(c, 0))
            print("Прийом на Б: пакетів %d, зіпсованих кадрів %s, помилок на кадр %s" % (
                c["g0_bursts"], fmt(s0["badPct"], "%.1f%%"), fmt(s0["errPerFrame"], "%.2f")))
            if c["rptCalls"] == 0:
                print("УВАГА: Б не почала повторювати жодного виклику. Той самий канал і CC на А і Б? Канал DMO, не Hotspot?")
            if c["skipPower"]:
                print("УВАГА: потужність Б вища за 250 мВт -- повтор пропускався. Постав 50 мВт і повтори прогін: --proto --from %d" % idx)
            if c["actRequested"] and not c["actStarted"]:
                print("УВАГА: передачу замовляли, але жодна не почалась.")
        request(ser, 0x02)   # Б: вимкнути тестовий режим
    except KeyboardInterrupt:
        try:
            request(ser, 0x02)
        except Exception:
            pass
        print("\nПерервано. Повтор на Б вимкнено.")
        return
    finally:
        ser.close()
    print("\nГотово, повтор на Б вимкнено. Надішли файл %s." % csv)


# Етап 2, сумісність: (мітка, повтор увімк., де стоїть А). Приймачів В може бути кілька одночасно.
COMPAT = [
    ("1-far-off", False, "А далеко, повтор ВИМКНЕНО -- контроль: чи В чує А сама"),
    ("2-far-on", True, "А далеко, повтор увімкнено -- чи В чує через Б"),
    ("3-near-on", True, "А, Б і В поруч, повтор увімкнено -- В чує обидва потоки, А і Б"),
]
COMPAT_VERDICTS = {"1": "чисто", "2": "обриви або хрип", "3": "двоїться або луна", "4": "не чути", "5": "канал зайнятий або дивний екран"}


def ask_compat_verdicts(listeners):
    print("Як було на кожному приймачі В?")
    for k in sorted(COMPAT_VERDICTS):
        print("  %s -- %s" % (k, COMPAT_VERDICTS[k]))
    out = []
    for name in listeners:
        v = input("  %s: цифра або кілька слів (позивний і TG на екрані чи в журналі -- теж сюди): " % name).strip()
        v = COMPAT_VERDICTS.get(v, v)
        out.append("%s=%s" % (name, v))
    return ";".join(out).replace(",", ";").replace("\n", " ")[:200]


def run_compat(a, serial_mod, finder=None):
    csv = a["csv"] or "compat.csv"
    n = a["calls"]
    plan = COMPAT[a["start"] - 1:]
    print("Етап 2, сумісність: %d прогони по %d викликів з А по ~%d с. Кабель увесь час на Б, Б не вимикай." % (len(plan), n, a["seconds"]))
    if a["opts"] & OPT_MARK:
        print("Б повторює з TG %d. Приймач, що показує TG %d (на екрані, в Last Heard чи в журналі Pi-Star), чує саме Б." % (MARK_TG, MARK_TG))
    names = input("Які приймачі В слухають? Через кому, наприклад: TYT сток, Hytera, Pi-Star: ").strip()
    listeners = [x.strip() for x in names.split(",") if x.strip()] or ["В"]
    ser = connect("Б", serial_mod, finder)
    try:
        for k, (label, on, why) in enumerate(plan):
            idx = a["start"] + k
            print("\n=== Прогін %d: %s -- %s" % (idx, label, why))
            if "far" in label:
                input("А далеко (інша кімната, еквівалент), Б і В поруч. Потім Enter... ")
            else:
                input("Постав А, Б і В поруч на столі. Потім Enter... ")
            if on:
                st, c = decode(request(ser, 0x01 | 0x02 | 0x04, PROBES.index("repeat"), 30, 1, a["opts"], a["txcc"]))
                if st["probe"] != PROBES.index("repeat") or not st["on"]:
                    raise RuntimeError("рація Б не прийняла режим repeat")
            else:
                st, c = decode(request(ser, 0x01 | 0x02, 0, 30, 1, 0))
            input("Б готова (%s). Зроби %d викликів з А по ~%d с, паузи 3-5 с; слухай на всіх В. Потім Enter... " % (
                "повтор увімкнено" if on else "повтор вимкнено", n, a["seconds"]))
            st, c = decode(request(ser, 0))
            note = ask_compat_verdicts(listeners)
            append_csv(csv, st, c, "%s|%s" % (label, note))
            if on:
                print(rpt_line(c))
                if c["rptCalls"] == 0:
                    print("УВАГА: Б не почала повторювати жодного виклику -- Б чує А? Той самий канал і CC?")
                if c["skipPower"]:
                    print("УВАГА: потужність Б вища за 250 мВт -- повтор пропускався. Постав 50 мВт і повтори: --compat --from %d" % idx)
        request(ser, 0x02)
    except KeyboardInterrupt:
        try:
            request(ser, 0x02)
        except Exception:
            pass
        print("\nПерервано. Повтор на Б вимкнено.")
        return
    finally:
        ser.close()
    print("\nГотово, повтор на Б вимкнено. Надішли файл %s." % csv)


def selftest():
    vals = list(range(1, len(FIELDS) + 1))
    c = dict(zip(FIELDS, vals))
    c.update(calls=2, callMs=6000, g0_rxSlots=100, g0_bursts=99, g0_frames=297, g0_bad=3, g0_errC0=30, g0_errC1=60,
             g1_rxSlots=100, g1_bursts=90, g1_frames=270, g1_bad=54, g1_errF0=180, g1_errF1=45, g1_errF2=45,
             g1_rxDelayCount=0, riseCount=10, riseUsMin=27400, riseUsMax=27600, riseUsSum=275000, riseLong=10)
    body = struct.pack("<BBBBBBHH", FORMAT_VERSION, 1, 2, OPT_EARLY, 2, 0, 7, len(FIELDS)) + struct.pack("<%dI" % len(FIELDS), *[c[f] for f in FIELDS])
    st, d = decode(body)
    assert st == dict(on=True, probe=2, opts=OPT_EARLY, every=2, minutes=7, txcc=None), st
    assert d == c
    s1 = gstats(group(d, 1))
    assert s1["lost"] == 10 and abs(s1["lostPct"] - 10.0) < 1e-9 and abs(s1["badPct"] - 20.0) < 1e-9, s1
    assert s1["f0"] == 2.0 and s1["delayAvg"] is None, s1
    text = render(st, d)
    assert "Проба: c6k (early), кожен 2-й" in text and "втрачено: 10 (10.0%)" in text and "середнє 27500" in text, text
    assert "20-29 мс: 10" in text, text
    # Довший запис від новішої прошивки
    st2, d2 = decode(struct.pack("<BBBBBBHH", FORMAT_VERSION, 0, 0, 0, 1, 0, 0, len(FIELDS) + 1) + b"\0" * 4 * (len(FIELDS) + 1))
    assert d2["f%d" % len(FIELDS)] == 0 and not st2["on"]
    for bad in (body[:5], body[:-1], struct.pack("<BBBBHH", 1, 0, 0, 0, 0, 0) + b"\0" * 4):
        try:
            decode(bad)
        except ValueError:
            pass
        else:
            raise AssertionError("очікувався ValueError")
    hdr, row = to_csv_row(st, d, "x,y")
    assert len(hdr.split(",")) == len(row.split(",")), (hdr, row)
    a = parse_args(["x", "--reset", "--probe", "rfdry", "--every", "2", "--lean", "--minutes", "5"])
    assert flags_for(a) == 0x07 and a["probe"] == 3 and a["opts"] == OPT_LEAN and a["every"] == 2
    assert build_request(flags_for(a), a["probe"], a["minutes"], a["every"], a["opts"]) == bytes([0x43, 0xB8, 7, 3, 5, 2, 1, 0])
    assert flags_for(parse_args(["x", "--probe", "off"])) == 0x02
    assert flags_for(parse_args(["x"])) == 0
    assert len(FIELDS) == 83
    a2 = parse_args(["x", "--probe", "fasttx", "--nofreq", "--keeplna"])
    assert a2["probe"] == 11 and a2["opts"] == OPT_NOFREQ | OPT_KEEPLNA and opts_text(a2["opts"]) == "nofreq+keeplna"
    assert PROBES.index("fastdry") == 10 and PROBES.index("sfrtx") == 12 and PROBES.index("rxparity") == 13
    assert len(PLAN) == 2 and PLAN[0][1] == OPT_ALT and PLAN[1][1] == OPT_ALT | OPT_NOFREQ
    a3 = parse_args(["x", "--probe", "sfrtx", "--alt"])
    assert a3["probe"] == 12 and a3["opts"] == OPT_ALT and opts_text(OPT_ALT | OPT_NOFREQ) == "nofreq+alt"
    assert one_line("t", d).startswith("t ")
    # Етап 3: поля передачі в кінці запису, текст для А і Б
    c3 = dict.fromkeys(FIELDS, 0)
    c3.update(calls=8, g0_rxSlots=1000, g0_bursts=990, g0_frames=2970, g0_bad=3, g1_rxSlots=1000, g1_bursts=1000,
              g1_frames=3000, g1_bad=30, txCalls0=4, txCalls1=4, txBursts0=1300, txBursts1=1310,
              swapRxCount=1310, swapRxUsSum=131000, swapRxUsMax=150, swapTxCount=1306, swapTxUsSum=156720, swapTxUsMax=170)
    b3 = struct.pack("<BBBBBBHH", FORMAT_VERSION, 1, 13, 0, 1, 0, 20, len(FIELDS)) + struct.pack("<%dI" % len(FIELDS), *[c3[f] for f in FIELDS])
    st3, d3 = decode(b3)
    assert d3 == c3 and d3["swapTxUsMax"] == 170
    t3 = render(st3, d3)
    assert "Виклики 2-й, 4-й" in t3 and "втрачено: 10 (1.0%)" in t3 and "з перемиканням 4" in t3 and "сер. 120 мкс" in t3, t3
    assert "звичайні:" in one_line("1-sfr", d3) and "0.1%" in one_line("1-sfr", d3)
    # Прототип П1
    assert PROBES.index("repeat") == 14 and OPT_COPY == 0x40 and opts_text(OPT_COPY) == "copy"
    a4 = parse_args(["x", "--proto", "--copy"])
    assert a4["proto"] and a4["opts"] == OPT_COPY and len(PROTO) == 3 and PROTO[2][1] is None
    c4 = dict.fromkeys(FIELDS, 0)
    c4.update(rptCalls=8, rptHeaders=16, rptVoice=2700, rptTerm=8, rptStale=3, actRequested=2724, actStarted=2720)
    b4 = struct.pack("<BBBBBBHH", FORMAT_VERSION, 1, 14, OPT_COPY, 1, 0, 25, len(FIELDS)) + struct.pack("<%dI" % len(FIELDS), *[c4[f] for f in FIELDS])
    st4, d4 = decode(b4)
    assert d4 == c4 and st4["probe"] == 14
    t4 = render(st4, d4)
    assert "Повтор (рація Б): викликів 8" in t4 and "голосових 2700" in t4 and "почалось 2720 з 2724" in t4, t4
    a6 = parse_args(["x", "--compat", "--mark", "--from", "2"])
    assert a6["opts"] == OPT_MARK and a6["start"] == 2 and opts_text(OPT_MARK | OPT_COPY) == "copy+mark"
    a5 = parse_args(["x", "--compat", "--calls", "4"])
    assert a5["compat"] and a5["calls"] == 4 and len(COMPAT) == 3 and COMPAT[0][1] is False
    a7 = parse_args(["x", "--reset", "--probe", "repeat", "--mark", "--retune", "--minutes", "30"])
    assert a7["opts"] == OPT_MARK | OPT_RETUNE and opts_text(a7["opts"], PROBES.index("repeat")) == "retune+mark"
    assert opts_text(OPT_LEAN) == "lean"
    c7 = dict.fromkeys(FIELDS, 0)
    c7.update(rptCalls=2, rptRetuneTx=150, rptRetuneRx=150, rptDac=1234, rptTxFreq=43852500, rptRxFreq=43850000)
    b7 = struct.pack("<BBBBBBHH", FORMAT_VERSION, 1, 14, OPT_MARK | OPT_RETUNE, 1, 0, 30, len(FIELDS)) + struct.pack("<%dI" % len(FIELDS), *[c7[f] for f in FIELDS])
    st7, d7 = decode(b7)
    t7 = render(st7, d7)
    assert "repeat (retune+mark)" in t7 and "ЦАП потужності 1234" in t7 and "передача 438.5250 МГц" in t7, t7
    a8 = parse_args(["x", "--reset", "--probe", "repeat", "--mark", "--copy", "--txcc", "2"])
    assert a8["txcc"] == 2 and build_request(7, 14, 30, 1, a8["opts"], 2)[-1] == 3 and build_request(7, 14)[-1] == 0
    assert opts_text(OPT_COPY | OPT_COPYNOW | OPT_CCEARLY, PROBES.index("repeat")) == "copynow+ccearly+copy"
    c8 = dict.fromkeys(FIELDS, 0)
    c8.update(rptCcTx=500, rptAmbeQueued=480)
    b8 = struct.pack("<BBBBBBHH", FORMAT_VERSION, 1, 14, OPT_COPY | OPT_MARK, 1, 3, 30, len(FIELDS)) + struct.pack("<%dI" % len(FIELDS), *[c8[f] for f in FIELDS])
    st8, d8 = decode(b8)
    t8 = render(st8, d8)
    assert st8["txcc"] == 2 and "CC повтору 2" in t8 and "окремим CC 500" in t8 and "перед передачею 480" in t8, t8
    h8, r8 = to_csv_row(st8, d8, "x")
    assert h8.split(",")[6] == "txcc" and r8.split(",")[6] == "2"
    print("sfr_test selftest: ок")


def main():
    try:
        a = parse_args(sys.argv)
    except ValueError as e:
        print("помилка: %s" % e)
        return 2
    if a["selftest"]:
        selftest()
        return 0
    import serial
    if a["compat"]:
        if not 1 <= a["start"] <= len(COMPAT):
            print("помилка: --from від 1 до %d" % len(COMPAT))
            return 2
        try:
            run_compat(a, serial)
        except (RuntimeError, ValueError) as e:
            print("помилка: %s" % e)
            return 1
        return 0
    if a["proto"]:
        if not 1 <= a["start"] <= len(PROTO):
            print("помилка: --from від 1 до %d" % len(PROTO))
            return 2
        try:
            run_proto(a, serial)
        except (RuntimeError, ValueError) as e:
            print("помилка: %s" % e)
            return 1
        return 0
    if a["plan"]:
        if not 1 <= a["start"] <= len(PLAN):
            print("помилка: --from від 1 до %d" % len(PLAN))
            return 2
        try:
            run_plan(a, serial)
        except (RuntimeError, ValueError) as e:
            print("помилка: %s" % e)
            return 1
        return 0
    ports = find_ports()
    if not ports:
        print("рацію не знайдено (USB 1FC9:0094). Кабель під'єднано, CPS закрита?")
        return 1
    if len(ports) > 1:
        print("під'єднано %d рації (%s); залиш одну" % (len(ports), ", ".join(ports)))
        return 1
    ser = serial.Serial(ports[0], 115200, timeout=0.5)
    try:
        probe = a["probe"] if (a["probe"] is not None and a["probe"] >= 0) else 0
        body = request(ser, flags_for(a), probe, a["minutes"], a["every"], a["opts"], a["txcc"])
        st, c = decode(body)
    except (RuntimeError, ValueError) as e:
        print("помилка: %s" % e)
        return 1
    finally:
        ser.close()
    print(render(st, c))
    if a["csv"]:
        append_csv(a["csv"], st, c, a["label"])
        print("\nCSV: %s" % a["csv"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
