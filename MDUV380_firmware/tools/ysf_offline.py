#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""YSF етап 0: офлайн-демодулятор запису «FM-копії» HR-C6000 (WAV 8 кГц з tools/ysf_probe.py rx).

Робить: WAV -> 48 кГц (10 відліків на символ) -> RRC 0,2 -> пошук sync D4 71 C9 63 4D -> рівень і зсув з sync ->
символи -> кадри по 120 байт (hex, по рядку на кадр). Кадри далі декодує будь-який декодер YSF (FICH, CSD, DCH, VCH).
Звіт: скільки sync, рівень зовнішніх символів (відносний), розкид символів (EVM, %), полярність.

    python3 ysf_offline.py rec.wav -o frames.hex
    python3 ysf_offline.py --selftest              # синтетичний сигнал -> той самий шлях

Потрібні numpy і scipy.
"""
import argparse
import sys
import wave

import numpy as np
from scipy import signal

FS = 8000
UP = 6
SPS = 10                     # 48 кГц / 4800 symb/s
FRAME_SYMS = 480
SYNC = bytes([0xD4, 0x71, 0xC9, 0x63, 0x4D])
LEVEL = {0b01: 3.0, 0b00: 1.0, 0b10: -1.0, 0b11: -3.0}


def bytes_to_syms(b):
    out = []
    for byte in b:
        for sh in (6, 4, 2, 0):
            out.append(LEVEL[(byte >> sh) & 3])
    return np.array(out)


def syms_to_bytes(sy):
    rev = {3: 0b01, 1: 0b00, -1: 0b10, -3: 0b11}
    out = bytearray()
    for i in range(0, len(sy) - 3, 4):
        v = 0
        for k in range(4):
            v = (v << 2) | rev[int(sy[i + k])]
        out.append(v)
    return bytes(out)


def rrc(alpha=0.2, span=8, sps=SPS):
    t = np.arange(-span * sps, span * sps + 1) / sps
    h = np.zeros_like(t)
    for i, x in enumerate(t):
        if abs(x) < 1e-9:
            h[i] = 1 - alpha + 4 * alpha / np.pi
        elif abs(abs(x) - 1 / (4 * alpha)) < 1e-9:
            h[i] = alpha / np.sqrt(2) * ((1 + 2 / np.pi) * np.sin(np.pi / (4 * alpha)) + (1 - 2 / np.pi) * np.cos(np.pi / (4 * alpha)))
        else:
            h[i] = (np.sin(np.pi * x * (1 - alpha)) + 4 * alpha * x * np.cos(np.pi * x * (1 + alpha))) / (np.pi * x * (1 - (4 * alpha * x) ** 2))
    return h / np.sqrt(np.sum(h ** 2))


SYNC_SYMS = bytes_to_syms(SYNC)


def demod(x8k, log=print):
    x = x8k.astype(float)
    x = x - np.mean(x)
    y = signal.resample_poly(x, UP, 1)
    h = rrc()
    y = np.convolve(y, h, mode="same")
    n_sync = len(SYNC_SYMS)
    # кореляція з sync на кроці символу, для кожного відліку
    L = len(y) - FRAME_SYMS * SPS + 1
    if L <= 0:
        return [], {}
    idx = np.arange(n_sync) * SPS
    win = np.lib.stride_tricks.sliding_window_view(y, (n_sync - 1) * SPS + 1)[:, ::SPS]
    corr = win @ SYNC_SYMS
    energy = np.sqrt(np.sum(win ** 2, axis=1) * np.sum(SYNC_SYMS ** 2)) + 1e-9
    nc = corr / energy
    frames, stats = [], {"syncs": 0, "inverted": 0, "evm": [], "outer": []}
    i = 0
    while i < min(len(nc), L):
        v = nc[i]
        if abs(v) > 0.8:
            j = i + int(np.argmax(np.abs(nc[i:i + SPS])))
            sign = 1.0 if nc[j] > 0 else -1.0
            seg = sign * y[j: j + FRAME_SYMS * SPS: SPS][:FRAME_SYMS]
            if len(seg) < FRAME_SYMS:
                break
            s = seg[:n_sync]
            A = np.vstack([SYNC_SYMS, np.ones(n_sync)]).T
            a, b = np.linalg.lstsq(A, s, rcond=None)[0]
            v_n = (seg - b) / a
            d = np.where(v_n >= 2, 3, np.where(v_n >= 0, 1, np.where(v_n >= -2, -1, -3)))
            evm = float(np.sqrt(np.mean((v_n - d) ** 2)) / 3 * 100)
            frames.append(syms_to_bytes(d))
            stats["syncs"] += 1
            stats["inverted"] += 1 if sign < 0 else 0
            stats["evm"].append(evm)
            stats["outer"].append(float(3 * a))
            i = j + FRAME_SYMS * SPS - 3 * SPS
        else:
            i += 1
    return frames, stats


def read_wav(path):
    with wave.open(path, "rb") as w:
        if w.getframerate() != FS or w.getsampwidth() != 2:
            raise SystemExit("очікую WAV 8 кГц 16 біт")
        return np.frombuffer(w.readframes(w.getnframes()), dtype="<i2")


def synth(frames_hex, dev_counts=6000.0, noise=0.0, seed=1):
    """Ідеальний дискримінатор: RRC-сигнал 4FSK, смуга 0-2750 Гц, 8 кГц, з шумом."""
    sy = np.concatenate([bytes_to_syms(bytes.fromhex(h)) for h in frames_hex])
    up = np.zeros(len(sy) * SPS)
    up[::SPS] = sy
    bb = np.convolve(up, rrc(), mode="same") * SPS ** 0.5 / 3 * dev_counts
    lp = signal.firwin(201, 2750, fs=FS * UP)
    bb = np.convolve(bb, lp, mode="same")
    x = signal.resample_poly(bb, 1, UP)
    rng = np.random.default_rng(seed)
    x = x + noise * dev_counts * rng.standard_normal(len(x))
    return np.clip(x, -32768, 32767).astype(np.int16)


def report(stats, log=print):
    if not stats.get("syncs"):
        log("sync не знайдено")
        return
    ev = np.array(stats["evm"])
    ou = np.array(stats["outer"])
    log("sync: %d, інвертовано: %d, EVM медіана %.1f %% (макс %.1f %%), рівень зовнішніх символів %.0f відліків (розкид %.0f)" % (
        stats["syncs"], stats["inverted"], np.median(ev), ev.max(), np.median(ou), ou.std()))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("wav", nargs="?")
    ap.add_argument("-o", "--out")
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--frames", help="для --selftest: hex-кадри (по рядку)")
    ap.add_argument("--noise", type=float, default=0.05)
    a = ap.parse_args()
    if a.selftest:
        hexes = [l.strip() for l in open(a.frames)] if a.frames else None
        if not hexes:
            raise SystemExit("--selftest потребує --frames (hex-кадри)")
        x = synth(hexes, noise=a.noise)
    else:
        x = read_wav(a.wav)
    frames, stats = demod(x)
    report(stats)
    if a.out:
        with open(a.out, "w") as f:
            for fr in frames:
                f.write(fr.hex() + "\n")
    elif not a.selftest:
        for fr in frames:
            print(fr.hex())
    if a.selftest and a.out is None:
        for fr in frames:
            print(fr.hex())


if __name__ == "__main__":
    main()
