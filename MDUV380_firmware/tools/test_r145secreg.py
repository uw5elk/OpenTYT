#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r145secreg.py -- R145-SECREG: SPI_Flash_readSecurityRegisters() не читає зайвий блок. Хост (gcc), без заліза.

Функція береться з SPI_Flash.c дослівно й компілюється з заглушками SPI. С1 -- з ENABLE_SECREG_FIX: скільки й звідки читається,
за межу буфера нічого не пишеться; С2 -- без прапорця лишилась стокова поведінка; С3 -- мутанти ловляться; С4 -- проводка.
"""
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
FW = os.path.dirname(HERE)
ROOT = os.path.dirname(FW)
N = [0, 0]


def check(cond, name):
    N[0] += 1
    if not cond:
        N[1] += 1
        print("  ПРОВАЛ: " + name)


def rd(*p):
    with open(os.path.join(*p), encoding="utf-8") as f:
        return f.read().replace("\r\n", "\n")


HARNESS = r"""
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#define R_SEC_REGS 0x48
#define HAL_MAX_DELAY 0
static int HANDLE_SPI, nreads;
static uint32_t lastAddr;
static uint8_t mem[4096];
static char trace[256];
static void spi_flash_enable(void) {}
static void spi_flash_disable(void) {}
static void HAL_SPI_Transmit(int *h, uint8_t *c, int n, int t) { lastAddr = (c[1] << 16) | (c[2] << 8) | c[3]; }
static void HAL_SPI_Receive(int *h, uint8_t *d, int n, int t)
{
	long off = d - (mem + 1024);
	if ((off < -1024) || (off + n > 3072) || (++nreads > 8)) { puts("OOB"); exit(0); }
	sprintf(trace + strlen(trace), " %X@%ld", (unsigned)lastAddr, off);
	memset(d, 0x5A, n);
}
/*FUNC*/
int main(int argc, char **argv)
{
	bool ok = SPI_Flash_readSecurityRegisters(atoi(argv[1]), mem + 1024, atoi(argv[2]));
	printf("%d%s\n", ok, trace);
	return 0;
}
"""


def function_source(src):
    start = src.index("bool SPI_Flash_readSecurityRegisters(")
    return src[start:src.index("\n}\n", start) + 3]


def build(tmp, name, body, flag):
    c = os.path.join(tmp, name + ".c")
    exe = os.path.join(tmp, name)
    with open(c, "w", encoding="utf-8") as f:
        f.write(HARNESS.replace("/*FUNC*/", body))
    cmd = ["gcc", "-w", "-o", exe, c] + (["-DENABLE_SECREG_FIX"] if flag else [])
    subprocess.run(cmd, check=True)
    return lambda start, size: subprocess.run([exe, str(start), str(size)], capture_output=True, text=True).stdout.strip()


# (startBlock, size) -> що має прочитатись із прапорцем: «адреса@зсув у буфері»
FIXED = {(0, 512): "1 1000@0 2000@256",           # калібрування: рівно 512 Б
         (0, 768): "1 1000@0 2000@256 3000@512",
         (0, 1024): "1 1000@0 2000@256 3000@512",  # далі третього регістра нема
         (0, 256): "1 1000@0",
         (0, 32): "1 1000@0",                      # неповний блок -- як і раніше, один блок
         (1, 256): "1 2000@0",
         (2, 256): "1 3000@0",
         (1, 512): "1 2000@0 3000@256",
         (3, 256): "1",
         (256, 256): "1",
         (-1, 256): "0"}
STOCK = {(0, 512): "1 1000@0 2000@256 3000@512", (0, 256): "1 1000@0 2000@256"}


def passes(run):
    return all(run(*args) == want for args, want in FIXED.items())


def main():
    body = function_source(rd(FW, "application", "source", "hardware", "SPI_Flash.c"))
    with tempfile.TemporaryDirectory() as tmp:
        run = build(tmp, "fixed", body, True)
        for args, want in FIXED.items():
            got = run(*args)
            check(got == want, "С1: start=%d size=%d: %r замість %r" % (args + (got, want)))
        stock = build(tmp, "stock", body, False)
        for args, want in STOCK.items():
            got = stock(*args)
            check(got == want, "С2: без прапорця start=%d size=%d: %r замість %r" % (args + (got, want)))
        for i, (title, old, new) in enumerate((("без округлення вгору", "(size + securityBlockSize - 1)", "(size)"),
                                               ("на блок більше", "i < lastBlock", "i <= lastBlock"),
                                               ("без межі третього регістра", "lastBlock = 3;", "lastBlock = 4;"))):
            check(body.count(old) == 1 and not passes(build(tmp, "m%d" % i, body.replace(old, new), True)), "С3: мутант «%s» ловиться" % title)

    cal = rd(FW, "application", "source", "functions", "calibration.c")
    check("#define CALIBRATION_TABLE_LENGTH 0x200" in cal, "С4: таблиця калібрування -- 512 Б")
    check("ifeq ($(ENABLE_SECREG_FIX),1)\nDEFS += -DENABLE_SECREG_FIX\nendif" in rd(FW, "Makefile"), "С4: прапорець у Makefile")
    runs = [l for l in rd(ROOT, ".github", "workflows", "build.yml").splitlines() if "run: make" in l and "ENABLE_SECREG_FIX=1" in l]
    check(len(runs) == 2 and sum(" RADIO=5w " in l for l in runs) == 1 and all("LANGUAGE_UKRAINIAN=1" in l for l in runs),
          "С4: ENABLE_SECREG_FIX=1 -- в обох користувацьких збірках (10 і 5 Вт)")

    print("test_r145secreg: %d перевірок, %d провалів" % (N[0], N[1]))
    return 1 if N[1] else 0


if __name__ == "__main__":
    sys.exit(main())
