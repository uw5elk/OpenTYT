/*
 * wiresx_rooms.c -- обрані й останні кімнати WIRES-X. Формат -- functions/wiresx_rooms.h.
 */
#include "functions/wiresx_rooms.h"

#if defined(WIRESX_ENABLED) || !defined(STM32F405xx)

#include <string.h>

#if defined(STM32F405xx)
#include "functions/codeplug.h"
#include "crypto/dmr_aes_hook.h"
#define WXR_FAR __attribute__((section(".sfr_test_text")))
#else
#define WXR_FAR
#endif

static WXR_FAR uint8_t *entry(uint8_t *blk, int kind, int i)
{
	return &blk[WXR_HDR + (((kind == WXR_FAV) ? i : (WXR_FAV_MAX + i)) * WXR_ENTRY)];
}

static WXR_FAR int maxOf(int kind)
{
	return (kind == WXR_FAV) ? WXR_FAV_MAX : WXR_REC_MAX;
}

WXR_FAR void wxrInit(uint8_t blk[WXR_BYTES])
{
	memset(blk, ' ', WXR_BYTES);
	blk[0] = WXR_VERSION;
	blk[1] = 0;
	blk[2] = 0;
	blk[3] = 0;
}

WXR_FAR bool wxrValid(const uint8_t blk[WXR_BYTES])
{
	return (blk[0] == WXR_VERSION) && (blk[1] <= WXR_FAV_MAX) && (blk[2] <= WXR_REC_MAX);
}

WXR_FAR int wxrCount(const uint8_t blk[WXR_BYTES], int kind)
{
	return blk[1 + ((kind == WXR_FAV) ? 0 : 1)];
}

static WXR_FAR void put(uint8_t *e, const wxRoom_t *r)
{
	memset(e, ' ', WXR_ENTRY);
	for (int i = 0; (i < WX_ROOM_ID_LEN) && r->id[i]; i++)
	{
		e[i] = (uint8_t)r->id[i];
	}
	for (int i = 0; (i < WX_ROOM_NAME_LEN) && r->name[i]; i++)
	{
		e[WX_ROOM_ID_LEN + i] = (uint8_t)r->name[i];
	}
}

static WXR_FAR void take(char *dst, const uint8_t *src, int n)
{
	int last = -1;

	for (int i = 0; i < n; i++)
	{
		uint8_t c = src[i];

		dst[i] = ((c >= 0x20u) && (c <= 0x7Eu)) ? (char)c : ' ';
		if (dst[i] != ' ')
		{
			last = i;
		}
	}
	dst[last + 1] = 0;
}

WXR_FAR void wxrGet(const uint8_t blk[WXR_BYTES], int kind, int i, wxRoom_t *out)
{
	const uint8_t *e = entry((uint8_t *)blk, kind, i);

	memset(out, 0, sizeof(*out));
	take(out->id, e, WX_ROOM_ID_LEN);
	take(out->name, &e[WX_ROOM_ID_LEN], WX_ROOM_NAME_LEN);
}

WXR_FAR int wxrFind(const uint8_t blk[WXR_BYTES], int kind, const char *id)
{
	int n = wxrCount(blk, kind);

	for (int i = 0; i < n; i++)
	{
		const uint8_t *e = entry((uint8_t *)blk, kind, i);
		int k;

		for (k = 0; k < WX_ROOM_ID_LEN; k++)
		{
			if ((id[k] == 0) || (e[k] != (uint8_t)id[k]))
			{
				break;
			}
		}
		if (k == WX_ROOM_ID_LEN)
		{
			return i;
		}
	}
	return -1;
}

static WXR_FAR void removeAt(uint8_t *blk, int kind, int i)
{
	int n = wxrCount(blk, kind);

	if ((i < 0) || (i >= n))
	{
		return;
	}
	if (i < (n - 1))
	{
		memmove(entry(blk, kind, i), entry(blk, kind, i + 1), (size_t)((n - 1 - i) * WXR_ENTRY));
	}
	memset(entry(blk, kind, n - 1), ' ', WXR_ENTRY);
	blk[1 + ((kind == WXR_FAV) ? 0 : 1)] = (uint8_t)(n - 1);
}

WXR_FAR int wxrFavToggle(uint8_t blk[WXR_BYTES], const wxRoom_t *r)
{
	int i = wxrFind(blk, WXR_FAV, r->id);
	int n = wxrCount(blk, WXR_FAV);

	if (i >= 0)
	{
		removeAt(blk, WXR_FAV, i);
		return WXR_REMOVED;
	}
	if (n >= WXR_FAV_MAX)
	{
		return WXR_FULL;
	}
	put(entry(blk, WXR_FAV, n), r);   /* нове -- у кінець, порядок як додавав */
	blk[1] = (uint8_t)(n + 1);
	return WXR_ADDED;
}

WXR_FAR void wxrRecentPush(uint8_t blk[WXR_BYTES], const wxRoom_t *r)
{
	int n;

	if (r->id[0] == 0)
	{
		return;
	}
	removeAt(blk, WXR_RECENT, wxrFind(blk, WXR_RECENT, r->id));
	n = wxrCount(blk, WXR_RECENT);
	if (n >= maxOf(WXR_RECENT))
	{
		n = maxOf(WXR_RECENT) - 1;   /* найстаріший -- геть */
	}
	if (n > 0)
	{
		memmove(entry(blk, WXR_RECENT, 1), entry(blk, WXR_RECENT, 0), (size_t)(n * WXR_ENTRY));
	}
	put(entry(blk, WXR_RECENT, 0), r);
	blk[2] = (uint8_t)(n + 1);
}

#if defined(STM32F405xx)
WXR_FAR void wxrLoad(uint8_t blk[WXR_BYTES])
{
	if ((codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_WIRESX_ROOMS, blk, WXR_BYTES) == false) || (wxrValid(blk) == false))
	{
		wxrInit(blk);
	}
}

WXR_FAR bool wxrSave(uint8_t blk[WXR_BYTES])
{
	(void)dmrAesEnsureCustomDataRegion();   /* без магії «OpenGD77» (новий кодплаг) запис мовчки не відбувся б -- як у Parrot і «Тон-відгуку» */
	return codeplugSetOpenGD77CustomData(CODEPLUG_CUSTOM_DATA_TYPE_WIRESX_ROOMS, blk, WXR_BYTES);
}
#endif

#endif
