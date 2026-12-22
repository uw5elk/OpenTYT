/*
 * numparse.c -- CLEAN-5: див. numparse.h.
 */
#include "functions/numparse.h"

#if defined(ENABLE_LITE_NUMPARSE) || defined(NUMPARSE_HOST_TEST)

#include <stdint.h>

double numParseDouble(const char *s)
{
	const uint64_t exactMax = (1ULL << 53);
	uint64_t mant = 0U;
	int fracDigits = 0;      // скільки цифр мантиси стоїть після крапки
	int dropped = 0;         // цифри цілої частини, що не влізли в мантису (рідкісно; лише втрата точності)
	int neg = 0;
	int seenDot = 0;
	int seenDigit = 0;

	while ((*s == ' ') || (*s == '\t'))
	{
		s++;
	}
	if ((*s == '+') || (*s == '-'))
	{
		neg = (*s == '-');
		s++;
	}

	for (;; s++)
	{
		char c = *s;
		if ((c >= '0') && (c <= '9'))
		{
			seenDigit = 1;
			if (mant < (exactMax / 10U))
			{
				mant = (mant * 10U) + (uint64_t)(c - '0');
				if (seenDot)
				{
					fracDigits++;
				}
			}
			else if (!seenDot)
			{
				dropped++;
			}
			// зайві цифри дробу (понад 15 значущих) відкидаємо -- у NMEA і TLE таких рядків нема
		}
		else if ((c == '.') && !seenDot)
		{
			seenDot = 1;
		}
		else
		{
			break;
		}
	}

	if (!seenDigit)
	{
		return 0.0;              // як strtod: немає жодної цифри -- немає й числа (і знак не діє: «-» -> +0)
	}

	double v = (double)mant;
	while (dropped > 0)
	{
		v *= 10.0;
		dropped--;
	}
	while (fracDigits > 22)
	{
		v /= 10.0;
		fracDigits--;
	}
	if (fracDigits > 0)
	{
		double p = 1.0;          // 10^fracDigits, fracDigits <= 22: кожен добуток точний, без таблиці
		while (fracDigits > 0)
		{
			p *= 10.0;
			fracDigits--;
		}
		v /= p;                  // одне правильно округлене ділення двох точних чисел -- як у strtod
	}

	return (neg ? -v : v);
}

#endif
