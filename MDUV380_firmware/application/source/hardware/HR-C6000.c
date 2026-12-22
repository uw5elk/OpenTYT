/*
 * Copyright (C) 2019      Kai Ludwig, DG4KLU
 * Copyright (C) 2020-2025 Roger Clark, VK3KYY / G4KYF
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

#include "hardware/HR-C6000.h"
#include "crypto/dmr_aes_hook.h"
#include "crypto/dmr_aes.h"   // DMR_AES_MAX_KEYS (per-channel key-slot range check)
#include "functions/ta_diag.h"   // R88: лише під ENABLE_TA_DIAG (у звичайних збірках файл порожній)
#include "functions/dmr_data.h"   // DMR data-frame TX harness (ENABLE_DMR_DATA)
#include "functions/dmr_sms.h"    // encrypted-SMS RX reassembly (ENABLE_DMR_DATA + ENABLE_AES)
#include "functions/dmr_rctl_tx.h" // RCTL RX reassembly (ENABLE_DMR_DATA + ENABLE_AES), паралельно з SMS
#include "functions/dmr_rctl_cap.h" // тимчасове захоплення сирих burst для реверсу стокового протоколу
#include "functions/callReplay.h" // "Переслухати" -- кільцевий буфер RX-голосу (ENABLE_CALL_REPLAY)
#include "functions/settings.h"
#include "functions/dmr_ta_pos.h"   // R128-TAPOS / R138-TAONLY: DMR_POS -- позиція в TA голосового виклику
#include "functions/dmr_data_txr.h" // R127-FIX3: HRC6000RepeaterActiveForTx (ENABLE_DMR_DATA)
#if defined(USING_EXTERNAL_DEBUGGER)
#include "SeggerRTT/RTT/SEGGER_RTT.h"
#endif
#include "functions/trx.h"
#include "functions/hotspot.h"
#include "user_interface/uiUtilities.h"
#include "functions/voicePrompts.h"
#include "interfaces/gpio.h"
#include "interfaces/interrupts.h"
#include "functions/rxPowerSaving.h"
#include "functions/ticks.h"
#if defined(ENABLE_WAKE_DIAG)
#include "functions/wake_diag.h"   // R58: журнал сеансів пробудження (лише діагностична збірка)
#endif
#if defined(ENABLE_ROAM_RETRY)
#include "functions/wake_hop.h"   // R59: прототип HRC6000RestartWakeForRoam (автоперехід за списком роумінгу)
#endif
#include "functions/parrot.h"   // Parrot: подача записаного виклику замість мікрофона (hrc6000Tick)
#if defined(SFR_ENABLED)
#include "functions/sfr_test.h"   // SFR-TEST: проби у вільному слоті під час DMO-прийому, лише стенд
#include "user_interface/menuSystem.h"   // MENU_ANY для аварійного таймера
static volatile uint32_t sfrTestSlotTopCyc;      // DWT на вході в таймслот-переривання
static volatile uint32_t sfrTestFreeSlotCyc;     // DWT на початку вільного слота (для затримки RF_TX)
static volatile uint32_t sfrTestTxFallCyc;       // DWT переднього (спадного) фронту RF_TX тестового пакета
static volatile uint32_t sfrTestRiseCyc;         // DWT заднього фронту RF_TX
static volatile bool     sfrTestRiseValid;       // sfrTestRiseCyc ще не віднесено до початку прийомного слота
static volatile int8_t   sfrTxCallGroup = -1;    // етап 3 (SFRTX, рація Б): -1 -- не рахуємо, 0 -- звичайний виклик, 1 -- з перемиканням
static volatile bool     sfrTxOnRx;              // між пакетами стоїть частота прийому, LNA увімкнено
// Прототип П1 (REPEAT, рація Б): повтор прийнятого DMO-виклику у вільному слоті
enum { SFR_RPT_NONE = 0, SFR_RPT_HEADER, SFR_RPT_VOICE, SFR_RPT_TERM };
static volatile uint8_t  sfrRptLast;             // тип останнього прийнятого пакета виклику
static volatile bool     sfrRptActive;           // виклик повторюється
static volatile bool     sfrRptRxSince;          // з попереднього рішення прийнято пакет
static volatile uint32_t sfrRptLastRxMs;
static volatile uint8_t  sfrRptTxSeq;            // позиція наступного голосового пакета передачі в суперкадрі, 0..5 (A..F)
static volatile bool     sfrRptEndPending;       // прийнято термінатор: вихід із прийому відкладено, доки не передамо свій
static volatile bool     sfrRptTermSent;         // термінатор замовлено -- на наступному прийомному слоті виходимо (RX_END)
static volatile bool     sfrRptLcValid;
static uint8_t           sfrRptLc[LC_DATA_LENGTH];// LC із заголовка (для COPY)
static uint8_t           sfrRptAmbe[AMBE_AUDIO_LENGTH];// П1г: останні прийняті AMBE, чекають запису перед передачею
static volatile bool     sfrRptAmbeFresh;
static volatile bool     sfrRptSynthTerm;        // SFR-UI: термінатор свій (від A не прийняли) -- після нього RX_END не ставимо
static volatile bool     sfrRptCcChanged;        // П1г: CC HR-C6000 зараз = TXCC, треба повернути
static void hrc6000SfrRptReset(void);
static void hrc6000SfrRptOnHeader(void);
static void hrc6000SfrRptOnVoice(int sequenceNumber, const uint8_t *ambe27);
static bool hrc6000SfrRptOnTerminator(void);
static void hrc6000SfrRptSchedule(void);
static void hrc6000SfrRptWriteMark(void);
static void hrc6000SfrRptRestoreCc(void);
#endif
#include "interfaces/gps.h"
#if defined(PLATFORM_MD9600) || defined(PLATFORM_MD380) || defined(PLATFORM_MDUV380) || defined(PLATFORM_RT84_DM1701) || defined(PLATFORM_MD2017)
#include "hardware/radioHardwareInterface.h"
#endif

#define QSODATA_TIMER_TIMEOUT            2400
#define QSODATA_RX_BEEP_TIMER_TIMEOUT   (QSODATA_TIMER_TIMEOUT - 1000)
// we can't immediately use the LC data out of the chip, as it will return the header from the previous
// reception (except in hotspot mode), and mess up all the lastheard, contact data, display QSO Info
#define QSODATA_THRESHOLD_COUNT             2 // number of frames sequence #1 before sending data to the UI.
#define INTERRUPT_TIMEOUT                 200

#define SYS_INT_SEND_REQUEST_REJECTED    0x80
#define SYS_INT_SEND_START               0x40
#define SYS_INT_SEND_END                 0x20
#define SYS_INT_POST_ACCESS              0x10
#define SYS_INT_RECEIVED_DATA            0x08
#define SYS_INT_RECEIVED_INFORMATION     0x04
#define SYS_INT_ABNORMAL_EXIT            0x02
#define SYS_INT_PHYSICAL_LAYER           0x01

#define WAKEUP_RETRY_PERIOD               600 // The official firmware seems to use a 600mS retry period.

#define NUM_AMBE_BLOCK_PER_DMR_FRAME        3
#define NUM_AMBE_BUFFERS                    4
#define LENGTH_AMBE_BLOCK                   9

#define START_TICK_TIMEOUT                 20
#define END_TICK_TIMEOUT                   13

#define CC_HOLD_TIME                     5000 // 5 second
#define TS_SYNC_STARTUP_TIMEOUT          2500 // 2.5 seconds timeout while synchronizing timeslot
#define TS_SYNC_SCAN_TIMEOUT       (360 + 30) // 1 superframe + 1 TS timeout, for timeslot sync while scanning

#define TS_DISAGREE_THRESHOLD               3
#define TS_STABLE_THRESHOLD                 4
#define TS_IS_LOCKED                        6

#define HS_NUM_OF_SILENCE_SEQ_ON_STARTUP    1 // Hotspot: number of silence sequences (x6 frames) sent to the chip when a transmission is starting (cleaner audio result)

#define SUPERFRAME_NUM_FRAMES               6

#define CC_PROBE_MAX_COUNT                 (4 * 2)
#define CC_PROBE_LOCKED                    (CC_PROBE_MAX_COUNT + 1)


Task_t hrc6000Task;

static bool sendingDCS = false;

static const uint8_t SILENCE_AUDIO[AMBE_AUDIO_LENGTH] = {
		0xB9U, 0xE8U, 0x81U, 0x52U, 0x61U, 0x73U, 0x00U, 0x2AU, 0x6BU, 0xB9U, 0xE8U, 0x81U, 0x52U,
		0x61U, 0x73U, 0x00U, 0x2AU, 0x6BU, 0xB9U, 0xE8U, 0x81U, 0x52U, 0x61U, 0x73U, 0x00U, 0x2AU, 0x6BU
};

//ALL THE FOLLOWING INITIALISATION VALES WERE CAPTURED FROM THE OFFCIAL TYT FIRMWARE FOR THE MD-9600


static const uint8_t MS_sync_pattern[] = { 0xd5, 0xd7, 0xf7, 0x7f, 0xd7, 0x57 };          //Mobile Station Sync Pattern for voice calls Repeater or Simplex
//static const uint8_t TDMA1_sync_pattern[] = { 0xf7, 0xfd, 0xd5, 0xdd, 0xfd, 0x55 };       //TDMA1 Sync Pattern for voice calls TDMA Simplex
//static const uint8_t TDMA2_sync_pattern[] = { 0xd7, 0x55, 0x7f, 0x5f, 0xf7, 0xf5 };      //TDMA2 Sync Pattern for voice calls TDMA Simplex

//send to 0x01 0x10
static const uint8_t spi_init_values_2[] = { 0x69, 0x69, 0x96, 0x96, 0x96, 0x99, 0x99, 0x99, 0xa5, 0xa5, 0xaa, 0xaa, 0xcc, 0xcc, 0x00, 0xf0, 0x01, 0xff, 0x01, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x0D, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
//send to 0x01 0x30
static const uint8_t spi_init_values_3[] = { 0x00, 0x00, 0x20, 0x3C, 0xFF, 0xFF, 0x3F, 0x50, 0x07, 0x60, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
//send to 0x01 0x40
static const uint8_t spi_init_values_4[] = { 0x00, 0x01, 0x01, 0x02, 0x01, 0x1e, 0xf0 };
// send to 0x01 0x50
static const uint8_t spi_init_values_5[] = { 0x00, 0x08, 0xeb, 0x78, 0x67 };
/* send to 0x01 0x60 (these values are not sent by the TYT firmware but retained just in case.)
static const uint8_t spi_init_values_6[] = { 0x32, 0xef, 0x00, 0x31, 0xef, 0x00, 0x12, 0xef, 0x00, 0x13, 0xef, 0x00, 0x14, 0xef, 0x00, 0x15, 0xef, 0x00, 0x16, 0xef, 0x00, 0x17, 0xef, 0x00, 0x18, 0xef, 0x00, 0x19, 0xef, 0x00, 0x1a, 0xef, 0x00, 0x1b, 0xef, 0x00, 0x1c, 0xef, 0x00, 0x1d, 0xef, 0x00, 0x1e, 0xef, 0x00, 0x1f, 0xef, 0x00, 0x20, 0xef, 0x00, 0x21, 0xef, 0x00, 0x22, 0xef, 0x00, 0x23, 0xef, 0x00, 0x24, 0xef, 0x00, 0x25, 0xef, 0x00, 0x26, 0xef, 0x00, 0x27, 0xef, 0x00, 0x28, 0xef, 0x00, 0x29, 0xef, 0x00, 0x2a, 0xef, 0x00, 0x2b, 0xef, 0x00, 0x2c, 0xef, 0x00, 0x2d, 0xef, 0x00, 0x2e, 0xef, 0x00, 0x2f, 0xef, 0x00 };
*/

static const uint8_t spiInitReg0x04_PLL[7][2] = {
		{0x0A, 0x80}, //internal clock
		{0x0B, 0x28}, //Set PLL M Register    Changed to suit MD9600 Clock
		{0x0C, 0x33}, //Set PLL Dividers      Changed to suit MD9600 Clock
		{0x0A, 0x00}, //Set Clock Source to PLL  //MD9600
		{0xB9, 0x05}, // Configure system clocks to Datasheet values
		{0xBA, 0x04}, //
		{0xBB, 0x02}  //
};

static const uint8_t spiInitReg0x04MultiInit1[][2] = {
		{0xA1, 0x80},   //Set Baseband receive mode (this overrides and IF mode selections)
		{0x10, 0xF3},   //
		{0x5F, 0xF0},   //G4EML Enable Sync detection for MS, BS , TDMA1 or TDMA2 originated signals (Was originally 0xC0)
		{0x40, 0x43},  	//Enable DMR Rx, Passive Timing, Normal mode
		{0x07, 0x0B},   //Set IF Frequency H to default 450KHz
		{0x08, 0xB8},   //Set IF Frequency M to default 450KHz
		{0x09, 0x00},   //Set IF Frequency L to default 450KHz
		{0x06, 0x21},  //Use SPI vocoder under MCU control
		{0x00, 0xFF},  //Reset All modules.
		{0x01, 0xB0}, 	//set 2 point Mod, receive mode IF
		{0x02, 0x00},	//zero Transmit I Offset
		{0x03, 0x00},   //zero Receive I Offset
		{0x04, 0x00},   //zero Transmit Q Offset
		{0x05, 0x00},   //Zero Receive Q Offset
		{0x01, 0xF8}
};

// send to 0x04 0x11
static const uint8_t spi_init_values_7[] = {0x80, 0x0C, 0x22, 0x01, 0x00, 0x00, 0x33, 0xEF, 0x00, 0xFF, 0xFF, 0xFF, 0xF0, 0xF0, 0x10, 0x00, 0x00, 0x06, 0x3B, 0xF8, 0x0E, 0xFD, 0x40, 0xFF, 0x00, 0x0B, 0x00, 0x00, 0x00, 0x06, 0x0B, 0x00, 0x17, 0x02, 0xFF, 0xE0, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

static const uint8_t spiInitReg0x04MultiInit2[][2] = {
		{0x00, 0x2A},   //Partial Reset
		{0x06, 0x22}    //open music
};

static const uint8_t spiInitReg0x04MultiInit3[][2] = {
		{0x06, 0x20},   //Open Music Off
		{0x14, 0xB0},   // Set DMR ID = 2350000
		{0x15, 0xDB},   // (will be reset later by radio ID)
		{0x16, 0x23}	//
};

static const uint8_t spiInitReg0x04MultiInit4[][2] = {
		{0x39, 0x02},   //Unknown Register
		{0x3D, 0x0A},   //Unknown Register
		{0x83, 0xFF},   // clear interrupts
		{0x87, 0x00},	//interrupt masks
		{0x65, 0x0A},	//Unknown Register
		{0x1D, 0xFF},	//Unaddress mask
		{0x1E, 0xF1},	//broadcast address
		{0xE2, 0x06},	//Configure Codec
		{0xE4, 0x27},	//Mic Gain
		{0xE3, 0x52},	//Codec Default value
		{0xE5, 0x1A},	//Codec Default value
		{0xE1, 0x0F},	//Codec Default value
		{0xD1, 0xC4},
		{0x25, 0x0E},	//DAC power control
		{0x26, 0xFD},	//ADC Control
		{0x64, 0x00},	//Unknown Register
		{0x10, 0x6B},	//Set DMR,Tier2,Timeslot Mode, Layer 2, Repeater, Aligned, Slot1
		{0x81, 0x19},
		{0x01, 0xF0},
		{0xE4, 0x27},
		{0xE5, 0x1A},
		{0x37, 0x9E},
		{0xE0, 0xC9},
		{0x25, 0x0E},
		{0x26, 0xFD},
		{0x48, 0x00},	//Set Offset from Ref Osc calibration value
		{0x47, 0x21},	//'''
		{0x1F, 0x10}	//Set CC1
};


enum RXSyncClass { SYNC_CLASS_HEADER = 0, SYNC_CLASS_VOICE = 1, SYNC_CLASS_DATA = 2, SYNC_CLASS_RC = 3 };
enum RXSyncType { MS_SYNC = 0, BS_SYNC = 1, TDMA1_SYNC = 2, TDMA2_SYNC = 3 };


static volatile uint8_t reg_0x51;
static volatile uint8_t reg_0x5F;
static volatile uint8_t reg_0x82;
static volatile uint8_t reg_0x84;
static volatile uint8_t reg_0x86;
static volatile uint8_t reg_0x90;
static volatile uint8_t reg_0x98;

volatile uint8_t DMR_frame_buffer[DMR_FRAME_BUFFER_SIZE];
static uint8_t deferredUpdateBuffer[AMBE_AUDIO_LENGTH * NUM_AMBE_BUFFERS];// WAS [DMR_FRAME_BUFFER_SIZE * 6]; 384
static const uint8_t *DEFERRED_UPDATE_BUFFER_END = (uint8_t *)deferredUpdateBuffer + (AMBE_AUDIO_LENGTH * NUM_AMBE_BUFFERS) - 1;

static struct
{
	volatile bool hasEncodedAudio;
	volatile bool hasAudioData;
	volatile bool hasAbnormalExit;
	volatile int receivedFramesCount;
	volatile bool insertSilenceFrame;
	volatile bool transmissionEnabled;
	volatile bool rxCRCisValid;
	volatile bool hotspotDMRTxFrameBufferEmpty;
	volatile bool hotspotDMRRxFrameBufferAvailable;
	volatile bool inIRQHandler;
	volatile uint8_t *deferredUpdateBufferOutPtr;
	volatile uint8_t *deferredUpdateBufferInPtr;
	volatile int ambeBufferCount;
	volatile int interruptTimeout;
	volatile uint32_t receivedTgOrPcId;
	volatile uint32_t receivedSrcId;
	volatile int tickCount;
	volatile int skipCount;
	volatile bool skipOneTS;
	volatile int qsoDataSeqCount;
	volatile int qsoDataTimeout;
	volatile int txSequence;
	volatile int timeCode;
	volatile uint8_t rxColorCode;
	volatile int repeaterWakeupResponseTimeout;
	volatile int isWaking;
	volatile int tsAgreed;
	volatile int tsDisagreed;
	volatile int rxTSToggled; // used for Repeater wakeup sequence
	volatile int tsLockedTS;
	volatile int lastTimeCode;
	volatile uint8_t previousLCBuf[LC_DATA_LENGTH];
	volatile int dmrMonitorCapturedTimeout;
	volatile int TAPhase;
	volatile bool keepMonitorCapturedTSAfterTxing;
	volatile uint8_t lastRxColorCode;
	volatile int lastRxColorCodeCount;
	volatile uint32_t lastRxColorCodeTime;
	volatile bool ccHold;
	uint8_t bufferLimitReachedCount;
	volatile int ccHoldTimer;
	volatile uint32_t ccHoldReleaseTickTime;
	int wakeTriesCount;
	int hotspotPostponedFrameHandling;
	char talkAliasText[33];
	uint8_t talkAliasLocation[7];
} hrc = {
		.hasEncodedAudio = false,
		.hasAudioData = false,
		.hasAbnormalExit = false,
		.receivedFramesCount = -1,
		.insertSilenceFrame = false,
		.transmissionEnabled = false,
		.rxCRCisValid = false,
		.hotspotDMRTxFrameBufferEmpty = true,
		.hotspotDMRRxFrameBufferAvailable = false,
		.inIRQHandler = false,
		.deferredUpdateBufferOutPtr = deferredUpdateBuffer,
		.deferredUpdateBufferInPtr = deferredUpdateBuffer,
		.ambeBufferCount = 0,
		.interruptTimeout = 0,
		.receivedTgOrPcId = 0,
		.receivedSrcId = 0,
		.tickCount = 0,
		.skipCount = 0,
		.skipOneTS = false,
		.qsoDataSeqCount = 0,
		.qsoDataTimeout = 0,
		.txSequence = 0,
		.timeCode = -1,
		.rxColorCode = 0,
		.repeaterWakeupResponseTimeout = 0,
		.isWaking = WAKING_MODE_NONE,
		.tsAgreed = 0,
		.tsDisagreed = 0,
		.rxTSToggled = 0,
		.tsLockedTS = -1,
		.lastTimeCode = -2,
		.previousLCBuf = { 0 },
		.dmrMonitorCapturedTimeout = 0,
		.TAPhase = 0,
		.keepMonitorCapturedTSAfterTxing = false,
		.lastRxColorCode = 0xFF,
		.lastRxColorCodeCount = 0,
		.lastRxColorCodeTime = 0,
		.bufferLimitReachedCount = 0,
		.ccHold = true,
		.ccHoldTimer = 0,
		.ccHoldReleaseTickTime = 0,
		.wakeTriesCount = 0,
		.hotspotPostponedFrameHandling = 0,
		.talkAliasText = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
		.talkAliasLocation = { 0, 0, 0, 0, 0, 0, 0}
};

volatile int slotState = DMR_STATE_IDLE;
volatile ticksTimer_t readDMRRSSITimer = { 0, 0 };
volatile bool updateLastHeard = false;
volatile int dmrMonitorCapturedTS = -1;


static bool hrc6000CallAcceptFilter(void);
static void hrc6000SendPcOrTgLCHeader(void);
#if defined(ENABLE_DMR_DATA)
static bool hrc6000DataTxStartBurst(void);
static void hrc6000DataTxFastStop(void);
#endif
#ifdef ENABLE_AES
static uint32_t hrc6000AesRngSeed(void);
static bool hrc6000SendAesPIHeader(void);
static uint8_t hrc6000ResolveAesTxKeyId(void);
#endif
#ifdef CPU_MK22FN512VLL12
static inline void hrc6000SysInterruptHandler(void);
static inline void hrc6000TimeslotInterruptHandler(void);
static inline void hrc6000TxInterruptHandler(void);
#endif
static inline void hrc6000RxInterruptHandler(void);
static void hrc6000TransitionToTx(void);
static void hrc6000InitDigitalState(void);
static void hrc6000TriggerPrivateCallQSODataDisplay(void);

static HRC6000_Tone1Config_t savedTone1Config = { .Mode = 0, .Dev = 0, .D1 = 0 };

#if defined(DMR_POS)
/* R128-TAPOS / R138-TAONLY: позиція для «TA Tx = APRS/Обидва». Дозвіл і готовий LC 0x08 (hrc.talkAliasLocation) дає UI-задача при PTT
 * (functions/dmr_ta_pos.c); переривання лише фіксує дозвіл на весь виклик і повідомляє, що GPS-блок вийшов в ефір. Жодного кодплага в ISR. */
static volatile bool s_taPosArmed = false;   /* UI: додати позицію в наступний голосовий виклик */
static bool s_taPosCall = false;             /* ISR: дозвіл поточного виклику (з DMR_STATE_TX_START_5) */
static bool s_taGpsInFrame = false;          /* ISR: GPS-блок записано в поточний суперкадр */
static volatile bool s_taGpsOnAir = false;   /* ISR -> UI: суперкадр із GPS-блоком вийшов в ефір */

static bool hrc6000TaPositionValid(void)
{
	return s_taPosCall;
}
#else
#define hrc6000TaPositionValid() settingsLocationIsValid()
#endif

uint8_t getCurrentTATxFlag(void)
{
	uint8_t flag;
	uint8_t taTxFlagTS1 = currentChannelData->flag1 & 0x03;
	uint8_t taTxFlagTS2 = (currentChannelData->flag1 >> 2) & 0x03;

	if (currentRadioDevice->trxDMRModeTx == DMR_MODE_DMO)
	{
		flag = taTxFlagTS1 | taTxFlagTS2;
	}
	else
	{
		flag = ((trxGetDMRTimeSlot() == 0) ? taTxFlagTS1 : taTxFlagTS2);
	}

	if ((flag == TA_TX_APRS) && (hrc6000TaPositionValid() == false))
	{
		flag = TA_TX_OFF;
	}
#if defined(USING_EXTERNAL_DEBUGGER)
	SEGGER_RTT_printf(0, "%02x\n",flag);
#endif

	return flag;
}

static void hrc6000WriteSPIRegister0x04Multi(const uint8_t values[][2], uint8_t length)
{
	for(uint8_t i = 0; i < length; i++)
	{
		SPI0WritePageRegByte(0x04, values[i][0], values[i][1]);
	}
}

//Updated by G4EML to reflect the sequence used by the official TYT firmware on the MD-9600

void HRC6000Init(void)
{
	hrc.inIRQHandler = false;

	// Wake up C6000
	HAL_GPIO_WritePin(C6000_PWD_GPIO_Port, C6000_PWD_Pin, 0);
	vTaskDelay((10U / portTICK_PERIOD_MS));

	// initialise clocks
	hrc6000WriteSPIRegister0x04Multi(spiInitReg0x04_PLL, (sizeof(spiInitReg0x04_PLL) / sizeof(spiInitReg0x04_PLL[0])));

	//Initial setup
	hrc6000WriteSPIRegister0x04Multi(spiInitReg0x04MultiInit1, (sizeof(spiInitReg0x04MultiInit1) / sizeof(spiInitReg0x04MultiInit1[0])));

	//Send multiple byte setup
	SPI0WritePageRegByteArray(0x04, 0x11, spi_init_values_7, 0x2C);

	//reset and send open music (I think this possibly inits the vocoder)
	hrc6000WriteSPIRegister0x04Multi(spiInitReg0x04MultiInit2, (sizeof(spiInitReg0x04MultiInit2) / sizeof(spiInitReg0x04MultiInit2[0])));

	// send 128 0x7Fs to bank 3
	const int SIZE_OF_FILL_BUFFER = 128;
	uint8_t spi_values[SIZE_OF_FILL_BUFFER];
	memset(spi_values, 0x7F, SIZE_OF_FILL_BUFFER);
	SPI0WritePageRegByteArray(0x03, 0x00, spi_values, SIZE_OF_FILL_BUFFER);

	//reset open music and set DMR ID
	hrc6000WriteSPIRegister0x04Multi(spiInitReg0x04MultiInit3, (sizeof(spiInitReg0x04MultiInit3) / sizeof(spiInitReg0x04MultiInit3[0])));

	//send auxiliary config registers
	SPI0WritePageRegByteArray(0x01, 0x10, spi_init_values_2, 0x20);
	SPI0WritePageRegByteArray(0x01, 0x30, spi_init_values_3, 0x10);
	SPI0WritePageRegByteArray(0x01, 0x40, spi_init_values_4, 0x07);
	SPI0WritePageRegByteArray(0x01, 0x50, spi_init_values_5, 0x05);
//	SPI0WritePageRegByteArray(0x01, 0x60, spi_init_values_6, 0x60);

	//set a few more auxiliary config registers
	SPI0WritePageRegByte(0x01, 0x52, 0x08);
	SPI0WritePageRegByte(0x01, 0x53, 0xEB);
	SPI0WritePageRegByte(0x01, 0x54, 0x78);
	SPI0WritePageRegByte(0x01, 0x45, 0x1E);
	SPI0WritePageRegByte(0x01, 0x37, 0x50);
	SPI0WritePageRegByte(0x01, 0x35, 0xFF);

	//More Initialisation
	hrc6000WriteSPIRegister0x04Multi(spiInitReg0x04MultiInit4, (sizeof(spiInitReg0x04MultiInit4) / sizeof(spiInitReg0x04MultiInit4[0])));

	//set a few more auxiliary config registers
	SPI0WritePageRegByte(0x01, 0x54, 0x78);
	SPI0WritePageRegByte(0x01, 0x24, 0x00);
	SPI0WritePageRegByte(0x01, 0x25, 0x00);
	SPI0WritePageRegByte(0x01, 0x26, 0x00);
	SPI0WritePageRegByte(0x01, 0x27, 0x00);

	//initialise ready to receive
	SPI0WritePageRegByte(0x04, 0x41, 0x40);   //Rx in next Slot
	SPI0WritePageRegByte(0x04, 0x56, 0x00);	  //Unknown Register
	SPI0WritePageRegByte(0x04, 0x5C, 0x09);	  //Unknown Register
	SPI0WritePageRegByte(0x04, 0x5F, 0xF0);	  //Set Sync detect to MS, BS, TDMA1 and TDMA2

	//set the MS Synch pattern
	SPI0WritePageRegByteArray(0x01, 0x04, MS_sync_pattern, 0x06);

	//final init
	SPI0WritePageRegByte(0x04, 0x11, 0x80);		//Set local chan mode
	SPI0WritePageRegByte(0x04, 0x81, 0x19);		//Interrupt Masks
	SPI0WritePageRegByte(0x04, 0x85, 0x00);		//Disable Interrupts


	HRC6000SetMicGainDMR(nonVolatileSettings.micGainDMR);

	HRC6000ClearActiveDMRID();
	HRC6000InitDTMF();						// initialise the DTMF Tones/
}

void HRC6000FlushMusic(void)
{
	// send 128 0x7Fs to bank 3
	const int SIZE_OF_FILL_BUFFER = 128;
	uint8_t spi_values[SIZE_OF_FILL_BUFFER];


	HRC6000SetDmrRxGain(-15);							//temporarily set the gain to -15dB. Any less and the buffer flush doesn't seem to work.

	SPI0WritePageRegByte(0x04, 0x06, 0x22);				//set open music mode
	memset(spi_values, 0x7F, SIZE_OF_FILL_BUFFER);
	SPI0WritePageRegByteArray(0x03, 0x00, spi_values, SIZE_OF_FILL_BUFFER);
	SPI0WritePageRegByte(0x04, 0x06, 0x20);				//reset open music mode

	HRC6000SetDmrRxGain(getVolumeControl());			//restore gain to the volume control setting
}


void HRC6000SetMicGainDMR(uint8_t gain)
{
	SPI0WritePageRegByte(0x04, 0xE4, 0x20 + gain);
}

static inline bool hrc6000CrcIsValid(void)
{
	if ((settingsUsbMode != USB_MODE_HOTSPOT) && settingsIsOptionBitSet(BIT_DMR_CRC_IGNORED))
	{
		return true;
	}

	return hrc.rxCRCisValid;
}

static int hrc6000GetTSTimeoutValue(void)
{
	if (uiDataGlobal.Scan.active)
	{
		if ((uiDataGlobal.Scan.state == SCAN_STATE_SHORT_PAUSED) || (uiDataGlobal.Scan.state == SCAN_STATE_SCANNING))
		{
			return TS_SYNC_SCAN_TIMEOUT;
		}
	}

	if (monitorModeData.isEnabled)
	{
		return (hrc.hasAudioData ? (nonVolatileSettings.dmrCaptureTimeout * 1000) : TS_SYNC_SCAN_TIMEOUT);
	}

	return ((hrc.transmissionEnabled || hrc.hasAudioData) ? (nonVolatileSettings.dmrCaptureTimeout * 1000) : TS_SYNC_STARTUP_TIMEOUT);
}

static inline bool hrc6000CheckTimeSlotFilter(void)
{
	if (hrc.transmissionEnabled)
	{
		return (hrc.timeCode == trxGetDMRTimeSlot());
	}
	else
	{
		if (nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN)
		{
			int currentTS = (((hrc.tsAgreed == TS_IS_LOCKED) && (hrc.tsLockedTS != -1)) ? hrc.tsLockedTS : trxGetDMRTimeSlot());

			dmrMonitorCapturedTS = currentTS;
			hrc.dmrMonitorCapturedTimeout = nonVolatileSettings.dmrCaptureTimeout * 1000;

			return (hrc.timeCode == currentTS);
		}
		else
		{
			if ((hrc.timeCode != -1) && (hrc.tsAgreed > TS_STABLE_THRESHOLD) && ((dmrMonitorCapturedTS == -1) || (dmrMonitorCapturedTS == hrc.timeCode)))
			{
				dmrMonitorCapturedTS = hrc.timeCode;
				hrc.dmrMonitorCapturedTimeout = hrc6000GetTSTimeoutValue();
				return true;
			}
		}
	}

	return false;
}

bool HRC6000CheckTalkGroupFilter(void)
{
	if (((hrc.receivedTgOrPcId >> 24) == PC_CALL_FLAG) && (settingsUsbMode != USB_MODE_HOTSPOT))
	{
		// Handle private calls if they are allowed
		if((nonVolatileSettings.privateCalls != 0) || ((trxTalkGroupOrPcId >> 24) == PC_CALL_FLAG))
		{
			// Monitor all private calls if DMR filter = None. Only allow private call to this radio in other cases.
			if((nonVolatileSettings.dmrDestinationFilter == DMR_DESTINATION_FILTER_NONE) || (hrc.receivedTgOrPcId == (trxDMRID | (PC_CALL_FLAG << 24))))
			{
				return true;
			}
		}
		else
		{
			return false;
		}
	}

	// All call bypasses filtering
	if (hrc.receivedTgOrPcId == ALL_CALL_VALUE)
	{
		return true;
	}


	switch(nonVolatileSettings.dmrDestinationFilter)
	{
		case DMR_DESTINATION_FILTER_TG:
			return ((trxTalkGroupOrPcId & 0x00FFFFFF) == hrc.receivedTgOrPcId);
			break;

		case DMR_DESTINATION_FILTER_DC:
			return codeplugContactsContainsPC(hrc.receivedSrcId);
			break;

		case DMR_DESTINATION_FILTER_RXG:
			for(int i = 0; i < currentRxGroupData.NOT_IN_CODEPLUG_numTGsInGroup; i++)
			{
				if (currentRxGroupData.NOT_IN_CODEPLUG_contactsTG[i] == hrc.receivedTgOrPcId)
				{
					return true;
				}
			}

			// Also include currently selected talkgroup even if it is not in the RXG
			if ((trxTalkGroupOrPcId & 0x00FFFFFF) == hrc.receivedTgOrPcId)
			{
				return true;
			}

			return false;
			break;

		default:
			break;
	}

	return true;
}

static bool hrc6000CheckColourCodeFilter(void)
{
	return (hrc.rxColorCode == trxGetDMRColourCode());
}

static void hrc6000TransmitTalkerAlias(void)
{
	int loopSize;
	uint8_t flag = getCurrentTATxFlag();

	switch(flag)
	{
		case TA_TX_APRS:
			loopSize = 2;
		break;
		case TA_TX_TEXT:
			loopSize = 9;
		break;
		case TA_TX_BOTH:
			loopSize = (hrc6000TaPositionValid() == false) ? 9 : 11;
		break;
		default:
			loopSize = 0;// This should not occur as this function should not be called if the flag is TA_TX_OFF
			break;
	}

	if (hrc.TAPhase % 2 == 0)
	{
		hrc6000SendPcOrTgLCHeader();
	}
	else
	{
		uint8_t TA_LCBuf[LC_DATA_LENGTH] = {0,0,0,0,0,0,0,0,0,0,0,0};
		int taPosition = 2;
		int taOffset, taLength;
		uint32_t phase = hrc.TAPhase / 2;

		if (flag == TA_TX_APRS)
		{
			phase = 4;
		}

		switch(phase)
		{
			case 0:
				taPosition 	= 3;
				TA_LCBuf[2]= (0x01 << 6) | (strlen(hrc.talkAliasText) << 1);
				taOffset	= 0;
				taLength	= 6;
				break;
			case 1:
				taOffset	= 6;
				taLength	= 7;
				break;
			case 2:
				taOffset	= 13;
				taLength	= 7;
				break;
			case 3:
				taOffset	= 20;
				taLength	= 7;
				break;
			case 4:
				taOffset	= 20;// not used for this phase
				taLength	= 7;
				break;
			default:
				taOffset	= 0;
				taLength	= 0;
				break;
		}

		TA_LCBuf[0]= (phase) + 0x04;

		if (phase <= 3)
		{
			memcpy(&TA_LCBuf[taPosition], &hrc.talkAliasText[taOffset], taLength);
		}
		else
		{
			memcpy(&TA_LCBuf[taPosition], &hrc.talkAliasLocation[0], 7);
#if defined(DMR_POS)
			s_taGpsInFrame = true;   // R138-TAONLY: «передано» -- коли цей суперкадр дійде до burst F
#endif
		}

		SPI0WritePageRegByteArray(0x02, 0x00, (uint8_t*)TA_LCBuf, taPosition + taLength);// put LC into hardware
	}


	hrc.TAPhase = ((hrc.TAPhase + 1) % loopSize);
}

#if defined(ENABLE_AES) && defined(DMR_AES_DIAG_RX)
static uint8_t diagRawDt, diagRawSc;   // AES-fix3: контекст останнього reg 0x51 для hrc6000HandleLCData (лише RAM діагностичної збірки)
#endif

#if defined(ENABLE_AES) && defined(DMR_AES_DIAG_RX)
// AES-fix6 G1/G2: PI-burst-и ДО стокового фільтра у hrc6000SysReceivedDataInt. Лічильники й кільця -- у dmr_aes_hook.c.
// G2 (лише за режимом USB 0xB6 > 0): LC відкинутого burst-а -> dmrAesRxPI(); з нього більше нічого не береться.
static void hrc6000AesPiPreFilter(int dt, int sc, int piRaw, int piEff)
{
	uint8_t rx = ((slotState == DMR_STATE_RX_1) || (slotState == DMR_STATE_RX_2)) ? 1 : 0;
	int fl = dmrAesDiagPiClassify((uint8_t)dt, (uint8_t)sc, rx, (uint8_t)(piRaw ? 1 : 0), (uint8_t)(piEff ? 1 : 0),
			hrc6000CrcIsValid() ? 1 : 0, hrc6000CheckColourCodeFilter() ? 1 : 0);

	if (fl & PIF_LOG)
	{
		uint8_t lc[LC_DATA_LENGTH];

		if (SPI0ReadPageRegByteArray(0x02, 0x00, lc, LC_DATA_LENGTH) == kStatus_Success)
		{
			dmrAesDiagPiLog(fl, (uint8_t)dt, (uint8_t)slotState, lc);
			if (fl & (PIF_FEED_PI | PIF_FEED_DT0))
			{
				dmrAesRxPI(lc, LC_DATA_LENGTH);
			}
		}
	}
}
#endif

static void hrc6000HandleLCData(void)
{
	uint8_t LCBuf[LC_DATA_LENGTH];
	bool lcResult = (SPI0ReadPageRegByteArray(0x02, 0x00, LCBuf, LC_DATA_LENGTH) == kStatus_Success); // read the LC from the C6000
#if defined(TA_DIAG)
	// R88: діагностика -- гістограма FLCO усіх LC з правильним CRC (будь-який слот), без жодного впливу на фільтри нижче
	if (lcResult)
	{
		if (hrc6000CrcIsValid())
		{
			taDiagRawLC(LCBuf);
		}
		else
		{
			taDiagNoteBadCrc();
		}
	}
#endif
#ifdef ENABLE_AES
	// Only a CRC-valid LC can be a real PI header. Parsing every (often garbage) LC read
	// let voice/partial LCs with byte[1]==0x10 spuriously re-init the AES state mid-call,
	// zeroing the IV for frames 2..6 of each superframe.
	if (lcResult && hrc6000CrcIsValid())
	{
#ifdef DMR_AES_DIAG_RX
		// AES-fix3 C1 (лише вимірювання): сирі 12 байтів LC, які віддав чип, ДО будь-якого розбору.
		dmrAesDiagRawLC(LCBuf);
		{
			// Кандидат у EMB Single Block: чип на TX бере його з page 0x02:0x29..0x2C. Чи віддає він ті самі регістри на RX --
			// ГІПОТЕЗА, перевіряється цим дампом (нульові/незмінні байти = не віддає). Читаємо лише на EMB-перериванні
			// (syncClass 0, див. коментар до hrc6000SysReceivedDataInt) і на voice burst F (seq 6) -- інакше кільце забивається.
			if ((diagRawSc == 0) || ((diagRawSc == SYNC_CLASS_VOICE) && ((diagRawDt & 0x07) == 6)))
			{
				uint8_t embRaw[4];
				if (SPI0ReadPageRegByteArray(0x02, 0x29, embRaw, 4) == kStatus_Success)
				{
					dmrAesDiagEmb(embRaw);
				}
			}
		}
#endif
		dmrAesRxPI(LCBuf, LC_DATA_LENGTH);
	}
#endif

	if (lcResult && hrc6000CrcIsValid() && hrc.ccHold && (hrc.tsAgreed > TS_STABLE_THRESHOLD))
	{
		bool lcSent = false;

		if ((((LCBuf[0] == TG_CALL_FLAG) || (LCBuf[0] == PC_CALL_FLAG))
				|| ((LCBuf[0] >= DMR_EMBEDDED_DATA_TALKER_ALIAS_HEADER) && (LCBuf[0] <= DMR_EMBEDDED_DATA_GPS_INFO))) &&
				(((settingsUsbMode == USB_MODE_HOTSPOT) || (memcmp((uint8_t *)hrc.previousLCBuf, LCBuf, LC_DATA_LENGTH) != 0)) ||
						(monitorModeData.isEnabled && monitorModeData.dmrIsValid && (monitorModeData.qsoInfoUpdated == false))))
		{
			if (((currentRadioDevice->trxDMRModeRx == DMR_MODE_DMO) || hrc6000CheckTimeSlotFilter()) && hrc6000CheckColourCodeFilter()) // only do this for the selected timeslot, or when in Active mode
			{
#if defined(TA_DIAG)
				taDiagCallLC(LCBuf);   // R88: діагностика -- запис виклику / блоків TA / блока GPS (лише читання LCBuf)
#endif
				if ((LCBuf[0] == TG_CALL_FLAG) || (LCBuf[0] == PC_CALL_FLAG))
				{
					uint32_t prevTgOrPcId = hrc.receivedTgOrPcId;
					uint32_t prevSrcId = hrc.receivedSrcId;

					hrc.receivedTgOrPcId = (LCBuf[0] << 24) + (LCBuf[3] << 16) + (LCBuf[4] << 8) + (LCBuf[5] << 0); // used by the call accept filter
					hrc.receivedSrcId    = (LCBuf[6] << 16) + (LCBuf[7] << 8) + (LCBuf[8] << 0); // used by the call accept filter

					if ((hrc.receivedTgOrPcId != 0) && (hrc.receivedSrcId != 0) && HRC6000CheckTalkGroupFilter() &&
							((settingsUsbMode == USB_MODE_HOTSPOT) || (hrc.qsoDataSeqCount >= QSODATA_THRESHOLD_COUNT))) // only store the data if its actually valid
					{
						if (monitorModeData.isEnabled && monitorModeData.dmrIsValid &&
								(monitorModeData.dmrFrameSkip == 0) && monitorModeData.qsoInfoUpdated && (updateLastHeard == false))
						{
							monitorModeData.qsoInfoUpdated = false;
						}

						if ((monitorModeData.isEnabled && monitorModeData.dmrIsValid &&
								(monitorModeData.dmrFrameSkip == 0) && ((monitorModeData.qsoInfoUpdated == false))) ||
								((monitorModeData.isEnabled == false) && (updateLastHeard == false)))
						{
							memcpy((uint8_t *)DMR_frame_buffer, LCBuf, LC_DATA_LENGTH);
							// Don't update the screen until it's synced, or after the QSO turn has ended
							lcSent = updateLastHeard = ((slotState != DMR_STATE_IDLE) && (hrc.qsoDataTimeout > 0));
							monitorModeData.qsoInfoUpdated = true;

							if (uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_STARTED)
							{
								// ID or TG/PC has changed too fast (mostly because people are stepping on others toes),
								// hence we were unable to play the CALLER_HAS_ENDED beep.
								if (((prevTgOrPcId > 0) && (prevTgOrPcId != hrc.receivedTgOrPcId)) ||
										((prevSrcId > 0) && (prevSrcId != hrc.receivedSrcId)))
								{
									if ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_STARTED) && ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_ENDED) == 0))
									{
										uiDataGlobal.rxBeepState |= (RX_BEEP_TALKER_HAS_ENDED | RX_BEEP_TALKER_HAS_ENDED_EXEC);
									}

									// Clearing this bit, as we don't want the qso info timeout trigger that beep again.
									uiDataGlobal.rxBeepState &= ~(RX_BEEP_TALKER_IDENTIFIED | RX_BEEP_TALKER_HAS_STARTED | RX_BEEP_TALKER_HAS_STARTED_EXEC);
								}
								else
								{
									uiDataGlobal.rxBeepState |= RX_BEEP_TALKER_IDENTIFIED;

									if ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_STARTED) == 0)
									{
										uiDataGlobal.rxBeepState |= (RX_BEEP_TALKER_HAS_STARTED | RX_BEEP_TALKER_HAS_STARTED_EXEC);
									}
								}
							}
						}
					}
				}
				else
				{
					if ((updateLastHeard == false) && (hrc.receivedTgOrPcId != 0) && HRC6000CheckTalkGroupFilter() &&
							((settingsUsbMode == USB_MODE_HOTSPOT) || (hrc.qsoDataSeqCount >= QSODATA_THRESHOLD_COUNT)))
					{
						if (monitorModeData.isEnabled && monitorModeData.dmrIsValid &&
								(monitorModeData.dmrFrameSkip == 0) && monitorModeData.qsoInfoUpdated)
						{
							monitorModeData.qsoInfoUpdated = false;
						}

						if ((monitorModeData.isEnabled && monitorModeData.dmrIsValid &&
								(monitorModeData.dmrFrameSkip == 0) && (((monitorModeData.qsoInfoUpdated == false)) && (hrc.receivedSrcId != 0))) ||
								(monitorModeData.isEnabled == false))
						{
							memcpy((uint8_t *)DMR_frame_buffer, LCBuf, LC_DATA_LENGTH);
							// Don't update the screen until it's synced, or after the QSO turn has ended
							lcSent = updateLastHeard = ((slotState != DMR_STATE_IDLE) && (hrc.qsoDataTimeout > 0));
							monitorModeData.qsoInfoUpdated = true;

							if (uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_STARTED)
							{
								if ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_IDENTIFIED) == 0)
								{
									uiDataGlobal.rxBeepState |= RX_BEEP_TALKER_IDENTIFIED;
								}

								if ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_STARTED) == 0)
								{
									uiDataGlobal.rxBeepState |= (RX_BEEP_TALKER_HAS_STARTED | RX_BEEP_TALKER_HAS_STARTED_EXEC);
								}
							}
						}
					}
				}
			}
		}

		if (lcSent) // only track LC data sent.
		{
			memcpy((uint8_t *)hrc.previousLCBuf, LCBuf, LC_DATA_LENGTH);
		}
	}
}

#ifdef CPU_MK22FN512VLL12
void PORTC_IRQHandler(void)
{
//#warning port to MDUV380

	hrc.inIRQHandler = true;

	if (interruptsWasPinTriggered(Port_INT_C6000_SYS, Pin_INT_C6000_SYS))
	{
		if (rxPowerSavingIsRxOn())
		{
			hrc6000SysInterruptHandler();
		}
		interruptsClearPinFlags(Port_INT_C6000_SYS, Pin_INT_C6000_SYS);
	}

	if (interruptsWasPinTriggered(Port_INT_C6000_RF_RX, Pin_INT_C6000_TS))
	{
		hrc6000TimeslotInterruptHandler();
		interruptsClearPinFlags(Port_INT_C6000_RF_RX, Pin_INT_C6000_TS);
	}

	if (interruptsWasPinTriggered(Port_INT_C6000_RF_RX, Pin_INT_C6000_RF_RX))
	{
		hrc6000RxInterruptHandler();
		interruptsClearPinFlags(Port_INT_C6000_RF_RX, Pin_INT_C6000_RF_RX);
	}

	if (interruptsWasPinTriggered(Port_INT_C6000_RF_TX, Pin_INT_C6000_RF_TX))
	{
		hrc6000TxInterruptHandler();
		interruptsClearPinFlags(Port_INT_C6000_RF_TX, Pin_INT_C6000_RF_TX);
	}

	hrc.interruptTimeout = 0;
	hrc.inIRQHandler = false;

	/* Add for ARM errata 838869, affects Cortex-M4, Cortex-M4F Store immediate overlapping
    exception return operation might vector to incorrect interrupt */
	__DSB();

}
#endif
static inline void hrc6000SysSendRejectedInt(void)
{
}

static inline void hrc6000SysSendStartInt(void)
{
	SPI0ReadPageRegByte(0x04, 0x84, &reg_0x84);  //Read sub status register

	/*
		The sub-status registers indicate
		seven interrupts that initiate the transmission, including:
		Bit7: Voice transmission starts

		Bit6: OACSU requests to send interrupts, including first-time send and resend requests.

		Bit5: End-to-end voice enhanced encryption interrupt, including EMB72bits update interrupt
		and voice 216bits key update interrupt, which are distinguished by Bit5~Bit4 of Register
		0x88, where 01 indicates EMB72bits update interrupt and 10 indicates voice 216bits key update interrupt.

		Bit4: 	The Vocoder configuration returns an interrupt (this interrupt is sent by the HR_C6000
				to the MCU when the MCU manually configures the AMBE3000). This interrupt is only
				valid when using the external AMBE3000 vocoder.

		Bit3: Data transmission starts

		Bit2: Data partial retransmission

		Bit1: Data retransmission

		Bit0: The vocoder is initialized to an interrupt. This interrupt is only valid when using an external AMBE3000 or AMBE1000 vocoder.

		In MSK mode, there is no sub-interrupt status.
	 */
}

static inline void hrc6000SysSendEndInt(void)
{
	SPI0ReadPageRegByte(0x04, 0x86, &reg_0x86);  //Read Interrupt Flag Register2

	/*
		In DMR mode, there is a sub-status register 0x86 at the end of the transmission, and the
		corresponding interrupt can be masked by 0x87. The sub-status register indicates six interrupts that
		generate the end of the transmission, including:

		Bit7: 	Indicates that the service transmission is completely terminated, including voice and data.
				The MCU distinguishes whether the voice or data is sent this time. Confirming that the
				data service is received is the response packet that receives the correct feedback.

		Bit6: 	Indicates that a Fragment length confirmation packet is sent in the sliding window data
				service without immediate feedback.

		Bit5: VoiceOACSU wait timeout

		Bit4: 	The Layer 2 mode handles the interrupt. The MCU sends the configuration information
				to the last processing timing of the chip to control the interrupt. If after the interrupt, the
				MCU has not written all the information to be sent in the next frame to the chip, the next
				time slot cannot be Configured to send time slots. This interrupt is only valid when the chip
				is operating in Layer 2 mode.

		Bit3: 	indicates that a Fragment that needs to be fed back confirms the completion of the data
				packet transmission. The interrupt is mainly applied to the acknowledgment message after
				all the data packets have been sent or the data packet that needs to be fed back in the sliding
				window data service is sent to the MCU to start waiting for the timing of the Response
				packet. Device.

		Bit2 : ShortLC Receive Interrupt

		Bit1: BS activation timeout interrupt

		In MSK mode, there is no substate interrupt.
	 */
}

static inline void hrc6000SysPostAccessInt(void)
{
	/*
			In DMR mode, the access interrupt has no sub-status register.
			After receiving the interrupt, it indicates that the access voice communication mode is post-access. the way.

			In MSK mode, this interrupt has no substatus registers.
	 */
#ifdef DMR_AES_DIAG_RX
	// AES diag: record EVERY chip Late-Entry interrupt (reg 0x82 bit4) firing + the slotState
	// it fired in, so we can see whether the IDLE gate below drops it on rapid re-PTT.
	dmrAesDiagLateEntry((uint8_t)slotState,
		((slotState == DMR_STATE_IDLE) && hrc.ccHold && hrc6000CheckColourCodeFilter()) ? 1 : 0);
#endif
	// Late entry into ongoing RX
	if ((slotState == DMR_STATE_IDLE) && hrc.ccHold && hrc6000CheckColourCodeFilter())
	{
		codecInit(false);
		LedWrite(LED_GREEN, 1);

		SPI0WritePageRegByte(0x04, 0x41, 0x50);     //Receive only in next timeslot
		slotState = DMR_STATE_RX_1;
		hrc.hasEncodedAudio = false;
		hrc.receivedFramesCount = -1;
		hrc.insertSilenceFrame = false;
		hrc.tsAgreed = 0;
		hrc.tsDisagreed = 0;
		hrc.tsLockedTS = -1;
		hrc.qsoDataSeqCount = 0;
		hrc.hasAudioData = false;
		hrc.qsoDataTimeout = 0;
		hrc.skipOneTS = false;
		memset((uint8_t *)hrc.previousLCBuf, 0x00, LC_DATA_LENGTH); // Ensure the LC data will be send to the UI.
		lastHeardClearLastID();// Tell the LastHeard system that this is a new start

		hrc.skipCount = 2;// RC. seems to be something to do with late entry but I'm but sure what, or whether its still needed

		if (settingsUsbMode == USB_MODE_HOTSPOT)
		{
			DMR_frame_buffer[AMBE_AUDIO_LENGTH + LC_DATA_LENGTH] = HOTSPOT_RX_START_LATE;
			hrc.hotspotDMRRxFrameBufferAvailable = true;
		}
	}
}

#if defined(ENABLE_DMR_DATA) && defined(ENABLE_AES)
// Encrypted-SMS RX: the chip BPTC-decodes + CRC-checks each data-sync burst and presents
// its 96 info bits at page 0x02 (the same path the PI header uses). Hand Data Header (6)
// and Rate-1/2 (7) bursts to the SMS reassembler; it accumulates the PDU and the main loop
// (dmrSmsRxTick) decrypts + stores it. Skip our own TX echoes.
// fix3 (2026-10-02): винесено в окрему функцію -- її кличуть або РАНО (до фільтра RX-стану,
// для data 6/7/8 при увімкненому «RX обхід»), або на старому місці. Один burst -- один виклик.
static void hrc6000SmsDataHook(int rxDataType)
{
	// R135-HOTSPOT: у Hotspot SMS і RCTL (зокрема стокові CSBK) з ефіру не обробляються: квитанція
	// була б передачею посеред роботи хотспота, а trxDMRID тут -- ID абонента з мережі, не наш.
	if (settingsUsbMode == USB_MODE_HOTSPOT)
	{
		return;
	}

	int crcOk = hrc6000CrcIsValid() ? 1 : 0;
	dmrSmsRxDiagBurst(rxDataType, crcOk);   // log every data-sync burst (any type/CRC)
	// Сирі 12 інфо-байтів (сторінка 0x02) потрібні SMS/RCTL (типи 6/7). Плюс, під час
	// реверсу стокового протоколу керування (RCTL_COMPAT.md) -- для БУДЬ-ЯКОГО типу, коли
	// з ПК увімкнено захоплення (dmrRctlCapArmed): стокова TYT шле Radio Check/Stun як CSBK
	// (тип 3), якого шлях 6/7 не бачить. У звичайній роботі capArmed=0 -> зайвого SPI-читання
	// в ISR немає. Сторінку читаємо ОДИН раз на обидві потреби.
	bool wantBurst  = (crcOk && (rxDataType == 7));
	// Data header (тип 6) читаємо НЕЗАЛЕЖНО від апаратного crcOk (2026-09-30, запис BBD_0000):
	// стокова шле квитанцію `01 40 ...` з валідним CRC ~120 мс після нашого останнього блока,
	// а банера «доставлено» немає. Та сама картина, що й з CSBK нижче: відповідь одразу після
	// нашої передачі HW позначає CRC-невалідною. Рішення -- dmrSmsRxHdrAccept(): HW ok, або
	// програмний CRC16 ^ 0xCCCC сходиться; інакше відкинути. Тип 7 не чіпаємо.
	bool wantHdr    = (rxDataType == 6);
	// rate-3/4 (тип 8): стокова шле SMS саме так, 18 інфо-байтів/burst. НЕ гейтуємо на
	// crcOk (per-burst CRC для rate-3/4 недостовірний) -- цілісність гарантує CRC32 усього
	// PDU у збирачі, а зіпсовані блоки просто не дадуть валідний PDU (стокова ретранслює).
	bool want34     = (rxDataType == 8);
	// CSBK (тип 3) беремо БЕЗ апаратного crcOk. Причина: під час реверсу виявилось, що
	// квитанція цілі не видна в crcOk-захопленні (див. wantCap нижче), тобто HW
	// її відкидає. Цілісність від цього не страждає: і dmr_rctl_stock_parse(), і _parse_ack()
	// самі перевіряють CRC16 програмно (та сама формула, ^0xA5A5), тож шум
	// відсіюється на рівень вище, а не втрачається разом із квитанцією.
	bool wantStock  = (rxDataType == 3);   // стоковий RCTL -- CSBK (команда або квитанція)
	// Під час реверсу ловимо ВСЕ, навіть CRC-невалідне: квитанція-відповідь цілі могла
	// приходити з CRC, який HW відкидає, тож у звичайному (crcOk) захопленні її не видно.
	bool wantCap    = dmrRctlCapArmed();
	if (wantBurst || wantHdr || want34 || wantStock || wantCap)
	{
		// 18 байтів: вистачає і для rate-3/4 (18), і для rate-1/2/CSBK (12 -- зайве ігнорується).
		uint8_t dataBurst[18];
		if (SPI0ReadPageRegByteArray(0x02, 0x00, dataBurst, 18) == kStatus_Success)
		{
			if (wantHdr && dmrSmsRxHdrAccept(crcOk, dataBurst))
			{
				dmrSmsRxBurst(rxDataType, dataBurst);
				dmrRctlRxBurst(rxDataType, dataBurst); // паралельний, незалежний збирач RCTL
			}
			if (wantBurst)
			{
				dmrSmsRxBurst(rxDataType, dataBurst);
				dmrRctlRxBurst(rxDataType, dataBurst); // паралельний, незалежний збирач RCTL
			}
			if (want34)
			{
				dmrSmsRxBurst(rxDataType, dataBurst); // навантаження SMS у rate-3/4 (18 Б)
			}
			if (wantStock)
			{
				dmrRctlStockRxBurst(dataBurst); // стокова команда керування (форк як ціль)
			}
			if (wantCap)
			{
				// Старший біт type = статус CRC (0x80 -> CRC невалідний), щоб у дампі
				// відрізняти «брудні» burst-и (напр. відповідь цілі) від чистих.
				dmrRctlCapBurst(rxDataType | (crcOk ? 0 : 0x80), dataBurst);
			}
		}
	}
}
#endif

static inline void hrc6000SysReceivedDataInt(void)
{
	/*
		In DMR mode, this interrupt has no sub-status register, but the error and receive type of its received
		data is given by the 0x51 register. The DLLRecvDataType, DLLRecvCRC are used to indicate the
		received data type and the error status, and the MCU accordingly performs the corresponding status.

		Display, you can also block the corresponding interrupt.
		In MSK mode, this interrupt has no substate interrupts.

		The FMB frame's EMB information parsing completion prompt is also the completion of the
		interrupt, which is distinguished by judging the 0x51 register SyncClass=0.
	 */
	int rxDataType;
	int rxSyncClass;
	int rxPrivacyIndicator;
	int rxSyncType;


	if (SPI0ReadPageRegByte(0x04, 0x51, &reg_0x51) != kStatus_Success)
	{
		hrc.rxCRCisValid = false;
		return;
	}

	//read_SPI_page_reg_byte_SPI0(0x04, 0x57, &reg_0x57);// Kai said that the official firmware uses this register instead of 0x52 for the timecode

	rxDataType = (reg_0x51 >> 4) & 0x0F;//Data Type or Voice Frame sequence number
	rxSyncClass = (reg_0x51 >> 0) & 0x03;//Received Sync Class  0=Sync Header 1=Voice 2=data 3=RC
	hrc.rxCRCisValid = (((reg_0x51 >> 2) & 0x01) == 0);// CRC is OK if its 0
	rxPrivacyIndicator = (reg_0x51 >> 3) & 0x01;
#if defined(ENABLE_AES) && defined(DMR_AES_DIAG_RX)
	const int rxPrivacyRaw = rxPrivacyIndicator; // AES-fix6: СИРИЙ біт ДО перекриття нижче (при завантаженому ключі rxPrivacyIndicator стає 0)
#endif
	#ifdef ENABLE_AES
	if (dmr_aes_first_keyid() >= 0)
	{
		// AES-збірка: пропускаємо в розшифровку, а не скидаємо, але лише якщо реально
		// завантажено хоч один ключ - інакше ця рація однаково нічого не розшифрує,
		// тож немає сенсу послаблювати захист від сміттєвого/чужого приватного сигналу.
		rxPrivacyIndicator = 0;
	}
	#endif

	if (SPI0ReadPageRegByte(0x04, 0x5f, &reg_0x5F) != kStatus_Success)
	{
		return;
	}

	rxSyncType = (reg_0x5F & 0x03); //received Sync Type

#if defined(ENABLE_DMR_DATA) && defined(ENABLE_AES)
	// Форк (діагностика): відмітити КОЖНЕ переривання "прийнято дані" у вікні після
	// ВЛАСНОЇ передачі -- ДО будь-яких фільтрів (CRC, колір-код, slotState). Це єдиний
	// спосіб відрізнити "рація глуха" від "чуємо, але відсікаємо на якомусь фільтрі".
	dmrRctlNoteRxDataInt(rxDataType, rxSyncClass, hrc6000CrcIsValid() ? 1 : 0,
			     hrc.transmissionEnabled ? 1 : 0);
#endif

	if (codeplugChannelGetFlag(currentChannelData, CHANNEL_FLAG_FORCE_DMO) == 0)
	{
		if (rxSyncType == BS_SYNC)       // if we are receiving from a base station (Repeater)
		{
			currentRadioDevice->trxDMRModeRx = DMR_MODE_RMO; // switch to RMO mode to allow reception
		}
		else
		{
			currentRadioDevice->trxDMRModeRx = DMR_MODE_DMO; // not base station so must be DMO
		}
	}

#if defined(ENABLE_DMR_DATA) && defined(ENABLE_AES)
	// fix3 (2026-10-02, запис BBD_0004): стокова шле CONFIRMED тричі, а форк бачив заголовок
	// лише ОДНІЄЇ спроби. Гіпотеза: фільтр RX-стану нижче (slotState RX_1/RX_2) відкидає burst з
	// апаратно невалідним CRC ДО SMS-хука, а rate-3/4 HW позначає саме так.
	//  * лічильники -- до будь-яких фільтрів (лише не наша TX і data-синхра): скільки прийшло
	//    data-переривань типу 6/8 і скільки з них цей фільтр відкинув би;
	//  * «RX обхід» (типово увімк, екран «Діагностика» стор. 2): data 6/7/8 з правильним
	//    колір-кодом віддаємо в SMS-хук ТУТ. Цілісність і так гарантують SW CRC16 заголовка
	//    (dmrSmsRxHdrAccept) і CRC32 усього PDU. Голосовий шлях і фільтр для решти -- як були.
	bool smsEarlyDone = false;
	if ((hrc.transmissionEnabled == false) && (rxSyncClass == SYNC_CLASS_DATA) &&
			(rxDataType >= 6) && (rxDataType <= 8))
	{
#if defined(ENABLE_SMS_DIAG)
		bool rxStateDrops = ((slotState == DMR_STATE_RX_1) || (slotState == DMR_STATE_RX_2)) &&
				((rxPrivacyIndicator != 0) || (hrc6000CrcIsValid() == false) || (hrc6000CheckColourCodeFilter() == false));
		dmrSmsRxEarlyNote(rxDataType, rxStateDrops ? 1 : 0);
#endif
		if (dmrSmsRxBypass() && hrc6000CheckColourCodeFilter())
		{
			hrc6000SmsDataHook(rxDataType);
			smsEarlyDone = true;
		}
	}
#endif

#if defined(ENABLE_AES) && defined(DMR_AES_DIAG_RX)
	// AES-fix6 G1/G2: усе, що робить фільтр нижче з PI-burst-ами, видно тут ДО нього; жодних побічних ефектів на сам фільтр.
	if (hrc.transmissionEnabled == false)
	{
		hrc6000AesPiPreFilter(rxDataType, rxSyncClass, rxPrivacyRaw, rxPrivacyIndicator);
	}
#endif

	if (((slotState == DMR_STATE_RX_1) || (slotState == DMR_STATE_RX_2)) &&
			((rxPrivacyIndicator != 0) || (hrc6000CrcIsValid() == false) || (hrc6000CheckColourCodeFilter() == false)))
	{
		// Something is not correct
		return;
	}

	hrc.tickCount = 0;

	// Wait for the repeater to wakeup and count the number of frames where the Timecode (TS number) is toggling correctly
	if (slotState == DMR_STATE_REPEATER_WAKE_3)
	{
		if (hrc.lastTimeCode != hrc.timeCode)
		{
			hrc.rxTSToggled++;// timecode has toggled correctly
#if defined(ENABLE_WAKE_DIAG)
			wakeDiagToggle((uint8_t)((hrc.rxTSToggled > 255) ? 255 : hrc.rxTSToggled));
#endif
		}
		else
		{
			hrc.rxTSToggled = 0;// timecode has not toggled correctly so reset the counter used in the TS state machine
		}
	}

#ifdef ENABLE_AES
	// Reset the AES RX state on a Voice LC Header (a data-sync burst, rxDataType 1 — sent only
	// in the preamble, distinct from voice burst A which is SYNC_CLASS_VOICE). This marks a call
	// START. Needed for rapid back-to-back calls: when the previous call's CRC-valid Terminator
	// is missed (fast PTT release) the decrypt state stays stuck, and the HR-C6000 hands back the
	// previous call's LC on the first iteration of the new one, so without this the new call's
	// first frames decrypt with the old (advancing) MI = garble. Clearing here lets the new
	// call's PI header reseed the MI cleanly.
	if (hrc6000CrcIsValid() && (rxSyncClass == SYNC_CLASS_DATA) && (rxDataType == 1))        // Voice LC Header
	{
#ifdef DMR_AES_DIAG_RX
		dmrAesDiagRxMark(3); // LCRESET: Voice LC Header new-call reset
#endif
		dmrAesRxEnd();
	}
#endif

	// Note only detect terminator frames in Active mode, because in passive we can see our own terminators echoed back which can be a problem

	if (hrc6000CrcIsValid() && (rxSyncClass == SYNC_CLASS_DATA) && (rxDataType == 2))        //Terminator with LC
	{
		if ((currentRadioDevice->trxDMRModeRx == DMR_MODE_DMO) && hrc6000CallAcceptFilter())
		{
#if defined(SFR_ENABLED)
			if (hrc6000SfrRptOnTerminator() == false)     // прототип П1: RX_END відкладено, доки не передамо термінатор
#endif
			{
				slotState = DMR_STATE_RX_END;
			}
#ifdef DMR_AES_DIAG_RX
			dmrAesDiagRxMark(4); // RXEND: CRC-valid Terminator
#endif
			dmrAesRxEnd(); // AES: call ended (no-op unless ENABLE_AES)
#if defined(ENABLE_DMR_DATA) && defined(ENABLE_AES)
			dmrSmsRxReset(); // drop any partial SMS data-PDU reassembly
			dmrRctlRxReset(); // те саме для RCTL (окремий, паралельний збирач)
#endif
			trxIsTransmitting = false;

			if (settingsUsbMode == USB_MODE_HOTSPOT)
			{
				DMR_frame_buffer[AMBE_AUDIO_LENGTH + LC_DATA_LENGTH] = HOTSPOT_RX_STOP;
				hrc.hotspotDMRRxFrameBufferAvailable = true;
			}
			return;
		}
		else
		{
			audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
			if ((voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false))
			{
				soundTerminateSound(); //stop any i2s sound transfers
			}
		}
	}

#if defined(ENABLE_DMR_DATA) && defined(ENABLE_AES)
	// SMS/RCTL-хук на старому місці -- лише якщо цей burst ще не віддали рано (див. smsEarlyDone).
	if ((hrc.transmissionEnabled == false) && (rxSyncClass == SYNC_CLASS_DATA) && !smsEarlyDone)
	{
		hrc6000SmsDataHook(rxDataType);
	}
#endif

	if (hrc6000CrcIsValid() && (slotState != DMR_STATE_IDLE) && (hrc.skipCount > 0) && (rxSyncClass != SYNC_CLASS_DATA) && ((rxDataType & 0x07) == 0x01))
	{
		hrc.skipCount--;
	}

	// Check for correct received packet
	if (hrc6000CrcIsValid() && (rxPrivacyIndicator == 0) && (slotState < DMR_STATE_TX_START_1))
	{
#if defined(SFR_ENABLED)
		if ((rxSyncClass == SYNC_CLASS_DATA) && (rxDataType == 1) && sfrTestRepeatOn() && hrc6000CheckColourCodeFilter())
		{
			hrc6000SfrRptOnHeader();                      // прототип П1: заголовок LC виклику -- повторити
		}
#endif
		// Start RX
		if (slotState == DMR_STATE_IDLE)
		{
			if (hrc6000CheckColourCodeFilter())// Voice LC Header
			{
				codecInit(false);
				LedWrite(LED_GREEN, 1);

				SPI0WritePageRegByte(0x04, 0x41, 0x50);     //Receive only in next timeslot
				slotState = DMR_STATE_RX_1;
				hrc.timeCode = -1;
				hrc.hasEncodedAudio = false;
				hrc.receivedFramesCount = -1;
				hrc.insertSilenceFrame = false;
				hrc.tsAgreed = 0;
				hrc.tsDisagreed = 0;
				hrc.tsLockedTS = -1;
				hrc.qsoDataSeqCount = 0;
				hrc.hasAudioData = false;
				hrc.qsoDataTimeout = 0;
				hrc.skipCount = 0;
				lastHeardClearLastID();// Tell the LastHeard system that this is a new start

				if (settingsUsbMode == USB_MODE_HOTSPOT)
				{
					DMR_frame_buffer[AMBE_AUDIO_LENGTH + LC_DATA_LENGTH] = HOTSPOT_RX_START;
					hrc.hotspotDMRRxFrameBufferAvailable = true;
				}
			}
		}
		else
		{
			int sequenceNumber = (rxDataType & 0x07);
			// Detect/decode voice packet and transfer it into the output soundbuffer

			if (((hrc.skipCount == 0) || ((hrc.receivedSrcId != 0x00) && (hrc.receivedSrcId != trxDMRID))) &&
					(rxSyncClass != SYNC_CLASS_DATA) && ((sequenceNumber >= 0x01) && (sequenceNumber <= 0x06)) &&
					(slotState == DMR_STATE_RX_1) // We are only listening on DMR_STATE_RX_1, in both DMO and RMO
					&& HRC6000CheckTalkGroupFilter() && hrc6000CheckColourCodeFilter())
			{
				bool ccLocked = (((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) == 0) ? (hrc.lastRxColorCodeCount == CC_PROBE_LOCKED) : true);

				// We just got a valid audio, while in Monitor Mode, hence, we need to
				// (re)send the QSO info
				if (monitorModeData.isEnabled)
				{
					if (monitorModeData.triggered && ccLocked)
					{
						if (monitorModeData.dmrIsValid == false)
						{
							monitorModeData.triggered = false;
							monitorModeData.qsoInfoUpdated = false;
							updateLastHeard = false;
							monitorModeData.dmrIsValid = true;
							// Hack: Skip the two first frames
							//   The HR-C6000 is returning, on the first iteration, the LC data from the previous
							//   transmission, hence the displayed QSO info are messed up on the screen at the beginning
							//   of the decoding.
							//   Skipping the first two frames circumvent the problem (but delay a bit the QSO info displaying).
							monitorModeData.dmrFrameSkip = 2;
							hrc.receivedFramesCount = -1;
							hrc.insertSilenceFrame = false;
							hrc.tsAgreed = 0;
							hrc.tsDisagreed = 0;
							hrc.tsLockedTS = -1;
							hrc.qsoDataSeqCount = 0;
							hrc.hasAudioData = false;
							hrc.qsoDataTimeout = 0;
						}
					}
				}

				// Mostly, we are only set the CC as hold if the CC filter is OFF, as the locking is handled
				// in hrc6000SysInterruptHandler(), except when the monitor mode is enabled.
				if (ccLocked || (monitorModeData.isEnabled && monitorModeData.dmrIsValid))
				{
					hrc.ccHold = true;				//don't allow CC to change if we are receiving audio
				}

				if((settingsUsbMode != USB_MODE_HOTSPOT) && ((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) == 0) &&
						(((currentRadioDevice->trxDMRModeRx == DMR_MODE_RMO) || (currentRadioDevice->trxDMRModeRx == DMR_MODE_DMO)) && (hrc.tsAgreed > TS_STABLE_THRESHOLD)))
				{
					audioAmpEnable(AUDIO_AMP_CHANNEL_RF);
				}

				if (sequenceNumber == 1)
				{
					if ((monitorModeData.isEnabled == false) ||
							(monitorModeData.isEnabled && monitorModeData.dmrIsValid && (monitorModeData.dmrFrameSkip == 0)))
					{
						// Once the TS is locked, we're waiting for QSODATA_THRESHOLD_COUNT frame's
						// sequence #1 before sending LC data to the UI. This avoid QSO_DISPLAY_CALLER_DATA retrigger,
						// mostly at the end of a QSO run.
						if ((hrc.tsAgreed == TS_IS_LOCKED) && (hrc.qsoDataSeqCount <= QSODATA_THRESHOLD_COUNT) &&
								((uiDataGlobal.Scan.active == false) || (uiDataGlobal.Scan.active && (uiDataGlobal.Scan.state == SCAN_STATE_PAUSED))))
						{
							hrc.qsoDataSeqCount++;
						}

						hrc6000TriggerPrivateCallQSODataDisplay(); // it also reset the qsoDataTimeout value.
					}

					if (monitorModeData.isEnabled && monitorModeData.dmrIsValid && monitorModeData.dmrFrameSkip)
					{
						monitorModeData.dmrFrameSkip--;

						if (monitorModeData.dmrFrameSkip == 0) // All frames are skipped, clear the last heard now.
						{
							HRC6000ClearActiveDMRID();
							lastHeardClearLastID();
							monitorModeData.qsoInfoUpdated = false;
						}
					}
				}

				SPI1ReadPageRegByteArray(0x03, 0x00, DMR_frame_buffer + LC_DATA_LENGTH, AMBE_AUDIO_LENGTH);
#if defined(SFR_ENABLED)
				if (sfrTestConfig.enabled)
				{
					sfrTestOnVoiceBurst((const uint8_t *)(DMR_frame_buffer + LC_DATA_LENGTH), sequenceNumber, ticksGetMillis());
					if (sfrTestRepeatOn())
					{
						hrc6000SfrRptOnVoice(sequenceNumber, (const uint8_t *)(DMR_frame_buffer + LC_DATA_LENGTH));
					}
				}
#endif
				dmrAesRxBurst(rxDataType & 0x07); // AES: advance superframe/keystream offset (decrypt happens in codecDecode; no-op unless ENABLE_AES)
				dmrAesRxLateEntry(rxDataType & 0x07, (const uint8_t *)(DMR_frame_buffer + LC_DATA_LENGTH)); // AES: read Late-Entry MI direct from AMBE bits (fast new-call lock)

				if (settingsUsbMode == USB_MODE_HOTSPOT)
				{
					DMR_frame_buffer[AMBE_AUDIO_LENGTH + LC_DATA_LENGTH] = HOTSPOT_RX_AUDIO_FRAME;
					DMR_frame_buffer[AMBE_AUDIO_LENGTH + LC_DATA_LENGTH + 1] = (rxDataType & 0x07);// audio sequence number
					hrc.hotspotDMRRxFrameBufferAvailable = true;
				}
				else
				{
					if (hrc.tsAgreed == TS_IS_LOCKED)
					{
						if (monitorModeData.isEnabled == false)
						{
							// We need to count the number of received audio frames, as when a dropout happens,
							// that put the decoded audio buffering in a low state, triggering stuttering audio.
							// Hence, if we didn't get 5 frames between two sequence #1, a silence frame is
							// inserted to the buffering system, which permits to the real decoded audio to refill/recover.
							if (((hrc.hasAudioData == false) && (sequenceNumber == 1)) ||
									(hrc.hasAudioData && (sequenceNumber == 1) && (hrc.receivedFramesCount == -1)))
							{
								hrc.receivedFramesCount = 0;
							}
							else if (hrc.receivedFramesCount >= 0)
							{
								if (sequenceNumber == 1)
								{
									if ((hrc.receivedFramesCount >= 0) && (hrc.receivedFramesCount != (SUPERFRAME_NUM_FRAMES - 1)))
									{
										// Insert SILENCE frame
										hrc.insertSilenceFrame = true;
									}

									hrc.receivedFramesCount = 0;
								}
								else
								{
									hrc.receivedFramesCount++;
								}
							}
						}

						// Tell foreground that there is audio to encode
						// But not until we get a TS lock, there is no
						// need to fill the audio buffer with garbage, hence
						// over-filling could happen, triggering stuttering audio
						hrc.hasEncodedAudio = true;
						hrc.hasAudioData = true;

						if (currentRadioDevice->trxDMRModeRx == DMR_MODE_RMO)
						{
							hrc.dmrMonitorCapturedTimeout = hrc6000GetTSTimeoutValue(); // Keep resetting the TS timeout
						}
					}
				}
			}
		}
	}

	if (hrc.transmissionEnabled == false) // ignore the LC data when we are transmitting
	{
#if defined(ENABLE_AES) && defined(DMR_AES_DIAG_RX)
		diagRawDt = (uint8_t)rxDataType; diagRawSc = (uint8_t)rxSyncClass;
		dmrAesDiagRawCtx((uint8_t)rxDataType, (uint8_t)rxSyncClass, (uint8_t)(rxPrivacyRaw & 1)); // AES-fix6: був rxPrivacyIndicator (після перекриття -- завжди 0 при ключі)
#endif
		hrc6000HandleLCData();
	}

	if (hrc.timeCode != -1)
	{
		hrc.lastTimeCode = hrc.timeCode;
	}
}

static inline void hrc6000SysReceivedInformationInt(void)
{
	SPI0ReadPageRegByte(0x04, 0x90, &reg_0x90);

	/*
		In DMR mode, this interrupt has sub-status register 0x90, which has three types:
			1. 0x80 indicates that the entire information is received and verified. After the
					service data is verified, the MCU extracts the data after the address 0x30 in
					the RX terminal 1.2KRAM through the SPI port. The length of the data is defined by
					the corresponding field of the received frame header.
			2. 0x00 indicates the entire information reception check error;
			3. 0x40 indicates that a non-confirmed SMS abnormal interrupt is generated;
	 */
}

static inline void hrc6000SysAbnormalExitInt(void)
{
	SPI0ReadPageRegByte(0x04, 0x98, &reg_0x98);

	/*
		In DMR mode, the cause of the abnormality in DMR mode is the unexpected abnormal voice
		interrupt generated inside the state machine. The corresponding voice exception type is obtained
		through Bit2~Bit0 of register address 0x98.
	 */

	if (hrc.ccHold && hrc6000CheckColourCodeFilter() && (hrc.transmissionEnabled == false) && (hrc.tsAgreed == TS_IS_LOCKED))
	{
		if ((settingsUsbMode != USB_MODE_HOTSPOT) && ((reg_0x98 >> (hrc.tsLockedTS + 1)) & 0x01)) // Check if it did happened on the TS we're locked on.
		{
			hrc.hasAbnormalExit = true; // The next audio frame will be skipped.
		}
	}
}

static inline void hrc6000SysPhysicalLayerInt(void)
{
}
#ifdef CPU_MK22FN512VLL12
static inline
#endif
void hrc6000SysInterruptHandler(void)
{
	uint8_t reg0x52;
	bool reg82Result = (SPI0ReadPageRegByte(0x04, 0x82, &reg_0x82) == kStatus_Success); // Read Interrupt Flag Register1
	bool reg52Result = (SPI0ReadPageRegByte(0x04, 0x52, &reg0x52) == kStatus_Success);  // Read Received CC and CACH

	if (reg52Result)
	{
		hrc.rxColorCode = (reg0x52 >> 4) & 0x0F;
	}

	if (hrc.transmissionEnabled == false)
	{
		if ((hrc.ccHold == false) && ((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) == 0) && reg52Result)
		{
			if (trxGetSNRMargindBm(RADIO_DEVICE_PRIMARY) >= 5) // Minimum SNR Margin
			{
				uint32_t timeDiff = (ticksGetMillis() - hrc.lastRxColorCodeTime);

				// Too much time has passed since last turn, reset hrc.lastRxColorCodeCount.
				// Also, if a CC detection failed (no ccHold), we have to reset the counter to
				// restart the whole detection process.
				if (timeDiff > 200)
				{
					hrc.lastRxColorCode = 0xFF;
				}

				if(hrc.rxColorCode == hrc.lastRxColorCode)
				{
					if (hrc.lastRxColorCodeCount < CC_PROBE_MAX_COUNT)
					{
						if (hrc.lastRxColorCodeCount % 2) // Slow down calling trxSetDMRColourCode() otherwise the FW will crash
						{
							trxSetDMRColourCode(hrc.rxColorCode);
							SPI0WritePageRegByte(0x04, 0x40, 0xC3);  // Enable DMR Tx, DMR Rx, Passive Timing, Normal mode

							if (currentRadioDevice->trxDMRModeTx == DMR_MODE_RMO) // we need to do extra config while in RMO, otherwise the chip will get stuck on a wrong CC
							{
								SPI0WritePageRegByte(0x04, 0x41, 0x20);  // Set Sync Fail Bit (Reset?))
								SPI0WritePageRegByte(0x04, 0x41, 0x00);  // Reset
								SPI0WritePageRegByte(0x04, 0x41, 0x20);  // Set Sync Fail Bit (Reset?)
								SPI0WritePageRegByte(0x04, 0x41, 0x50);  // Receive during next Timeslot
							}

							// Give the HR-C6000 a bit of time.
							uint32_t m = ticksGetMillis();
							while ((ticksGetMillis() - m) < 3);
						}

						hrc.lastRxColorCodeCount++;
					}
					else
					{
						hrc.ccHold = true;
						headerRowIsDirty = true; // force the UI to display the correct CC
						hrc.lastRxColorCodeCount = CC_PROBE_LOCKED;
						hrc.ccHoldTimer = 0;
					}
				}
				else
				{
					hrc.lastRxColorCodeCount = 0;
				}

				hrc.lastRxColorCode = hrc.rxColorCode;
				hrc.lastRxColorCodeTime = ticksGetMillis();
			}
		}
	}
	else
	{
		hrc.ccHold = true;  // prevent CC change when transmitting.
		hrc.lastRxColorCodeCount = 0;
	}

	if (reg82Result)
	{
		/*
			Bit7:
				In DMR mode: indicates that the transmission request rejects the interrupt without a sub-status register.
			In DMR mode, it indicates that this transmission request is rejected because the channel is busy;
		 */
		if (reg_0x82 & SYS_INT_SEND_REQUEST_REJECTED)
		{
			hrc6000SysSendRejectedInt();
		}

		/*
			Bit6:
				In DMR mode: indicates the start of transmission.
				In MSK mode: indicates that the ping-pong buffer is half-full interrupted.
			In DMR mode, the sub-status register 0x84 is transmitted at the beginning, and the corresponding interrupt can be masked by 0x85.
		 */
		if (reg_0x82 & SYS_INT_SEND_START)
		{
			hrc6000SysSendStartInt();
		}
		else
		{
			reg_0x84 = 0x00;
		}

		/*
			Bit5:
				In DMR mode: indicates the end of transmission.
				In MSK mode: indicates the end of transmission.
		 */
		if (reg_0x82 & SYS_INT_SEND_END) // Kai's comment was InterSendStop interrupt
		{
			hrc6000SysSendEndInt();
		}
		else
		{
			reg_0x86 = 0x00;
		}

		/*
			Bit4:
				In DMR mode: indicates the access interruption;
				In MSK mode: indicates that the response response is interrupted.
		 */
		if (reg_0x82 & SYS_INT_POST_ACCESS)
		{
			hrc6000SysPostAccessInt();
		}

		/*
			Bit3:
				In DMR mode: indicates that the control frame parsing completion interrupt;
				In MSK mode: indicates the receive interrupt.
		 */
		if (reg_0x82 & SYS_INT_RECEIVED_DATA)
		{
			hrc6000SysReceivedDataInt();
		}

		/*
			Bit2:
				In DMR mode: indicates service data reception interrupt.
				In FM mode: indicates FM function detection interrupt.
		 */
		if (reg_0x82 & SYS_INT_RECEIVED_INFORMATION)
		{
			hrc6000SysReceivedInformationInt();
		}
		else
		{
			reg_0x90 = 0x00;
		}

		/*
			Bit1:
				In DMR mode: indicates that the voice is abnormally exited;
			In DMR mode, the cause of the abnormality in DMR mode is the unexpected abnormal voice
			interrupt generated inside the state machine. The corresponding voice exception type is obtained
			through Bit2~Bit0 of register address 0x98.
		 */
		if (reg_0x82 & SYS_INT_ABNORMAL_EXIT)
		{
			hrc6000SysAbnormalExitInt();
		}
		else
		{
			reg_0x98 = 0x00;
		}

		/*
			Bit0:
				physical layer separate work reception interrupt
			The physical layer works independently to receive interrupts without a sub-status register. The
			interrupt is generated in the physical layer single working mode. After receiving the data, the
			interrupt is generated, and the MCU is notified to read the corresponding register to obtain the
			received data. This interrupt is typically tested in bit error rate or other performance in physical
			layer mode.
		 */
		if (reg_0x82 & SYS_INT_PHYSICAL_LAYER)
		{
			hrc6000SysPhysicalLayerInt();
		}
	}

	SPI0WritePageRegByte(0x04, 0x83, reg_0x82);  // Clear all Interrupt flags set for this run
}

static void hrc6000TransitionToTx(void)
{
	audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
	LedWrite(LED_GREEN, 0);

	if (settingsUsbMode != USB_MODE_HOTSPOT)
	{
		codecInit(false);
	}

	SPI0WritePageRegByte(0x04, 0x21, 0xA2); // Set Polite to Color Code and Reset vocoder encodingbuffer
	SPI0WritePageRegByte(0x04, 0x22, 0x86); // Start Vocoder Encode, I2S mode
	SPI0WritePageRegByte(0x04, 0x41, 0x00); // Do nothing on the next TS

	slotState = DMR_STATE_TX_START_1;
	hrc.txSequence = 0;
#if defined(ENABLE_DMR_DATA)
#if defined(ENABLE_SMS_DIAG)
	if (dmrDataTxActive()) { dmrDataTxNoteSlotStart(); }   // етап затримки квитанції (діагностика)
#endif
#endif
}

//used as a delayed callback to allow time for the final Tx burst and then simulate the final Rx Interrupt and return to receive.
void hrc6000TxBurstCallback(void)
{
	trxIsTransmittingDMR = false;

	hrc6000SetInIRQHandler(true);
	hrc6000RxInterruptHandler();
	hrc6000SetInIRQHandler(false);
}

#if defined(SFR_ENABLED)
enum { SFR_END_TS = 0, SFR_END_HW, SFR_END_WD };

// Кінець проби. Якщо AT1846S перемикали на передачу (TX, RFDRY, CARRIER) -- вимикаємо PA й повертаємо прийом
// так само, як у етапі 0; для C6K (RF не чіпали) лише знімаємо прапорці.
static SFR_TEST_FAR void hrc6000SfrTestEndBurst(int how)
{
	sfrTestBurstActive = false;
	sfrTestBurstPending = false;

	if (trxIsTransmittingDMR)
	{
		uint32_t c0 = DWT->CYCCNT;

		trxFastDMRTx(false);                              // PA off (з таймслот-переривання це вже зроблено -- повтор нешкідливий)
		trxSfrTestRestoreRx(sfrTestRestoreModeFor(SFR_CFG_PROBE));
		hrc6000SfrRptRestoreCc();                         // П1г: назад CC каналу перед прийомом
		sfrTestNoteRestore(sfrTestCycToUs(DWT->CYCCNT - c0));
	}

	switch (how)
	{
		case SFR_END_TS: SFR_CNT(sfrTestCounters.actEndedAtTs++); break;
		case SFR_END_HW: SFR_CNT(sfrTestCounters.actEndedHw++);   break;
		default:         SFR_CNT(sfrTestCounters.actWatchdog++);  break;
	}
}

// Проби без передачі: RESTORE / SETDMR / RETUNE -- лише та частина повернення в прийом, яку перевіряємо
static SFR_TEST_FAR void hrc6000SfrTestChurn(uint8_t probe)
{
	uint32_t c0 = DWT->CYCCNT;

	switch (probe)
	{
		case SFR_PROBE_RESTORE:
			trxSfrTestRestoreRx(SFR_TEST_RESTORE_FULL);   // = trxActivateRx(), як після справжнього пакета
			break;
		case SFR_PROBE_SETDMR:
			HRC6000SetDMR();
			break;
		case SFR_PROBE_RETUNE:
			radioSetFrequency(currentRadioDevice->currentRxFrequency, false);
			break;
		case SFR_PROBE_RXCYCLE:
			radioSfrTestRxCycle();
			break;
		case SFR_PROBE_FREQREGS:
			radioSfrTestWriteFreqRegs(currentRadioDevice->currentRxFrequency, false);
			break;
		default:
			return;
	}

	sfrTestNoteRestore(sfrTestCycToUs(DWT->CYCCNT - c0));
	SFR_CNT(sfrTestCounters.actStarted++);
}

static SFR_TEST_FAR bool sfrTestProbeIsChurn(uint8_t probe)
{
	return (probe == SFR_PROBE_RESTORE) || (probe == SFR_PROBE_SETDMR) || (probe == SFR_PROBE_RETUNE) ||
			(probe == SFR_PROBE_RXCYCLE) || (probe == SFR_PROBE_FREQREGS);
}

// Аварійний таймер (контекст задачі, як hrc6000TxBurstCallback): передавач не має лишитись увімкненим,
// якщо таймслот-переривання не прийшло (наприклад, виклик скінчився одразу після тестового пакета).
static SFR_TEST_FAR void hrc6000SfrTestWatchdogCallback(void)
{
	if (slotState >= DMR_STATE_TX_START_1)
	{
		// Користувач тим часом сам почав передачу -- її кінцем керує звичайний автомат станів
		sfrTestBurstActive = false;
		sfrTestBurstPending = false;
		return;
	}

	if (sfrTestBurstActive || trxIsTransmittingDMR)
	{
		hrc6000SetInIRQHandler(true);
		hrc6000SfrTestEndBurst(SFR_END_WD);
		hrc6000SetInIRQHandler(false);
	}
	else
	{
		sfrTestBurstPending = false;   // пакет замовили, але рація його так і не почала -- вимикати нічого
	}
}

// Початок прийомного слота (верх таймслот-переривання, стан RX_1): кінець проби C6K, задній фронт RF_TX,
// проби RESTORE/SETDMR/RETUNE у звичайному місці (там, де справжній пакет повертає прийом).
static SFR_TEST_FAR void hrc6000SfrTestAtRxSlotTop(uint32_t tsCyc)
{
	if (sfrTestBurstActive)
	{
		hrc6000SfrTestEndBurst(SFR_END_TS);               // C6K: HR-C6000 відпередавав, RF не вмикали
	}

	if (sfrTestRiseExpected)
	{
		sfrTestRiseExpected = false;
		SFR_CNT(sfrTestCounters.riseMissing++);
	}

	if (sfrTestRiseValid)
	{
		sfrTestRiseValid = false;
		sfrTestNoteRiseToTs(sfrTestCycToUs(tsCyc - sfrTestRiseCyc));
	}

	if (sfrTestProbeIsChurn(SFR_CFG_PROBE) && ((SFR_CFG_OPTS & SFR_OPT_EARLY) == 0) && sfrTestCycleAct())
	{
		hrc6000SfrTestChurn(SFR_CFG_PROBE);
	}
}

// Початок вільного слота (стан RX_2, після запису 0x41): проби RFDRY / CARRIER і ранні RESTORE/SETDMR/RETUNE
#if defined(SFR_BENCH)
static SFR_TEST_FAR void hrc6000SfrTestAtFreeSlot(uint32_t tsCyc)
{
	uint8_t probe = SFR_CFG_PROBE;

	sfrTestFreeSlotCyc = tsCyc;

	if ((sfrTestCycleAct() == false) || (sfrTestActiveNow() == false))
	{
		return;
	}

	if (sfrTestProbeIsChurn(probe))
	{
		if (SFR_CFG_OPTS & SFR_OPT_EARLY)
		{
			hrc6000SfrTestChurn(probe);
		}
		return;
	}

	if ((probe != SFR_PROBE_RFDRY) && (probe != SFR_PROBE_CARRIER) && (probe != SFR_PROBE_FASTDRY))
	{
		return;
	}

	if ((probe == SFR_PROBE_CARRIER) && (trxGetPowerLevel() > SFR_TEST_MAX_POWER_LEVEL))
	{
		SFR_CNT(sfrTestCounters.skipPower++);
		sfrTestCancelNextAct();
		return;
	}

	if (sfrTestBurstActive || trxIsTransmittingDMR)
	{
		SFR_CNT(sfrTestCounters.skipNotReady++);
		sfrTestCancelNextAct();
		return;
	}

	uint32_t a0 = DWT->CYCCNT;
	if (probe == SFR_PROBE_CARRIER)
	{
		trxActivateDMRTx();                               // PA увімкнено, HR-C6000 не модулює -- несуча
	}
	else if (probe == SFR_PROBE_FASTDRY)
	{
		// Етап 2: легке перемикання AT1846S на передачу без PA
		radioSfrTestFastTx(false, ((SFR_CFG_OPTS & SFR_OPT_NOFREQ) == 0), ((SFR_CFG_OPTS & SFR_OPT_KEEPLNA) == 0));
		trxIsTransmittingDMR = true;
	}
	else
	{
		trxSfrTestActivateTxNoPA();                       // усе те саме, але без PA_EN
	}
	trxDMRstartTime = ticksGetMillis();
	sfrTestBurstActive = true;
	SFR_CNT(sfrTestCounters.actStarted++);
	sfrTestNoteTxIsr(sfrTestCycToUs(a0 - tsCyc), sfrTestCycToUs(DWT->CYCCNT - a0));
	addTimerCallback(hrc6000SfrTestWatchdogCallback, SFR_TEST_WATCHDOG_MS, MENU_ANY, true);
}
#endif

// Етап 3 (SFRTX): між пакетами звичайного голосового виклику повернути частоту прийому й LNA (toTx = false,
// одразу після radioFastTx(false)) або передачу (toTx = true, перед radioFastTx(true))
static SFR_TEST_FAR void hrc6000SfrTxSwap(bool toTx)
{
	uint32_t c0 = DWT->CYCCNT;

	radioSfrTestTxSwap(toTx, ((SFR_CFG_OPTS & SFR_OPT_NOFREQ) == 0));
	sfrTxOnRx = !toTx;
	sfrTestNoteSwap(toTx, sfrTestCycToUs(DWT->CYCCNT - c0));
}

// ---- Прототип П1 (REPEAT): повтор DMO-виклику у вільному слоті ----------------------------------------------
static SFR_TEST_FAR void hrc6000SfrRptReset(void)
{
	sfrRptActive = false;
	sfrRptLast = SFR_RPT_NONE;
	sfrRptRxSince = false;
	sfrRptEndPending = false;
	sfrRptTermSent = false;
	sfrRptLcValid = false;
	sfrRptTxSeq = 0;
	sfrRptAmbeFresh = false;
	sfrRptSynthTerm = false;
	hrc6000SfrRptRestoreCc();
}

bool hrc6000SfrRptIsActive(void)
{
	return sfrRptActive;
}

// П1г: CC пакета повтору (TXCC) і повернення CC каналу
static SFR_TEST_FAR void hrc6000SfrRptSetTxCc(void)
{
	if ((SFR_CFG_TXCC != SFR_TXCC_OFF) && sfrTestRepeatOn())
	{
		SPI0WritePageRegByte(0x04, 0x1F, (uint8_t)(SFR_CFG_TXCC << 4));
		sfrRptCcChanged = true;
		SFR_CNT(sfrTestCounters.rptCcTx++);
	}
}

static SFR_TEST_FAR void hrc6000SfrRptRestoreCc(void)
{
	if (sfrRptCcChanged)
	{
		SPI0WritePageRegByte(0x04, 0x1F, (uint8_t)(trxGetDMRColourCode() << 4));
		sfrRptCcChanged = false;
	}
}

static SFR_TEST_FAR void hrc6000SfrRptStart(void)
{
	if (sfrRptActive == false)
	{
		hrc6000SfrRptReset();
		sfrRptActive = true;
		SFR_CNT(sfrTestCounters.rptCalls++);
	}
}

// П1б (MARK): LC повтору -- груповий виклик на TG 99 від того самого позивного (RS-перевірку HR-C6000 рахує сам).
// Пишемо і перед кожною передачею, і одразу після кожного прийнятого пакета: прийом кладе на сторінку 0x02 справжнє LC.
static SFR_TEST_FAR void hrc6000SfrRptWriteMark(void)
{
	if (((SFR_CFG_OPTS & SFR_OPT_MARK) == 0) || (sfrRptLcValid == false))
	{
		return;
	}

	uint8_t lc[LC_DATA_LENGTH];

	memcpy(lc, sfrRptLc, LC_DATA_LENGTH);
	lc[0] = 0x00;                                     // FLCO: груповий виклик
	lc[3] = (uint8_t)((SFR_RPT_MARK_TG >> 16) & 0xFF);
	lc[4] = (uint8_t)((SFR_RPT_MARK_TG >> 8) & 0xFF);
	lc[5] = (uint8_t)(SFR_RPT_MARK_TG & 0xFF);
	lc[9] = lc[10] = lc[11] = 0x00;
	SPI0WritePageRegByteArray(0x02, 0x00, lc, LC_DATA_LENGTH);
	SFR_CNT(sfrTestCounters.rptLcCopied++);
}

// Заголовок LC (дані, тип 1) з правильним CC: наступний вільний слот -- теж заголовок
static SFR_TEST_FAR void hrc6000SfrRptOnHeader(void)
{
	if (sfrRptTermSent)
	{
		return;                                       // попередній виклик ще закривається
	}
	hrc6000SfrRptStart();
	if (SPI0ReadPageRegByteArray(0x02, 0x00, sfrRptLc, LC_DATA_LENGTH) == kStatus_Success)
	{
		sfrRptLcValid = true;
	}
	sfrRptLast = SFR_RPT_HEADER;
	sfrRptTxSeq = 0;
	sfrRptRxSince = true;
	sfrRptLastRxMs = ticksGetMillis();
	hrc6000SfrRptWriteMark();
}

// Голосовий пакет (номер у суперкадрі 1..6 = A..F)
static SFR_TEST_FAR void hrc6000SfrRptOnVoice(int sequenceNumber, const uint8_t *ambe27)
{
	if (sfrRptTermSent)
	{
		return;
	}
	hrc6000SfrRptStart();
	if ((sfrRptLcValid == false) && (SFR_CFG_OPTS & SFR_OPT_MARK) && (sequenceNumber == SUPERFRAME_NUM_FRAMES))
	{
		// Пізній вхід без заголовка: після пакета F вбудоване LC суперкадру вже на сторінці 0x02
		if (SPI0ReadPageRegByteArray(0x02, 0x00, sfrRptLc, LC_DATA_LENGTH) == kStatus_Success)
		{
			sfrRptLcValid = true;
		}
	}
	sfrRptLast = SFR_RPT_VOICE;
	if ((SFR_CFG_OPTS & SFR_OPT_COPY) && ((SFR_CFG_OPTS & SFR_OPT_COPYNOW) == 0))
	{
		// П1д: звук цього пакета піде в наступній передачі (Schedule) -- позначаємо її тією самою буквою A..F,
		// інакше перший пакет повтору (звук A) іде як B, і приймач чекає наступного суперкадру
		sfrRptTxSeq = (uint8_t)((sequenceNumber + SUPERFRAME_NUM_FRAMES - 1) % SUPERFRAME_NUM_FRAMES);
	}
	else
	{
		sfrRptTxSeq = (uint8_t)(sequenceNumber % SUPERFRAME_NUM_FRAMES);   // наступний після прийнятого, 0-based
	}
	sfrRptRxSince = true;
	sfrRptLastRxMs = ticksGetMillis();

	if (SFR_CFG_OPTS & SFR_OPT_COPY)
	{
		if (SFR_CFG_OPTS & SFR_OPT_COPYNOW)
		{
			SPI1WritePageRegByteArray(0x03, 0x00, (uint8_t *)ambe27, AMBE_AUDIO_LENGTH);   // як у П1в: одразу
		}
		else
		{
			memcpy(sfrRptAmbe, ambe27, AMBE_AUDIO_LENGTH);   // П1г: запишемо перед наступною передачею (Schedule)
			sfrRptAmbeFresh = true;
		}
		SFR_CNT(sfrTestCounters.rptCopied++);
		if (sfrRptLcValid && ((SFR_CFG_OPTS & SFR_OPT_MARK) == 0))
		{
			SPI0WritePageRegByteArray(0x02, 0x00, sfrRptLc, LC_DATA_LENGTH);
			SFR_CNT(sfrTestCounters.rptLcCopied++);
		}
	}
	hrc6000SfrRptWriteMark();
}

// Термінатор виклику. true -- повтор іде: вихід із прийому (RX_END) відкладаємо, доки не передамо свій термінатор
static SFR_TEST_FAR bool hrc6000SfrRptOnTerminator(void)
{
	if ((sfrTestRepeatOn() == false) || (sfrRptActive == false) || sfrRptTermSent)
	{
		return false;
	}
	sfrRptLast = SFR_RPT_TERM;
	sfrRptEndPending = true;
	sfrRptRxSince = true;
	sfrRptLastRxMs = ticksGetMillis();
	return true;
}

// Початок прийомного слота k (стан RX_1, TS захоплено): замовити передачу в слоті k+1 і її тип
static SFR_TEST_FAR void hrc6000SfrRptSchedule(void)
{
	uint8_t type;

	if ((sfrRptActive == false) || sfrRptTermSent)
	{
		SPI0WritePageRegByte(0x04, 0x41, 0x00);       // No Transmit or receive in next timeslot
		return;
	}

	if (sfrTestRepeatOn() == false)
	{
		// SFR-UI: повтор вимкнули або канал більше не дозволяє (сканування, Hotspot, ...) -- зупиняємося без свого термінатора
		if (sfrRptEndPending)
		{
			slotState = DMR_STATE_RX_END;             // відкладений вихід із прийому (термінатор від A вже прийнято)
		}
		hrc6000SfrRptReset();
		SPI0WritePageRegByte(0x04, 0x41, 0x00);
		return;
	}

	if ((sfrRptRxSince == false) && ((ticksGetMillis() - sfrRptLastRxMs) > SFR_RPT_HOLD_MS) && (sfrRptLast != SFR_RPT_TERM))
	{
		SFR_CNT(sfrTestCounters.rptStopLost++);
		if ((sfrRptLast == SFR_RPT_VOICE) && sfrRptLcValid && sfrUserMode())
		{
			// SFR-UI: термінатор від A не прийняли -- закриваємо виклик своїм (LC виклику), щоб приймачі не чекали тайм-ауту.
			// Вихід із прийому тут не відкладаємо: власний стан приймача й так закінчиться сам.
			sfrRptLast = SFR_RPT_TERM;
			sfrRptSynthTerm = true;
		}
		else
		{
			hrc6000SfrRptReset();
			SPI0WritePageRegByte(0x04, 0x41, 0x00);
			return;
		}
	}

	if (sfrRptPowerTooHigh() || sfrTestBurstActive || trxIsTransmittingDMR)
	{
		if (sfrRptPowerTooHigh())
		{
			SFR_CNT(sfrTestCounters.skipPower++);
		}
		else
		{
			SFR_CNT(sfrTestCounters.skipNotReady++);
		}
		if (sfrRptLast == SFR_RPT_TERM)
		{
			sfrRptTermSent = true;                    // свій термінатор не вийде -- просто виходимо з прийому
		}
		SPI0WritePageRegByte(0x04, 0x41, 0x00);
		return;
	}

	switch (sfrRptLast)
	{
		case SFR_RPT_HEADER:
			type = 0x10;                              // Voice LC Header
			SFR_CNT(sfrTestCounters.rptHeaders++);
			break;
		case SFR_RPT_TERM:
			type = 0x20;                              // Terminator with LC
			SFR_CNT(sfrTestCounters.rptTerm++);
			sfrRptTermSent = true;
			if (sfrRptLcValid && ((SFR_CFG_OPTS & SFR_OPT_MARK) == 0))
			{
				SPI0WritePageRegByteArray(0x02, 0x00, sfrRptLc, LC_DATA_LENGTH);   // SFR-UI: LC виклику в термінаторі
			}
			break;
		default:
			type = (uint8_t)(0x08 + (sfrRptTxSeq << 4));  // Voice A..F
			sfrRptTxSeq = (uint8_t)((sfrRptTxSeq + 1) % SUPERFRAME_NUM_FRAMES);
			SFR_CNT(sfrTestCounters.rptVoice++);
			if (sfrRptRxSince == false)
			{
				SFR_CNT(sfrTestCounters.rptStale++);
			}
			break;
	}

	hrc6000SfrRptWriteMark();

	if ((SFR_CFG_OPTS & SFR_OPT_COPY) && ((SFR_CFG_OPTS & SFR_OPT_COPYNOW) == 0) && (type != 0x10) && (type != 0x20))
	{
		// П1г: увесь пакет звуку -- до початку передачі (затримка на пакет, без змішування кадрів)
		SPI1WritePageRegByteArray(0x03, 0x00, sfrRptAmbeFresh ? sfrRptAmbe : (uint8_t *)SILENCE_AUDIO, AMBE_AUDIO_LENGTH);
		if (sfrRptAmbeFresh)
		{
			SFR_CNT(sfrTestCounters.rptAmbeQueued++);
		}
		sfrRptAmbeFresh = false;
	}
	else if ((sfrRptLast == SFR_RPT_VOICE) && (sfrRptRxSince == false))
	{
		// П1б: попередній пакет загубився -- кладемо тишу; якщо наступний таки прийде, HR-C6000 запише його поверх
		SPI1WritePageRegByteArray(0x03, 0x00, SILENCE_AUDIO, AMBE_AUDIO_LENGTH);
	}
	if (SFR_CFG_OPTS & SFR_OPT_CCEARLY)
	{
		hrc6000SfrRptSetTxCc();                       // П1г: CC ставимо разом із замовленням
	}

	sfrRptRxSince = false;
	SFR_CNT(sfrTestCounters.actRequested++);
	sfrTestBurstPending = true;
	SPI0WritePageRegByte(0x04, 0x41, 0x80);           // Transmit during next timeslot
	SPI0WritePageRegByte(0x04, 0x50, type);
	addTimerCallback(hrc6000SfrTestWatchdogCallback, SFR_TEST_WATCHDOG_MS, MENU_ANY, true);
}
#endif

void hrc6000TimeslotInterruptHandler(void)
{
#if defined(SFR_ENABLED)
	sfrTestSlotTopCyc = DWT->CYCCNT;
#endif
	//this check needs to be immediately at the start of the ISR to try to keep the Tx Burst length as close as possible to 30ms.
	if((trxIsTransmittingDMR) && ( ticksGetMillis() - trxDMRstartTime > 20 ))				// The MDUV380 doesn't have the hardware for the Rx Interrupt so we turn off the tx from here instead if it has been on for at least 20ms
	{
		hrc6000RxInterruptHandler();
#if defined(SFR_ENABLED)
		// Передача під час прийому буває лише від тесту: одразу повертаємо приймач (LNA, частота RX)
		if (sfrTestBurstActive || sfrTestBurstPending || (slotState == DMR_STATE_RX_1) || (slotState == DMR_STATE_RX_2))
		{
			hrc6000SfrTestEndBurst(SFR_END_TS);
		}
		else if ((sfrTxCallGroup == 1) && (sfrTxOnRx == false) && (slotState >= DMR_STATE_TX_START_1))
		{
			hrc6000SfrTxSwap(false);                      // етап 3: між пакетами -- частота прийому, LNA увімк.
		}
#endif
	}
#if defined(SFR_ENABLED)
	if ((slotState == DMR_STATE_RX_1) && sfrTestConfig.enabled)
	{
		hrc6000SfrTestAtRxSlotTop(sfrTestSlotTopCyc);
	}
	if ((slotState == DMR_STATE_RX_1) && sfrRptTermSent && (sfrTestBurstActive == false))
	{
		// Прототип П1: свій термінатор відпередавали (або не змогли) -- тепер відкладений вихід із прийому
		bool synth = sfrRptSynthTerm;

		sfrTestBurstPending = false;
		hrc6000SfrRptReset();
		if (synth == false)
		{
			slotState = DMR_STATE_RX_END;
		}
	}
#endif

	uint8_t reg0x52;
	bool reg52Result = (SPI0ReadPageRegByte(0x04, 0x52, &reg0x52) == kStatus_Success);  // Read CACH Register to get the timecode (TS number)

	if (reg52Result == false)
	{
		return;
	}

	// This only happen in RMO, when TS filter is OFF, and a locked TS became silent for dmrMonitorCapturedTimeout long,
	// but the slotState is still toggling between DMR_STATE_RX_1 and DMR_STATE_RX_2 (receiving signal).
	// In this case, we're switching to the other TS.
	if (hrc.skipOneTS)
	{
		hrc.skipOneTS = false;
		hrc.timeCode = !hrc.timeCode;
		hrc.lastTimeCode = !hrc.lastTimeCode;
		hrc.tsLockedTS = !hrc.tsLockedTS;
		hrc.qsoDataSeqCount = 0;
		hrc.receivedFramesCount = -1;
		hrc.insertSilenceFrame = false;
		hrc.hasAudioData = false;
		hrc.qsoDataTimeout = 0;
		dmrMonitorCapturedTS = !dmrMonitorCapturedTS;
		SPI0WritePageRegByte(0x04, 0x41, 0x00); // No Transmit or receive in next timeslot
		uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;

		HRC6000ClearActiveDMRID();
		lastHeardClearLastID();

		if (settingsUsbMode != USB_MODE_HOTSPOT)
		{
			codecInit(false);
		}

		return;
	}

	// NOTE:
	//      When RXing, one of the timeslot is not listened once the TS lock status is
	// acquired, hence the CACH register is not updated by the HR-C6000.
	// The following variable is only usable while tsAgreed <= 4
	int receivedTimeCode = ((reg0x52 & 0x04) >> 2);  // extract the timecode from the CACH register

	if ((slotState == DMR_STATE_REPEATER_WAKE_3) || (hrc.timeCode == -1))  // if we are waking up the repeater, or we don't currently have a valid value for the timecode
	{
		hrc.tsAgreed = 0;
		hrc.tsDisagreed = 0;
		hrc.timeCode = receivedTimeCode;             // use the received TC directly from the CACH
		hrc.qsoDataSeqCount = 0;
		hrc.hasAudioData = false;
		hrc.receivedFramesCount = -1;
		hrc.insertSilenceFrame = false;
		hrc.qsoDataTimeout = 0;
	}
	else
	{
		hrc.timeCode = !hrc.timeCode;                    // toggle the timecode.

		// We're entering this part of the code everytime, except when a TS lock has been acquired while RXing
		if (((((slotState == DMR_STATE_RX_1) || (slotState == DMR_STATE_RX_2)) && (hrc.tsAgreed > TS_STABLE_THRESHOLD)) || (hrc.tsAgreed == TS_IS_LOCKED)) == false)
		{
			if (hrc.timeCode == receivedTimeCode)    // if this agrees with the received version
			{
				if (hrc.tsAgreed < (TS_STABLE_THRESHOLD + 1))
				{
					hrc.tsAgreed++;
				}

				if (hrc.tsDisagreed > 0)                   // decrement the disagree count
				{
					hrc.tsDisagreed--;
				}
			}
			else                                 // if there is a disagree it might be just a glitch so ignore it a couple of times.
			{
				hrc.tsDisagreed++;                         // count the number of disagrees.

				if (hrc.tsAgreed > 0)
				{
					hrc.tsAgreed--;
				}

				if (hrc.tsDisagreed > TS_DISAGREE_THRESHOLD) // if we have had four disagrees then re-sync.
				{
					hrc.timeCode = receivedTimeCode;
					hrc.tsDisagreed = 0;
					hrc.tsAgreed = 0;
					hrc.receivedFramesCount = -1;
					hrc.insertSilenceFrame = false;
					hrc.hasEncodedAudio = false;
					hrc.receivedFramesCount = -1;
					hrc.insertSilenceFrame = false;
					hrc.qsoDataSeqCount = 0;
					hrc.hasAudioData = false;
					hrc.qsoDataTimeout = 0;
				}
			}
		}
	}

	// RX/TX state machine
#if defined(USING_EXTERNAL_DEBUGGER) && defined(DEBUG_DMR)
	SEGGER_RTT_printf(0, "state:%d\n",slotState);
#endif

	switch (slotState)
	{
		case DMR_STATE_RX_1: // Start RX (first step)
			if (currentRadioDevice->trxDMRModeRx == DMR_MODE_RMO)
			{
				bool tsMatches = hrc6000CheckTimeSlotFilter();

				if(hrc.transmissionEnabled)
				{
					if (((hrc.isWaking == WAKING_MODE_NONE) || (hrc.isWaking == WAKING_MODE_AWAKEN)) && (hrc.tsDisagreed == 0) && (hrc.tsAgreed > TS_STABLE_THRESHOLD))
					{
						// Opposite TS is currently active, start transmitting on the next one, otherwise wait for the next call
						if (tsMatches == false)
						{
							hrc.tsLockedTS = !hrc.timeCode;

							hrc.tsAgreed = TS_IS_LOCKED; // Lock the TS
							hrc.isWaking = WAKING_MODE_AWAKEN;

#if defined(ENABLE_WAKE_DIAG)
							wakeDiagTxStart(ticksGetMillis());   // R58: старт передачі (після AWAKEN, або «пряма» без пробудження)
#endif
							hrc6000TransitionToTx();
							hrc.ambeBufferCount = 0;
							hrc.deferredUpdateBufferOutPtr = deferredUpdateBuffer;
							hrc.deferredUpdateBufferInPtr = deferredUpdateBuffer;
						}
					}
					break;
				}
				else
				{
					if (LedRead(LED_GREEN) == 0)
					{
						LedWrite(LED_GREEN, 1);
					}

					// TS lock acquired
					if ((hrc.tsAgreed == (TS_STABLE_THRESHOLD + 1)) && !tsMatches)
					{
						hrc.tsLockedTS = !hrc.timeCode;
						hrc.tsAgreed = TS_IS_LOCKED; // Lock the TS
					}
				}
			}
			else
			{
				// When in Active (simplex) mode. We need to only receive on one of the 2 timeslots, otherwise we get random data for the other slot
				// and this can sometimes be interpreted as valid data, which then screws things up.
				// TS lock acquired
				if (hrc.tsLockedTS == -1)
				{
					hrc.tsLockedTS = hrc.timeCode; // Timecode is meaningless here
					hrc.tsAgreed = TS_IS_LOCKED;   // Lock the TS
				}

				if (hrc.transmissionEnabled)
				{
					hrc6000TransitionToTx();
					hrc.ambeBufferCount = 0;
					hrc.deferredUpdateBufferOutPtr = deferredUpdateBuffer;
					hrc.deferredUpdateBufferInPtr = deferredUpdateBuffer;
					break;
				}
			}

			// Once the TS lock is acquired start listening one TS out of two
			if (hrc.tsAgreed == TS_IS_LOCKED)
			{
				if ((hrc.transmissionEnabled == false) && ((uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_STARTED) == 0))
				{
					uiDataGlobal.rxBeepState |= (RX_BEEP_CARRIER_HAS_STARTED | RX_BEEP_CARRIER_HAS_STARTED_EXEC);
					uiDataGlobal.rxBeepState &= ~(RX_BEEP_TALKER_IDENTIFIED | RX_BEEP_TALKER_HAS_ENDED_EXEC);
				}

#if defined(SFR_ENABLED)
				if (sfrTestBurstPending)
				{
					sfrTestBurstPending = false;   // заплановану передачу HR-C6000 так і не почато (RF_TX не прийшло)
				}

				if ((currentRadioDevice->trxDMRModeRx == DMR_MODE_DMO) && (hrc.transmissionEnabled == false) &&
						(settingsUsbMode != USB_MODE_HOTSPOT) && sfrTestActiveNow())
				{
					uint8_t probe = SFR_CFG_PROBE;

					sfrTestRxSlotStart(sfrTestSlotTopCyc);        // група цього слота + рішення для наступного вільного

					if (sfrTestCycleAct())
					{
						SFR_CNT(sfrTestCounters.actRequested++);
					}

					if (probe == SFR_PROBE_REPEAT)
					{
						hrc6000SfrRptSchedule();                 // прототип П1: сам пише 0x41/0x50 для вільного слота
					}
					else if (sfrTestCycleAct() && sfrTestProbeUsesC6kTx(probe) && sfrTestProbeRadiates(probe) &&
							sfrRptPowerTooHigh())
					{
						SFR_CNT(sfrTestCounters.skipPower++);
						sfrTestCancelNextAct();
						SPI0WritePageRegByte(0x04, 0x41, 0x00); // No Transmit or receive in next timeslot
					}
					else if (sfrTestCycleAct() && sfrTestProbeUsesC6kTx(probe) && (sfrTestBurstActive || trxIsTransmittingDMR))
					{
						SFR_CNT(sfrTestCounters.skipNotReady++);
						sfrTestCancelNextAct();
						SPI0WritePageRegByte(0x04, 0x41, 0x00); // No Transmit or receive in next timeslot
					}
					else if (sfrTestCycleAct() && sfrTestProbeUsesC6kTx(probe))
					{
						// Пакет HR-C6000 у вільному слоті: голосовий пакет A (лише синхрослово, без вбудованого LC).
						// Вміст сторінки 0x03 не чіпаємо, щоб не зіпсувати щойно прийняті кадри AMBE.
						sfrTestBurstPending = true;
						SPI0WritePageRegByte(0x04, 0x41, 0x80); // Transmit during next timeslot
						SPI0WritePageRegByte(0x04, 0x50, 0x08); // Voice frame A
						addTimerCallback(hrc6000SfrTestWatchdogCallback, SFR_TEST_WATCHDOG_MS, MENU_ANY, true);
					}
					else
					{
						SPI0WritePageRegByte(0x04, 0x41, 0x00); // No Transmit or receive in next timeslot
					}
				}
				else
#endif
				{
					SPI0WritePageRegByte(0x04, 0x41, 0x00); // No Transmit or receive in next timeslot
				}
				slotState = DMR_STATE_RX_2;
			}

			if (!trxDMRSynchronisedRSSIReadPending)
			{
				ticksTimerStart((ticksTimer_t *)&readDMRRSSITimer, (180 + 15)); // wait 3 * 60ms complete frames + 15 ticks (of approximately 15mS) before reading the RSSI, in the middle of a TS
				trxDMRSynchronisedRSSIReadPending = true;
			}
			break;

		case DMR_STATE_RX_2: // Start RX (second step)
			SPI0WritePageRegByte(0x04, 0x41, 0x50);      // Receive only in next timeslot
			slotState = DMR_STATE_RX_1;
#if defined(SFR_BENCH)   // CLEAN-7: проби у вільному слоті -- лише стенд (REPEAT планує сам, у RX_1)
			if (sfrTestConfig.enabled && (currentRadioDevice->trxDMRModeRx == DMR_MODE_DMO) && (hrc.transmissionEnabled == false) &&
					(settingsUsbMode != USB_MODE_HOTSPOT))
			{
				hrc6000SfrTestAtFreeSlot(sfrTestSlotTopCyc);
			}
#endif
			break;

		case DMR_STATE_RX_END: // Stop RX
#if defined(SFR_ENABLED)
			hrc6000SfrRptReset();
#endif
			HRC6000ClearActiveDMRID();
			HRC6000InitDigitalDmrRx();
			audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
			if ((voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false))
			{
				soundTerminateSound(); //stop any i2s sound transfers
			}

			LedWrite(LED_GREEN, 0);

			if (uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_STARTED)
			{
				uiDataGlobal.rxBeepState |= RX_BEEP_CARRIER_HAS_ENDED;

				// In DMO (HT to HT), otherwise Talker end beep won't be played.
				// The beep will be played first, followed 100ms later with carrier ending beep
				if ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_STARTED) && ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_ENDED) == 0))
				{
					uiDataGlobal.rxBeepState |= (RX_BEEP_TALKER_HAS_ENDED | RX_BEEP_TALKER_HAS_ENDED_EXEC);
				}
			}

			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			slotState = DMR_STATE_IDLE;
			hrc.tsLockedTS = -1;
			trxIsTransmitting = false;
			break;

		case DMR_STATE_TX_START_1: // Start TX (second step)
			// Форк: під час КОВАРТ-монітора (RCTL Monitor як ціль) НЕ світимо червоний --
			// це прихована передача, рація не має видавати себе індикатором.
#if defined(ENABLE_DMR_DATA) && defined(ENABLE_AES)
			if (!dmrRctlMonitorActive())
#endif
			{
				LedWrite(LED_RED, 1); // for repeater wakeup
			}
#ifdef ENABLE_AES
			{
				uint8_t aesTxKeyId = hrc6000ResolveAesTxKeyId(); // per-channel key, falling back to the global selector
#if defined(ENABLE_DMR_DATA)
				// A queued DATA call (encrypted SMS) carries its own ENC ext header + ECB blocks,
				// so it must NOT start an encrypted VOICE call: the Voice-LC + AES PI headers that
				// TX_START_3/5 would then emit make the stock radio treat the burst as voice and
				// drop the data PDU. Forcing key id 0 here makes the encrypted-channel data TX
				// behave exactly like the proven clear-channel path (Voice-LC headers + data).
				if (dmrDataTxActive()) { aesTxKeyId = 0; }
#endif
				if (aesTxKeyId != 0)
				{
					dmrAesTxStart(aesTxKeyId, hrc6000AesRngSeed()); // begin encrypted call (fresh MI)
				}
			}
#endif
#if defined(ENABLE_DMR_DATA)
			if (dmrDataTxActive())
			{
				SPI0WritePageRegByte(0x04, 0x41, 0x80);    // Transmit during next Timeslot
				if (hrc6000DataTxStartBurst() == false)    // CSBK-led key-up (no Voice-LC header)
				{
					break;                                 // fast end: черга порожня -- передачу вже зупинено
				}
			}
			else
#endif
			{
				hrc6000SendPcOrTgLCHeader(); // after dmrAesTxStart so the LC carries the encryption SO/FID
				SPI0WritePageRegByte(0x04, 0x41, 0x80);    // Transmit during next Timeslot
				SPI0WritePageRegByte(0x04, 0x50, 0x10);    // Set Data Type to 0001 (Voice LC Header), Data, LCSS=00
			}
			trxIsTransmitting = true;
			slotState = DMR_STATE_TX_START_2;
			break;

		case DMR_STATE_TX_START_2: // Start TX (third step)
			SPI0WritePageRegByte(0x04, 0x41, 0x00); 	// Do nothing on the next TS
			slotState = DMR_STATE_TX_START_3;
			break;

		case DMR_STATE_TX_START_3: // Start TX (fourth step)
			SPI0WritePageRegByte(0x04, 0x41, 0x80);     // Transmit during Next Timeslot
#if defined(ENABLE_DMR_DATA)
			if (dmrDataTxActive())
			{
				if (hrc6000DataTxStartBurst() == false) // CSBK-led key-up (no Voice-LC / PI header)
				{
					break;                              // fast end: черга порожня -- передачу вже зупинено
				}
			}
			else
#endif
#ifdef ENABLE_AES
			// For an encrypted call, send the PI Header here (delivers the MI before voice so
			// the receiver decrypts from frame A). START_5 restores the group Voice LC.
			if (!(dmrAesTxActive() && hrc6000SendAesPIHeader()))
#endif
			{
				SPI0WritePageRegByte(0x04, 0x50, 0x10); // Set Data Type to 0001 (Voice LC Header), Data, LCSS=00
			}
			slotState = DMR_STATE_TX_START_4;
			break;

		case DMR_STATE_TX_START_4: // Start TX (fifth step)
			SPI0WritePageRegByte(0x04, 0x41, 0x00); 	// Do nothing on the next TS
			slotState = DMR_STATE_TX_START_5;

			if (settingsUsbMode != USB_MODE_HOTSPOT)
			{
				hrc.ambeBufferCount = 0;
				hrc.deferredUpdateBufferOutPtr = deferredUpdateBuffer;
				hrc.deferredUpdateBufferInPtr = deferredUpdateBuffer;
				soundReceiveData();
			}
			break;

		case DMR_STATE_TX_START_5: // Start TX (sixth step)
			SPI0WritePageRegByte(0x04, 0x41, 0x80);     // Transmit during next Timeslot
#if defined(ENABLE_DMR_DATA)
			if (dmrDataTxActive())
			{
				if (hrc6000DataTxStartBurst() == false) // CSBK-led key-up (no Voice-LC / PI header)
				{
					break;                              // fast end: черга порожня -- передачу вже зупинено
				}
			}
			else
#endif
#ifdef ENABLE_AES
			// Second PI Header burst, on this stable preamble slot (the first burst is the weak
			// PTT ramp). Two PI bursts greatly improve the odds the receiver locks the MI before
			// voice -> no startup garble even if one PI is lost. The group Voice LC is re-written
			// at voice start (DMR_STATE_TX_2, txSequence==0) for the in-voice embedded LC.
			if (!(dmrAesTxActive() && hrc6000SendAesPIHeader()))
#endif
			{
				SPI0WritePageRegByte(0x04, 0x50, 0x10);     // Set Data Type to 0001 (Voice LC Header), Data, LCSS=00
			}
			hrc.TAPhase = 0;
#if defined(DMR_POS)
			// R138-TAONLY: дозвіл на позицію -- на весь голосовий виклик. Дані й Hotspot TA не передають: для них лишено стокову умову
			// (від неї залежить лише LC термінатора в TX_END_1), а дозвіл PTT не витрачається.
			if (dmrDataTxActive() || (settingsUsbMode == USB_MODE_HOTSPOT))
			{
				s_taPosCall = settingsLocationIsValid();
			}
			else
			{
				s_taPosCall = (s_taPosArmed && !dmrAesTxActive());
				s_taPosArmed = false;
			}
			s_taGpsInFrame = false;
#endif
			slotState = DMR_STATE_TX_1;
			break;

		case DMR_STATE_TX_1: // Ongoing TX (inactive timeslot)
			SPI0WritePageRegByte(0x04, 0x41, 0x00);
			if ((hrc.transmissionEnabled == false) && (hrc.txSequence == 0))
			{
				slotState = DMR_STATE_TX_END_1;        // only exit here to ensure staying in the correct timeslot
			}
			else
			{
				slotState = DMR_STATE_TX_2;
			}
			break;

		case DMR_STATE_TX_2: // Ongoing TX (active timeslot)
#if defined(ENABLE_DMR_DATA)
			// DMR data call (SMS/GPS harness): on each active timeslot emit the next queued
			// data burst instead of a voice frame. The chip BPTC/Trellis-encodes the 12-byte
			// payload for the slot type written to reg 0x50 (e.g. 0x60 data header, 0x70
			// rate-1/2 data), exactly like the proven PI-header path. When the queue drains,
			// send a terminator and drop transmissionEnabled so the next TX_1 -> TX_END.
			if (dmrDataTxActive())
			{
				uint8_t dtype;
				uint8_t payload[DMR_DATA_BURST_LEN] = { 0 };  /* 18 B: fits rate-3/4 and smaller bursts */

				if (dmrDataTxNextBurst(&dtype, payload))
				{
					/* Rate-3/4 CONFIRMED data (dtype 0x80): 18-byte payload; others: 12 bytes */
					int plen = (dtype == 0x80) ? 18 : LC_DATA_LENGTH;
					SPI0WritePageRegByteArray(0x02, 0x00, payload, plen);
					SPI0WritePageRegByte(0x04, 0x41, 0x80);   // transmit during next timeslot
					SPI0WritePageRegByte(0x04, 0x50, dtype);  // slot type (data)
				}
				else
				{
					int fastEnd = dmrDataTxFastEnd();          // читати ДО dmrDataTxEnd() -- вона гасить прапорець
					dmrDataTxEnd();                            // clears trxTransmissionEnabled
					hrc.transmissionEnabled = false;          // -> next TX_1 exits to TX_END

					if (fastEnd)
					{
						// Форк: обірвати передачу НЕГАЙНО -- без термінатора й без TX_END.
						// З ефіру (RCTL_COMPAT.md §5h): стокова починає квитанцію через 30 мс
						// після нашого останнього бургста і шле її 89 мс поспіль, а звичайний хвіст
						// (термінатор + TX_END_1/2 + 29 мс) триває ~120 мс -- рівно поверх неї.
						// Ми й заглушували єї власними термінаторами, й повертались у прийом аж
						// після її кінця. Термінатор тут нічого не вартий: стокова вже відповідає
						// до нього, тобто команду вона вважає завершеною по самому CSBK.
						hrc6000DataTxFastStop();
						break;
					}

					SPI0WritePageRegByte(0x04, 0x41, 0x80);
					SPI0WritePageRegByte(0x04, 0x50, 0x20);   // Terminator with LC, Data
				}
				slotState = DMR_STATE_TX_1;
				break;
			}
#endif
			if (hrc.transmissionEnabled)
			{
				if (settingsUsbMode == USB_MODE_HOTSPOT)
				{
					if (hrc.txSequence == 0)
					{
						SPI0WritePageRegByteArray(0x02, 0x00, (uint8_t*)deferredUpdateBuffer, LC_DATA_LENGTH); // put LC into hardware
					}

					if (hrc.hotspotDMRTxFrameBufferEmpty == false)
					{
						dmrAesTxVoice((uint8_t *)(deferredUpdateBuffer + LC_DATA_LENGTH), hrc.txSequence); // AES TX encrypt (no-op unless active)
						SPI1WritePageRegByteArray(0x03, 0x00, (uint8_t*)(deferredUpdateBuffer + LC_DATA_LENGTH), AMBE_AUDIO_LENGTH); // send the audio bytes to the hardware
						hrc.hotspotDMRTxFrameBufferEmpty = true; // we have finished with the current frame data from the hotspot
					}
					else
					{
						SPI1WritePageRegByteArray(0x03, 0x00, SILENCE_AUDIO, AMBE_AUDIO_LENGTH); // send the audio bytes to the hardware
					}

					if (hrc.hotspotPostponedFrameHandling > 0) // Send frames of silence until it's equal to zero
					{
						hrc.hotspotPostponedFrameHandling--;
					}
				}
				else
				{
#ifdef ENABLE_AES
					// After the PI-Header preamble bursts, page 0x02 holds the PI LC. Re-assert
					// the group Voice LC at the start of each superframe (burst A) so the in-voice
					// embedded LC (bursts B-E) carries the group call, not the PI. (TA, when on,
					// writes its own LC, so skip then.)
					if (dmrAesTxActive() && (hrc.txSequence == 0) && (getCurrentTATxFlag() == TA_TX_OFF))
					{
						hrc6000SendPcOrTgLCHeader();
					}
#endif
					if((hrc.txSequence == 0) && (getCurrentTATxFlag() != TA_TX_OFF))
					{
						hrc6000TransmitTalkerAlias();
					}

					if (hrc.ambeBufferCount >= NUM_AMBE_BLOCK_PER_DMR_FRAME)
					{
						dmrAesTxVoice((uint8_t *)hrc.deferredUpdateBufferOutPtr, hrc.txSequence); // AES TX encrypt
#if defined(ENABLE_AES) && defined(DMR_AES_DIAG_RX)
						dmrAesDiagTxBurst(hrc.txSequence, 0); // AES-fix2: діагностика фази передачі -- burst із голосом
#endif
						SPI1WritePageRegByteArray(0x03, 0x00, (uint8_t*)hrc.deferredUpdateBufferOutPtr, AMBE_AUDIO_LENGTH);// send the audio bytes to the hardware
						hrc.deferredUpdateBufferOutPtr += AMBE_AUDIO_LENGTH;

						if (hrc.deferredUpdateBufferOutPtr > DEFERRED_UPDATE_BUFFER_END)
						{
							hrc.deferredUpdateBufferOutPtr = deferredUpdateBuffer;
						}
						hrc.ambeBufferCount -= NUM_AMBE_BLOCK_PER_DMR_FRAME;
					}
					else
					{
						SPI1WritePageRegByteArray(0x03, 0x00, SILENCE_AUDIO, AMBE_AUDIO_LENGTH); // send the audio bytes to the hardware
#ifdef ENABLE_AES
						// AES-fix2: черга кодувальника < 3 кадрів -- в ефір пішла тиша, яку dmrAesTxCodecFrame() не шифрував.
						// Ефірна позиція просунулась на 3 кадри, лічильник шифрування -- ні: кажемо йому (див. dmr_aes_hook.c).
						if (dmrAesTxActive())
						{
#ifdef DMR_AES_DIAG_RX
							dmrAesDiagTxBurst(hrc.txSequence, 1);
#endif
							dmrAesTxSkipBurst();
						}
#endif
					}
				}
			}
			else
			{
				SPI1WritePageRegByteArray(0x03, 0x00, SILENCE_AUDIO, AMBE_AUDIO_LENGTH); // send the audio bytes to the hardware
			}

			//write_SPI_page_reg_bytearray_SPI1(0x03, 0x00, (uint8_t*)(DMR_frame_buffer + LC_DATA_LENGTH), AMBE_AUDIO_LENGTH);// send the audio bytes to the hardware
#ifdef ENABLE_AES
			// Voice F-frame (burst F, seq 5) EMB: announce the DMRA encryption alg + key
			// (Late-Entry Single Block) so a stock TYT / our own RX engages decryption. The
			// 4 BPTC(16x2)-encoded octets land raw in the burst-F EMB data (0x29..0x2C).
			{
				uint8_t embSb[4];
				if ((hrc.txSequence == 5) && dmrAesTxEmbSb(embSb))
				{
					SPI0WritePageRegByteArray(0x02, 0x29, embSb, 4); // F-frame EMB: LE Single Block
				}
			}
#endif
			SPI0WritePageRegByte(0x04, 0x41, 0x80);                      // Transmit during next Timeslot
			SPI0WritePageRegByte(0x04, 0x50, 0x08 + (hrc.txSequence << 4)); // Data Type= sequence number 0 - 5 (Voice Frame A) , Voice, LCSS = 0

#if defined(DMR_POS)
			// R138-TAONLY: embedded LC іде в burst-ах B..E; коли ставиться burst F, суперкадр із GPS-блоком уже в ефірі.
			if (s_taGpsInFrame && (hrc.txSequence == (SUPERFRAME_NUM_FRAMES - 1)))
			{
				s_taGpsInFrame = false;
				s_taGpsOnAir = true;
			}
#endif
			hrc.txSequence = ((hrc.txSequence + 1) % SUPERFRAME_NUM_FRAMES); // 0 .. 5

			slotState = DMR_STATE_TX_1;
			break;

		case DMR_STATE_TX_END_1: // Stop TX (first step)
#ifdef ENABLE_AES
			dmrAesTxEnd(); // end encrypted call (next key-up draws a fresh MI)
#endif
			if (getCurrentTATxFlag() != TA_TX_OFF)
			{
				hrc6000SendPcOrTgLCHeader();
			}
			SPI1WritePageRegByteArray(0x03, 0x00, SILENCE_AUDIO, AMBE_AUDIO_LENGTH); // send silence audio bytes
			SPI0WritePageRegByte(0x04, 0x41, 0x80);                   // Transmit during Next Timeslot
			SPI0WritePageRegByte(0x04, 0x50, 0x20);                   // Data Type =0010 (Terminator with LC), Data, LCSS=0
			slotState = DMR_STATE_TX_END_2;
			break;

		case DMR_STATE_TX_END_2: // Stop TX (second step)
			// Need to hold on this TS after Tx ends otherwise if DMR Mon TS filtering is disabled the radio may switch timeslot
			dmrMonitorCapturedTS = hrc.tsLockedTS = trxGetDMRTimeSlot();
			hrc.dmrMonitorCapturedTimeout = nonVolatileSettings.dmrCaptureTimeout * 1000;
			hrc.keepMonitorCapturedTSAfterTxing = true;
			hrc.tickCount = 0;
#ifdef THREE_STATE_SHUTDOWN
			slotState = DMR_STATE_TX_END_3_RMO;
#else

			if (currentRadioDevice->trxDMRModeTx == DMR_MODE_RMO)
			{
				SPI0WritePageRegByte(0x04, 0x40, 0xC3);   // Enable DMR Tx and Rx, Passive Timing
				//SPI0WritePageRegByte(0x04, 0x41, 0x50);   // Receive during Next Timeslot And Layer2 Access success Bit
				SPI0WritePageRegByte(0x04, 0x41, 0x00); // No Transmit or receive in next timeslot
				slotState = DMR_STATE_TX_END_3_RMO;
				addTimerCallback(hrc6000TxBurstCallback, 29, MENU_ANY, false);				//allow time for the last burst to be sent then return to receive
			}
			else
			{
				addTimerCallback(hrc6000TxBurstCallback, 29, MENU_ANY, false);				//allow time for the last burst to be sent then return to receive
				HRC6000InitDigitalDmrRx();
				slotState = DMR_STATE_TX_END_3_DMO;
			}
#endif
			break;

		case DMR_STATE_TX_END_3_DMO:
			slotState = DMR_STATE_IDLE;
			trxIsTransmitting = false;
			hrc.timeCode = -1;
			hrc.tsAgreed = 0;
			hrc.hasEncodedAudio = false;
			hrc.receivedFramesCount = -1;
			hrc.insertSilenceFrame = false;
			hrc.tsDisagreed = 0;
			hrc.lastTimeCode = -2;
			dmrMonitorCapturedTS = -1;
			hrc.keepMonitorCapturedTSAfterTxing = false;
			hrc.dmrMonitorCapturedTimeout = hrc6000GetTSTimeoutValue();
			break;

		case DMR_STATE_TX_END_3_RMO:
			LedWrite(LED_GREEN, 1);
			SPI0WritePageRegByte(0x04, 0x41, 0x50);   // Receive during Next Timeslot And Layer2 Access success Bit
			slotState = DMR_STATE_RX_1;
			hrc.isWaking = WAKING_MODE_NONE;
			trxIsTransmitting = false;
			break;

		case DMR_STATE_REPEATER_WAKE_1:
			{
				LedWrite(LED_RED, 1); // Turn on the Red LED while when we transmit the wakeup frame
				uint8_t spi_tx1[LC_DATA_LENGTH] = { 0xB8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
				spi_tx1[7] = (trxDMRID >> 16) & 0xFF;
				spi_tx1[8] = (trxDMRID >> 8) & 0xFF;
				spi_tx1[9] = (trxDMRID >> 0) & 0xFF;
				SPI0WritePageRegByteArray(0x02, 0x00, spi_tx1, LC_DATA_LENGTH);
				SPI0WritePageRegByte(0x04, 0x50, 0x30);
				SPI0WritePageRegByte(0x04, 0x41, 0x80);
				trxIsTransmitting = true;
			}
#if defined(ENABLE_WAKE_DIAG)
			wakeDiagPacket(ticksGetMillis());   // R58: ще один пакет пробудження пішов в ефір
#endif
			hrc.repeaterWakeupResponseTimeout = WAKEUP_RETRY_PERIOD;
			slotState = DMR_STATE_REPEATER_WAKE_2;
			break;

		case DMR_STATE_REPEATER_WAKE_2:
			addTimerCallback(hrc6000TxBurstCallback, 29, MENU_ANY, false);				//allow time for the wakeup burst to be sent then return to receive
			LedWrite(LED_RED, 0); // Turn off the Red LED while we are waiting for the repeater to wakeup
			HRC6000InitDigitalDmrRx();
			hrc.rxTSToggled = 0; // Start to count the TS toggling times while waking up the repeater.
			slotState = DMR_STATE_REPEATER_WAKE_3;
			break;

		case DMR_STATE_REPEATER_WAKE_3:
			if (hrc.rxTSToggled > 3)
			{
				// wait for the signal from the repeater to have toggled timecode at least three times, i.e the signal should be stable and we should be able to go into Tx
				slotState = DMR_STATE_RX_1;
				trxIsTransmitting = false;
				hrc.isWaking = WAKING_MODE_AWAKEN;
#if defined(ENABLE_WAKE_DIAG)
				wakeDiagAwaken(ticksGetMillis());
#endif
				hrc.tsLockedTS = -1;
				hrc.qsoDataSeqCount = 0;
				hrc.hasAudioData = false;
				hrc.receivedFramesCount = -1;
				hrc.insertSilenceFrame = false;
			}
			break;

		default:
			break;
	}



	// Timeout interrupted RX
	// In RMO, we don't check for the LC Terminator (because of echo), so this timeout handles
	// the end of reception, as it resets tickCount to zero when receiving data (hrc6000SysReceivedDataInt())
	if (slotState < DMR_STATE_TX_START_1)
	{
		hrc.tickCount++;
		if (((slotState == DMR_STATE_IDLE) && (hrc.tickCount > START_TICK_TIMEOUT)) ||
				(((slotState == DMR_STATE_RX_1) || (slotState == DMR_STATE_RX_2)) && (hrc.tickCount > END_TICK_TIMEOUT)))
		{
			HRC6000InitDigitalDmrRx();
			HRC6000ClearActiveDMRID();
			audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
			if ((voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false))
			{
				soundTerminateSound(); //stop any i2s sound transfers
			}

			LedWrite(LED_GREEN, 0);

			if (uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_STARTED)
			{
				uiDataGlobal.rxBeepState |= RX_BEEP_CARRIER_HAS_ENDED;

				// In DMO (HT to HT), otherwise Talker end beep won't be played.
				// The beep will be played first, followed 100ms later with carrier ending beep
				if ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_STARTED) && ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_ENDED) == 0))
				{
					uiDataGlobal.rxBeepState |= (RX_BEEP_TALKER_HAS_ENDED | RX_BEEP_TALKER_HAS_ENDED_EXEC);
				}
			}

			uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
			slotState = DMR_STATE_IDLE;
			trxIsTransmitting = false;
			hrc.tickCount = 0;
			hrc.tsLockedTS = -1;
			hrc.keepMonitorCapturedTSAfterTxing = false;
		}
	}
}

//the MDUV380 does not have the hardware for the Rx Interrupt This handler is retained for compatibility and is called from the timeslot interrupt handler.
static inline void hrc6000RxInterruptHandler(void)
{
	if(trxIsTransmittingDMR)					//if we are currently sending DMR then just turn off the RF
	{
		trxFastDMRTx(false);
	}
	else
	{
		trxActivateRx(false);	                // Else activate full Rx
	}

}

void hrc6000TxInterruptHandler(void)
{
#if defined(SFR_ENABLED)
	uint32_t sfrA0 = 0;
	bool sfrStart = false;

	if (sfrTestRiseExpected)
	{
		// Задній фронт RF_TX тестового пакета (EXTI2 на час тесту ловить обидва фронти)
		uint32_t now = DWT->CYCCNT;
		uint32_t w = sfrTestCycToUs(now - sfrTestTxFallCyc);

		sfrTestRiseExpected = false;
		sfrTestNoteRise(w);
		sfrTestRiseCyc = now;
		sfrTestRiseValid = true;

		if ((SFR_CFG_OPTS & SFR_OPT_HWEND) && (SFR_CFG_PROBE == SFR_PROBE_TX) && sfrTestBurstActive &&
				trxIsTransmittingDMR && (w >= SFR_TEST_HWEND_MIN_US))
		{
			hrc6000SfrTestEndBurst(SFR_END_HW);           // кінець пакета HR-C6000 -- вимикаємо PA і повертаємо прийом одразу
		}
		return;
	}

	if (sfrTestBurstPending)
	{
		sfrTestBurstPending = false;
		sfrTestBurstActive = true;
		SFR_CNT(sfrTestCounters.actStarted++);
		sfrTestTxFallCyc = DWT->CYCCNT;
		if (EXTI->RTSR & RF_TX_INTER_Pin)
		{
			sfrTestRiseExpected = true;
		}

		if (SFR_CFG_PROBE == SFR_PROBE_C6K)
		{
			// HR-C6000 передає, але AT1846S лишається в прийомі, PA вимкнено: RF не чіпаємо
			sfrTestNoteTxIsr(sfrTestCycToUs(sfrTestTxFallCyc - sfrTestFreeSlotCyc), 0);
			return;
		}
		sfrA0 = DWT->CYCCNT;

		if ((SFR_CFG_PROBE == SFR_PROBE_FASTTX) || (SFR_CFG_PROBE == SFR_PROBE_REPEAT))
		{
			// Етап 2 / прототип П1: легке перемикання на передачу (без RX вимк./увімк., HRC6000SetDMR, калібрування)
			if ((SFR_CFG_PROBE == SFR_PROBE_REPEAT) && (SFR_CFG_OPTS & SFR_OPT_RETUNE))
			{
				radioSfrTestFullTuneTx();          // П1в: повне перелаштування AT1846S на частоту передачі
				SFR_CNT(sfrTestCounters.rptRetuneTx++);
			}
			else
			{
				radioSfrTestFastTx(true, ((SFR_CFG_OPTS & SFR_OPT_NOFREQ) == 0), true);
			}
			if (SFR_CFG_PROBE == SFR_PROBE_REPEAT)
			{
				if ((SFR_CFG_OPTS & SFR_OPT_CCEARLY) == 0)
				{
					hrc6000SfrRptSetTxCc();                // П1г: CC пакета повтору на початку передачі
				}
				SFR_CNT(sfrTestCounters.rptDac = txDACDrivePower);
				SFR_CNT(sfrTestCounters.rptTxFreq = currentRadioDevice->currentTxFrequency);
			}
			trxIsTransmittingDMR = true;
			trxDMRstartTime = ticksGetMillis();
			sfrTestNoteTxIsr(sfrTestCycToUs(sfrTestTxFallCyc - sfrTestFreeSlotCyc), sfrTestCycToUs(DWT->CYCCNT - sfrA0));
			return;
		}
		sfrStart = true;
	}
	else if ((EXTI->RTSR & RF_TX_INTER_Pin) && (HAL_GPIO_ReadPin(RF_TX_INTER_GPIO_Port, RF_TX_INTER_Pin) == GPIO_PIN_SET))
	{
		return; // зайвий задній фронт (не тестового пакета) -- передавач по ньому не вмикаємо
	}
	if (trxIsTransmittingDMR == false)
	{
		// Етап 3: початок виклику (повне вмикання передавача нижче саме ставить частоту передачі й вимикає LNA)
		sfrTxOnRx = false;
		sfrTxCallGroup = (slotState >= DMR_STATE_TX_START_1) ? (int8_t)sfrTestTxCallStart() : -1;
	}
	else if (sfrTxOnRx)
	{
		hrc6000SfrTxSwap(true);                           // етап 3: назад на передачу перед пакетом
	}
	if (sfrTxCallGroup >= 0)
	{
		SFR_CNT(sfrTestCounters.txBursts[sfrTxCallGroup]++);
	}
#endif
	if(trxIsTransmittingDMR)
	{
		trxFastDMRTx(true);							//already transmitting so just use the fast Tx method.
	}
	else
	{
		trxActivateDMRTx();							//Not currently transmitting so do a full Tx activation.
	}
	trxDMRstartTime = ticksGetMillis();				// save the time the Tx was started so it can be stopped by the timeslot interrupt.
#if defined(SFR_ENABLED)
	if (sfrStart)
	{
		sfrTestNoteTxIsr(sfrTestCycToUs(sfrTestTxFallCyc - sfrTestFreeSlotCyc), sfrTestCycToUs(DWT->CYCCNT - sfrA0));
	}
#endif
}

void hrc6000SetInIRQHandler(bool in)
{
	if (in)
	{
		hrc.inIRQHandler = true;
	}
	else
	{
		hrc.interruptTimeout = 0;
		hrc.inIRQHandler = false;
	}
}

static void hrc6000InitDigitalState(void)
{
	hrc.interruptTimeout = 0;
	slotState = DMR_STATE_IDLE;
	trxIsTransmitting = false;
	hrc.tickCount = 0;
	hrc.skipCount = 0;
	hrc.tsAgreed = 0;
	hrc.hasEncodedAudio = false;
	hrc.receivedFramesCount = -1;
	hrc.insertSilenceFrame = false;
	hrc.tsDisagreed = 0;
	hrc.tsLockedTS = -1;
	hrc.qsoDataSeqCount = 0;
	hrc.hasAudioData = false;
	hrc.qsoDataTimeout = 0;
	hrc.skipOneTS = false;
	hrc.lastRxColorCode = 0xFF;
	hrc.lastRxColorCodeCount = 0;
	monitorModeData.dmrIsValid = false;
}

void HRC6000InitInterrupts(void)
{
	hrc6000InitDigitalState();

	interruptsInitC6000Interface();
}

void HRC6000InitDigitalDmrRx(void)
{
	HRC6000SetDMR();						 // ensure any registers changed by FM use are restored to DMR settings

	SPI0WritePageRegByte(0x04, 0x40, 0xC3);  // Enable DMR Tx, DMR Rx, Passive Timing, Normal mode
	SPI0WritePageRegByte(0x04, 0x41, 0x20);  // Set Sync Fail Bit (Reset?))
	SPI0WritePageRegByte(0x04, 0x41, 0x00);  // Reset
	SPI0WritePageRegByte(0x04, 0x41, 0x20);  // Set Sync Fail Bit (Reset?)
	SPI0WritePageRegByte(0x04, 0x41, 0x50);  // Receive during next Timeslot

	hrc.hasEncodedAudio = false;
	hrc.receivedFramesCount = -1;
	hrc.insertSilenceFrame = false;
	hrc.tsAgreed = 0;                     // Restart TS detection
	hrc.tsDisagreed = 0;
	hrc.qsoDataSeqCount = 0;
	hrc.hasAudioData = false;
	hrc.qsoDataTimeout = 0;
	hrc.lastRxColorCode = 0xFF;
	hrc.lastRxColorCodeCount = 0;
}

void HRC6000ResetTimeSlotDetection(void)
{
	if (hrc.keepMonitorCapturedTSAfterTxing == false)
	{
		audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
		if ((voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false))
		{
			soundTerminateSound(); //stop any i2s sound transfers
		}

		LedWrite(LED_GREEN, 0);

		hrc.timeCode = -1; // Clear current timecode synchronisation
		hrc.tsLockedTS = -1;
		hrc.hasEncodedAudio = false;
		hrc.receivedFramesCount = -1;
		hrc.insertSilenceFrame = false;
		hrc.tickCount = 0;
		hrc.tsAgreed = 0;
		hrc.tsDisagreed = 0;
		hrc.lastTimeCode = -2;
		dmrMonitorCapturedTS = -1;
		hrc.dmrMonitorCapturedTimeout = hrc6000GetTSTimeoutValue();
		hrc.qsoDataSeqCount = 0;
		hrc.hasAudioData = false;
		hrc.qsoDataTimeout = 0;
		hrc.skipOneTS = false;
		hrc.lastRxColorCode = 0xFF;
		hrc.lastRxColorCodeCount = 0;
		uiDataGlobal.rxBeepState = RX_BEEP_UNSET;
	}
}

void HRC6000InitDigital(void)
{
	// Partial timeslot detection reset
	audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
	if ((voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false))
	{
		soundTerminateSound(); //stop any i2s sound transfers
	}

	LedWrite(LED_GREEN, 0);

	hrc.timeCode = -1; // Clear current timecode synchronisation
	hrc.tickCount = 0;
	hrc.tsAgreed = 0;
	hrc.tsDisagreed = 0;
	hrc.lastTimeCode = -2;
	dmrMonitorCapturedTS = -1;
	hrc.qsoDataSeqCount = 0;
	hrc.hasAudioData = false;
	hrc.receivedFramesCount = -1;
	hrc.insertSilenceFrame = false;
	hrc.qsoDataTimeout = 0;
	hrc.dmrMonitorCapturedTimeout = hrc6000GetTSTimeoutValue();
	hrc.keepMonitorCapturedTSAfterTxing = false;
	hrc.skipOneTS = false;

	HRC6000InitDigitalDmrRx();
	hrc6000InitDigitalState();

	interruptsEnableC6000Interrupts();//	NVIC_EnableIRQ(PORTC_IRQn);

	codecInit(false);
}

void HRC6000TerminateDigital(void)
{
	audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
	if ((voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false))
	{
		soundTerminateSound(); //stop any i2s sound transfers
	}
	LedWrite(LED_GREEN, 0);
	hrc6000InitDigitalState();

//vk3kyy this does not seem to be needed NVIC_DisableIRQ(PORTC_IRQn);
}

static void hrc6000TriggerPrivateCallQSODataDisplay(void)
{
	// If the display is holding on the PC accept text and the incoming call is not a PC
	if ((hrc.qsoDataSeqCount == QSODATA_THRESHOLD_COUNT) &&
			(uiDataGlobal.PrivateCall.state == PRIVATE_CALL_ACCEPT) && (DMR_frame_buffer[0] == TG_CALL_FLAG))
	{
		uiDataGlobal.displayQSOState = QSO_DISPLAY_CALLER_DATA;
	}

	hrc.qsoDataTimeout = QSODATA_TIMER_TIMEOUT;
}

#if defined(ENABLE_AES) && defined(DMR_AES_DIAG_RX)
/* AES-fix3 C2: «чиста копія» hrc6000SendPcOrTgLCHeader для зрізу в дампі (0x84): ті самі 12 байтів, що пішли б на page 0x02:0x00 у шифрованому
 * виклику, але БЕЗ запису в SPI і без залежності від dmrAesTxActive() (у момент дампу передачі нема). Це ДУБЛЬ, а не рефакторинг: спільну
 * функцію не чіпаємо, щоб типова збірка лишалась без змін. Змінюєш hrc6000SendPcOrTgLCHeader -- міняй і тут. */
void hrc6000DiagOursLC(uint8_t lc12[12])
{
	lc12[0] = (trxTalkGroupOrPcId >> 24) & 0xFF;
	lc12[1] = 0x10;            // FID: DMRA / Motorola feature set (як у hrc6000SendPcOrTgLCHeader при dmrAesTxActive())
	lc12[2] = 0x40;            // SO: encryption
	lc12[3] = (trxTalkGroupOrPcId >> 16) & 0xFF;
	lc12[4] = (trxTalkGroupOrPcId >> 8) & 0xFF;
	lc12[5] = (trxTalkGroupOrPcId >> 0) & 0xFF;
	lc12[6] = (trxDMRID >> 16) & 0xFF;
	lc12[7] = (trxDMRID >> 8) & 0xFF;
	lc12[8] = (trxDMRID >> 0) & 0xFF;
	lc12[9] = 0x00;
	lc12[10] = 0x00;
	lc12[11] = 0x00;
}
#endif

static void hrc6000SendPcOrTgLCHeader(void)
{
	uint8_t spi_tx[LC_DATA_LENGTH];

	spi_tx[0] = (trxTalkGroupOrPcId >> 24) & 0xFF;
	spi_tx[1] = 0x00;
	spi_tx[2] = 0x00;
#ifdef ENABLE_AES
	// Encrypted call: announce it in the Voice LC header exactly like a stock TYT —
	// FID = 0x10 (DMRA/Motorola feature set), Service Options bit 0x40 (encryption).
	// A stock TYT RX (and DSD-FME) needs this to engage decryption with its key.
	if (dmrAesTxActive())
	{
		spi_tx[1] = 0x10;            // FID: DMRA / Motorola feature set
		spi_tx[2] = 0x40;            // SO: encryption
	}
#endif
	spi_tx[3] = (trxTalkGroupOrPcId >> 16) & 0xFF;
	spi_tx[4] = (trxTalkGroupOrPcId >> 8) & 0xFF;
	spi_tx[5] = (trxTalkGroupOrPcId >> 0) & 0xFF;
	spi_tx[6] = (trxDMRID >> 16) & 0xFF;
	spi_tx[7] = (trxDMRID >> 8) & 0xFF;
	spi_tx[8] = (trxDMRID >> 0) & 0xFF;
	spi_tx[9] = 0x00;
	spi_tx[10] = 0x00;
	spi_tx[11] = 0x00;
	SPI0WritePageRegByteArray(0x02, 0x00, spi_tx, LC_DATA_LENGTH);
}

#if defined(ENABLE_DMR_DATA)
// Key-up burst for a DATA call: emit the next queued burst (the CSBK preamble) instead of
// a Voice-LC header. A stock TYT SMS is CSBK-led with NO Voice-LC headers; front-loading
// Voice-LC bursts makes the receiver classify the transmission as an incoming VOICE call
// and drop the data PDU. Consuming the first 3 preamble CSBKs here (across TX_START_1/3/5)
// leaves the remaining CSBKs + headers + blocks for TX_2, so the on-air frame is CSBK-led
// exactly like a stock SMS. Falls back to Voice-LC only if the queue is unexpectedly empty.
/* Повертає false, якщо передачу ЗУПИНЕНО (fast end і черга вже порожня) -- тоді виклик у
 * TX_START_x має одразу вийти, не змінюючи slotState.
 *
 * ui1/fix4 (2026-10-04, запис BBD_0003): квитанція SMS -- це ОДИН burst. Стартова
 * послідовність бере data-burst-и тричі (TX_START_1/3/5), тож у START_3 і START_5 черга вже
 * порожня, і старий fallback записував тип 0x10 (VLC_HDR) -- а сторінка 0x02 досі тримала
 * байти заголовка. У ефір ішли ДВА VLC_HDR з тими самими байтами. Для fast end тепер: черга
 * скінчилась -> зупинити передачу, як і в TX_2. Звичайний кінець і голос -- як були. */
static bool hrc6000DataTxStartBurst(void)
{
	uint8_t dtype;
	uint8_t payload[DMR_DATA_BURST_LEN] = { 0 };  /* 18 B buffer; preambles use only first 12 */

	if (dmrDataTxNextBurst(&dtype, payload))
	{
		int plen = (dtype == 0x80) ? 18 : LC_DATA_LENGTH;
		SPI0WritePageRegByteArray(0x02, 0x00, payload, plen);
		SPI0WritePageRegByte(0x04, 0x50, dtype);   // CSBK preamble (0x30) -> data-call key-up
	}
	else if (dmrDataTxFastEnd())
	{
		dmrDataTxEnd();                            // clears trxTransmissionEnabled
		hrc.transmissionEnabled = false;
		hrc6000DataTxFastStop();
		return false;
	}
	else
	{
		SPI0WritePageRegByte(0x04, 0x50, 0x10);    // fallback: Voice-LC header
	}
	return true;
}

/* Fast end: в ефір більше нічого -- ні термінатора, ні TX_END. Спільне для TX_2 і стартової
 * послідовності (див. hrc6000DataTxStartBurst). */
static void hrc6000DataTxFastStop(void)
{
	SPI0WritePageRegByte(0x04, 0x41, 0x00);   // в наступному слоті не передавати
	HRC6000InitDigitalDmrRx();
	hrc.isWaking = WAKING_MODE_NONE;
	hrc.keepMonitorCapturedTSAfterTxing = false;
	hrc.timeCode = -1;
	trxIsTransmitting = false;                // -> dmrDataTxFinishPoll зніме ПА за <=5 мс
	slotState = DMR_STATE_IDLE;
}
#endif

#ifdef ENABLE_AES
// Resolve the AES TX key id for the channel being keyed up. The codeplug channel "encrypt"
// byte (CodeplugChannel_t.encrypt) selects per-channel encryption:
//   0      = inherit the global TX key selector (dmrAesTxKeyId(), the AESK block default)
//   1..15  = encrypt TX on this channel with that AES key slot
//   0xFF   = force CLEAR (unencrypted) TX on this channel, overriding the global selector
// Читаємо не сам байт encrypt, а codeplugChannelGetAesKeySlot(): на каналі з власним
// DMR ID той байт зайнятий під ID, і слот ключа тоді лежить у _UNUSED_2 з міткою 0xA0
// (див. коментар біля хелпера в codeplug.h). Так шифрування доступне й на таких каналах.
// If the selected key slot has no key loaded, dmrAesTxStart() falls back to clear TX (no garble).
// Backward compatible: a channel with slot == 0 behaves exactly as the global selector.
static uint8_t hrc6000ResolveAesTxKeyId(void)
{
	// Global TX key прибрано (2026-09-11, прохання користувача): шифрування вибирається
	// ЛИШЕ в налаштуваннях каналу. slot 1..15 -> цей ключ; усе інше (0 = старий "Inherit",
	// 0xFF = Off, або поза діапазоном) -> без шифру. Тобто за замовчуванням TX чистий.
	// R135-HOTSPOT: у Hotspot голос приходить із мережі готовими AMBE-кадрами повз кодер, тобто
	// не шифрується. Ключ каналу тут давав PI-заголовок і позначку шифрування над відкритим голосом.
	if (settingsUsbMode == USB_MODE_HOTSPOT)
	{
		return 0;
	}

	if (currentChannelData != NULL)
	{
		uint8_t chEnc = codeplugChannelGetAesKeySlot(currentChannelData);

		if ((chEnc >= 1) && (chEnc < DMR_AES_MAX_KEYS))
		{
			return chEnc;              // per-channel: use this key slot
		}
	}

	return 0;                          // без шифру за замовчуванням
}

// Seed the per-call Message Indicator from the STM32 on-chip TRNG (RNG @ 0x50060800).
// Falls back to the millisecond tick if the RNG never produces a word, so TX can't hang.
static uint32_t hrc6000AesRngSeed(void)
{
	RCC->AHB2ENR |= RCC_AHB2ENR_RNGEN;
	RNG->CR |= RNG_CR_RNGEN;
	for (int i = 0; i < 64; i++)
	{
		if (RNG->SR & (RNG_SR_CEIS | RNG_SR_SEIS))
		{
			// Апаратна помилка тактування/насіння RNG (errata-класу) - подальше очікування
			// DRDY безглузде, одразу переходимо на резервне джерело нижче.
			break;
		}
		if (RNG->SR & RNG_SR_DRDY)
		{
			return RNG->DR;
		}
	}
	return ticksGetMillis();
}

// Emit the DMRA Privacy Indicator (PI) Header as a Data Type 0000 burst at call key-up,
// carrying ALG/KEY/MI. This delivers the initial MI to the receiver BEFORE the voice, so it
// decrypts from voice frame A instead of waiting a full superframe for the in-AMBE late entry
// (which leaves the first ~360 ms garbled). The caller re-writes the group Voice LC (page 0x02)
// afterwards so the in-voice embedded LC stays correct. Returns false (no burst) when encrypted
// TX isn't active. Mirrors the stock TYT, which sends this PI burst at call start.
static bool hrc6000SendAesPIHeader(void)
{
	uint8_t spi_tx[LC_DATA_LENGTH] = { 0 };

	if (dmrAesTxBuildPI(spi_tx) != 7)
	{
		return false;
	}
	SPI0WritePageRegByteArray(0x02, 0x00, spi_tx, LC_DATA_LENGTH); // PI LC: 25 10 01 <MI4>
	SPI0WritePageRegByte(0x04, 0x50, 0x00); // Data Type 0000 (PI Header), Data, LCSS=00
	return true;
}

#endif

static bool hrc6000CallAcceptFilter(void)
{
	if (settingsUsbMode == USB_MODE_HOTSPOT)
	{
		//In Hotspot mode, we need to accept all incoming traffic, otherwise private calls won't work
		if ((DMR_frame_buffer[0] == TG_CALL_FLAG) || (DMR_frame_buffer[0] == PC_CALL_FLAG) ||
				((DMR_frame_buffer[0] >= 0x04) && (DMR_frame_buffer[0] <= 0x08))) // we maybe received TA / GPS
		{
			return true;
		}
		else
		{
			return false; // Not a PC or TG call
		}
	}
	else
	{
		return ((DMR_frame_buffer[0] == TG_CALL_FLAG) || (hrc.receivedTgOrPcId == (trxDMRID | (PC_CALL_FLAG << 24))));
	}
}

static void hrc6000ManageCCHoldState(void)
{
	uint32_t m = ticksGetMillis();

	if ((m - hrc.ccHoldReleaseTickTime) >= 1)
	{
		hrc.ccHoldReleaseTickTime = m;

		if ((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) && (hrc.ccHold == false))
		{
			hrc.ccHold = true;
		}
		else if((hrc.transmissionEnabled == false) && ((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) == 0) && hrc.ccHold)
		{
			if (slotState == DMR_STATE_IDLE)
			{
				if ((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) == 0)
				{
					hrc.ccHoldTimer++;
				}
				else
				{
					hrc.ccHoldTimer -= ((hrc.ccHoldTimer > 0) ? 1 : 0);
				}

				if (hrc.ccHoldTimer >= CC_HOLD_TIME)
				{
					hrc.ccHold = false;
					hrc.ccHoldTimer = 0;
					hrc.lastRxColorCode = 0xFF;
					hrc.lastRxColorCodeCount = 0;
					monitorModeData.dmrIsValid = false;
				}
			}
			else
			{
				hrc.ccHoldTimer = 0;
			}
		}
	}
}

static void hrc6000Tick(void)
{
	hrc6000ManageCCHoldState();

	if (hrc.transmissionEnabled && (hrc.isWaking == WAKING_MODE_NONE))
	{
		// DMO: Start transmitting
		// RMO: Waking up the repeater if it's not already listening to it.
		if (slotState == DMR_STATE_IDLE)
		{
			// Because the ISR's also write to the SPI we need to disable interrupts on Port C when doing any SPI transfers.
			// Otherwise there could be clashes in the SPI subsystem.
			// This is possibly not the ideal solution, and a better solution may be found at a later date
			// But at least it should prevent things going too badly wrong

			interruptsDisableC6000Interrupts();//			NVIC_DisableIRQ(PORTC_IRQn);

			// Ensure the ISR has exited
			while (hrc.inIRQHandler);

			if (currentRadioDevice->trxDMRModeTx == DMR_MODE_DMO)
			{
				if (settingsUsbMode != USB_MODE_HOTSPOT)
				{
					codecInit(false);
				}
				else
				{
					hrc.hotspotPostponedFrameHandling = (HS_NUM_OF_SILENCE_SEQ_ON_STARTUP * 6);
					// LC and Frame data will be uplodaded in hrc6000TimeslotInterruptHandler(), DMR_STATE_TX_2 case.
					memcpy((uint8_t *)deferredUpdateBuffer, (uint8_t *)&audioAndHotspotDataBuffer.hotspotBuffer[wavbuffer_read_idx], AMBE_AUDIO_LENGTH + LC_DATA_LENGTH);
					// Note:
					//       We don't increment the buffer indexes, because this is also the first frame of audio and we need
					// it later, and LC data are needed for the silent frames
					hrc.hotspotDMRTxFrameBufferEmpty = true; // We will send silence at the beginning of the transmission
				}

				slotState = DMR_STATE_TX_START_1;
#if defined(ENABLE_DMR_DATA)
#if defined(ENABLE_SMS_DIAG)
				if (dmrDataTxActive()) { dmrDataTxNoteSlotStart(); }   // етап затримки квитанції (діагностика)
#endif
#endif
			}
			else
			{
				if (settingsUsbMode != USB_MODE_HOTSPOT)
				{
					codecInit(false);
				}

				hrc.isWaking = WAKING_MODE_WAITING;
				hrc.wakeTriesCount = 0;
				slotState = DMR_STATE_REPEATER_WAKE_1;
#if defined(ENABLE_WAKE_DIAG)
				// R58: новий сеанс журналу (to0 -- залишок таймера від минулого сеансу: 0 = випадок B, R57 §1)
				wakeDiagBegin(ticksGetMillis(), uiDataGlobal.currentSelectedChannelNumber,
						currentRadioDevice->currentRxFrequency, currentRadioDevice->currentTxFrequency,
						trxGetDMRColourCode(), (uint16_t)hrc.repeaterWakeupResponseTimeout);
#endif
			}

			hrc.txSequence = 0;
			hrc.ambeBufferCount = 0;
			hrc.deferredUpdateBufferOutPtr = deferredUpdateBuffer;
			hrc.deferredUpdateBufferInPtr = deferredUpdateBuffer;

			hrc.timeCode = -1; // Clear current timecode synchronisation
			hrc.tsAgreed = 0;
			hrc.tsDisagreed = 0;
			hrc.hasEncodedAudio = false;
			hrc.receivedFramesCount = -1;
			hrc.insertSilenceFrame = false;
			hrc.lastTimeCode = -2;
			dmrMonitorCapturedTS = -1;
			hrc.dmrMonitorCapturedTimeout = TS_SYNC_STARTUP_TIMEOUT;
			hrc.keepMonitorCapturedTSAfterTxing = false;
			hrc.qsoDataSeqCount = 0;
			hrc.hasAudioData = false;
			hrc.qsoDataTimeout = 0;
			hrc.skipOneTS = false;

			SPI0WritePageRegByte(0x04, 0x21, 0xA2); // Set Polite to Color Code and Reset vocoder encodingbuffer
			SPI0WritePageRegByte(0x04, 0x22, 0x86); // Start Vocoder Encode, I2S mode

			interruptsEnableC6000Interrupts();//			NVIC_EnableIRQ(PORTC_IRQn);

			SPI0WritePageRegByte(0x04, 0x40, 0xE3); // TX and RX enable, Active Timing.
			hrc.interruptTimeout = 0;
		}
		else
		{
			// Note. In Tier 2 Passive (Repeater operation). The radio will already be receiving DMR frames from the repeater
			// And the transition from Rx to Tx is handled in the Timeslot ISR state machine
		}
	}

	// Timeout interrupt
	// This code appears to check whether there has been a TS ISR in the last 200 RTOS ticks
	// If not, it reinitialises the DMR subsystem
	// -> As long the ISR is called, interruptTimeout is set to 0. This permits to
	//    detect when the DMR subsystem has stopped running (no DMR signal).
	if (slotState != DMR_STATE_IDLE)
	{
		if (hrc.interruptTimeout < INTERRUPT_TIMEOUT)
		{
			hrc.interruptTimeout++;

			if (hrc.interruptTimeout == INTERRUPT_TIMEOUT)
			{
#if defined(ENABLE_WAKE_DIAG)
				if (hrc.isWaking == WAKING_MODE_WAITING)
				{
					wakeDiagIntTimeout();   // R58: TS-переривання зникли посеред пробудження
				}
#endif
				HRC6000InitDigital();// sets 	interruptTimeout=0;
				HRC6000ClearActiveDMRID();
				if (uiDataGlobal.displayQSOState != QSO_DISPLAY_DEFAULT_SCREEN)
				{
					uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
				}
				slotState = DMR_STATE_IDLE;
				trxIsTransmitting = false;
				hrc.tickCount = 0;
				hrc.tsLockedTS = -1;
				hrc.tsAgreed = 0;
				hrc.tsDisagreed = 0;
				hrc.hasEncodedAudio = false;
				hrc.receivedFramesCount = -1;
				hrc.insertSilenceFrame = false;
				hrc.qsoDataSeqCount = 0;
				hrc.hasAudioData = false;
				hrc.qsoDataTimeout = 0;
				hrc.skipOneTS = false;
			}
		}
	}
	else
	{
		hrc.interruptTimeout = 0;
	}

	if (hrc.transmissionEnabled)
	{
		if (hrc.isWaking == WAKING_MODE_WAITING)
		{
			// The wakeup response is still expected...
			if (hrc.repeaterWakeupResponseTimeout > 0)
			{
				hrc.repeaterWakeupResponseTimeout--;
			}
			else
			{
				// The wakeup response time has expired
				// Retry, once again (limit is set into the codeplug)
#if defined(ENABLE_WAKE_DIAG)
				wakeDiagZero(ticksGetMillis());   // R58: таймер дійшов до нуля
#endif
				hrc.wakeTriesCount++;
				if (hrc.wakeTriesCount > codeplugGetRepeaterWakeAttempts())
				{
					hrc.isWaking = WAKING_MODE_FAILED;// signal that the Wake process has failed.
#if defined(ENABLE_WAKE_DIAG)
					wakeDiagFail(ticksGetMillis());
#endif
				}
				else
				{
					// Retry. Stop everything and restart.

					interruptsDisableC6000Interrupts();//NVIC_DisableIRQ(PORTC_IRQn);

					// Ensure the ISR has exited
					while (hrc.inIRQHandler);

					hrc.repeaterWakeupResponseTimeout = WAKEUP_RETRY_PERIOD;
					slotState = DMR_STATE_REPEATER_WAKE_1;
					hrc.timeCode = -1; // Clear current timecode synchronisation
					hrc.tickCount = 0;
					hrc.tsAgreed = 0;
					hrc.tsDisagreed = 0;
					hrc.hasEncodedAudio = false;
					hrc.receivedFramesCount = -1;
					hrc.insertSilenceFrame = false;
					hrc.lastTimeCode = -2;
					dmrMonitorCapturedTS = -1;
					hrc.dmrMonitorCapturedTimeout = TS_SYNC_STARTUP_TIMEOUT;
					hrc.keepMonitorCapturedTSAfterTxing = false;
					hrc.qsoDataSeqCount = 0;
					hrc.hasAudioData = false;
					hrc.qsoDataTimeout = 0;
					hrc.skipOneTS = false;

					SPI0WritePageRegByte(0x04, 0x21, 0xA2); // Set Polite to Color Code and Reset vocoder encodingbuffer
					SPI0WritePageRegByte(0x04, 0x22, 0x86); // Start Vocoder Encode, I2S mode

					interruptsEnableC6000Interrupts();//					NVIC_EnableIRQ(PORTC_IRQn);

					SPI0WritePageRegByte(0x04, 0x40, 0xE3); // TX and RX enable, Active Timing.
					hrc.interruptTimeout = 0;
				}
			}
		}
		else
		{
			// normal operation. Not waking the repeater
			if (settingsUsbMode == USB_MODE_HOTSPOT)
			{
				if ((hrc.hotspotPostponedFrameHandling == 0) && hrc.hotspotDMRTxFrameBufferEmpty && (wavbuffer_count > 0))
				{
					memcpy((uint8_t *)deferredUpdateBuffer, (uint8_t *)&audioAndHotspotDataBuffer.hotspotBuffer[wavbuffer_read_idx], AMBE_AUDIO_LENGTH + LC_DATA_LENGTH);

					wavbuffer_read_idx = ((wavbuffer_read_idx + 1) % HOTSPOT_BUFFER_COUNT);

					wavbuffer_count--;
					hrc.hotspotDMRTxFrameBufferEmpty = false;
				}
			}
			else
			{
				// Once there are 2 buffers available they can be encoded into one AMBE block
				// The will happen  prior to the data being needed in the TS ISR, so that by the time tick_codec_encode encodes complete,
				// the data is ready to be used in the TS ISR
				if (wavbuffer_count >= 2)
				{
#if defined(PARROT_ENABLED)
					// Parrot: замість мікрофона -- записаний виклик з кільця «Переслухати» (той самий темп: 2 буфери мікрофона на блок)
					if (parrotTxFeedActive())
					{
						parrotTxNextBlock((uint8_t *)hrc.deferredUpdateBufferInPtr);
					}
					else
#endif
					codecEncodeBlock((uint8_t *)hrc.deferredUpdateBufferInPtr);

					hrc.deferredUpdateBufferInPtr += LENGTH_AMBE_BLOCK;

					if (hrc.deferredUpdateBufferInPtr > DEFERRED_UPDATE_BUFFER_END)
					{
						hrc.deferredUpdateBufferInPtr = deferredUpdateBuffer;
					}
					hrc.ambeBufferCount++;
				}
			}
		}
	}
	else
	{
		// receiving RF DMR
		if (settingsUsbMode == USB_MODE_HOTSPOT)
		{
			if (hrc.hotspotDMRRxFrameBufferAvailable && hrc6000CrcIsValid() && hrc.ccHold && (hrc.tsAgreed > TS_STABLE_THRESHOLD) && hrc6000CheckColourCodeFilter())
			{
				hotspotRxFrameHandler((uint8_t *)DMR_frame_buffer);
				hrc.hotspotDMRRxFrameBufferAvailable = false;
			}
		}
		else
		{
			if (monitorModeData.isEnabled && (monitorModeData.dmrTimeout > 0))
			{
				if (hrc.rxCRCisValid == false) // Here, we shouldn't use hrc6000CrcIsValid(), otherwise monitor mode will get stuck in DMR
				{
					monitorModeData.dmrTimeout--;
					if (monitorModeData.dmrTimeout == 0)
					{
						monitorModeData.dmrIsValid = false;
						// switch to analog
						trxSetModeAndBandwidth(RADIO_MODE_ANALOG, true);
						currentChannelData->sql = CODEPLUG_MIN_VARIABLE_SQUELCH;
						trxSetRxCSS(RADIO_DEVICE_PRIMARY, CODEPLUG_CSS_TONE_NONE);
						uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
						headerRowIsDirty = true;
					}
				}
				else
				{
					//found DMR signal
					monitorModeData.dmrTimeout = 0;
					monitorModeData.qsoInfoUpdated = true;
					monitorModeData.dmrIsValid = false;
					if (monitorModeData.isEnabled)
					{
						monitorModeData.triggered = true;
					}
					HRC6000ClearActiveDMRID();
					lastHeardClearLastID();
					// Detect the correct TS
					// Avoid to call HRC6000ResetTimeSlotDetection(), as it close the Audio amp and turn the LED off
					hrc.timeCode = -1;
					hrc.tsAgreed = 0;
					hrc.tsDisagreed = 0;
					hrc.hasEncodedAudio = false;
					hrc.receivedFramesCount = -1;
					hrc.insertSilenceFrame = false;
					hrc.lastTimeCode = -2;
					dmrMonitorCapturedTS = -1;
					hrc.dmrMonitorCapturedTimeout = TS_SYNC_STARTUP_TIMEOUT;
					hrc.keepMonitorCapturedTSAfterTxing = false;
					hrc.qsoDataSeqCount = 0;
					hrc.hasAudioData = false;
					hrc.qsoDataTimeout = 0;
					hrc.skipOneTS = false;
				}
			}

			taskENTER_CRITICAL();
			if (hrc.hasEncodedAudio || hrc.insertSilenceFrame)
			{
				// voice prompts take priority over incoming DMR audio
				if ((voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false)
#if defined(ENABLE_CALL_REPLAY)
						// Форк: "Переслухати" теж має пріоритет над живим прийомом -- той самий
						// принцип, що й для voicePrompts/melody вище (не змішувати два джерела
						// аудіо на спільному звукобуфері). callReplayTick() сам перерве
						// відтворення, щойно з'явиться нова несуча (callReplay.c).
						&& (callReplayIsPlaying() == false)
#endif
						)
				{
					if ((WAV_BUFFER_COUNT - wavbuffer_count) < 3) // If we're running low on audio decoding storage
					{
						hrc.bufferLimitReachedCount = 6; // cancels decoding of the next 6 buffers.
					}

					if (hrc.bufferLimitReachedCount > 0)
					{
						hrc.bufferLimitReachedCount--;
					}
					else
					{
#if defined(ENABLE_CALL_REPLAY)
						// Форк: захоплення в кільце "Переслухати" -- лише РЕАЛЬНО прийняті кадри
						// (не вставлена тиша), лише memcpy у критичній секції (docs/recording-
						// feasibility.md, розділ 2.3). AES-виклики (dmrAesRxActive()) пропускаються
						// всередині callReplayCaptureTick() -- дивись callReplay.h.
						if (!(hrc.hasAbnormalExit || hrc.insertSilenceFrame))
						{
							callReplayCaptureTick((const uint8_t *)(DMR_frame_buffer + LC_DATA_LENGTH),
									(dmrAesRxActive() != 0), ticksGetMillis());
						}
#endif
#ifdef ENABLE_AES
						{
							// AES-fix2 B3: канонічну тишу (в т.ч. вставлену нами самими при збої) не розшифровувати -- інакше на паузі шум.
							const uint8_t *aesBlk = (const uint8_t *)((hrc.hasAbnormalExit || hrc.insertSilenceFrame) ? SILENCE_AUDIO : (DMR_frame_buffer + LC_DATA_LENGTH));
							dmrAesRxSilentBlock(dmrAesRxActive() && dmrAesRxIsSilence(aesBlk, SILENCE_AUDIO));
							codecDecode((uint8_t *)aesBlk, 3);
							dmrAesRxSilentBlock(0);
						}
#else
						codecDecode((uint8_t *)((hrc.hasAbnormalExit || hrc.insertSilenceFrame) ? SILENCE_AUDIO : (DMR_frame_buffer + LC_DATA_LENGTH)), 3);
#endif
					}
				}

				// Will process the encoded audio on the next call, silence was inserted
				if ((hrc.hasEncodedAudio && hrc.insertSilenceFrame) == false)
				{
					hrc.hasEncodedAudio = false;
				}

				hrc.insertSilenceFrame = false;
				hrc.hasAbnormalExit = false; // Clear abnormal exit
			}
			soundTickRXBuffer();
			taskEXIT_CRITICAL();
		}

		if (hrc.qsoDataTimeout > 0)
		{
			// Only timeout the QSO data display if not displaying the Private Call Accept Yes/No text
			// if menuUtilityReceivedPcId is non zero the Private Call Accept text is being displayed
			if (uiDataGlobal.PrivateCall.state != PRIVATE_CALL_ACCEPT)
			{
				hrc.qsoDataTimeout--;
				if (hrc.qsoDataTimeout == QSODATA_RX_BEEP_TIMER_TIMEOUT)
				{
					if ((uiDataGlobal.rxBeepState & RX_BEEP_CARRIER_HAS_STARTED) && (uiDataGlobal.rxBeepState & RX_BEEP_TALKER_IDENTIFIED) &&
							(uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_STARTED) && ((uiDataGlobal.rxBeepState & RX_BEEP_TALKER_HAS_ENDED) == 0))
					{
						uiDataGlobal.rxBeepState |= (RX_BEEP_TALKER_HAS_ENDED | RX_BEEP_TALKER_HAS_ENDED_EXEC);
					}
				}

				if (hrc.qsoDataTimeout == 0)
				{
					hrc.qsoDataSeqCount = 0;
					hrc.tickCount = 0;
					uiDataGlobal.displayQSOState = QSO_DISPLAY_DEFAULT_SCREEN;
					memset((uint8_t *)hrc.previousLCBuf, 0x00, LC_DATA_LENGTH); // Some repeaters are accessed from analog, hence sending the same DMR ID for all everyone
				}
			}
		}
	}

	if ((currentRadioDevice->trxDMRModeRx == DMR_MODE_RMO) &&
				(hrc.transmissionEnabled == false) && (dmrMonitorCapturedTS != -1) && (hrc.dmrMonitorCapturedTimeout > 0))
	{
		hrc.dmrMonitorCapturedTimeout--;
		if (hrc.dmrMonitorCapturedTimeout == 0)
		{
			hrc.hasAudioData = false;
			hrc.dmrMonitorCapturedTimeout = hrc6000GetTSTimeoutValue();

			// We're still receiving something, maybe from the other TS, hence start to dance between both TS.
			if (((nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN) == 0) &&
					((slotState == DMR_STATE_RX_1) || (slotState == DMR_STATE_RX_2)))
			{
				hrc.skipOneTS = true;
			}
			else
			{
				dmrMonitorCapturedTS = -1; // Reset the TS capture
				hrc.keepMonitorCapturedTSAfterTxing = false;
				hrc.tickCount = 0;
				hrc.tsAgreed = 0;
				hrc.tsDisagreed = 0;
				hrc.hasEncodedAudio = false;
				hrc.receivedFramesCount = -1;
				hrc.insertSilenceFrame = false;
				hrc.qsoDataSeqCount = 0;
				hrc.qsoDataTimeout = 0;
				if (monitorModeData.isEnabled) // Reset monitor mode startup, if enabled.
				{
					monitorModeData.triggered = true;
					monitorModeData.dmrIsValid = false;
				}
			}
		}
	}

	hrc.rxCRCisValid = false;// Reset this
}

static void hrc6000TaskFunction(void *data)
{
	while (1U)
	{
			hrc6000Task.AliveCount = TASK_FLAGGED_ALIVE;
			
//		if (timer_hrc6000task == 0)       G4EML don't use PIT counter method. Use vtaskDelay() instead
//		{

			// Update our atomic transmission state
			hrc.transmissionEnabled = trxTransmissionEnabled;

			// If DIGITAL mode is active, we must handle it ;-)
			if (trxGetMode() == RADIO_MODE_DIGITAL)
			{
				hrc6000Tick();
			}

//			timer_hrc6000task = 1; // Reset ISR activity marker
//		}
		vTaskDelay((1U / portTICK_PERIOD_MS));
	}
}

void HRC6000InitTask(void)
{
#if defined(ENABLE_WAKE_DIAG)
	wakeDiagInit();   // R58: журнал у CCM -- явне обнулення до старту задачі, що пише в нього
#endif
	xTaskCreate(hrc6000TaskFunction,            /* pointer to the task */
			"hrc6000Task",                      /* task name for kernel awareness debugging */
			HRC6000_TASK_STACK_WORDS,           /* task stack size -- іменована константа (HR-C6000.h) */
			NULL,                               /* optional task startup argument */
			(UBaseType_t)osPriorityNormal,      /* initial priority */
			&hrc6000Task.Handle                 /* optional task handle to create */
	);

	hrc6000Task.Running = true;
	hrc6000Task.AliveCount = TASK_FLAGGED_ALIVE;
}

// RC. I had to use accessor functions for the isWaking flag
// because the compiler seems to have problems with volatile vars as externs used by other parts of the firmware (the Tx Screen)
void HRC6000ClearIsWakingState(void)
{
	hrc.isWaking = WAKING_MODE_NONE;
}

int HRC6000GetIsWakingState(void)
{
	return hrc.isWaking;
}

#if defined(ENABLE_ROAM_RETRY)
// R59 (було R58-прототип стрибка, R57 §2): перезапустити пробудження після того, як UI-задача перемкнула канал
// (частоти, колір-код, DMR ID, TG) при УТРИМУВАНОМУ PTT. Скид як у HRC6000ForceDMRIdleForTx (під ENABLE_DMR_DATA, тут
// продубльований, бо журнал може будуватись і без нього): під guard-ом переривань C6000, після виходу ISR.
// Наступний hrc6000Tick() бачить transmissionEnabled && isWaking==NONE && slotState==IDLE і сам запускає ПОВНИЙ старт
// пробудження (wakeTriesCount=0, timeCode=-1, лічильники синхронізації, регістри 0x21/0x22/0x40).
// trxTransmissionEnabled тут НЕ чіпається -- PTT утримується. Викликати лише з UI-задачі.
void HRC6000RestartWakeForRoam(void)
{
	interruptsDisableC6000Interrupts();

	// Ensure the ISR has exited before we mutate the slot state it also writes.
	while (hrc.inIRQHandler);

	slotState = DMR_STATE_IDLE;
	trxIsTransmitting = false;
	hrc.isWaking = WAKING_MODE_NONE;
	hrc.tickCount = 0;

	interruptsEnableC6000Interrupts();
}
#endif // ENABLE_ROAM_RETRY

#if defined(ENABLE_DMR_DATA)
// Force the DMR digital slot to IDLE so a host-queued data TX (functions/dmr_data.c)
// keys deterministically, even when the slot is currently in an RX state from stray or
// recent activity. hrc6000Tick() starts a DMR TX only from DMR_STATE_IDLE; the normal
// PTT path doesn't force this either -- it relies on the channel being quiet long enough
// for the timeslot ISR to settle the slot to IDLE (after END_TICK_TIMEOUT). This mirrors
// that ISR RX-timeout reset (slotState -> IDLE), under the same interrupt guard the rest
// of this file uses when mutating slotState. Intended for the controlled self-test path;
// it will key over an active call (impolite), which is exactly what the harness wants.
void HRC6000ForceDMRIdleForTx(void)
{
	interruptsDisableC6000Interrupts();

	// Ensure the ISR has exited before we mutate the slot state it also writes.
	while (hrc.inIRQHandler);

	slotState = DMR_STATE_IDLE;
	trxIsTransmitting = false;
	hrc.isWaking = WAKING_MODE_NONE;
	hrc.tickCount = 0;

	interruptsEnableC6000Interrupts();
}

// R127-FIX3 (п.3): ретранслятор зараз активний і ми синхронізовані з його таймслотами -- передача даних може почати так само, як голосовий PTT у
// hang time: зі стану RX_1 (case DMR_STATE_RX_1, «Opposite TS is currently active, start transmitting on the next one»), БЕЗ пробудження.
// HRC6000ForceDMRIdleForTx() у такий момент скидав стан у IDLE, і hrc6000Tick() починав повне пробудження (CSBK «Downlink Activate»,
// REPEATER_WAKE_1..3) навіть щойно після пакета BM -- квитанція запізнювалась (залізо, FileLevel=1). DMO, хотспот -- false (як було).
bool HRC6000RepeaterActiveForTx(void)
{
	return ((currentRadioDevice->trxDMRModeTx == DMR_MODE_RMO) && (settingsUsbMode != USB_MODE_HOTSPOT) &&
			((slotState == DMR_STATE_RX_1) || (slotState == DMR_STATE_RX_2)) &&
			((hrc.isWaking == WAKING_MODE_NONE) || (hrc.isWaking == WAKING_MODE_AWAKEN)) &&
			(hrc.timeCode >= 0) && (hrc.tsDisagreed == 0) && (hrc.tsAgreed > TS_STABLE_THRESHOLD));
}
#endif // ENABLE_DMR_DATA

void HRC6000ClearActiveDMRID(void)
{
	memset((uint8_t *)hrc.previousLCBuf, 0x00, LC_DATA_LENGTH);
	memset((uint8_t *)DMR_frame_buffer, 0x00, LC_DATA_LENGTH);
	hrc.receivedTgOrPcId 	= 0x00;
	hrc.receivedSrcId 		= 0x00;
}

void HRC6000ResyncTimeSlot(void)
{
	if (hrc.transmissionEnabled == false)
	{
		if (hrc.keepMonitorCapturedTSAfterTxing == false)
		{
			// If we are in RMO mode, without TS filtering, and currently receiving, toggles the active TS.
			if ((currentRadioDevice->trxDMRModeRx == DMR_MODE_RMO) && (dmrMonitorCapturedTS != -1) && (hrc.dmrMonitorCapturedTimeout > 0) &&
					((nonVolatileSettings.dmrCcTsFilter & DMR_TS_FILTER_PATTERN) == 0) &&
					((slotState == DMR_STATE_RX_1) || (slotState == DMR_STATE_RX_2)))
			{
				hrc.skipOneTS = true;
				hrc.keepMonitorCapturedTSAfterTxing = false;
				return;
			}

			hrc.tickCount = 0;
			hrc.tsAgreed = 0;
			hrc.tsDisagreed = 0;
			hrc.hasEncodedAudio = false;
			hrc.receivedFramesCount = -1;
			hrc.insertSilenceFrame = false;
			hrc.tsLockedTS = -1;
			hrc.qsoDataSeqCount = 0;
			hrc.hasAudioData = false;
			hrc.qsoDataTimeout = 0;
			dmrMonitorCapturedTS = -1;
			hrc.dmrMonitorCapturedTimeout = hrc6000GetTSTimeoutValue();
			hrc.skipOneTS = false;
			HRC6000ClearActiveDMRID();
		}

		hrc.keepMonitorCapturedTSAfterTxing = false;
	}
}

uint32_t HRC6000GetReceivedTgOrPcId(void)
{
	return hrc.receivedTgOrPcId;
}

uint32_t HRC6000GetReceivedSrcId(void)
{
	return hrc.receivedSrcId;
}

void HRC6000ClearTimecodeSynchronisation(void)
{
	hrc.timeCode = -1;
}

void HRC6000ClearColorCodeSynchronisation(void)
{
	if (hrc.transmissionEnabled == false)
	{
		hrc.ccHold = ((nonVolatileSettings.dmrCcTsFilter & DMR_CC_FILTER_PATTERN) != 0);
		hrc.lastRxColorCode = 0xFF;
		hrc.lastRxColorCodeCount = 0;
		hrc.ccHoldTimer = 0;
	}
}

void HRC6000SetTalkerAlias(const char *text)
{
	snprintf(hrc.talkAliasText, sizeof(hrc.talkAliasText), "%s", text);
}

void HRC6000SetTalkerAliasLocation(uint32_t Lat, uint32_t Lon)
{
	double longDouble = latLonFixed32ToDouble(Lon);
	int32_t intLong = (33554432 * longDouble) / 360;
	double latDouble = latLonFixed32ToDouble(Lat);
	int32_t intLat = (16777216 * latDouble) / 180;

	hrc.talkAliasLocation[0] = (intLong >> 24) & 0x01;
	hrc.talkAliasLocation[1] = (intLong >> 16) & 0xFF;
	hrc.talkAliasLocation[2] = (intLong >> 8) & 0xFF;
	hrc.talkAliasLocation[3] = (intLong ) & 0xFF;


	hrc.talkAliasLocation[4] = (intLat >> 16) & 0xFF;
	hrc.talkAliasLocation[5] = (intLat >> 8) & 0xFF;
	hrc.talkAliasLocation[6] = (intLat >> 0) & 0xFF;
}

#if defined(DMR_POS)
/* R128-TAPOS: те саме кодування LC 0x08, що й у HRC6000SetTalkerAliasLocation(), але з мікроградусів (позиція з налаштувань APRS).
 * lcOut -- копія закодованого: за нею dmr_ta_pos.c відрізняє нову позицію від переданої. Викликати лише з UI-задачі. */
void HRC6000SetTalkerAliasLocationMicro(int32_t latU, int32_t lonU, uint8_t lcOut[DMR_TA_POS_LC_LEN])
{
	double longDouble = ((double)lonU) / 1000000.0;
	int32_t intLong = (33554432 * longDouble) / 360;
	double latDouble = ((double)latU) / 1000000.0;
	int32_t intLat = (16777216 * latDouble) / 180;

	hrc.talkAliasLocation[0] = (intLong >> 24) & 0x01;
	hrc.talkAliasLocation[1] = (intLong >> 16) & 0xFF;
	hrc.talkAliasLocation[2] = (intLong >> 8) & 0xFF;
	hrc.talkAliasLocation[3] = (intLong ) & 0xFF;

	hrc.talkAliasLocation[4] = (intLat >> 16) & 0xFF;
	hrc.talkAliasLocation[5] = (intLat >> 8) & 0xFF;
	hrc.talkAliasLocation[6] = (intLat >> 0) & 0xFF;
	memcpy(lcOut, hrc.talkAliasLocation, DMR_TA_POS_LC_LEN);
}

void HRC6000TaPosArm(bool arm)
{
	s_taPosArmed = arm;
}

bool HRC6000TaPosTakeOnAir(void)
{
	bool r = s_taGpsOnAir;

	if (r)
	{
		s_taGpsOnAir = false;
	}
	return r;
}
#endif

bool HRC6000IRQHandlerIsRunning(void)
{
	return hrc.inIRQHandler;
}

bool HRC6000HasGotSync(void)
{
	return (hrc.timeCode != -1);
}

void HRC6000SetMicGainFM(uint8_t gain)
{
	SPI0WritePageRegByte(0x04, 0xE4, 0x20 + (gain));
}

void HRC6000SetFMTx(void)
{
	SPI0WritePageRegByte(0x04, 0x10, 0x80);											//Switch to FM Mode
//	SPI0WritePageRegByte(0x04, 0xE2, 0x00);											//configure ADC and DAc
	SPI0WritePageRegByte(0x04, 0xE0, 0xC9);											//CPU Controls Codec, Line in 1,LineOut2, I2S Slave Mode
	SPI0WritePageRegByte(0x04, 0xE4, 0x20 + (nonVolatileSettings.micGainFM));       //Mic Gain
	SPI0WritePageRegByte(0x04, 0xC2, 0x00);											//Mic AGC Off
	SPI0WritePageRegByte(0x04, 0xE5, 0x1A);											//Unknown (Default value = 0A)
	SPI0WritePageRegByte(0x04, 0x25, 0x0E);											//Undocumented Register
	SPI0WritePageRegByte(0x04, 0x26, 0xFE);											//Undocumented register Turns off FM receive
	SPI0WritePageRegByte(0x04, 0x83, 0xFF);											//Clear aLL Interrupts
	SPI0WritePageRegByte(0x04, 0x87, 0x00);											//Clear Int Masks
	SPI0WritePageRegByte(0x04, 0x45, analogIGain);									//Set MOD2 Level (from cal table)
	SPI0WritePageRegByte(0x04, 0x46, analogQGain);									//Set MOD1 Level (from cal table)
	SPI0WritePageRegByte(0x04, 0x48, 0x00);											//Two Point Mod Bias =0
	SPI0WritePageRegByte(0x04, 0x04, Mod2Offset);									//Set MOD 2 Offset (Cal Value)
	SPI0WritePageRegByte(0x04, 0x49, 0xFF);											//set mod limit registers to max
	SPI0WritePageRegByte(0x04, 0x4A, 0xFF);

	uint8_t deviation;
	uint8_t CTCdeviation;
	uint8_t DCSdeviation;

	if(trxGetFrequency() > 30000000)
	{
		if(trxGetBandwidthIs25kHz())
		{
			deviation = 0x24;                                                           //FM Deviation Coefficients for UHF 25KHz Channel Spacing
			CTCdeviation = 0x09;
			DCSdeviation = 0x02;
		}
		else
		{
			deviation = 0x12;															//FM Deviation Coefficients for UHF 12.5KHz Channel Spacing
			CTCdeviation = 0x06;
			DCSdeviation = 0x01;
		}
	}
	else
	{
		if(trxGetBandwidthIs25kHz())
		{
			deviation = 0x73;                                                           //FM Deviation Coefficients for VHF 25KHz Channel Spacing (Warning 0x68 seems to be the maximum before distortion)
			CTCdeviation = 0x18;
			DCSdeviation = 0x06;
		}
		else
		{
			deviation = 0x37;															//FM Deviation Coefficients for VHF 12.5KHz Channel Spacing
			CTCdeviation = 0x10;
			DCSdeviation = 0x04;
		}
	}

	SPI0WritePageRegByte(0x04, 0x35, deviation);									    //FM Deviation Coefficient

	if(sendingDCS)
	{
		SPI0WritePageRegByte(0x04, 0xA0, DCSdeviation);									//set the DCS deviation level
	}
	else
	{
		SPI0WritePageRegByte(0x04, 0xA0, CTCdeviation);									//Set CTCSS Deviation level
	}
	SPI0WritePageRegByte(0x04, 0x3F, 0x04);											//Set FM Limiting Modulation Factor
	SPI0WritePageRegByte(0x04, 0x34, 0x3C);											//Compressor off, Pre-Emph on 3KHz Audio Filter
	SPI0WritePageRegByte(0x04, 0x3E, 0x08);											//Rx FM Deviation Coefficient
	SPI0WritePageRegByte(0x01, 0x50, 0x00);											//Aux Register 0x50 Undocumented
	SPI0WritePageRegByte(0x01, 0x51, 0x00);											//Aux Register 0x51 Undocumented
	SPI0WritePageRegByte(0x04, 0x60, 0x80);											//Set Tx to Analogue Voice Sending mode
}

void HRC6000SetFMRx(void)
{
	SPI0WritePageRegByte(0x04, 0x60, 0x00);							//FM Voice Tx Mode Off
	SPI0WritePageRegByte(0x04, 0xE0, 0x89);							//Turn off Microphone input
	SPI0WritePageRegByte(0x04, 0x10, 0x80);							//Mod Mode FM
	SPI0WritePageRegByte(0x04, 0x34, 0x3C);							//Compressor off, de-Emph on 3KHz Audio Filter
	SPI0WritePageRegByte(0x04, 0x81, 0x19);							//Interrupt Masks (for DMR?)
	SPI0WritePageRegByte(0x04, 0x85, 0x00);							//Interrupt Masks )For DMR?)
	SPI0WritePageRegByte(0x04, 0x26, 0xFD);							//Undocumented register Turns on FM receive
}

//restore all important registers that may have been changed by FM mode
void HRC6000SetDMR(void)
{
	if(trxGetFrequency() > 30000000)
	{
		SPI0WritePageRegByte(0x04, 0x01, 0xF0);										//set 2 point Mod, receive mode IF, non inverted (for UHF)
	}
	else
	{
		SPI0WritePageRegByte(0x04, 0x01, 0xF0);                                     //set 2 point Mod, receive mode IF, inverted (for VHF)
	}

	SPI0WritePageRegByte(0x04, 0x45, digitalIGain);									//Set MOD2 Level (from cal table)
	SPI0WritePageRegByte(0x04, 0x46, digitalQGain);									//Set MOD1 Level (from cal table)
	SPI0WritePageRegByte(0x04, 0x10, 0x6E);											//Set mode to DMR,Tier2,Timeslot Mode, Layer 2, Repeater, Aligned, Slot1
	SPI0WritePageRegByte(0x04, 0xE0, 0xC9);   										//CODEC under MCU Control, LineOut2 Enabled, Mic_p Enabled,  I2S Slave Mode
	SPI0WritePageRegByte(0x04, 0xE4, 0x20 + (nonVolatileSettings.micGainDMR));		//Mic Gain
	SPI0WritePageRegByte(0x04, 0x26, 0xFD);											//Undocumented register believed to control IF ADC
}

void HRC6000SetTxCTCSS(uint8_t index)
{
	if(index > 0)
	{
		SPI0WritePageRegByte(0x04, 0xA1, 0x88);					//Enable CTCSS Mode
		SPI0WritePageRegByte(0x04, 0xA8, index);				//set the CTCSS Tone
		sendingDCS = false;
	}
	else
	{
		SPI0WritePageRegByte(0x04, 0xA1, 0x80);					//Disable CTCSS and DCS Mode
		sendingDCS = false;
	}
}

void HRC6000SetTxDCS(uint16_t code, bool inverted)
{
	if(code > 0)
	{
		SPI0WritePageRegByte(0x04, 0xA1, 0x84);					//Enable DCS Mode
		if(inverted)
		{
			SPI0WritePageRegByte(0x04, 0xA2, 0x00);				    //set the DCS Signalling Polarity
		}
		else
		{
			SPI0WritePageRegByte(0x04, 0xA2, 0x08);
		}
		SPI0WritePageRegByte(0x04, 0xAB, code & 0xFF);			//low 8 bits of Octal Code
		SPI0WritePageRegByte(0x04, 0xAC, (code>>8) & 0x01);		//High bit of Octal Code
		sendingDCS = true;
	}
	else
	{
		SPI0WritePageRegByte(0x04, 0xA1, 0x80);					//Disable CTCSS and DCS Mode
		sendingDCS = false;
	}
}

void HRC6000SetRxDCS(uint16_t code, bool inverted)
{
	if(code > 0)
	{
		SPI0WritePageRegByte(0x04, 0xA1, 0x84);					//Enable DCS Mode
		if(inverted)
		{
			SPI0WritePageRegByte(0x04, 0xA2, 0x04);				    //set the DCS Signalling Polarity
		}
		else
		{
			SPI0WritePageRegByte(0x04, 0xA2, 0x00);
		}
		SPI0WritePageRegByte(0x04, 0xD4, code & 0xFF);			                //low 8 bits of Octal Code to receive
		SPI0WritePageRegByte(0x04, 0xD3, ((code>>4) & 0x10) + 0x03);		    //High bit of Octal Code to receive  plus sampling depth high nibble
		SPI0WritePageRegByte(0x04, 0xD2, 0x20);						            //Sampling Depth Low byte to Set Sampling Depth to 800 (100ms at 8KHz)
	}
	else
	{
		SPI0WritePageRegByte(0x04, 0xA1, 0x80);					//Disable CTCSS and DCS Mode
	}
}

void HRC6000SetRxCTCSS(uint8_t index)
{
	SPI0WritePageRegByte(0x04, 0xA1, 0x88);					    //Enable CTCSS Mode
	SPI0WritePageRegByte(0x04, 0xA7, 0x10);						//Set Detection Threshold (was 0x10)
	SPI0WritePageRegByte(0x04, 0xD3, 0x07);						//Set Sampling Depth to 2000 (250ms at 8KHz)
	SPI0WritePageRegByte(0x04, 0xD2, 0xD0);						//
	SPI0WritePageRegByte(0x04, 0xD4, index);					//Set the tone index to decode
}

bool HRC6000CheckCSS(void)
{
	uint8_t res;

	SPI0ReadPageRegByte(0x04,0x93, &res);

	return (res & 0x01); //register 0x92 bit 0 has the CTCSS or DCS detected flag
}

void HRC6000SetLineOut(bool isOn)
{
	SPI0ClearPageRegByteWithMask(0x04, 0xE2, 0xFD, isOn ? 0x02 : 0x00);				//Enable or disable the DAC output to Line out
}

void HRC6000SetMic(bool isOn)
{
	SPI0ClearPageRegByteWithMask(0x04, 0xE0, 0xBF, isOn ? 0x40 : 0x00);				//Enable or disable the Mic Input to Line in 1
}

void HRC6000SetFmAudio(bool isOn)
{
	if(isOn)
	{
		SPI0WritePageRegByte(0x04, 0x36, 0x02);					// Enable the FM audio FeedThrough
		SPI0WritePageRegByte(0x04, 0x10, 0x80);					//Set HRC6000 rx mode to FM
	}
	else
	{
		SPI0WritePageRegByte(0x04, 0x36, 0x00);					// Disable the FM audio FeedThrough
		SPI0WritePageRegByte(0x04, 0x10, 0x6E);					//Set HRC6000 rx mode to DMR
	}
}

void HRC6000MuteFmAudio(bool isMute)
{
	if(isMute)
	{
		SPI0WritePageRegByte(0x04, 0x36, 0x00);					// Disable the FM audio FeedThrough
	}
	else
	{
		SPI0WritePageRegByte(0x04, 0x36, 0x02);					// Enable the FM audio FeedThrough
	}
}

#if defined(PLATFORM_MD9600) || defined(PLATFORM_MDUV380) || defined(PLATFORM_MD380) || defined(PLATFORM_RT84_DM1701)
void HRC6000GetTone1Config(HRC6000_Tone1Config_t *cfg)
{
	memcpy(cfg, &savedTone1Config, sizeof(HRC6000_Tone1Config_t));
}

void HRC6000SetTone1Config(HRC6000_Tone1Config_t *cfg)
{
	memcpy(&savedTone1Config, cfg, sizeof(HRC6000_Tone1Config_t));
}
#endif

void HRC6000SetDTMF(uint8_t code)
{
	uint8_t deviation;

	SPI0ReadPageRegByte(0x04, 0xA1, &savedTone1Config.Mode);	//save the current tone mode
	SPI0WritePageRegByte(0x04, 0xA1, 0x82);						//Enable DTMF Mode
	SPI0ReadPageRegByte(0x04, 0xA0, &savedTone1Config.Dev);		//save the current tone deviation
	SPI0ReadPageRegByte(0x04, 0xD1, &savedTone1Config.D1);		//save the current Register D1. (undocumented high order bits are important)

	if(trxGetFrequency() > 30000000)
	{
		if(trxGetBandwidthIs25kHz())
		{
			deviation = 0x24;														//DTMF Deviation Coefficient for UHF 25KHz Channel Spacing
		}
		else
		{
			deviation = 0x12;														//DTMF Deviation Coefficient for UHF 12.5KHz Channel Spacing
		}
	}
	else
	{
		if(trxGetBandwidthIs25kHz())
		{
			deviation = 0x75;														//DTMF Deviation Coefficient for VHF 25KHz Channel Spacing
		}
		else
		{
			deviation = 0x3A;														//DTMF Deviation Coefficient for VHF 12.5KHz Channel Spacing
		}
	}

	SPI0WritePageRegByte(0x04, 0xA0, deviation);				//set the DTMF deviation
	SPI0WritePageRegByte(0x04, 0xA4, 0xFA);				        //set the tone time to FA (this seems to set the tone to be continuous) ( Normally 2ms increments)
	SPI0WritePageRegByte(0x04, 0xA3, 0x19);				        //set the tone gap  (2ms increments)
	SPI0WritePageRegByte(0x04, 0xD1, 0x01);				        //set the number of codes to one
	SPI0WritePageRegByte(0x04, 0xAF, (code << 4));		        //set the code to be sent
	SPI0WritePageRegByte(0x04, 0x60, 0x00);		                //Set Analogue Voice Sending mode Off
	SPI0WritePageRegByte(0x04, 0x60, 0x80);	                    //Set Analogue Voice Sending mode on again to send code
}

void HRC6000DTMFoff(bool enableMic)
{
	HRC6000SetMic(enableMic);									//turn on or mute the mic as required.

	SPI0WritePageRegByte(0x04, 0xA0, savedTone1Config.Dev);		//restore the previous tone deviation
	SPI0WritePageRegByte(0x04, 0xA1, savedTone1Config.Mode);	//restore the previous tone Mode
	SPI0WritePageRegByte(0x04, 0xD1, savedTone1Config.D1);		//restore the previous D1 Contents. (undocumented but seem to be important)
	SPI0WritePageRegByteExtended(0x01, 0x11B, 0x05);			//restore the DTMF 697 Hz tone in case it has been changed by SetTone
	SPI0WritePageRegByteExtended(0x01, 0x11A, 0x93);			//
	SPI0WritePageRegByteExtended(0x01, 0x123, 0x09);			//restore the DTMF 1209 Hz tone in case it has been changed by SetTone
	SPI0WritePageRegByteExtended(0x01, 0x122, 0xAC);			//
}

void HRC6000SendTone(int tonefreq)
{
	uint32_t tval;

	tval = (tonefreq * 65536) / 32000;												//calculate the value required to generate this tone

	SPI0WritePageRegByteExtended(0x01, 0x11B, (tval >> 8) & 0xFF);				//re-configure the DTMF 697 Hz tone to be this frequency
	SPI0WritePageRegByteExtended(0x01, 0x11A, tval & 0xFF);						//

	SPI0WritePageRegByteExtended(0x01, 0x123, (tval >> 8) & 0xFF);				//re-configure DTMF 1209 Hz tone to be this frequency
	SPI0WritePageRegByteExtended(0x01, 0x122, tval & 0xFF);						//

	HRC6000SetDTMF(1);                                                          //send DTMF key 1 to send these 2 tones.
}

void HRC6000InitDTMF(void)
{
	SPI0WritePageRegByteExtended(0x01, 0x11B, 0x05);				//configure 697 Hz tone
	SPI0WritePageRegByteExtended(0x01, 0x11A, 0x93);				//
	SPI0WritePageRegByteExtended(0x01, 0x11D, 0x06);				//configure 770 Hz tone
	SPI0WritePageRegByteExtended(0x01, 0x11C, 0x29);				//
	SPI0WritePageRegByteExtended(0x01, 0x11F, 0x06);				//configure 852 Hz tone
	SPI0WritePageRegByteExtended(0x01, 0x11E, 0xD1);				//
	SPI0WritePageRegByteExtended(0x01, 0x121, 0x07);				//configure 941 Hz tone
	SPI0WritePageRegByteExtended(0x01, 0x120, 0x87);				//

	SPI0WritePageRegByteExtended(0x01, 0x123, 0x09);				//configure 1209 Hz tone
	SPI0WritePageRegByteExtended(0x01, 0x122, 0xAC);				//
	SPI0WritePageRegByteExtended(0x01, 0x125, 0x0A);				//configure 1336 Hz tone
	SPI0WritePageRegByteExtended(0x01, 0x124, 0xB0);				//
	SPI0WritePageRegByteExtended(0x01, 0x127, 0x0B);				//configure 1447 Hz tone
	SPI0WritePageRegByteExtended(0x01, 0x126, 0xD1);				//
	SPI0WritePageRegByteExtended(0x01, 0x129, 0x0D);				//configure 1633 Hz tone
	SPI0WritePageRegByteExtended(0x01, 0x128, 0x10);				//
}

void HRC6000SetDmrRxGain(int8_t gain)
{
	HRC6000SetLineOut((gain < -31) ? false : true);

	gain = CLAMP(gain, -31, 31);
	uint8_t val = (0x80 + ((gain > 0) * 0x40)) | (gain & 0x1F);
	SPI0WritePageRegByte(0x04, 0x37, val);
}

void HRC6000SetDmrAGCGain(int8_t gain)
{

}


bool HRC6000CCIsHeld(void)
{
	return hrc.ccHold;
}
