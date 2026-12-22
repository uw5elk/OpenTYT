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
#include <stdarg.h>
#include "functions/hotspot.h"
#include "functions/settings.h"
#include "user_interface/uiUtilities.h"
#include "user_interface/menuSystem.h"
#include "usb/usb_com.h"
#if defined(ENABLE_APRS_RX_PROBE) && defined(LANGUAGE_BUILD_UKRAINIAN)
#include "functions/aprs_rx_probe.h"   // R4: опкод 0xB5 -- запис сирих відліків «APRS проби»
#endif
#ifdef ENABLE_AES
#include "crypto/dmr_aes.h"
#endif
#include "functions/ticks.h"
#include "interfaces/wdog.h"
#include "hardware/HR-C6000.h"
#include "functions/sound.h"
#include "hardware/SPI_Flash.h"
#include "io/display.h"   /* displayReadReg (HX8353E self-test, CPS 0x8A) */
#include "user_interface/uiLocalisation.h"
#include "functions/rxPowerSaving.h"
#include "main.h"
#include <interfaces/clockManager.h>
#include "interfaces/settingsStorage.h"
#include "interfaces/gps.h"

//#define DEBUG_POSITION 1


#define GITVERSIONREV GITVERSION

enum CPS_ACCESS_AREA
{
	CPS_ACCESS_FLASH = 1,
	CPS_ACCESS_EEPROM = 2,
	CPS_ACCESS_MCU_ROM = 5,
	CPS_ACCESS_DISPLAY_BUFFER = 6,
	CPS_ACCESS_WAV_BUFFER = 7,
	CPS_COMPRESS_AND_ACCESS_AMBE_BUFFER = 8,
	CPS_ACCESS_RADIO_INFO = 9,
#if ! defined(CPU_MK22FN512VLL12)
	CPS_ACCESS_FLASH_SECURITY_REGISTERS = 10,
#endif
};


#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
#define TASK_LOCK_WRITE()	  do { } while(0)
#define TASK_UNLOCK_WRITE()	  do { } while(0)
#elif defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#define TASK_LOCK_WRITE()	  do { taskENTER_CRITICAL(); } while(0)
#define TASK_UNLOCK_WRITE()	  do { taskEXIT_CRITICAL(); } while(0)
#else
#error configure this platform about tasks locking
#endif


#include "crypto/dmr_aes_hook.h"
#include "functions/dmr_data.h"
#include "functions/dmr_sms.h"
#include "functions/sms_flash_store.h"   // R108: SMS_STORE_FLASH -- дозапис сховища перед перезавантаженням з CPS
#include "functions/aprs_msg_store.h"   // R108: APRS_MSG1_UI -- дозапис списку «Повідом. APRS» перед перезавантаженням з CPS
#include "functions/dmr_rctl_cap.h"
#include "functions/dmr_rctl_tx.h"   // dmrRctlStockRxDiag/Reset (лічильники прийому стокових команд)
#include "functions/dmr_rctl_cfg.h"  // dmrRctlSetInhibited (кабельне зняття блокування -- recovery)
#if defined(ENABLE_WAKE_DIAG)
#include "functions/wake_diag.h"   // R58: журнал пробудження (USB 0xB7)
#endif
#if defined(SFR_BENCH)
#include "functions/sfr_test.h"    // SFR-TEST: стендовий тест передачі у вільному слоті (USB 0xB8)
#endif
static void handleCPSRequest(void);
#if defined(APRS_MSG1_UI) || defined(SMS_STORE_FLASH)
static void cpsFlushDeferredStores(void);   // R108-FLUSHFIX
#endif

volatile int com_request = 0;
volatile uint8_t com_requestbuffer[COM_REQUESTBUFFER_SIZE];
volatile uint8_t usbComSendBuf[COM_BUFFER_SIZE];

static int sector = -1;
volatile int comRecvMMDVMIndexIn = 0;
volatile int comRecvMMDVMIndexOut = 0;
volatile int comRecvMMDVMFrameCount = 0;
static bool flashingDMRIDs = false;
static bool channelsRewritten = false;
static bool luczRewritten = false;
#if defined(HAS_GPS)
static gpsMode_t previousGPSState = GPS_NOT_DETECTED;
#endif

bool isCompressingAMBE = false;

volatile static bool hasToReply = false;
volatile static uint32_t replyLength = 0;

volatile bool usbIsResetting = false;


/*
static void hexDump2(uint8_t *ptr, int len,char *msg)
{
	char buf[8];
    msg[0] = 0;
    for (int i = 0; i < len; i++)
    {
		sprintf(buf,"%02x",*ptr);
		strcat(msg,buf);
	    ptr++;
    }
}*/

static bool addressInSegment(uint32_t address, uint32_t length, uint32_t segmentStart, uint32_t segmentSize)
{
	return ((address >= segmentStart) && ((address + length) <= (segmentStart + segmentSize)));
}

void tick_com_request(void)
{
	switch (settingsUsbMode)
	{
		case USB_MODE_CPS:
			if (com_request == 1)
			{
				TASK_LOCK_WRITE();
				handleCPSRequest();
				com_request = 0;
				if (hasToReply)
				{
					CDC_Transmit_FS((uint8_t *) usbComSendBuf, replyLength);
					hasToReply = false;
					replyLength = 0;
				}
				TASK_UNLOCK_WRITE();
			}
			break;

		case USB_MODE_HOTSPOT:
			// That will happen once when MMDVMHost send the first frame
			// out of the Hotspot mode.
			if (com_request == 1)
			{
				com_request = 0;

				if ((nonVolatileSettings.hotspotType != HOTSPOT_TYPE_OFF) &&
						((comRecvMMDVMFrameCount >= 1) && (com_requestbuffer[1] == MMDVM_FRAME_START)) &&
						(uiDataGlobal.dmrDisabled == false)) // DMR (digital) is disabled.
				{

					if (menuSystemGetCurrentMenuNumber() != UI_HOTSPOT_MODE)
					{
						menuSystemPushNewMenu(UI_HOTSPOT_MODE);
					}
				}
			}
			break;
	}
}

static void cpsHandleReadCommand(void)
{
	uint32_t address = (com_requestbuffer[2] << 24) + (com_requestbuffer[3] << 16) + (com_requestbuffer[4] << 8) + (com_requestbuffer[5] << 0);
	uint32_t length = (com_requestbuffer[6] << 8) + (com_requestbuffer[7] << 0);
	bool result = false;

	if (length > (COM_REQUESTBUFFER_SIZE - 3))
	{
		length = (COM_REQUESTBUFFER_SIZE - 3);
	}

	switch(com_requestbuffer[1])
	{
		case CPS_ACCESS_FLASH:
		{
			// Calibration register, returns local copy
			if (addressInSegment(address, length, 0x10000, 0x200))
			{
				uint8_t *p = calibrationGetLocalDataPointer();
				memcpy((uint8_t *)&usbComSendBuf[3], (p + (address - 0x10000)), length);
				result = true;
			}
			else
			{
				TASK_UNLOCK_WRITE();
				result = SPI_Flash_read(address, (uint8_t *)&usbComSendBuf[3], length);
				uint32_t end = address + length - 1;
				const uint32_t VFOs_END = CODEPLUG_ADDR_VFO_A_CHANNEL + (sizeof(CodeplugChannel_t) * 2);

				// if CPS is writing the second part of the EEPROM (emulated in Flash) then the VFO's are being updated.
				if ((address <= CODEPLUG_ADDR_VFO_A_CHANNEL) && (end  >= VFOs_END))
				{
					uint32_t offset = CODEPLUG_ADDR_VFO_A_CHANNEL - address;

					CodeplugChannel_t * destPtr = (CodeplugChannel_t *)&usbComSendBuf[3 + offset];

					memcpy((uint8_t *)destPtr, (uint8_t *)&settingsVFOChannel[0], CODEPLUG_CHANNEL_DATA_STRUCT_SIZE);
					codeplugConvertChannelInternalToCodeplug(destPtr, destPtr);

					destPtr = (CodeplugChannel_t *)&usbComSendBuf[3 + offset + CODEPLUG_CHANNEL_DATA_STRUCT_SIZE];

					memcpy((uint8_t *)destPtr, (uint8_t *)&settingsVFOChannel[1], CODEPLUG_CHANNEL_DATA_STRUCT_SIZE);
					codeplugConvertChannelInternalToCodeplug(destPtr, destPtr);
				}

				TASK_LOCK_WRITE();
			}
			}
			break;

		case CPS_ACCESS_EEPROM:
			TASK_UNLOCK_WRITE();
			result = EEPROM_Read(address, (uint8_t *)&usbComSendBuf[3], length);
			TASK_LOCK_WRITE();
			break;

		case CPS_ACCESS_MCU_ROM:
			// Base address of MCU ROM on the STM32 is 0x8000000 not 0x00000000
			memcpy((uint8_t *)&usbComSendBuf[3], (uint8_t *)address + 0x8000000, length);
			result = true;
			break;

		case CPS_ACCESS_DISPLAY_BUFFER:
			rxPowerSavingSetState(ECOPHASE_POWERSAVE_INACTIVE); // Avoiding going into a state that USB doesn't work.
#if defined(PLATFORM_VARIANT_DM1701)
			if (address < (DISPLAY_Y_OFFSET * DISPLAY_SIZE_X * 2))
			{
				memset((uint8_t *)&usbComSendBuf[3], 0xFF, length);// send white for blank area
			}
			else
			{
				memcpy((uint8_t *)&usbComSendBuf[3], (uint8_t *)displayGetPrimaryScreenBuffer() + address - (DISPLAY_Y_OFFSET * DISPLAY_SIZE_X * 2), length);
			}
#else
			memcpy((uint8_t *)&usbComSendBuf[3], (uint8_t *)displayGetPrimaryScreenBuffer() + address, length);
#endif
			result = true;
			break;

		case CPS_ACCESS_WAV_BUFFER:
			memcpy((uint8_t *)&usbComSendBuf[3], (uint8_t *)&audioAndHotspotDataBuffer.rawBuffer[address], length);
			result = true;
			break;

		case CPS_COMPRESS_AND_ACCESS_AMBE_BUFFER:// read from ambe audio buffer
			{
				uint8_t ambeBuf[32];// ambe data is up to 27 bytes long, but the normal transfer length for the CPS is 32, so make the buffer big enough for that transfer size
				memset(ambeBuf, 0, 32);// Clear the ambe output buffer
				codecEncode((uint8_t *)ambeBuf, 3);
				memcpy((uint8_t *)&usbComSendBuf[3], ambeBuf, length);// The ambe data is only 27 bytes long but the normal CPS request size is 32
				memset((uint8_t *)&audioAndHotspotDataBuffer.rawBuffer[0], 0x00, 960);// clear the input wave buffer, in case the next transfer is not a complete AMBE frame. 960 bytes compresses to 27 bytes of AMBE
				result = true;
			}
			break;

		case CPS_ACCESS_RADIO_INFO:
			{
				struct __attribute__((__packed__))
				{
					uint32_t structVersion;
					uint32_t radioType;
					char gitRevision[16];
					char buildDateTime[16];
					uint32_t flashId;
					uint16_t features;
				} radioInfo;

				radioInfo.structVersion = 0x03;
#if defined(PLATFORM_GD77)
				radioInfo.radioType = 0;
#elif defined(PLATFORM_GD77S)
				radioInfo.radioType = 1;
#elif defined(PLATFORM_DM1801)
				radioInfo.radioType = 2;
#elif defined(PLATFORM_RD5R)
				radioInfo.radioType = 3;
#elif defined(PLATFORM_DM1801A)
				radioInfo.radioType = 4;
#elif defined(PLATFORM_MD9600)
				radioInfo.radioType = 5;
#elif defined(PLATFORM_MDUV380)
				radioInfo.radioType = 6;
#elif defined(PLATFORM_MD380)
				radioInfo.radioType = 7;
#elif defined(PLATFORM_RT84_DM1701) // because of BGR565 / RGB656 colour formats
				radioInfo.radioType = ((DISPLAYLCD_TYPE_IS_RGB(displayLCD_Type) != 0) ? 10 : 8);
#elif defined(PLATFORM_MD2017)
				radioInfo.radioType = 9;
#endif
				// 10 is reserved for DM1701 with RGB panel

				snprintf(radioInfo.gitRevision, sizeof(radioInfo.gitRevision), "%s", XSTRINGIFY(GITVERSIONREV));
				snprintf(radioInfo.buildDateTime, sizeof(radioInfo.buildDateTime), "%04d%02d%02d%02d%02d%02d", BUILD_YEAR, BUILD_MONTH, BUILD_DAY, BUILD_HOUR, BUILD_MIN, BUILD_SEC);
				radioInfo.flashId = flashChipPartNumber;
				// Features bitfield (16 bits)
				radioInfo.features = (settingsIsOptionBitSet(BIT_INVERSE_VIDEO) ? 1 : 0);
				radioInfo.features |= (((dmrIDDatabaseMemoryLocation2 == VOICE_PROMPTS_FLASH_HEADER_ADDRESS) ? 1 : 0) << 1);
				radioInfo.features |= ((voicePromptDataIsLoaded ? 1 : 0) << 2);

				length = sizeof(radioInfo);
				memcpy((uint8_t *)&usbComSendBuf[3], &radioInfo, length);
				result = true;
			}
			break;

#if ! defined(CPU_MK22FN512VLL12)
		case CPS_ACCESS_FLASH_SECURITY_REGISTERS:
			TASK_UNLOCK_WRITE();
			result = SPI_Flash_readSecurityRegisters(address, (uint8_t *)&usbComSendBuf[3], length);
			TASK_LOCK_WRITE();
			break;
#endif
	}

	hasToReply = true;
	if (result)
	{
		usbComSendBuf[0] = com_requestbuffer[0];
		usbComSendBuf[1] = (length >> 8) & 0xFF;
		usbComSendBuf[2] = (length >> 0) & 0xFF;
		replyLength = length + 3;
	}
	else
	{
		usbComSendBuf[0] = '-';
		replyLength = 1;
	}
}

static void cpsHandleWriteCommand(void)
{
	bool ok = false;

	switch(com_requestbuffer[1])
	{
		case 1: // Flash Prepare Sector
			if (sector == -1)
			{
				sector = (com_requestbuffer[2] << 16) + (com_requestbuffer[3] << 8) + (com_requestbuffer[4] << 0);

				if ((sector * 4096) == 0x10000) // Local calibration
				{
					ok = true;
					break;
				}
				else if ((sector * 4096) == 0x30000) // start address of DMRIDs DB
				{
					flashingDMRIDs = true;
				}

				TASK_UNLOCK_WRITE();
				ok = SPI_Flash_read(sector * 4096, SPI_Flash_sectorbuffer, 4096);
				TASK_LOCK_WRITE();
			}
			break;

		case 2: // Flash Send Data
			if (sector >= 0)
			{
				uint32_t address = (com_requestbuffer[2] << 24) + (com_requestbuffer[3] << 16) + (com_requestbuffer[4] << 8) + (com_requestbuffer[5] << 0);
				uint32_t length = (com_requestbuffer[6] << 8) + (com_requestbuffer[7] << 0);
				bool calibrationWriting = false;

#if defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				if ((calibrationWriting == false) && addressInSegment(address, length, 0x10000, 0x200)) // Local calibration
				{
					calibrationWriting = true;
				}
				// Channel is going to be rewritten, will need to reset current zone/etc...
				else if ((channelsRewritten == false) && addressInSegment(address, length, CODEPLUG_ADDR_CHANNEL_HEADER_EEPROM, 0x1C10 /*128 first channels*/))
				{
					channelsRewritten = true;
				}
				else if ((luczRewritten == false) && addressInSegment(address, length, CODEPLUG_ADDR_LUCZ, (4 + CODEPLUG_ALL_ZONES_MAX + 1)))
				{
					luczRewritten = true;
				}
				else
#endif
#if !defined(PLATFORM_GD77S)
				// Temporary hack to automatically set Prompt to Level 1
				// A better solution will be added to the CPS and firmware at a later date.
				if ((address == VOICE_PROMPTS_FLASH_HEADER_ADDRESS) || (address == VOICE_PROMPTS_FLASH_OLD_HEADER_ADDRESS))
				{
					if (voicePromptsCheckMagicAndVersion((uint32_t *)&com_requestbuffer[8]))
					{
						nonVolatileSettings.audioPromptMode = AUDIO_PROMPT_MODE_VOICE_LEVEL_1;
					}
				}
#endif

				if (length > (COM_REQUESTBUFFER_SIZE - 8))
				{
					length = (COM_REQUESTBUFFER_SIZE - 8);
				}

#if defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
				// Temporary hack to prevent the QuickKeys getting overwritten by the codeplug
				const int QUICKKEYS_BLOCK_END = (CODEPLUG_ADDR_QUICKKEYS + (CODEPLUG_QUICKKEYS_SIZE * sizeof(uint16_t)) - 1);
				int end = (address + length) - 1;

				if (((address >= CODEPLUG_ADDR_QUICKKEYS) && (address <= QUICKKEYS_BLOCK_END))
						|| ((end >= CODEPLUG_ADDR_QUICKKEYS) && (end <= QUICKKEYS_BLOCK_END))
						|| ((address < CODEPLUG_ADDR_QUICKKEYS) && (end > QUICKKEYS_BLOCK_END)))
				{
					if (address < CODEPLUG_ADDR_QUICKKEYS)
					{
						for (int i = 0; i < (CODEPLUG_ADDR_QUICKKEYS - address); i++)
						{
							if (sector == (address + i) / 4096)
							{
								SPI_Flash_sectorbuffer[(address + i) % 4096] = com_requestbuffer[i + 8];
							}
						}

						if ((end > QUICKKEYS_BLOCK_END))
						{
							for (int i = 0; i <  (end - QUICKKEYS_BLOCK_END); i++)
							{
								if (sector == ((QUICKKEYS_BLOCK_END + 1) + i) / 4096)
								{
									SPI_Flash_sectorbuffer[((QUICKKEYS_BLOCK_END + 1) + i) % 4096] = com_requestbuffer[i + 8 + ((QUICKKEYS_BLOCK_END + 1) - address)];
								}
							}
						}

					}
					else
					{
						if ((address <= QUICKKEYS_BLOCK_END) && (end > QUICKKEYS_BLOCK_END))
						{
							for (int i = 0; i < (end - QUICKKEYS_BLOCK_END); i++)
							{
								if (sector == ((QUICKKEYS_BLOCK_END + 1) + i) / 4096)
								{
									SPI_Flash_sectorbuffer[((QUICKKEYS_BLOCK_END + 1) + i) % 4096] = com_requestbuffer[i + 8 + ((QUICKKEYS_BLOCK_END + 1) - address)];
								}
							}
						}
					}
				}
				else
#endif
				{
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
					if (calibrationWriting)
					{
						uint8_t *p = calibrationGetLocalDataPointer();

						memcpy((p + (address - 0x10000)), (uint8_t *)&com_requestbuffer[8], length);
						sector = -2; // special case in Flash Write;
						ok = true;
						break;
					}
#endif

					for (int i = 0; i < length; i++)
					{
						if (sector == (address + i) / 4096)
						{
							SPI_Flash_sectorbuffer[(address + i) % 4096] = com_requestbuffer[i + 8];
						}
					}
				}

				ok = true;
			}
			break;

		case 3: // Flash Write
			if (sector >= 0)
			{
				TASK_UNLOCK_WRITE();
				ok = SPI_Flash_eraseSector(sector * 4096);
				TASK_LOCK_WRITE();
				if (ok)
				{
					for (int i = 0; i < 16; i++)
					{
						TASK_UNLOCK_WRITE();
						ok = SPI_Flash_writePage(sector * 4096 + i * 256, SPI_Flash_sectorbuffer + i * 256);
						TASK_LOCK_WRITE();
						if (!ok)
						{
							break;
						}
					}
				}
				sector = -1;
			}
			else if (sector == -2)
			{
				TASK_UNLOCK_WRITE();
				calibrationSaveLocal();
				TASK_LOCK_WRITE();
				ok = true;
				sector = -1;
			}
			break;

		case 4: // EEPROM
			{
#if defined(PLATFORM_GD77) || defined(PLATFORM_GD77S) || defined(PLATFORM_DM1801) || defined(PLATFORM_DM1801A) || defined(PLATFORM_RD5R)
				uint32_t address = (com_requestbuffer[2] << 24) + (com_requestbuffer[3] << 16) + (com_requestbuffer[4] << 8) + (com_requestbuffer[5] << 0);
				uint32_t length = (com_requestbuffer[6] << 8) + (com_requestbuffer[7] << 0);

				// Channel is going to be rewritten, will need to reset current zone/etc...
				if ((channelsRewritten == false) && addressInSegment(address, length, CODEPLUG_ADDR_CHANNEL_HEADER_EEPROM, 0x1C10 /*128 first channels*/))
				{
					channelsRewritten = true;
				}
				else if ((luczRewritten == false) && addressInSegment(address, length, CODEPLUG_ADDR_LUCZ, (4 + CODEPLUG_ALL_ZONES_MAX + 1)))
				{
					luczRewritten = true;
				}

				if (length > (COM_REQUESTBUFFER_SIZE - 8))
				{
					length = (COM_REQUESTBUFFER_SIZE - 8);
				}

				// Temporary hack to prevent the QuickKeys getting overwritten by the codeplug
				const int QUICKKEYS_BLOCK_END = (CODEPLUG_ADDR_QUICKKEYS + (CODEPLUG_QUICKKEYS_SIZE * sizeof(uint16_t)) - 1);
				int end = (address + length) - 1;

				if (((address >= CODEPLUG_ADDR_QUICKKEYS) && (address <= QUICKKEYS_BLOCK_END))
						|| ((end >= CODEPLUG_ADDR_QUICKKEYS) && (end <= QUICKKEYS_BLOCK_END))
						|| ((address < CODEPLUG_ADDR_QUICKKEYS) && (end > QUICKKEYS_BLOCK_END)))
				{
					if (address < CODEPLUG_ADDR_QUICKKEYS)
					{
						TASK_UNLOCK_WRITE();
						ok = EEPROM_Write(address, (uint8_t*)com_requestbuffer + 8, (CODEPLUG_ADDR_QUICKKEYS - address));
						TASK_LOCK_WRITE();

						if (ok && (end > QUICKKEYS_BLOCK_END))
						{
							TASK_UNLOCK_WRITE();
							ok = EEPROM_Write((QUICKKEYS_BLOCK_END + 1), (uint8_t *)com_requestbuffer + 8 + ((QUICKKEYS_BLOCK_END + 1) - address),  (end - QUICKKEYS_BLOCK_END));
							TASK_LOCK_WRITE();
						}

					}
					else
					{
						if ((address <= QUICKKEYS_BLOCK_END) && (end > QUICKKEYS_BLOCK_END))
						{
							TASK_UNLOCK_WRITE();
							ok = EEPROM_Write((QUICKKEYS_BLOCK_END + 1), (uint8_t *)com_requestbuffer + 8 + ((QUICKKEYS_BLOCK_END + 1) - address), (end - QUICKKEYS_BLOCK_END));
							TASK_LOCK_WRITE();
						}
						else
						{
							ok = true;
						}
					}
					//	SEGGER_RTT_printf(0, "0x%06x\t0x%06x\n",address,end);
				}
				else
				{
					TASK_UNLOCK_WRITE();
					ok = EEPROM_Write(address, (uint8_t *)com_requestbuffer + 8, length);
					TASK_LOCK_WRITE();
				}
#else
				ok = true;
#endif
			}
			break;

		case CPS_ACCESS_WAV_BUFFER:// write to raw audio buffer
			{
				uint32_t address = (com_requestbuffer[2] << 24) + (com_requestbuffer[3] << 16) + (com_requestbuffer[4] << 8) + (com_requestbuffer[5] << 0);
				uint32_t length = (com_requestbuffer[6] << 8) + (com_requestbuffer[7] << 0);

				wavbuffer_count = (address + length) / WAV_BUFFER_SIZE;
				memcpy((uint8_t *)&audioAndHotspotDataBuffer.rawBuffer[address], (uint8_t *)&com_requestbuffer[8], length);
				ok = true;
			}
			break;

		case CPS_ACCESS_RADIO_INFO:
			break;
	}

	hasToReply = true;
	if (ok)
	{
		usbComSendBuf[0] = com_requestbuffer[0];
		usbComSendBuf[1] = com_requestbuffer[1];
		replyLength = 2;
	}
	else
	{
		sector = -1;
		usbComSendBuf[0] = '-';
		replyLength = 1;
	}
}
#ifdef USB_DEBUG_COMMANDS
static void cpsHandleDebugCommand(void)
{
	const pins[5] = { GPIO_PIN_11, GPIO_PIN_12, GPIO_PIN_13, GPIO_PIN_14, GPIO_PIN_15};
	int command = com_requestbuffer[1];
	switch(command)
	{
		case 'W':
			HAL_GPIO_WritePin(GPIOE, GPIO_PIN_11,com_requestbuffer[2]=='1'?GPIO_PIN_SET:GPIO_PIN_RESET);
			HAL_GPIO_WritePin(GPIOE, GPIO_PIN_12,com_requestbuffer[3]=='1'?GPIO_PIN_SET:GPIO_PIN_RESET);
			HAL_GPIO_WritePin(GPIOE, GPIO_PIN_13,com_requestbuffer[4]=='1'?GPIO_PIN_SET:GPIO_PIN_RESET);
			HAL_GPIO_WritePin(GPIOE, GPIO_PIN_14,com_requestbuffer[5]=='1'?GPIO_PIN_SET:GPIO_PIN_RESET);
			HAL_GPIO_WritePin(GPIOE, GPIO_PIN_15,com_requestbuffer[6]=='1'?GPIO_PIN_SET:GPIO_PIN_RESET);

			memcpy(usbComSendBuf," OK\n\0",5);
			hasToReply = true;
			replyLength = strlen(usbComSendBuf);
			break;
		case 'R':
			for(int i=0;i<5;i++)
			{
				usbComSendBuf[i]= (HAL_GPIO_ReadPin(GPIOE, pins[i])==GPIO_PIN_SET)?'1':'0';
			}
			usbComSendBuf[5] = '\n';
			usbComSendBuf[6] = 0;
			hasToReply = true;
			replyLength = strlen(usbComSendBuf);
			break;
	}
}
#endif

#if defined(HAS_GPS)
static void cpsStopGPSNMEA(void)
{
	if (SETTINGS_GPS_MODE_GET(nonVolatileSettings) >= GPS_MODE_ON_NMEA)
	{
#if defined(LOG_GPS_DATA)
		TASK_UNLOCK_WRITE();
		gpsLoggingStop();
		TASK_LOCK_WRITE();
#endif
		previousGPSState = SETTINGS_GPS_MODE_GET(nonVolatileSettings);
		nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, GPS_MODE_ON);
	}
}
#endif

static void cpsHandleCommand(void)
{
	int command = com_requestbuffer[1];
	switch(command)
	{
#ifdef ENABLE_AES
		case 0x80: // SUB set AES key: [2]=keyId, [3..34]=32-byte key (persistent flash store)
			// dmrAesStoreKey writes flash (SPI_Flash_write -> osDelay), which must NOT run inside
			// the CPS TASK_LOCK_WRITE critical section. Bracket with unlock/lock like the 'X' write.
			TASK_UNLOCK_WRITE();
			dmrAesStoreKey(com_requestbuffer[2], (uint8_t *)&com_requestbuffer[3]);
			TASK_LOCK_WRITE();
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			break;
		case 0x81: // SUB select TX key: [2]=keyId (0 = encrypted TX off) (persistent flash store)
			TASK_UNLOCK_WRITE();
			dmrAesSetTxKeyId(com_requestbuffer[2]);
			TASK_LOCK_WRITE();
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			break;
#if !defined(USB_DIAG_OFF)
		// R107-CPSUSB (В4): діагностичні команди 0x86/0x8A/0x8B/0x92 -- не в користувацькій збірці (Makefile ENABLE_USB_DIAG=0 ->
		// -DUSB_DIAG_OFF). Без них ці коди отримують звичайну відповідь '-' (default нижче), як будь-яка невідома команда.
		case 0x86: // SUB load AES key into RAM only (bench): [2]=keyId, [3..34]=32-byte key
			dmrAesSetKeyRam(com_requestbuffer[2], (uint8_t *)&com_requestbuffer[3]);
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			break;
		case 0x8A: // DIAG: read HX8353E display register [2]=cmd [3]=count [4]=pullUp -> [cmd, count, bytes...]
			{          // display self-test: probes whether the LCD controller responds
				int cnt = com_requestbuffer[3];
				uint8_t regbuf[40];
				if (cnt < 0) { cnt = 0; }
				if (cnt > (int)sizeof(regbuf)) { cnt = sizeof(regbuf); }
				displayReadReg(com_requestbuffer[2], regbuf, cnt, com_requestbuffer[4]);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)cnt;
				if (cnt > 0) { memcpy((uint8_t *)&usbComSendBuf[2], regbuf, cnt); }
				hasToReply = true;
				replyLength = 2 + cnt;
				return;   // bypass the trailing generic '-' reply (it overwrites usbComSendBuf)
			}
		case 0x8B: // DIAG: re-run display init to WAKE the panel. [2]=lcdType (0=keep, 2/3=run the
			{      // booster/power-control init path). reply [cmd, lcdType, rddpm_before(2), rddpm_after(2)]
				uint8_t before[2] = {0}, after[2] = {0};
				uint8_t t = com_requestbuffer[2];
				displayReadReg(0x0A, before, 2, 0);               /* RDDPM = power mode */
				if ((t == 2) || (t == 3)) { displayLCD_Type = t; } /* type 2/3 => booster init runs */
				displayInit(false, true);                         // RST, (booster if 2/3), SLPOUT, DISPON
				displayReadReg(0x0A, after, 2, 0);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = displayLCD_Type;
				usbComSendBuf[2] = before[0]; usbComSendBuf[3] = before[1];
				usbComSendBuf[4] = after[0];  usbComSendBuf[5] = after[1];
				hasToReply = true;
				replyLength = 6;
				return;   // bypass the trailing generic '-' reply
			}
		case 0x92: // DIAG: decrypt data-SMS [2]=keyId [3]=ctLen [4..]=ct -> [cmd, textLen|0xFF, text...]
			{
				int ctlen = com_requestbuffer[3];
				char txt[145];   /* DMR_SMS_TEXT_MAX(144) + NUL (macro not visible in AES-only builds) */
				int tn = dmr_aes_sms_decrypt(com_requestbuffer[2], (uint8_t *)&com_requestbuffer[4], ctlen, txt, sizeof txt);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (tn < 0) ? 0xFF : (uint8_t)tn;
				if (tn > 0) { memcpy((uint8_t *)&usbComSendBuf[2], txt, tn); }
				hasToReply = true;
				replyLength = 2 + ((tn > 0) ? tn : 0);
			}
			break;
#endif // !USB_DIAG_OFF
		case 0x82: // SUB set per-channel AES key: [2..3]=channel index (LE, 1-based), [4]=encrypt
			{          // encrypt: 0=inherit global TX key, 1..15=AES key slot, 0xFF=force clear
				int chIdx = com_requestbuffer[2] | (com_requestbuffer[3] << 8);
				if ((chIdx >= 1) && (chIdx <= CODEPLUG_CHANNELS_MAX))
				{
					CodeplugChannel_t ch;
					// handleCPSRequest() runs inside TASK_LOCK_WRITE() (taskENTER_CRITICAL,
					// interrupts off); the codeplug EEPROM/flash access needs interrupts ON
					// (I2C/SPI timing), so bracket it like every other write in this file.
					// Omitting this corrupts the EEPROM page (a single channel write took out
					// channels 1..8 because EEPROM_Write ran with interrupts disabled).
					TASK_UNLOCK_WRITE();
					codeplugChannelGetDataForIndex(chIdx, &ch);
					// Через хелпер, а не напряму в encrypt: на каналі з власним DMR ID
					// запис у той байт зіпсував би сам ID (див. codeplug.h).
					codeplugChannelSetAesKeySlot(&ch, com_requestbuffer[4]);
					codeplugChannelSaveDataForIndex(chIdx, &ch);
					TASK_LOCK_WRITE();
				}
				usbComSendBuf[0] = com_requestbuffer[0];
				hasToReply = true;
				replyLength = 1;
			}
			break;
		case 0x83: // SUB get per-channel AES key: [2..3]=channel index (LE) -> [cmd, encrypt, flags]
			{          // flags bit0 = optional-DMRID flag set (encrypt byte holds the DMR ID, not a key)
				int chIdx = com_requestbuffer[2] | (com_requestbuffer[3] << 8);
				uint8_t enc = 0, fl = 0;
				if ((chIdx >= 1) && (chIdx <= CODEPLUG_CHANNELS_MAX))
				{
					CodeplugChannel_t ch;
					TASK_UNLOCK_WRITE();   // codeplug read needs interrupts ON (see 0x82)
					codeplugChannelGetDataForIndex(chIdx, &ch);
					TASK_LOCK_WRITE();
					// Ефективний слот ключа, а не голий байт encrypt: на каналі з власним
					// DMR ID він лежить в іншому місці (див. codeplug.h).
					enc = codeplugChannelGetAesKeySlot(&ch);
					fl = (codeplugChannelGetFlag(&ch, CHANNEL_FLAG_OPTIONAL_DMRID) != 0) ? 0x01 : 0x00;
				}
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = enc;
				usbComSendBuf[2] = fl;
				hasToReply = true;
				replyLength = 3;
				return; // bypass the trailing generic '-' reply (it overwrites usbComSendBuf)
			}
#ifdef DMR_AES_DIAG_RX
		case 0x84: // DIAGNOSTIC: dump the AES-RX event ring -> [cmd, len_hi, len_lo, data...]
			{
				int n = dmrAesGetRxDiag((uint8_t *)&usbComSendBuf[3], COM_BUFFER_SIZE - 3);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (n >> 8) & 0xFF;
				usbComSendBuf[2] = n & 0xFF;
				hasToReply = true;
				replyLength = n + 3;
				return; // bypass the trailing generic '-' reply (it overwrites usbComSendBuf)
			}
		case 0x85: // DIAGNOSTIC: clear/arm the AES-RX event ring
			dmrAesResetRxDiag();
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			return;
		case 0x88: // DIAGNOSTIC: arm a one-superframe raw-burst capture
			dmrAesDiagCapArm();
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			return;
		case 0x89: // DIAGNOSTIC: dump the captured raw bursts -> [cmd, len_hi, len_lo, data...]
			{
				int n = dmrAesGetCapData((uint8_t *)&usbComSendBuf[3], COM_BUFFER_SIZE - 3);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (n >> 8) & 0xFF;
				usbComSendBuf[2] = n & 0xFF;
				hasToReply = true;
				replyLength = n + 3;
				return;
			}
		case 0x87: // DIAGNOSTIC (AES-fix6): дамп лічильників і кілець PI-burst-ів -> [cmd, len_hi, len_lo, data...]
			{
				int n = dmrAesGetPiDiag((uint8_t *)&usbComSendBuf[3], COM_BUFFER_SIZE - 3);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (n >> 8) & 0xFF;
				usbComSendBuf[2] = n & 0xFF;
				hasToReply = true;
				replyLength = n + 3;
				return;
			}
		case 0xB6: // DIAGNOSTIC (AES-fix6): режим G2 (0 вимкнено, 1 PI-гілка, 2 + dataType 0 з невалідним CRC), [2]=режим
			dmrAesDiagPiSetMode((uint8_t)com_requestbuffer[2]);
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			return;
#endif
#endif
#if defined(ENABLE_DMR_DATA)
		case 0x90: // SUB reboot into the STM32 ROM DFU bootloader (button-free USB flashing)
			dmrDataTriggerReboot();   // deferred ~500 ms so this ACK is sent first
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			break;
#if !defined(USB_DIAG_OFF)
		case 0x91: // SUB queue + key a DMR data call: [2]=burst count, [3..]=count x (1 type byte + DMR_DATA_BURST_LEN=18 payload; R21: було 12)
			dmrDataTxLoad((const uint8_t *)&com_requestbuffer[3], com_requestbuffer[2]);
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			break;
#endif // !USB_DIAG_OFF (0x91)
#if defined(ENABLE_AES)
#if defined(ENABLE_SMS_DIAG)
		// cleanup1 (2026-10-05): SMS-діагностика по USB (tools/sms_diag.py) -- 0x93/0xB3/0xB2/0x94/
		// 0x95/0x97 -- лише з ENABLE_SMS_DIAG. Без нього ці коди отримують звичайну відповідь '-'.
		case 0x93: // DIAGNOSTIC: dump the SMS RX diag counters -> [cmd, len_hi, len_lo, 7x uint32 LE +
			   //  txActive byte]. Counters: d=all data bursts, hOk,hBad,bOk,bBad,pdu,msg.
			{
				uint32_t d[7];
				int n = 0;
				dmrSmsRxDiag(d);
				for (int i = 0; i < 7; i++)
				{
					usbComSendBuf[3 + n++] = (uint8_t)(d[i]);
					usbComSendBuf[3 + n++] = (uint8_t)(d[i] >> 8);
					usbComSendBuf[3 + n++] = (uint8_t)(d[i] >> 16);
					usbComSendBuf[3 + n++] = (uint8_t)(d[i] >> 24);
				}
				usbComSendBuf[3 + n++] = (uint8_t)(dmrDataTxActive() ? 1 : 0);
				// Гістограма типів (16x uint32 LE) -- дописано в кінець, старі парсери
				// читають перші 7+1 і не ламаються. Показує, яким типом іде навантаження.
				{
					uint32_t t[16];
					dmrSmsRxDiagTypes(t);
					for (int i = 0; i < 16; i++)
					{
						usbComSendBuf[3 + n++] = (uint8_t)(t[i]);
						usbComSendBuf[3 + n++] = (uint8_t)(t[i] >> 8);
						usbComSendBuf[3 + n++] = (uint8_t)(t[i] >> 16);
						usbComSendBuf[3 + n++] = (uint8_t)(t[i] >> 24);
					}
				}
				// Діагностика квитанції (8x uint32 LE) -- теж у хвіст, старі парсери цілі.
				{
					uint32_t a[13];
					dmrSmsAckDiag(a);
					for (int i = 0; i < 13; i++)
					{
						usbComSendBuf[3 + n++] = (uint8_t)(a[i]);
						usbComSendBuf[3 + n++] = (uint8_t)(a[i] >> 8);
						usbComSendBuf[3 + n++] = (uint8_t)(a[i] >> 16);
						usbComSendBuf[3 + n++] = (uint8_t)(a[i] >> 24);
					}
				}
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)((n >> 8) & 0xFF);
				usbComSendBuf[2] = (uint8_t)(n & 0xFF);
				hasToReply = true;
				replyLength = n + 3;
				return; // bypass the trailing generic '-' reply
			}
		case 0xB3: // DIAGNOSTIC: дамп сирих блоків навантаження (зі службовими DBSN+CRC9)
			{
				int n = dmrSmsRxRawBlocks(&usbComSendBuf[3], 200);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)((n >> 8) & 0xFF);
				usbComSendBuf[2] = (uint8_t)(n & 0xFF);
				hasToReply = true;
				replyLength = n + 3;
				return;
			}

		case 0xB2: // DIAGNOSTIC: підбір подачі SMS-квитанції [repeats, delay_lo, delay_hi]
			dmrSmsAckSetTuning(com_requestbuffer[2],
					(uint16_t)(com_requestbuffer[3] | (com_requestbuffer[4] << 8)),
					com_requestbuffer[5]);
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			break;

		case 0x94: // DIAGNOSTIC: zero the SMS RX diag counters (clean test runs)
			dmrSmsRxDiagReset();
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			break;
		case 0x95: // DIAGNOSTIC: dump the last reassembled (encrypted) SMS PDU + metadata
			{
				int n = dmrSmsRxLastPdu((uint8_t *)&usbComSendBuf[3], COM_BUFFER_SIZE - 3);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)((n >> 8) & 0xFF);
				usbComSendBuf[2] = (uint8_t)(n & 0xFF);
				hasToReply = true;
				replyLength = n + 3;
				return; // bypass the trailing generic '-' reply
			}
		case 0x97: // DIAGNOSTIC: invoke the REAL menu SMS path (dmrSmsSend) from the host, to
			   // A/B bug #3 without button pushing. [2]=flags (bit0: skip the store_add
			   // Sent-folder flash write), [3..6]=dst (LE), [7]=group, [8..]=NUL text
			   // (single USB packet -> text <= ~54 chars). Reply: [cmd, int8 result].
			{
				uint32_t dst = (uint32_t)com_requestbuffer[3] | ((uint32_t)com_requestbuffer[4] << 8) |
				               ((uint32_t)com_requestbuffer[5] << 16) | ((uint32_t)com_requestbuffer[6] << 24);
				com_requestbuffer[COM_REQUESTBUFFER_SIZE - 1] = 0; // bound the strlen in dmrSmsSend
				dmrSmsDiagSetSkipStore(com_requestbuffer[2] & 0x01);
				// dmrSmsSend can flash-write (store_add -> SPI_Flash osDelay) and this handler
				// runs inside TASK_LOCK_WRITE() (interrupts off): bracket like 0x80/0x82.
				TASK_UNLOCK_WRITE();
				int r = dmrSmsSend((const char *)&com_requestbuffer[8], dst,
				                   (com_requestbuffer[7] != 0) ? 1 : 0, 0);
				TASK_LOCK_WRITE();
				dmrSmsDiagSetSkipStore(0);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)(int8_t)r;
				hasToReply = true;
				replyLength = 2;
				return; // bypass the trailing generic '-' reply
			}
#endif // ENABLE_SMS_DIAG
#if !defined(USB_DIAG_OFF)
		case 0x98: // DIAG: arm/disarm сирого захоплення data-burst для реверсу стокового
			   // протоколу керування (RCTL_COMPAT.md). [2]=1 arm / 0 disarm. Reply:[cmd,armed]
			dmrRctlCapArm(com_requestbuffer[2] & 0x01);
			usbComSendBuf[0] = com_requestbuffer[0];
			usbComSendBuf[1] = (uint8_t)(dmrRctlCapArmed() ? 1 : 0);
			hasToReply = true;
			replyLength = 2;
			return; // bypass the trailing generic '-' reply
		case 0x99: // DIAG: dump захоплених burst -> [cmd,len_hi,len_lo, count,dropHi,dropLo,armed,
			   //  далі count x (seq,type,12 байт)]. Див. dmrRctlCapDump().
			{
				int n = dmrRctlCapDump((uint8_t *)&usbComSendBuf[3], COM_BUFFER_SIZE - 3);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)((n >> 8) & 0xFF);
				usbComSendBuf[2] = (uint8_t)(n & 0xFF);
				hasToReply = true;
				replyLength = n + 3;
				return; // bypass the trailing generic '-' reply
			}
		case 0x9A: // DIAG: скинути кільце захоплення
			dmrRctlCapReset();
			usbComSendBuf[0] = com_requestbuffer[0];
			hasToReply = true;
			replyLength = 1;
			break;
#endif // !USB_DIAG_OFF (0x98-0x9A)
#if defined(SFR_BENCH)   // CLEAN-7: лише стендова збірка
		case 0xB8: // SFR-TEST v2 (tools/sfr_test.py). Запит: [2]=прапорці, [3]=проба (sfrTestProbe_t), [4]=хвилин (0 -> 10, макс. 60),
			   //  [5]=кожен N-й вільний слот (1..8), [6]=опції (біт0 LEAN, біт1 HWEND, біт2 EARLY), [7]=TXCC (0 вимк., 1..16 = CC 0..15).
			   //  Прапорці: біт0=1 -> скинути лічильники; біт1=1 -> задати режим, біт2 -- увімк./вимк.
			   //  Відповідь завжди: [cmd, len_hi, len_lo, заголовок 10 Б, поля uint32 LE] -- див. sfrTestDump().
			if (com_requestbuffer[2] & 0x01)
			{
				sfrTestReset();
			}
			if (com_requestbuffer[2] & 0x02)
			{
				sfrTestConfigure(((com_requestbuffer[2] & 0x04) != 0), com_requestbuffer[3], com_requestbuffer[4],
						com_requestbuffer[5], com_requestbuffer[6], com_requestbuffer[7]);
			}
			{
				int n = sfrTestDump((uint8_t *)&usbComSendBuf[3], COM_BUFFER_SIZE - 3);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)((n >> 8) & 0xFF);
				usbComSendBuf[2] = (uint8_t)(n & 0xFF);
				hasToReply = true;
				replyLength = n + 3;
				return; // bypass the trailing generic '-' reply
			}
#endif
#if defined(ENABLE_WAKE_DIAG)
		case 0xB7: // R58 DIAG: журнал пробудження ретранслятора (tools/wake_diag.py). [2] біт0=1 -> скинути журнал (відповідь: [cmd]);
			   //  інакше Reply: [cmd, len_hi, len_lo, ver, макс.сеансів, кількість, 0, directTx u16, 0 u16,
			   //  далі кількість x запис по WAKE_DIAG_REC_LEN байт (LE, найновіший першим) -- див. wakeDiagDump().
			if (com_requestbuffer[2] & 0x01)
			{
				wakeDiagReset();
				usbComSendBuf[0] = com_requestbuffer[0];
				hasToReply = true;
				replyLength = 1;
				break;
			}
			{
				int n = wakeDiagDump((uint8_t *)&usbComSendBuf[3], COM_BUFFER_SIZE - 3);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)((n >> 8) & 0xFF);
				usbComSendBuf[2] = (uint8_t)(n & 0xFF);
				hasToReply = true;
				replyLength = n + 3;
				return; // bypass the trailing generic '-' reply
			}
#endif
#if !defined(USB_DIAG_OFF)
		case 0x9B: // DIAG: лічильники прийому СТОКОВИХ команд (форк як ціль).
			   //  [2] біт0=1 -> скинути лічильники; біт1=1 -> зняти блокування кабелем (recovery).
			   //  Reply: [cmd, len_hi, len_lo, 23x uint32 LE: seen,lastSrc,Check,Monitor,Enable,Disable,
			   //         inhibited,csbkSeen,ackSeen,ackForUs,winAny,winData,winFirstMs,winFirstInfo,txEndMs,intTotal,winFirstAnyMs,monStarted,monSkipped,monLastMs,monResendMs,monKeyDelayMs,monLastCmdMs]
			{
				if (com_requestbuffer[2] & 0x01) { dmrRctlStockRxDiagReset(); }
				if (com_requestbuffer[2] & 0x02) { dmrRctlSetInhibited(0); } // кабельне розблокування
				uint32_t d[23];
				dmrRctlStockRxDiag(d);
				int n = 0;
				for (int i = 0; i < 23; i++)
				{
					usbComSendBuf[3 + n++] = (uint8_t)(d[i]);
					usbComSendBuf[3 + n++] = (uint8_t)(d[i] >> 8);
					usbComSendBuf[3 + n++] = (uint8_t)(d[i] >> 16);
					usbComSendBuf[3 + n++] = (uint8_t)(d[i] >> 24);
				}
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)((n >> 8) & 0xFF);
				usbComSendBuf[2] = (uint8_t)(n & 0xFF);
				hasToReply = true;
				replyLength = n + 3;
				return; // bypass the trailing generic '-' reply
			}
#else
		case 0x9B: // R107-CPSUSB: користувацька збірка -- лише кабельне розблокування RCTL (біт1, recovery після стокової Disable),
			   //  без лічильників. Reply: [cmd, 0, 4, inhibited uint32 LE] (tools/rctl_capture.py розпізнає коротку відповідь).
			if (com_requestbuffer[2] & 0x02) { dmrRctlSetInhibited(0); } // кабельне розблокування
			{
				uint32_t inh = (uint32_t)dmrRctlIsInhibited();
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = 0;
				usbComSendBuf[2] = 4;
				usbComSendBuf[3] = (uint8_t)(inh);
				usbComSendBuf[4] = (uint8_t)(inh >> 8);
				usbComSendBuf[5] = (uint8_t)(inh >> 16);
				usbComSendBuf[6] = (uint8_t)(inh >> 24);
				hasToReply = true;
				replyLength = 7;
				return; // bypass the trailing generic '-' reply
			}
#endif // !USB_DIAG_OFF (0x9B)
		case 0x9C: // RCTL config (дозволи) через USB -- відновлення після прошивки без меню.
			   //  [2]=0x00 -> лише прочитати; [2]=0x01 -> записати ([3]=ІГНОРУЄТЬСЯ, [4]=allow-маска).
			   //  2026-09-18: enabled більше не окремий елемент -- він похідний від маски
			   //  (enabled = mask != 0), тож байт [3] (старий "enabled") тут ІГНОРУЄТЬСЯ, а
			   //  enabled виставляє сам dmrRctlConfigSetAllow(). Порожня маска [4]=0 = вимкнено;
			   //  fail-closed збережено (за замовчуванням блоку немає -> нічого не приймаємо).
			   //  Старий rctl_capture.py сумісний: --rctl-off шле (0,0) -> mask=0 -> enabled=0;
			   //  --rctl-on <mask> шле (1,mask) -> enabled=(mask!=0). Reply незмінний:
			   //  [cmd, len_hi, len_lo, enabled, allowRaw].
			{
				if (com_requestbuffer[2] == 0x01)
				{
					dmrAesEnsureCustomDataRegion();   // магія регіону custom-data (як для AES/тем)
					dmrRctlConfigSetAllow(com_requestbuffer[4]);   // enabled виставиться автоматично з маски
				}
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = 0;
				usbComSendBuf[2] = 2;
				usbComSendBuf[3] = (uint8_t)(dmrRctlConfigEnabled() ? 1 : 0);
				usbComSendBuf[4] = (uint8_t)dmrRctlConfigAllowRaw();
				hasToReply = true;
				replyLength = 5;
				return; // bypass the trailing generic '-' reply
			}
#endif
#endif
#if defined(ENABLE_APRS_RX_PROBE) && defined(LANGUAGE_BUILD_UKRAINIAN)
		case 0xB5: // R4, ТИМЧАСОВО: запис сирих відліків I2S RX з екрана «APRS проба» на ПК
				   // (tools/aprs_capture.py, кнопка в tools/gui_flasher.py). Формат запиту й
				   // відповіді -- aprsRxProbeUsb() у functions/aprs_rx_probe.c. Екран (меню) НЕ
				   // чіпаємо: команда 0 «показати CPS» закрила б пробу.
			{
				int n = aprsRxProbeUsb(com_requestbuffer, COM_REQUESTBUFFER_SIZE, &usbComSendBuf[3], COM_BUFFER_SIZE - 3);
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = (uint8_t)((n >> 8) & 0xFF);
				usbComSendBuf[2] = (uint8_t)(n & 0xFF);
				hasToReply = true;
				replyLength = n + 3;
				return; // bypass the trailing generic '-' reply
			}
#endif
		case 0:
#if defined(HAS_GPS)
			cpsStopGPSNMEA();
#endif

			if (menuSystemGetCurrentMenuNumber() == MENU_SATELLITE)
			{
				menuSystemPopAllAndDisplayRootMenu();
			}

			// Show CPS screen
			menuSystemPushNewMenu(UI_CPS);
			break;
		case 1:
			// Clear CPS screen
			uiCPSUpdate(CPS2UI_COMMAND_CLEARBUF, 0, 0, FONT_SIZE_1, TEXT_ALIGN_LEFT, 0, NULL);
			break;
		case 2:
			// Write a line of text to CPS screen
			uiCPSUpdate(CPS2UI_COMMAND_PRINT, com_requestbuffer[2], com_requestbuffer[3], (ucFont_t)com_requestbuffer[4], (ucTextAlign_t)com_requestbuffer[5], com_requestbuffer[6], (char *)&com_requestbuffer[7]);
			break;
		case 3:
			// Render CPS screen
			uiCPSUpdate(CPS2UI_COMMAND_RENDER_DISPLAY, 0, 0, FONT_SIZE_1, TEXT_ALIGN_LEFT, 0, NULL);
			break;
		case 4:
			// Turn on the display backlight
			uiCPSUpdate(CPS2UI_COMMAND_BACKLIGHT, 0, 0, FONT_SIZE_1, TEXT_ALIGN_LEFT, 0, NULL);
			break;
		case 5:
			// Close
			if (flashingDMRIDs)
			{
				dmrIDCacheInit();
				flashingDMRIDs = false;
			}
			isCompressingAMBE = false;
			rxPowerSavingSetLevel(nonVolatileSettings.ecoLevel);
			uiCPSUpdate(CPS2UI_COMMAND_END, 0, 0, FONT_SIZE_1, TEXT_ALIGN_LEFT, 0, NULL);
			break;
		case 6:
			{
				int subCommand = com_requestbuffer[2];
				uint32_t m = ticksGetMillis();

				// Do some other processing
				switch(subCommand)
				{
					case 0:
						// Channels has be rewritten, switch currentZone to All Channels
						if (channelsRewritten)
						{
							int16_t firstContact = 1;

							//
							// Give it a bit of time before reading the zone count as DM-1801 EEPROM looks slower
							// than GD-77 to write
							m = ticksGetMillis();
							while (true)
							{
								TASK_UNLOCK_WRITE();
								vTaskDelay((10U / portTICK_PERIOD_MS));
								TASK_LOCK_WRITE();

								if ((ticksGetMillis() - m) > 50)
								{
									break;
								}
							}

							TASK_UNLOCK_WRITE();
							codeplugZonesInitCache(); // Re-read zone cache, as we're using codeplugZonesGetCount() below.
							codeplugAllChannelsInitCache(); // Rebuild channels cache
							TASK_LOCK_WRITE();

							nonVolatileSettings.currentZone = (int16_t) (codeplugZonesGetCount() - 1); // Set to All Channels zone

							TASK_UNLOCK_WRITE();
							codeplugInitLastUsedChannelInZone(); // Re-read the LUCZ
							TASK_LOCK_WRITE();

							// Search for the first assigned contact
							int16_t luczAllChannels = codeplugGetLastUsedChannelInZone(-1);
							if (codeplugAllChannelsIndexIsInUse(luczAllChannels))
							{
								firstContact = luczAllChannels;
							}
							else
							{
								for (int16_t i = CODEPLUG_CHANNELS_MIN; i <= CODEPLUG_CHANNELS_MAX; i++)
								{
									if (codeplugAllChannelsIndexIsInUse(i))
									{
										firstContact = i;
										break;
									}

									// Call tick_watchdog() ??
								}
							}
#if defined(PLATFORM_RD5R)
							nonVolatileSettings.currentChannelIndexInAllZone = firstContact;
							nonVolatileSettings.currentChannelIndexInZone = 0;
#endif
							codeplugSetLastUsedChannelInZone(-1, firstContact);

							luczRewritten = false;
						}

#if defined(HAS_GPS)
						// restore GPS state if needed
						if (previousGPSState >= GPS_MODE_ON_NMEA)
						{
							nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, previousGPSState);
						}
#endif
						// save current settings and reboot
						m = ticksGetMillis();
						TASK_UNLOCK_WRITE();
						settingsSaveSettings(false);// Need to save these channels prior to reboot, as reboot does not save
						TASK_LOCK_WRITE();

						if (! luczRewritten)
						{
							TASK_UNLOCK_WRITE();
							codeplugSaveLastUsedChannelInZone();
							TASK_LOCK_WRITE();
						}
#if defined(APRS_MSG1_UI) || defined(SMS_STORE_FLASH)
						cpsFlushDeferredStores();   // R108: відкладені SMS/APRS -- у флеш до перезавантаження
#endif

						// Give it a bit of time before pulling the plug as DM-1801 EEPROM looks slower
						// than GD-77 to write, then quickly power cycling triggers settings reset.
						while (true)
						{
							TASK_UNLOCK_WRITE();
							vTaskDelay((10U / portTICK_PERIOD_MS));
							TASK_LOCK_WRITE();

							if ((ticksGetMillis() - m) > 50)
							{
								break;
							}
						}

						addTimerCallback(NVIC_SystemReset, 500, MENU_ANY, false);
						break;
					case 1:
#if defined(HAS_GPS)
						if (previousGPSState >= GPS_MODE_ON_NMEA)
						{
							nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, previousGPSState);
						}
#endif
#if defined(APRS_MSG1_UI) || defined(SMS_STORE_FLASH)
						cpsFlushDeferredStores();   // R108: відкладені SMS/APRS -- у флеш до перезавантаження
#endif
						addTimerCallback(NVIC_SystemReset, 500, MENU_ANY, false);
						break;
					case 2:
#if defined(HAS_GPS)
						if (previousGPSState >= GPS_MODE_ON_NMEA)
						{
							nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, previousGPSState);
						}
#endif
						// Save settings VFO's to codeplug
						TASK_UNLOCK_WRITE();
						settingsSaveSettings(true);
						TASK_LOCK_WRITE();

#if defined(HAS_GPS)
						if (previousGPSState >= GPS_MODE_ON_NMEA)
						{
							nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, GPS_MODE_ON);
						}
#endif
						break;
					case 3:
						// flash green LED
						uiCPSUpdate(CPS2UI_COMMAND_GREEN_LED, 0, 0, FONT_SIZE_1, TEXT_ALIGN_LEFT, 0, NULL);
						break;
					case 4:
						// flash red LED
						uiCPSUpdate(CPS2UI_COMMAND_RED_LED, 0, 0, FONT_SIZE_1, TEXT_ALIGN_LEFT, 0, NULL);
						break;
					case 5:
						rxPowerSavingSetLevel(0);
						isCompressingAMBE = true;
						codecInitInternalBuffers();
						break;
					case 6:
						soundInit();// Resets the sound buffers
						memset((uint8_t *)&audioAndHotspotDataBuffer.rawBuffer[0], 0, (6 * WAV_BUFFER_SIZE));// clear 1 dmr frame size of wav buffer memory
						break;
					case 7:
						memcpy(&uiDataGlobal.dateTimeSecs, (uint8_t *)&com_requestbuffer[3], sizeof(uint32_t));// update date with data from the CPS
#if ! defined(PLATFORM_GD77S)
						daytimeThemeChangeUpdate(true);
#endif
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
						setRtc_custom(uiDataGlobal.dateTimeSecs);
#endif
						menuSatelliteScreenClearPredictions(true);
						break;
					// 8:
					// 9:
					case 10: // wait 10ms
						m = ticksGetMillis();
						while (true)
						{
							TASK_UNLOCK_WRITE();
							vTaskDelay((5U / portTICK_PERIOD_MS));
							TASK_LOCK_WRITE();

							if ((ticksGetMillis() - m) > 10)
							{
								break;
							}
						}
						break;
					default:
						break;
				}
			}
			break;
		case 7:
#if defined(HAS_GPS)
			if (previousGPSState >= GPS_MODE_ON_NMEA)
			{
				nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, previousGPSState);
				previousGPSState = GPS_NOT_DETECTED;
#if defined(LOG_GPS_DATA)
				TASK_UNLOCK_WRITE();
				gpsLoggingStart();
				TASK_LOCK_WRITE();
#endif
			}
#endif
			break;
#if defined(DEBUG_POSITION)
#warning DEBUG_POSITION is ENABLED
		case 'P':
			{
				int lat,lon;
				com_requestbuffer[COM_REQUESTBUFFER_SIZE-1] = 0;// terminate string ready for sscanf
				// Command to set Lat/Lon to 0.0001 deg
				// In the format CP NNNNNN NNNNNN
				// e.g. CP -234567 12345678 = 23.4567S 123.4567E

				sscanf((char *)&com_requestbuffer[2],"%d %d",&lat,&lon);
				settingsSet(nonVolatileSettings.location.lat, latLonDoubleToFixed32(((double)lat) / 10000.0F));
				settingsSet(nonVolatileSettings.location.Lon, latLonDoubleToFixed32(((double)lon) / 10000.0F));
			}
			break;
#endif
		case 254: // PING
#if defined(HAS_GPS)
			cpsStopGPSNMEA();
#endif
			break;
		default:
			break;
	}
	// Send something generic back.
	// Probably need to send a response code in the future
	usbComSendBuf[0] = '-';
	hasToReply = true;
	replyLength = 1;
}

#if defined(APRS_MSG1_UI) || defined(SMS_STORE_FLASH)
/* R108-FLUSHFIX: 'C' 6 0 / 'C' 6 1 перезавантажують рацію (NVIC_SystemReset), минаючи powerDown/powerOffFinalStage, де відкладені записи
 * дописуються у флеш. З R101/R106 «Повідом. APRS» і SMS DMR пишуться з відкладенням (термінове -- секунди, «прочитано» -- до ~60 с), тож
 * повідомлення, прийняте перед записом з CPS, губилося. Тут -- ті самі Flush і в тому самому порядку, що в batteryAndPowerManagement.c
 * (спершу APRS, потім SMS), під тими самими #if. Flush не має гейтів (ні UI_CPS, ні передачі): гейт «не UI_CPS» -- лише в звичайному тіку.
 * Запис у флеш чекає (osDelay), тож його не можна виконувати всередині критичної секції CPS -- як 'X' 3 і 0x80: UNLOCK/LOCK. */
static void cpsFlushDeferredStores(void)
{
	TASK_UNLOCK_WRITE();
#if defined(APRS_MSG1_UI)
	aprsMsgStoreFlush();
#endif
#if defined(SMS_STORE_FLASH)
	dmrSmsStoreFlush();
#endif
	TASK_LOCK_WRITE();
}
#endif

static void handleCPSRequest(void)
{
	//Handle read
	switch(com_requestbuffer[0])
	{
		case 'R':
			cpsHandleReadCommand();
			break;
		case 'X'://W
			cpsHandleWriteCommand();
			break;
		case 'W': // Fake write
			{
				usbComSendBuf[0] = com_requestbuffer[0];
				usbComSendBuf[1] = com_requestbuffer[1];
				hasToReply = true;
				replyLength = 2;
			}
			break;
		case 'C':
			cpsHandleCommand();
			break;
#ifdef USB_DEBUG_COMMANDS
		case 'D':
			cpsHandleDebugCommand();
			break;
#endif

#if 0 // has to be rewritten
		case '$':// NMEA
			{
				gpsPower(false);

				nonVolatileSettings.gpsModeAndBaudsIndex = SETTINGS_GPS_MODE_SET(nonVolatileSettings, GPS_MODE_ON);
				//HAL_GPIO_TogglePin(LED_GREEN_GPIO_Port, LED_GREEN_Pin);

				int bufPos = 0;
				char rxchar;
				do
				{
					rxchar = com_requestbuffer[bufPos];
					if (rxchar != 13)
					{
						gpsLine[bufPos] = rxchar;
					}
					bufPos++;
				} while((rxchar != 13) && (bufPos < COM_REQUESTBUFFER_SIZE)) ;

				gpsLineLength = bufPos;
				gpsLineReady = true;
			}
			break;
#endif
		default:
			usbComSendBuf[0] = '-';
			hasToReply = true;
			replyLength = 1;
			break;
	}
}
#if 0
__attribute__((section(".ccmram"))) volatile uint8_t com_buffer[COM_BUFFER_SIZE];
int com_buffer_write_idx = 0;
int com_buffer_read_idx = 0;
volatile int com_buffer_cnt = 0;

void send_packet(uint8_t val_0x82, uint8_t val_0x86, int ram)
{
	taskENTER_CRITICAL();
	if ((HR_C6000_datalogging) && ((com_buffer_cnt+8+(ram+1))<=COM_BUFFER_SIZE))
	{
		add_to_commbuffer((com_buffer_cnt >> 8) & 0xff);
		add_to_commbuffer((com_buffer_cnt >> 0) & 0xff);
		add_to_commbuffer(val_0x82);
		add_to_commbuffer(val_0x86);
		add_to_commbuffer(tmp_val_0x51);
		add_to_commbuffer(tmp_val_0x52);
		add_to_commbuffer(tmp_val_0x57);
		add_to_commbuffer(tmp_val_0x5f);
		for (int i=0;i<=ram;i++)
		{
			add_to_commbuffer(DMR_frame_buffer[i]);
		}
	}
	taskEXIT_CRITICAL();
}

uint8_t tmp_ram1[256];
uint8_t tmp_ram2[256];

void send_packet_big(uint8_t val_0x82, uint8_t val_0x86, int ram1, int ram2)
{
	taskENTER_CRITICAL();
	if ((HR_C6000_datalogging) && ((com_buffer_cnt+8+(ram1+1)+(ram2+1))<=COM_BUFFER_SIZE))
	{
		add_to_commbuffer((com_buffer_cnt >> 8) & 0xff);
		add_to_commbuffer((com_buffer_cnt >> 0) & 0xff);
		add_to_commbuffer(val_0x82);
		add_to_commbuffer(val_0x86);
		add_to_commbuffer(tmp_val_0x51);
		add_to_commbuffer(tmp_val_0x52);
		add_to_commbuffer(tmp_val_0x57);
		add_to_commbuffer(tmp_val_0x5f);
		for (int i=0;i<=ram1;i++)
		{
			add_to_commbuffer(tmp_ram1[i]);
		}
		for (int i=0;i<=ram2;i++)
		{
			add_to_commbuffer(tmp_ram2[i]);
		}
	}
	taskEXIT_CRITICAL();
}

void add_to_commbuffer(uint8_t value)
{
	com_buffer[com_buffer_write_idx]=value;
	com_buffer_cnt++;
	com_buffer_write_idx++;
	if (com_buffer_write_idx==COM_BUFFER_SIZE)
	{
		com_buffer_write_idx=0;
	}
}
#endif

void USB_DEBUG_PRINT(const char *str)
{
	strncpy((char *)usbComSendBuf, str, COM_BUFFER_SIZE);
	usbComSendBuf[COM_BUFFER_SIZE - 1] = 0; // SAFETY: strncpy won't NULL terminate the buffer if length is exceeding.

	CDC_Transmit_FS((uint8_t *)usbComSendBuf, strlen((char *)usbComSendBuf));
}

void USB_DEBUG_printf(const char *format, ...)
{
	char buf[COM_BUFFER_SIZE];
	va_list params;

	va_start(params, format);
	vsnprintf(buf, COM_BUFFER_SIZE, format, params);
	va_end(params);
	USB_DEBUG_PRINT(buf);
}


extern USBD_HandleTypeDef hUsbDeviceFS;

bool USB_DeviceIsResetting(void)
{
	if ((hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED) && (clockManagerGetRunMode() != CLOCK_MANAGER_SPEED_RUN))
	{
		clockManagerSetRunMode(kAPP_PowerModeRun, CLOCK_MANAGER_SPEED_RUN);
	}

	return usbIsResetting;
}
