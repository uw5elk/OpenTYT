#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""test_r129crc.py -- R129-CRC: CRC-9 / CRC-32 confirmed rate-3/4 (TX) за еталоном RadioFoundry; лічильник пакування CRC-9 на RX.

Справжній код: dmrSmsSend() («З підтв.» = confirmed rate-3/4) з functions/dmr_sms.c + dmr_sms_pdu.c, зібраний з гарнесом tests/test_dmr_pos_rx.c
(заглушки заліза; власний main нижче). Черга burst-ів звіряється з НЕЗАЛЕЖНОЮ формулою RadioFoundry у Python (tools/crc_ref_check.py: поділ
поліномів за ETSI TS 102 361-1 B.3.9/B.3.10, MIT): заголовок, CRC-9 кожного блока (маска 0x1FF, без реверсу), CRC-32 (pad, пари, LE), і весь
пакет байт-у-байт проти зібраного RF з того самого IPv4/UDP/TMS. Петля TX -> RX: наші блоки на нашому ж прийомі -- лічильник «CRC9» = ETSI.
Unconfirmed rate-1/2 (маяк, SMS «Без підтв.»): dmrSmsPduBuildUnconf і dmrSmsSendUdp -- текст функцій як у базі R130-EVBCN (байт-у-байт черга --
tests/test_dmr_sms_unconf.c, 438ec23). Мутанти: реверс CRC-9; маска 0x0F0; без інверсії; CRC-9 останнього блока без CRC-32; CRC-32 big-endian;
CRC-32 без pad; без перестановки пар.
"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import crc_ref_check as RF   # noqa: E402

FW = os.path.dirname(HERE)
APP = os.path.join(FW, "application")
SRC = os.path.join(APP, "source")
INC = os.path.join(APP, "include")
TESTS = os.path.join(FW, "tests")
BASE = "357198d"   # R130-EVBCN (база R129-CRC)
FAILS = []
N = [0]


def check(c, m):
    N[0] += 1
    if not c:
        FAILS.append(m)
        print("ПРОВАЛ:", m)
    else:
        print("  ok  ", m)


def rd(p):
    with open(p, encoding="utf-8") as f:
        return f.read()


FWI = ("-I{fw}/tools/hoststub -include {fw}/tools/hoststub/host_compat.h -I{fw} -I{fw}/Core/Inc -I{fw}/Drivers/CMSIS/Device/ST/STM32F4xx/Include "
       "-I{fw}/Drivers/CMSIS/Include -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc -I{fw}/Drivers/STM32F4xx_HAL_Driver/Inc/Legacy "
       "-I{fw}/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc -I{fw}/Middlewares/ST/STM32_USB_Device_Library/Core/Inc "
       "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2 -I{fw}/Middlewares/Third_Party/FreeRTOS/Source/include "
       "-I{fw}/Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F -I{fw}/USB_DEVICE/App -I{fw}/USB_DEVICE/Target "
       "-I{fw}/application/include").format(fw=FW).split()
FLAGS = ("-O2 -std=gnu11 -w -DENABLE_AES -DENABLE_DMR_DATA -DENABLE_CALL_REPLAY -DUSE_HAL_DRIVER -DSTM32F405xx -DPLATFORM_MDUV380 "
         "-DPLATFORM_VARIANT_UV380_PLUS_10W -DNDEBUG -DLANGUAGE_BUILD_UKRAINIAN -DENABLE_DUAL_CHANNEL -DENABLE_APRS_RX -DENABLE_DMR_POS").split()

TEXTS = ["Hi", "R129 CRC", "Hello R129-CRC 0123456789", "x" * 60]

# Власний main для гарнесу test_dmr_pos_rx.c: SMS «З підтв.» (режим 2) -> друк черги; петля: те саме SMS від іншої рації нам -> лічильник CRC9.
MAIN = r'''
int main(void)
{
	static const char *texts[] = { %s };
	s_flashValid = 0; memset(s_flash, 0, sizeof s_flash);
	dmrSmsInit();
	s_txModeStored = 2;
	for (unsigned t = 0; t < sizeof texts / sizeof texts[0]; t++)
	{
		s_now += 60000; mainLoopFor(500);
		s_capN = 0;
		int r = dmrSmsSend(texts[t], BBD_SRC, 0, 0);
		printf("SEND %%u %%d %%d\n", t, r, s_capN);
		for (int i = 0; i < s_capN; i++)
		{
			printf("B");
			for (int k = 0; k < BURST_STRIDE; k++) { printf(" %%02x", s_cap[i * BURST_STRIDE + k]); }
			printf("\n");
		}
		mainLoopFor(6000);
	}
	/* петля: та сама побудова від імені BBD_SRC нам -- наш RX рахує пакування CRC-9 */
	for (unsigned t = 0; t < sizeof texts / sizeof texts[0]; t++)
	{
		uint8_t q[DMR_DATA_MAX_BURSTS * BURST_STRIDE];
		int n;
		s_now += 60000; mainLoopFor(500);
		trxDMRID = BBD_SRC; s_capN = 0;
		dmrSmsSend(texts[t], US, 0, 0);
		n = s_capN; memcpy(q, s_cap, (size_t)n * BURST_STRIDE);
		trxDMRID = US;
		feed(q, n);
		mainLoopFor(3000);
	}
	{
		uint8_t e, rv, x;
		dmrSmsRxCrc9Counts(&e, &rv, &x);
		printf("C9 %%u %%u %%u\n", e, rv, x);
	}
	return 0;
}
'''


def harness_source():
    t = rd(os.path.join(TESTS, "test_dmr_pos_rx.c"))
    t = t.replace("int main(void)\n{", "int orig_main(void)\n{", 1)
    return t + MAIN % ", ".join('"%s"' % x for x in TEXTS)


def run_fw(sms_c=None, pdu_c=None):
    """Зібрати гарнес із (мутованими) dmr_sms.c / dmr_sms_pdu.c і повернути вивід або None (не зібрався/впав)."""
    with tempfile.TemporaryDirectory() as td:
        hs = os.path.join(td, "h.c")
        with open(hs, "w", encoding="utf-8") as f:
            f.write(harness_source())
        files = {}
        for name, txt in (("dmr_sms.c", sms_c), ("dmr_sms_pdu.c", pdu_c)):
            p = os.path.join(td, name)
            with open(p, "w", encoding="utf-8") as f:
                f.write(txt if txt is not None else rd(os.path.join(SRC, "functions", name)))
            files[name] = p
        srcs = [hs, files["dmr_sms.c"], files["dmr_sms_pdu.c"]] + [os.path.join(SRC, x) for x in (
            "functions/dmr_pos_pdu.c", "functions/dmr_sms_fix.c", "crypto/dmr_aes.c", "functions/dmr_sms_text.c")]
        exe = os.path.join(td, "x")
        r = subprocess.run(["gcc"] + FLAGS + ["-I", TESTS, "-I", INC, "-I", os.path.join(INC, "crypto")] + FWI + srcs + ["-o", exe, "-lm"],
                           capture_output=True, text=True)
        if r.returncode != 0:
            print(r.stderr[-1500:])
            return None
        r = subprocess.run([exe], capture_output=True, text=True, timeout=120)
        return r.stdout if r.returncode == 0 else None


def parse(out):
    sends, cur, c9 = [], None, None
    for ln in out.splitlines():
        if ln.startswith("SEND "):
            _, t, r, n = ln.split()
            cur = {"t": int(t), "r": int(r), "bursts": []}
            sends.append(cur)
        elif ln.startswith("B ") and cur is not None:
            cur["bursts"].append(bytes(int(x, 16) for x in ln.split()[1:]))
        elif ln.startswith("C9 "):
            c9 = tuple(int(x) for x in ln.split()[1:])
    return sends, c9


def verify_send(s, report):
    """Черга одного SMS проти RF. Повертає список розбіжностей."""
    bad = []
    hdrs = [b[1:13] for b in s["bursts"] if b[0] == 0x60]
    blks = [b[1:19] for b in s["bursts"] if b[0] == 0x80]
    if s["r"] != 0 or not hdrs or not blks:
        return ["SMS не поставлено або нема заголовка/блоків"]
    h = hdrs[0]
    if RF.ccitt(h[:10], 0xCCCC) != int.from_bytes(h[10:12], "big"):
        bad.append("CRC заголовка")
    if (h[0] & 0x4F) != 0x43 or (h[1] >> 4) != 4 or (h[8] & 0x7F) != len(blks) or not (h[8] & 0x80) or (h[9] & 0x0F) != 0x08:
        bad.append("поля заголовка (DPF 3, A=1, SAP 4, F, блоків, FSN 1000): %s" % h.hex())
    pad = (h[1] & 0x0F) | (0x10 if (h[0] & 0x10) else 0)
    data = b"".join(b[2:] for b in blks)
    for k, b in enumerate(blks):
        want = RF.pack_rf(k, RF.crc9_masked(b[2:], k, RF.MASK_R34))
        if b[:2] != want:
            bad.append("CRC-9 блока %d: %s, RF %s" % (k, b[:2].hex(), want.hex()))
    if int.from_bytes(data[-4:], "little") != RF.crc32(data[:-4]):
        bad.append("CRC-32 (LE, разом із pad)")
    payload = data[:-4 - pad] if pad else data[:-4]
    p2, rebuilt = RF.r34_packet(payload)
    if p2 != pad or rebuilt != list(blks):
        bad.append("пакет не збігається байт-у-байт з RF (pad %d/%d)" % (pad, p2))
    if report and not bad:
        print("       SMS %d: %d блоків, pad %d, %s .. %s" % (s["t"], len(blks), pad, blks[0][:4].hex(), blks[-1][-4:].hex()))
    return bad


def scenario(out, report):
    if out is None:
        return ["гарнес не зібрався або впав"]
    sends, c9 = parse(out)
    bad = []
    if len(sends) != len(TEXTS):
        bad.append("SMS у виводі: %d із %d" % (len(sends), len(TEXTS)))
    nblk = 0
    for s in sends:
        bad += ["SMS %d: %s" % (s["t"], x) for x in verify_send(s, report)]
        nblk += sum(1 for b in s["bursts"] if b[0] == 0x80)
    if c9 is None or c9[0] != nblk or c9[1] != 0 or c9[2] != 0:
        bad.append("петля TX->RX: лічильник CRC9 %s, очікувано (%d, 0, 0)" % (c9, nblk))
    elif report:
        print("       петля TX->RX: CRC9 Е%d Р%d ?%d" % c9)
    return bad


SMS_C = os.path.join(SRC, "functions", "dmr_sms.c")
PDU_C = os.path.join(SRC, "functions", "dmr_sms_pdu.c")
MUTANTS = [
    ("реверс бітів CRC-9 (як до R129)", "pdu",
     "	out[0] = (uint8_t)(((dbsn & 0x7FU) << 1) | ((c9 >> 8) & 1U));\n	out[1] = (uint8_t)(c9 & 0xFFU);",
     "	uint16_t rv = 0; for (int i = 0; i < 9; i++) { rv |= (uint16_t)(((c9 >> i) & 1U) << (8 - i)); }\n"
     "	out[0] = (uint8_t)(((dbsn & 0x7FU) << 1) | ((rv >> 8) & 1U));\n	out[1] = (uint8_t)(rv & 0xFFU);"),
    ("маска 0x0F0 замість 0x1FF (rate-3/4)", "sms",
     "dmrSmsPduConfBlock(p18, pdu + b * 16, 16, (uint8_t)b, DMR_SMS_CRC9_MASK_R34);",
     "dmrSmsPduConfBlock(p18, pdu + b * 16, 16, (uint8_t)b, DMR_SMS_CRC9_MASK_R12);"),
    ("без інверсії CRC-9", "pdu",
     "	return (uint16_t)((~reg & 0x1FFU) ^ mask);",
     "	return (uint16_t)((reg & 0x1FFU) ^ mask);"),
    ("CRC-9 останнього блока без CRC-32", "sms",
     "			dmrSmsPduConfBlock(p18, last16, 16, (uint8_t)nNormal, DMR_SMS_CRC9_MASK_R34);",
     "			{ uint8_t t16[16]; memcpy(t16, last16, 12); memset(t16 + 12, 0, 4); "
     "dmrSmsPduConfBlock(p18, t16, 16, (uint8_t)nNormal, DMR_SMS_CRC9_MASK_R34); memcpy(p18 + 14, last16 + 12, 4); }"),
    ("CRC-32 big-endian", "sms",
     "			last16[12] = (uint8_t)(crc >> 24); last16[13] = (uint8_t)(crc >> 16);\n			last16[14] = (uint8_t)(crc >> 8);  last16[15] = (uint8_t)crc;",
     "			last16[12] = (uint8_t)crc; last16[13] = (uint8_t)(crc >> 8);\n			last16[14] = (uint8_t)(crc >> 16);  last16[15] = (uint8_t)(crc >> 24);"),
    ("CRC-32 без pad", "sms",
     "	uint32_t crc = dmrSmsPduCrc32(pdu, ctPad + 4);",
     "	uint32_t crc = dmrSmsPduCrc32(pdu, ctLen + 4);"),
    ("CRC-32 без перестановки пар", "pdu",
     "			uint8_t byte = (pass == 0) ? pdu[i + 1] : pdu[i];",
     "			uint8_t byte = (pass == 0) ? pdu[i] : pdu[i + 1];"),
]


def func_text(text, sig):
    a = text.index(sig)
    i = text.index("{", a)
    d = 0
    for k in range(i, len(text)):
        d += (text[k] == "{") - (text[k] == "}")
        if d == 0:
            return text[a:k + 1]
    raise ValueError(sig)


def git_show(path):
    r = subprocess.run(["git", "-C", FW, "show", "%s:MDUV380_firmware/%s" % (BASE, path)], capture_output=True, text=True)
    return r.stdout if r.returncode == 0 else None


def main():
    print("test_r129crc:")
    # 1. Еталон RF сам по собі: вектори crc9 з dmr_ip_vectors.py і BBD_0004 (CRC-32 стокової = RF)
    vec = [RF.crc9(d, s) for d, s in RF.RF_CRC9]
    check(vec == [0x1FF, 0xFC, 0x1C1, 0x1D8, 0x142], "вектори RF crc9 (5 наборів dmr_ip_vectors.py): %s" % [hex(v) for v in vec])
    check(RF.check_bbd0004(verbose=False), "BBD_0004: заголовок і CRC-32 стокової = формула RF (CRC-9 стокової не за ETSI -- довідково)")

    have_gcc = subprocess.run(["which", "gcc"], capture_output=True).returncode == 0
    if not have_gcc:
        print("ПРОПУСК: gcc нема -- справжній код не перевірено")
    else:
        # 2. Справжній dmrSmsSend «З підтв.» проти RF
        out = run_fw()
        bad = scenario(out, report=True)
        check(not bad, "справжній dmrSmsSend «З підтв.» (%d SMS): заголовок, CRC-9, CRC-32, пакет байт-у-байт = RF; петля RX -- ETSI%s"
              % (len(TEXTS), (": " + "; ".join(bad[:4])) if bad else ""))
        # 3. Мутанти
        sms, pdu = rd(SMS_C), rd(PDU_C)
        for name, where, a, z in MUTANTS:
            src = pdu if where == "pdu" else sms
            check(src.count(a) == 1, "мутант «%s»: місце знайдено" % name)
            mo = run_fw(sms_c=sms.replace(a, z) if where == "sms" else None, pdu_c=pdu.replace(a, z) if where == "pdu" else None)
            check(bool(scenario(mo, report=False)), "мутант «%s» ловиться" % name)

    # 4. Unconfirmed rate-1/2 (маяк, SMS «Без підтв.») -- функції як у базі
    if subprocess.run(["git", "-C", FW, "cat-file", "-e", BASE + "^{commit}"], capture_output=True).returncode != 0:
        # як test_r130evbcn / test_r125spectrum: рядок не з «ПРОПУСК» на початку -- у CI (клон без історії) це не неочікуваний пропуск;
        # unconfirmed-шлях і так перевіряється байт-у-байт tests/test_dmr_sms_unconf.c (438ec23), а confirmed -- справжнім кодом вище.
        print("test_r129crc: ПРОПУСК: база недоступна (CI/клон без історії) -- порівняння dmrSmsPduBuildUnconf/dmrSmsSendUdp/dmrSmsPduCrc32 з %s;"
              " лишається test_dmr_sms_unconf.c (байт-у-байт)" % BASE)
    else:
        bp, bs = git_show("application/source/functions/dmr_sms_pdu.c"), git_show("application/source/functions/dmr_sms.c")
        cp, cs = rd(PDU_C), rd(SMS_C)
        sig = "int dmrSmsPduBuildUnconf("
        check(func_text(bp, sig) == func_text(cp, sig), "dmrSmsPduBuildUnconf (маяк, SMS «Без підтв.») -- як у базі R130-EVBCN")
        sig = "int dmrSmsSendUdp("
        check(func_text(bs, sig) == func_text(cs, sig), "dmrSmsSendUdp (маяк завжди unconfirmed, рішення 14) -- як у базі")
        sig = "uint32_t dmrSmsPduCrc32("
        check(func_text(bp, sig) == func_text(cp, sig), "dmrSmsPduCrc32 -- без змін (CRC-32 уже був правильний)")

    # 5. Рядок «CRC9» у «DMR-маяк»
    ua = open(os.path.join(INC, "user_interface", "languages", "aprsmode_ua.h"), encoding="cp1251").read()
    menu = rd(os.path.join(SRC, "user_interface", "menuAprsSettings.c"))
    check('#define DPOS_L_C9            "CRC9"' in ua and '#define DPOS_V_C9_FMT        "Е%u Р%u ?%u"' in ua, "мовні поля «CRC9» (cp1251)")
    v = "CRC9:" + ("Е%u Р%u ?%u" % (99, 99, 99))
    check(len(v) <= 18, "рядок «%s» -- %d <= 18 стовпців" % (v, len(v)))
    sms = rd(SMS_C)
    check("if (*c < 99U) { (*c)++; }" in sms, "лічильник CRC9 насичується на 99 (ширина рядка)")
    check("AS_D_RESP, AS_D_NAM, AS_D_C9 };" in menu and "case AS_D_C9:  return DPOS_L_C9;" in menu and "dmrSmsRxCrc9Counts(&ce, &cr, &cx);" in menu,
          "меню: рядок «CRC9» останнім у «DMR-маяк», лише показ")

    print("Перевірок: %d, провалів: %d" % (N[0], len(FAILS)))
    if FAILS:
        print("ПРОВАЛ")
        sys.exit(1)
    print("OK")


if __name__ == "__main__":
    main()
