/*
 * Copyright (C) 2019      Kai Ludwig, DG4KLU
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
#ifndef _OPENGD77_CODEPLUG_H_
#define _OPENGD77_CODEPLUG_H_

#include <stdint.h>
#include <stdbool.h>

extern const int CODEPLUG_ADDR_CHANNEL_HEADER_EEPROM;

extern const int CODEPLUG_MAX_VARIABLE_SQUELCH;
extern const int CODEPLUG_MIN_VARIABLE_SQUELCH;
extern const int CODEPLUG_MIN_PER_CHANNEL_POWER;

extern const int VFO_FREQ_STEP_TABLE[8];
extern const int VFO_SWEEP_SCAN_RANGE_SAMPLE_STEP_TABLE[7];

#define CODEPLUG_ADDR_QUICKKEYS                                0x7524 // LSB,HSB
#define CODEPLUG_QUICKKEYS_SIZE                                    10
extern const int CODEPLUG_ADDR_VFO_A_CHANNEL;
extern const int CPS_CODEPLUG_SECTION_2_START;

// APRS Config
#define CODEPLUG_APRS_CONFIG_DATA_STRUCT_SIZE                      64U

// Zone
#define CODEPLUG_ZONE_DATA_ORIGINAL_STRUCT_SIZE                    48 // 16 channels per zone
#define CODEPLUG_ZONE_DATA_OPENGD77_STRUCT_SIZE                   176 // 80 channels per zone
#define ZONE_DATA_STRUCT_SIZE                                     184
// (NOTE: **DO NOT REMOVE THE UNSIGNED SUFFIX** of the following two constants
#define CODEPLUG_ZONES_MAX                                         68U // Max number of zones
#define CODEPLUG_ALL_ZONES_MAX                                     (1U + CODEPLUG_ZONES_MAX) // All channels + every zones

// Channel
#define CODEPLUG_CHANNEL_DATA_STRUCT_SIZE                          56
#define CHANNEL_DATA_STRUCT_SIZE                                   57
#define CODEPLUG_CHANNEL_FLAG4_OFFSET                              51

// RXGroup
#define CODEPLUG_RXGROUP_DATA_STRUCT_SIZE                          80

// Contact
#define CODEPLUG_CONTACT_DATA_SIZE                                 24
#define CONTACT_DATA_STRUCT_SIZE                                   28

// DTMF Contact
#define CODEPLUG_DTMF_CONTACT_DATA_STRUCT_SIZE                     32

// General Settings
#define CODEPLUG_GENERAL_SETTINGS_DATA_STRUCT_SIZE                 40

// DTMF Signalling
#define CODEPLUG_SIGNALLING_DTMF_DATA_STRUCT_SIZE                 120
#define SIGNALLING_DTMF_DURATIONS_DATA_STRUCT_SIZE                  5

// Last Used Channel in Zone
#define CODEPLUG_ADDR_LUCZ                                     0x6000


#define CODEPLUG_CONTACTS_MIN                                       1
#define CODEPLUG_CONTACTS_MAX                                    1024

#define CODEPLUG_CONTACT_FLAG_NO_TS_OVERRIDE                      0x01
#define CODEPLUG_CONTACT_FLAG_TS_OVERRIDE_TIMESLOT_MASK           0x02
#define CODEPLUG_CONTACT_FLAG_TS_OVERRIDE_MASK                    0x03

#define CODEPLUG_RX_GROUPLIST_MAX                                  76

#define CODEPLUG_CHANNELS_MIN                                       1
#define CODEPLUG_CHANNELS_MAX                                    1024
#define CODEPLUG_CHANNELS_BANKS_MAX                                 8
#define CODEPLUG_CHANNELS_PER_BANK                                128

#define CODEPLUG_DTMF_CONTACTS_MIN                                  1
#define CODEPLUG_DTMF_CONTACTS_MAX                                 63

#define CODEPLUG_CSS_TONE_NONE                                 0xFFFF
typedef enum
{
	CSS_TYPE_NONE          = (1 << 0),
	CSS_TYPE_CTCSS         = (1 << 1),
	CSS_TYPE_DCS           = (1 << 15),
	CSS_TYPE_DCS_INVERTED  = (1 << 14),
	CSS_TYPE_DCS_MASK      = (CSS_TYPE_DCS | CSS_TYPE_DCS_INVERTED)
} CodeplugCSSTypes_t;

typedef enum
{
	// LibreDMR_flag1
	CHANNEL_FLAG_OPTIONAL_DMRID = 0,
	CHANNEL_FLAG_NO_BEEP,
	CHANNEL_FLAG_NO_ECO,
	CHANNEL_FLAG_OUT_OF_BAND, // MD-9600 Only
	CHANNEL_FLAG_USE_LOCATION,
	CHANNEL_FLAG_FORCE_DMO,
	CHANNEL_FLAG_ROAMING,
	// flag2
	CHANNEL_FLAG_TIMESLOT_TWO,
	// flag3
	CHANNEL_FLAG_STE,
	CHANNEL_FLAG_NON_STE,
	// flag4
	CHANNEL_FLAG_POWER,
	CHANNEL_FLAG_VOX,
	CHANNEL_FLAG_ZONE_SKIP,
	CHANNEL_FLAG_ALL_SKIP,
	CHANNEL_FLAG_RX_ONLY,
	CHANNEL_FLAG_BW_25K,
	CHANNEL_FLAG_SQUELCH,
	// LibreDMR_flag1, вільний біт 0x02 (форк, 2026-12-24): цифровий канал у режимі YSF (C4FM) замість DMR
	CHANNEL_FLAG_YSF,
} ChannelFlag_t;

// LibreDMR_flag1
#define CODEPLUG_CHANNEL_LIBREDMR_FLAG1_OPTIONAL_DMRID           0x80
#define CODEPLUG_CHANNEL_LIBREDMR_FLAG1_NO_BEEP                  0x40
#define CODEPLUG_CHANNEL_LIBREDMR_FLAG1_NO_ECO                   0x20
#define CODEPLUG_CHANNEL_LIBREDMR_FLAG1_OUT_OF_BAND              0x10 // MD-9600 Only
#define CODEPLUG_CHANNEL_LIBREDMR_FLAG1_USE_LOCATION             0x08
#define CODEPLUG_CHANNEL_LIBREDMR_FLAG1_FORCE_DMO                0x04
#define CODEPLUG_CHANNEL_LIBREDMR_FLAG1_ROAMING                  0x01
#define CODEPLUG_CHANNEL_LIBREDMR_FLAG1_YSF                      0x02 // форк: YSF-канал (chMode -- цифровий; DG-ID -- у полі contact)
// flag2
#define CODEPLUG_CHANNEL_FLAG2_TIMESLOT_TWO                      0x40
// flag3
#define CODEPLUG_CHANNEL_FLAG3_STE                               0xC0
#define CODEPLUG_CHANNEL_FLAG3_NON_STE                           0x20
// flag4
#define CODEPLUG_CHANNEL_FLAG4_SQUELCH                           0x01
#define CODEPLUG_CHANNEL_FLAG4_BW_25K                            0x02
#define CODEPLUG_CHANNEL_FLAG4_RX_ONLY                           0x04
#define CODEPLUG_CHANNEL_FLAG4_ALL_SKIP                          0x10
#define CODEPLUG_CHANNEL_FLAG4_ZONE_SKIP                         0x20
#define CODEPLUG_CHANNEL_FLAG4_VOX                               0x40
#define CODEPLUG_CHANNEL_FLAG4_POWER                             0x80

#define CODEPLUG_APRS_CONFIG_FLAG_NONE                           0x00
#define CODEPLUG_APRS_CONFIG_FLAG_300_BAUDS                      0x01
#define CODEPLUG_APRS_CONFIG_FLAG_USE_POSITION                   0x02
#define CODEPLUG_APRS_CONFIG_FLAG_TRANSMIT_QSY_INFO              0x04
#define CODEPLUG_APRS_CONFIG_FLAG_BEACONING_SILENTLY             0x08
#define CODEPLUG_APRS_CONFIG_FLAG_AMBIGUITY_MASK                 0xE0

extern int codeplugChannelsPerZone;

#if defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#define FLASH_ADDRESS_OFFSET  (128 * 1024)
#else
#define FLASH_ADDRESS_OFFSET  (0)
#endif

typedef enum
{
	CONTACT_CALLTYPE_TG = 0,
	CONTACT_CALLTYPE_PC,
	CONTACT_CALLTYPE_ALL
} ContactCalltype_t;

typedef enum
{
     CHANNEL_VFO_A = 0,
     CHANNEL_VFO_B,
     CHANNEL_CHANNEL
} Channel_t;

// AllChannels zone indexNumber is -1
#define CODEPLUG_ZONE_IS_ALLCHANNELS(z) ((z).NOT_IN_CODEPLUGDATA_indexNumber < 0)


typedef struct
{
	char		name[16];
	uint16_t	channels[80];// 16 for the original codeplug, but set this to  80 to allow for the new codeplug zones format
	int			NOT_IN_CODEPLUGDATA_numChannelsInZone;// This property is not part of the codeplug data, its initialised by the code
	int			NOT_IN_CODEPLUGDATA_highestIndex; // Highest index in the array of channels
	int			NOT_IN_CODEPLUGDATA_indexNumber;// This property is not part of the codeplug data, its initialised by the code. Index >= 0 are real zone. -1 indicates the virtual "All channels" zone
} CodeplugZone_t;

typedef struct
{
	char name[16];
	uint32_t rxFreq;
	uint32_t txFreq;
	uint8_t chMode;
	uint8_t libreDMR_Power;
	uint8_t locationLat0;// Latitude LS byte
	uint8_t tot;
	uint8_t locationLat1;// Latitude
	uint8_t locationLat2;// Latitude MS byte
	uint8_t locationLon0;// Longitude LS byte
	uint8_t locationLon1;
	uint16_t rxTone;
	uint16_t txTone;
	uint8_t locationLon2;// Latitude MS byte
	uint8_t _UNUSED_1;
	uint8_t LibreDMR_flag1; // was unmuteRule. 0x80: Optional DMRID sets, 0x40: no beep, 0x20: no Eco, 0x10: OutOfBand(MD9600 only, never saved in codeplug)
	uint8_t rxSignaling;    // +--
	uint8_t artsInterval;   // | These 3 bytes were repurposed for optional DMRID
	uint8_t encrypt;        // +--
	uint8_t _UNUSED_2;
	uint8_t rxGroupList; // a.k.a TG List
	uint8_t txColor;
	uint8_t aprsConfigIndex;
	uint16_t contact;
	uint8_t flag1;// lower 4 bits TA Tx control
	uint8_t flag2; // bits... 0x40 = TS
	uint8_t flag3;// bits... 0x20 = NonSTE, 0xC0 = STE
	uint8_t flag4;// bits... 0x80 = Power, 0x40 = Vox, 0x20 = ZoneSkip (AutoScan), 0x10 = AllSkip (LoneWoker), 0x08 = AllowTalkaround(UNUSED), 0x04 = OnlyRx, 0x02 = Channel width, 0x01 = Squelch
	uint16_t VFOoffsetFreq;// NOT USED ?
	uint8_t VFOflag5;// upper 4 bits are the step frequency 2.5,5,6.25,10,12.5,25,30,50kHz
	uint8_t sql;// Does not seem to be used in the official firmware and seems to be always set to 0
	uint8_t NOT_IN_CODEPLUG_flag; // bit 0x01 = vfo channel
	int	NOT_IN_CODEPLUG_CALCULATED_DISTANCE_X10;// -1 = no distance available
} CodeplugChannel_t;

typedef enum
{
	TA_TX_OFF = 0,
	TA_TX_APRS,
	TA_TX_TEXT,
	TA_TX_BOTH
} CodeplugTATxDestination_t;

typedef struct
{
	char name[16];
	uint16_t contacts[32];
	int	NOT_IN_CODEPLUG_numTGsInGroup;// NOT IN THE
	uint32_t NOT_IN_CODEPLUG_contactsTG[32];
} CodeplugRxGroup_t;

typedef struct
{
	char 		name[16];
	uint32_t 	tgNumber;
	uint8_t		callType;
	uint8_t		callRxTone;
	uint8_t		ringStyle;
	uint8_t		reserve1; // TS override: bit0 1 = no TS override, bit1 + 1: timeslot override value
	int         NOT_IN_CODEPLUGDATA_indexNumber;
} CodeplugContact_t;

typedef struct
{
	char       name[16];
	uint8_t    code[16];
} CodeplugDTMFContact_t;

typedef struct
{
	char 		radioName[8];// callsign
	uint32_t	radioId;// DMD Id
	uint8_t		libreDMRCodeplugVersion;
	uint8_t		reserve[3];// was 4 bytes of reserved data but we use the first byte as the codeplug version
	uint8_t		arsInitDly;
	uint8_t		txPreambleDur;
	uint8_t		monitorType;
	uint8_t		voxSense;
	uint8_t		rxLowBatt;
	uint8_t		callAlertDur;
	uint8_t		respTmr;
	uint8_t		reminderTmr;
	uint8_t		grpHang;
	uint8_t		privateHang;
	uint8_t		flag1;
	uint8_t		flag2;
	uint8_t		flag3;
	uint8_t		flag4;
	uint8_t		reserver2[2];
	char 		prgPwd[8];
} CodeplugGeneralSettings_t;

typedef struct
{
	 char		selfId[8];
	 char		killCode[16];
	 char		wakeCode[16];
	 uint8_t	delimiter;
	 uint8_t	groupCode;
	 uint8_t	decodeResp;
	 uint8_t	autoResetTimer;
	 uint8_t	flag1;
	 uint8_t	reserve1[3];
	 char		pttidUpCode[30];
	 uint16_t	reserve2;
	 char		pttidDownCode[30];
	 uint16_t	reserve3;
	 uint8_t	respHoldTime;
	 uint8_t	decTime;
	 uint8_t	fstDigitDly;
	 uint8_t	fstDur;
	 uint8_t	otherDur;
	 uint8_t	rate;
	 uint8_t	flag2;
	 uint8_t	reserve4;
} CodeplugSignallingDTMF_t;

typedef struct
{
	uint8_t 	fstDigitDly;	// First Digit Delay (unit: hundreds of ms)
	uint8_t 	fstDur;			// First Digit Duration (unit: hundreds of ms)
	uint8_t 	otherDur;		// * and # Duration (unit: hundreds of ms)
	uint8_t 	rate;			// DTMF Rate: 1 .. 10 digits / second
	uint8_t		libreDMR_Tail;	// TX Tail duration (unit: hundreds of ms)
} CodeplugSignallingDTMFDurations_t;

typedef struct
{
	uint16_t	minUHFFreq;
	uint16_t	maxUHFFreq;
	uint16_t	minVHFFreq;
	uint16_t	maxVHFFreq;
	uint8_t		lastPrgTime[6];
	uint16_t	reserve2;
	uint8_t		model[8];
	uint8_t		sn[16];
	uint8_t		cpsSwVer[8];
	uint8_t		hardwareVer[8];
	uint8_t		firmwareVer[8];
	uint8_t		dspFwVer[24];
	uint8_t		reserve3[8];
} CodeplugDeviceInfo_t;


typedef enum
{
	CODEPLUG_CUSTOM_DATA_TYPE_EMPTY = 0xFFFFFFFF,
	CODEPLUG_CUSTOM_DATA_TYPE_IMAGE = 1,
	CODEPLUG_CUSTOM_DATA_TYPE_BEEP,
	CODEPLUG_CUSTOM_DATA_TYPE_SATELLITE_TLE,
	CODEPLUG_CUSTOM_DATA_TYPE_THEME_DAY,
	CODEPLUG_CUSTOM_DATA_TYPE_THEME_NIGHT,
	CODEPLUG_CUSTOM_DATA_TYPE_AES_KEYS,
	CODEPLUG_CUSTOM_DATA_TYPE_MESSAGES,   /* OpenGD77-AES on-radio SMS store (see dmr_sms.c) */
	CODEPLUG_CUSTOM_DATA_TYPE_MSG_CONFIG, /* SMS config: quick-text presets + default recipient (CHIRP-set) */
	CODEPLUG_CUSTOM_DATA_TYPE_RCTL_CONFIG, /* Перемикач "приймати команди RCTL" (без allowlist -
	                                        * ВИПРАВЛЕНО 2026-09-03); пишеться і з ПК (rctl_config.py/
	                                        * CHIRP), і прямо з рації (menuRCTLConfig.c) - див. dmr_rctl_cfg.c */
	CODEPLUG_CUSTOM_DATA_TYPE_RCTL_STATE,  /* Лічильники anti-replay RCTL (2026-09-04). ОКРЕМИЙ блок,
	                                        * а не поле в RCTL_CONFIG: конфіг пише CHIRP, а це -- суто
	                                        * рантайм-стан, який веде сама прошивка. Змішати їх означало б,
	                                        * що запис із ПК затирає лічильники захисту. Див. dmr_rctl_cfg.c */
	CODEPLUG_CUSTOM_DATA_TYPE_CALL_REPLAY_CONFIG, /* Перемикач "Запис RX" для "Переслухати" (2026-09-19,
	                                        * задача п.5) -- той самий генерик custom-data API, що й RCTL
	                                        * вище, обраний НАВМИСНО замість біта в nonVolatileSettings
	                                        * (обґрунтування -- великий коментар біля BIT_UNUSED_1 у
	                                        * settings.h): має бути читаний/записуваний з gui_flasher.py,
	                                        * а CPS-запис "EEPROM" (усб-команда 4) -- no-op на STM32-
	                                        * платформах. Див. callReplayConfigLoad()/Save() у
	                                        * callReplayPlayback.c. */
	CODEPLUG_CUSTOM_DATA_TYPE_SMS_TX_MODE, /* Режим TX SMS: 0=Без підтвердження (типово),
	                                        * 1=Підтв. rate-1/2, 2=Підтв. rate-3/4.
	                                        * Малий блок (1 байт), пишеться прямо з рації. */
#if defined(ENABLE_APRS_RX)
	CODEPLUG_CUSTOM_DATA_TYPE_APRS_MODE_CFG, /* R10: оверрайди налаштувань «Режиму APRS» поверх конфігу кодплага
	                                        * (частота, позивний, SSID, шлях, символ, коментар, позиція, інтервал
	                                        * маяка...). 72 Б, пишеться прямо з рації. Формат -- aprs_mode_cfg.h.
	                                        * Номер = 13 (12-й -- SMS_TX_MODE). */
	CODEPLUG_CUSTOM_DATA_TYPE_APRS_BEACON_CFG, /* APRS-unify: налаштування стокового бікона (режим, потужність, інтервал, стиснення, розумний маяк,
	                                        * джерело позиції, вікно маяка) -- ОСНОВНЕ сховище (ПК-інструмент tools/aprs_beacon_cfg.py пише сюди,
	                                        * на старті прошивка переносить блок у nonVolatileSettings). 14 Б. Формат -- aprs_mode_cfg.h.
	                                        * Номер = 14. */
#endif
#if defined(ENABLE_ROAM_RETRY)
	CODEPLUG_CUSTOM_DATA_TYPE_ROAM_CFG = 15, /* R59: налаштування «Роумінгу» (автоперехід за списком): увімкнено + макс. стрибків.
	                                        * 8 Б, пишеться прямо з рації й з CPS. Формат -- roam_cfg.h. Номер = 15 ЯВНО
	                                        * (13/14 визначені лише з ENABLE_APRS_RX -- нумерація не має залежати від дефайнів). */
	CODEPLUG_CUSTOM_DATA_TYPE_ROAM_NAMES = 16, /* R64: імена 10 списків роумінгу, 10 x 16 Б (cp1251, хвіст 0x00), 160 Б. Формат -- roam_cfg.h. */
#endif
#if defined(ENABLE_VOLUME_LOW)
	CODEPLUG_CUSTOM_DATA_TYPE_VOLUME_LOW_CFG = 17, /* R78: «Мін.гучність» -- 1 байт: 0 вимк, 1 = коліно 8, 2 = 16, 3 = 24. З R81 значення НЕ діє (завжди K = 16), блок лишено, довжину не змінювати.
	                                        * Формат -- volume_low.h. Номер = 17 ЯВНО (нумерація не залежить від дефайнів). */
#endif
#if defined(ENABLE_DUAL_CHANNEL) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380)   /* = DUAL_CHANNEL_ENABLED (dual_channel.h) */
	CODEPLUG_CUSTOM_DATA_TYPE_DUAL_CHANNEL_CFG = 18, /* R97: «Подвійний прийом» -- увімкнено, покажчик A/B, номер каналу B. 8 Б, пишеться прямо з рації.
	                                        * Формат -- dual_channel.h. Номер = 18 ЯВНО (нумерація не залежить від дефайнів). */
#endif
#if defined(ENABLE_TONE_REPLY) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380)   /* = TONE_REPLY_ENABLED (tone_reply.h) */
	CODEPLUG_CUSTOM_DATA_TYPE_TONE_REPLY_CFG = 19, /* R99-TONE/R100/R102: «Тон-відгук» -- частота, тривалість і затримка (с), «увімкнено», поріг сигналу (8 Б, v3 з R102; v1 R99 і v2 R100 мігруються при читанні).
	                                        * Формат -- tone_reply.h. Номер = 19 ЯВНО (нумерація не залежить від дефайнів). */
#endif
#if defined(ENABLE_FAST_SCAN)
	CODEPLUG_CUSTOM_DATA_TYPE_SPECTRUM_CFG = 20, /* R125-SPECTRUM: налаштування спектра -- 4 Б: [0] версія 1; [1] біти 0-3 індекс мін. часу
	                                        * прослуховування, 4-7 -- макс.; [2] біт 0 «Від–До»; [3] біти 0-2 «Моди» (збірки з AMS YSF: 0 усі,
	                                        * 1 FM, 2 DMR, 3 YSF, 4 вимк. -- без автовизначення; інакше 0). Межі «Від–До» -- у vfoScanLow/High
	                                        * (спільні зі сканом VFO). Номер = 20 ЯВНО. Довжину не змінювати. */
#endif
#if defined(ENABLE_DMR_POS) && defined(ENABLE_DMR_DATA) && defined(ENABLE_AES) && defined(ENABLE_APRS_RX) && defined(LANGUAGE_BUILD_UKRAINIAN) && !defined(ENABLE_APRS_RX_PROBE)   /* = DMR_POS (dmr_pos_cfg.h) */
	CODEPLUG_CUSTOM_DATA_TYPE_DMR_POS_CFG = 21, /* R127 / R138-TAONLY: DMR-позиція -- 8 Б: [0] версія 1; [2] індекс «Не частіше» 5/10/15/30/60 хв; решта -- налаштування
	                                        * прибраного маяка, не читаються. Формат -- dmr_ta_pos.h. Номер = 21 ЯВНО. Довжину не змінювати. */
#endif
#if defined(ENABLE_POS_CELLS) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(ENABLE_APRS_RX) && !defined(ENABLE_APRS_RX_PROBE)   /* = POS_CELLS (pos_cells_cfg.h) */
	CODEPLUG_CUSTOM_DATA_TYPE_POS_CELLS = 22, /* R132-POSCELLS: «Моя позиція» -- 8 комірок (назва + широта + довгота), одна активна -- 130 Б: [0] версія 1; [1] індекс активної 0..7
	                                        * (0xFF -- нема); [2..129] 8 x (назва 8 Б cp1251; lat uint32 LE; lon uint32 LE) у fixed32 «Локації» (1e-5 градуса). Формат -- pos_cells.h.
	                                        * Номер = 22 ЯВНО. Довжину не змінювати. */
#endif
#if defined(ENABLE_PARROT) && defined(ENABLE_CALL_REPLAY) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380)   /* ~ PARROT_ENABLED (parrot.h) */
	CODEPLUG_CUSTOM_DATA_TYPE_PARROT_CFG = 23, /* Parrot (2026-12-22): 4 Б: [0] версія 1; [1] біт 0 «увімкнено»; [2] затримка, с (0..5); [3] 0. Формат -- parrot.h.
	                                        * Номер = 23 ЯВНО. Довжину не змінювати. */
#endif
#if defined(WIRESX_ENABLED)
	CODEPLUG_CUSTOM_DATA_TYPE_WIRESX_ROOMS = 24, /* WIRES-X (2026-12-25): обрані (10) й останні (5) кімнати -- 319 Б, пишеться прямо з рації. Формат -- wiresx_rooms.h.
	                                        * Номер = 24 ЯВНО. Довжину не змінювати. */
#endif
} CodeplugCustomDataType_t;


typedef struct
{
	char 		name[6];
	uint8_t		SSID;
} APRS_Paths_t;

// We need to use packed attribute here, as the structure is messy
// and introduces some padding...
typedef struct __attribute__((packed))
{
	char 			name[8];
	uint8_t 		senderSSID;
	char			latitude[3];
	char			longitude[3];
	APRS_Paths_t	paths[2];
	uint8_t			iconTable;
	uint8_t			iconIndex;
	char 			comment[24];
	uint32_t		txFrequency;
	uint8_t			reserved[2];
	uint8_t			flags;
	uint16_t		magicVer;
} CodeplugAPRSConfig_t;

/*
 * deprecated. Use our own non volatile storage instead
 *
void codeplugZoneGetSelected(int *selectedZone,int *selectedChannel);
void codeplugZoneSetSelected(int selectedZone,int selectedChannel);
 */
void codeplugZonesInitCache(void);
int codeplugZonesGetCount(void);
bool codeplugZoneGetDataForNumber(int indexNum, CodeplugZone_t *returnBuf);
bool codeplugZoneIsUsable(int zoneNum, CodeplugZone_t *z);   /* R22 Z1.1: єдине правило «справжня зона» */
uint32_t codeplugChannelGetOptionalDMRID(CodeplugChannel_t *channelBuf);
void codeplugChannelSetOptionalDMRID(CodeplugChannel_t *channelBuf, uint32_t dmrID);
uint8_t codeplugChannelGetFlag(CodeplugChannel_t *channelBuf, ChannelFlag_t flag);
uint8_t codeplugChannelSetFlag(CodeplugChannel_t *channelBuf, ChannelFlag_t flag, uint8_t value);

// --- Канальний слот AES-ключа -------------------------------------------------------
// На звичайному каналі слот лежить у байті encrypt:
//   0          - успадкувати загальний селектор TX-ключа
//   1..15      - шифрувати цим слотом
//   0xFF       - примусово відкрито
// На каналі з ВЛАСНИМ DMR ID байт encrypt зайнятий під той ID (разом із rxSignaling та
// artsInterval), тож слот зберігається в _UNUSED_2 -- байті, який ця прошивка більше
// ніде не читає й не пише. Щоб випадкове значення зі стороннього CPS не ввімкнуло
// шифрування само собою, там зберігається не голий номер, а номер із міткою 0xA0:
//   0xA0       - примусово відкрито
//   0xA1..0xAF - ключ 1..15
//   будь-що інше (0x00, 0xFF тощо) - слот не заданий, успадкувати загальний
#define CODEPLUG_CHANNEL_AESKEY_TAG_MASK    0xF0
#define CODEPLUG_CHANNEL_AESKEY_TAG         0xA0
#define CODEPLUG_CHANNEL_AESKEY_VALUE_MASK  0x0F

// Повертає слот у єдиному вигляді (0 = успадкувати, 1..15 = ключ, 0xFF = відкрито),
// незалежно від того, у якому байті він фізично лежить.
static inline uint8_t codeplugChannelGetAesKeySlot(CodeplugChannel_t *channelBuf)
{
	if (codeplugChannelGetFlag(channelBuf, CHANNEL_FLAG_OPTIONAL_DMRID) != 0)
	{
		uint8_t tagged = channelBuf->_UNUSED_2;

		if ((tagged & CODEPLUG_CHANNEL_AESKEY_TAG_MASK) != CODEPLUG_CHANNEL_AESKEY_TAG)
		{
			return 0;  // мітки немає -> слот не заданий
		}

		uint8_t slot = (tagged & CODEPLUG_CHANNEL_AESKEY_VALUE_MASK);

		return (slot == 0) ? 0xFF : slot;  // 0xA0 означає "відкрито"
	}

	return channelBuf->encrypt;
}

// slot: 0 = успадкувати, 1..15 = ключ, 0xFF = відкрито.
static inline void codeplugChannelSetAesKeySlot(CodeplugChannel_t *channelBuf, uint8_t slot)
{
	if (codeplugChannelGetFlag(channelBuf, CHANNEL_FLAG_OPTIONAL_DMRID) != 0)
	{
		if (slot == 0)
		{
			channelBuf->_UNUSED_2 = 0;  // прибрати мітку -> знову "не задано"
		}
		else
		{
			channelBuf->_UNUSED_2 = (uint8_t)(CODEPLUG_CHANNEL_AESKEY_TAG |
					((slot == 0xFF) ? 0 : (slot & CODEPLUG_CHANNEL_AESKEY_VALUE_MASK)));
		}
	}
	else
	{
		channelBuf->encrypt = slot;
	}
}
void codeplugChannelGetDataWithOffsetAndLengthForIndex(int index, CodeplugChannel_t *channelBuf, uint8_t offset, int length);
void codeplugChannelGetDataForIndex(int index, CodeplugChannel_t *channelBuf);
void codeplugUtilConvertBufToString(char *codeplugBuf, char *outBuf, int len);
/* R21 З3: APRS_R21_NAMES -- показ імен кодплага з UTF-8 у cp1251: лише користувацька українська збірка (ENABLE_APRS_RX без проби), як картки R20: перекодування
 * коштує 248 Б флешу, а запас diag до кодека мав би впасти нижче порогу 2048 Б. Умова тут, а не в aprs_rx_cfg.h: той файл включає ENABLE_APRS_RX для проби
 * і змінив би склад коду інших файлів diag. */
#if defined(LANGUAGE_BUILD_UKRAINIAN) && defined(ENABLE_APRS_RX) && !defined(ENABLE_APRS_RX_PROBE) && defined(ENABLE_AES)
#define APRS_R21_NAMES 1
#endif
/* R21 З3: те саме, але для ПОКАЗУ: ім'я в UTF-8 (кирилиця з CPS) перекодовується в cp1251 шрифта (aprsNameToDisplay). Кодплаг не переписується. Потоки
 * редагування й запису (codeplugUtilConvertStringToBuf) беруть сирі байти -- їх не чіпати. Лише користувацька українська збірка (APRS_R21_NAMES); інакше -- псевдонім (без змін, diag теж). */
/* R34: назви з маленькою «я» (0xFF у cp1251). Читання відкидає лише ХВОСТОВІ 0xFF (потім хвостові 0x00) і не змінює вхідний буфер (codeplug.c).
 * CODEPLUG_NAME_ZERO_TAIL -- запис назви, що закінчується на 0xFF, з хвостом 0x00 (інакше кінцева «я» читалась би як дописка). R36: УВІМКНЕНО -- на залізі
 * 2026-10-25 стокова TYT CPS нормально читає канал, записаний з хвостом 0x00 (крок CK3). Діє лише разом з APRS_R21_NAMES (користувацька українська збірка);
 * правило вузьке: хвіст 0x00 лише для НЕПОРОЖНЬОЇ назви, що закінчується на 0xFF і має місце для хвоста, решта (і порожня) -- 0xFF, як стокова CPS. */
#define CODEPLUG_NAME_ZERO_TAIL 1
#if defined(APRS_R21_NAMES)
bool codeplugUtilNameBufEqualsString(const char *codeplugBuf, const char *str, int len);   /* R34: назва в полі кодплага == рядок str (без зміни буфера) */
void codeplugUtilConvertBufToDisplayString(char *codeplugBuf, char *outBuf, int len);
#else
#define codeplugUtilConvertBufToDisplayString(a, b, c) codeplugUtilConvertBufToString((a), (b), (c))
#endif
void codeplugUtilConvertStringToBuf(char *inBuf, char *outBuf, int len);
uint32_t bcd2int(uint32_t i);
uint32_t int2bcd(uint32_t i);
uint16_t codeplugCSSToInt(uint16_t css);
uint16_t codeplugIntToCSS(uint16_t i);

bool codeplugRxGroupGetDataForIndex(int index, CodeplugRxGroup_t *rxGroupBuf);

bool codeplugContactGetDataForIndex(int index, CodeplugContact_t *contact);
bool codeplugDTMFContactGetDataForIndex(int index, CodeplugDTMFContact_t *contact);

uint32_t codeplugGetUserDMRID(void);
void codeplugSetUserDMRID(uint32_t dmrId);
void codeplugGetRadioName(char *buf);
void codeplugGetBootScreenData(char *line1, char *line2, uint8_t *displayType);
void codeplugGetVFO_ChannelData(CodeplugChannel_t *vfoBuf, Channel_t VFONumber);
void codeplugSetVFO_ChannelData(CodeplugChannel_t *vfoBuf, Channel_t VFONumber);
bool codeplugAllChannelsIndexIsInUse(int index);
void codeplugAllChannelsIndexSetUsed(int index);
bool codeplugChannelSaveDataForIndex(int index, CodeplugChannel_t *channelBuf);

/* R41: видалення каналу з меню рації. Усе -- лише під ENABLE_CHANNEL_DELETE і лише в українській збірці (рядки меню живуть у її мовному
 * блоці). Без цього прапорця типова збірка без змін. */
#if defined(ENABLE_CHANNEL_DELETE) && defined(LANGUAGE_BUILD_UKRAINIAN)
#define CHANNEL_DELETE_ENABLED 1
typedef enum
{
	CODEPLUG_CHANNEL_DELETE_OK = 0,
	CODEPLUG_CHANNEL_DELETE_NOT_IN_USE,   // такого каналу нема (поза 1..1024 або біт у масці не стоїть)
	CODEPLUG_CHANNEL_DELETE_LAST,         // єдиний канал у кодплазі -- не видаляємо
	CODEPLUG_CHANNEL_DELETE_WRITE_ERROR   // не вдалося записати зону / маску / запис каналу
} CodeplugChannelDeleteResult_t;

int codeplugChannelCountZones(int channelIndex);                  // у скількох справжніх зонах стоїть канал
int codeplugChannelCountInUse(void);                              // скільки каналів у масці «в роботі»
int codeplugChannelNextInUse(int afterIndex);                     // найближчий далі за afterIndex канал у роботі (з переходом через кінець), 0 -- нічого нема
CodeplugChannelDeleteResult_t codeplugChannelDelete(int channelIndex);
#endif

/* R42: перейменування зони зі списку «Зони». Лише під ENABLE_ZONE_RENAME, лише в українській збірці з APRS_R21_NAMES (там живуть правила назв R34/R36:
 * читання без втрати кінцевої «я», запис з хвостом 0x00). Без прапорця типова збірка без змін. */
#if defined(ENABLE_ZONE_RENAME) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(APRS_R21_NAMES)
#define ZONE_RENAME_ENABLED 1
typedef enum
{
	CODEPLUG_ZONE_RENAME_OK = 0,
	CODEPLUG_ZONE_RENAME_NOT_REAL,        // не справжня зона: віртуальна «Всі канали» або номер поза списком
	CODEPLUG_ZONE_RENAME_EMPTY,           // порожня назва (запис з name[0] == 0xFF прошивка вважає порожнім)
	CODEPLUG_ZONE_RENAME_TOO_LONG,        // понад 16 байтів
	CODEPLUG_ZONE_RENAME_AMBIGUOUS_TAIL,  // рівно 16 байтів і останній 0xFF («я»): місця для хвоста 0x00 нема, читання відрізало б літеру
	CODEPLUG_ZONE_RENAME_WRITE_ERROR
} CodeplugZoneRenameResult_t;

CodeplugZoneRenameResult_t codeplugZoneRename(int zoneNum, const char *name);   // zoneNum -- номер у списку зон (як у codeplugZoneGetDataForNumber); name -- сирі байти cp1251, 0-термінований

/* R43: редагування зон з рації -- додати канал, вийняти канал, створити й видалити зону. Лише під ENABLE_ZONE_EDIT (і лише там, де є ZONE_RENAME_ENABLED:
 * назва нової зони набирається тим самим редактором). Чиста логіка -- functions/codeplug_zoneedit.h. */
#if defined(ENABLE_ZONE_EDIT)
#define ZONE_EDIT_ENABLED 1
typedef enum
{
	CODEPLUG_ZONE_EDIT_OK = 0,
	CODEPLUG_ZONE_EDIT_NOT_REAL,           // не справжня зона: віртуальна «Всі канали» або номер поза списком
	CODEPLUG_ZONE_EDIT_CHANNEL_NOT_IN_USE, // такого каналу нема в масці «в роботі»
	CODEPLUG_ZONE_EDIT_ALREADY_IN_ZONE,    // канал у зоні вже є
	CODEPLUG_ZONE_EDIT_ZONE_FULL,          // зона заповнена (codeplugChannelsPerZone каналів)
	CODEPLUG_ZONE_EDIT_NO_FREE_ZONE,       // досягнуто межі кількості зон (CODEPLUG_ZONES_MAX)
	CODEPLUG_ZONE_EDIT_BAD_POSITION,       // позиція поза списком каналів зони
	CODEPLUG_ZONE_EDIT_NAME_EMPTY,         // порожня назва нової зони
	CODEPLUG_ZONE_EDIT_NAME_TOO_LONG,      // назва задовга або 16 байтів із «я» наприкінці (див. CODEPLUG_ZONE_RENAME_AMBIGUOUS_TAIL)
	CODEPLUG_ZONE_EDIT_WRITE_ERROR
#if defined(ENABLE_CODEPLUG_MENU)   // R66C: без меню кодплага перелік не змінюється (токени R43-збірок як були)
	,CODEPLUG_ZONE_EDIT_SECTOR_EDGE// R66C: обмін двох сусідніх каналів перетинає межу 4 КіБ сектора -- не атомарний, відхилено (див. codeplugZoneMoveChannel)
#endif
} CodeplugZoneEditResult_t;

CodeplugZoneEditResult_t codeplugZoneAddChannel(int zoneNum, int channelIndex);           // канал -- у КІНЕЦЬ списку зони; zoneNum -- номер у списку зон
CodeplugZoneEditResult_t codeplugZoneRemoveChannelAt(int zoneNum, int pos);               // виймає запис на позиції pos (зсув решти); сам канал НЕ видаляється
/* Створення/видалення зони зсувають ординали зон правіше. curZoneOrdinal -- ЗБЕРЕЖЕНА поточна зона (nonVolatileSettings.currentZone): функція сама перераховує її так,
 * щоб рація лишилась на тій самій зоні (або перейшла на «Всі канали», якщо зону видалено). Викликач записує результат у налаштування. */
CodeplugZoneEditResult_t codeplugZoneCreate(const char *name, int16_t *curZoneOrdinal, int *newOrdinal);
CodeplugZoneEditResult_t codeplugZoneDelete(int zoneNum, int16_t *curZoneOrdinal);
int codeplugZoneEditChannelCount(void);                                                   // скільки каналів у масці «в роботі»
int codeplugZoneEditNthChannel(int n);                                                    // n-й (з нуля) канал із маски, 0 -- поза межами
#endif

/* R44/R46: редагування кодплага з рації -- пункти головного меню «Зона», «Канали», «Контакти» (R44 збирав їх в одному розділі «Кодплаг»; R46 розформував). Лише під ENABLE_CODEPLUG_MENU
 * і лише там, де є ВСІ три логіки R41-R43 (видалення каналу, перейменування й редагування зон): входи з швидкого меню каналу тоді зникають. Без прапорця -- R41-R43 як були, типова збірка без змін.
 * Контакти: стокове видалення НЕ перевіряло канали, що посилаються на контакт (канал читав зі стертого слота ім'я 0xFF, TG 0, тип 0xFF), тож тут -- каскад. */
#if defined(ENABLE_CODEPLUG_MENU) && defined(CHANNEL_DELETE_ENABLED) && defined(ZONE_EDIT_ENABLED)
#define CODEPLUG_MENU_ENABLED 1
/* R66C: переміщення каналу в зоні («Канали зони»: Вгору/Вниз) -- той самий набір прапорців, що й меню кодплага; обмін = один запис 4 байтів. */
#define ZONE_MOVE_ENABLED 1
CodeplugZoneEditResult_t codeplugZoneMoveChannel(int zoneNum, int pos, int dir);   // dir -1/+1; обмін з сусідом; список → LUCZ; SECTOR_EDGE -- відхилено
int codeplugContactCountChannels(int contactIndex);   // у скількох каналах (справжніх, у масці «в роботі») поле «контакт» == contactIndex
bool codeplugContactDelete(int contactIndex);         // канали з цим контактом -> «Немає» (0), далі стирання слота контакту; false -- збій запису

/* R65B: редактор списків прийому (TG-списків) з рації -- створити, перейменувати, змінити склад, видалити. Лише під ENABLE_RXGROUP_EDIT і лише там, де є CODEPLUG_MENU_ENABLED
 * (діапазон каналів і доступ до поля каналу -- ті самі, що в каскаді R44). Формат запису НЕ змінено: 76 слотів, довжина (кількість контактів, 0 = слот вільний) у таблиці з
 * CODEPLUG_ADDR_RX_GROUP_LEN, запис 80 Б = назва 16 Б + 32 x uint16 номер контакту (0 = кінець). Список без жодного контакту НЕ існує (стока й CPS так само: довжина 0 = нема). */
#if defined(ENABLE_RXGROUP_EDIT)
#define RXGROUP_EDIT_ENABLED 1
#define CODEPLUG_RXGROUP_NAME_LEN      16
#define CODEPLUG_RXGROUP_MEMBERS_MAX   32
typedef enum
{
	CODEPLUG_RXGROUP_OK = 0,
	CODEPLUG_RXGROUP_BAD_ARG,        // слот/кількість/номер контакту поза межами
	CODEPLUG_RXGROUP_NAME_EMPTY,     // порожня назва (або самі пробіли)
	CODEPLUG_RXGROUP_NAME_DUP,       // така назва вже є в іншому списку (CPS вимагає різних назв: посилання йдуть за назвами)
	CODEPLUG_RXGROUP_NAME_TAIL,      // рівно 16 байтів і останній 0xFF («я»): місця для хвоста 0x00 нема
	CODEPLUG_RXGROUP_FULL,           // усі 76 слотів зайняті
	CODEPLUG_RXGROUP_DUP_MEMBER,     // той самий контакт двічі
	CODEPLUG_RXGROUP_WRITE_ERROR
} CodeplugRxGroupResult_t;

bool codeplugRxGroupExists(int slot);                                   // слот 1..76 зайнятий (довжина в кеші > 0)
int  codeplugRxGroupCount(void);                                        // скільки списків існує
int  codeplugRxGroupNthSlot(int ordinal);                               // слот ординала (з нуля) серед існуючих; 0 -- нема такого
void codeplugRxGroupGetName(int slot, char *out17);                     // назва (cp1251) у out17; порожній рядок для неіснуючого слота
int  codeplugRxGroupGetMembers(int slot, uint16_t *out32);              // номери контактів (1..1024); повертає кількість до першого 0
CodeplugRxGroupResult_t codeplugRxGroupNameCheck(const char *name, int exceptSlot);   // правила назви; exceptSlot -- слот, який перейменовують (0 -- новий)
CodeplugRxGroupResult_t codeplugRxGroupCreate(const char *name, const uint16_t *members, int n, int *slotOut);   // n 1..32; запис: тіло -> довжина -> кеш
CodeplugRxGroupResult_t codeplugRxGroupRename(int slot, const char *name);               // пише лише 16 байтів назви
CodeplugRxGroupResult_t codeplugRxGroupMoveMember(int slot, int pos, int dir);          // R66C: обмін двох сусідніх контактів складу (dir -1/+1), ОДИН запис 4 Б
CodeplugRxGroupResult_t codeplugRxGroupSetMembers(int slot, const uint16_t *members, int n);   // n 1..32; запис: номери контактів -> довжина (якщо змінилась)
int  codeplugRxGroupCountChannels(int slot);                            // у скількох каналах (у масці «в роботі») стоїть цей список
CodeplugRxGroupResult_t codeplugRxGroupDelete(int slot);                // канали і обидва VFO -> «Немає»; далі довжина = 0, кеш, тіло -> нулі
#endif
#endif
#endif

/* R44: пункти швидкого меню каналу «Видалити канал» (R41) і «Вийняти із зони» (R43) існують, ЛИШЕ поки нема ENABLE_CODEPLUG_MENU -- там вони живуть у пунктах «Канали» і «Зона» замість них (без дублів). */
#if defined(CHANNEL_DELETE_ENABLED) && !defined(CODEPLUG_MENU_ENABLED)
#define CH_QUICKMENU_DELETE_ENABLED 1
#endif
#if defined(ZONE_EDIT_ENABLED) && !defined(CODEPLUG_MENU_ENABLED)
#define CH_QUICKMENU_ZONE_REMOVE_ENABLED 1
#endif
CodeplugCSSTypes_t codeplugGetCSSType(uint16_t tone);
void codeplugConvertChannelInternalToCodeplug(CodeplugChannel_t *codeplugChannel, CodeplugChannel_t *internalChannel);


int codeplugDTMFContactsGetCount(void);
int codeplugContactsGetCount(uint32_t callType);
int codeplugContactGetDataForNumberInType(int number, uint32_t callType, CodeplugContact_t *contact);
int codeplugDTMFContactGetDataForNumber(int number, CodeplugDTMFContact_t *contact);
int codeplugContactIndexByTGorPCFromNumber(int number, uint32_t tgorpc, ContactCalltype_t callType, CodeplugContact_t *contact, uint8_t optionalTS);
#if defined(ENABLE_DUAL_CHANNEL) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380)   /* = DUAL_CHANNEL_ENABLED (dual_channel.h) */
int codeplugRxGroupGetContactAt(int index, int pos, int *numTGs);   /* R97-FIX7 */
#endif
int codeplugContactIndexByTGorPC(uint32_t tgorpc, ContactCalltype_t callType, CodeplugContact_t *contact, uint8_t optionalTS);
int codeplugContactSaveDataForIndex(int index, CodeplugContact_t *contact);
uint32_t codeplugContactGetPackedId(CodeplugContact_t *contact);
int codeplugContactGetFreeIndex(void);
bool codeplugContactGetRXGroup(int index);
void codeplugInitChannelsPerZone(void);
// Необмеженого codeplugGetOpenGD77CustomData() тут БІЛЬШЕ НЕМАЄ (прибрано 2026-09-04).
// Він писав у буфер стільки байт, скільки казав заголовок блока у ФЛЕШІ, тому кодплаг із
// чужим чи пошкодженим блоком трощив стек або сусідню пам'ять. Усі виклики переведено на
// обмежену версію. Якщо злиття з upstream колись поверне виклик старої назви, збірка впаде
// на невідомій функції -- і це навмисно: краще гучна помилка компіляції, ніж тиха діра.
bool codeplugGetOpenGD77CustomDataBounded(CodeplugCustomDataType_t dataType, uint8_t *dataBuf, int maxLen);
bool codeplugSetOpenGD77CustomData(CodeplugCustomDataType_t dataType, uint8_t *dataBuf, int len);

void codeplugAllChannelsInitCache(void);
void codeplugInitCaches(void);

bool codeplugContactsContainsPC(uint32_t pc);
bool codeplugGetGeneralSettings(CodeplugGeneralSettings_t *generalSettingsBuffer);
bool codeplugGetSignallingDTMF(CodeplugSignallingDTMF_t *signallingDTMFBuffer);
bool codeplugGetSignallingDTMFDurations(CodeplugSignallingDTMFDurations_t *signallingDTMFDurationsBuffer);
bool codeplugZoneAddChannelToZoneAndSave(int channelIndex, CodeplugZone_t *zoneBuf);
bool codeplugGetDeviceInfo(CodeplugDeviceInfo_t *deviceInfoBuffer);

/* R96/А5: незаписаний слот швидкої клавіші в EEPROM читається як 0xFFFF. Без цієї перевірки QUICKKEY_TYPE=MENU, QUICKKEY_MENUID=31 (в українській збірці з HAS_GPS це MENU_APRS_HUB),
 * тож SK2+цифра відкривала «APRS», а quickkeyIsEmpty() вважав слот зайнятим (призначити не можна). Лише українська збірка; інакше макрос = 0 і код стоковий. */
#if defined(LANGUAGE_BUILD_UKRAINIAN)
#define QUICKKEY_SLOT_UNWRITTEN(d)   ((d) == 0xFFFF)
#else
#define QUICKKEY_SLOT_UNWRITTEN(d)   (0)
#endif
uint16_t codeplugGetQuickkeyFunctionID(char key);
bool codeplugSetQuickkeyFunctionID(char key, uint16_t functionId);

int codeplugGetRepeaterWakeAttempts(void);
int codeplugGetPasswordPin(int32_t *pinCode);

void codeplugSetTATxForTS(CodeplugChannel_t *channelBuf, uint8_t ts, CodeplugTATxDestination_t taTx);
CodeplugTATxDestination_t codeplugGetTATxForTS(CodeplugChannel_t *channelBuf, uint8_t ts);

void codeplugInitLastUsedChannelInZone(void);
int16_t codeplugGetLastUsedChannelInZone(int zoneNum);
int16_t codeplugGetLastUsedChannelInCurrentZone(void);
int16_t codeplugGetLastUsedChannelNumberInCurrentZone(void);
int16_t codeplugSetLastUsedChannelInZone(int zoneNum, int16_t channelNum);
int16_t codeplugSetLastUsedChannelInCurrentZone(int16_t channelNum);
bool codeplugSaveLastUsedChannelInZone(void);

int codeplugAPRSConfigGetCount(void);
bool codeplugAPRSGetDataForIndex(int index, CodeplugAPRSConfig_t *APRS_Buf);
int codeplugAPRSGetIndexOfName(char *configName);
#if defined(ENABLE_APRS_RX)
/* APRS-unify. Запис слота конфігу APRS за номером 1..8 (адреса та сама, що читає codeplugAPRSGetDataForIndex()). Порожній слот (magicVer == 0) отримує
 * APRS_MAGIC_VERSION; номер count+1 створює слот (кеш кількості оновлюється). EEPROM_Write лише якщо байти відрізняються від наявних. false -- номер поза 1..8
 * чи слот не наступний за останнім (діра зламала б codeplugAPRSInitCache()), чи запис не вдався. *changed (може бути NULL) -- чи були записані байти. */
bool codeplugAPRSSetDataForIndex(int index, const CodeplugAPRSConfig_t *APRS_Buf, bool *changed);
/* APRS-unify. Ім'я рації (позивний) в EEPROM 0x00E0, 8 Б; name -- до 8 символів, дописка 0xFF (як codeplugUtilConvertStringToBuf()). Пише лише якщо
 * байти відрізняються. false -- запис не вдався. */
bool codeplugSetRadioName(const char *name, bool *changed);
#endif

#endif
