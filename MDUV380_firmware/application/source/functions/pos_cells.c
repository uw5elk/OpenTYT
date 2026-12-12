/*
 * pos_cells.c -- R132-POSCELLS: сховище й дзеркало «Моя позиція» з 8 комірок. Опис -- functions/pos_cells.h.
 */
#include "functions/pos_cells.h"

#if defined(POS_CELLS)
#include <string.h>
#include "functions/codeplug.h"
#include "functions/settings.h"
#include "functions/aprs.h"
#include "user_interface/menuSystem.h"
#include "user_interface/uiGlobals.h"
#include "functions/trx.h"
#include "functions/aprs_mode.h"

_Static_assert(POSC_LAT_EMPTY == SETTINGS_UNITIALISED_LOCATION_LAT, "empty cell lat must equal the stock invalid latitude");   /* порожня комірка = стокова недійсна широта */
_Static_assert(sizeof(posCellsBlock_t) == POSC_BLOCK_LEN, "pos cells block must be 130 bytes");   /* блок комірок -- 130 Б */

#define POSC_DEC_MASK     0x7FFFFFU
#define POSC_DEC_LIMIT    100000U   /* дріб у кроках 1e-5 градуса */

static bool posCellPartValid(uint32_t v, uint32_t maxDeg)
{
	uint32_t deg = (v & 0x7FFFFFFFU) >> 23;
	uint32_t dec = (v & POSC_DEC_MASK);

	if ((dec >= POSC_DEC_LIMIT) || (deg > maxDeg))
	{
		return false;
	}
	return ((deg < maxDeg) || (dec == 0U));   /* рівно 90 / 180 градусів -- без дробу */
}

bool posCellCoordsValid(uint32_t lat, uint32_t lon)
{
	return ((lat != POSC_LAT_EMPTY) && posCellPartValid(lat, 90U) && posCellPartValid(lon, 180U));
}

static void posCellEmpty(posCell_t *c)
{
	memset(c->name, 0, sizeof(c->name));
	c->lat = POSC_LAT_EMPTY;
	c->lon = 0U;
}

void posCellsDefault(posCellsBlock_t *b)
{
	b->version = (uint8_t)POSC_VERSION;
	b->active = POSC_NONE;
	for (unsigned i = 0; i < POSC_COUNT; i++)
	{
		posCellEmpty(&b->cell[i]);
	}
}

bool posCellsParse(const uint8_t *raw, int len, posCellsBlock_t *b)
{
	posCellsDefault(b);
	if ((raw == NULL) || (len < (int)POSC_BLOCK_LEN) || (raw[0] != POSC_VERSION))
	{
		return false;
	}
	memcpy(b, raw, POSC_BLOCK_LEN);
	b->version = (uint8_t)POSC_VERSION;
	if (b->active >= POSC_COUNT)
	{
		b->active = POSC_NONE;
	}
	for (unsigned i = 0; i < POSC_COUNT; i++)
	{
		unsigned k = 0;

		/* назва: до першого 0x00, хвіст -> 0x00. Байт 0xFF -- мала «я» в cp1251 (R34), тож за кінець НЕ вважається: блок пишеться цілком, стертої флеші всередині нема */
		while ((k < POSC_NAME_LEN) && (b->cell[i].name[k] != 0))
		{
			k++;
		}
		memset(&b->cell[i].name[k], 0, POSC_NAME_LEN - k);
		if (posCellCoordsValid(b->cell[i].lat, b->cell[i].lon) == false)
		{
			b->cell[i].lat = POSC_LAT_EMPTY;
			b->cell[i].lon = 0U;
		}
	}
	return true;
}

bool posCellIsValid(const posCellsBlock_t *b, uint8_t i)
{
	return ((i < POSC_COUNT) && posCellCoordsValid(b->cell[i].lat, b->cell[i].lon));
}

static uint8_t s_usedCell = POSC_NONE;    /* R134-CHCELL: комірка, віддзеркалена в «Локацію» останньою */
static uint8_t s_lastProfile = 0xFFU;     /* R134-CHCELL: профіль APRS каналу, для якого вже перераховано */

uint8_t posCellsChannelCell(void)
{
	CodeplugAPRSConfig_t cfg;

	if ((currentChannelData == NULL) || (currentChannelData->aprsConfigIndex == 0U) ||
			(codeplugAPRSGetDataForIndex(currentChannelData->aprsConfigIndex, &cfg) == false))
	{
		return POSC_NONE;
	}
	/* reserved[0] запису профілю: 1..8 -- комірка, будь-що інше -- не вибрана */
	return (((cfg.reserved[0] >= 1U) && (cfg.reserved[0] <= POSC_COUNT)) ? (uint8_t)(cfg.reserved[0] - 1U) : (uint8_t)POSC_NONE);
}

uint8_t posCellsEffective(const posCellsBlock_t *b)
{
	uint8_t i = posCellsChannelCell();

	return (posCellIsValid(b, i) ? i : b->active);   /* комірка профілю порожня -- діє активна */
}

uint8_t posCellsUsedCell(void)
{
	return s_usedCell;
}

bool posCellsActiveCoords(const posCellsBlock_t *b, uint32_t *lat, uint32_t *lon)
{
	if ((b->active >= POSC_COUNT) || (posCellIsValid(b, b->active) == false))
	{
		return false;
	}
	*lat = b->cell[b->active].lat;
	*lon = b->cell[b->active].lon;
	return true;
}

bool posCellsSetActive(posCellsBlock_t *b, uint8_t i)
{
	if (posCellIsValid(b, i) == false)
	{
		return false;
	}
	b->active = i;
	return true;
}

void posCellsSetCoords(posCellsBlock_t *b, uint8_t i, uint32_t lat, uint32_t lon)
{
	if (i >= POSC_COUNT)
	{
		return;
	}
	if (posCellCoordsValid(lat, lon))
	{
		b->cell[i].lat = lat;
		b->cell[i].lon = lon;
	}
	else
	{
		b->cell[i].lat = POSC_LAT_EMPTY;
		b->cell[i].lon = 0U;
	}
}

void posCellsClear(posCellsBlock_t *b, uint8_t i)
{
	if (i < POSC_COUNT)
	{
		posCellEmpty(&b->cell[i]);
		if (b->active == i)
		{
			b->active = POSC_NONE;   /* очищена комірка не може лишитись активною */
		}
	}
}

void posCellsSetName(posCellsBlock_t *b, uint8_t i, const char *name)
{
	unsigned k = 0;

	if (i >= POSC_COUNT)
	{
		return;
	}
	memset(b->cell[i].name, 0, POSC_NAME_LEN);
	while ((name != NULL) && (k < POSC_NAME_LEN) && (name[k] != 0))
	{
		b->cell[i].name[k] = name[k];
		k++;
	}
}

void posCellsNameOut(const posCellsBlock_t *b, uint8_t i, char *out)
{
	out[0] = 0;
	if (i < POSC_COUNT)
	{
		memcpy(out, b->cell[i].name, POSC_NAME_LEN);
		out[POSC_NAME_LEN] = 0;
	}
}

bool posCellsLoad(posCellsBlock_t *b)
{
	uint8_t raw[POSC_BLOCK_LEN];

	memset(raw, 0, sizeof(raw));
	if (codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_POS_CELLS, raw, (int)sizeof(raw)) == false)
	{
		posCellsDefault(b);
		return false;
	}
	return posCellsParse(raw, (int)sizeof(raw), b);
}

bool posCellsStore(const posCellsBlock_t *b)
{
	uint8_t cur[POSC_BLOCK_LEN];

	memset(cur, 0, sizeof(cur));
	if (codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_POS_CELLS, cur, (int)sizeof(cur)) &&
			(memcmp(cur, b, POSC_BLOCK_LEN) == 0))
	{
		return true;   /* у флеші вже те саме -- не зношуємо */
	}
	return codeplugSetOpenGD77CustomData(CODEPLUG_CUSTOM_DATA_TYPE_POS_CELLS, (uint8_t *)b, (int)POSC_BLOCK_LEN);
}

void posCellsMirror(const posCellsBlock_t *b, bool resetCaches)
{
	uint32_t lat, lon;
	uint8_t i = posCellsEffective(b);

	s_usedCell = i;
	if (posCellIsValid(b, i))
	{
		lat = b->cell[i].lat;
		lon = b->cell[i].lon;
	}
	else
	{
		lat = POSC_LAT_EMPTY;   /* нема ні комірки профілю, ні активної -> позиції нема (як на чистій рації) */
		lon = 0U;
	}
	settingsSet(nonVolatileSettings.location.lat, lat);
	settingsSet(nonVolatileSettings.location.lon, lon);
	if (resetCaches)
	{
		/* ті самі виклики, що й у стоковому записі «Локації» (menuRadioInfos.c): прогнози супутників, кеш позиції FM APRS (aprs.c), поточна позиція бікона */
		menuSatelliteScreenClearPredictions(false);
		aprsBeaconingInvalidateFixedPosition();
		aprsBeaconingSetCurrentLocation(settingsLocationGetLatitude(), settingsLocationGetLongitude());
	}
}

void posCellsTick(void)
{
	posCellsBlock_t b;
	uint32_t lat, lon;
	uint8_t profile, i;

	if (currentChannelData == NULL)
	{
		return;
	}
	profile = (uint8_t)currentChannelData->aprsConfigIndex;
	if (profile == s_lastProfile)
	{
		return;
	}
	/* не міняти позицію під час сканування, передачі, «Режиму APRS» (у нього свій тимчасовий «канал») і на екрані супутників */
	if (uiDataGlobal.Scan.active || trxTransmissionEnabled || trxIsTransmitting || aprsModeIsActive() || (menuSystemGetCurrentMenuNumber() == MENU_SATELLITE))
	{
		return;
	}
	s_lastProfile = profile;
	if (posCellsLoad(&b) == false)
	{
		return;
	}
	i = posCellsEffective(&b);
	lat = (posCellIsValid(&b, i) ? b.cell[i].lat : POSC_LAT_EMPTY);
	lon = (posCellIsValid(&b, i) ? b.cell[i].lon : 0U);
	if ((lat != nonVolatileSettings.location.lat) || (lon != nonVolatileSettings.location.lon))
	{
		posCellsMirror(&b, true);
	}
	else
	{
		s_usedCell = i;
	}
}

void posCellsBoot(void)
{
	posCellsBlock_t b;

	if (posCellsLoad(&b))
	{
		posCellsMirror(&b, false);   /* на старті кешів ще нема що скидати: aprs.c й екрани ініціалізуються з «Локації» пізніше */
		return;
	}

	/* R132-FIX1: блока комірок ще нема, а стара «Локація» задана -- переносимо її в комірку 1 і робимо активною, щоб не лишалось координат, яких
	 * не видно в списку. Лише коли блока нема зовсім: блок іншої версії не перезаписуємо. */
	uint8_t probe = 0U;
	uint32_t lat = nonVolatileSettings.location.lat;
	uint32_t lon = nonVolatileSettings.location.lon;

	if ((codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_POS_CELLS, &probe, (int)sizeof(probe)) == false) && posCellCoordsValid(lat, lon))
	{
		posCellsSetCoords(&b, 0, lat, lon);
		(void)posCellsSetActive(&b, 0);
		(void)posCellsStore(&b);
	}
}

#endif /* POS_CELLS */
