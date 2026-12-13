/*
 * test_dmr_sms_confirmed.c -- контракт CRC-9 і розкладки блока CONFIRMED (R129-CRC).
 *
 * До R129 тест перевіряв ВЛАСНУ КОПІЮ алгоритму з dmr_sms.c (і пакування з реверсом бітів CRC-9 за нотаткою ok-dmrlib) -- тобто код звірявся сам
 * із собою. Тепер лінкується справжній functions/dmr_sms_pdu.c (dmrSmsPduCrc9 / dmrSmsPduConfBlock), а еталон -- вектори
 * RadioFoundry, обчислені поділом поліномів за текстом ETSI TS 102 361-1 B.3.10:
 *   https://github.com/RadioFoundry/RadioFoundry/blob/642ef6c9ae74/tests/host/dmr_ip_vectors.py
 *   (SPDX-License-Identifier: MIT, Copyright (c) 2026 The RadioFoundry Authors -- вектори нижче з виводу цього скрипта).
 * Той самий еталон у Python -- tools/crc_ref_check.py; повний пакет і мутанти -- tools/test_r129crc.py.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "functions/dmr_sms_pdu.h"

static int fails = 0;

/* R143-AUDIT: як запаковано CRC-9 у блоці blk (2 + len Б). Була crc9Kind() у прошивці; після R138 її викликав лише цей тест. */
#define CRC9_NONE  0   /* жодне з двох (напр. стокова TYT) */
#define CRC9_ETSI  1   /* за ETSI -- як шлемо з R129 */
#define CRC9_REV   2   /* біти реверсовані -- як слали до R129 */

static int crc9Kind(const uint8_t *blk, int len, uint16_t mask)
{
	uint8_t  dbsn = (uint8_t)(blk[0] >> 1);
	uint16_t air = (uint16_t)(((blk[0] & 1U) << 8) | blk[1]);
	uint16_t c9 = dmrSmsPduCrc9(blk + 2, len, dbsn, mask);
	uint16_t rev = 0;
	for (int i = 0; i < 9; i++) { rev |= (uint16_t)(((c9 >> i) & 1U) << (8 - i)); }
	if (air == c9)  { return CRC9_ETSI; }
	if (air == rev) { return CRC9_REV; }
	return CRC9_NONE;
}

static void expect_u16(const char *what, unsigned got, unsigned exp)
{
	if (got != exp) { fails++; printf("  FAIL %s: очік=0x%03X, маємо=0x%03X\n", what, exp, got); }
	else            { printf("  ok   %s = 0x%03X\n", what, got); }
}

static void expect_mem(const char *what, const uint8_t *got, const uint8_t *exp, int n)
{
	if (memcmp(got, exp, (size_t)n) != 0)
	{
		fails++;
		printf("  FAIL %s:\n       очік ", what);
		for (int i = 0; i < n; i++) { printf("%02x", exp[i]); }
		printf("\n       маємо ");
		for (int i = 0; i < n; i++) { printf("%02x", got[i]); }
		printf("\n");
	}
	else { printf("  ok   %s\n", what); }
}

int main(void)
{
	printf("test_dmr_sms_confirmed:\n");

	/* === Вектори RF crc9 (dmr_ip_vectors.py друкує CRC-9 з інверсією, без маски швидкості: маска 0 тут = «лише інверсія») === */
	{
		uint8_t z10[10] = { 0 }, s10[10], f16[16], s22[22];
		for (int i = 0; i < 10; i++) { s10[i] = (uint8_t)i; }
		memset(f16, 0xFF, sizeof f16);
		for (int i = 0; i < 22; i++) { s22[i] = (uint8_t)i; }
		expect_u16("RF crc9(00*10, 0)",      dmrSmsPduCrc9(z10, 10, 0, 0), 0x1FF);
		expect_u16("RF crc9(00..09, 0)",     dmrSmsPduCrc9(s10, 10, 0, 0), 0x0FC);
		expect_u16("RF crc9(00..09, 5)",     dmrSmsPduCrc9(s10, 10, 5, 0), 0x1C1);
		expect_u16("RF crc9(FF*16, 127)",    dmrSmsPduCrc9(f16, 16, 127, 0), 0x1D8);
		expect_u16("RF crc9(00..15h, 3)",    dmrSmsPduCrc9(s22, 22, 3, 0), 0x142);
	}

	/* === Повний confirmed rate-1/2 пакет RF (dmr_ip_vectors.py «cnf block 0..2») -- блоки байт-у-байт === */
	{
		static const uint8_t data[30] = { 0x00, 0x01, 0x00, 0x01, 0x01, 'R', 'a', 'd', 'i', 'o', 'F', 'o', 'u', 'n', 'd', 'r', 'y',
		                                  0, 0, 0, 0, 0, 0, 0, 0, 0, 0x7f, 0xeb, 0x1d, 0x93 };
		static const uint8_t want[3][12] = {
			{ 0x01, 0xea, 0x00, 0x01, 0x00, 0x01, 0x01, 0x52, 0x61, 0x64, 0x69, 0x6f },
			{ 0x03, 0x3f, 0x46, 0x6f, 0x75, 0x6e, 0x64, 0x72, 0x79, 0x00, 0x00, 0x00 },
			{ 0x04, 0x16, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7f, 0xeb, 0x1d, 0x93 } };
		uint8_t z[34] = { 0 };
		memcpy(z, data, 26);
		uint32_t c = dmrSmsPduCrc32(z, 30);
		uint8_t le[4] = { (uint8_t)(c >> 24), (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c };
		expect_mem("RF cnf: CRC-32 даних з pad (LE) = 7f eb 1d 93", le, data + 26, 4);
		for (int k = 0; k < 3; k++)
		{
			uint8_t b[12];
			char what[64];
			dmrSmsPduConfBlock(b, data + k * 10, 10, (uint8_t)k, DMR_SMS_CRC9_MASK_R12);
			snprintf(what, sizeof what, "RF cnf block %d (rate-1/2, маска 0x0F0)", k);
			expect_mem(what, b, want[k], 12);
			if (crc9Kind(b, 10, DMR_SMS_CRC9_MASK_R12) != CRC9_ETSI) { fails++; printf("  FAIL crc9Kind(RF block %d) != ETSI\n", k); }
		}
	}

	/* === rate-3/4: маска 0x1FF знімає інверсію -- CRC-9 = сирий залишок; пакування без реверсу === */
	{
		uint8_t z16[16] = { 0 }, s16[16];
		for (int i = 0; i < 16; i++) { s16[i] = (uint8_t)(i + 1); }
		expect_u16("r34 crc9(00*16, 0)", dmrSmsPduCrc9(z16, 16, 0, DMR_SMS_CRC9_MASK_R34), 0x000);
		expect_u16("r34 crc9(00*16, 1)", dmrSmsPduCrc9(z16, 16, 1, DMR_SMS_CRC9_MASK_R34), 0x059);
		expect_u16("r34 crc9(01..10h, 0)", dmrSmsPduCrc9(s16, 16, 0, DMR_SMS_CRC9_MASK_R34), 0x092);
		uint8_t b[18];
		dmrSmsPduConfBlock(b, s16, 16, 5, DMR_SMS_CRC9_MASK_R34);
		unsigned c9 = dmrSmsPduCrc9(s16, 16, 5, DMR_SMS_CRC9_MASK_R34);
		uint8_t w[2] = { (uint8_t)((5 << 1) | (c9 >> 8)), (uint8_t)(c9 & 0xFF) };
		expect_mem("r34 блок: octet0 = DBSN<<1 | crc9>>8, octet1 = crc9 & 0xFF", b, w, 2);
		expect_mem("r34 блок: 16 Б даних без змін", b + 2, s16, 16);
		if (crc9Kind(b, 16, DMR_SMS_CRC9_MASK_R34) != CRC9_ETSI) { fails++; printf("  FAIL crc9Kind(наш r34) != ETSI\n"); }
		else { printf("  ok   crc9Kind(наш r34 блок) = ETSI\n"); }
		/* старе пакування (реверс) розпізнається як REV, зіпсоване -- NONE */
		uint8_t old[18];
		memcpy(old, b, 18);
		unsigned rev = 0;
		for (int i = 0; i < 9; i++) { rev |= ((c9 >> i) & 1U) << (8 - i); }
		old[0] = (uint8_t)((5 << 1) | (rev >> 8)); old[1] = (uint8_t)(rev & 0xFF);
		if (crc9Kind(old, 16, DMR_SMS_CRC9_MASK_R34) != CRC9_REV) { fails++; printf("  FAIL crc9Kind(реверс) != REV\n"); }
		else { printf("  ok   crc9Kind(старе пакування з реверсом) = REV\n"); }
		old[7] ^= 0x10;
		if (crc9Kind(old, 16, DMR_SMS_CRC9_MASK_R34) != CRC9_NONE) { fails++; printf("  FAIL crc9Kind(зіпсований) != NONE\n"); }
		else { printf("  ok   crc9Kind(зіпсований блок) = NONE\n"); }
	}

	/* === BBD_0004 (стокова TYT, rate-3/4): її CRC-9 не за ETSI -- NONE на всіх 4 блоках (довідково; RX їх не відкидає) === */
	{
		static const uint8_t blk[4][18] = {
			{ 0x01, 0xee, 0x45, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00, 0x00, 0x40, 0x11, 0x8e, 0x38, 0x0c, 0x26, 0xea, 0x29 },
			{ 0x02, 0x3a, 0x0c, 0x26, 0xea, 0x0f, 0x0f, 0xa7, 0x0f, 0xa7, 0x00, 0x1c, 0x6f, 0xc9, 0x00, 0x12, 0xe0, 0x00 },
			{ 0x05, 0x7a, 0x99, 0x04, 0x0d, 0x00, 0x0a, 0x00, 0x48, 0x00, 0x65, 0x00, 0x6c, 0x00, 0x6c, 0x00, 0x6f, 0x00 },
			{ 0x07, 0xb2, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xec, 0xfc, 0x3c, 0xeb } };
		int none = 0;
		for (int k = 0; k < 4; k++) { none += (crc9Kind(blk[k], 16, DMR_SMS_CRC9_MASK_R34) == CRC9_NONE); }
		if (none != 4) { fails++; printf("  FAIL BBD_0004: NONE на %d блоках із 4\n", none); }
		else { printf("  ok   BBD_0004: CRC-9 стокової не за ETSI і не реверс (4/4 NONE)\n"); }
	}

	printf(fails ? "ПРОВАЛ (%d)\n" : "ПРОЙДЕНО\n", fails);
	return fails ? 1 : 0;
}
