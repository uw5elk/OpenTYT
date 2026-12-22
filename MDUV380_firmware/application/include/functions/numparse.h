/*
 * numparse.h -- CLEAN-5: малий розбір десяткового числа замість strtod()/atof() з libc.
 *
 * Навіщо. strtod() у gps.c (NMEA) і atof() у satellite.c (TLE) тягнуть із newlib strtod + mprec + gdtoa-gethex + hexnan
 * (за .map збірки parrot-66237d4 -- 10 606 Б коду ДО кодека, де запас 10 W -- сотні байтів). Нашим рядкам усе це не треба:
 * NMEA і стиснені TLE містять лише пробіли, знак, цифри й одну крапку.
 *
 * Що вміє numParseDouble(s): пробіли/таби на початку, знак +/-, цифри, одна десяткова крапка; зупиняється на першому
 * іншому символі (як strtod з endptr = NULL). Без експоненти, inf/nan і hex -- таких рядків у NMEA і TLE нема.
 * Точність: поки значущих цифр <= 15 (мантиса < 2^53) і після крапки <= 22 цифр, результат -- ОДНЕ ділення двох точних
 * чисел, тобто те саме правильно округлене значення, що дає strtod (звіряє tests/test_numparse.c).
 *
 * Під ENABLE_LITE_NUMPARSE: без прапорця NUM_PARSE_DOUBLE -- той самий strtod(), типова збірка не змінюється.
 */
#ifndef _OPENGD77_NUMPARSE_H_
#define _OPENGD77_NUMPARSE_H_

#if defined(ENABLE_LITE_NUMPARSE) || defined(NUMPARSE_HOST_TEST)
double numParseDouble(const char *s);
#endif

#if defined(ENABLE_LITE_NUMPARSE)
#define NUM_PARSE_DOUBLE(s) numParseDouble(s)
#else
#include <stdlib.h>
#define NUM_PARSE_DOUBLE(s) strtod((s), NULL)
#endif

#endif /* _OPENGD77_NUMPARSE_H_ */
