/*
 * Copyright (C) 2019-2025 Roger Clark, VK3KYY / G4KYF
 *                         Daniel Caujolle-Bert, F1RMB
 *
 *
 * Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
 *    in the documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products derived
 *    from this software without specific prior written permission.
 *
 * 4. Use of this source code or binary releases for commercial purposes is strictly forbidden. This includes, without limitation,
 *    incorporation in a commercial product or incorporation into a product or project which allows commercial use.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
 * ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
 * USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */

#include <math.h>
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
#include "hardware/EEPROM.h"
#endif
#include "user_interface/uiGlobals.h"
#if defined(ENABLE_LC_DISTANCE)
#include "functions/lc_distance.h"   // R91C: відстань і азимут до кореспондента за GPS-блоком LC 0x08
#endif
#include "functions/ta_diag.h"   // R88: лише під ENABLE_TA_DIAG
#include "functions/roaming_gate.h"   /* R74: ROAMING_EFFECTIVE() */
#include "user_interface/menuSystem.h"
#include "user_interface/uiUtilities.h"
#if defined(YSF_ENABLED)
#include "functions/ysf.h"
#endif
#include "user_interface/spectrum_icons.h"   // «Від-До» значком у шапці спектра
#include "user_interface/uiEfir.h"   /* «Ефір»: другий вигляд головного екрана */
#if defined(EFIR_ENABLED)
#include "user_interface/languages/efir_ua.h"   /* «Ефір»: фішки шапки спектра (cp1251) */
#endif
#include "user_interface/menu_grid.h"
#include "functions/dmr_data.h"   /* R127-FIX2: dmrDataTxBusy() -- передача даних не рахується «передачею» для екрана */
#include "user_interface/uiLocalisation.h"
#include "hardware/SPI_Flash.h"
#include "functions/trx.h"
#include "functions/rxPowerSaving.h"
#include "functions/dmr_sms.h"
#if defined(APRS_RX)
#include "functions/aprs_mode.h"   // R13: aprsModeMsgBox() -- лічильник непрочитаних APRS у шапці
#include "functions/aprs_msg.h"
#endif
#include "crypto/dmr_aes_hook.h"
#include "crypto/dmr_aes.h"   // DMR_AES_MAX_KEYS (межа діапазону слота ключа на каналі)
#if defined(ENABLE_CALL_REPLAY)
#include "functions/callReplay.h" // callReplayToggleOnSK1() нижче -- гаряча клавіша "Переслухати" (2026-09-19, задача п.6)
#endif
/* R99-TONE: індикатор «Тон-відгук» у шапці. R100: винесено з-під ENABLE_CALL_REPLAY -- у збірці без «Переслухати» (TONEBARE) індикатор
 * мовчки зникав, а з R100 (menuSystem.h сам включає tone_reply.h) не збирався б. */
#include "functions/tone_reply.h"
#if defined(TONE_REPLY_ENABLED)
#include "user_interface/languages/tonereply_ua.h"
#endif

#if defined(ENABLE_AES)
// Істина, поки ПОТОЧНИЙ ВИБРАНИЙ канал налаштований на шифрування (дублює логіку
// hrc6000ResolveAesTxKeyId() з HR-C6000.c для TX-ключа, без потреби її експортувати):
//   байт encrypt каналу 0xFF        -> примусово чисто, іконки нема
//   байт encrypt каналу 1..15       -> конкретний ключ, іконка показується
//   байт encrypt каналу 0 (Inherit) -> іконка показується, лише якщо встановлено глобальний TX-ключ
// На каналі з власним DMR ID слот лежить не в encrypt, а в _UNUSED_2 з міткою -- саме тому
// читаємо через codeplugChannelGetAesKeySlot(), інакше іконка там ніколи б не з'явилась.
int uiChannelHasAesEnabled(void)
{
	uint8_t keyId = dmrAesTxKeyId();

	if (currentChannelData != NULL)
	{
		uint8_t chEnc = codeplugChannelGetAesKeySlot(currentChannelData);

		if (chEnc == 0xFF)
		{
			keyId = 0;
		}
		else if ((chEnc >= 1) && (chEnc < DMR_AES_MAX_KEYS))
		{
			keyId = chEnc;
		}
	}

	return (keyId != 0);
}

// R121-AUDIT: ЄДИНА умова «замок AES у шапці буде намальовано» -- і для самого замка (uiDrawAesEnabledIcon), і для конверта «D ✉ N»
// (headerEnvelopeX, щоб стати ліворуч від замка). Замок малюють екрани каналу й VFO, у т.ч. під час ПЕРЕДАЧІ: uiTxScreen.c::updateScreen()
// перемальовує екран через uiChannelModeUpdateScreen()/uiVFOModeUpdateScreen(), а поточне меню тоді -- UI_TX_SCREEN (до R121 конверт
// у цьому випадку не зсувався й накладався на замок). Не на екрані передачі супутника (його екран замка не малює) і не в спектрі VFO
// (на y=14 -- графік).
bool uiAesLockShown(void)
{
	int menu = menuSystemGetCurrentMenuNumber();
	bool lockScreen = ((menu == UI_CHANNEL_MODE) || (menu == UI_VFO_MODE) ||
			((menu == UI_TX_SCREEN) && (menuSystemGetPreviousMenuNumber() != MENU_SATELLITE)));

	return (lockScreen && (uiVFOModeSweepScanning(true) == false) && (uiChannelHasAesEnabled() != 0));
}

// Замок 10x9, формат XBM (LSB-first, 2 байти на рядок). Жирний двочастинний силует: проста
// порожня дужка (shackle) на суцільному прямокутнику (тіло). Попередній варіант з виїмкою
// під ключ і 2px-ніжками дужки був занадто дрібним, щоб пережити субпіксельне забарвлення
// цього кольорового LCD й розмиття від фотографування -- на око читався як "8" або пляма,
// а не замок. Прибравши виїмку й розширивши тіло на всю ширину іконки, отримуємо два
// однозначні контрастні блоки (відкрита петля зверху, суцільний блок знизу) -- те саме
// спрощення, яке використовують більшість крихітних піктограм "захищено/заблоковано"
// у статус-барах.
static const uint8_t uiAesPadlockBitmap[] = {
	0x78, 0x00,
	0x84, 0x00,
	0x84, 0x00,
	0xFF, 0x03,
	0xFF, 0x03,
	0xFF, 0x03,
	0xFF, 0x03,
	0xFF, 0x03,
	0xFF, 0x03
};
#define UI_AES_PADLOCK_W 10
#define UI_AES_PADLOCK_H 9

// Єдиний виклик малювання, спільний для всіх трьох місць, де перевіряється "чи цей
// канал/виклик зашифровано" (uiUtilityRenderQSOData нижче, плюс екрани очікування в
// uiChannelMode.c / uiVFOMode.c) -- одне місце, де підправити позицію/розмір замість трьох.
// Y=14: смуга RSSI/S-метра (uiUtilityDrawRSSIBarGraph) заповнює ПОВНУ ШИРИНУ y=10..13 на
// кожному періодичному оновленні екрана очікування (кожні ~200 тіків, а не лише при повній
// перемальовці екрана), що непомітно стирало верхні рядки іконки (дужку) щоразу -- тіло
// знизу виживало, бо це оновлення ніколи не чіпає y>=14. Початок з y=14 лежить повністю
// нижче цієї смуги, а 9px висоти закінчуються на y=22 -- на один чистий піксель вище за
// DISPLAY_Y_POS_CONTACT (24).
void uiDrawAesEnabledIcon(void)
{
	if (uiAesLockShown())   // R121-AUDIT: та сама умова, що для конверта «D ✉ N» (headerEnvelopeX)
	{
		displayDrawXBitmap(DISPLAY_SIZE_X - UI_AES_PADLOCK_W - 3, 14, uiAesPadlockBitmap, UI_AES_PADLOCK_W, UI_AES_PADLOCK_H, true);
	}
}
#if defined(DUAL_CHANNEL_ENABLED)
// R97-FIX6: той самий вибір ключа, що в uiChannelHasAesEnabled(), але для переданого запису каналу (картка екрана «Подвійного прийому»)
int uiChannelDataHasAes(CodeplugChannel_t *ch)
{
	uint8_t keyId = dmrAesTxKeyId();
	uint8_t chEnc = codeplugChannelGetAesKeySlot(ch);

	if (chEnc == 0xFF)
	{
		keyId = 0;
	}
	else if ((chEnc >= 1) && (chEnc < DMR_AES_MAX_KEYS))
	{
		keyId = chEnc;
	}

	return (keyId != 0);
}

// Замок 10x9 у заданому місці (колір -- поточний displayThemeApply)
void uiDrawAesIconAt(int16_t x, int16_t y)
{
	displayDrawXBitmap(x, y, uiAesPadlockBitmap, UI_AES_PADLOCK_W, UI_AES_PADLOCK_H, true);
}
#endif
#endif
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#include "interfaces/batteryAndPowerManagement.h"
#include "hardware/radioHardwareInterface.h"
#endif

#if defined(HAS_GPS)
#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#include "interfaces/gps.h"
#endif
#endif
#include "functions/sfr_test.h"   // SFR-UI: напис «SFR» у шапці

#if !defined(SQUARE)
#define SQUARE(a) ((a) * (a))
#endif

static const uint8_t DECOMPRESS_LUT[64] = { ' ', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z', '.' };

#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
static  __attribute__((section(".ccmram")))
#else // MD9600 and MK22
static  __attribute__((section(".data.$RAM2")))
#endif
LinkItem_t callsList[NUM_LASTHEARD_STORED];

static uint32_t dmrIdDataArea_1_Size;
const uint32_t DMRID_HEADER_LENGTH = 0x0C;
const uint32_t DMRID_MEMORY_LOCATION_1 = 0x30000 + FLASH_ADDRESS_OFFSET;
const uint32_t DMRID_MEMORY_LOCATION_2 = 0xB8000 + FLASH_ADDRESS_OFFSET;
uint32_t dmrIDDatabaseMemoryLocation2 = DMRID_MEMORY_LOCATION_2;

static dmrIDsCache_t dmrIDsCache;
static uint32_t lastTG = 0;

volatile uint32_t lastID = 0;// This needs to be volatile as lastHeardClearLastID() is called from an ISR
LinkItem_t *LinkHead = callsList;

DECLARE_SMETER_ARRAY(rssiMeterHeaderBar, DISPLAY_SIZE_X);

#if defined(HAS_COLOURS)
// Блок S-метра (Options>Display, BIT_SHOW_SMETER_IN_HEADER): мітка "S" + смуга в рамці +
// значення в дБм праворуч + рядок шкали "1 3 5 7 9" під смугою, за зразком OpenGD77 RUS.
//
// ЧОМУ ВІН НЕ В ШАПЦІ (перероблено 2026-09-04 за фото з живої рації). Дві попередні спроби
// втиснути блок у шапку провалились, бо там для нього фізично немає місця: між тонкою
// RSSI-смугою (DISPLAY_Y_POS_BAR=10) і рядком позивного (DISPLAY_Y_POS_CONTACT=24) є рівно
// 14px, а смуга з рамкою (6px) плюс рядок цифр (8px) -- це рівно 14px, тобто НУЛЬ проміжку.
// На екрані цифри шкали злипались із великим текстом позивного в суцільну кашу.
//
// Порівняння зі зразком RUS показало, що там S-метр і не в шапці: він стоїть НИЖЧЕ рядка
// балакуна, у власній смузі, з полями зверху й знизу (на скріні порядок такий: шапка ->
// "Россия" -> S-метр -> шкала -> "Pi-Star 3"). У нашій розкладці рівно ця смуга й вільна:
//     y=24..39  рядок позивного/контакту (FONT_SIZE_3, 16px)
//     y=41..63  ВІЛЬНО -- 23px, на живому екрані це та сама біла порожнеча
//     y=64..79  DISPLAY_Y_POS_CHANNEL_FIRST_LINE (назва каналу / "Приватний виклик")
// Тож блок став на y=44..59 -- з проміжком 3px зверху і 4px знизу.
//
// РОЗКЛАДКА ПО X. Пропорції зняті ВИМІРЮВАННЯМ зі скріншотів RUS (вони рівно 2x від
// 160x128, тож координати читаються точно): у них рамка x=7..150, а позначка S9 -- на
// x=121, тобто на 79% ширини рамки. Ту саму пропорцію тримаємо й ми, але рамку за
// проханням користувача розтягнуто на ВЕСЬ екран, а мітку "S" ліворуч прибрано:
//     0..159    рамка на всю ширину, всередині неї:
//                  1..158   заповнення смуги (158px)
//     цифри шкали "1 3 5 7 9" виходять на x = 11/39/67/95/123 (комірки по 6px)
//     значення в дБм -- на рядку шкали праворуч, x=135..158
// ЧОМУ ЗНАЧЕННЯ В дБм НЕ ВСЕРЕДИНІ СМУГИ. На зразку RUS воно вписане в рамку праворуч --
// але там воно накриває позначку S9 (їхній тік S9 на x=121 лежить прямо під написом), тож
// на сильному сигналі перехід кольору "понад S9" не видно взагалі. Плюс користувач прямо
// попросив, щоб літери й цифри не торкались шкали. Тому число перенесено на рядок шкали,
// праворуч від цифр: смуга лишається чистою на всю ширину, S9 завжди видно, а напис нічого
// не перекриває. Ціна -- суфікс "dBm" не влазить (на рядку шкали праворуч від цифри "9"
// вільно лише 29px), тож друкується саме число: у контексті S-метра одиниці однозначні.
// РОЗКЛАДКА ПО Y. Бюджет жорсткий: рядок позивного (DISPLAY_Y_POS_CONTACT=24, FONT_SIZE_3
// заввишки 16) займає 24..39, а рядок 64 -- це вже DISPLAY_Y_POS_CHANNEL_FIRST_LINE. Отже
// увесь блок мусить вміститись у 40..63, і рівно один рядок (40) лишаємо як проміжок від
// позивного. Цифри FONT_SIZE_1 мають фарбу в УСІХ семи рядках 0..6 (перевірено по
// HX8353E_charset_UA.h), тож нижче 57 їх не опустити -- інакше 64-й рядок піде під назву
// каналу. Тому проміжок від поділок відвойовано зверху: блок починається на 41, а не на 42.
//    40         вільно (проміжок від рядка позивного)
//    41..52     рамка (12px): лінії на 41 і 52, нутро 42..51
//    43..50     заповнення смуги (8px) -- по 1px проміжку від обох ліній рамки
//    53..55     поділки: довгі (3px) під 1,3,5,7,9; короткі (2px, 53..54) під парними
//    56         вільно -- проміжок, щоб цифри НЕ торкались поділок
//    57..63     фарба цифр шкали "1 3 5 7 9" і значення в дБм праворуч;
//               рядок 64 -- уже назва каналу, не чіпаємо
#define SMETER_BLOCK_Y                41 // верхня лінія рамки
#define SMETER_BLOCK_H                23 // увесь блок: y=41..63 (рамка + поділки + проміжок + цифри)
#define SMETER_FRAME_X                 0 // рамка на весь екран
#define SMETER_FRAME_W               160 // рамка: x=0..159
#define SMETER_FRAME_H                12 // лінії на y=41 і y=52, нутро 42..51
#define SMETER_BAR_X                   1 // заповнення -- на всю внутрішню ширину рамки
#define SMETER_BAR_WIDTH             158
#define SMETER_BAR_H                   8 // y=43..50: по 1px проміжку від ліній рамки
#define SMETER_BAR_Y                 (SMETER_BLOCK_Y + 2) // 43
#define SMETER_TICK_Y                (SMETER_BLOCK_Y + 12) // 53 -- поділки одразу під рамкою
#define SMETER_TICK_H_MAJOR            3 // під підписаними S (1,3,5,7,9): y=53..55
#define SMETER_TICK_H_MINOR            2 // під парними S (2,4,6,8): y=53..54
#define SMETER_SCALE_Y               (SMETER_BLOCK_Y + 16) // 57 -- фарба цифр 57..63, проміжок на 56
#define SMETER_VALUE_RIGHT           159 // ексклюзивно: значення кінчається на x=158
#define SMETER_VALUE_MIN_X           132 // фарба "9" кінчається на x=128, тож лишається 3px проміжку
#define SMETER_FONT_W                  6 // ширина гліфа FONT_SIZE_1 (font_6x8)
// Центр ФАРБИ цифри всередині 6-піксельної комірки. Не 3 (тобто не SMETER_FONT_W/2):
// у font_6x8 цифри займають стовпці 0..4, а шостий -- міжсимвольний проміжок; "1" займає
// 1..3. Проміряно по HX8353E_charset_UA.h: у ВСІХ цифр 0..9 і в мінуса центр фарби --
// стовпець 2. З відніманням 3 цифра ставала на піксель лівіше за свою поділку.
#define SMETER_GLYPH_INK_CX            2
#define SMETER_FONT_H                  8 // висота комірки (фарба -- 7px, рядки 0..6)
// Останній рядок (по 8px), який треба виштовхнути на LCD, щоб блок оновлювався: y=63 -> 8.
#define SMETER_RENDER_END_ROW        (((SMETER_BLOCK_Y + SMETER_BLOCK_H) + 7) / 8)

// Позиція рівня на смузі, в пікселях від лівого краю заповнення. Замінила
// DECLARE_SMETER_ARRAY: той макрос розтягує S0..S9+60 на всю ширину, через що S9
// опинявся лише на 75% -- а на зразку RUS він на 79%. Тут пропорція задана явно:
//   * S0..S9 (36 дБ) -- рівномірно на SMETER_S9_POS пікселів (79% ширини);
//   * понад S9 -- решта 21% на SMETER_ABOVE_S9_DB (20 дБ), далі впирається в край.
// І смуга, і цифри шкали рахуються ЦІЄЮ САМОЮ функцією, тож кінчик смуги завжди
// приходить точно на відповідну цифру -- це і є "правильний рівень".
#define SMETER_S9_POS                125 // 79% від SMETER_BAR_WIDTH(158) -- як виміряно в RUS
#define SMETER_ABOVE_S9_DB            20 // понад S9 смуга впирається в край на S9+20

static int smeterPixelPos(int dbm)
{
	if (dbm <= SMETER_S0)
	{
		return 0;
	}

	if (dbm <= SMETER_S9)
	{
		return (((dbm - SMETER_S0) * SMETER_S9_POS) / (SMETER_S9 - SMETER_S0));
	}

	int above = CLAMP((dbm - SMETER_S9), 0, SMETER_ABOVE_S9_DB);

	return (SMETER_S9_POS + ((above * (SMETER_BAR_WIDTH - SMETER_S9_POS)) / SMETER_ABOVE_S9_DB));
}

#endif

static uint32_t DMRID_IdLength = 4U;

static uint8_t bufferTA[32] = { 0 };
static uint8_t blocksTA = 0x00;
static bool overrideTA = false;
static bool contactDefinedForTA = false; // lockout TA data storage until a valid DMR ID is received.

#if defined(HAS_COLOURS) || defined(PLATFORM_MD9600)
static struct tm timeAndDate;
//#define ALTERNATES_TIME_AND_BATTERY_DISPLAY 1 // Alternates Time/Battery display
#if defined(ALTERNATES_TIME_AND_BATTERY_DISPLAY)
static ticksTimer_t batOrTimeTimer = { 0, 0 };
static bool         displayTimeInHeader = false;
#endif
#endif

static void announceChannelNameOrVFOFrequency(bool voicePromptWasPlaying, bool announceVFOName);
static void dmrDbTextDecode(uint8_t *compressedBufIn, uint8_t *decompressedBufOut, int compressedSize);

// Set TS manual override
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
// ts: 1, 2, TS_NO_OVERRIDE
void tsSetManualOverride(Channel_t chan, int8_t ts)
{
	uint16_t tsOverride = nonVolatileSettings.tsManualOverride;

	// Clear TS override for given channel
	tsOverride &= ~(0x03 << (2 * ((int8_t)chan)));
	if (ts != TS_NO_OVERRIDE)
	{
		// Set TS override for given channel
		tsOverride |= (ts << (2 * ((int8_t)chan)));
	}

	settingsSet(nonVolatileSettings.tsManualOverride, tsOverride);
}

// Set TS manual override from contact TS override
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
// contact: apply TS override from contact setting
void tsSetFromContactOverride(Channel_t chan, CodeplugContact_t *contact)
{
	if ((contact->reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00)
	{
		tsSetManualOverride(chan, (((contact->reserve1 & CODEPLUG_CONTACT_FLAG_TS_OVERRIDE_TIMESLOT_MASK) >> 1) + 1));
	}
	else
	{
		tsSetManualOverride(chan, TS_NO_OVERRIDE);
	}
}

// Get TS override value
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
// returns (TS + 1, 0 no override)
int8_t tsGetManualOverride(Channel_t chan)
{
	return (nonVolatileSettings.tsManualOverride >> (2 * (int8_t)chan)) & 0x03;
}

// Get manually overridden TS, if any, from currentChannelData
// returns (TS + 1, 0 no override)
int8_t tsGetManualOverrideFromCurrentChannel(void)
{
	Channel_t chan = (((currentChannelData->NOT_IN_CODEPLUG_flag & 0x01) == 0x01) ?
			(((currentChannelData->NOT_IN_CODEPLUG_flag & 0x02) == 0x02) ? CHANNEL_VFO_B : CHANNEL_VFO_A) : CHANNEL_CHANNEL);

	return tsGetManualOverride(chan);
}

// Check if TS is overrode
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
// returns true on overrode for the specified channel
bool tsIsManualOverridden(Channel_t chan)
{
	return (nonVolatileSettings.tsManualOverride & (0x03 << (2 * ((int8_t)chan))));
}

// Keep track of an override when the selected contact has a TS override set
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
void tsSetContactHasBeenOverriden(Channel_t chan, bool isOverriden)
{
	uint16_t tsOverride = nonVolatileSettings.tsManualOverride;

	if (isOverriden)
	{
		tsOverride |= (1 << ((3 * 2) + ((int8_t)chan)));
	}
	else
	{
		tsOverride &= ~(1 << ((3 * 2) + ((int8_t)chan)));
	}

	settingsSet(nonVolatileSettings.tsManualOverride, tsOverride);
}

// Get TS override status, of a selected contact which have a TS override set
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
bool tsIsContactHasBeenOverriddenFromCurrentChannel(void)
{
	Channel_t chan = (((currentChannelData->NOT_IN_CODEPLUG_flag & 0x01) == 0x01) ?
			(((currentChannelData->NOT_IN_CODEPLUG_flag & 0x02) == 0x02) ? CHANNEL_VFO_B : CHANNEL_VFO_A) : CHANNEL_CHANNEL);

	return tsIsContactHasBeenOverridden(chan);
}

// Get manual TS override of the selected contact (which has a TS override set)
// chan: CHANNEL_VFO_A, CHANNEL_VFO_B, CHANNEL_CHANNEL
bool tsIsContactHasBeenOverridden(Channel_t chan)
{
	return (nonVolatileSettings.tsManualOverride >> ((3 * 2) + (int8_t)chan)) & 0x01;
}

bool isQSODataAvailableForCurrentTalker(void)
{
	LinkItem_t *item = NULL;
	uint32_t rxID = HRC6000GetReceivedSrcId();

	// We're in digital mode, RXing, and current talker is already at the top of last heard list,
	// hence immediately display complete contact/TG info on screen
	if ((trxTransmissionEnabled == false) && ((trxGetMode() == RADIO_MODE_DIGITAL) && (rxID != 0) && (lastID != 0) && (HRC6000GetReceivedTgOrPcId() != 0)) &&
			(audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF)
			&& HRC6000CheckTalkGroupFilter() &&
			(((item = lastHeardFindInList(rxID)) != NULL) && (item == LinkHead)))
	{
		return true;
	}

	return false;
}

#if 0
int alignFrequencyToStep(int freq, int step)
{
	int r = freq % step;

	return (r ? freq + (step - r) : freq);
}
#endif

/*
 * Remove space at the end of the array, and return pointer to first non space character
 */
char *chomp(char *str)
{
	char *sp = str, *ep = str;

	while (*ep != '\0')
	{
		ep++;
	}

	// Spaces at the end
	while (ep > str)
	{
		if (*ep == '\0')
		{
		}
		else if (*ep == ' ')
		{
			*ep = '\0';
		}
		else
		{
			break;
		}

		ep--;
	}

	// Spaces at the beginning
	while (*sp == ' ')
	{
		sp++;
	}

	return sp;
}

int32_t getFirstSpacePos(const char *str)
{
	char *p = (char *)str;

	while(*p != '\0')
	{
		if (*p == ' ')
		{
			return (p - str);
		}

		p++;
	}

	return -1;
}

// dest has to be SCREEN_LINE_BUFFER_SIZE length, minimum.
void getCallsignOnly(char *dest, const char *src)
{
	if (strlen(src) >= 5)
	{
		int32_t  cpos;

		cpos = getFirstSpacePos(src);

		if ((cpos == -1) || (cpos > SCREEN_LINE_BUFFER_SIZE - 2))
		{
			cpos = (SCREEN_LINE_BUFFER_SIZE - 1);
		}

		memcpy(dest, src, cpos);
		dest[cpos] = 0;
	}
	else
	{
		size_t len = strlen(src);

		memcpy(dest, src, len);
		dest[len] = 0;
	}
}

void lastHeardInitList(void)
{
	LinkHead = callsList;

	for(int i = 0; i < NUM_LASTHEARD_STORED; i++)
	{
		callsList[i].id = 0;
		callsList[i].talkGroupOrPcId = 0;
		callsList[i].contact[0] = 0;
		callsList[i].talkgroup[0] = 0;
		callsList[i].talkerAlias[0] = 0;
		callsList[i].locationLat = NAN;
		callsList[i].locationLon = NAN;
		callsList[i].time = 0;
		callsList[i].receivedTS = 0;
		callsList[i].dmrMode = DMR_MODE_AUTO;
		callsList[i].rxAGCGain = 0U;

		if (i == 0)
		{
			callsList[i].prev = NULL;
		}
		else
		{
			callsList[i].prev = &callsList[i - 1];
		}

		if (i < (NUM_LASTHEARD_STORED - 1))
		{
			callsList[i].next = &callsList[i + 1];
		}
		else
		{
			callsList[i].next = NULL;
		}
	}

	uiDataGlobal.lastHeardCount = 0;
}

LinkItem_t *lastHeardFindInList(uint32_t id)
{
	LinkItem_t *item = LinkHead;

	while (item->next != NULL)
	{
		if (item->id == id)
		{
			// found it
			return item;
		}
		item = item->next;
	}
	return NULL;
}

// returns pointer to maidenheadBuffer
uint8_t *coordsToMaidenhead(uint8_t *maidenheadBuffer, double latitude, double longitude)
{
	double l, l2;
	uint8_t c;

	l = longitude;

	for (uint8_t i = 0; i < 2; i++)
	{
		l = l / ((i == 0) ? 20.0 : 10.0) + 9.0;
		c = (uint8_t) l;
		maidenheadBuffer[0 + i] = c + 'A';
		l2 = c;
		l -= l2;
		l *= 10.0;
		c = (uint8_t) l;
		maidenheadBuffer[2 + i] = c + '0';
		l2 = c;
		l -= l2;
		l *= 24.0;
		c = (uint8_t) l;
		maidenheadBuffer[4 + i] = c + 'A';

#if 0
		if (extended)
		{
			l2 = c;
			l -= l2;
			l *= 10.0;
			c = (uint8_t) l;
			maidenheadBuffer[6 + i] = c + '0';
			l2 = c;
			l -= l2;
			l *= 24.0;
			c = (uint8_t) l;
			maidenheadBuffer[8 + i] = c + (extended ? 'A' : 'a');
			l2 = c;
			l -= l2;
			l *= 10.0;
			c = (uint8_t) l;
			maidenheadBuffer[10 + i] = c + '0';
			l2 = c;
			l -= l2;
			l *= 24.0;
			c = (uint8_t) l;
			maidenheadBuffer[12 + i] = c + (extended ? 'A' : 'a');
		}
#endif

		l = latitude;
	}

#if 0
	maidenheadBuffer[extended ? 14 : 6] = '\0';
#else
	maidenheadBuffer[6] = '\0';
#endif

	return maidenheadBuffer;
}

static void buildMaidenHead(char *maidenheadBuffer, uint32_t intPartLat, uint32_t decPartLat, bool isSouthern, uint32_t intPartLon, uint32_t decPartLon, bool isWestern)
{
	double latitude = intPartLat + (decPartLat * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32_DOUBLE);
	double longitude = intPartLon + (decPartLon * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32_DOUBLE);

	if (isSouthern)
	{
		latitude *= -1;
	}

	if (isWestern)
	{
		longitude *= -1;
	}

	coordsToMaidenhead((uint8_t *)maidenheadBuffer, latitude, longitude);
}

void buildLocationAndMaidenheadStrings(char *locationBufferOrNull, char *maidenheadBufferOrNull, bool locIsValid)
{
	if (locIsValid)
	{
		bool southernHemisphere = ((nonVolatileSettings.location.lat & 0x80000000) != 0);
		bool westernHemisphere  = ((nonVolatileSettings.location.lon & 0x80000000) != 0);
		uint32_t intPartLat     = (nonVolatileSettings.location.lat & 0x7FFFFFFF) >> 23;
		uint32_t decPartLat     = (nonVolatileSettings.location.lat & 0x7FFFFF);
		uint32_t intPartLon     = (nonVolatileSettings.location.lon & 0x7FFFFFFF) >> 23;
		uint32_t decPartLon     = (nonVolatileSettings.location.lon & 0x7FFFFF);

		if (maidenheadBufferOrNull)
		{
			buildMaidenHead(maidenheadBufferOrNull, intPartLat, decPartLat, southernHemisphere, intPartLon, decPartLon, westernHemisphere);
		}

		if (locationBufferOrNull)
		{
			snprintf(locationBufferOrNull, LOCATION_TEXT_BUFFER_SIZE, "%02u.%04u%c %03u.%04u%c",
					intPartLat, decPartLat/10, currentLanguageGetSymbol(southernHemisphere ? SYMBOLS_SOUTH : SYMBOLS_NORTH),
					intPartLon, decPartLon/10, currentLanguageGetSymbol(westernHemisphere ? SYMBOLS_WEST : SYMBOLS_EAST));
		}
	}
	else
	{
		if (locationBufferOrNull)
		{
			snprintf(locationBufferOrNull, LOCATION_TEXT_BUFFER_SIZE, "%s", "??.???? ???.????");
		}

		if (maidenheadBufferOrNull)
		{
			maidenheadBufferOrNull[0] = 0;
		}
	}
}

double latLonFixed24ToDouble(uint32_t fixedVal)
{
	// Bit 23 is the sign
	// Bits 22 to 15 (8 bits) are the integer part
	// Lower 15 bits are the decimal.
	double intPart = (fixedVal & 0x7FFFFF) >> 15;
	double decimalPart = (fixedVal & 0x7FFF);
	double result = (intPart + (decimalPart * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_24_DOUBLE));

	return ((fixedVal & 0x800000) ? -result : result);
}

uint32_t latLonDoubleToFixed24(double value)
{
	double intPart;
	int decimalPart = abs((int)(modf(value, &intPart) * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_24));
	uint32_t fixedVal = (abs((int)intPart) << 15) + decimalPart;

	if (value < 0.0)
	{
		fixedVal |= 0x800000;// set MSB to indicate negative number
	}

	return fixedVal;
}

double latLonFixed32ToDouble(uint32_t fixedVal)
{
	// MS bit is the sign
	// Bits 30 to 23 (8 bits) are the integer part
	// Lower 23 bits are the fixed point to the right of the point.
	double intPart = (fixedVal & 0x7FFFFFFF) >> 23;
	double decimalPart = (fixedVal & 0x7FFFFF);
	double result = (intPart + (decimalPart * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32_DOUBLE));

	return ((fixedVal & 0x80000000) ? -result : result);
}

uint32_t latLonDoubleToFixed32(double value)
{
	double intPart;
	int decimalPart = abs((int)(modf(value, &intPart) * LOCATION_DECIMAL_PART_MULIPLIER_FIXED_32));
	uint32_t fixedVal = (abs((int)intPart) << 23) + decimalPart;

	if (value < 0.0)
	{
		fixedVal |= 0x80000000;// set MSB to indicate negative number
	}

	return fixedVal;
}

double distanceToLocation(double latitude, double longitude)
{
	return distanceBetweenTwoCoords(latitude, longitude, settingsLocationGetLatitude(), settingsLocationGetLongitude(), true);
}

double distanceBetweenTwoCoords(double lat1, double lon1, double lat2, double lon2, bool inKm)
{
	// returns distance in meters between two positions, both specified
	// as signed decimal-degrees latitude and longitude. Uses great-circle
	// distance computation for hypothetical sphere of radius 6372795 meters.
	// Because Earth is no exact sphere, rounding errors may be up to 0.5%.
	// Courtesy of Maarten Lamers

	double mToKm = (inKm ? 1E-3 : 1E0);

	double delta = ((lon1 - lon2) * DEG_TO_RAD);
	double sdlon = sin(delta);
	double cdlon = cos(delta);
	lat1 = (lat1 * DEG_TO_RAD);
	lat2 = (lat2 * DEG_TO_RAD);
	double slat1 = sin(lat1);
	double clat1 = cos(lat1);
	double slat2 = sin(lat2);
	double clat2 = cos(lat2);
	delta = (clat1 * slat2) - (slat1 * clat2 * cdlon);
	delta = SQUARE(delta);
	delta += SQUARE(clat2 * sdlon);
	delta = sqrt(delta);
	double denom = (slat1 * slat2) + (clat1 * clat2 * cdlon);
	delta = atan2(delta, denom);

	return ((delta * 6372795) * mToKm);
}

double courseTo(double lat1, double lon1, double lat2, double lon2)
{
	// returns course in degrees (North=0, West=270) from position 1 to position 2,
	// both specified as signed decimal-degrees latitude and longitude.
	// Because Earth is no exact sphere, calculated course may be off by a tiny fraction.
	// Courtesy of Maarten Lamers
	double dlon = ((lon2 - lon1) * DEG_TO_RAD);
	lat1 = (lat1 * DEG_TO_RAD);
	lat2 = (lat2 * DEG_TO_RAD);
	double a1 = sin(dlon) * cos(lat2);
	double a2 = sin(lat1) * cos(lat2) * cos(dlon);
	a2 = cos(lat1) * sin(lat2) - a2;
	a2 = atan2(a1, a2);

	if (a2 < 0.0)
	{
		a2 += TWO_PI;
	}

	return (a2 * RAD_TO_DEG);
}

static double roundPosition(double val)
{
	return ((double)((int)((val * 10000) + ((val > 0 ) ? 0.5 : -0.5)))) / 10000;
}

static void decodeGPSPosition(uint8_t *data, double *latitude, double *longitude)
{
#if 0
	uint8_t errorI = (data[2U] & 0x0E) >> 1U;
	const char* error;
	switch (errorI) {
	case 0U:
		error = "< 2m";
		break;
	case 1U:
		error = "< 20m";
		break;
	case 2U:
		error = "< 200m";
		break;
	case 3U:
		error = "< 2km";
		break;
	case 4U:
		error = "< 20km";
		break;
	case 5U:
		error = "< 200km";
		break;
	case 6U:
		error = "> 200km";
		break;
	default:
		error = "not known";
		break;
	}
#endif

	int32_t longitudeI = ((data[2U] & 0x01U) << 31) | (data[3U] << 23) | (data[4U] << 15) | (data[5U] << 7);
	longitudeI >>= 7;

	int32_t latitudeI = (data[6U] << 24) | (data[7U] << 16) | (data[8U] << 8);
	latitudeI >>= 8;


	double lon = ((double)longitudeI * 360.0F) / 33554432.0F;
	double lat = ((double)latitudeI  * 180.0F) / 16777216.0F;

	*longitude = roundPosition(lon);
	*latitude =  roundPosition(lat);
}

static uint8_t decodeTA(uint8_t *dest, uint8_t destLen, uint8_t *talkerAlias)
{
	uint8_t TAformat = (talkerAlias[0] >> 6U) & 0x03U;
	uint8_t TAsize   = (talkerAlias[0] >> 1U) & 0x1FU;

	*dest = 0;

	switch (TAformat)
	{
		case 0U:		// 7 bit
			{
				uint8_t *b = &talkerAlias[0];
				uint8_t t1 = 0U, t2 = 0U, c = 0U;

				memset(dest, 0x00U, destLen);

				for (uint8_t i = 0U; (i < 32U) && (t2 < TAsize); i++)
				{
					for (int8_t j = 7; j >= 0; j--)
					{
						c = (c << 1U) | (b[i] >> j);

						if (++t1 == 7U)
						{
							if (i > 0U)
							{
								dest[t2++] = c & 0x7FU;
							}

							t1 = 0U;
							c = 0U;
						}
					}
				}
				dest[TAsize] = 0;
			}
			break;

		case 1U:		// ISO 8 bit
		case 2U:		// UTF8
			memcpy(dest, talkerAlias + 1U, (destLen - 1));
			break;

		case 3U:		// UTF16 poor man's conversion
			{
				uint8_t t2 = 0U;

				memset(dest, 0x00U, destLen);

				for (uint8_t i = 0U; (i < 15U) && (t2 < TAsize); i++)
				{
					if (talkerAlias[2U * i + 1U] == 0)
					{
						dest[t2++] = talkerAlias[2U * i + 2U];
					}
					else
					{
						dest[t2++] = '?';
					}
				}
				dest[TAsize] = 0;
			}
			break;
	}

	return (strlen((char *)dest));
}

void lastHeardClearLastID(void)
{
	memset(bufferTA, 0, 32);// Clear any TA data in TA buffer (used for decode)
	blocksTA = 0x00;
	overrideTA = false;
	contactDefinedForTA = false;
	lastID = 0;
}

static void updateLHItem(LinkItem_t *item)
{
	static const int bufferLen = 33; // displayChannelNameOrRxFrequency() use 6x8 font
	char buffer[bufferLen];// buffer passed to the DMR ID lookup function, needs to be large enough to hold worst case text length that is returned. Currently 16+1
	dmrIdDataStruct_t currentRec;

	if ((item->talkGroupOrPcId >> 24) == PC_CALL_FLAG)
	{
		// Its a Private call
		switch (nonVolatileSettings.contactDisplayPriority)
		{
			case CONTACT_DISPLAY_PRIO_CC_DB_TA:
			case CONTACT_DISPLAY_PRIO_TA_CC_DB:
				if (contactIDLookup(item->id, CONTACT_CALLTYPE_PC, buffer))
				{
					snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", buffer);
				}
				else
				{
					dmrIDLookup(item->id, &currentRec);
					snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", currentRec.text);
				}
				break;

			case CONTACT_DISPLAY_PRIO_DB_CC_TA:
			case CONTACT_DISPLAY_PRIO_TA_DB_CC:
				if (dmrIDLookup(item->id, &currentRec))
				{
					snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", currentRec.text);
				}
				else
				{
					if (contactIDLookup(item->id, CONTACT_CALLTYPE_PC, buffer))
					{
						snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", buffer);
					}
					else
					{
						snprintf(item->contact, SCREEN_LINE_BUFFER_SIZE, "%s", currentRec.text);
					}
				}
				break;
		}

		if (item->talkGroupOrPcId != (trxDMRID | (PC_CALL_FLAG << 24)))
		{
			if (contactIDLookup(item->talkGroupOrPcId & 0x00FFFFFF, CONTACT_CALLTYPE_PC, buffer))
			{
				snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s", buffer);
			}
			else
			{
				dmrIDLookup(item->talkGroupOrPcId & 0x00FFFFFF, &currentRec);
				snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s", currentRec.text);
			}
		}
	}
	else
	{
		// TalkGroup
		if (contactIDLookup(item->talkGroupOrPcId, CONTACT_CALLTYPE_TG, buffer))
		{
			snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s", buffer);
		}
		else
		{
			if ((item->talkGroupOrPcId & 0x00FFFFFF) == ALL_CALL_VALUE)
			{
				snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s", UI_SAFE_STR(currentLanguage->all_call));
			}
			else
			{
				snprintf(item->talkgroup, SCREEN_LINE_BUFFER_SIZE, "%s %u", UI_SAFE_STR(currentLanguage->tg), (item->talkGroupOrPcId & 0x00FFFFFF));
			}
		}

		switch (nonVolatileSettings.contactDisplayPriority)
		{
			case CONTACT_DISPLAY_PRIO_CC_DB_TA:
			case CONTACT_DISPLAY_PRIO_TA_CC_DB:
				if (contactIDLookup(item->id, CONTACT_CALLTYPE_PC, buffer))
				{
					snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", buffer);
				}
				else
				{
					dmrIDLookup((item->id & 0x00FFFFFF), &currentRec);
					snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", currentRec.text);
				}
				break;

			case CONTACT_DISPLAY_PRIO_DB_CC_TA:
			case CONTACT_DISPLAY_PRIO_TA_DB_CC:
				if (dmrIDLookup((item->id & 0x00FFFFFF), &currentRec))
				{
					snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", currentRec.text);
				}
				else
				{
					if (contactIDLookup(item->id, CONTACT_CALLTYPE_PC, buffer))
					{
						snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", buffer);
					}
					else
					{
						snprintf(item->contact, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "%s", currentRec.text);
					}
				}
				break;
		}
	}
}

void lastHeardClearWorkingTAData(void)
{
	memset(bufferTA, 0, 32);// Clear any TA data in TA buffer (used for decode)
	blocksTA = 0x00;
	overrideTA = false;
	contactDefinedForTA = false;
}

#if defined(YSF_ENABLED)
/* YSF: id запису з позивного (FNV-1a, 24 біти) -- той самий позивний завжди той самий запис */
#define LH_YSF_FAR __attribute__((section(".sfr_test_text")))   /* після кодека: вікно до кодека майже повне */
static LH_YSF_FAR uint32_t ysfLhId(const char *call)
{
	uint32_t h = 2166136261U;

	while (*call)
	{
		h = (h ^ (uint8_t)*call++) * 16777619U;
	}
	return (YSF_LH_ID_BASE | (h & 0x00FFFFFFU));
}

LH_YSF_FAR void lastHeardAddYsf(const char *call, uint8_t dgid)
{
	if ((call == NULL) || (call[0] == 0) || (LinkHead == NULL))
	{
		return;
	}

	uint32_t id = ysfLhId(call);
	LinkItem_t *item = lastHeardFindInList(id);

	if (item == NULL)
	{
		/* новий: останній запис списку стає першим (як у DMR) */
		item = LinkHead;
		if (uiDataGlobal.lastHeardCount < NUM_LASTHEARD_STORED)
		{
			uiDataGlobal.lastHeardCount++;
		}
		while (item->next != NULL)
		{
			item = item->next;
		}
		(item->prev)->next = NULL;
		LinkHead->prev = item;
		item->next = LinkHead;
		item->prev = NULL;
		LinkHead = item;
		memset(item->contact, 0, sizeof(item->contact));
		memset(item->talkgroup, 0, sizeof(item->talkgroup));
		memset(item->talkerAlias, 0, sizeof(item->talkerAlias));
		snprintf(item->contact, sizeof(item->contact), "%s", call);
		item->id = id;
		item->receivedTS = 0;
		item->dmrMode = DMR_MODE_DMO;
		item->rxAGCGain = 0;
	}
	else if (item != LinkHead)
	{
		LinkItem_t *next = item->next;

		item->prev->next = next;
		if (next != NULL)
		{
			next->prev = item->prev;
		}
		item->next = LinkHead;
		LinkHead->prev = item;
		item->prev = NULL;
		LinkHead = item;
	}
	item->talkGroupOrPcId = (((uint32_t)YSF_LH_FLAG << 24) | dgid);
	snprintf(item->talkgroup, sizeof(item->talkgroup), "DG-ID %u", (unsigned)dgid);
	item->locationLat = NAN;   /* позиція -- лише з цього виклику */
	item->locationLon = NAN;
	item->time = ticksGetMillis();
	lastID = 0;   /* наступний виклик DMR -- як новий */
}

#if defined(YSF_GM_ENABLED)
/* Group Monitor: як виклик, але підпис «GM DG-ID n» -- це маяк, не голос */
LH_YSF_FAR void lastHeardAddYsfGm(const char *call, uint8_t dgid)
{
	lastHeardAddYsf(call, dgid);
	if ((LinkHead != NULL) && (LinkHead->id == ysfLhId(call)))
	{
		snprintf(LinkHead->talkgroup, sizeof(LinkHead->talkgroup), "GM DG-ID %u", (unsigned)dgid);
		LinkHead->receivedTS = LH_YSF_GM_MARK;   /* лишається й після голосу: екран GM показує учасника далі */
	}
}
#endif

LH_YSF_FAR void lastHeardSetYsfPos(const char *call, double lat, double lon)
{
	LinkItem_t *item = ((call != NULL) && (call[0] != 0) && (LinkHead != NULL)) ? lastHeardFindInList(ysfLhId(call)) : NULL;

	if (item != NULL)
	{
		item->locationLat = lat;
		item->locationLon = lon;
	}
}
#endif

bool lastHeardListUpdate(uint8_t *dmrDataBuffer, bool forceOnHotspot)
{
	uint32_t talkGroupOrPcId = (dmrDataBuffer[0] << 24) + (dmrDataBuffer[3] << 16) + (dmrDataBuffer[4] << 8) + (dmrDataBuffer[5] << 0);

	if ((HRC6000GetReceivedTgOrPcId() != 0) || forceOnHotspot)
	{
		if (dmrDataBuffer[0] == TG_CALL_FLAG || dmrDataBuffer[0] == PC_CALL_FLAG)
		{
			uint32_t id = (dmrDataBuffer[6] << 16) + (dmrDataBuffer[7] << 8) + (dmrDataBuffer[8] << 0);

			if ((id != 0) && (talkGroupOrPcId != 0))
			{
				if (id != lastID)
				{
					lastHeardClearWorkingTAData();

					lastID = id;

					LinkItem_t *item = lastHeardFindInList(id);

					// Already in the list
					if (item != NULL)
					{
#if defined(LC_DISTANCE)
						// R91C: новий виклик відомого абонента -- координати попереднього виклику не показувати (нові прийдуть у блоці LC 0x08 цього виклику)
						item->locationLat = NAN;
						item->locationLon = NAN;
#endif
						if (item->talkGroupOrPcId != talkGroupOrPcId)
						{
							item->talkGroupOrPcId = talkGroupOrPcId; // update the TG in case they changed TG
							updateLHItem(item);
						}

						item->time = ticksGetMillis();
						lastTG = talkGroupOrPcId;
						dmrRxAGCrxPeakAverage = (float)item->rxAGCGain;

						if (item == LinkHead)
						{
							uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;// flag that the display needs to update
							contactDefinedForTA = true;
							return true;// already at top of the list
						}
						else
						{
							// not at top of the list
							// Move this item to the top of the list
							LinkItem_t *next = item->next;
							LinkItem_t *prev = item->prev;

							// set the previous item to skip this item and link to 'items' next item.
							prev->next = next;

							if (item->next != NULL)
							{
								// not the last in the list
								next->prev = prev;// backwards link the next item to the item before us in the list.
							}

							item->next = LinkHead;// link our next item to the item at the head of the list

							LinkHead->prev = item;// backwards link the hold head item to the item moving to the top of the list.

							item->prev = NULL;// change the items prev to NULL now we are at teh top of the list
							LinkHead = item;// Change the global for the head of the link to the item that is to be at the top of the list.
							if (item->talkGroupOrPcId != 0)
							{
								uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;// flag that the display needs to update
							}
						}
					}
					else
					{
						// Not in the list
						item = LinkHead;// setup to traverse the list from the top.

						if (uiDataGlobal.lastHeardCount < NUM_LASTHEARD_STORED)
						{
							uiDataGlobal.lastHeardCount++;
						}

						// need to use the last item in the list as the new item at the top of the list.
						// find last item in the list
						while(item->next != NULL)
						{
							item = item->next;
						}
						//item is now the last

						(item->prev)->next = NULL;// make the previous item the last

						LinkHead->prev = item;// set the current head item to back reference this item.
						item->next = LinkHead;// set this items next to the current head
						LinkHead = item;// Make this item the new head

						item->id = id;
						item->talkGroupOrPcId = talkGroupOrPcId;
						item->time = ticksGetMillis();
						item->receivedTS = (dmrMonitorCapturedTS != -1) ? dmrMonitorCapturedTS : trxGetDMRTimeSlot();
						item->dmrMode = currentRadioDevice->trxDMRModeRx;
						dmrRxAGCrxPeakAverage = DMR_RX_AGC_DEFAULT_PEAK_SAMPLES;
						item->rxAGCGain = (uint16_t)dmrRxAGCrxPeakAverage;
						lastTG = talkGroupOrPcId;

						memset(item->contact, 0, sizeof(item->contact)); // Clear contact's datas
						memset(item->talkgroup, 0, sizeof(item->talkgroup));
						memset(item->talkerAlias, 0, sizeof(item->talkerAlias));
						item->locationLat = NAN;
						item->locationLon = NAN;

						updateLHItem(item);

						if (item->talkGroupOrPcId != 0)
						{
							uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;// flag that the display needs to update
						}
					}

					contactDefinedForTA = true;
				}
				else // update TG even if the DMRID did not change
				{
					LinkItem_t *item = lastHeardFindInList(id);

					if (lastTG != talkGroupOrPcId)
					{
						if (item != NULL)
						{
							// Already in the list
							item->talkGroupOrPcId = talkGroupOrPcId;// update the TG in case they changed TG
							updateLHItem(item);
							item->time = ticksGetMillis();
						}

						lastTG = talkGroupOrPcId;
						lastHeardClearWorkingTAData();
					}

					item->receivedTS = (dmrMonitorCapturedTS != -1) ? dmrMonitorCapturedTS : trxGetDMRTimeSlot();// Always update this in case the TS changed.
					item->dmrMode = currentRadioDevice->trxDMRModeRx;
					contactDefinedForTA = true;
				}
			}
		}
		else
		{
			if (contactDefinedForTA)
			{
				// Data contains the Talker Alias Data
				uint8_t blockID = (forceOnHotspot ? dmrDataBuffer[0] : DMR_frame_buffer[0]);

				if (blockID >= 4)
				{
					blockID -= 4; // shift the blockID for maths reasons

					if (blockID < 4) // ID 0x04..0x07: TA
					{

						// Already stored first byte in block TA Header has changed, lets clear other blocks too
						if ((blockID == 0) && ((blocksTA & (1 << blockID)) != 0) &&
								(bufferTA[0] != (forceOnHotspot ? dmrDataBuffer[2] : DMR_frame_buffer[2])))
						{
							blocksTA &= ~(1 << 0);

							// Clear all other blocks if they're already stored
							if ((blocksTA & (1 << 1)) != 0)
							{
								blocksTA &= ~(1 << 1);
								memset(bufferTA + 7, 0, 7); // Clear 2nd TA block
							}
							if ((blocksTA & (1 << 2)) != 0)
							{
								blocksTA &= ~(1 << 2);
								memset(bufferTA + 14, 0, 7); // Clear 3rd TA block
							}
							if ((blocksTA & (1 << 3)) != 0)
							{
								blocksTA &= ~(1 << 3);
								memset(bufferTA + 21, 0, 7); // Clear 4th TA block
							}
							overrideTA = true;
						}

						// We don't already have this TA block
						if ((blocksTA & (1 << blockID)) == 0)
						{
							static const uint8_t blockLen = 7;
							uint32_t blockOffset = blockID * blockLen;

							blocksTA |= (1 << blockID);

							if ((blockOffset + blockLen) < sizeof(bufferTA))
							{
								memcpy(bufferTA + blockOffset, (void *)(forceOnHotspot ? &dmrDataBuffer[2] : &DMR_frame_buffer[2]), blockLen);

								// Format and length infos are available, we can decode now
								if (bufferTA[0] != 0x0)
								{
									uint8_t bufferTADest[32];
									uint8_t taLen = 0U;

									if ((taLen = decodeTA(&bufferTADest[0], sizeof(bufferTADest), &bufferTA[0])) > 0)
									{
										// TAs doesn't match, update contact and screen.
										if (overrideTA || (taLen > strlen((const char *)&LinkHead->talkerAlias)))
										{
											memcpy(&LinkHead->talkerAlias, &bufferTADest[0], 31);// Brandmeister seems to send callsign as 6 chars only

											if ((blocksTA & (1 << 1)) != 0) // we already received the 2nd TA block, check for 'DMR ID:'
											{
												char *p = NULL;

												// Get rid of 'DMR ID:xxxxxxx' part of the TA, sent by BM
												if (((p = strstr(&LinkHead->talkerAlias[0], "DMR ID:")) != NULL) || ((p = strstr(&LinkHead->talkerAlias[0], "DMR I")) != NULL))
												{
													*p = 0;
												}
											}

#if defined(TA_DIAG)
											taDiagFwText(LinkHead->talkerAlias);   // R88: що саме отримав декодер прошивки (лише читання)
#endif
											overrideTA = false;
											uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;
										}
									}
								}
							}
						}
					}
					else if (blockID == 4) // ID 0x08: GPS
					{
						double longitude, latitude;
						decodeGPSPosition((uint8_t *)(forceOnHotspot ? &dmrDataBuffer[0] : &DMR_frame_buffer[0]), &latitude,&longitude);

						if ((LinkHead->locationLat != latitude) || (LinkHead->locationLon != longitude))
						{
							LinkHead->locationLat = latitude;
							LinkHead->locationLon = longitude;

							// If we received the location but no TA text, then insert ID:xxxxx so that the rest of the QSO display system works and displays the maindenhead
							if (LinkHead->talkerAlias[0] == 0x00)
							{
								snprintf(LinkHead->talkerAlias, 16, "ID:%u", LinkHead->id);
							}

							uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA_UPDATE;
						}
					}
				}
			}
		}
	}

	return true;
}

static bool dmrIDReadContactInFlash(uint32_t contactOffset, uint8_t *data, uint32_t len)
{
	uint32_t address;

	if (contactOffset >= dmrIdDataArea_1_Size)
	{
		address = dmrIDDatabaseMemoryLocation2 + (contactOffset - dmrIdDataArea_1_Size);
	}
	else
	{
		address = DMRID_MEMORY_LOCATION_1 + DMRID_HEADER_LENGTH + contactOffset;
	}

	return SPI_Flash_read(address, data, len);
}

void dmrIDCacheInit(void)
{
	uint8_t headerBuf[32];

	dmrIDCacheClear();
	memset(&headerBuf, 0, sizeof(headerBuf));

	SPI_Flash_read(DMRID_MEMORY_LOCATION_1, headerBuf, DMRID_HEADER_LENGTH);

	// Break backward compatibility with old "ID{N,n} tag, as we had too
	// much problems with corrupted database.
	if ((headerBuf[0] != 'I') || (headerBuf[1] != 'd') )
	{
		return;
	}

	if (headerBuf[2] == 'N' || headerBuf[2] == 'n')
	{
		DMRID_IdLength = 3U;// default is 4
		if (headerBuf[2] == 'n')
		{
			dmrIDDatabaseMemoryLocation2 = VOICE_PROMPTS_FLASH_HEADER_ADDRESS; // overwrite the VP
		}
	}

	dmrIDsCache.contactLength = (uint8_t)headerBuf[3] - 0x4a;
	// Check that data in DMR ID DB does not have a larger record size than the code has
	if (dmrIDsCache.contactLength > sizeof(dmrIdDataStruct_t))
	{
		return;
	}

	dmrIDsCache.entries = ((uint32_t)headerBuf[8] | (uint32_t)headerBuf[9] << 8 | (uint32_t)headerBuf[10] << 16 | (uint32_t)headerBuf[11] << 24);

	// Size of number of complete DMR ID records for the first storage location
	dmrIdDataArea_1_Size = (dmrIDsCache.contactLength * ((0x40000 - DMRID_HEADER_LENGTH) / dmrIDsCache.contactLength));

	if (dmrIDsCache.entries > 0)
	{
		dmrIdDataStruct_t dmrIDContact;

		// Set Min and Max IDs boundaries
		// First available ID

		dmrIDContact.id = 0;
		dmrIDReadContactInFlash(0, (uint8_t *)&dmrIDContact, DMRID_IdLength);
		dmrIDsCache.slices[0] = dmrIDContact.id;

		// Last available ID
		dmrIDContact.id = 0;
		dmrIDReadContactInFlash((dmrIDsCache.contactLength * (dmrIDsCache.entries - 1)), (uint8_t *)&dmrIDContact, DMRID_IdLength);
		dmrIDsCache.slices[ID_SLICES - 1] = dmrIDContact.id;

		if (dmrIDsCache.entries > MIN_ENTRIES_BEFORE_USING_SLICES)
		{
			dmrIDsCache.IDsPerSlice = dmrIDsCache.entries / (ID_SLICES - 1);

			for (uint8_t i = 0; i < (ID_SLICES - 2); i++)
			{
				dmrIDContact.id = 0;
				dmrIDReadContactInFlash((dmrIDsCache.contactLength * ((dmrIDsCache.IDsPerSlice * i) + dmrIDsCache.IDsPerSlice)), (uint8_t *)&dmrIDContact, DMRID_IdLength);
				dmrIDsCache.slices[i + 1] = dmrIDContact.id;
			}
		}
	}
}

void dmrIDCacheClear(void)
{
	memset(&dmrIDsCache, 0, sizeof(dmrIDsCache_t));
}

uint32_t dmrIDCacheGetCount(void)
{
	return dmrIDsCache.entries;
}

static void dmrDbTextDecode(uint8_t *decompressedBufOut, uint8_t *compressedBufIn, int compressedSize)
{
	uint8_t *outPtr = decompressedBufOut;
	uint8_t cb1, cb2, cb3;
	int d = 0;
	do
	{
		cb1 = compressedBufIn[d++];
		*outPtr++ = DECOMPRESS_LUT[cb1 >> 2];//A
		if (d == compressedSize)
		{
			break;
		}
		cb2 = compressedBufIn[d++];
		*outPtr++ = DECOMPRESS_LUT[((cb1 & 0x03) << 4) + (cb2 >> 4)];//B
		if (d == compressedSize)
		{
			break;
		}
		cb3 = compressedBufIn[d++];
		*outPtr++ = DECOMPRESS_LUT[((cb2 & 0x0F) << 2) + (cb3 >> 6)];//C
		*outPtr++ = DECOMPRESS_LUT[cb3 & 0x3F];//D

	} while (d < compressedSize);

	// algorithm can result in a extra space at the end of the decompressed string
	// so trim the string
	uint32_t l = (outPtr - decompressedBufOut);
	if (l)
	{
		uint8_t *p = ((decompressedBufOut + l) - 1);
		while ((p >= decompressedBufOut) && (*p == ' '))
		{
			*p-- = 0;
		}
	}
}

bool dmrIDLookup(uint32_t targetId, dmrIdDataStruct_t *foundRecord)
{
	uint32_t targetIdBCD;

	if (DMRID_IdLength == 4U)
	{
		targetIdBCD = int2bcd(targetId);
	}
	else
	{
		targetIdBCD = targetId;
	}

	if ((dmrIDsCache.entries > 0) && (targetIdBCD >= dmrIDsCache.slices[0]) && (targetIdBCD <= dmrIDsCache.slices[ID_SLICES - 1]))
	{
		uint32_t startPos = 0;
		uint32_t endPos = dmrIDsCache.entries - 1;
		uint32_t curPos;

		// Contact's text length == (dmrIDsCache.contactLength - DMRID_IdLength) aren't NULL terminated,
		// so clearing the whole destination array is mandatory
		memset(foundRecord->text, 0, sizeof(foundRecord->text));

		uint8_t compressedBuf[MAX_DMR_ID_CONTACT_TEXT_LENGTH];// worst case length with no compression

		if (dmrIDsCache.entries > MIN_ENTRIES_BEFORE_USING_SLICES) // Use slices
		{
			for (uint8_t i = 0; i < ID_SLICES - 1; i++)
			{
				// Check if ID is in slices boundaries, with a special case for the last slice as [ID_SLICES - 1] is the last ID
				if ((targetIdBCD >= dmrIDsCache.slices[i]) &&
						((i == ID_SLICES - 2) ? (targetIdBCD <= dmrIDsCache.slices[i + 1]) : (targetIdBCD < dmrIDsCache.slices[i + 1])))
				{
					// targetID is the min slice limit, don't go further
					if (targetIdBCD == dmrIDsCache.slices[i])
					{
						foundRecord->id = dmrIDsCache.slices[i];

						if (dmrIDReadContactInFlash((dmrIDsCache.contactLength * (dmrIDsCache.IDsPerSlice * i)) + DMRID_IdLength, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength)))
						{
							if (DMRID_IdLength == 3U)
							{
								dmrDbTextDecode((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
							}
							else
							{
								memcpy((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
							}
							return true;
						}
						else
						{
							goto spiReadFailure;
						}
					}

					startPos = dmrIDsCache.IDsPerSlice * i;
					endPos = (i == ID_SLICES - 2) ? (dmrIDsCache.entries - 1) : dmrIDsCache.IDsPerSlice * (i + 1);

					break;
				}
			}
		}
		else // Not enough contact to use slices
		{
			bool isMin;

			// Check if targetID is equal to the first or the last in the IDs list
			if ((isMin = (targetIdBCD == dmrIDsCache.slices[0])) || (targetIdBCD == dmrIDsCache.slices[ID_SLICES - 1]))
			{
				foundRecord->id = dmrIDsCache.slices[(isMin ? 0 : (ID_SLICES - 1))];

				if (dmrIDReadContactInFlash((dmrIDsCache.contactLength * (dmrIDsCache.IDsPerSlice * (isMin ? 0 : (ID_SLICES - 1)))) + DMRID_IdLength, (uint8_t *) &compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength)))
				{
					if (DMRID_IdLength == 3U)
					{
						dmrDbTextDecode((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
					}
					else
					{
						memcpy((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
					}

					return true;
				}
				else
				{
					goto spiReadFailure;
				}
			}
		}

		// Look for the ID now
		while (startPos <= endPos)
		{
			curPos = (startPos + endPos) >> 1;

			foundRecord->id = 0;

			if (dmrIDReadContactInFlash((dmrIDsCache.contactLength * curPos), (uint8_t *)foundRecord, DMRID_IdLength))
			{
				if (foundRecord->id < targetIdBCD)
				{
					startPos = curPos + 1;
				}
				else if (foundRecord->id > targetIdBCD)
				{
					endPos = curPos - 1;
				}
				else
				{
					dmrIDReadContactInFlash((dmrIDsCache.contactLength * curPos) + DMRID_IdLength, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));

					if (DMRID_IdLength == 3U)
					{
						dmrDbTextDecode((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
					}
					else
					{
						memcpy((uint8_t *)foundRecord->text, (uint8_t *)&compressedBuf, (dmrIDsCache.contactLength - DMRID_IdLength));
					}

					return true;
				}
			}
			else
			{
				goto spiReadFailure;
			}
		}
	}

	spiReadFailure:
	snprintf(foundRecord->text, MAX_DMR_ID_CONTACT_TEXT_LENGTH, "ID:%d", targetId);
	return false;
}

bool contactIDLookup(uint32_t id, ContactCalltype_t calltype, char *buffer)
{
	CodeplugContact_t contact;
	int8_t manTS = tsGetManualOverrideFromCurrentChannel();

	int contactIndex = codeplugContactIndexByTGorPC((id & 0x00FFFFFF), calltype, &contact,
			((monitorModeData.isEnabled && (dmrMonitorCapturedTS != -1)) ? (dmrMonitorCapturedTS + 1) :
			(manTS ? manTS : (trxGetDMRTimeSlot() + 1))));

	if (contactIndex != -1)
	{
		codeplugUtilConvertBufToDisplayString(contact.name, buffer, 16);
		return true;
	}

	return false;
}

static void displayChannelNameOrRxFrequency(char *buffer, size_t maxLen)
{
	if (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE)
	{
#if defined(PLATFORM_MD9600)
		if (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_OUT_OF_BAND) != 0)
		{
			snprintf(buffer, maxLen, "%s", currentLanguage->out_of_band);
		}
		else
#endif
		{
			codeplugUtilConvertBufToDisplayString(currentChannelData->name, buffer, 16);
			displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
		}
	}
	else
	{
		int val_before_dp = currentChannelData->rxFreq / 100000;
		int val_after_dp = currentChannelData->rxFreq - val_before_dp * 100000;

		snprintf(buffer, maxLen, "%d.%05d MHz", val_before_dp, val_after_dp);
		displayThemeApply(THEME_ITEM_FG_RX_FREQ, THEME_ITEM_BG);
	}

	uiUtilityDisplayInformation(buffer, DISPLAY_INFO_ZONE, -1);
}

static void displaySplitOrSpanText(uint8_t y, char *text)
{
	if (text != NULL)
	{
		uint8_t len = strlen(text);
#if defined(HAS_COLOURS)
		bool dblHeight = UI_USES_DOUBLE_HEIGHT();
#else
		const bool dblHeight = false;
#endif

		if (len == 0)
		{
			return;
		}
		else if (len <= 16)
		{
			displayPrintCenteredDoubleHeight(y, text, FONT_SIZE_3, dblHeight);
		}
		else
		{
			uint8_t nLines = len / 21 + (((len % 21) != 0) ? 1 : 0);

			if (nLines > 2)
			{
				nLines = 2;
				len = 42; // 2 lines max.
			}

			if (nLines > 1)
			{
				char buffer[MAX_DMR_ID_CONTACT_TEXT_LENGTH]; // to fit 2 * 21 chars + NULL, but needs larger

				memcpy(buffer, text, len + 1);
				buffer[len + 1] = 0;

				char *p = buffer + 20;

				// Find a space backward
				while ((*p != ' ') && (p > buffer))
				{
					p--;
				}

#if defined(PLATFORM_RD5R)
				y -= 6; // Avoid to write the 2nd line off the screen
#endif

				uint8_t rest = (uint8_t)((buffer + strlen(buffer)) - p) - ((*p == ' ') ? 1 : 0);

				// rest is too long, just split the line in two chunks
				if (rest > 21)
				{
					char c = buffer[21];

					buffer[21] = 0;

					displayPrintCenteredDoubleHeight(y, chomp(buffer), FONT_SIZE_1, dblHeight); // 2 pixels are saved, could center

					buffer[21] = c;

					displayPrintCenteredDoubleHeight(y + (dblHeight ? (FONT_SIZE_1_HEIGHT * 2) : FONT_SIZE_1_HEIGHT), chomp(buffer + 21), FONT_SIZE_1, dblHeight);
				}
				else
				{
					*p = 0;

					displayPrintCenteredDoubleHeight(y, chomp(buffer), FONT_SIZE_1, dblHeight);
					displayPrintCenteredDoubleHeight(y + (dblHeight ? (FONT_SIZE_1_HEIGHT * 2) : FONT_SIZE_1_HEIGHT), chomp(p + 1), FONT_SIZE_1, dblHeight);
				}
			}
			else // One line of 21 chars max
			{
				displayPrintCenteredDoubleHeight(y
#if ! defined(PLATFORM_RD5R)
						+ 4
#endif
						, text, FONT_SIZE_1, dblHeight);
			}
		}
	}
}

/*
 * Try to extract callsign and extra text from TA or DMR ID data, then display that on
 * two lines, if possible.
 * We don't care if extra text is larger than 16 chars, ucPrint*() functions cut them.
 *.
 */

static void displayContactTextInfos(char *text, size_t maxLen, bool isFromTalkerAlias)
{
#if defined(EFIR_ENABLED)
	if (efirCaptureText(text))
	{
		return;   // «Ефір»: позивний/ім'я малює efirFinish()
	}
#endif
	// Max for TalkerAlias is 37: TA 27 (in 7bit format) + ' [' + 6 (Maidenhead)  + ']' + NULL
	// Max for DMRID Database is MAX_DMR_ID_CONTACT_TEXT_LENGTH (50 + NULL)
	char buffer[MAX_DMR_ID_CONTACT_TEXT_LENGTH];

	displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);

	if (strlen(text) >= 5 && isFromTalkerAlias) // if it's Talker Alias and there is more text than just the callsign, split across 2 lines
	{
		char    *pbuf;
		int32_t  cpos;

		// User prefers to not span the TA info over two lines, check it that could fit
		if ((nonVolatileSettings.splitContact == SPLIT_CONTACT_SINGLE_LINE_ONLY) ||
				((nonVolatileSettings.splitContact == SPLIT_CONTACT_AUTO) && (strlen(text) <= 16)))
		{
			memcpy(buffer, text, 16);
			buffer[16] = 0;
			uiUtilityDisplayInformation(chomp(buffer), DISPLAY_INFO_CHANNEL, -1);
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
			displayChannelNameOrRxFrequency(buffer, (sizeof(buffer) / sizeof(buffer[0])));
			displayThemeResetToDefault();
			return;
		}

		if ((cpos = getFirstSpacePos(text)) != -1)
		{
			// Callsign found
			memcpy(buffer, text, cpos);
			buffer[cpos] = 0;

			uiUtilityDisplayInformation(chomp(buffer), DISPLAY_INFO_CHANNEL, -1);
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);

			memcpy(buffer, text + (cpos + 1), (maxLen - (cpos + 1)));
			buffer[(maxLen - (cpos + 1))] = 0;

			pbuf = chomp(buffer);

			if (strlen(pbuf))
			{
				displaySplitOrSpanText(DISPLAY_Y_POS_CHANNEL_SECOND_LINE, pbuf);
			}
			else
			{
				displayChannelNameOrRxFrequency(buffer, (sizeof(buffer) / sizeof(buffer[0])));
			}
		}
		else
		{
			// No space found, use a chainsaw
			memcpy(buffer, text, 16);
			buffer[16] = 0;
			uiUtilityDisplayInformation(chomp(buffer), DISPLAY_INFO_CHANNEL, -1);
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);

			memcpy(buffer, text + 16, (maxLen - 16));
			buffer[(strlen(text) - 16)] = 0;

			pbuf = chomp(buffer);

			if (strlen(pbuf))
			{
				displaySplitOrSpanText(DISPLAY_Y_POS_CHANNEL_SECOND_LINE, pbuf);
			}
			else
			{
				displayChannelNameOrRxFrequency(buffer, (sizeof(buffer) / sizeof(buffer[0])));
			}
		}
	}
	else
	{
		memcpy(buffer, text, 16);
		buffer[16] = 0;
		uiUtilityDisplayInformation(chomp(buffer), DISPLAY_INFO_CHANNEL, -1);
		displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
		displayChannelNameOrRxFrequency(buffer, (sizeof(buffer) / sizeof(buffer[0])));
	}

	displayThemeResetToDefault();
}

#if defined(LC_DISTANCE)
// R92: підпис "ім'я [відстань]" у шапці виклику + стрілка напрямку до кореспондента. Умови (ті самі для будь-якого джерела імені -- TA, "ID:", кодплаг, БД DMR ID):
// власна позиція задана (settingsLocationIsValid), координати кореспондента прийнято в ЦЬОМУ виклику (locationLat <= 90: NaN = нема; очищається на початку виклику, R91C)
// і придатні (lcDistLabel). false -- нічого не намальовано (викликач друкує як у стоку).
static bool qsoShowNameWithDistance(const char *name)
{
	char     label[LC_DIST_LABEL_SIZE];
	char     text[MAX_DMR_ID_CONTACT_TEXT_LENGTH]; // = розмір contact: displayContactTextInfos() копіює до maxLen байтів у свій буфер такого ж розміру
	uint16_t bearing = 0;
	bool     bearingKnown = false;

	if ((LinkHead->locationLat <= 90) && settingsLocationIsValid() &&
			lcDistLabel(label, sizeof(label), true, settingsLocationGetLatitude(), settingsLocationGetLongitude(), LinkHead->locationLat, LinkHead->locationLon, &bearing, &bearingKnown))
	{
		// увесь рядок -- до 42 символів (2 рядки по 21 у displaySplitOrSpanText(), далі вона відсікає): довге ім'я обрізається з хвоста, підпис лишається видимим
		snprintf(text, sizeof(text), "%.*s [%s]", (int)(42U - strlen(label) - 3U), name, label);

		lcDistRow_t row = lcDistLabelRow(strlen(text), (nonVolatileSettings.splitContact == SPLIT_CONTACT_SINGLE_LINE_ONLY), (nonVolatileSettings.splitContact == SPLIT_CONTACT_AUTO));

		displayContactTextInfos(text, sizeof(text), true);

		if (bearingKnown && (row != LC_ROW_NONE))
		{
#if defined(HAS_COLOURS)
			const int16_t rowH = FONT_SIZE_3_HEIGHT * (UI_USES_DOUBLE_HEIGHT() ? 2 : 1);
#else
			const int16_t rowH = FONT_SIZE_3_HEIGHT;
#endif
			lcDistArrow_t a;
			lcDistSpan_t  tail;
			lcDistSpan_t  above;

			// R98-FIX3 Г: стрілка одразу після «[відстань]» у тому самому рядку (раніше -- праве поле рядка, x=147..156)
			if (lcDistLabelTail(text, (nonVolatileSettings.splitContact == SPLIT_CONTACT_SINGLE_LINE_ONLY), (nonVolatileSettings.splitContact == SPLIT_CONTACT_AUTO),
					(rowH > FONT_SIZE_3_HEIGHT), DISPLAY_SIZE_X, uiUtilityChannelFirstLineY(), DISPLAY_Y_POS_CHANNEL_SECOND_LINE, &tail, &above) == false)
			{
				return true;
			}

			lcDistArrowAfter(&a, &tail, &above, DISPLAY_SIZE_X, bearing);

			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
			displayFillTriangle(a.g.tx, a.g.ty, a.g.lx, a.g.ly, a.g.nx, a.g.ny, true);   // наконечник (R93): два залиті трикутники з виїмкою
			displayFillTriangle(a.g.tx, a.g.ty, a.g.rx, a.g.ry, a.g.nx, a.g.ny, true);
			displayDrawLine(a.g.tx, a.g.ty, a.g.lx, a.g.ly, true);                      // контур: без пропусків уздовж осі
			displayDrawLine(a.g.lx, a.g.ly, a.g.nx, a.g.ny, true);
			displayDrawLine(a.g.nx, a.g.ny, a.g.rx, a.g.ry, true);
			displayDrawLine(a.g.rx, a.g.ry, a.g.tx, a.g.ty, true);
			displayThemeResetToDefault();
		}

		return true;
	}

	return false;
}
#endif

void uiUtilityDisplayInformation(const char *str, displayInformation_t line, int8_t yOverride)
{
#if defined(EFIR_ENABLED)
	if (efirCapture(str, line))
	{
		return;   // «Ефір»: рядок забрано, тіло екрана малює efirFinish()
	}
#endif
	bool inverted = false;
#if defined(HAS_COLOURS)
	bool dblHeight = UI_USES_DOUBLE_HEIGHT();
#else
	const bool dblHeight = false;
#endif

	switch (line)
	{
		case DISPLAY_INFO_CONTACT_INVERTED:
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
#if defined(PLATFORM_RD5R) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
			displayFillRect(0, DISPLAY_Y_POS_CONTACT
#if defined(PLATFORM_RD5R)
					+ 1
#endif
					, DISPLAY_SIZE_X, (MENU_ENTRY_HEIGHT * (dblHeight ? 2 : 1)), false);
#else
			displayClearRows(2, 4, true);
#endif
			inverted = true;
		case DISPLAY_INFO_CONTACT:
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
			displayPrintCoreDoubleHeight(0, ((yOverride == -1) ? (DISPLAY_Y_POS_CONTACT + V_OFFSET) : yOverride), str, FONT_SIZE_3, TEXT_ALIGN_CENTER, inverted, dblHeight);
			break;

		case DISPLAY_INFO_CONTACT_OVERRIDE_FRAME:
			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT, THEME_ITEM_BG);
			displayDrawRect(0, ((yOverride == -1) ? DISPLAY_Y_POS_CONTACT : yOverride), DISPLAY_SIZE_X, (OVERRIDE_FRAME_HEIGHT * (dblHeight ? 2 : 1)), true);
			break;

		case DISPLAY_INFO_CHANNEL_INVERTED:
			displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
			inverted = true;
			{
#if defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				displayFillRect(0, ((yOverride == -1) ? uiUtilityChannelFirstLineY() : yOverride), DISPLAY_SIZE_X, (OVERRIDE_FRAME_HEIGHT * (dblHeight ? 2 : 1)), false);
#else
				int row = ((yOverride == -1) ? uiUtilityChannelFirstLineY() : yOverride)/8;
				displayClearRows(row, row + 2, true);
#endif
			}
		case DISPLAY_INFO_CHANNEL:
#if defined(HAS_COLOURS)
			if (! displayThemeIsForegroundColourEqualTo(THEME_ITEM_FG_CHANNEL_CONTACT_INFO)) // displayContactTextInfos() override theme color
			{
				displayThemeApply(THEME_ITEM_FG_CHANNEL_NAME, THEME_ITEM_BG);
			}
#endif
			displayPrintCoreDoubleHeight(0, ((yOverride == -1) ? uiUtilityChannelFirstLineY() : yOverride), str, FONT_SIZE_3, TEXT_ALIGN_CENTER, inverted, dblHeight);
			break;

		case DISPLAY_INFO_CHANNEL_DETAILS:
		{
			static const int bufLen = 24;
			char buf[bufLen];
			char *p = buf;
			int radioMode = trxGetMode();

			if (radioMode == RADIO_MODE_ANALOG)
			{
				CodeplugCSSTypes_t type = codeplugGetCSSType(currentChannelData->rxTone);

				p += snprintf(p, bufLen, "Rx:");

				if (type == CSS_TYPE_CTCSS)
				{
					p += snprintf(p, bufLen - (p - buf), "%d.%dHz", currentChannelData->rxTone / 10 , currentChannelData->rxTone % 10);
				}
				else if (type & CSS_TYPE_DCS)
				{
					p += dcsPrintf(p, bufLen - (p - buf), NULL, currentChannelData->rxTone);
				}
				else
				{
					p += snprintf(p, bufLen - (p - buf), "%s", currentLanguage->none);
				}

				p += snprintf(p, bufLen - (p - buf), "|Tx:");

				type = codeplugGetCSSType(currentChannelData->txTone);
				if (type == CSS_TYPE_CTCSS)
				{
					p += snprintf(p, bufLen - (p - buf), "%d.%dHz", currentChannelData->txTone / 10 , currentChannelData->txTone % 10);
				}
				else if (type & CSS_TYPE_DCS)
				{
					p += dcsPrintf(p, bufLen - (p - buf), NULL, currentChannelData->txTone);
				}
				else
				{
					p += snprintf(p, bufLen - (p - buf), "%s", currentLanguage->none);
				}

				displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
				displayPrintCenteredDoubleHeight(DISPLAY_Y_POS_CSS_INFO, buf, FONT_SIZE_1, dblHeight);

				p = buf;
				p += snprintf(p, bufLen, "SQL:%d%%", 5 * (((currentChannelData->sql == 0) ? nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]] : currentChannelData->sql) - 1));
			}
			else
			{
				// Digital
				uint32_t PCorTG = ((nonVolatileSettings.overrideTG != 0) ? nonVolatileSettings.overrideTG : codeplugContactGetPackedId(&currentContactData));

				p = buf;
				p += snprintf(p, bufLen, "%s %u",
						(((PCorTG >> 24) == PC_CALL_FLAG) ? currentLanguage->pc : currentLanguage->tg),
						(PCorTG & 0xFFFFFF));
			}

#if (defined(CPU_MK22FN512VLL12) || defined(PLATFORM_MD9600))
			displayPrintCentered(((radioMode == RADIO_MODE_DIGITAL) ? (DISPLAY_Y_POS_CSS_INFO + (FONT_SIZE_2_HEIGHT / 2)) : DISPLAY_Y_POS_SQL_INFO), buf, ((radioMode == RADIO_MODE_DIGITAL) ? FONT_SIZE_2 : FONT_SIZE_1));
#else
			displayPrintCenteredDoubleHeight(((radioMode == RADIO_MODE_DIGITAL) ? DISPLAY_Y_POS_CSS_INFO : (DISPLAY_Y_POS_SQL_INFO + (dblHeight ? (FONT_SIZE_3_HEIGHT / 2): 0))), buf, ((radioMode == RADIO_MODE_DIGITAL) ? FONT_SIZE_3 : FONT_SIZE_1), dblHeight);
#endif
		}
		break;

		case DISPLAY_INFO_TX_TIMER:
			displayThemeApply(THEME_ITEM_FG_TX_COUNTER, THEME_ITEM_BG);
			displayPrintCentered(((yOverride == -1) ? DISPLAY_Y_POS_TX_TIMER : yOverride), str, FONT_SIZE_4);
			break;

		case DISPLAY_INFO_ZONE:
			{
				bool distanceEnabled = (((uiDataGlobal.Scan.active == false) || (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED))) &&
						((ROAMING_EFFECTIVE() != ROAMING_OFF) && (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) == false)));
				bool displayingZone = (yOverride == -2);

				if (displayingZone)
				{
					if (distanceEnabled)
					{
						displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
#if defined(HAS_COLOURS)
						displayDrawRoundRect(5, (DISPLAY_Y_POS_ZONE - 3), (DISPLAY_SIZE_X - 10), (8 + 2 + 3), 3, true);
#else
						displayFillRect(0, (DISPLAY_Y_POS_ZONE - 2), DISPLAY_SIZE_X,
								(8 + 2
#if ! defined(PLATFORM_RD5R)
										+ 2
#endif
								), false);
#endif
					}

					displayThemeApply(THEME_ITEM_FG_ZONE_NAME, THEME_ITEM_BG);
				}

#if defined(HAS_COLOURS)
				displayPrintCentered(DISPLAY_Y_POS_ZONE, str, FONT_SIZE_1);
#else
				displayPrintCore(0, DISPLAY_Y_POS_ZONE, str, FONT_SIZE_1, TEXT_ALIGN_CENTER, (displayingZone && distanceEnabled));
#endif
			}
			break;
	}

	displayThemeResetToDefault();
}

void uiUtilityRenderQSODataAndUpdateScreen(void)
{
#if defined(DUAL_CHANNEL_ENABLED)
	// R98-FIX1 В1: таймер ~2 с після клавіші ТГ/режиму (uiChannelMode.c, uiUtilities.c) малював би стокову шапку + дані QSO
	// поверх екрана «Подвійного прийому» (S-метр/артефакти). У режимі -- лише власний екран режиму.
	if ((menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE) && uiChannelModeDualScreenShown())
	{
		uiChannelModeUpdateScreen(0);
		return;
	}
#endif
	if (isQSODataAvailableForCurrentTalker())
	{
#if defined(EFIR_ENABLED)
		bool efir = efirResume();
#endif
		displayClearBuf();
		uiUtilityRenderHeader(false, false, false);
		uiUtilityRenderQSOData();
#if defined(EFIR_ENABLED)
		if (efir)
		{
			efirFinish(true);
		}
#endif
		displayRender();
	}
}

void uiUtilityRenderQSOData(void)
{
	displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);

	uiDataGlobal.receivedPcId = 0x00; //reset the received PcId

	/*
	 * Note.
	 * When using Brandmeister reflectors. TalkGroups can be used to select reflectors e.g. TG 4009, and TG 5000 to check the connnection
	 * Under these conditions Brandmeister seems to respond with a message via a private call even if the command was sent as a TalkGroup,
	 * and this caused the Private Message acceptance system to operate.
	 * Brandmeister seems respond on the same ID as the keyed TG, so the code
	 * (LinkHead->id & 0xFFFFFF) != (trxTalkGroupOrPcId & 0xFFFFFF)  is designed to stop the Private call system tiggering in these instances
	 *
	 * FYI. Brandmeister seems to respond with a TG value of the users on ID number,
	 * but I thought it was safer to disregard any PC's from IDs the same as the current TG
	 * rather than testing if the TG is the user's ID, though that may work as well.
	 */
	if (HRC6000GetReceivedTgOrPcId() != 0)
	{
		if ((LinkHead->talkGroupOrPcId >> 24) == PC_CALL_FLAG) // &&  (LinkHead->id & 0xFFFFFF) != (trxTalkGroupOrPcId & 0xFFFFFF))
		{
			// Its a Private call
			displayPrintCentered(16, LinkHead->contact, FONT_SIZE_3);

			displayPrintCentered(uiUtilityChannelFirstLineY(), currentLanguage->private_call, FONT_SIZE_3);

			if (LinkHead->talkGroupOrPcId != (trxDMRID | (PC_CALL_FLAG << 24)))
			{
				uiUtilityDisplayInformation((((LinkHead->talkGroupOrPcId & 0x00FFFFFF) == ALL_CALL_VALUE) ? currentLanguage->all_call : LinkHead->talkgroup), DISPLAY_INFO_ZONE, -1);
				displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
				displayPrintAt(1, DISPLAY_Y_POS_ZONE, "=>", FONT_SIZE_1);
			}
		}
		else
		{
			// Group call
			bool different = (((LinkHead->talkGroupOrPcId & 0xFFFFFF) != trxTalkGroupOrPcId ) ||
					(((currentRadioDevice->trxDMRModeRx != DMR_MODE_DMO) && (dmrMonitorCapturedTS != -1)) && (dmrMonitorCapturedTS != trxGetDMRTimeSlot())) ||
					(trxGetDMRColourCode() != currentChannelData->txColor));

			uiUtilityDisplayInformation(LinkHead->talkgroup, different ? DISPLAY_INFO_CONTACT_INVERTED : DISPLAY_INFO_CONTACT, -1);

			// If voice prompt feedback is enabled. Play a short beep to indicate the inverse video display showing the TG / TS / CC does not match the current Tx config
			if (different && nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_LEVEL_2)
			{
				soundSetMelody(MELODY_RX_TGTSCC_WARNING_BEEP);
			}

			displayThemeApply(THEME_ITEM_FG_CHANNEL_CONTACT_INFO, THEME_ITEM_BG);
			switch (nonVolatileSettings.contactDisplayPriority)
			{
				case CONTACT_DISPLAY_PRIO_CC_DB_TA:
				case CONTACT_DISPLAY_PRIO_DB_CC_TA:
					// No contact found in codeplug and DMRIDs, use TA as fallback, if any.
					if ((strncmp(LinkHead->contact, "ID:", 3) == 0) && (LinkHead->talkerAlias[0] != 0x00))
					{
						if (LinkHead->locationLat <= 90)
						{
#if defined(LC_DISTANCE)
							// R91C/R92: власна позиція задана і координати прийняті в цьому виклику -- замість Maidenhead відстань і стрілка напрямку
							if (qsoShowNameWithDistance(LinkHead->talkerAlias) == false)
#endif
							{
								char tmpBufferTA[37]; // TA + ' [' + Maidenhead + ']' + NULL

								memset(tmpBufferTA, 0, sizeof(tmpBufferTA));
								char maidenheadBuffer[8];

								coordsToMaidenhead((uint8_t *)maidenheadBuffer, LinkHead->locationLat, LinkHead->locationLon);
								snprintf(tmpBufferTA, sizeof(tmpBufferTA), "%s [%s]", LinkHead->talkerAlias, maidenheadBuffer);
								displayContactTextInfos(tmpBufferTA, sizeof(tmpBufferTA), true);
							}
						}
						else
						{
							displayContactTextInfos(LinkHead->talkerAlias, sizeof(LinkHead->talkerAlias), !(nonVolatileSettings.splitContact == SPLIT_CONTACT_SINGLE_LINE_ONLY));
						}
					}
					else
					{
#if defined(LC_DISTANCE)
						// R92: ім'я з кодплагу/БД DMR ID -- той самий підпис відстані, якщо прийнято координати (стоково тут Maidenhead не друкувався)
						if (qsoShowNameWithDistance(LinkHead->contact) == false)
#endif
						{
							displayContactTextInfos(LinkHead->contact, sizeof(LinkHead->contact), !(nonVolatileSettings.splitContact == SPLIT_CONTACT_SINGLE_LINE_ONLY));
						}
					}
					break;

				case CONTACT_DISPLAY_PRIO_TA_CC_DB:
				case CONTACT_DISPLAY_PRIO_TA_DB_CC:
					// Talker Alias have the priority here
					if (LinkHead->talkerAlias[0] != 0x00)
					{
						if (LinkHead->locationLat <= 90)
						{
#if defined(LC_DISTANCE)
							// R91C/R92: власна позиція задана і координати прийняті в цьому виклику -- замість Maidenhead відстань і стрілка напрямку
							if (qsoShowNameWithDistance(LinkHead->talkerAlias) == false)
#endif
							{
								char tmpBufferTA[37]; // TA + ' [' + Maidenhead + ']' + NULL

								memset(tmpBufferTA, 0, sizeof(tmpBufferTA));
								char maidenheadBuffer[8];

								coordsToMaidenhead((uint8_t *)maidenheadBuffer, LinkHead->locationLat, LinkHead->locationLon);
								snprintf(tmpBufferTA, sizeof(tmpBufferTA), "%s [%s]", LinkHead->talkerAlias, maidenheadBuffer);
								displayContactTextInfos(tmpBufferTA, sizeof(tmpBufferTA), true);
							}
						}
						else
						{
							displayContactTextInfos(LinkHead->talkerAlias, sizeof(LinkHead->talkerAlias), !(nonVolatileSettings.splitContact == SPLIT_CONTACT_SINGLE_LINE_ONLY));
						}
					}
					else // No TA, then use the one extracted from Codeplug or DMRIdDB
					{
#if defined(LC_DISTANCE)
						// R92: те саме для гілки без TA
						if (qsoShowNameWithDistance(LinkHead->contact) == false)
#endif
						{
							displayContactTextInfos(LinkHead->contact, sizeof(LinkHead->contact), !(nonVolatileSettings.splitContact == SPLIT_CONTACT_SINGLE_LINE_ONLY));
						}
					}
					break;
			}
		}
	}

#if defined(ENABLE_AES)
#if defined(EFIR_ENABLED)
	if (efirIsActive() == false)   // «Ефір»: замок -- фішка в рядку стану
#endif
	uiDrawAesEnabledIcon();
#endif

	displayThemeResetToDefault();
}

#if defined(APRS_RX) || (defined(ENABLE_AES) && defined(ENABLE_DMR_DATA))
// R15: один конверт для лічильників непрочитаних і SMS DMR, і APRS -- вигляд ідентичний, відрізняє лише літера ліворуч
// від корпуса: "D" (DMR) / "A" (APRS). Розкладка: літера (6) + 1 + конверт (13) + 2 + число (6 на цифру).
// msgEnvelopeWidth() дає повну ширину блока, щоб DMR міг притиснути його до правого краю.
#define MSG_ENV_LETTER_W   6
#define MSG_ENV_BODY_W     13
#define MSG_ENV_BODY_H     9
#if defined(DUAL_CHANNEL_ENABLED)
// R98-FIX11 А2: конверти шапки -- на висоті замка AES (y=14..22, uiDrawAesEnabledIcon): однакові верх і низ. Змінено конверт, а не замок: замок лишається
// на стоковому місці, а конверт перестає торкатися поля позивного (нижній рядок корпуса був y=24 = DISPLAY_Y_POS_CONTACT, R98-FIX10). y=14 -- нижче
// RSSI-смуги (y=10..13), яку періодичне оновлення шапки (заливка y=0..13) не зачіпає.
#define MSG_ENV_Y          (DISPLAY_Y_POS_BAR + 4)
#endif

#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
static int16_t msgEnvelopeWidth(unsigned count)
{
	return (int16_t)(MSG_ENV_LETTER_W + 1 + MSG_ENV_BODY_W + 2 + ((count > 9U) ? 12 : 6));
}
#endif

static void drawMsgEnvelope(int16_t x, int16_t y, char letter, unsigned count)
{
	char nb[4];
	char lt[2];
	int16_t ex = (int16_t)(x + MSG_ENV_LETTER_W + 1);

	snprintf(nb, sizeof nb, "%u", (count > 99U) ? 99U : count);
	lt[0] = letter;
	lt[1] = 0;

#if defined(DUAL_CHANNEL_ENABLED)
	// R98-FIX11 А2: «чорнило» шрифту 6x8 -- 7 рядків (0..6), корпус -- 9; текст на 1 px нижче верху корпуса -- по центру (1 px зверху й знизу), як у картках DW
	displayPrintCore(x, (y + 1), lt, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);          // літера: A -- APRS, D -- DMR
	displayDrawRect(ex, y, MSG_ENV_BODY_W, MSG_ENV_BODY_H, true);                  // корпус конверта
	displayDrawLine(ex, y, ex + 6, y + 4, true);                                   // клапан (ліва частина)
	displayDrawLine(ex + 12, y, ex + 6, y + 4, true);                              // клапан (права частина)
	displayPrintCore(ex + MSG_ENV_BODY_W + 2, (y + 1), nb, FONT_SIZE_1, TEXT_ALIGN_LEFT, false); // число
#else
	displayPrintCore(x, y, lt, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);               // літера: A -- APRS, D -- DMR
	displayDrawRect(ex, y, MSG_ENV_BODY_W, MSG_ENV_BODY_H, true);                  // корпус конверта
	displayDrawLine(ex, y, ex + 6, y + 4, true);                                   // клапан (ліва частина)
	displayDrawLine(ex + 12, y, ex + 6, y + 4, true);                              // клапан (права частина)
	displayPrintCore(ex + MSG_ENV_BODY_W + 2, y, nb, FONT_SIZE_1, TEXT_ALIGN_LEFT, false); // число
#endif
}
#endif

#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)   // R122-AUDITFIX Р2-4: і без DUAL_CHANNEL_ENABLED (там конверт так само накладався на замок)
// R98-FIX11 А1: порядок значків звичайного екрана -- «D ✉ N» ліворуч, замок AES крайній праворуч (стокове місце x=147..156).
// Замок малює uiDrawAesEnabledIcon() лише на екранах каналу й VFO і лише для каналу з ключем; тоді правий край блока конверта -- за 2 px (UI_ICON_GAP)
// до лівої межі замка; без замка -- як було, притиснутий до правого краю (x=DISPLAY_SIZE_X-2).
#define UI_ICON_GAP 2
static int16_t headerEnvelopeX(unsigned count)
{
	bool lockShown = uiAesLockShown();   // R121-AUDIT: спільна умова із замком (у т.ч. екран передачі)
	int16_t right = (lockShown ? (int16_t)(DISPLAY_SIZE_X - UI_AES_PADLOCK_W - 3 - UI_ICON_GAP) : (int16_t)(DISPLAY_SIZE_X - 2));

	return (int16_t)(right - msgEnvelopeWidth(count));
}
#endif

#if defined(TONE_REPLY_ENABLED)
// R115-UI: значок «Тон-відгук увімкнено» -- «ехо»: точка і дві дуги праворуч (обидві 2 px, з проміжком від точки; R116 -- варіант А), «•))», поле 12x8 px, центр -- cx (місце CC у шапці), верх -- DISPLAY_Y_POS_HEADER.
// Малюється пікселями (const-рядки лежать у флеші, не в RAM). Під час тону -- інверсно: заливка кольором переднього плану, значок кольором фону (як було з текстом «ТВ»).
#define TR_ICON_W 12
#define TR_ICON_H 8
static void drawToneReplyIcon(int16_t cx, bool inverted)
{
	static const char *const rows[TR_ICON_H] = {
		"......##....",
		"...#....#...",
		"....#...##..",
		"##..##...##.",
		"##..##...##.",
		"....#...##..",
		"...#....#...",
		"......##....",
	};
	int16_t x0 = (int16_t)(cx - (TR_ICON_W / 2));

	if (inverted)
	{
		displayFillRect((x0 - 1), (DISPLAY_Y_POS_HEADER - 1), (TR_ICON_W + 1), 9, false);
	}

	for (int16_t r = 0; r < TR_ICON_H; r++)
	{
		for (int16_t c = 0; (c < TR_ICON_W) && (rows[r][c] != 0); c++)
		{
			if (rows[r][c] == '#')
			{
				displaySetPixel((int16_t)(x0 + c), (int16_t)(DISPLAY_Y_POS_HEADER + r), (inverted == false));
			}
		}
	}
}
#endif

#if defined(DUAL_CHANNEL_ENABLED)
// kind: 'D' -- непрочитані SMS DMR, 'A' -- APRS; без відповідної збірки -- 0.
unsigned uiUnreadCount(char kind)
{
#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
	if (kind == 'D')
	{
		int unread = dmrSmsUnreadCount();

		return ((unread > 0) ? (unsigned)unread : 0U);
	}
#endif
#if defined(APRS_RX)
	if (kind == 'A')
	{
		const aprsMsgBox_t *ab = aprsModeMsgBox();

		return ((ab != NULL) ? aprsMsgUnreadCount(ab) : 0U);
	}
#endif
	(void)kind;
	return 0U;
}

#if defined(EFIR_ENABLED)
// «Ефір»: позиція рівня dbm на смузі ширини width -- та сама шкала, що в блоці S-метра (S9 на 79%, далі до S9+20)
int uiUtilitySmeterPos(int dbm, int width)
{
	return ((smeterPixelPos(dbm) * width) / SMETER_BAR_WIDTH);
}
#endif

#if defined(APRS_RX) || (defined(ENABLE_AES) && defined(ENABLE_DMR_DATA))
// R98-FIX13 В: конверти непрочитаних на екрані «Подвійного прийому» -- ГЛОБАЛЬНІ, у шапці (y=0..9), а не в картках: «A ✉ N» (APRS) ліворуч, «D ✉ N» (SMS DMR) праворуч.
// Той самий значок, що на звичайному екрані (drawMsgEnvelope: літера 6 px + 1 + корпус 13x9 + 2 + число до 99), корпус y=1..9 -- літера й число на y=2, як «DW», заряд і час
// (DISPLAY_Y_POS_HEADER). Слоти фіксовані: A -- з x=22 (R111-DWHEAD, рішення власника: «DW» x=1..12, зазор 9 px; до R111 -- x=16 впритул), D -- праворуч від нього до x=96
// (за 3 px до найлівішого заряду x=100: режим напруги xV = 160 - 33 - 27, коли показано годинник). Найширші випадки (число 10..99: 34 px; лічильник > 99 показується як 99) --
// A x=22..55, D x=63..96: між ними 7 px. Лічильник 0 -- конверта нема.
#define DW_HDR_ENV_Y     1
#define DW_HDR_A_X       22   // R111-DWHEAD (було 16)
#define DW_HDR_D_RIGHT   97   // перший стовпчик ПІСЛЯ блока D
#define DW_HDR_ENV_MAXW  (MSG_ENV_LETTER_W + 1 + MSG_ENV_BODY_W + 2 + 12)   // 34: число з двох цифр
typedef char dwHdrEnvFits[(((DW_HDR_A_X) >= (1 + (2 * 6) + 2)) && ((DW_HDR_A_X + DW_HDR_ENV_MAXW + 6) <= (DW_HDR_D_RIGHT - DW_HDR_ENV_MAXW)) &&
		((DW_HDR_D_RIGHT + 3) <= (DISPLAY_SIZE_X - 33 - ((4 * 6) + 3))) && ((DW_HDR_ENV_Y + MSG_ENV_BODY_H) <= DISPLAY_Y_POS_BAR)) ? 1 : -1];

static void dwHeaderEnvelopes(unsigned aprsCount, unsigned dmrCount)
{
#if defined(APRS_RX)
	if (aprsCount > 0U)
	{
		drawMsgEnvelope(DW_HDR_A_X, DW_HDR_ENV_Y, 'A', aprsCount);
	}
#else
	(void)aprsCount;
#endif
#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
	if (dmrCount > 0U)
	{
		drawMsgEnvelope((int16_t)(DW_HDR_D_RIGHT - msgEnvelopeWidth(dmrCount)), DW_HDR_ENV_Y, 'D', dmrCount);
	}
#else
	(void)dmrCount;
#endif
}
#endif
#endif

#if defined(APRS_R21_TXLABEL)
/* R21 З6: див. uiUtilities.h. APRS-ui M2: на час маяка прапорець «a» не малюється (напис «APRS» стоїть замість нього). Слот: x = 25..48 (4 символи по 6 px) -- прапорець «a» (коли малюється) закінчується на x = 24 (DMR: 1+18+6), потужність у найгіршому випадку
 * ("250mW", 30 px) починається з x = 50. Малюється в шапці, тож S-метр (нижче шапки) і рядок контакту не зачіпаються. */
void uiUtilityDrawAprsTxLabel(void)
{
	themeItem_t fgItem, bgItem;

	displayThemeGetForegroundAndBackgroundItems(&fgItem, &bgItem);
	displayThemeApply(THEME_ITEM_FG_HEADER_TEXT, THEME_ITEM_BG_HEADER_TEXT);
	displayFillRect(25, DISPLAY_Y_POS_HEADER - 1, 24, 9, true);
	displayThemeApply(THEME_ITEM_FG_TX_COUNTER, THEME_ITEM_BG_HEADER_TEXT);
	displayPrintCore(25, DISPLAY_Y_POS_HEADER, "APRS", FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
	displayThemeApply(fgItem, bgItem);
}
#endif

#if defined(ENABLE_FAST_SCAN)
/* R125-FIX2: напис «Від–До» у шапці спектра (10 Гц -> МГц). Обидві межі кратні 100 кГц -- «153.0-160.5» (11 символів, точність
 * та сама), інакше «153.000-160.500» (15). Повертає true для короткого запису. */
static bool headerSweepRangeText(char *buf, uint32_t lo, uint32_t hi)
{
	if (((lo % 10000U) == 0) && ((hi % 10000U) == 0))
	{
		snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%u.%u-%u.%u", (unsigned)((lo / 100000U) % 1000U), (unsigned)((lo % 100000U) / 10000U),
				(unsigned)((hi / 100000U) % 1000U), (unsigned)((hi % 100000U) / 10000U));
		return true;
	}

	snprintf(buf, SCREEN_LINE_BUFFER_SIZE, "%u.%03u-%u.%03u", (unsigned)((lo / 100000U) % 1000U), (unsigned)((lo % 100000U) / 100U),
			(unsigned)((hi / 100000U) % 1000U), (unsigned)((hi % 100000U) / 100U));
	return false;
}

/* R125-FIX2: чи вміщується потужність (лівий край `powerX`) праворуч від напису огляду (правий край `textEnd`) з проміжком 2 px. */
static bool headerSweepPowerFits(int16_t textEnd, int16_t powerX)
{
	return (powerX >= (textEnd + 2));
}
#endif

#if defined(EFIR_ENABLED)
/* «Ефір», шапка «Кольорові фішки» (його вибір, 2026-12-23). Лише на екрані «Ефір» (канал/VFO/передача); класичний екран -- стокова шапка.
 * Ті самі пункти й умови, що в ядрі стокової шапки (uiUtilityRenderHeaderCore), але кожен -- залита фішка свого кольору з теми, шрифт 8x16
 * (текст -- кольором тла екрана). Смуга шапки y=0..19, фішки y=1..17.
 * ОСОБЛИВИЙ стан (стокова інверсія) -- фішка лише рамкою: talkaround / фільтр призначення DMR / повтор PRT чи SFR (режим), фільтр TS вимкнено (TS),
 * фільтр CC вимкнено (CC), тон-фільтр вимкнено (тони). Режим: у тиші -- колір контакту, зелений -- чути (RX), червоний -- передача.
 * Риска під текстом: хотспот (режим), TS вручну (TS), APO (годинник). Закреслений режим -- звук вимкнено. Сканування -- режим блимає.
 * APRS -- біла фішка, лише поки йдуть маяки. Праворуч -- годинник 8x16; заряд, GPS і потужність -- у рядку зони (uiEfir.c). */
#define EFH_Y        1
#define EFH_H        17
#define EFH_TEXT_Y   2

static int16_t efirHeaderChip(int16_t x, const char *s, themeItem_t key, bool filled, bool bold)
{
	int16_t w = (int16_t)((strlen(s) * 8) + 3);

	displayThemeApply(key, THEME_ITEM_BG_HEADER_TEXT);
	if (filled)
	{
		displayFillRoundRect(x, EFH_Y, w, EFH_H, 2, true);
	}
	else
	{
		displayDrawRoundRect(x, EFH_Y, w, EFH_H, 2, true);
	}
	if (filled)
	{
		displayThemeApply(key, THEME_ITEM_BG);   // текст залитої фішки -- кольором тла екрана (ніч -- чорний, день -- білий)
	}
	displayPrintCore((int16_t)(x + 2), EFH_TEXT_Y, s, FONT_SIZE_3, TEXT_ALIGN_LEFT, filled);
	if (bold)
	{
		// Колишній жирний маркер (хотспот, TS вручну): риска під текстом фішки
		displayDrawFastHLine((int16_t)(x + 2), (EFH_Y + EFH_H - 2), (int16_t)((strlen(s) * 8) - 1), !filled);
	}
	return (int16_t)(x + w + 1);
}

static int16_t efirHeaderClock(int16_t xMin);

static void efirRenderHeader(bool forceBatteryDisplay)
{
	(void)forceBatteryDisplay;   // заряд -- завжди внизу, у рядку зони
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	int radioMode = trxGetMode();
	bool transmitting = isTransmittingIgnoringAPRSBeaconing();
	bool hearing = ((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) != 0);
	bool scanIsActive = ((uiDataGlobal.Scan.active
#if defined(DUAL_CHANNEL_ENABLED)
			&& (uiDataGlobal.Scan.scanType != SCAN_TYPE_DUAL_CHANNEL)
#endif
			) || uiDataGlobal.Scan.toneActive);
	bool blink = (((ticksGetMillis() / 500U) & 1U) != 0U);
	bool hotspot = ((nonVolatileSettings.hotspotType != HOTSPOT_TYPE_OFF) && ((radioMode != RADIO_MODE_ANALOG) || (uiDataGlobal.dmrDisabled == false)));
	bool special = uiDataGlobal.talkaround;
	const char *modeText;
	themeItem_t modeKey;
	int16_t x = 1;
	bool aprsIsTXing = aprsBeaconingIsTransmitting();
	bool aprsSameQRG = (aprsIsTXing && (aprsBeaconingOnDifferentFrequency() == false));

	displayThemeApply(THEME_ITEM_FG_HEADER_TEXT, THEME_ITEM_BG_HEADER_TEXT);
	displayFillRect(0, 0, DISPLAY_SIZE_X, EFIR_HEADER_H, true);   // смуга шапки «Ефіру» (y=0..19)

	// 1) Режим
	if (radioMode == RADIO_MODE_ANALOG)
	{
		modeText = (trxGetBandwidthIs25kHz() ? "FM" : "FMN");
		modeKey = THEME_ITEM_FG_CHANNEL_CONTACT;   // у тиші -- синій і на FM, і на DMR (зелений -- лише прийом)
	}
#if defined(YSF_ENABLED)
	else if (ysfIsCurrent())
	{
		modeText = "YSF";   // YSF етап 1: фільтрів призначення DMR, SFR і Parrot на YSF-каналі нема
		modeKey = THEME_ITEM_FG_CHANNEL_CONTACT;
	}
#endif
	else
	{
		modeText = "DMR";
		modeKey = THEME_ITEM_FG_CHANNEL_CONTACT;
		special = (special || (nonVolatileSettings.dmrDestinationFilter > DMR_DESTINATION_FILTER_NONE));
#if defined(SFR_ENABLED)
		if (sfrUserShowLabel())
		{
			modeText = "SFR";
			special = (special || hrc6000SfrRptIsActive());
		}
#endif
#if defined(PARROT_ENABLED)
		if (parrotShowLabel())
		{
			modeText = "PRT";
			special = (special || parrotIsTransmitting());
		}
#endif
	}
	if (transmitting)
	{
		modeKey = THEME_ITEM_FG_TX_FREQ;
	}
	else if (hearing)
	{
		modeKey = THEME_ITEM_FG_RSSI_BAR;
	}
	{
		bool filled = (special == false);

		themeItem_t scanKey;

		if (scanIsActive && blink && (efirVfoScanChip(&scanKey) == false))
		{
			filled = !filled;   // сканування: режим блимає (як стокова інверсія); скан VFO -- окрема фішка «SCAN»
		}
		x = efirHeaderChip(x, modeText, modeKey, filled, hotspot);
	}

	// 2) TS і CC (DMR) / тони й тон-відгук (FM); на час маяка APRS -- «APRS»
	if (aprsIsTXing)
	{
		x = efirHeaderChip(x, "APRS", THEME_ITEM_FG_TX_COUNTER, true, false);
	}
#if defined(YSF_ENABLED)
	else if (ysfIsCurrent())
	{
		// YSF: DG-ID передачі вже великим на екрані (як TG на DMR), тож у заголовку його не дублюємо. Фішка -- лише
		// коли прийом слухає інший DG-ID, ніж передача: «RX 5» (0 на прийомі -- усі, тоді фішки немає).
		uint8_t dgTx = ysfChannelDgTx(currentChannelData);
		uint8_t dgRx = ysfChannelDgRx(currentChannelData);

		if ((dgRx != 0U) && (dgRx != dgTx))
		{
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "RX%u", dgRx);
			x = efirHeaderChip(x, buffer, THEME_ITEM_FG_CSS_SQL_VALUES, true, false);
		}
#if defined(YSF_VW_ENABLED)
		// Голос передачі: тепер, коли є обидва, підписуємо обидва (його рішення 2026-12-24: «будемо підписувати, коли
		// буде реалізовано обидва режими»). Контуром -- це налаштування, а не стан.
		{
			// Під час прийому -- режим абонента (V/D 1 і 2 -- «DN», як у Yaesu), зелена залита; у тиші -- налаштування
			// передачі каналу контуром (його прохання 2026-12-26: «в шапці правильно показувало при прийомі DN або VW»)
			const ysfCall_t *rc = ysfRxCall();

			if (rc->active && (rc->dt != YSF_DT_DATA))
			{
				x = efirHeaderChip(x, ((rc->dt == YSF_DT_VW) ? "VW" : "DN"), THEME_ITEM_FG_RSSI_BAR, true, false);
			}
#if defined(YSF_AMS_ENABLED)
			else if (ysfAmsFmOpen())
			{
				x = efirHeaderChip(x, "FM", THEME_ITEM_FG_RSSI_BAR, true, false);   // AMS: зараз чути звичайний FM
			}
#endif
			else
			{
				x = efirHeaderChip(x, (ysfChannelVw(currentChannelData) ? "VW" : "DN"), THEME_ITEM_FG_CHANNEL_CONTACT, false, false);
			}
		}
#endif
#if defined(YSF_AMS_ENABLED)
		// AMS увімкнено (його прохання 2026-12-26: позначити в шапці): контуром, як DN/VW; поки грає FM -- залита зеленим
		if (ysfChannelAms(currentChannelData))
		{
			// Підсвічена (зелена залита), коли приймається не той режим, що на передачу: FM або DN/VW абонента не як у каналі
			// (його прохання 2026-12-26); інакше -- контур, просто «AMS увімкнено»
			const ysfCall_t *rc = ysfRxCall();
			bool other = ysfAmsFmOpen() ||
					(rc->active && (rc->dt != YSF_DT_DATA) && ((rc->dt == YSF_DT_VW) != ysfChannelVw(currentChannelData)));

			x = efirHeaderChip(x, "AMS", (other ? THEME_ITEM_FG_RSSI_BAR : THEME_ITEM_FG_CHANNEL_CONTACT), other, false);
		}
#endif
#if defined(YSF_GM_ENABLED)
		// Свій маяк Group Monitor увімкнено: контуром, як AMS
		if (ysfChannelGm(currentChannelData))
		{
			x = efirHeaderChip(x, "GM", THEME_ITEM_FG_CHANNEL_CONTACT, false, false);
		}
#endif
#if defined(PARROT_ENABLED)
		if (parrotShowLabel())
		{
			// Parrot YSF: окрема фішка (YSF лишається видно); поки повторює -- інверсна, як «PRT» на DMR
			x = efirHeaderChip(x, "PRT", THEME_ITEM_FG_CHANNEL_CONTACT, (parrotIsTransmitting() == false), false);
		}
#endif
	}
#endif
	else if (radioMode == RADIO_MODE_DIGITAL)
	{
		if (settingsUsbMode != USB_MODE_HOTSPOT)
		{
			bool contactTSActive = ((nonVolatileSettings.overrideTG == 0) && ((currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00));
			bool tsManOverride = false;

			if (nonVolatileSettings.extendedInfosOnScreen & (INFO_ON_SCREEN_TS & INFO_ON_SCREEN_BOTH))
			{
				tsManOverride = (contactTSActive ? tsIsContactHasBeenOverriddenFromCurrentChannel() : (tsGetManualOverrideFromCurrentChannel() != 0));
			}

			if (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_FORCE_DMO) == 0)
			{
				snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s%d",
						((contactTSActive && (monitorModeData.isEnabled == false)) ? "cS" : UI_SAFE_STR(currentLanguage->ts)),
						((monitorModeData.isEnabled && (dmrMonitorCapturedTS != -1)) ? (dmrMonitorCapturedTS + 1) : trxGetDMRTimeSlot() + 1));
			}
			else
			{
				strncpy(buffer, "DMO", SCREEN_LINE_BUFFER_SIZE);
			}
			x = efirHeaderChip(x, buffer, THEME_ITEM_FG_CSS_SQL_VALUES, ((nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN) != 0), tsManOverride);

			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "C%u", trxGetDMRColourCode());
			x = efirHeaderChip(x, buffer, THEME_ITEM_FG_CHANNEL_NAME, ((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) != 0), false);
		}
	}
	else
	{
		if ((aprsSameQRG == false) && (monitorModeData.isEnabled == false) &&
				((currentChannelData->txTone != CODEPLUG_CSS_TONE_NONE) || (currentChannelData->rxTone != CODEPLUG_CSS_TONE_NONE)))
		{
			if (currentChannelData->txTone != CODEPLUG_CSS_TONE_NONE)
			{
				strcpy(buffer, ((codeplugGetCSSType(currentChannelData->txTone) & CSS_TYPE_DCS) ? "DT" : "CT"));
			}
			else
			{
				strcpy(buffer, ((codeplugGetCSSType(currentChannelData->rxTone) & CSS_TYPE_DCS) ? "D" : "C"));
			}
			if (currentChannelData->rxTone != CODEPLUG_CSS_TONE_NONE)
			{
				strcat(buffer, "R");
			}
			x = efirHeaderChip(x, buffer, THEME_ITEM_FG_CSS_SQL_VALUES, (trxGetAnalogFilterLevel() != ANALOG_FILTER_NONE), false);
		}
#if defined(TONE_REPLY_ENABLED)
		if (toneReplyIsEnabled())
		{
			displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG_HEADER_TEXT);
			drawToneReplyIcon((int16_t)(x + 6), toneReplyIsTransmitting());
			x = (int16_t)(x + 14);
		}
#endif
	}

	// 3) APRS: біла фішка «APRS», лише поки маяки йдуть (вимкнено/призупинено -- нічого)
	if ((currentChannelData->aprsConfigIndex != 0) && (aprsIsTXing == false) &&
			(aprsBeaconingGetMode() != APRS_BEACONING_MODE_OFF) && (aprsBeaconingIsSuspended() == false))
	{
		x = efirHeaderChip(x, "APRS", THEME_ITEM_FG_ZONE_NAME, true, false);
	}

	// 4) Скан VFO: фішка «SCAN» (жовта -- шукає, зелена -- зупинився на сигналі)
	{
		themeItem_t scanKey;

		if (efirVfoScanChip(&scanKey))
		{
			x = efirHeaderChip(x, "SCAN", scanKey, true, false);
		}
	}

	// 5) Справа: годинник 8x16 (заряд, GPS і потужність -- у рядку зони внизу екрана, uiEfir.c)
	(void)efirHeaderClock(x);

	displayThemeResetToDefault();
}

/* Годинник 8x16 праворуч у шапці «Ефіру» (риска під ним -- APO), лише якщо не налазить на фішки, що кінчаються на xMin.
 * Повертає лівий край годинника (DISPLAY_SIZE_X -- годинника нема). */
static int16_t efirHeaderClock(int16_t xMin)
{
	if (settingsIsOptionBitSet(BIT_DISPLAY_TIME_IN_HEADER))
	{
		char timeBuf[8];
		int16_t timeW;
		time_t_custom t = uiDataGlobal.dateTimeSecs + ((nonVolatileSettings.timezone & 0x80) ? ((nonVolatileSettings.timezone & 0x7F) - 64) * (15 * 60) : 0);

		gmtime_r_Custom(&t, &timeAndDate);
		snprintf(timeBuf, sizeof(timeBuf), "%02u%c%02u", timeAndDate.tm_hour, (((timeAndDate.tm_sec % 2) == 0) ? ':' : ' '), timeAndDate.tm_min);
		timeW = (int16_t)(strlen(timeBuf) * 8);

		if ((xMin + timeW + 1) <= DISPLAY_SIZE_X)
		{
			int16_t xr = (int16_t)(DISPLAY_SIZE_X - timeW - 1);

			displayThemeApply(THEME_ITEM_FG_HEADER_TEXT, THEME_ITEM_BG_HEADER_TEXT);
			displayPrintCore(xr, EFH_TEXT_Y, timeBuf, FONT_SIZE_3, TEXT_ALIGN_LEFT, false);
			if (nonVolatileSettings.apo > 0)
			{
				displayDrawFastHLine(xr, (EFH_Y + EFH_H - 2), (int16_t)(timeW - 1), true);
			}
			return xr;
		}
	}
	return DISPLAY_SIZE_X;
}

#if defined(DUAL_CHANNEL_ENABLED)
/* «Подвійний прийом» у стилі «Ефіру»: фішка «DW», праворуч годинник, ліворуч від нього заряд і конверти непрочитаних (SMS DMR, APRS). */
static void efirRenderDwHeader(void)
{
	int16_t x;

	displayThemeApply(THEME_ITEM_FG_HEADER_TEXT, THEME_ITEM_BG_HEADER_TEXT);
	displayFillRect(0, 0, DISPLAY_SIZE_X, EFIR_HEADER_H, true);
	x = efirHeaderChip(1, "DW", THEME_ITEM_FG_CHANNEL_CONTACT, true, false);
	(void)efirHeaderRightChips((int16_t)(efirHeaderClock(x) - 2), EFH_Y, EFH_H, true);
	displayThemeResetToDefault();
}
#endif

#if defined(ENABLE_FAST_SCAN)
/* Спектр у стилі «Ефіру»: «Центр» або «Від-До», «>>» (автопрокрутка; число -- проходів
 * на вікно), праворуч годинник (заряд -- внизу екрана). Межі огляду -- підписами під графіком (uiVFOMode.c), ширина в шапці вже не потрібна. */
#if defined(YSF_ENABLED)
/* Автовизначення мод (2026-12-26): на сигналі, який слухаємо, -- FM / DMR / YSF (+ DN або VW), колір «чути». Код -- за кодеком. */
#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text"), noinline))
#endif
static int16_t efirSweepHeardChips(int16_t x)
{
	static const char *const HEARD[] = { "", "FM", "DMR", "YSF" };
	uint8_t dt;
	uint8_t m = uiVFOModeSweepHeard(&dt);

	if (m != SWEEP_HEARD_NONE)
	{
		x = efirHeaderChip(x, HEARD[m], THEME_ITEM_FG_RSSI_BAR, true, false);
		if (m == SWEEP_HEARD_YSF)
		{
			x = efirHeaderChip(x, ((dt == YSF_DT_VW) ? "VW" : "DN"), THEME_ITEM_FG_RSSI_BAR, false, false);
		}
		else if ((m == SWEEP_HEARD_DMR) && (dt != 0U) && (dt <= 16U))
		{
			char cc[5];   /* DMR: CC сигналу (dt = CC + 1; 2026-12-27) */

			snprintf(cc, sizeof(cc), "CC%u", (unsigned)(dt - 1U));
			x = efirHeaderChip(x, cc, THEME_ITEM_FG_RSSI_BAR, false, false);
		}
	}
	return x;
}
#endif

/* Огляд у шапці спектра значком (його прохання 2026-12-27): «Від-До» -- |↔|; «Центр» -- ←|→ і ширина («1М»). Залита фішка, значок і текст
 * кольором тла. Код -- за кодеком. */
#if defined(STM32F405xx)
__attribute__((section(".sfr_test_text"), noinline))
#endif
static int16_t efirSweepModeChip(bool range)
{
	char w[8] = "";
	int16_t cw;

	if (range == false)
	{
		uiVFOModeSweepWidthText(w, sizeof(w));
	}
	cw = (int16_t)(SPS_ICON_W + 4 + (int16_t)(strlen(w) * 8));
	displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG_HEADER_TEXT);
	displayFillRoundRect(1, EFH_Y, cw, EFH_H, 2, true);
	displayThemeApply(THEME_ITEM_FG_CSS_SQL_VALUES, THEME_ITEM_BG);
	displayDrawXBitmap(3, (EFH_Y + 1), (range ? spsIconRange : spsIconWidth), SPS_ICON_W, SPS_ICON_H, false);
	if (range == false)
	{
		displayPrintCore((int16_t)(3 + SPS_ICON_W), EFH_TEXT_Y, w, FONT_SIZE_3, TEXT_ALIGN_LEFT, true);
	}
	return (int16_t)(1 + cw + 1);
}

static void efirRenderSweepHeader(void)
{
	uint32_t lo, hi;
	int16_t x;

	displayThemeApply(THEME_ITEM_FG_HEADER_TEXT, THEME_ITEM_BG_HEADER_TEXT);
	displayFillRect(0, 0, DISPLAY_SIZE_X, EFIR_HEADER_H, true);
	x = efirSweepModeChip(uiVFOModeSweepRange(&lo, &hi));
	if (uiVFOModeSweepIsAutoScrolling())
	{
		char mark[6];
		uint8_t passes = uiVFOModeSweepDwellPasses();

		if (passes > 1)
		{
			snprintf(mark, sizeof(mark), ">>%u", (unsigned)(passes % 100U));
		}
		else
		{
			snprintf(mark, sizeof(mark), ">>");
		}
		x = efirHeaderChip(x, mark, THEME_ITEM_FG_CHANNEL_NAME, true, false);
	}
#if defined(YSF_ENABLED)
	x = efirSweepHeardChips(x);
#endif
	(void)efirHeaderClock(x);   // заряд -- лише внизу праворуч (vfoSweepDrawLastFound), не двічі
	displayThemeResetToDefault();
}
#endif
#endif

#if defined(DUAL_CHANNEL_ENABLED)
/* R97-FIX3: шапка екрана «Подвійного прийому» без активності показує ОБРАНИЙ канал (дані з кодплага: режим, смуга, TS, CC, тони, прапорці),
 * а не те, на що рація налаштована цієї миті. ov != NULL -- значення, що інакше беруться з trx*(), читаються з ov; блок S-метра не малюється.
 * Макроси діють лише всередині цієї функції (#undef нижче); у ній ov -- параметр. Нових статичних змінних нема. */
#define trxGetMode() ((ov != NULL) ? (int)ov->mode : trxGetMode())
#define trxGetBandwidthIs25kHz() ((ov != NULL) ? (ov->bw25 != 0U) : trxGetBandwidthIs25kHz())
#define trxGetDMRTimeSlot() ((ov != NULL) ? (int)ov->ts : trxGetDMRTimeSlot())
#define trxGetDMRColourCode() ((ov != NULL) ? (uint8_t)ov->cc : trxGetDMRColourCode())
#define tsGetManualOverrideFromCurrentChannel() ((ov != NULL) ? 0 : tsGetManualOverrideFromCurrentChannel())
static void uiUtilityRenderHeaderCore(bool isVFODualWatchScanning, bool isVFOSweepScanning, bool forceBatteryDisplay, const uiHeaderOverride_t *ov)
#else
void uiUtilityRenderHeader(bool isVFODualWatchScanning, bool isVFOSweepScanning, bool forceBatteryDisplay)
#endif
{
#if defined(DUAL_CHANNEL_ENABLED)
	CodeplugChannel_t *savedChannelData = currentChannelData;   // тимчасово: тони/потужність/прапорці читаються з обраного каналу
	bool dwOnly = ((ov != NULL) && (ov->ch == NULL));            // R98-FIX5 Б1: шапка екрана режиму -- лише «DW», заряд, час (решта -- у картках)

	if ((ov != NULL) && (dwOnly == false))
	{
		currentChannelData = ov->ch;
	}
#endif
	const int MODE_TEXT_X_OFFSET = 1;
#if defined(PLATFORM_MD9600)
	const int FILTER_TEXT_X_CENTER = 35;
	const int POWER_X_CENTER = 61;
	const int COLOR_CODE_X_CENTER = 86;
#else
	const int FILTER_TEXT_X_CENTER = 37;//34;
	const int POWER_X_CENTER = 65;//63;
	const int COLOR_CODE_X_CENTER = 92;
#endif
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	static bool scanBlinkPhase = true;
	static uint32_t blinkTime = 0;
	int radioMode = trxGetMode();
	uint8_t powerLevel = trxGetPowerLevel();
	bool audioIsMuted = audioAmpIsMuted();
	bool isPerChannelPower = (currentChannelData->libreDMR_Power != 0x00);
	#if defined(DUAL_CHANNEL_ENABLED)
	// R97-FIX2: «Подвійний прийом» -- шапка НЕ блимає (ні «[DW]» під час чергування, ні режим/TS/CC під час виклику): блимання шапки
	// стокового сканування в ньому лише заважає (кожне перемикання A/B давало б мерехтіння). Блимання низького заряду лишається.
	bool scanIsActive = ((uiDataGlobal.Scan.active && (uiDataGlobal.Scan.scanType != SCAN_TYPE_DUAL_CHANNEL)) || uiDataGlobal.Scan.toneActive);
#else
	bool scanIsActive = (uiDataGlobal.Scan.active || uiDataGlobal.Scan.toneActive);
#endif
	bool batteryIsLow = batteryIsLowWarning();
	int volts = -1, mvolts = -1;
	int batteryPercentage = -1;
	int16_t itemOffset = 0;
	int16_t modePixelLen = 18; // DMR default length (3 * 6 pixels)
#if defined(ENABLE_FAST_SCAN)
	int16_t sweepTextEnd = 0;   // R125-FIX2: правий край напису огляду в шапці
#endif
#if defined(PLATFORM_GD77S)
	const bool aprsIsTXing = false;
	const bool aprsIsTransmittingOnSameQRG = false;
#else
	bool aprsIsTXing = aprsBeaconingIsTransmitting();
	bool aprsIsTransmittingOnSameQRG = (aprsIsTXing && (aprsBeaconingOnDifferentFrequency() == false));
#endif

#if ! defined(HAS_COLOURS) || defined(PLATFORM_MD9600)
	UNUSED_PARAMETER(forceBatteryDisplay);
#endif

	if (settingsIsOptionBitSet(BIT_BATTERY_VOLTAGE_IN_HEADER))
	{
		getBatteryVoltage(&volts, &mvolts);

		// It's not possible to have 2 digits voltage on HTs
#if defined(PLATFORM_MD9600)
		if (volts < 10)
		{
			itemOffset = 2;
		}
#endif
	}
	else
	{
		batteryPercentage = getBatteryPercentage();

		if (batteryPercentage < 100)
		{
#if defined(PLATFORM_MD9600)
			itemOffset = 2;
#else
			itemOffset = 1;
#endif
		}
	}

#if defined(DUAL_CHANNEL_ENABLED)
	if ((isVFODualWatchScanning == false) && (ov == NULL))   // з ov (обраний канал без активності) S-метр не малюється: рація слухає не обов'язково його
#else
	if (isVFODualWatchScanning == false)
#endif
	{
		if (isTransmittingIgnoringAPRSBeaconing() == false)
		{
			if (!isVFOSweepScanning)
			{
				uiUtilityDrawRSSIBarGraph();
			}
		}
		else
		{
			if (radioMode == RADIO_MODE_DIGITAL)
			{
				uiUtilityDrawDMRMicLevelBarGraph();
			}
			else
			{
				uiUtilityDrawFMMicLevelBarGraph();
			}
		}
	}

#if defined(EFIR_ENABLED)
	if (efirIsActive() && (isVFOSweepScanning == false) && (isVFODualWatchScanning == false)
#if defined(DUAL_CHANNEL_ENABLED)
			&& (ov == NULL)
#endif
			)
	{
		efirRenderHeader(forceBatteryDisplay);   // «Ефір»: шапка Б «Кольорові фішки»
#if defined(DUAL_CHANNEL_ENABLED)
		currentChannelData = savedChannelData;
#endif
		return;
	}
#if defined(ENABLE_FAST_SCAN)
	if (isVFOSweepScanning)
	{
		efirRenderSweepHeader();   // «Ефір»: спектр -- фішки замість рядка 6x8
#if defined(DUAL_CHANNEL_ENABLED)
		currentChannelData = savedChannelData;
#endif
		return;
	}
#endif
#endif

	displayThemeApply(THEME_ITEM_FG_HEADER_TEXT, THEME_ITEM_BG_HEADER_TEXT);
#if defined(HAS_COLOURS)
	displayFillRect(0, 0, DISPLAY_SIZE_X, DISPLAY_Y_POS_BAR, true);
#endif

	if (scanIsActive || batteryIsLow)
	{
		if ((ticksGetMillis() - blinkTime) > (scanBlinkPhase ? 500 : 1000))
		{
			blinkTime = ticksGetMillis();
			scanBlinkPhase = !scanBlinkPhase;
		}
	}
	else
	{
		scanBlinkPhase = false;
	}

#if defined(DUAL_CHANNEL_ENABLED)
	if (dwOnly)
	{
		displayPrintCore(MODE_TEXT_X_OFFSET, DISPLAY_Y_POS_HEADER, "DW", FONT_SIZE_1, TEXT_ALIGN_LEFT, false);   // R98-FIX5 Б1
	}
	else
	{
#endif
	if (isVFOSweepScanning)
	{
#if defined(ENABLE_FAST_SCAN)
		// A column is no longer necessarily one measurement, so the span cannot be derived
		// from the step table here any more -- ask the sweep itself. Printed in MHz once it
		// runs to whole megahertz, because "+/-10000kHz" is not a legible way to say 20 MHz.
		uint32_t half = uiVFOModeSweepSpan() / 2;   // 10 Hz units
		char scrollMark[6] = "";   // R119-FASTSCAN: « >>99» + NUL (dwell 1..32)

		// ">>" surveying a window per pass, ">>4" dwelling four passes on each. The dwell
		// count is worth the three characters: it is the difference between a display and
		// a survey, and it multiplies how long a full cycle takes.
		if (uiVFOModeSweepIsAutoScrolling())
		{
			uint8_t passes = uiVFOModeSweepDwellPasses();

			if (passes > 1)
			{
				snprintf(scrollMark, sizeof(scrollMark), " >>%u", (unsigned)(passes % 100U));
			}
			else
			{
				snprintf(scrollMark, sizeof(scrollMark), " >>");
			}
		}

		uint32_t rangeLo, rangeHi;

		if (uiVFOModeSweepRange(&rangeLo, &rangeHi))
		{
			// R125-SPECTRUM: «Від–До» -- межі замість ширини (кГц, як вводяться): «144.000-146.000». R125-FIX2: кратні 100 кГц --
			// коротко «153.0-160.5» (точність та сама), щоб поряд умістилась потужність; інакше 15 символів, потужність -- нижче не малюється.
			headerSweepRangeText(buffer, rangeLo, rangeHi);
		}
		else if (half >= 100000)
		{
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "+/-%u.%02uMHz%s", (unsigned)((half / 100000) % 100U),
					(unsigned)((half % 100000) / 1000), scrollMark);   // R119: snprintf у межах буфера; половина огляду < 100 МГц (найбільше 10)
		}
		else
		{
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "+/-%ukHz%s", (unsigned)((half / 100) % 1000U), scrollMark);   // R119: тут half < 100000 -- кГц < 1000
		}
#else
		int span = (VFO_SWEEP_SCAN_RANGE_SAMPLE_STEP_TABLE[uiDataGlobal.Scan.sweepStepSizeIndex] * VFO_SWEEP_NUM_SAMPLES) / (VFO_SWEEP_PIXELS_PER_STEP * 100);

		sprintf(buffer, "+/-%dkHz", (span >> 1));
#endif
		displayPrintCore(MODE_TEXT_X_OFFSET, DISPLAY_Y_POS_HEADER, buffer, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
#if defined(ENABLE_FAST_SCAN)
		sweepTextEnd = (int16_t)(MODE_TEXT_X_OFFSET + (strlen(buffer) * 6));   // R125-FIX2: де кінчається напис огляду (для потужності)
#endif
	}

	switch(radioMode)
	{
		case RADIO_MODE_ANALOG:
			if (isVFOSweepScanning == false)
			{
				bool isInverted = (scanIsActive ? scanBlinkPhase : false);

				if (isVFODualWatchScanning)
				{
					strcpy(buffer, "[DW]");
				}
				else
				{
					strcpy(buffer, (trxGetBandwidthIs25kHz() ? "FM" : "FMN"));
				}

				modePixelLen = (strlen(buffer) * 6);

				if (uiDataGlobal.talkaround)
				{
					isInverted = true;
					displayFillRect(1, 1, modePixelLen, 8 + 1, false);
				}

				displayPrintCore(MODE_TEXT_X_OFFSET, DISPLAY_Y_POS_HEADER, buffer,
						(((nonVolatileSettings.hotspotType != HOTSPOT_TYPE_OFF) && (uiDataGlobal.dmrDisabled == false)) ? FONT_SIZE_1_BOLD : FONT_SIZE_1), TEXT_ALIGN_LEFT, isInverted);

				if (audioIsMuted)
				{
					displayDrawFastHLine(MODE_TEXT_X_OFFSET, (DISPLAY_Y_POS_HEADER + (FONT_SIZE_1_HEIGHT >> 1)), modePixelLen, !isInverted);
				}
			}

			if ((aprsIsTransmittingOnSameQRG == false) && (monitorModeData.isEnabled == false) && (isVFOSweepScanning == false) && (isVFODualWatchScanning == false) &&
					((currentChannelData->txTone != CODEPLUG_CSS_TONE_NONE) || (currentChannelData->rxTone != CODEPLUG_CSS_TONE_NONE)))
			{
				bool cssTextInverted = (trxGetAnalogFilterLevel() == ANALOG_FILTER_NONE);

				if (currentChannelData->txTone != CODEPLUG_CSS_TONE_NONE)
				{
					strcpy(buffer, ((codeplugGetCSSType(currentChannelData->txTone) & CSS_TYPE_DCS) ? "DT" : "CT"));
				}
				else // tx and/or rx tones are enabled, no need to check for this
				{
					strcpy(buffer, ((codeplugGetCSSType(currentChannelData->rxTone) & CSS_TYPE_DCS) ? "D" : "C"));
				}

				// There is no room to display if rxTone is CTCSS or DCS, when txTone is set.
				if (currentChannelData->rxTone != CODEPLUG_CSS_TONE_NONE)
				{
					strcat(buffer, "R");
				}

				int16_t cssPixLen = (strlen(buffer) * 6);
				int16_t cssXPos = ((FILTER_TEXT_X_CENTER + (itemOffset * 1)) - (cssPixLen >> 1));
				if (cssTextInverted)
				{
					// Inverted rectangle width is fixed size, large enough to fit 3 characters
					displayFillRect((cssXPos - 1), DISPLAY_Y_POS_HEADER - 1, (cssPixLen + 1), 9, false);
				}

				displayPrintCore(cssXPos, DISPLAY_Y_POS_HEADER, buffer, FONT_SIZE_1, TEXT_ALIGN_LEFT, cssTextInverted);
			}
			break;

		case RADIO_MODE_DIGITAL:
			if (settingsUsbMode != USB_MODE_HOTSPOT)
			{
#if defined(DUAL_CHANNEL_ENABLED)
				// з ov -- ТС каналу з кодплага (контакт, який зараз завантажено, до обраного каналу не належить)
				bool contactTSActive = ((ov == NULL) && (nonVolatileSettings.overrideTG == 0) && ((currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00));
#else
				bool contactTSActive = ((nonVolatileSettings.overrideTG == 0) && ((currentContactData.reserve1 & CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE) == 0x00));
#endif
				bool tsManOverride = false;

				if (nonVolatileSettings.extendedInfosOnScreen & (INFO_ON_SCREEN_TS & INFO_ON_SCREEN_BOTH))
				{
					tsManOverride = (contactTSActive ? tsIsContactHasBeenOverriddenFromCurrentChannel() : (tsGetManualOverrideFromCurrentChannel() != 0));
				}

				if ((isVFODualWatchScanning == false) && (isVFOSweepScanning == false))
				{
					if ((scanIsActive ? (scanBlinkPhase == false) : true) && (nonVolatileSettings.dmrDestinationFilter > DMR_DESTINATION_FILTER_NONE))
					{
						displayFillRect(0, DISPLAY_Y_POS_HEADER - 1, 20, 9, false);
					}
				}

				if (isVFOSweepScanning == false)
				{
					if (scanIsActive ? scanBlinkPhase == false : true)
					{
						bool isInverted = isVFODualWatchScanning ? false : ((scanIsActive ? scanBlinkPhase : false) ^ (nonVolatileSettings.dmrDestinationFilter > DMR_DESTINATION_FILTER_NONE));

						if (uiDataGlobal.talkaround)
						{
							isInverted = true;
							displayFillRect(1, 1, (3 * 6), 8 + 1, false);
						}

						const char *modeText = (isVFODualWatchScanning ? "[DW]" : "DMR");
#if defined(SFR_ENABLED)
						// SFR-UI: повтор увімкнено з меню -- «SFR» замість «DMR»; поки рація повторює виклик -- інвертований
						if ((isVFODualWatchScanning == false) && sfrUserShowLabel())
						{
							modeText = "SFR";
							if (hrc6000SfrRptIsActive() && (isInverted == false))
							{
								isInverted = true;
								displayFillRect(1, 1, (3 * 6), 8 + 1, false);
							}
						}
#endif
#if defined(PARROT_ENABLED)
						// Parrot: увімкнено -- «PRT» замість «DMR»; поки передає повтор -- інвертований
						if ((isVFODualWatchScanning == false) && parrotShowLabel())
						{
							modeText = "PRT";
							if (parrotIsTransmitting() && (isInverted == false))
							{
								isInverted = true;
								displayFillRect(1, 1, (3 * 6), 8 + 1, false);
							}
						}
#endif
						displayPrintCore(MODE_TEXT_X_OFFSET, DISPLAY_Y_POS_HEADER, modeText, ((nonVolatileSettings.hotspotType != HOTSPOT_TYPE_OFF) ? FONT_SIZE_1_BOLD : FONT_SIZE_1), TEXT_ALIGN_LEFT, isInverted);

						if (audioIsMuted)
						{
							displayDrawFastHLine(MODE_TEXT_X_OFFSET, (DISPLAY_Y_POS_HEADER + (FONT_SIZE_1_HEIGHT >> 1)), (6 * (isVFODualWatchScanning ? 4 : 3)), !isInverted);
						}
					}

					if (isVFODualWatchScanning == false)
					{
						bool tsInverted = false;

						if (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_FORCE_DMO) == 0)
						{
							snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%s%d",
									((contactTSActive && (monitorModeData.isEnabled == false)) ? "cS" : UI_SAFE_STR(currentLanguage->ts)),
									((monitorModeData.isEnabled && (dmrMonitorCapturedTS != -1))? (dmrMonitorCapturedTS + 1) : trxGetDMRTimeSlot() + 1));
						}
						else
						{
							strncpy(buffer, "DMO", SCREEN_LINE_BUFFER_SIZE);
						}

						int16_t tsPixLen = (strlen(buffer) * 6);
						int16_t tsXPos = ((FILTER_TEXT_X_CENTER + (itemOffset * 1)) - (tsPixLen >> 1));
						if (!(nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN))
						{
							displayFillRect((tsXPos - 1), DISPLAY_Y_POS_HEADER - 1, (tsPixLen + 1), 9, false);
							tsInverted = true;
						}

						displayPrintCore(tsXPos, DISPLAY_Y_POS_HEADER, buffer, (tsManOverride ? FONT_SIZE_1_BOLD : FONT_SIZE_1), TEXT_ALIGN_LEFT, tsInverted);
					}
				}
			}
			break;
	}

	// APRS flag
	if ((isVFOSweepScanning == false) && (isVFODualWatchScanning == false)
			&& (currentChannelData->aprsConfigIndex != 0)
#if defined(APRS_R21_TXLABEL)
			&& (aprsIsTXing == false)   // APRS-ui M2: на час маяка замість прапорця «a» -- напис «APRS» нижче (раніше вони зліплювались: «aAPRS»)
#endif
			)
	{
		bool aprsSuspended = false;
		themeItem_t fgItem, bgItem;

		strcpy(buffer, "a");

#if ! defined(PLATFORM_GD77S)
		if ((aprsBeaconingGetMode() == APRS_BEACONING_MODE_OFF) || aprsBeaconingIsSuspended())
		{
			aprsSuspended = true;
		}
#endif

		if (aprsIsTXing)
		{
			displayThemeGetForegroundAndBackgroundItems(&fgItem, &bgItem);
			displayThemeApply(THEME_ITEM_FG_TX_COUNTER, bgItem);
		}

		displayPrintCore(MODE_TEXT_X_OFFSET + modePixelLen, DISPLAY_Y_POS_HEADER, buffer,
				(aprsSuspended ? FONT_SIZE_1 : FONT_SIZE_1_BOLD), TEXT_ALIGN_LEFT, false);

		if (aprsIsTXing)
		{
			displayThemeApply(fgItem, bgItem);
		}
	}

#if defined(APRS_R21_TXLABEL)
	if (aprsIsTXing && (isVFOSweepScanning == false) && (isVFODualWatchScanning == false))
	{
		uiUtilityDrawAprsTxLabel();   // R21 З6: передача маяка APRS -- «APRS» замість фільтра/TS
	}
#endif

	// Power
	sprintf(buffer, "%s%s", UI_SAFE_STR(getPowerLevel(powerLevel)), UI_SAFE_STR(getPowerLevelUnit(powerLevel)));

	if (isVFOSweepScanning) // Need to shift to the right due to sweep span
	{
#if defined(ENABLE_FAST_SCAN)
		// R125-FIX2: потужність лише якщо не налазить на напис огляду (залізо: «153.000-160.500» -- «5W» поверх «160.500»)
		if (headerSweepPowerFits(sweepTextEnd, (int16_t)((COLOR_CODE_X_CENTER - 11) - ((strlen(buffer) * 6) >> 1))))
#endif
		displayPrintCore((COLOR_CODE_X_CENTER - 11) - ((strlen(buffer) * 6) >> 1), DISPLAY_Y_POS_HEADER, buffer, FONT_SIZE_1, TEXT_ALIGN_LEFT, false);
	}
	else
	{
		displayPrintCore(((POWER_X_CENTER + (itemOffset * 2)) - ((strlen(buffer) * 6) >> 1)), DISPLAY_Y_POS_HEADER, buffer,
				((isPerChannelPower && (nonVolatileSettings.extendedInfosOnScreen & (INFO_ON_SCREEN_PWR & INFO_ON_SCREEN_BOTH))) ? FONT_SIZE_1_BOLD : FONT_SIZE_1), TEXT_ALIGN_LEFT, false);
	}

	// In hotspot mode the CC is show as part of the rest of the display and in Analog mode the CC is meaningless
	if((isVFODualWatchScanning == false) && (isVFOSweepScanning == false) && (((settingsUsbMode == USB_MODE_HOTSPOT) || (radioMode == RADIO_MODE_ANALOG)) == false))
	{
		uint8_t ccode = trxGetDMRColourCode();
		bool isNotFilteringCC = !(nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN);

		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "C%u", ccode);

		int16_t ccPixLen = (strlen(buffer) * 6);
		int16_t ccXPos = ((COLOR_CODE_X_CENTER + (itemOffset * 3)) - (ccPixLen >> 1));

		if (isNotFilteringCC)
		{
			displayFillRect((ccXPos - 1), DISPLAY_Y_POS_HEADER - 1, (ccPixLen + 1), 9, false);
		}

		displayPrintCore(ccXPos, DISPLAY_Y_POS_HEADER, buffer, FONT_SIZE_1, TEXT_ALIGN_LEFT, isNotFilteringCC);
	}
#if defined(TONE_REPLY_ENABLED)
	else if ((radioMode == RADIO_MODE_ANALOG) && toneReplyIsEnabled() && (isVFODualWatchScanning == false) && (isVFOSweepScanning == false))
	{
		// R99-TONE / R115-UI: «Тон-відгук» увімкнено -- значок «ехо» «•))» на місці CC (в FM CC не показується, місце вільне); під час тону -- інверсно
		drawToneReplyIcon((int16_t)(COLOR_CODE_X_CENTER + (itemOffset * 3)), toneReplyIsTransmitting());
	}
#endif
#if defined(DUAL_CHANNEL_ENABLED)
	}   // R98-FIX5 Б1: кінець частини, якої в шапці режиму нема (режим, тони/TS, APRS, потужність, CC)
#endif

#if defined(HAS_COLOURS) || defined(PLATFORM_MD9600)
#if defined(ALTERNATES_TIME_AND_BATTERY_DISPLAY)
	if (ticksTimerHasExpired(&batOrTimeTimer))
	{
		displayTimeInHeader = !displayTimeInHeader;
		// Alternates Time/Battery display, at a rate of 2 minutes / 20 seconds, but
		// once the battery is low, only battery is displayed, as a warning measure.
		ticksTimerStart(&batOrTimeTimer, (displayTimeInHeader ? (2U * (60U * 1000U)) : (20U * 1000U)));
	}

	// Never display time when battery is low
	bool displayTime = (settingsIsOptionBitSet(BIT_DISPLAY_TIME_IN_HEADER) && displayTimeInHeader && (forceBatteryDisplay == false) && (batteryIsLow == false));
#else
	bool displayTime = (settingsIsOptionBitSet(BIT_DISPLAY_TIME_IN_HEADER) && (forceBatteryDisplay == false) && (batteryIsLow == false));
#endif
#endif
	// Display battery percentage/voltage
	bool apoEnabled = (nonVolatileSettings.apo > 0);

#if defined(HAS_GPS)
#if defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#if defined(DUAL_CHANNEL_ENABLED)
	if ((SETTINGS_GPS_MODE_EFFECTIVE(nonVolatileSettings) >= GPS_MODE_ON) && (dwOnly == false))   // R98-FIX5 Б1: у шапці режиму GPS нема
#else
	if (SETTINGS_GPS_MODE_EFFECTIVE(nonVolatileSettings) >= GPS_MODE_ON)
#endif
	{
		displayPrintCore(DISPLAY_SIZE_X - (50 + (displayTime ? 2 : 0)),
				DISPLAY_Y_POS_HEADER, currentLanguage->gps, ((gpsData.Status & GPS_STATUS_HAS_FIX) ? FONT_SIZE_1_BOLD : FONT_SIZE_1), TEXT_ALIGN_LEFT, false);
	}
#endif
#endif

	// Форк (#6): відступ справа під годинник. За замовчуванням 0 -- заряд
	// праворуч, як і було. Коли показуємо годинник, зсуваємо заряд ліворуч.
	int16_t headerRightMargin = 0;

#if defined(HAS_COLOURS) || defined(PLATFORM_MD9600)
	if (displayTime)
	{
		time_t_custom t = uiDataGlobal.dateTimeSecs + ((nonVolatileSettings.timezone & 0x80) ? ((nonVolatileSettings.timezone & 0x7F) - 64) * (15 * 60) : 0);

		gmtime_r_Custom(&t, &timeAndDate);

		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%02u%c%02u", timeAndDate.tm_hour, (((timeAndDate.tm_sec % 2) == 0) ? ':' : ' ') ,timeAndDate.tm_min);
		displayPrintCore(0, DISPLAY_Y_POS_HEADER, buffer, (apoEnabled ? FONT_SIZE_1_BOLD : FONT_SIZE_1), TEXT_ALIGN_RIGHT, false);

		// Форк (#6): раніше при увімкненому годиннику заряд не показувався
		// взагалі -- годинник і заряд ділили той самий правий кут (if/else).
		// Тепер годинник лишається праворуч, а заряд зсуваємо ліворуч на його
		// ширину плюс невеликий проміжок.
		headerRightMargin = (int16_t)((strlen(buffer) * 6) + 3);
	}
#endif
	{
		if (settingsIsOptionBitSet(BIT_BATTERY_VOLTAGE_IN_HEADER))
		{
			int16_t xV = (DISPLAY_SIZE_X - headerRightMargin - ((4 * 6) + 3));

			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%2d", volts);
			displayPrintCore(xV, DISPLAY_Y_POS_HEADER, buffer, (apoEnabled ? FONT_SIZE_1_BOLD : FONT_SIZE_1), TEXT_ALIGN_LEFT, ((batteryIsLow ? scanBlinkPhase : false)));

			displayDrawRect(xV + (6 * 2), DISPLAY_Y_POS_HEADER + 5, 2, 2, ((batteryIsLow ? !scanBlinkPhase : true)));

			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%1dV", mvolts);
			displayPrintCore(xV + (6 * 2) + 3, DISPLAY_Y_POS_HEADER, buffer, (apoEnabled ? FONT_SIZE_1_BOLD : FONT_SIZE_1), TEXT_ALIGN_LEFT, ((batteryIsLow ? scanBlinkPhase : false)));
		}
		else
		{
			snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d%%", batteryPercentage);
			int16_t batW = (int16_t)(strlen(buffer) * 6);
			displayPrintCore((DISPLAY_SIZE_X - headerRightMargin - batW), DISPLAY_Y_POS_HEADER, buffer, (apoEnabled ? FONT_SIZE_1_BOLD : FONT_SIZE_1), TEXT_ALIGN_LEFT, ((batteryIsLow ? scanBlinkPhase : false)));
		}
	}

#if defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)
	// Unread encrypted-SMS indicator: a small envelope + count at the top-right of the
	// main area. The receive pop-up (uiNotificationShow) is the alert; this is the
	// persistent reminder. Drawn only when there are unread Inbox messages.
	{
		int unread = (isVFOSweepScanning ? 0 : dmrSmsUnreadCount());
#if defined(EFIR_ENABLED)
		if (efirIsActive())
		{
			unread = 0;   // «Ефір»: конверт -- фішка в рядку стану (uiEfir.c)
		}
#endif   // R121-AUDIT: у спектрі на y=14 -- графік (конверт затирався стовпчиками)
#if defined(DUAL_CHANNEL_ENABLED)
		if (dwOnly)
		{
			unread = 0;   // R98-FIX13 В: на екрані режиму конверти -- у шапці режиму (нижче, dwHeaderEnvelopes), не на y=14 (там картка A)
		}
#endif
		if (unread > 0)
		{
			// R15: конверт спільний з APRS (drawMsgEnvelope), справа; блок притиснутий до правого краю. Число -- справжнє (до 99).
#if defined(DUAL_CHANNEL_ENABLED)
			// R98-FIX11 А1/А2: ліворуч від замка (якщо він є), верх і низ -- як у замка (y=14..22)
			drawMsgEnvelope(headerEnvelopeX((unsigned)unread), MSG_ENV_Y, 'D', (unsigned)unread);
#else
			// R122-AUDITFIX Р2-4: і тут ліворуч від замка AES (конверт y=16..24 перетинався із замком y=14..22, x=147..156); висота -- стокова
			drawMsgEnvelope(headerEnvelopeX((unsigned)unread), DISPLAY_Y_POS_BAR + 6, 'D', (unsigned)unread);
#endif
		}
	}
#endif

#if defined(APRS_RX)
	// R13/R15: лічильник НЕпрочитаних повідомлень APRS -- окремий від лічильника SMS DMR (той вище, справа). Конверт ТОЙ САМИЙ,
	// що й у DMR (drawMsgEnvelope), ліворуч (x=2) тієї ж смуги; відрізняє лише літера "A" (у DMR -- "D"). Число (до 99) праворуч.
	// Зникає, коли непрочитаних нема; оновлюється при кожному малюванні шапки (прийшло нове --
	// шапку перемальовує сам прийом: картка повідомлення закривається через RED, після чого екран малюється з нуля).
	{
		const aprsMsgBox_t *ab = aprsModeMsgBox();
		unsigned aun = (((ab != NULL) && (isVFOSweepScanning == false)) ? aprsMsgUnreadCount(ab) : 0U);   // R121-AUDIT: у спектрі -- графік
#if defined(EFIR_ENABLED)
		if (efirIsActive())
		{
			aun = 0U;   // «Ефір»: конверт -- фішка в рядку стану (uiEfir.c)
		}
#endif
#if defined(DUAL_CHANNEL_ENABLED)
		if (dwOnly)
		{
			aun = 0U;   // R98-FIX13 В: див. вище
		}
#endif

		if (aun > 0U)
		{
#if defined(DUAL_CHANNEL_ENABLED)
			drawMsgEnvelope(2, MSG_ENV_Y, 'A', aun);   // R98-FIX11 А2: та сама висота, що в «D ✉ N» і замка
#else
			drawMsgEnvelope(2, DISPLAY_Y_POS_BAR + 6, 'A', aun);
#endif
		}
	}
#endif

#if defined(DUAL_CHANNEL_ENABLED) && (defined(APRS_RX) || (defined(ENABLE_AES) && defined(ENABLE_DMR_DATA)))
	if (dwOnly)
	{
		dwHeaderEnvelopes(uiUnreadCount('A'), uiUnreadCount('D'));   // R98-FIX13 В: «A ✉ N» ліворуч, «D ✉ N» праворуч; ті самі лічильники, що на звичайному екрані
	}
#endif

	displayThemeResetToDefault();
#if defined(DUAL_CHANNEL_ENABLED)
	currentChannelData = savedChannelData;
#endif
}

#if defined(DUAL_CHANNEL_ENABLED)
#undef trxGetMode
#undef trxGetBandwidthIs25kHz
#undef trxGetDMRTimeSlot
#undef trxGetDMRColourCode
#undef tsGetManualOverrideFromCurrentChannel

void uiUtilityRenderHeader(bool isVFODualWatchScanning, bool isVFOSweepScanning, bool forceBatteryDisplay)
{
	// R98-FIX6 А2: поки показано екран «Подвійного прийому», ЄДИНА шапка -- шапка режиму («DW», заряд, час). Раніше тік RSSI у паузі сканування
	// (state PAUSED = прийом/утримання в режимі, uiChannelMode()) і інші стокові шляхи малювали тут повну стокову шапку (режим, потужність, CC, TS) --
	// поверх шапки режиму, яку наступний кадр малював знову: «привиди» «3W»/«C1», що блимали під час прийому. Маршрутизація -- тут, для всіх викликачів.
	if ((menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE) && uiChannelModeDualScreenShown())
	{
		uiUtilityRenderHeaderDw(forceBatteryDisplay);
		return;
	}

	uiUtilityRenderHeaderCore(isVFODualWatchScanning, isVFOSweepScanning, forceBatteryDisplay, NULL);
}

void uiUtilityRenderHeaderForChannel(const uiHeaderOverride_t *ov, bool forceBatteryDisplay)
{
	uiUtilityRenderHeaderCore(false, false, forceBatteryDisplay, ov);
}

// R98-FIX5 Б1: шапка екрана «Подвійного прийому» -- лише «DW» ліворуч, заряд і час праворуч (як у стоку); S-метра нема (він у картці).
void uiUtilityRenderHeaderDw(bool forceBatteryDisplay)
{
#if defined(EFIR_ENABLED)
	(void)forceBatteryDisplay;
	efirRenderDwHeader();   // «Ефір»: фішки «DW», конверти, заряд, годинник
#else
	uiHeaderOverride_t ov = { .ch = NULL, .mode = 0U, .bw25 = 0U, .ts = 0U, .cc = 0U };

	uiUtilityRenderHeaderCore(false, false, forceBatteryDisplay, &ov);
#endif
}
#endif

void uiUtilityRedrawHeaderOnly(bool isVFODualWatchScanning, bool isVFOSweepScanning, bool forceBatteryDisplay)
{
#if defined(DUAL_CHANNEL_ENABLED)
	// R97-FIX7: екран режиму подвійного прийому -- clearRows(0,2) стирала б y=0..23, тобто верхню лінію картки A (y=11) і її початок.
	// Чистимо лише рядок шапки (y=0..DISPLAY_Y_POS_BAR-1) і малюємо шапку режиму (чергування -- з кодплага).
	if ((menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE) && uiChannelModeDualScreenShown())
	{
		displayFillRect(0, 0, DISPLAY_SIZE_X, DISPLAY_Y_POS_BAR, true);
		uiChannelModeDualRenderHeader(forceBatteryDisplay);

		if (uiNotificationIsVisible())
		{
			displayRender();
		}
		else
		{
#if defined(EFIR_ENABLED)
			displayRenderRows(0, ((EFIR_HEADER_H + 7) / 8));   // «Ефір»: шапка y=0..19
#else
			displayRenderRows(0, 2);
#endif
		}
		return;
	}
#endif
	if (isVFOSweepScanning)
	{
		displayFillRect(0, 0, DISPLAY_SIZE_X, 9, true);
	}
	else
	{
#if defined(PLATFORM_RD5R)
		displayClearRows(0, 1, false);
#else
		displayClearRows(0, 2, false);
#endif
	}

	uiUtilityRenderHeader(isVFODualWatchScanning, isVFOSweepScanning, forceBatteryDisplay);
	// uiUtilityRenderHeader малює й блок S-метра, а він лежить нижче за рядки шапки --
	// тож при увімкненій опції треба виштовхнути на LCD і його рядки теж.
	//
	// Форк (2026-09-18, баг #6): раніше тут ЗАВЖДИ був прямий displayRenderRows() -- в обхід
	// displayRender()/uiNotificationIsVisible(). Тому шапка (у т.ч. блок S-метра) могла
	// фізично проскочити на LCD поверх повноекранного сповіщення -- найпомітніше було з
	// попапом ПОТУЖНОСТІ: обробник зміни потужності в uiChannelMode.c кличе цю функцію
	// одразу після increasePowerLevel()/decreasePowerLevel(), тобто в той самий момент, коли
	// щойно показано попап. Той самий механізм, що вже захищає гучність/шумоподавлювач і
	// звичайний RSSI-таймер (menuRSSIScreen.c; періодичний тік у uiVFOMode.c/uiChannelMode.c,
	// гілка uiUtilityDrawRSSIBarGraph()) -- displayRender() сам перевіряє
	// uiNotificationIsVisible() і замість фізичного пуша перемальовує картку сповіщення.
	// Виправлення тут, в одному місці, захищає ВСІ виклики uiUtilityRedrawHeaderOnly()
	// одразу: і з обробника потужності (uiChannelMode.c), і з гілки Dual Watch періодичного
	// RSSI-тіку (uiVFOMode.c), і з гілки QSO caller-даних у uiChannelModeUpdateScreen()/
	// uiVFOModeUpdateScreen() -- без окремого нового механізму.
	if (uiNotificationIsVisible())
	{
		displayRender();
	}
	else
	{
#if defined(EFIR_ENABLED) && defined(ENABLE_FAST_SCAN)
		if (isVFOSweepScanning)
		{
			displayRenderRows(0, ((EFIR_HEADER_H + 7) / 8));   // «Ефір»: шапка спектра y=0..19
			return;
		}
#endif
		displayRenderRows(0, uiUtilityRSSIRenderEndRow(2));
	}
}

static void drawHeaderBar(int *barWidth, int16_t barHeight)
{
	*barWidth = CLAMP(*barWidth, 0, DISPLAY_SIZE_X);

	displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG_HEADER_TEXT);
	if (*barWidth)
	{
		displayFillRect(0, DISPLAY_Y_POS_BAR, *barWidth, barHeight, false);
	}

	// Clear the end of the bar area, if needed
	if (*barWidth < DISPLAY_SIZE_X)
	{
		displayFillRect(*barWidth, DISPLAY_Y_POS_BAR, (DISPLAY_SIZE_X - *barWidth), barHeight, true);
	}

	// Захисного очищення для S-метра тут більше не треба: відколи його блок переїхав із
	// шапки у власну смугу (y=44..59), ця функція з ним взагалі не перетинається, а його
	// залишки на переході RX->TX прибирає повне перемальовування екрана -- updateScreen()
	// і в uiChannelMode.c, і в uiVFOMode.c починається з displayClearBuf().

	displayThemeResetToDefault();
}

#if defined(HAS_COLOURS)
// Малює "повний блок" S-метра в шапці за зразком OpenGD77 RUS: мітка "S" + смуга в рамці +
// значення в дБм + рядок шкали "1 3 5 7 9" під смугою. Викликається ЛИШЕ коли увімкнено
// BIT_SHOW_SMETER_IN_HEADER (Options>Display), інакше uiUtilityDrawRSSIBarGraph нижче працює
// так само, як і завжди -- тож OFF-шлях лишається байт-в-байт незмінним.
//
// ЧОМУ ЗНАЧЕННЯ дБм РАНІШЕ ПОКАЗУВАЛОСЬ ЯК "-6" (виправлено 2026-09-04, знайдено на живій
// рації): попередня версія друкувала текст через displayPrintCore(..., TEXT_ALIGN_RIGHT).
// У цього API семантика x НЕ така, як здається: обрізання рядка рахується ДО вирівнювання і
// саме за переданим x (HX8353E_display.c, рядки 243-246):
//        if ((charWidth * sLen) + xPos > DISPLAY_SIZE_X) { sLen = (DISPLAY_SIZE_X - xPos) / charWidth; }
// а вже потім TEXT_ALIGN_RIGHT ПЕРЕЗАПИСУЄ x на (DISPLAY_SIZE_X - charWidth * sLen), тобто
// притискає текст до краю ЕКРАНА, а не до переданої координати. З x=146 обрізання давало
// sLen = (160-146)/6 = 2 символи, і від "-60dBm" лишалось рівно "-6" -- у колонці замка.
// Тому тут текст вирівнюється вручну (обчислюємо x самі) і друкується displayPrintAt, де
// x -- це справжня ліва координата, а умова обрізання не спрацьовує за побудовою.
static void drawSMeterBlock(int rssiDbm)
{
	char buf[16];
	int barWidth = CLAMP(smeterPixelPos(rssiDbm), 0, SMETER_BAR_WIDTH);
	int s9Pos = SMETER_S9_POS;

	// 0) Тонка RSSI-смуга в шапці тут НЕ малюється (на зразку RUS її теж немає), тож
	//    гасимо її смужку -- інакше при вмиканні опції там лишився б "прилиплий" залишок.
	//    y=10..13 -- нижче тексту шапки (2..9) і вище іконки замка AES (14..22).
	displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG_HEADER_TEXT);
	displayFillRect(0, DISPLAY_Y_POS_BAR, DISPLAY_SIZE_X, 4, true);
	displayThemeResetToDefault();

	// 1) Одним махом гасимо всю ділянку блока (y=42..63): не лишиться ані "хвоста"
	//    сильнішого сигналу, ані решток довшого напису дБм.
	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayFillRect(0, SMETER_BLOCK_Y, DISPLAY_SIZE_X, SMETER_BLOCK_H, true);
	displayThemeResetToDefault();

	// 2) Заповнення смуги (x=8.., y=44..51) -- тепер на всю внутрішню ширину рамки.
	if (barWidth)
	{
		displayThemeApply(THEME_ITEM_FG_RSSI_BAR, THEME_ITEM_BG);
		displayFillRect(SMETER_BAR_X, SMETER_BAR_Y, barWidth, SMETER_BAR_H, false);
		displayThemeResetToDefault();
	}

	// Частина понад S9 -- окремим кольором.
	if (barWidth > s9Pos)
	{
		displayThemeApply(THEME_ITEM_FG_RSSI_BAR_S9P, THEME_ITEM_BG);
		displayFillRect((SMETER_BAR_X + s9Pos), SMETER_BAR_Y, (barWidth - s9Pos), SMETER_BAR_H, false);
		displayThemeResetToDefault();
	}

	// 3) Рамка (x=0..159, y=42..53) -- охоплює смугу.
	//
	// УВАГА, ПАСТКА API (знайдено на живій рації 2026-09-04, фото денної теми): рамки не було
	// видно ВЗАГАЛІ від першої версії. displayDrawRect() зводиться до displayDrawFastHLine/
	// VLine, а ті ІНВЕРТУЮТЬ прапорець усередині (HX8353E_display.c:430-438):
	//        displayFillRect(x, y, w, 1, !isInverted);
	// Тобто isInverted=false дає ТЛО, а не передній план -- рамка малювалася кольором фону.
	// Це та сама пастка, що й у displayFillRoundRect. Усі інші видимі рамки в прошивці
	// передають true (menuRSSIScreen.c:126, uiUtilities.c:1756, uiNotification.c:214 тощо).
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	displayDrawRect(SMETER_FRAME_X, SMETER_BLOCK_Y, SMETER_FRAME_W, SMETER_FRAME_H, true);
	displayThemeResetToDefault();

	// 4) Поділки між рамкою і цифрами (y=54..55): без них цифри "висіли" окремо від приладу.
	//    Довгі -- під підписаними S (1,3,5,7,9), короткі -- під парними. Позиції рахує та сама
	//    smeterPixelPos(), що й довжину смуги, тож поділка, цифра й кінчик смуги збігаються.
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	for (int s = 1; s <= 9; s++)
	{
		int tx = (SMETER_BAR_X + smeterPixelPos(SMETER_S0 + (s * 4)));

		displayDrawFastVLine(tx, SMETER_TICK_Y, ((s & 1) ? SMETER_TICK_H_MAJOR : SMETER_TICK_H_MINOR), true);
	}
	displayThemeResetToDefault();

	// 5) Рядок шкали "1 3 5 7 9" (фарба y=57..63) -- СТРОГО під своїми поділками.
	//    Комірку зсуваємо на SMETER_GLYPH_INK_CX, а не на півширини комірки: інакше цифра
	//    стоїть на піксель лівіше за поділку (див. коментар при константі).
	displayThemeApply(THEME_ITEM_FG_DECORATION, THEME_ITEM_BG);
	for (int s = 1; s <= 9; s += 2)
	{
		char digit[2];

		snprintf(digit, sizeof digit, "%d", s);
		displayPrintAt(((SMETER_BAR_X + smeterPixelPos(SMETER_S0 + (s * 4))) - SMETER_GLYPH_INK_CX),
				SMETER_SCALE_Y, digit, FONT_SIZE_1);
	}
	displayThemeResetToDefault();

	// 5) Значення в дБм -- на рядку шкали, праворуч від цифр (див. коментар вище про те,
	//    чому НЕ всередині смуги). Координату рахуємо самі: displayPrintCore з
	//    TEXT_ALIGN_RIGHT тут не годиться -- він обрізає рядок ще до вирівнювання і за
	//    переданим x. Обмеження знизу гарантує проміжок від цифри "9" навіть якби
	//    значення виявилось довшим за очікувані 4 символи.
	snprintf(buf, sizeof buf, "%d", rssiDbm);

	int textX = (SMETER_VALUE_RIGHT - ((int)strlen(buf) * SMETER_FONT_W));

	if (textX < SMETER_VALUE_MIN_X)
	{
		textX = SMETER_VALUE_MIN_X;
	}

	displayThemeApply(THEME_ITEM_FG_DEFAULT, THEME_ITEM_BG);
	displayPrintAt(textX, SMETER_SCALE_Y, buf, FONT_SIZE_1);
	displayThemeResetToDefault();
}
#endif // HAS_COLOURS

// Чи можна МАЛЮВАТИ блок S-метра просто зараз?
//
// ЗНАЙДЕНО НА ЖИВІЙ РАЦІЇ (2026-09-04, фото екрана супутника): блок ліз поверх чужих
// екранів. Помилка була в припущенні "смуга y=42..63 вільна". Вона вільна на ГОЛОВНИХ
// екранах (канал і VFO, разом з показом QSO -- там контакт на y=16, а рядок каналу з y=64),
// але uiUtilityDrawRSSIBarGraph() викликається з uiUtilityRenderHeader(), а ту кличуть ще
// й екран супутника (menuSatelliteScreen.c:376 і :1490), Останні почуті
// (menuLastHeard.c:142) та періодичне оновлення шапки в головному циклі
// (applicationMain.c:810) -- для БУДЬ-ЯКОГО поточного екрана.
//
// На екрані супутника в цій смузі стоять азимут/елевація (y=58) і частоти, тож зелена
// смуга, цифри шкали "1 3 5 7 9" та значення дБм друкувалися просто поверх них: у рядку
// "Az:229° El:-69°" з'являлись чужі цифри, а праворуч -- "-114" від S-метра.
//
// Тому блок малюється лише там, де ця смуга справді наша. Скрізь інде -- звичайна тонка
// смуга в шапці, тобто рівно та поведінка, що була до появи опції.
static bool smeterBlockIsAllowed(void)
{
#if defined(HAS_COLOURS)
#if !defined(LANGUAGE_BUILD_UKRAINIAN)
	if (settingsIsOptionBitSet(BIT_SHOW_SMETER_IN_HEADER) == false)
	{
		return false;
	}
#endif
	// Українська збірка (ui1, 2026-10-04): S-метр завжди увімк -- пункт у «Дисплей» прибрано,
	// біт BIT_SHOW_SMETER_IN_HEADER вважаємо встановленим (самого біта не чіпаємо).

	int menu = menuSystemGetCurrentMenuNumber();
	if ((menu != UI_CHANNEL_MODE) && (menu != UI_VFO_MODE))
	{
		return false;
	}

	// Подвійна висота тексту ("Дисплей > Розмір тексту: 2", BIT_UI_USES_DOUBLE_HEIGHT)
	// з'їдає цю смугу В БУДЬ-ЯКОМУ режимі, не лише в аналоговому:
	//   * рядок позивного/TG малюється на DISPLAY_Y_POS_CONTACT (24) шрифтом FONT_SIZE_3
	//     (FONT_SIZE_3_HEIGHT = 16). При подвійній висоті це 32 пікселі, тобто y=24..55 --
	//     нижня половина лягає просто в блок (uiUtilities.c:1751,
	//     displayPrintCoreDoubleHeight);
	//   * в аналоговому режимі туди ж зсувається рядок "SQL:%".
	//
	// ЗНАЙДЕНО НА ЖИВІЙ РАЦІЇ (2026-09-04, фото каналу в DMR з розміром тексту 2): попередня
	// умова перевіряла подвійну висоту ЛИШЕ для аналогового режиму, тож у DMR блок усе одно
	// малювався й розрізав назву групи навпіл.
	if (UI_USES_DOUBLE_HEIGHT())
	{
		return false;
	}

	return true;
#else
	return false;
#endif
}

// Зсув рядка позивного/назви каналу вниз, коли блок S-метра на екрані.
//
// ЗНАЙДЕНО НА ЖИВІЙ РАЦІЇ (фото користувача): блок кінчається на y=63, а
// DISPLAY_Y_POS_CHANNEL_FIRST_LINE = 64 -- тобто цифри шкали і рядок позивного стоять
// упритул, без жодного пікселя між ними. Плюс нижче лишалась велика порожнеча, і екран
// виглядав нерівномірно.
//
// +8 обрано не на око: рядок позивного займає 16px (FONT_SIZE_3), другий рядок стоїть на
// y=96, зона -- на y=114. Зсув 64 -> 72 дає 72..87, тобто проміжок 8px і від шкали, і до
// другого рядка. Більший зсув з'їв би цей другий проміжок, менший лишив би екран таким
// самим тісним зверху.
#define SMETER_TEXT_SHIFT              8

int16_t uiUtilityChannelFirstLineY(void)
{
#if defined(HAS_COLOURS)
	if (smeterBlockIsAllowed())
	{
		return (DISPLAY_Y_POS_CHANNEL_FIRST_LINE + SMETER_TEXT_SHIFT);
	}
#endif
	// S-метр вимкнено -> координата рівно та, що була до появи опції.
	return DISPLAY_Y_POS_CHANNEL_FIRST_LINE;
}

// Останній рядок (по 8px), який треба виштовхнути на LCD після оновлення RSSI. Місця
// виклику історично рендерили лише rows 1..2 (y=8..15) -- "там, де смуга". Коли блок
// S-метра увімкнено, він живе нижче (y=44..59), тож без цього оновлення просто не
// доїжджало б до екрана. Коли опція вимкнена -- повертає те саме значення, що й було,
// тож поведінка лишається байт-в-байт незмінною.
int16_t uiUtilityRSSIRenderEndRow(int16_t defaultEndRow)
{
#if defined(EFIR_ENABLED)
	if (efirIsActive())
	{
		return MAX(defaultEndRow, ((EFIR_HEADER_H + 7) / 8));   // «Ефір»: шапка до y=19 (рядок 2); низ екрана efirDrawLower() виштовхує сам
	}
#endif
#if defined(HAS_COLOURS)
	if (smeterBlockIsAllowed() && (defaultEndRow < SMETER_RENDER_END_ROW))
	{
		return SMETER_RENDER_END_ROW;
	}
#endif
	return defaultEndRow;
}

void uiUtilityDrawRSSIBarGraph(void)
{
#if defined(DUAL_CHANNEL_ENABLED)
	if (uiChannelModeDualScreenShown() || uiChannelModeDualDetailsShown())
	{
		return;   // R97-FIX5: екран «Подвійного прийому» має власний S-метр (нижній рядок); стоковий блок/смуга не малюються (R98-FIX1 В2: і в панелі деталей SK1)
	}
#endif
#if defined(EFIR_ENABLED)
	if (efirIsActive())
	{
		efirDrawLower();   // «Ефір»: стан, графік і S-метр унизу екрана
		return;
	}
#endif
	int rssi = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);
	int rssiDbmRaw = rssi; // необроблене значення в дБм -- для текстового виводу нижче, до масштабування

	if ((rssi > SMETER_S9) && (trxGetMode() == RADIO_MODE_ANALOG))
	{
		// In Analog mode, the max RSSI value from the hardware is over S9+60.
		// So scale this to fit in the last 30% of the display
		rssi = ((rssi - SMETER_S9) / STRONG_SIGNAL_RESCALE) + SMETER_S9;

		// in Digital mode. The maximum signal is around S9+10 dB.
		// So no scaling is required, as the full scale value is approximately S9+10dB
	}


	// Scale the entire bar by 2.
	// Because above S9 the values are scaled to 1/5. This results in the signal below S9 being doubled in scale
	// Signals above S9 the scales is compressed to 2/5.
	rssi = (rssi - SMETER_S0) * 2;

#if defined(HAS_COLOURS)
	// Блок S-метра стоїть у смузі y=42..63. Умови, за яких вона справді наша, зібрані в
	// smeterBlockIsAllowed() -- зокрема перевірка поточного екрана: ця функція викликається
	// з uiUtilityRenderHeader(), а її кличуть і екран супутника, і Останні почуті.
	if (smeterBlockIsAllowed())
	{
		drawSMeterBlock(rssiDbmRaw); // весь перерахунок рівня -- усередині, із сирих дБм
		return;
	}
#endif

	int barWidth = ((rssi * rssiMeterHeaderBarNumUnits) / rssiMeterHeaderBarDivider);

	drawHeaderBar(&barWidth, 4);

#if defined(HAS_COLOURS)
	int xPos = 0;

	if (rssi > SMETER_S9)
	{
		xPos = (rssiMeterHeaderBar[9] * 2);

		if (barWidth > xPos)
		{
			displayThemeApply(THEME_ITEM_FG_RSSI_BAR_S9P, THEME_ITEM_BG_HEADER_TEXT);
			displayFillRect(xPos, DISPLAY_Y_POS_BAR, (barWidth - xPos), 4, false);
			displayThemeResetToDefault();
		}
	}
#endif

#if 0 // Commented for now, maybe an option later.
	int currentMode = trxGetMode();
	for (uint8_t i = 1; ((i < 10) && (xPos <= barWidth)); i += 2)
	{
		if ((i <= 9) || (currentMode == RADIO_MODE_DIGITAL))
		{
			xPos = rssiMeterHeaderBar[i];
		}
		else
		{
			xPos = ((rssiMeterHeaderBar[i] - rssiMeterHeaderBar[9]) / STRONG_SIGNAL_RESCALE) + rssiMeterHeaderBar[9];
		}
		xPos *= 2;

		ucDrawFastVLine(xPos, (DISPLAY_Y_POS_BAR + 1), 2, false);
	}
#endif
}

void uiUtilityDrawFMMicLevelBarGraph(void)
{
	trxReadVoxAndMicStrength();

	uint16_t micdB =
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
			trxTxMic + // trxTxMic is in 0.2dB unit
			((nonVolatileSettings.micGainFM) * 15)   //  mic gain adjustment is 3dB per increment of micGainFM, so scale it to 0.2dB increments

#else
			(trxTxMic >> 1) // trxTxMic is in 0.5dB unit, displaying 50dB .. 100dB
#endif
			;

	int barWidth = SAFE_MIN(
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
			((uint16_t)(((float)DISPLAY_SIZE_X / 200.0) * ((float)micdB - 150.0))) // display from 30dB to 70dB, = 150 to  350 units and span over 160pix
#else
			((uint16_t)(((float)DISPLAY_SIZE_X / 50.0) * ((float)micdB - 50.0))) // display from 50dB to 100dB, span over 128pix
#endif
			, DISPLAY_SIZE_X);

#if defined(EFIR_ENABLED)
	if (efirDrawMicLevel(barWidth))
	{
		return;   // «Ефір»: смуга MIC на місці S-метра
	}
#endif
	drawHeaderBar(&barWidth, 4);
}

void uiUtilityDrawDMRMicLevelBarGraph(void)
{
	int barWidth = ((uint16_t)(sqrt(micAudioSamplesTotal) * 1.5));
#if defined(EFIR_ENABLED)
	if (efirDrawMicLevel(barWidth))
	{
		return;   // «Ефір»: смуга MIC на місці S-метра
	}
#endif
	drawHeaderBar(&barWidth, 4);
}

void setOverrideTGorPC(uint32_t tgOrPc, bool privateCall)
{
	uiDataGlobal.tgBeforePcMode = 0;

	if (privateCall)
	{
		// Private Call

		if ((trxTalkGroupOrPcId >> 24) != PC_CALL_FLAG)
		{
			// if the current Tx TG is a TalkGroup then save it so it can be restored after the end of the private call
			uiDataGlobal.tgBeforePcMode = trxTalkGroupOrPcId;
		}

		tgOrPc |= (PC_CALL_FLAG << 24);
	}

	settingsSet(nonVolatileSettings.overrideTG, tgOrPc);
}

void uiUtilityDisplayFrequency(uint8_t y, bool isTX, bool hasFocus, uint32_t frequency, bool displayVFOChannel, bool isScanMode, uint8_t dualWatchVFO)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	int val_before_dp = frequency / 100000;
	int val_after_dp = frequency - val_before_dp * 100000;
#if ! defined(HAS_COLOURS)
	uint16_t yFont3 = y;
	uint16_t yFont1 = y;
#else
	bool dblHeight = UI_USES_DOUBLE_HEIGHT();
	bool isTransmitting = isTransmittingIgnoringAPRSBeaconing();
	bool displayDblHeightAndRX = (dblHeight && !isTX && !isScanMode && !isTransmitting);
	bool displayFocusAndDblHeight = (dblHeight && ((hasFocus || !displayVFOChannel) && !isScanMode && !isTransmitting));
	bool displayFrequencyScannningAndDblHeight = (dblHeight && !isTX && (uiVFOModeSweepScanning(true) || isScanMode));
	uint16_t yFont3 = (y - ((displayFocusAndDblHeight || (displayFrequencyScannningAndDblHeight && isScanMode)) ? FONT_SIZE_3_HEIGHT : (displayDblHeightAndRX ? FONT_SIZE_3_HEIGHT : 0)));
	uint16_t yFont1 = (y - ((displayFocusAndDblHeight || (displayFrequencyScannningAndDblHeight && isScanMode)) ? FONT_SIZE_1_HEIGHT : (displayDblHeightAndRX ? FONT_SIZE_3_HEIGHT : 0)));

	if (displayFrequencyScannningAndDblHeight)
	{
		displayFocusAndDblHeight = true;

		if (!isScanMode) // Only apply in sweep scanning
		{
			yFont3 = y -
#if defined(PLATFORM_VARIANT_DM1701)
					8;
#else
					4;
#endif
			yFont1 = yFont3 + FONT_SIZE_1_HEIGHT;
		}
		else if (isScanMode && displayVFOChannel && (dualWatchVFO == 2U)) /* DualWatch's VFO B */
		{
			yFont3 += (FONT_SIZE_3_HEIGHT / 2) +
#if defined(PLATFORM_VARIANT_DM1701)
					0;
#else
					6;
#endif
			yFont1 += (FONT_SIZE_3_HEIGHT / 2) +
#if defined(PLATFORM_VARIANT_DM1701)
					0;
#else
					6;
#endif
		}
	}
	else if (displayFocusAndDblHeight && !displayVFOChannel && isTX)
	{
		yFont3 += (FONT_SIZE_3_HEIGHT / 2) + 4;
		yFont1 += (FONT_SIZE_3_HEIGHT / 2) + 4;
	}
#endif

	displayThemeApply(isTX ? THEME_ITEM_FG_TX_FREQ : THEME_ITEM_FG_RX_FREQ, THEME_ITEM_BG);

	// Focus + direction
	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%c%c", ((hasFocus && !isScanMode) ? '>' : ' '), (isTX ? 'T' : 'R'));

	displayPrintAtDoubleHeight(0, yFont3, buffer, FONT_SIZE_3, displayFocusAndDblHeight);

	// VFO
	if (displayVFOChannel)
	{
		displayPrintAtDoubleHeight(16, (yFont1 + VFO_LETTER_Y_OFFSET), (((dualWatchVFO == 0) && (nonVolatileSettings.currentVFONumber == 0)) || (dualWatchVFO == 1)) ? "A" : "B", FONT_SIZE_1, displayFocusAndDblHeight);
	}

	// Frequency
	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d.%05d", val_before_dp, val_after_dp);
	displayPrintAtDoubleHeight(FREQUENCY_X_POS, yFont3, buffer, FONT_SIZE_3, displayFocusAndDblHeight);
	displayPrintAtDoubleHeight(DISPLAY_SIZE_X - (3 * 8), yFont3, "MHz", FONT_SIZE_3, displayFocusAndDblHeight);

	displayThemeResetToDefault();
}

size_t dcsPrintf(char *dest, size_t maxLen, char *prefix, uint16_t tone)
{
	return snprintf(dest, maxLen, "%sD%03X%c", (prefix ? prefix : ""), (tone & ~CSS_TYPE_DCS_MASK), ((tone & CSS_TYPE_DCS_INVERTED) ? 'I' : 'N'));
}

void freqEnterReset(void)
{
	memset(uiDataGlobal.FreqEnter.digits, '-', FREQ_ENTER_DIGITS_MAX);
	uiDataGlobal.FreqEnter.index = 0;
}

int freqEnterRead(int startDigit, int endDigit, bool simpleDigits)
{
	int result = 0;

	if (((startDigit >= 0) && (startDigit <= FREQ_ENTER_DIGITS_MAX)) && ((endDigit >= 0) && (endDigit <= FREQ_ENTER_DIGITS_MAX)))
	{
		for (int i = startDigit; i < endDigit; i++)
		{
			result = result * 10;
			if ((uiDataGlobal.FreqEnter.digits[i] >= '0') && (uiDataGlobal.FreqEnter.digits[i] <= '9'))
			{
				result = result + uiDataGlobal.FreqEnter.digits[i] - '0';
			}
			else
			{
				if (simpleDigits) // stop here, simple numbers are wanted
				{
					result /= 10;
					break;
				}
			}
		}
	}

	return result;
}

int getBatteryPercentage(void)
{
	return SAFE_MAX(0, SAFE_MIN(((int)(((averageBatteryVoltage - CUTOFF_VOLTAGE_UPPER_HYST) * 100) / (BATTERY_MAX_VOLTAGE - CUTOFF_VOLTAGE_UPPER_HYST))), 100));
}

void getBatteryVoltage(int *volts, int *mvolts)
{
	*volts = (int)(averageBatteryVoltage / 10);
	*mvolts = (int)(averageBatteryVoltage - (*volts * 10));
}

bool increasePowerLevel(bool allowFullPower)
{
	bool powerHasChanged = false;

	if (currentChannelData->libreDMR_Power != 0x00)
	{
		if (currentChannelData->libreDMR_Power < (MAX_POWER_SETTING_NUM - 1 + CODEPLUG_MIN_PER_CHANNEL_POWER) + (allowFullPower ? 1 : 0))
		{
			currentChannelData->libreDMR_Power++;
			trxSetPowerFromLevel(currentChannelData->libreDMR_Power - 1);
			powerHasChanged = true;
		}
	}
	else
	{
		if (nonVolatileSettings.txPowerLevel < (MAX_POWER_SETTING_NUM - 1 + (allowFullPower ? 1 : 0)))
		{
			settingsIncrement(nonVolatileSettings.txPowerLevel, 1);
			trxSetPowerFromLevel(nonVolatileSettings.txPowerLevel);
			powerHasChanged = true;
		}
	}

	announceItem(PROMPT_SEQUENCE_POWER, PROMPT_THRESHOLD_3);

#if defined(EFIR_ENABLED)
	if (efirShowPower() == false)   // «Ефір»: потужність видно в рядку зони -- без спливаючого вікна
#endif
	uiNotificationShow(NOTIFICATION_TYPE_POWER, NOTIFICATION_ID_POWER, 1000, NULL, true);

	return powerHasChanged;
}

bool decreasePowerLevel(void)
{
	bool powerHasChanged = false;

	if (currentChannelData->libreDMR_Power != 0x00)
	{
		if (currentChannelData->libreDMR_Power > CODEPLUG_MIN_PER_CHANNEL_POWER)
		{
			currentChannelData->libreDMR_Power--;
			trxSetPowerFromLevel(currentChannelData->libreDMR_Power - 1);
			powerHasChanged = true;
		}
	}
	else
	{
		if (nonVolatileSettings.txPowerLevel > 0)
		{
			settingsDecrement(nonVolatileSettings.txPowerLevel, 1);
			trxSetPowerFromLevel(nonVolatileSettings.txPowerLevel);
			powerHasChanged = true;
		}
	}

	announceItem(PROMPT_SEQUENCE_POWER, PROMPT_THRESHOLD_3);

#if defined(EFIR_ENABLED)
	if (efirShowPower() == false)   // «Ефір»: потужність видно в рядку зони -- без спливаючого вікна
#endif
	uiNotificationShow(NOTIFICATION_TYPE_POWER, NOTIFICATION_ID_POWER, 1000, NULL, true);

	return powerHasChanged;
}

ANNOUNCE_STATIC void announceRadioMode(bool voicePromptWasPlaying)
{
	int radioMode = trxGetMode();

	if (!voicePromptWasPlaying)
	{
		voicePromptsAppendLanguageString(currentLanguage->mode);
	}
	voicePromptsAppendPrompt(((radioMode == RADIO_MODE_DIGITAL) ? PROMPT_DMR : PROMPT_FM));

	if ((radioMode == RADIO_MODE_ANALOG) && (currentChannelData->aprsConfigIndex != 0))
	{
		voicePromptsAppendLanguageString(currentLanguage->APRS);
	}
}

ANNOUNCE_STATIC void announceZoneName(bool voicePromptWasPlaying)
{
	char nameBuf[17];

	if (!voicePromptWasPlaying)
	{
		voicePromptsAppendLanguageString(currentLanguage->zone);
	}

	codeplugUtilConvertBufToDisplayString(currentZone.name, nameBuf, 16);

	if (strcmp(nameBuf, currentLanguage->all_channels) == 0)
	{
		voicePromptsAppendLanguageString(currentLanguage->all_channels);
	}
	else
	{
		voicePromptsAppendString(nameBuf);
	}
}

ANNOUNCE_STATIC void announceDistance(bool voicePromptWasPlaying)
{
	char distBuf[SCREEN_LINE_BUFFER_SIZE];

	if ((currentChannelData->NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 != -1) &&
		(SETTINGS_CHANNEL_DISTANCE_EFFECTIVE() || ((ROAMING_EFFECTIVE() != ROAMING_OFF) && (CODEPLUG_ZONE_IS_ALLCHANNELS(currentZone) == false))))
	{
		if (!voicePromptWasPlaying)
		{
			voicePromptsAppendPrompt(PROMPT_DISTANCE);
		}

		uint32_t intPart = (currentChannelData->NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 / 10);
		uint32_t decPart = (currentChannelData->NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10 - (intPart * 10));

		if (decPart != 0)
		{
			snprintf(distBuf, SCREEN_LINE_BUFFER_SIZE, "%u.%u", intPart, decPart);
		}
		else
		{
			snprintf(distBuf, SCREEN_LINE_BUFFER_SIZE, "%u", intPart);
		}

		voicePromptsAppendString(distBuf);

		voicePromptsAppendPrompt(PROMPT_KILOMETERS);
	}
}

ANNOUNCE_STATIC void announceContactNameTgOrPc(bool voicePromptWasPlaying)
{
	if (nonVolatileSettings.overrideTG == 0)
	{
		char nameBuf[17];

		if (!voicePromptWasPlaying)
		{
			voicePromptsAppendLanguageString(currentLanguage->contact);
		}

		codeplugUtilConvertBufToDisplayString(currentContactData.name, nameBuf, 16);
		voicePromptsAppendString(nameBuf);
	}
	else
	{
		char buf[17];

		itoa(nonVolatileSettings.overrideTG & 0xFFFFFF, buf, 10);
		if ((nonVolatileSettings.overrideTG >> 24) == PC_CALL_FLAG)
		{
			if (!voicePromptWasPlaying)
			{
				voicePromptsAppendLanguageString(currentLanguage->private_call);
			}
			voicePromptsAppendString("ID");
		}
		else
		{
			voicePromptsAppendPrompt(PROMPT_TALKGROUP);
		}
		voicePromptsAppendString(buf);
	}
}

ANNOUNCE_STATIC void announcePowerLevel(bool voicePromptWasPlaying)
{
	uint8_t powerLevel = trxGetPowerLevel();

	if (!voicePromptWasPlaying)
	{
		voicePromptsAppendPrompt(PROMPT_POWER);
	}

	if (powerLevel < 9)
	{
		voicePromptsAppendString((char *)getPowerLevel(powerLevel));
		switch(powerLevel)
		{
			case 0://50mW
			case 1://250mW
			case 2://500mW
			case 3://750mW
				voicePromptsAppendPrompt(PROMPT_MILLIWATTS);
				break;

			case 4://1W
				voicePromptsAppendPrompt(PROMPT_WATT);
				break;

			default:
				voicePromptsAppendPrompt(PROMPT_WATTS);
				break;
		}
	}
	else
	{
		voicePromptsAppendLanguageString(currentLanguage->user_power);
	}
}

#if defined(PLATFORM_GD77S)
void announceEcoLevel(bool voicePromptWasPlaying)
{
	if (!voicePromptWasPlaying)
	{
		voicePromptsAppendLanguageString(currentLanguage->eco_level);
	}

	voicePromptsAppendInteger(nonVolatileSettings.ecoLevel);
}
#endif

ANNOUNCE_STATIC void announceTemperature(bool voicePromptWasPlaying)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	int temperature = getTemperature();

	if (!voicePromptWasPlaying)
	{
		voicePromptsAppendLanguageString(currentLanguage->temperature);
	}

	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d.%1d", (temperature / 10), (temperature % 10));
	voicePromptsAppendString(buffer);
	voicePromptsAppendLanguageString(currentLanguage->celcius);
}

ANNOUNCE_STATIC void announceBatteryVoltage(void)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	int volts, mvolts;

	voicePromptsAppendLanguageString(currentLanguage->battery);
	getBatteryVoltage(&volts,  &mvolts);
	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, " %1d.%1d", volts, mvolts);
	voicePromptsAppendString(buffer);
	voicePromptsAppendPrompt(PROMPT_VOLTS);
}

ANNOUNCE_STATIC void announceBatteryPercentage(void)
{
	voicePromptsAppendLanguageString(currentLanguage->battery);
	voicePromptsAppendInteger(getBatteryPercentage());
	voicePromptsAppendPrompt(PROMPT_PERCENT);
}

ANNOUNCE_STATIC void announceTS(void)
{
	if (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_FORCE_DMO) == 0)
	{
		voicePromptsAppendLanguageString(currentLanguage->timeSlot);
	}
	else
	{
		voicePromptsAppendString("DMO");
	}
	voicePromptsAppendInteger(trxGetDMRTimeSlot() + 1);
}

ANNOUNCE_STATIC void announceCC(void)
{
	voicePromptsAppendLanguageString(currentLanguage->colour_code);
	voicePromptsAppendInteger(trxGetDMRColourCode());
}

ANNOUNCE_STATIC void announceChannelName(bool voicePromptWasPlaying)
{
	if (!voicePromptWasPlaying)
	{
		voicePromptsAppendPrompt(PROMPT_CHANNEL);
	}

	if (currentZone.NOT_IN_CODEPLUGDATA_numChannelsInZone > 0)
	{
		char voiceBuf[17];

		codeplugUtilConvertBufToDisplayString(channelScreenChannelData.name, voiceBuf, 16);
		voicePromptsAppendString(voiceBuf);

		if (uiDataGlobal.reverseRepeaterChannel)
		{
			voicePromptsAppendPrompt(PROMPT_SILENCE);
			voicePromptsAppendPrompt(PROMPT_REVERSE_REPEATER);
		}

		if(uiDataGlobal.talkaround)
		{
			voicePromptsAppendPrompt(PROMPT_SILENCE);
			voicePromptsAppendLanguageString(currentLanguage->talkaround);
		}
	}
	else
	{
		voicePromptsAppendLanguageString(currentLanguage->zone_empty);
	}
}

static void removeUnnecessaryZerosFromVoicePrompts(char *str)
{
	const int NUM_DECIMAL_PLACES = 1;
	int len = strlen(str);

	for(int i = len; i > 2; i--)
	{
		if ((str[i - 1] != '0') || (str[i - (NUM_DECIMAL_PLACES + 1)] == '.'))
		{
			str[i] = 0;
			return;
		}
	}
}

static void announceQRG(uint32_t qrg, bool unit)
{
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	int val_before_dp = qrg / 100000;
	int val_after_dp = qrg - val_before_dp * 100000;

	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d.%05d", val_before_dp, val_after_dp);
	removeUnnecessaryZerosFromVoicePrompts(buffer);
	voicePromptsAppendString(buffer);

	if (unit)
	{
		voicePromptsAppendPrompt(PROMPT_MEGAHERTZ);
	}
}

ANNOUNCE_STATIC void announceFrequency(void)
{
	bool duplex = (currentChannelData->txFreq != currentChannelData->rxFreq);

	if (duplex)
	{
		voicePromptsAppendPrompt(PROMPT_RECEIVE);
	}

	announceQRG(currentChannelData->rxFreq, true);

	if (duplex)
	{
		voicePromptsAppendPrompt(PROMPT_TRANSMIT);
		announceQRG(currentChannelData->txFreq, true);
	}
}

ANNOUNCE_STATIC void announceVFOChannelName(void)
{
	voicePromptsAppendPrompt(PROMPT_VFO);
	voicePromptsAppendString((nonVolatileSettings.currentVFONumber == 0) ? "A" : "B");
	voicePromptsAppendPrompt(PROMPT_SILENCE);
}

ANNOUNCE_STATIC void announceVFOAndFrequency(bool announceVFOName)
{
	if (announceVFOName)
	{
		announceVFOChannelName();
	}
	announceFrequency();
}

ANNOUNCE_STATIC void announceSquelchLevel(bool voicePromptWasPlaying)
{
	static const int BUFFER_LEN = 8;
	char buf[BUFFER_LEN];

	if (!voicePromptWasPlaying)
	{
		voicePromptsAppendLanguageString(currentLanguage->squelch);
	}

	snprintf(buf, BUFFER_LEN, "%d%%", 5 * (((currentChannelData->sql == 0) ? nonVolatileSettings.squelchDefaults[currentRadioDevice->trxCurrentBand[TRX_RX_FREQ_BAND]] : currentChannelData->sql)-1));
	voicePromptsAppendString(buf);
}

void announceChar(char ch)
{
	if (nonVolatileSettings.audioPromptMode < AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
	{
		return;
	}

	char buf[2] = { ch, 0 };

	voicePromptsInit();
	voicePromptsAppendString(buf);
	voicePromptsPlay();
}

void buildCSSCodeVoicePrompts(uint16_t tone, CodeplugCSSTypes_t cssType, Direction_t direction, bool announceType)
{
	static const int BUFFER_LEN = 6;
	char buf[BUFFER_LEN];

	switch(direction)
	{
		case DIRECTION_RECEIVE:
			voicePromptsAppendString("RX");
			break;

		case DIRECTION_TRANSMIT:
			voicePromptsAppendString("TX");
			break;

		default:
			break;
	}

	voicePromptsAppendPrompt(PROMPT_SILENCE);

	if (cssType == CSS_TYPE_NONE)
	{
		voicePromptsAppendString("CSS");
		voicePromptsAppendPrompt(PROMPT_SILENCE);
		voicePromptsAppendLanguageString(currentLanguage->none);
	}
	else if (cssType == CSS_TYPE_CTCSS)
	{
		if (announceType)
		{
			voicePromptsAppendString("CTCSS");
			voicePromptsAppendPrompt(PROMPT_SILENCE);
		}
		snprintf(buf, BUFFER_LEN, "%d.%d", tone / 10, tone % 10);
		voicePromptsAppendString(buf);
		voicePromptsAppendPrompt(PROMPT_HERTZ);
	}
	else if (cssType & CSS_TYPE_DCS)
	{
		if (announceType)
		{
			voicePromptsAppendString("DCS");
			voicePromptsAppendPrompt(PROMPT_SILENCE);
		}

		dcsPrintf(buf, BUFFER_LEN, NULL, tone);
		voicePromptsAppendString(buf);
	}
}


void announceCSSCode(uint16_t tone, CodeplugCSSTypes_t cssType, Direction_t direction, bool announceType, audioPromptThreshold_t immediateAnnounceThreshold)
{
	if (nonVolatileSettings.audioPromptMode < AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
	{
		return;
	}

	bool voicePromptWasPlaying = voicePromptsIsPlaying();

	voicePromptsInit();

	buildCSSCodeVoicePrompts(tone, cssType, direction, announceType);

	// Follow-on when voicePromptWasPlaying is enabled on voice prompt level 2 and above
	// Prompts are voiced immediately on voice prompt level 3
	if ((voicePromptWasPlaying && (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_LEVEL_2)) ||
			(nonVolatileSettings.audioPromptMode >= immediateAnnounceThreshold))
	{
		voicePromptsPlay();
	}
}

static void announceChannelNameOrVFOFrequency(bool voicePromptWasPlaying, bool announceVFOName)
{
	if (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE)
	{
		announceChannelName(voicePromptWasPlaying);
	}
	else
	{
		announceVFOAndFrequency(announceVFOName);
	}
}

void announceItemWithInit(bool init, voicePromptItem_t item, audioPromptThreshold_t immediateAnnounceThreshold)
{
	if (nonVolatileSettings.audioPromptMode < AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
	{
		return;
	}

	bool voicePromptWasPlaying = voicePromptsIsPlaying();

	if (init)
	{
		voicePromptsInit();
	}

	switch(item)
	{
		case PROMPT_SEQUENCE_CHANNEL_NAME_OR_VFO_FREQ:
		case PROMPT_SEQUENCE_CHANNEL_NAME_OR_VFO_FREQ_AND_MODE:
		case PROMPT_SEQUENCE_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE:
		case PROMPT_SEQUENCE_ZONE_NAME_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE:
		case PROMPT_SEQUENCE_ZONE_NAME_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE_AND_TS_AND_CC:
		case PROMPT_SEQUENCE_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE_AND_TS_AND_CC:
		case PROMPT_SEQUENCE_VFO_FREQ_UPDATE:
		{
			uint32_t lFreq, hFreq;

			if (((nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_LEVEL_2) || (immediateAnnounceThreshold == PROMPT_THRESHOLD_NEVER_PLAY_IMMEDIATELY)) &&
					((item == PROMPT_SEQUENCE_ZONE_NAME_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE) ||
							(item == PROMPT_SEQUENCE_ZONE_NAME_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE_AND_TS_AND_CC)))
			{
				announceZoneName(voicePromptWasPlaying);

				announceDistance(voicePromptWasPlaying);
			}

			announceChannelNameOrVFOFrequency(voicePromptWasPlaying, (item != PROMPT_SEQUENCE_VFO_FREQ_UPDATE));

			if (uiVFOModeFrequencyScanningIsActiveAndEnabled(&lFreq, &hFreq))
			{
				voicePromptsAppendPrompt(PROMPT_SCAN_MODE);
				voicePromptsAppendLanguageString(currentLanguage->low);
				announceQRG(lFreq, true);
				voicePromptsAppendLanguageString(currentLanguage->high);
				announceQRG(hFreq, true);
			}

			if (item == PROMPT_SEQUENCE_CHANNEL_NAME_OR_VFO_FREQ)
			{
				break;
			}
			else if (item == PROMPT_SEQUENCE_VFO_FREQ_UPDATE)
			{
				announceVFOChannelName();
			}

			announceRadioMode(voicePromptWasPlaying);

			if (item == PROMPT_SEQUENCE_CHANNEL_NAME_OR_VFO_FREQ_AND_MODE)
			{
				break;
			}

			if (trxGetMode() == RADIO_MODE_DIGITAL)
			{
				if ((item == PROMPT_SEQUENCE_ZONE_NAME_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE_AND_TS_AND_CC) ||
						(item == PROMPT_SEQUENCE_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE_AND_TS_AND_CC))
				{
					announceTS();
					announceCC();
				}

				announceContactNameTgOrPc(false);// false = force the title "Contact" to be played to always separate the Channel name announcement from the Contact name
			}
		}
		break;

		case PROMPT_SEQUENCE_ZONE:
			announceZoneName(voicePromptWasPlaying);
			break;

		case PROMPT_SEQUENCE_MODE:
			announceRadioMode(voicePromptWasPlaying);
			break;

		case PROMPT_SEQUENCE_CONTACT_TG_OR_PC:
			announceContactNameTgOrPc(voicePromptWasPlaying);
			break;

		case PROMPT_SEQUENCE_TS:
			announceTS();
			break;

		case PROMPT_SEQUENCE_CC:
			announceCC();
			break;

		case PROMPT_SEQUENCE_POWER:
			announcePowerLevel(voicePromptWasPlaying);
			break;

		case PROMPT_SEQUENCE_BATTERY:
			if (settingsIsOptionBitSet(BIT_BATTERY_VOLTAGE_IN_HEADER))
			{
				announceBatteryVoltage();
			}
			else
			{
				announceBatteryPercentage();
			}
			break;

		case PROMPT_SQUENCE_SQUELCH:
			announceSquelchLevel(voicePromptWasPlaying);
			break;

		case PROMPT_SEQUENCE_TEMPERATURE:
			announceTemperature(voicePromptWasPlaying);
			break;

		case PROMPT_SEQUENCE_DIRECTION_TX:
			voicePromptsAppendString("TX");
			break;

		case PROMPT_SEQUENCE_DIRECTION_RX:
			voicePromptsAppendString("RX");
			break;

		default:
			break;
	}
	// Follow-on when voicePromptWasPlaying is enabled on voice prompt level 2 and above
	// Prompts are voiced immediately on voice prompt level 3
	if ((voicePromptWasPlaying && (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_LEVEL_2)) ||
			(nonVolatileSettings.audioPromptMode >= immediateAnnounceThreshold))
	{
		voicePromptsPlay();
	}
}

void announceItem(voicePromptItem_t item, audioPromptThreshold_t immediateAnnounceThreshold)
{
	announceItemWithInit(true, item, immediateAnnounceThreshold);
}

void promptsPlayNotAfterTx(void)
{
	if (menuSystemGetPreviouslyPushedMenuNumber(false) != UI_TX_SCREEN)
	{
		voicePromptsPlay();
	}
}

void uiUtilityBuildTgOrPCDisplayName(char *nameBuf, int bufferLen)
{
	int contactIndex;
	CodeplugContact_t contact;
	uint32_t id = (trxTalkGroupOrPcId & 0x00FFFFFF);
	int8_t manTS = tsGetManualOverrideFromCurrentChannel();

	if ((trxTalkGroupOrPcId >> 24) == TG_CALL_FLAG)
	{
		contactIndex = codeplugContactIndexByTGorPC(id, CONTACT_CALLTYPE_TG, &contact, (manTS ? manTS : (trxGetDMRTimeSlot() + 1)));
		if (contactIndex == -1)
		{
			if (id == ALL_CALL_VALUE)
			{
				snprintf(nameBuf, bufferLen, "%s", UI_SAFE_STR(currentLanguage->all_call));
			}
			else
			{
				snprintf(nameBuf, bufferLen, "%s %u", UI_SAFE_STR(currentLanguage->tg), (trxTalkGroupOrPcId & 0x00FFFFFF));
			}
		}
		else
		{
			codeplugUtilConvertBufToDisplayString(contact.name, nameBuf, 16);
		}
	}
	else
	{
		contactIndex = codeplugContactIndexByTGorPC(id, CONTACT_CALLTYPE_PC, &contact, (manTS ? manTS : (trxGetDMRTimeSlot() + 1)));
		if (contactIndex == -1)
		{
			dmrIdDataStruct_t currentRec;
			if (dmrIDLookup(id, &currentRec))
			{
				snprintf(nameBuf, bufferLen, "%s", currentRec.text);
			}
			else
			{
				// check LastHeard for TA data.
				LinkItem_t *item = lastHeardFindInList(id);
				if ((item != NULL) && (strlen(item->talkerAlias) != 0))
				{
					snprintf(nameBuf, bufferLen, "%s", item->talkerAlias);
				}
				else
				{
					if (id == ALL_CALL_VALUE)
					{
						snprintf(nameBuf, bufferLen, "%s", UI_SAFE_STR(currentLanguage->all_call));
					}
					else
					{
						snprintf(nameBuf, bufferLen, "ID:%u", id);
					}
				}
			}
		}
		else
		{
			codeplugUtilConvertBufToDisplayString(contact.name, nameBuf, 16);
		}
	}
}

void acceptPrivateCall(uint32_t id, int timeslot)
{
	uiDataGlobal.PrivateCall.state = PRIVATE_CALL;
	uiDataGlobal.PrivateCall.lastID = (id & 0xffffff);
	uiDataGlobal.receivedPcId = 0x00;

	setOverrideTGorPC(uiDataGlobal.PrivateCall.lastID, true);

#if !defined(PLATFORM_GD77S)
	if (timeslot != trxGetDMRTimeSlot())
	{
		trxSetDMRTimeSlot(timeslot, true);
		tsSetManualOverride(((menuSystemGetRootMenuNumber() == UI_CHANNEL_MODE) ? CHANNEL_CHANNEL : (CHANNEL_VFO_A + nonVolatileSettings.currentVFONumber)), (timeslot + 1));
	}
#else
	UNUSED_PARAMETER(timeslot);
#endif

	announceItem(PROMPT_SEQUENCE_CONTACT_TG_OR_PC, PROMPT_THRESHOLD_3);
}

bool rebuildVoicePromptOnExtraLongSK1(uiEvent_t *ev)
{
	if (BUTTONCHECK_EXTRALONGDOWN(ev, BUTTON_SK1) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) && (BUTTONCHECK_SHORTUP(ev, BUTTON_SK2) == 0) && (ev->keys.key == 0))
	{
		// SK2 is still held down, but SK1 just get released (reverseRepeater in VFO only, as now the one in Channel mode doesn't use the SK1+SK2 anymore).
		if (uiDataGlobal.reverseRepeaterVFO)
		{
			return false;
		}

		if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
		{
			int currentMenu = menuSystemGetCurrentMenuNumber();

			if ((((currentMenu == UI_CHANNEL_MODE) && (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state != SCAN_STATE_PAUSED))) ||
					((currentMenu == UI_VFO_MODE) && ((uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state != SCAN_STATE_PAUSED)) || uiDataGlobal.Scan.toneActive))) == false)
			{
				if (voicePromptsIsPlaying())
				{
					voicePromptsTerminate();
				}
				else
				{
					announceItem(((currentMenu == UI_VFO_MODE) ?
							PROMPT_SEQUENCE_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE_AND_TS_AND_CC : PROMPT_SEQUENCE_ZONE_NAME_CHANNEL_NAME_AND_CONTACT_OR_VFO_FREQ_AND_MODE_AND_TS_AND_CC),
							PROMPT_THRESHOLD_NEVER_PLAY_IMMEDIATELY);

					if (trxGetMode() == RADIO_MODE_ANALOG)
					{
						CodeplugCSSTypes_t type = codeplugGetCSSType(currentChannelData->rxTone);
						if ((type & CSS_TYPE_NONE) == 0)
						{
							buildCSSCodeVoicePrompts(currentChannelData->rxTone, type, DIRECTION_RECEIVE, true);
							voicePromptsAppendPrompt(PROMPT_SILENCE);
						}

						type = codeplugGetCSSType(currentChannelData->txTone);
						if ((type & CSS_TYPE_NONE) == 0)
						{
							buildCSSCodeVoicePrompts(currentChannelData->txTone, type, DIRECTION_TRANSMIT, true);
							voicePromptsAppendPrompt(PROMPT_SILENCE);
						}
					}

					announceItemWithInit(false, PROMPT_SEQUENCE_POWER, PROMPT_THRESHOLD_NEVER_PLAY_IMMEDIATELY);

					if (currentMenu == UI_VFO_MODE)
					{
						announceItemWithInit(false, (uiVFOModeIsTXFocused() ? PROMPT_SEQUENCE_DIRECTION_TX : PROMPT_SEQUENCE_DIRECTION_RX), PROMPT_THRESHOLD_NEVER_PLAY_IMMEDIATELY);
					}

					voicePromptsPlay();
				}

				return true;
			}
		}
	}

	return false;
}

bool repeatVoicePromptOnSK1(uiEvent_t *ev)
{
	if (BUTTONCHECK_SHORTUP(ev, BUTTON_SK1) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) && (ev->keys.key == 0))
	{
		if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
		{
			int currentMenu = menuSystemGetCurrentMenuNumber();

			if ((((currentMenu == UI_CHANNEL_MODE) && (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state != SCAN_STATE_PAUSED))) ||
					((currentMenu == UI_VFO_MODE) && ((uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state != SCAN_STATE_PAUSED)) || uiDataGlobal.Scan.toneActive))) == false)
			{
				if (!voicePromptsIsPlaying())
				{
					// The following updates the VP buffer, in VFO mode only, and if frequency scanning mode is active
					if (uiVFOModeFrequencyScanningIsActiveAndEnabled(NULL, NULL) && (voicePromptsDoesItContainPrompt(PROMPT_SCAN_MODE) == false))
					{
						voicePromptsAppendPrompt(PROMPT_SCAN_MODE);
					}

					voicePromptsPlay();
				}
				else
				{
					voicePromptsTerminate();
				}
			}

			return true;
		}
	}

	return false;
}

#if defined(ENABLE_CALL_REPLAY)
/* Гаряча клавіша "Переслухати" (задача 2026-09-19, п.6; розширено 2026-09-20,
 * п.2 -- режим "Останній виклик"; ЗВУЖЕНО 2026-09-20 -- фідбек з поля:
 * прибрано EXTRA_LONG_DOWN, дивись нижче "чому лише коротке SK1").
 *
 * Обстеження вільних жестів на MD-UV390 Plus (лише SK1/SK2, жодної окремої
 * функціональної клавіші й клавіатури на цій платформі -- BUTTON_ORANGE
 * фізично не існує для PLATFORM_MDUV380, дивись buttons.c) не знайшло ЖОДНОЇ
 * комбінації, яка була б повністю вільною ПРИ БУДЬ-ЯКИХ налаштуваннях: SK2
 * EXTRA_LONG_DOWN -- Monitor mode (безумовно); SK1+SK2 утримувані разом --
 * reverse repeater (у VFO); SK1 SHORT_UP -- повтор голосової підказки, АЛЕ
 * лише коли audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD (дивись
 * repeatVoicePromptOnSK1() вище -- та сама умова, той самий рядок
 * nonVolatileSettings.audioPromptMode). Коли голосові підказки вимкнені
 * (Тиша/Гудки/Без клавіш) -- цей жест УЖЕ сьогодні нічого не робить на
 * головному екрані VFO/каналу (repeatVoicePromptOnSK1() поверне false і ніхто
 * інший цей жест не читає, перевірено grep-ом по uiVFOMode.c/uiChannelMode.c).
 *
 * РІШЕННЯ: той самий жест (SK1 SHORT_UP), АЛЕ лише в тому самому "порожньому"
 * режимі (audioPromptMode < VOICE_THRESHOLD) -- НУЛЬОВА зміна поведінки для
 * типової (голосові підказки увімкнені за замовчуванням) конфігурації: там
 * SK1 як і раніше повторює підказку, ця гілка навіть не викликається (дивись
 * порядок виклику в uiVFOMode.c/uiChannelMode.c -- repeatVoicePromptOnSK1()
 * йде ПЕРШИМ і "з'їдає" подію, коли підказки увімкнено). Для тих, хто
 * свідомо вимкнув голосові підказки -- коротке SK1 -> "Останній виклик"
 * (callReplayStartLastTransition()); будь-яке натискання SK1 під час
 * відтворення -- стоп (задача 2026-09-20, п.2). "Останні ~30 с" -- лише через
 * меню "Переслухати" (LEFT/RIGHT там перемикає режим), без гарячої клавіші.
 *
 * ЧОМУ ЛИШЕ КОРОТКЕ SK1, БЕЗ EXTRA_LONG_DOWN (звужено 2026-09-20, польовий
 * фідбек). Спершу довге SK1 (EXTRA_LONG_DOWN) було відображено на "Останні
 * ~30 с" -- симетрично з тим, що коротке вже займає "останній виклик". Але
 * MD-UV390 при УТРИМАННІ SK1 на головному екрані VFO/каналу і так уже показує
 * інформацію про канал (CTCSS/сквелч у VFO, RX/TX-подробиці в каналі) --
 * дивись `uiVFOMode.c`/`uiChannelMode.c`, гілка "Display channel settings
 * ... while SK1 is pressed" (`BUTTONCHECK_DOWN(ev, BUTTON_SK1)`, рівневий
 * тригер, спрацьовує одразу на натисканні, незалежно від того, наскільки
 * довго триматимуть). Отже, той, хто просто РОЗДИВЛЯЄТЬСЯ цю інформацію
 * довше, ніж поріг EXTRA_LONG_DOWN, ОТРИМУВАВ непрохане відтворення "Останні
 * ~30 с" -- рівно той баг, що й зголосив користувач. Прибрано: тепер
 * EXTRA_LONG_DOWN узагалі не перевіряється тут, і довге утримання SK1 не
 * робить НІЧОГО, крім показу інформації про канал (як і мало бути).
 *
 * ВІДОМИЙ КОМПРОМІС (той самий клас, що ВЖЕ існує для repeatVoicePromptOnSK1()
 * у типовій конфігурації -- не новий, введений цією фічею): коротке SK1
 * (SHORT_UP) спрацьовує на БУДЬ-ЯКЕ відпускання, що сталося РАНІШЕ порогу
 * "довгого" натискання (`nonVolatileSettings.keypadTimerLong`, типово 5 =
 * 0.5 с, налаштовується 0.1-9.0 с в Опції -> Загальні) -- незалежно від
 * НАМІРУ. Показ інформації про канал стартує МИТТЄВО на будь-якому натисканні
 * (рівневий тригер, без порогу), тож короткий "погляд" (~0.3-0.5 с, коротший
 * за поріг) теж класифікується як SHORT_UP і ТАКОЖ запускає "Останній
 * виклик" одразу по відпусканні -- проглянути інформацію БЕЗ побічного
 * відтворення можна лише утримуючи SK1 ДОВШЕ порогу "довгого" натискання
 * (тоді класифікація стає LONG/EXTRA_LONG, SHORT_UP не спрацьовує зовсім, і
 * ця функція нічого не робить). Дублювання екрана відтворення й закриття
 * картки каналу на тому самому відпусканні НЕ спричиняє видимого зависання:
 * `uiDataGlobal.displayChannelSettings` закривається окремою гілкою в
 * `uiVFOMode.c`/`uiChannelMode.c` на НАСТУПНОМУ тіку (SHORT_UP -- одноразовий
 * імпульс у бітовій масці `buttons`, дивись `checkMButtons()` у `buttons.c`),
 * що при типовій частоті подій непомітно оку. НЕ виправлено окремим кодом
 * (нова логіка розпізнавання намірів на залізі не перевірена, ризик
 * регресії); практичний варіант для тих, кого це турбує -- зменшити
 * `keypadTimerLong` (Опції -> Загальні -> тривалість довгого натискання) до
 * мінімуму: тоді майже будь-яке усвідомлене утримання (навіть на частку
 * секунди) класифікується як "довге" і не чіпає відтворення, а показ
 * інформації про канал (рівневий, від порогу не залежить) працює як і
 * раніше. Це глобальна настройка (впливає й на інші довгі натискання в
 * інтерфейсі), тому не ввімкнено автоматично -- лишаю нотаткою тут і в
 * STATUS.md.
 *
 * Альтернативи, розглянуті й відхилені: SK2 EXTRA_LONG_DOWN (Monitor mode
 * активний БЕЗУМОВНО для всіх користувачів -- реальна регресія для функції,
 * якою активно користуються); чорд SK1+SK2 -- той самий фізичний жест уже
 * означає reverse repeater у VFO (утримання, а не дискретне натискання) --
 * конфлікт саме там, де тест I17 вимагає "нічого не зламано"; новий жест
 * (подвійний клік) -- у прошивці немає механізму розпізнавання цього жесту,
 * нова, неперевірена на залізі логіка. */
bool callReplayToggleOnSK1(uiEvent_t *ev)
{
	bool isShort = (BUTTONCHECK_SHORTUP(ev, BUTTON_SK1) && (BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) && (ev->keys.key == 0));

	if (!isShort)
	{
		return false;
	}

	if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
	{
		return false; // голосові підказки увімкнені -- ця гілка не наша (дивись коментар вище)
	}

#if defined(APRS_RX)
	/* R18 Д10 (стик із Д5): акорд SK1+3 (разовий маяк) відпускають швидше за поріг «довгого» натискання -- SK1 тоді дає SHORT_UP, як звичайне коротке
	 * натискання, і запустив би «Переслухати» поверх маяка. Поки маяк іде (рація запаркована на частоті APRS), коротке SK1 мовчки ковтаємо. */
	if (aprsModeBeaconOnceBusy())
	{
		return true;
	}
#endif

	if (callReplayIsPlaying())
	{
		// "Будь-яке натискання SK1 під час відтворення -- стоп" (задача 2026-09-20,
		// п.2).
		callReplayStop();
		return true;
	}

	if (callReplayIsRecordingEnabled() == false)
	{
		uiNotificationShowShort(2000, currentLanguage->call_replay_disabled, true);
		return true;
	}

	if (callReplayIsEmpty())
	{
		uiNotificationShowShort(2000, currentLanguage->call_replay_empty, true);
		return true;
	}

	// Картка "який режим грає" (задача 2026-09-20, п. "картка під час відтворення") --
	// повноекранна NOTIFICATION_TYPE_CALL_REPLAY, а НЕ окрема MESSAGE-картка: її
	// показує сам callReplayStartLastTransition() (спільний хелпер callReplayStartAt()
	// у callReplayPlayback.c) відразу при успішному старті -- той самий шлях і з цієї
	// гарячої клавіші, і з меню "Переслухати", тож дублювати виклик тут не треба (і не
	// можна: друга картка з ІНШИМ id одразу закрила б щойно показану, дивись
	// uiNotificationShow()).
	(void)callReplayStartLastTransition();

	return true;
}
#endif // ENABLE_CALL_REPLAY

bool handleMonitorMode(uiEvent_t *ev)
{
	// Time by which a DMR signal should have been decoded, including locking on to a DMR signal on a different CC
	const int DMR_MODE_CC_DETECT_TIME_MS = 375;// WAS:250;// Normally it seems to take about 125mS to detect DMR even if the CC is incorrect.

	if (monitorModeData.isEnabled)
	{
#if defined(PLATFORM_GD77S)
		if ((BUTTONCHECK_DOWN(ev, BUTTON_SK2) == 0) || (BUTTONCHECK_DOWN(ev, BUTTON_SK1) == 0) || BUTTONCHECK_DOWN(ev, BUTTON_ORANGE) || (ev->events & ROTARY_EVENT))
#else
		if ((BUTTONCHECK_UNIQUE_DOWN(ev, BUTTON_SK2) && (ev->keys.key == 0)) == false)
#endif
		{
			monitorModeData.isEnabled = false;

			// Blindly set mode and BW, as maybe only FM BW has changed (MonitorMode ends to FM 25kHz if no DMR is detected)
			// Anyway, trxSetModeAndBandwidth() won't do anything if the current mode and BW are identical,
			trxSetModeAndBandwidth(currentChannelData->chMode, (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) != 0));

			currentChannelData->sql = monitorModeData.savedSquelch;
			nonVolatileSettings.dmrCcTsFilter = monitorModeData.savedDMRCcTsFilter;
			nonVolatileSettings.dmrDestinationFilter = monitorModeData.savedDMRDestinationFilter;

			switch (monitorModeData.savedRadioMode)
			{
				case RADIO_MODE_ANALOG:
					trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
					break;
				case RADIO_MODE_DIGITAL:
					trxSetDMRColourCode(monitorModeData.savedDMRCc);
					trxSetDMRTimeSlot(monitorModeData.savedDMRTs, true);
					HRC6000InitDigitalDmrRx();
					audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
					break;
				default: // RADIO_MODE_NONE
					break;
			}

			headerRowIsDirty = true;

			if (uiVFOModeSweepScanning(true))
			{
				uiVFOSweepScanModePause(false, false);
			}
			else
			{
				uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				(void)addTimerCallback(uiUtilityRenderQSODataAndUpdateScreen, 2000, menuSystemGetCurrentMenuNumber(), true);
			}

			return true;
		}
	}
	else
	{
#if defined(PLATFORM_GD77S)
		if (BUTTONCHECK_LONGDOWN(ev, BUTTON_SK1) && BUTTONCHECK_LONGDOWN(ev, BUTTON_SK2)
#else
		if ((ev->keys.key == 0) && (ev->buttons == (BUTTON_SK2_EXTRA_LONG_DOWN | BUTTON_SK2))
#endif
				&& (trxGetMode() != RADIO_MODE_NONE)
				&& (((uiDataGlobal.Scan.toneActive == false) &&
						((uiDataGlobal.Scan.active == false) || (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED))))
						|| uiVFOModeSweepScanning(false))
		)
		{
			if (voicePromptsIsPlaying())
			{
				voicePromptsTerminate();
			}

			if (uiVFOModeSweepScanning(false))
			{
				uiVFOSweepScanModePause(true, true);
			}

			monitorModeData.savedRadioMode = trxGetMode();
			monitorModeData.savedSquelch = currentChannelData->sql;
			monitorModeData.savedDMRCcTsFilter = nonVolatileSettings.dmrCcTsFilter;
			monitorModeData.savedDMRDestinationFilter = nonVolatileSettings.dmrDestinationFilter;
			monitorModeData.savedDMRCc = trxGetDMRColourCode();
			monitorModeData.savedDMRTs = trxGetDMRTimeSlot();

			// Temporary override DMR filtering
			nonVolatileSettings.dmrCcTsFilter = DMR_CCTS_FILTER_NONE;
			nonVolatileSettings.dmrDestinationFilter = DMR_DESTINATION_FILTER_NONE;
			monitorModeData.dmrTimeout = DMR_MODE_CC_DETECT_TIME_MS;

			monitorModeData.dmrIsValid = false;
			monitorModeData.qsoInfoUpdated = true;
			monitorModeData.triggered = true;
			monitorModeData.isEnabled = true;

			// Start with DMR autodetection
			if (monitorModeData.savedRadioMode != RADIO_MODE_DIGITAL)
			{
				trxSetModeAndBandwidth(RADIO_MODE_DIGITAL, false);

				// current Channels|VFO mode has reverseRepeater set, handle this.
				if ((uiDataGlobal.reverseRepeaterChannel && (menuSystemGetCurrentMenuNumber() == UI_CHANNEL_MODE)) ||
						(uiDataGlobal.reverseRepeaterVFO && (menuSystemGetCurrentMenuNumber() == UI_VFO_MODE)))
				{
					uint32_t rxFreq = currentChannelData->txFreq;
					uint32_t txFreq = (uiDataGlobal.talkaround ? rxFreq : currentChannelData->rxFreq);

					trxSetFrequency(rxFreq, txFreq, DMR_MODE_DMO);
				}
			}

			trxSetDMRColourCode(0);
			trxSetDMRTimeSlot(0, true);
			HRC6000ClearActiveDMRID();
			HRC6000ClearColorCodeSynchronisation();
			lastHeardClearLastID();

			HRC6000InitDigitalDmrRx();
			audioAmpDisable(AUDIO_AMP_CHANNEL_RF);

			headerRowIsDirty = true;
			return true;
		}
	}
	return false;
}

// Helper function that manages the returned value from the codeplug quickkey code
static bool setQuickkeyFunctionID(char key, uint16_t functionId, bool silent)
{
	if (
#if defined(PLATFORM_RD5R)
			// '5' is reserved for torch on RD-5R
			(key != '5') &&
#endif
			codeplugSetQuickkeyFunctionID(key, functionId))
	{
		if (silent == false)
		{
			nextKeyBeepMelody = (int16_t *)MELODY_ACK_BEEP;
		}
		return true;
	}

	nextKeyBeepMelody = (int16_t *)MELODY_ERROR_BEEP;

	return false;
}

void saveQuickkeyMenuIndex(char key, uint8_t menuId, uint8_t entryId, uint8_t function)
{
	uint16_t functionID;

	functionID = QUICKKEY_MENUVALUE(menuId, entryId, function);
	if (setQuickkeyFunctionID(key, functionID, false))
	{
		menuDataGlobal.menuOptionsTimeout = -1;// Flag to indicate that a QuickKey has just been set.
	}
}

void saveQuickkeyMenuLongValue(char key, uint8_t menuId, uint16_t entryId)
{
	uint16_t functionID;

	functionID = QUICKKEY_MENULONGVALUE(menuId, entryId);
	setQuickkeyFunctionID(key, functionID, ((menuId == 0) && (entryId == 0)));
}

void saveQuickkeyContactIndex(char key, uint16_t contactId)
{
	setQuickkeyFunctionID(key, QUICKKEY_CONTACTVALUE(contactId), false);
}

// Returns the index in either the CTCSS or DCS list of the tone (or closest match)
uint8_t cssGetToneIndex(uint16_t tone, CodeplugCSSTypes_t type)
{
	uint16_t *start = NULL;
	uint16_t *end = NULL;

	if (type & CSS_TYPE_CTCSS)
	{
		start = (uint16_t *)TRX_CTCSSTones;
		end = start + (TRX_NUM_CTCSS - 1);
	}
	else if (type & CSS_TYPE_DCS)
	{
		tone &= ~CSS_TYPE_DCS_MASK;
		start = (uint16_t *)TRX_DCSCodes;
		end = start + (TRX_NUM_DCS - 1);
	}

	if (start && end)
	{
		uint16_t *p = start;

		while((p <= end) && (*p < tone))
		{
			p++;
		}

		if (p <= end)
		{
			return (p - start);
		}
	}

	return 0U;
}

uint16_t cssGetToneFromIndex(uint8_t index, CodeplugCSSTypes_t type)
{
	if (type & CSS_TYPE_CTCSS)
	{
		if (index >= TRX_NUM_CTCSS)
		{
			index = 0;
		}
		return TRX_CTCSSTones[index];
	}
	else if (type & CSS_TYPE_DCS)
	{
		if (index >= TRX_NUM_DCS)
		{
			index = 0;
		}
		return (TRX_DCSCodes[index] | type);
	}

	return CODEPLUG_CSS_TONE_NONE;
}

void cssIncrement(uint16_t *tone, uint8_t *index, uint8_t step, CodeplugCSSTypes_t *type, bool loop, bool stayInCSSType)
{
	*index += step;

	if (*type & CSS_TYPE_CTCSS)
	{
		if (*index >= TRX_NUM_CTCSS)
		{
			if (stayInCSSType)
			{
				*index = 0;
			}
			else
			{
				*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_DCS));
				return;
			}
		}
		*tone = TRX_CTCSSTones[*index];
	}
	else if (*type & CSS_TYPE_DCS)
	{
		if (*index >= TRX_NUM_DCS)
		{
			if (stayInCSSType)
			{
				*index = 0;
			}
			else
			{
				if (*type & CSS_TYPE_DCS_INVERTED)
				{
					if (loop)
					{
						*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_CTCSS));
						return;
					}
					// We are at the end of whole list
					*index = TRX_NUM_DCS - 1;
				}
				else
				{
					*tone = cssGetToneFromIndex((*index = 0), (*type = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED)));
					return;
				}
			}
		}
		*tone = TRX_DCSCodes[*index] | *type;
	}
	else if (*type & CSS_TYPE_NONE)
	{
		*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_CTCSS));
	}
}

void cssDecrement(uint16_t *tone, uint8_t *index, uint8_t step, CodeplugCSSTypes_t *type, bool loop, bool stayInCSSType)
{
	int16_t idx = *index - step;

	if (*type & CSS_TYPE_CTCSS)
	{
		if (idx < 0)
		{
			if (stayInCSSType)
			{
				idx = TRX_NUM_CTCSS - 1;
			}
			else
			{
				if (loop)
				{
					*tone = cssGetToneFromIndex((*index = (TRX_NUM_DCS - 1)), (*type = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED)));
				}
				else
				{
					*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_NONE));
				}
				return;
			}
		}
		*tone = TRX_CTCSSTones[(*index = (uint8_t)idx)];
	}
	else if (*type & CSS_TYPE_DCS)
	{
		if (idx < 0)
		{
			if (stayInCSSType)
			{
				idx = TRX_NUM_DCS - 1;
			}
			else
			{
				if (*type & CSS_TYPE_DCS_INVERTED)
				{
					*tone = cssGetToneFromIndex((*index = (TRX_NUM_DCS - 1)), (*type = CSS_TYPE_DCS));
				}
				else
				{
					*tone = cssGetToneFromIndex((*index = (TRX_NUM_CTCSS - 1)), (*type = CSS_TYPE_CTCSS));
				}
				return;
			}
		}
		*tone = TRX_DCSCodes[(*index = (uint8_t)idx)] | *type;
	}
	else if (*type & CSS_TYPE_NONE)
	{
		if (loop)
		{
			*tone = cssGetToneFromIndex((*index = (TRX_NUM_DCS - 1)), (*type = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED)));
		}
		else
		{
			*tone = cssGetToneFromIndex((*index = 0), (*type = CSS_TYPE_NONE));
		}
	}
}

bool uiQuickKeysShowChoices(char *buf, const int bufferLen, const char *menuTitle)
{
	bool settingOption = (menuDataGlobal.menuOptionsSetQuickkey != 0) || (menuDataGlobal.menuOptionsTimeout > 0);

	if (menuDataGlobal.menuOptionsSetQuickkey != 0)
	{
		snprintf(buf, bufferLen, "%s %c", currentLanguage->set_quickkey, menuDataGlobal.menuOptionsSetQuickkey);
		menuDisplayTitle(buf);
		displayDrawChoice(CHOICES_OKARROWS, true);

		if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
		{
			voicePromptsInit();
			voicePromptsAppendLanguageString(currentLanguage->set_quickkey);
			voicePromptsAppendPrompt(PROMPT_0 + (menuDataGlobal.menuOptionsSetQuickkey - '0'));
		}
	}
	else if (settingOption == false)
	{
		menuDisplayTitle(menuTitle);
	}

	return settingOption;
}

bool uiQuickKeysIsStoring(uiEvent_t *ev)
{
	return ((ev->events & KEY_EVENT) && (menuDataGlobal.menuOptionsSetQuickkey != 0) && (menuDataGlobal.menuOptionsTimeout == 0));
}

void uiQuickKeysStore(uiEvent_t *ev, menuStatus_t *status)
{
	if (KEYCHECK_SHORTUP(ev->keys, KEY_RED))
	{
		menuDataGlobal.menuOptionsSetQuickkey = 0;
		menuDataGlobal.menuOptionsTimeout = 0;
		*status |= MENU_STATUS_ERROR;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_GREEN))
	{
		saveQuickkeyMenuIndex(menuDataGlobal.menuOptionsSetQuickkey, menuSystemGetCurrentMenuNumber(), menuDataGlobal.currentItemIndex, 0);
		menuDataGlobal.menuOptionsSetQuickkey = 0;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_LEFT))
	{
		saveQuickkeyMenuIndex(menuDataGlobal.menuOptionsSetQuickkey, menuSystemGetCurrentMenuNumber(), menuDataGlobal.currentItemIndex, FUNC_LEFT);
		menuDataGlobal.menuOptionsSetQuickkey = 0;
	}
	else if (KEYCHECK_SHORTUP(ev->keys, KEY_RIGHT))
	{
		saveQuickkeyMenuIndex(menuDataGlobal.menuOptionsSetQuickkey, menuSystemGetCurrentMenuNumber(), menuDataGlobal.currentItemIndex, FUNC_RIGHT);
		menuDataGlobal.menuOptionsSetQuickkey = 0;
	}
}

// --- DTMF contact list playback ---

static uint32_t dtmfGetToneDuration(uint32_t duration)
{
	bool starOrHash = ((uiDataGlobal.DTMFContactList.buffer[uiDataGlobal.DTMFContactList.poPtr] == 14) || (uiDataGlobal.DTMFContactList.buffer[uiDataGlobal.DTMFContactList.poPtr] == 15));

	/*
	 * https://www.sigidwiki.com/wiki/Dual_Tone_Multi_Frequency_(DTMF):
	 *    Standard Whelen timing is 40ms tone, 20ms space, where standard Motorola rate is 250ms tone, 250ms space.
	 *    Federal Signal ranges from 35ms tone 5ms space to 1000ms tone 1000ms space.
	 *    Genave Superfast rate is 20ms tone 20ms space. Genave claims their decoders can even respond to 20ms tone 5ms space.
	 *
	 *
	 * ETSI: https://www.etsi.org/deliver/etsi_es/201200_201299/20123502/01.01.01_60/es_20123502v010101p.pdf
	 * 4.2.4 Signal timing
	 *    4.2.4.1 Tone duration
	 *      Where the DTMF signalling tone duration is controlled automatically by the transmitter, the duration of any individual
	 *      DTMF tone combination sent shall not be less than 65 ms. The time shall be measured from the time when the tone
	 *      reaches 90 % of its steady-state value, until it has dropped to 90 % of its steady-state value.
	 *
	 *         NOTE: For correct operation of supplementary services such as SCWID (Spontaneous Call Waiting
	 *               Identification) and ADSI (Analogue Display Services Interface), DTMF tone bursts should not be longer
	 *               than 90 ms.
	 *
	 *    4.2.4.2 Pause duration
	 *       Where the DTMF signalling pause duration is controlled automatically by the transmitter the duration of the pause
	 *       between any individual DTMF tone combination shall not be less than 65 ms. The time shall be measured from the time
	 *       when the tone has dropped to 10 % of its steady-state value, until it has risen to 10 % of its steady-state value.
	 *
	 *         NOTE: In order to ensure correct reception of all the digits in a network address sequence, some networks may
	 *               require a sufficient pause after the last DTMF digit signalled and before normal transmission starts.
	 */

	// First digit
	if ((uiDataGlobal.DTMFContactList.poPtr == 0) && (uiDataGlobal.DTMFContactList.durations.fstDur > 0))
	{
		/*
		 * First digit duration:
		 *    - Example 1： "DTMF rate" is set to 10 digits per second (duration is 50 milliseconds).
		 *        The first digit time is set to 100 milliseconds. Thus, the actual length of the first digit duration is 150 milliseconds.
		 *        However, if the launch starts with a "*" or "#" tone, the intercom will compare the duration with "* and #" and whichever
		 *        is longer for both.
		 *    - Example 2： "DTMF rate" is set to 10 digits per second (duration is 50 milliseconds).
		 *        The first digit time is set to 100 milliseconds. "* And # tone" is set to 500 milliseconds.
		 *        Thus, the actual length of the first "*" or "#" tone is 550 milliseconds.
		 */
		return ((starOrHash ? (uiDataGlobal.DTMFContactList.durations.otherDur * 10) : (uiDataGlobal.DTMFContactList.durations.fstDur * 10)) + duration);
	}

	/*
	 * '*' '#' Duration:
	 *    - Example 1： "DTMF rate" is set to 10 digits per second (duration is 50 milliseconds).
	 *        "* And # tone" is set to 500 milliseconds. Thus, the actual length of "* and # sounds" is 550 milliseconds.
	 *        However, if the launch starts with * and # sounds, the intercom compares the duration of the pitch with
	 *        the "first digit time" and uses the longer one of the two.
	 *    - Example 2： "DTMF rate" is set to 10 digits per second (duration is 50 milliseconds).
	 *        The first digit time is set to 100 milliseconds. "* And # tone" is set to 500 milliseconds.
	 *        Therefore, the actual number of the first digit * or # is 550 milliseconds.
	 */
	return ((starOrHash ? (uiDataGlobal.DTMFContactList.durations.otherDur * 10) : 0) + duration);
}

static void dtmfStopLocalTone(bool enableMic)
{
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
	trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_NONE);
#else
	trxDTMFoff(enableMic);
	if(soundMelodyIsPlaying())
	{
		soundStopMelody();
	}
#endif
}

static void dtmfProcess(void)
{
	if (uiDataGlobal.DTMFContactList.poLen == 0U)
	{
		return;
	}

	if (ticksTimerHasExpired(&uiDataGlobal.DTMFContactList.nextPeriodTimer))
	{
		uint32_t duration = (1000 / (uiDataGlobal.DTMFContactList.durations.rate * 2));

		if (uiDataGlobal.DTMFContactList.buffer[uiDataGlobal.DTMFContactList.poPtr] != 0xFFU)
		{
			// Set voice channel (and tone), accordingly to the next inTone state
			if (uiDataGlobal.DTMFContactList.inTone == false)
			{
				trxSetDTMF(uiDataGlobal.DTMFContactList.buffer[uiDataGlobal.DTMFContactList.poPtr]);
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
				trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_DTMF);
#else
				soundSetMelody(MELODY_DTMF);
#endif
			}
			else
			{
				dtmfStopLocalTone(false);
			}

			uiDataGlobal.DTMFContactList.inTone = !uiDataGlobal.DTMFContactList.inTone;
		}
		else
		{
			// Pause after last digit
			if (uiDataGlobal.DTMFContactList.inTone)
			{
				uiDataGlobal.DTMFContactList.inTone = false;
				dtmfStopLocalTone(true);
				ticksTimerStart(&uiDataGlobal.DTMFContactList.nextPeriodTimer, (duration + (uiDataGlobal.DTMFContactList.durations.libreDMR_Tail * 100)));
				return;
			}
		}

		if (uiDataGlobal.DTMFContactList.inTone)
		{
			// Move forward in the sequence, set tone duration
			ticksTimerStart(&uiDataGlobal.DTMFContactList.nextPeriodTimer, dtmfGetToneDuration(duration));
			uiDataGlobal.DTMFContactList.poPtr++;
		}
		else
		{
			// No next character, last iteration pause has already been processed.
			// Move the pointer (offset) beyond the end of the sequence (handled in the next statement)
			if (uiDataGlobal.DTMFContactList.buffer[uiDataGlobal.DTMFContactList.poPtr] == 0xFFU)
			{
				uiDataGlobal.DTMFContactList.poPtr++;
			}
			else
			{
				// Set pause time in-between tone duration
				ticksTimerStart(&uiDataGlobal.DTMFContactList.nextPeriodTimer, duration);
			}
		}

		if (uiDataGlobal.DTMFContactList.poPtr > uiDataGlobal.DTMFContactList.poLen)
		{
			uiDataGlobal.DTMFContactList.poPtr = 0U;
			uiDataGlobal.DTMFContactList.poLen = 0U;
		}
	}
}

void dtmfSequenceReset(void)
{
	uiDataGlobal.DTMFContactList.poLen = 0U;
	uiDataGlobal.DTMFContactList.poPtr = 0U;
	uiDataGlobal.DTMFContactList.isKeying = false;
}

bool dtmfSequenceIsKeying(void)
{
	return uiDataGlobal.DTMFContactList.isKeying;
}

void dtmfSequencePrepare(uint8_t *seq, bool autoStart)
{
	uint8_t len = 16U;

	dtmfSequenceReset();

	memcpy(uiDataGlobal.DTMFContactList.buffer, seq, 16);
	uiDataGlobal.DTMFContactList.buffer[16] = 0xFFU;

	// non empty
	if (uiDataGlobal.DTMFContactList.buffer[0] != 0xFFU)
	{
		// Find the sequence length
		for (uint8_t i = 0; i < 16; i++)
		{
			if (uiDataGlobal.DTMFContactList.buffer[i] == 0xFFU)
			{
				len = i;
				break;
			}
		}

		uiDataGlobal.DTMFContactList.poLen = len;
		uiDataGlobal.DTMFContactList.isKeying = (autoStart ? (len > 0) : false);
	}
}

void dtmfSequenceStart(void)
{
	if (uiDataGlobal.DTMFContactList.isKeying == false)
	{
		uiDataGlobal.DTMFContactList.isKeying = (uiDataGlobal.DTMFContactList.poLen > 0);
	}
}

void dtmfSequenceStop(void)
{
	uiDataGlobal.DTMFContactList.poLen = 0U;
	dtmfStopLocalTone(true);
}

void dtmfSequenceTick(bool popPreviousMenuOnEnding)
{
	if (uiDataGlobal.DTMFContactList.isKeying)
	{
		if (!trxTransmissionEnabled)
		{
			if (xmitErrorTimer > 0)
			{
				// Wait the voice ends, then count-down 200ms;
				if (nonVolatileSettings.audioPromptMode >= AUDIO_PROMPT_MODE_VOICE_THRESHOLD)
				{
					if (voicePromptsIsPlaying())
					{
						xmitErrorTimer = (20 * 10U);
						return;
					}
				}

				xmitErrorTimer--;

				if (xmitErrorTimer == 0)
				{
					dtmfSequenceReset();
					menuSystemPopAllAndDisplayRootMenu();
				}

				return;
			}

			rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE);

			if ((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY) == 0) && ((nonVolatileSettings.txFreqLimited == BAND_LIMITS_NONE) || trxCheckFrequencyInAmateurBand(currentChannelData->txFreq)))
			{

				// Start TX DTMF, prepare for ANALOG
				if (trxGetMode() != RADIO_MODE_ANALOG)
				{
					trxSetModeAndBandwidth(RADIO_MODE_ANALOG, (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) != 0));
				}

				// Make sure Tx freq is updated before transmission is enabled
				// Maybe the satellite menu was entered, but we can't use the GetPreviousMenu()
				// as this one is a sub-sub menu.
				trxSetFrequency(currentChannelData->rxFreq, currentChannelData->txFreq, DMR_MODE_AUTO);
				//
				trxSetTxCSS(currentChannelData->txTone);

				trxEnableTransmission();

#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
				trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_NONE);
				audioAmpEnable(AUDIO_AMP_CHANNEL_RF);
				GPIO_PinWrite(GPIO_RX_audio_mux, Pin_RX_audio_mux, 1);
#endif

				uiDataGlobal.DTMFContactList.inTone = false;
				ticksTimerStart(&uiDataGlobal.DTMFContactList.nextPeriodTimer, (uiDataGlobal.DTMFContactList.durations.fstDigitDly * 100)); // Sequence preamble
			}
			else
			{
				uiEvent_t ev = { .buttons = 0, .keys = NO_KEYCODE, .rotary = 0, .function = 0, .events = NO_EVENT, .hasEvent = false, .time = 0 };

				menuTxScreenHandleTxTermination(&ev, ((codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_RX_ONLY) != 0) ? TXSTOP_RX_ONLY : TXSTOP_OUT_OF_BAND));
			}
		}

		// DTMF has been TXed, restore DIGITAL/ANALOG
		if (uiDataGlobal.DTMFContactList.poLen == 0U)
		{
			trxDisableTransmission();

			if (trxTransmissionEnabled)
			{
				// Stop TXing;
				trxTransmissionEnabled = false;
				trxSetRX();
				LedWrite(LED_GREEN, 0);

#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
				trxSelectVoiceChannel(AT1846_VOICE_CHANNEL_MIC);
				audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
#endif

				if (currentChannelData->chMode == RADIO_MODE_ANALOG)
				{
					trxSetModeAndBandwidth(currentChannelData->chMode, (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_BW_25K) != 0));
					trxSetTxCSS(currentChannelData->txTone);
					trxSetRxCSS(RADIO_DEVICE_PRIMARY, currentChannelData->rxTone);
				}
				else
				{
					trxSetModeAndBandwidth(currentChannelData->chMode, false);// bandwidth false = 12.5Khz as DMR uses 12.5kHz
					trxSetDMRColourCode(currentChannelData->txColor);
				}
			}

			uiDataGlobal.DTMFContactList.isKeying = false;

			if (popPreviousMenuOnEnding)
			{
				menuSystemPopPreviousMenu();
			}

			return;
		}

		if (uiDataGlobal.DTMFContactList.poLen > 0U)
		{
			dtmfProcess();
		}
	}
}

void resetOriginalSettingsData(void)
{
	static const uint32_t unsetValue = 0xDEADBEEF;

	originalNonVolatileSettings.magicNumber = unsetValue;
#if !defined(PLATFORM_GD77S)
	memcpy(((uint32_t *)&aprsSettingsCopy.smart.slowRate), &unsetValue, sizeof(uint32_t));
#endif
}

void showErrorMessage(const char *message)
{
	displayClearBuf();
	displayThemeApply(THEME_ITEM_FG_ERROR_NOTIFICATION, THEME_ITEM_BG);
	displayPrintCentered(((DISPLAY_SIZE_Y - FONT_SIZE_3_HEIGHT) >> 1), message, FONT_SIZE_3);
	displayThemeResetToDefault();
	displayRender();
}

#if defined(ENABLE_APRS_RX)
/* R21 З1.3: чи вказівник схожий на рядок у флеші прошивки, RAM або CCM. Усе інше (периферія 0x40xxxxxx, 0, малі числа) -- "?". */
const char *uiSafeStr(const char *p)
{
	uintptr_t a = (uintptr_t)p;

	if (((a >= 0x08000000UL) && (a < 0x08100000UL)) || ((a >= 0x20000000UL) && (a < 0x20020000UL)) || ((a >= 0x10000000UL) && (a < 0x10010000UL)))
	{
		return p;
	}
	return "?";
}
#endif

const char *getPowerLevel(uint8_t level)
{
#if defined(ENABLE_APRS_RX)
	if (level > MAX_POWER_SETTING_NUM)   // R21 З1.3: таблиці POWER_LEVELS/UNITS мають MAX_POWER_SETTING_NUM + 1 елементів; поза ними -- читання сміття як вказівника
	{
		level = MAX_POWER_SETTING_NUM;
	}
#endif
#if defined(PLATFORM_MDUV380) && !defined(PLATFORM_VARIANT_UV380_PLUS_10W)
	return POWER_LEVELS[(settingsIsOptionBitSet(BIT_FORCE_10W_RADIO) ? 1U : 0U)][level];
#else
	return POWER_LEVELS[level];
#endif
}

const char *getPowerLevelUnit(uint8_t level)
{
#if defined(ENABLE_APRS_RX)
	if (level > MAX_POWER_SETTING_NUM)
	{
		level = MAX_POWER_SETTING_NUM;
	}
#endif
	return POWER_LEVEL_UNITS[level];
}

void uiSetUTCDateTimeInSecs(time_t_custom UTCdateTimeInSecs)
{
	uiDataGlobal.dateTimeSecs = UTCdateTimeInSecs;
#if ! defined(PLATFORM_GD77S)
	daytimeThemeChangeUpdate(true);
#endif
}

#ifdef USE_RTC
// Sun = 0.
uint8_t getDayOfTheWeek(uint8_t day, uint8_t month, uint8_t year)
{
	return ((day += (month < 3 ? year-- : (year - 2))), (23 * month / 9 + day + 4 + year / 4 - year / 100 + year / 400)) % 7;
}

time_t getEpochTime(RTC_TimeTypeDef *rtcTime, RTC_DateTypeDef *rtcDate)
{
	uint8_t   hh = rtcTime->Hours;
	uint8_t   mm = rtcTime->Minutes;
	uint8_t   ss = rtcTime->Seconds;
	uint8_t   d = rtcDate->Date;
	uint8_t   m = rtcDate->Month;
	uint16_t  y = rtcDate->Year;
	uint16_t  yr = (uint16_t)(y + (2000 - 1900));
	struct tm tim = { 0 };

	tim.tm_year = yr;
	tim.tm_mon = m - 1;
	tim.tm_mday = d;
	tim.tm_hour = hh;
	tim.tm_min = mm;
	tim.tm_sec = ss;

	return mktime(&tim);
}
#endif


/*
 * gmtime_r.c
 * Original Author: Adapted from tzcode maintained by Arthur David Olson.
 * Modifications:
 * - Changed to mktm_r and added __tzcalc_limits - 04/10/02, Jeff Johnston
 * - Fixed bug in mday computations - 08/12/04, Alex Mogilnikov <alx@intellectronika.ru>
 * - Fixed bug in __tzcalc_limits - 08/12/04, Alex Mogilnikov <alx@intellectronika.ru>
 * - Move code from _mktm_r() to gmtime_r() - 05/09/14, Freddie Chopin <freddie_chopin@op.pl>
 * - Fixed bug in calculations for dates after year 2069 or before year 1901. Ideas for
 *   solution taken from musl's __secs_to_tm() - 07/12/2014, Freddie Chopin
 *   <freddie_chopin@op.pl>
 * - Use faster algorithm from civil_from_days() by Howard Hinnant - 12/06/2014,
 * Freddie Chopin <freddie_chopin@op.pl>
 *
 * Converts the calendar time pointed to by tim_p into a broken-down time
 * expressed as local time. Returns a pointer to a structure containing the
 * broken-down time.
 */


/* Move epoch from 01.01.1970 to 01.03.0000 (yes, Year 0) - this is the first
 * day of a 400-year long "era", right after additional day of leap year.
 * This adjustment is required only for date calculation, so instead of
 * modifying time_t value (which would require 64-bit operations to work
 * correctly) it's enough to adjust the calculated number of days since epoch.
 */
#define EPOCH_ADJUSTMENT_DAYS	719468L
/* year to which the adjustment was made */
#define ADJUSTED_EPOCH_YEAR	0
/* 1st March of year 0 is Wednesday */
#define ADJUSTED_EPOCH_WDAY	3
/* there are 97 leap years in 400-year periods. ((400 - 97) * 365 + 97 * 366) */
#define DAYS_PER_ERA		146097L
/* there are 24 leap years in 100-year periods. ((100 - 24) * 365 + 24 * 366) */
#define DAYS_PER_CENTURY	36524L
/* there is one leap year every 4 years */
#define DAYS_PER_4_YEARS	(3 * 365 + 366)
/* number of days in a non-leap year */
#define DAYS_PER_YEAR		365
/* number of days in January */
#define DAYS_IN_JANUARY		31
/* number of days in non-leap February */
#define DAYS_IN_FEBRUARY	28
/* number of years per era */
#define YEARS_PER_ERA		400

#define SECSPERMIN	60L
#define MINSPERHOUR	60L
#define HOURSPERDAY	24L
#define SECSPERHOUR	(SECSPERMIN * MINSPERHOUR)
#define SECSPERDAY	(SECSPERHOUR * HOURSPERDAY)
#define DAYSPERWEEK	7
#define MONSPERYEAR	12
#define YEAR_BASE	1900
#define EPOCH_YEAR      1970
#define EPOCH_WDAY      4
#define EPOCH_YEARS_SINCE_LEAP 2
#define EPOCH_YEARS_SINCE_CENTURY 70
#define EPOCH_YEARS_SINCE_LEAP_CENTURY 370

#define isleap(y) ((((y) % 4) == 0 && ((y) % 100) != 0) || ((y) % 400) == 0)

struct tm *gmtime_r_Custom(const time_t_custom *__restrict tim_p, struct tm *__restrict res)
{
	long days, rem;
	const time_t_custom lcltime = *tim_p;
	int era, weekday, year;
	unsigned erayear, yearday, month, day;
	unsigned long eraday;

	days = lcltime / SECSPERDAY + EPOCH_ADJUSTMENT_DAYS;
	rem = lcltime % SECSPERDAY;
	if (rem < 0)
	{
		rem += SECSPERDAY;
		--days;
	}

	/* compute hour, min, and sec */
	res->tm_hour = (int) (rem / SECSPERHOUR);
	rem %= SECSPERHOUR;
	res->tm_min = (int) (rem / SECSPERMIN);
	res->tm_sec = (int) (rem % SECSPERMIN);

	/* compute day of week */
	if ((weekday = ((ADJUSTED_EPOCH_WDAY + days) % DAYSPERWEEK)) < 0)
		weekday += DAYSPERWEEK;
	res->tm_wday = weekday;

	/* compute year, month, day & day of year */
	/* for description of this algorithm see
	 * http://howardhinnant.github.io/date_algorithms.html#civil_from_days */
	era = (days >= 0 ? days : days - (DAYS_PER_ERA - 1)) / DAYS_PER_ERA;
	eraday = days - era * DAYS_PER_ERA;	/* [0, 146096] */
	erayear = (eraday - eraday / (DAYS_PER_4_YEARS - 1) + eraday / DAYS_PER_CENTURY -
			eraday / (DAYS_PER_ERA - 1)) / 365;	/* [0, 399] */
	yearday = eraday - (DAYS_PER_YEAR * erayear + erayear / 4 - erayear / 100);	/* [0, 365] */
	month = (5 * yearday + 2) / 153;	/* [0, 11] */
	day = yearday - (153 * month + 2) / 5 + 1;	/* [1, 31] */
	month += month < 10 ? 2 : -10;
	year = ADJUSTED_EPOCH_YEAR + erayear + era * YEARS_PER_ERA + (month <= 1);

	res->tm_yday = yearday >= DAYS_PER_YEAR - DAYS_IN_JANUARY - DAYS_IN_FEBRUARY ?
			yearday - (DAYS_PER_YEAR - DAYS_IN_JANUARY - DAYS_IN_FEBRUARY) :
			yearday + DAYS_IN_JANUARY + DAYS_IN_FEBRUARY + isleap(erayear);
	res->tm_year = year - YEAR_BASE;
	res->tm_mon = month;
	res->tm_mday = day;

	res->tm_isdst = 0;

	return (res);
}

time_t_custom mktime_custom(const struct tm * tb)
{
	const int totalDays[] = { -1, 30, 58, 89, 119, 150, 180, 211, 242, 272, 303, 333, 364 };
	time_t_custom t1;
	int days;

    days = totalDays[tb->tm_mon];
    if (!(tb->tm_year & 3) && (tb->tm_mon > 1))
	{
        days++;
	}

    t1 = (tb->tm_year - (EPOCH_YEAR - 1900)) * DAYS_PER_YEAR + ((tb->tm_year - 1L) / 4) - 17 + days + tb->tm_mday;
    t1 = (t1 * HOURSPERDAY) + tb->tm_hour;
	t1 = (t1 * MINSPERHOUR) + tb->tm_min;
	t1 = (t1 * SECSPERMIN) + tb->tm_sec;

    return (time_t_custom) t1;
}

#if defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
time_t_custom getRtcTime_custom(void)
{
	RTC_TimeTypeDef rtcTime = { 0 };
	RTC_DateTypeDef rtcDate = { 0 };
	struct tm RTCDateTime;

	HAL_RTC_GetTime(&hrtc, &rtcTime, RTC_FORMAT_BIN);
	HAL_RTC_GetDate(&hrtc, &rtcDate, RTC_FORMAT_BIN);


	memset(&RTCDateTime,0x00,sizeof(struct tm)); // clear entire struct
	RTCDateTime.tm_mday = rtcDate.Date;          /* day of the month, 1 to 31 */
	RTCDateTime.tm_mon = rtcDate.Month - 1;      /* months since January, 0 to 11 */
	RTCDateTime.tm_year = rtcDate.Year;          /* years since 1900 */
	RTCDateTime.tm_hour = rtcTime.Hours;
	RTCDateTime.tm_min = rtcTime.Minutes;
	RTCDateTime.tm_sec = rtcTime.Seconds;

	return mktime_custom(&RTCDateTime);
}

void setRtc_custom(time_t_custom tc)
{
	RTC_TimeTypeDef rtcTime = { 0 };
	RTC_DateTypeDef rtcDate = { 0 };
	struct tm RTCDateTime;

	gmtime_r_Custom(&tc, &RTCDateTime);

	rtcDate.Date = RTCDateTime.tm_mday;        /* day of the month, 1 to 31 */
	rtcDate.Month = RTCDateTime.tm_mon + 1 ;   /* months since January, 0 to 11 */
	rtcDate.Year = RTCDateTime.tm_year ;       /* years since 1900 */
	rtcTime.Hours = RTCDateTime.tm_hour;
	rtcTime.Minutes = RTCDateTime.tm_min;
	rtcTime.Seconds = RTCDateTime.tm_sec ;
	rtcTime.TimeFormat = RTC_HOURFORMAT12_PM;
	rtcTime.DayLightSaving = RTC_DAYLIGHTSAVING_NONE;
	rtcTime.StoreOperation = RTC_STOREOPERATION_RESET;

	HAL_RTC_SetDate(&hrtc, &rtcDate, RTC_FORMAT_BIN);
	HAL_RTC_SetTime(&hrtc, &rtcTime, RTC_FORMAT_BIN);
}
#endif


#if ! defined(PLATFORM_GD77S)
ticksTimer_t daytimeThemeTimer;
/*

SUNRISET.C - computes Sun rise/set times, start/end of twilight, and
             the length of the day at any date and latitude

Written as DAYLEN.C, 1989-08-16

Modified to SUNRISET.C, 1992-12-01

(c) Paul Schlyter, 1989, 1992

Released to the public domain by Paul Schlyter, December 1992

*/
/* +++Date last modified: 05-Jul-1997 */

/******************************************************************/
/* This function reduces any angle to within the first revolution */
/* by subtracting or adding even multiples of 360.0 until the     */
/* result is >= 0.0 and < 360.0                                   */
/******************************************************************/
#define INV360    (1.0 / 360.0)

/*****************************************/
/* Reduce angle to within 0..360 degrees */
/*****************************************/
static double revolution(double x)
{
	return(x - 360.0 * floor(x * INV360));
}  /* revolution */

/*********************************************/
/* Reduce angle to within -180..+180 degrees */
/*********************************************/
static double rev180(double x)
{
	return(x - 360.0 * floor(x * INV360 + 0.5));
}  /* revolution */

/*******************************************************************/
/* This function computes GMST0, the Greenwhich Mean Sidereal Time */
/* at 0h UT (i.e. the sidereal time at the Greenwhich meridian at  */
/* 0h UT).  GMST is then the sidereal time at Greenwich at any     */
/* time of the day.  I've generelized GMST0 as well, and define it */
/* as:  GMST0 = GMST - UT  --  this allows GMST0 to be computed at */
/* other times than 0h UT as well.  While this sounds somewhat     */
/* contradictory, it is very practical:  instead of computing      */
/* GMST like:                                                      */
/*                                                                 */
/*  GMST = (GMST0) + UT * (366.2422/365.2422)                      */
/*                                                                 */
/* where (GMST0) is the GMST last time UT was 0 hours, one simply  */
/* computes:                                                       */
/*                                                                 */
/*  GMST = GMST0 + UT                                              */
/*                                                                 */
/* where GMST0 is the GMST "at 0h UT" but at the current moment!   */
/* Defined in this way, GMST0 will increase with about 4 min a     */
/* day.  It also happens that GMST0 (in degrees, 1 hr = 15 degr)   */
/* is equal to the Sun's mean longitude plus/minus 180 degrees!    */
/* (if we neglect aberration, which amounts to 20 seconds of arc   */
/* or 1.33 seconds of time)                                        */
/*                                                                 */
/*******************************************************************/
static double greenwhich_mean_sideral_time_at_0_UT(double d)
{
    double sidtim0;

    /* Sidtime at 0h UT = L (Sun's mean longitude) + 180.0 degr  */
    /* L = M + w, as defined in sunpos().  Since I'm too lazy to */
    /* add these numbers, I'll let the C compiler do it for me.  */
    /* Any decent C compiler will add the constants at compile   */
    /* time, imposing no runtime or code overhead.               */
    sidtim0 = revolution((180.0 + 356.0470 + 282.9404) + (0.9856002585 + 4.70935E-5) * d);
    return sidtim0;
}

/******************************************************/
/* Computes the Sun's ecliptic longitude and distance */
/* at an instant given in d, number of days since     */
/* 2000 Jan 0.0.  The Sun's ecliptic latitude is not  */
/* computed, since it's always very near 0.           */
/******************************************************/
static void sunpos(double d, double *lon, double *r)
{
    double M,         /* Mean anomaly of the Sun */
           w,         /* Mean longitude of perihelion */
           /* Note: Sun's mean longitude = M + w */
           e,         /* Eccentricity of Earth's orbit */
           E,         /* Eccentric anomaly */
           x, y,      /* x, y coordinates in orbit */
           v;         /* True anomaly */

    /* Compute mean elements */
    M = revolution(356.0470 + 0.9856002585 * d);
    w = 282.9404 + 4.70935E-5 * d;
    e = 0.016709 - 1.151E-9 * d;

    /* Compute true longitude and radius vector */
    E = M + e * RADEG * SIND(M) * (1.0 + e * COSD(M));
    x = COSD(E) - e;
    y = sqrt(1.0 - e*e) * SIND(E);
    *r = sqrt(x*x + y*y);              /* Solar distance */
    v = ATAN2D(y, x);                  /* True anomaly */
    *lon = v + w;                        /* True solar longitude */
    if (*lon >= 360.0)
    {
        *lon -= 360.0;                   /* Make it 0..360 degrees */
    }
}

/******************************************************/
/* Computes the Sun's equatorial coordinates RA, Decl */
/* and also its distance, at an instant given in d,   */
/* the number of days since 2000 Jan 0.0.             */
/******************************************************/
static void sun_RA_dec(double d, double *RA, double *dec, double *r)
{
	double lon, obl_ecl, x, y, z;

	/* Compute Sun's ecliptical coordinates */
	sunpos(d, &lon, r);

	/* Compute ecliptic rectangular coordinates (z=0) */
	x = *r * COSD(lon);
	y = *r * SIND(lon);

	/* Compute obliquity of ecliptic (inclination of Earth's axis) */
	obl_ecl = 23.4393 - 3.563E-7 * d;

	/* Convert to equatorial rectangular coordinates - x is unchanged */
	z = y * SIND(obl_ecl);
	y = y * COSD(obl_ecl);

	/* Convert to spherical coordinates */
	*RA = ATAN2D(y, x);
	*dec = ATAN2D(z, sqrt(x*x + y*y));
}

/***************************************************************************/
/* Note: year,month,date = calendar date, 1801-2099 only.             */
/*       Eastern longitude positive, Western longitude negative       */
/*       Northern latitude positive, Southern latitude negative       */
/*       The longitude value IS critical in this function!            */
/*       altit = the altitude which the Sun should cross              */
/*               Set to -35/60 degrees for rise/set, -6 degrees       */
/*               for civil, -12 degrees for nautical and -18          */
/*               degrees for astronomical twilight.                   */
/*         upper_limb: non-zero -> upper limb, zero -> center         */
/*               Set to non-zero (e.g. 1) when computing rise/set     */
/*               times, and to zero when computing start/end of       */
/*               twilight.                                            */
/*        *rise = where to store the rise time                        */
/*        *set  = where to store the set  time                        */
/*                Both times are relative to the specified altitude,  */
/*                and thus this function can be used to comupte       */
/*                various twilight times, as well as rise/set times   */
/* Return value:  0 = sun rises/sets this day, times stored at        */
/*                    *trise and *tset.                               */
/*               +1 = sun above the specified "horizon" 24 hours.     */
/*                    *trise set to time when the sun is at south,    */
/*                    minus 12 hours while *tset is set to the south  */
/*                    time plus 12 hours. "Day" length = 24 hours     */
/*               -1 = sun is below the specified "horizon" 24 hours   */
/*                    "Day" length = 0 hours, *trise and *tset are    */
/*                    both set to the time when the sun is at south.  */
/*                                                                    */
/**********************************************************************/
int sunriset(int year, int month, int day, double lon, double lat, double altit, int upper_limb, double *trise, double *tset)
{
	double  d,  /* Days since 2000 Jan 0.0 (negative before) */
	sr,         /* Solar distance, astronomical units */
	sRA,        /* Sun's Right Ascension */
	sdec,       /* Sun's declination */
	sradius,    /* Sun's apparent radius */
	t,          /* Diurnal arc */
	tsouth,     /* Time when Sun is at south */
	sidtime;    /* Local sidereal time */

	int rc = 0; /* Return cde from function - usually 0 */

	/* Compute d of 12h local mean solar time */
	d = DAYS_SINCE_2000_JAN_0(year, month, day) + 0.5 - lon / 360.0;

	/* Compute local sideral time of this moment */
	//Greenwhich Mean Sidereal Time at 0h UT
	sidtime = revolution(greenwhich_mean_sideral_time_at_0_UT(d) + 180.0 + lon);

	/* Compute Sun's RA + Decl at this moment */
	sun_RA_dec(d, &sRA, &sdec, &sr);

	/* Compute time when Sun is at south - in hours UT */
	tsouth = 12.0 - rev180(sidtime - sRA)/15.0;

	/* Compute the Sun's apparent radius, degrees */
	sradius = 0.2666 / sr;

	/* Do correction to upper limb, if necessary */
	if (upper_limb)
	{
		altit -= sradius;
	}

	/* Compute the diurnal arc that the Sun traverses to reach */
	/* the specified altitide altit: */
	{
		double cost;
		cost = (SIND(altit) - SIND(lat) * SIND(sdec)) / (COSD(lat) * COSD(sdec));
		if (cost >= 1.0)
		{
			rc = -1; t = 0.0;       /* Sun always below altit */
		}
		else if (cost <= -1.0)
		{
			rc = +1; t = 12.0;      /* Sun always above altit */
		}
		else
		{
			t = ACOSD(cost)/15.0;   /* The diurnal arc, hours */
		}
	}

	/* Store rise and set times - in hours UT */
	*trise = tsouth - t;
	*tset  = tsouth + t;

	return rc;
}  /* __sunriset__ */

void daytimeThemeChangeUpdate(bool startup)
{
	if (settingsLocationIsValid() && settingsIsOptionBitSet(BIT_AUTO_NIGHT))
	{
		ticksTimerStart(&daytimeThemeTimer, (startup ? 2000 : DAYTIME_THEME_TIMER_INTERVAL));
		return;
	}

	ticksTimerReset(&daytimeThemeTimer);
}

void daytimeThemeApply(DayTime_t daytime)
{
	uiEvent_t e = { .buttons = 0, .keys = NO_KEYCODE, .rotary = 0, .function = FUNC_REDRAW, .events = FUNCTION_EVENT, .hasEvent = true, .time = ticksGetMillis() };

	if (uiDataGlobal.daytimeOverridden == UNDEFINED)
	{
		uiDataGlobal.daytime = daytime;
	}

#if defined(HAS_COLOURS)
	displayThemeResetToDefault(); // Apply new theme.
#else
	// Need to perform a full reset on the display to change back to non-inverted
	displayInit(((daytime == NIGHT) ^ settingsIsOptionBitSet(BIT_INVERSE_VIDEO)));
#endif
	uiNotificationShowShort(1000, ((daytime == DAY) ? currentLanguage->daytime_theme_day : currentLanguage->daytime_theme_night), true);
	menuSystemCallCurrentMenuTick(&e); // redraw the current screen.

	displayLightTrigger(true);

	// Don't interrupt VP or melody for this.
	if ((voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false))
	{
		voicePromptsInit();
		voicePromptsAppendLanguageString(((daytime == DAY) ? currentLanguage->daytime_theme_day : currentLanguage->daytime_theme_night));
		voicePromptsPlay();
	}
}

void daytimeThemeTick(void)
{
	struct tm gmt;
	time_t_custom now = uiDataGlobal.dateTimeSecs;

	if (gmtime_r_Custom(&now, &gmt))
	{
		double trise, tset; // offsets (+/-, in hours) from midnight UTC
		bool afterSunrise = false;
		bool afterSunset = false;

		if (sunriset((gmt.tm_year + 1900), (gmt.tm_mon + 1), gmt.tm_mday,
				settingsLocationGetLongitude(), settingsLocationGetLatitude(), (-35.0 / 60.0), 1, &trise, &tset) == 0)
		{
			struct tm gmtOfMidnightToday = { .tm_year = gmt.tm_year, .tm_mon = gmt.tm_mon, .tm_mday = gmt.tm_mday, .tm_hour = 0, .tm_min = 0, .tm_sec = 0 };
			time_t_custom timeMidnightToday = mktime_custom(&gmtOfMidnightToday);
			time_t_custom timeRise = timeMidnightToday + (3600.0 * trise);
			time_t_custom timeSet = timeMidnightToday + (3600.0 * tset);

			// We past the current computed sunset time, then add 24 hours
			// to get the next day Sunrise and Sunset times (approx).
			if (now > timeSet)
			{
				timeRise += 86400;
				timeSet += 86400;
			}

			if ((now >= timeRise) || (now < timeSet))
			{
				afterSunrise = true;
			}

			if ((now >= timeSet) || (now < timeRise))
			{
				afterSunset = true;
			}

			if (afterSunrise && (afterSunset == false) && (uiDataGlobal.daytime == NIGHT) && (uiDataGlobal.daytimeOverridden == UNDEFINED))
			{
				daytimeThemeApply(DAY);
			}
			else if (afterSunset && (uiDataGlobal.daytime == DAY) && (uiDataGlobal.daytimeOverridden == UNDEFINED))
			{
				daytimeThemeApply(NIGHT);
			}
		}
	}
}

void uiChannelModeOrVFOModeThemeDaytimeChange(bool toggle, bool isChannelMode)
{
	if (toggle)
	{
		if (uiDataGlobal.daytimeOverridden == UNDEFINED)
		{
			uiDataGlobal.daytimeOverridden = ((uiDataGlobal.daytime == DAY) ? NIGHT : DAY);
		}
		else
		{
			uiDataGlobal.daytimeOverridden = ((uiDataGlobal.daytimeOverridden == DAY) ? NIGHT : DAY);
		}

		if (settingsIsOptionBitSet(BIT_AUTO_NIGHT) == false)
		{
			settingsSetOptionBit(BIT_AUTO_NIGHT_OVERRIDE, true);
			settingsSetOptionBit(BIT_AUTO_NIGHT_DAYTIME, (bool)uiDataGlobal.daytimeOverridden);
		}
	}
	else
	{
		uiDataGlobal.daytimeOverridden = UNDEFINED;

		if (settingsIsOptionBitSet(BIT_AUTO_NIGHT) == false)
		{
			settingsSetOptionBit(BIT_AUTO_NIGHT_OVERRIDE, false);
		}
	}

	daytimeThemeApply(toggle ? uiDataGlobal.daytimeOverridden : uiDataGlobal.daytime);
	uiDataGlobal.displayChannelSettings = false;
	uiDataGlobal.displayQSOStatePrev = QSO_DISPLAY_DEFAULT_SCREEN;
	uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;

	if (isChannelMode)
	{
		uiChannelModeUpdateScreen(0);
	}
	else
	{
		uiVFOModeUpdateScreen(0);
	}
}

#endif

bool txInhibitCheckAndWarn(void)
{
	if (settingsIsOptionBitSet(BIT_TX_INHIBIT))
	{
		if ((uiNotificationIsVisible() == false) ||
				(uiNotificationIsVisible() && uiNotificationGetId() != NOTIFICATION_ID_TX_INHIBIT))
		{
			uiNotificationShow(NOTIFICATION_TYPE_MESSAGE, NOTIFICATION_ID_TX_INHIBIT, 1000, currentLanguage->tx_inhibit, true);

			if ((nonVolatileSettings.audioPromptMode < AUDIO_PROMPT_MODE_VOICE_THRESHOLD))
			{
				soundSetMelody(MELODY_ERROR_BEEP);
			}
			else
			{
				voicePromptsTerminateNoTail();
				voicePromptsInit();
				voicePromptsAppendLanguageString(currentLanguage->tx_inhibit);
				voicePromptsPlay();
			}
		}

		return true;
	}

	return false;
}

bool isTransmittingIgnoringAPRSBeaconing(void)
{
#if defined(ENABLE_DMR_DATA)
	/* R127-FIX2: передача ДАНИХ (SMS, маяк DMR, квитанція, RCTL -- dmr_data.c) теж ставить trxTransmissionEnabled, але це не «наша
	 * голосова передача»: головний екран малював відлік TOT (uiChannelModeUpdateScreen) і шкалу мікрофона замість S-метра
	 * (uiUtilityRenderHeader), а після кінця передачі даних його ніхто не перемальовував -- лишався червоний залишок. Як і для бікона APRS --
	 * передачу даних тут не рахуємо. */
	if (dmrDataTxBusy() != 0)
	{
		return false;
	}
#endif
#if defined(PARROT_ENABLED)
	/* Parrot (22.12, фото Богдана): повтор теж ставить trxTransmissionEnabled, але це не голос оператора -- шапка малювала шкалу мікрофона
	 * (зелена смужка під «PRT») і лишала її. Як для даних і бікона -- не рахуємо; екран каналу малює S-метр як завжди. */
	if (parrotIsTransmitting())
	{
		return false;
	}
#endif
	return (trxTransmissionEnabled && (aprsBeaconingIsTransmitting() == false));
}

#if defined(STM32F405xx) && ! defined(PLATFORM_MD9600)
uint32_t cpuGetSignature(void)
{
	return (DBGMCU->IDCODE & 0x00000FFF);
}

uint32_t cpuGetRevision(void)
{
	return ((DBGMCU->IDCODE >> 16) & 0x0000FFFF);
}

uint32_t cpuGetPackage(void)
{
	return (((*(__IO uint16_t *) (0x1FFF7BF0)) & 0x0700) >> 8);
}

int32_t cpuGetFlashSize(void)
{
	return (*(__IO uint16_t *) (0x1FFF7A22));
}
#endif

#if defined(ENABLE_AES)
void uiDrawTickMark(int16_t cx, int16_t cy, themeItem_t fg, bool focused)
{
	displayThemeApply(focused ? THEME_ITEM_BG : fg,
	                  focused ? THEME_ITEM_BG_MENU_ITEM_SELECTED : THEME_ITEM_BG);
	for (int16_t k = 0; k < 2; k++)
	{
		displayDrawLine(cx, (int16_t)(cy + 8 + k), (int16_t)(cx + 2), (int16_t)(cy + 11 + k), true);
		displayDrawLine((int16_t)(cx + 2), (int16_t)(cy + 11 + k), (int16_t)(cx + 7), (int16_t)(cy + 5 + k), true);
	}
	displayThemeResetToDefault();
}
#endif

#if defined(MENU_GRID_ENABLED)
/* R139-MENUGRID: статус-рядок головного меню плитками (y=0..15): час зліва, сигнал і заряд справа. Джерела ті самі, що в
 * uiUtilityRenderHeader(): годинник із часовим поясом, заряд у % або вольтах за «Дисплеєм», блимання при низькому заряді.
 * Саму шапку тут не викликано: вона малює режим, потужність, CC і S-метр, а годинник ставить справа. Нічого на LCD не
 * виштовхує -- це робить викликач. */
void uiUtilityRenderMenuStatus(void)
{
	const int16_t textY = 4;
	const int16_t barsBaseY = 12;
	char buffer[SCREEN_LINE_BUFFER_SIZE];
	struct tm now;
	time_t_custom t = uiDataGlobal.dateTimeSecs + ((nonVolatileSettings.timezone & 0x80) ? ((nonVolatileSettings.timezone & 0x7F) - 64) * (15 * 60) : 0);
	int rssi = trxGetRSSIdBm(RADIO_DEVICE_PRIMARY);
	int level = 0;
	int16_t batteryX;

	displayThemeResetToDefault();
	displayFillRect(0, 0, DISPLAY_SIZE_X, MENU_GRID_STATUS_HEIGHT, true);

	gmtime_r_Custom(&t, &now);
	snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%02u%c%02u", now.tm_hour, (((now.tm_sec % 2) == 0) ? ':' : ' '), now.tm_min);
	displayPrintAt(2, textY, buffer, FONT_SIZE_2);

	if (settingsIsOptionBitSet(BIT_BATTERY_VOLTAGE_IN_HEADER))
	{
		int volts, mvolts;

		getBatteryVoltage(&volts, &mvolts);
		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d.%dV", volts, mvolts);
	}
	else
	{
		snprintf(buffer, SCREEN_LINE_BUFFER_SIZE, "%d%%", getBatteryPercentage());
	}

	batteryX = (int16_t)(DISPLAY_SIZE_X - 2 - (strlen(buffer) * 6));
	if ((batteryIsLowWarning() == false) || ((now.tm_sec % 2) == 0))
	{
		displayPrintAt(batteryX, textY, buffer, FONT_SIZE_1_BOLD);
	}

	// Сигнал: 4 стовпчики на діапазоні S0..S9; незаповнений -- риска внизу
	if (rssi > SMETER_S0)
	{
		level = (((rssi - SMETER_S0) * 4) / (SMETER_S9 - SMETER_S0));
		level = SAFE_MIN(level, 4);
	}

	for (int i = 0; i < 4; i++)
	{
		int16_t h = ((i < level) ? (int16_t)(3 + (i * 2)) : 1);

		displayFillRect((int16_t)(batteryX - 20 + (i * 4)), (int16_t)(barsBaseY - h), 3, h, false);
	}
}
#endif

#if defined(SFR_ENABLED) || defined(PARROT_ENABLED)
// SFR-UI: шапка міняється, коли повтор починається й закінчується («SFR»/«PRT» інвертований / звичайний) або канал перестає
// дозволяти повтор («SFR»/«PRT» -> «DMR») -- перемалювати лише її
#if defined(SFR_ENABLED)
#define UIU_RPT_FAR SFR_TEST_FAR
#else
#define UIU_RPT_FAR PARROT_FAR
#endif
UIU_RPT_FAR void uiUtilitySfrHeaderTick(void)
{
	static uint8_t shown = 0;
	uint8_t now = 0;
	bool parrotTx = false;

#if defined(SFR_ENABLED)
	now |= (sfrUserShowLabel() ? 1 : 0) | ((sfrUserShowLabel() && hrc6000SfrRptIsActive()) ? 2 : 0);   // напис і інверсія
#endif
#if defined(PARROT_ENABLED)
	parrotTx = parrotIsTransmitting();
	now |= (parrotShowLabel() ? 4 : 0) | ((parrotShowLabel() && parrotTx) ? 8 : 0);
#endif

	if ((now != shown) && ((trxTransmissionEnabled == false) || parrotTx))
	{
		shown = now;
		uiUtilityRedrawHeaderOnly(false, false, false);
	}
}
#endif
