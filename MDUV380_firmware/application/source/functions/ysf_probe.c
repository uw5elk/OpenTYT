/*
 * ysf_probe.c -- етап 0 YSF (ENABLE_YSF_PROBE): запис «FM-копії» HR-C6000 на ПК і тестова передача YSF DN.
 * Опис -- ysf_probe.h. Послідовності регістрів HR-C6000 (FM-копія, physical layer TX, масштаб девіації, вибір
 * половини RAM) -- з опису RadioFoundry, docs/spec/modem-hrc6000.md 10.3/10.6 (MIT,
 * Copyright (c) 2026 The RadioFoundry Authors). Radio ID з UID процесора -- їхній алгоритм ysf.md 6.3.
 *
 * Хто що робить:
 *  - переривання HR-C6000 (PORTC_IRQHandler): ysfProbeIsr*() -- половини копії в кільце, слоти передачі, PA;
 *  - задача HR-C6000 (1 мс): ysfProbeTaskTick() -- старт/стоп, кадри для передачі, сторожі, відновлення DMR;
 *  - USB 'C' 0xB9: ysfProbeUsb() -- лише запити й вивантаження кільця, чип не чіпає.
 *
 * USB, запит ['C', 0xB9, sub, ...]:
 *   sub 0 -- стан;
 *   sub 1 -- запис прийому: [3..4] секунд (BE, 1..600);
 *   sub 2 -- забрати половини (до 3 за раз): записи [seq u16 LE][512 Б відліків, 16 біт big endian];
 *   sub 3 -- стоп (відновити DMR);
 *   sub 4 -- тестова передача: [3] секунд 1..30, [4] DG-ID 0..99, [5..6] девіація Гц (BE, 0 -> 2700),
 *            [7] прапорці (біт0 -- без PA і без AT1846S TX, «суха» перевірка слотів), [8..17] позивний (10 байт).
 * Відповідь: 64 байти заголовка (див. hdrFill()), для sub 2 -- далі записи.
 */
#include "functions/ysf_probe.h"

#if defined(ENABLE_YSF_PROBE)

#include "main.h"
#include "functions/ysf_frame.h"
#include "functions/trx.h"
#include "functions/sound.h"
#include "functions/rxPowerSaving.h"
#include "functions/ticks.h"
#include "hardware/HR-C6000.h"
#include "hardware/AT1846S.h"
#include "hardware/radioHardwareInterface.h"
#include "interfaces/dac.h"
#include "interfaces/interrupts.h"
#include "io/LEDs.h"
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

#if !defined(ENABLE_RODATA_AFTER_CODEC_LD)
/* Makefile ставить ENABLE_RODATA_AFTER_CODEC_LD разом із лінкер-скриптом, де є секція .sfr_test_text */
#error "ENABLE_YSF_PROBE requires ENABLE_RODATA_AFTER_CODEC=1"
#endif

#define YSF_FAR  __attribute__((section(".sfr_test_text")))

/* HR-C6000, page 4 */
#define R_MODE      0x10
#define R_ACCESS0   0x20
#define R_ACCESS1   0x21
#define R_CODEC     0x22
#define R_FM_FILT   0x34
#define R_FM_AUDIO  0x36
#define R_L2_CTL    0x40
#define R_SLOT_CTL  0x41
#define R_MOD2      0x45
#define R_MOD1      0x46
#define R_FM_TX     0x60
#define R_INT_MASK  0x81
#define R_INT_FLAGS 0x82
#define R_INT_CLEAR 0x83

#define PAGE_DATA   0x02
#define PAGE_SYS    0x04

#define COPY_RAM        0x030u      /* page 2: дві половини по 256 відліків, 16 біт big endian, 8 кГц */
#define HALF_BYTES      512u
#define TX_HALF0        0x00
#define TX_HALF1        0x24
#define TX_HALF_BYTES   36u         /* 144 символи = 30 мс */
#define IDLE_BYTE       0x77u       /* +3 -3 +3 -3 */

#define RING_HALVES     7u          /* 7 x 512 = 3584 Б у audioAndHotspotDataBuffer (3840 Б, CCM) */
#define TXRING_BYTES    480u        /* 4 кадри */

#define CAL_DEV_HZ      1944u
#define C4FM_SCALE      946u

#define RX_SECS_MAX     600u
#define TX_SECS_MAX     30u
#define WATCH_MS        250u

enum { ST_IDLE = 0, ST_RX, ST_TX, ST_TX_DONE };
enum { REQ_NONE = 0, REQ_RX, REQ_TX, REQ_STOP };
enum { PH_START = 0, PH_RUN, PH_LAST, PH_TAIL, PH_DONE };
enum { WHY_NONE = 0, WHY_TIME, WHY_USER, WHY_PTT, WHY_CHANNEL, WHY_WATCHDOG, WHY_TX_END };
enum { RES_OK = 0, RES_BUSY, RES_NOT_DMR, RES_NOT_SIMPLEX, RES_TRANSMITTING, RES_ARGS, RES_NOT_IDLE, RES_NO_CALL };

typedef struct
{
	volatile uint8_t state;
	volatile uint8_t req;
	volatile uint8_t why;
	uint8_t dry;
	uint8_t dgid;
	uint8_t s34, s81, sMod2, sMod1, txMod2, txMod1;
	uint8_t ramHalf;
	uint8_t lastAny;
	uint8_t pa;
	volatile uint8_t phase;
	uint8_t tail;
	uint16_t secs;
	uint16_t devHz;
	uint16_t lastWord[2];
	int8_t savedEco;
	char call[YSF_CALLSIGN_LEN];
	char rid[5];
	uint32_t freqRx;
	uint32_t startMs;
	uint32_t lastDurMs;          /* скільки тривав останній запуск (показуємо в стані «чекає») */
	volatile uint32_t lastEventMs;
	/* прийом */
	volatile uint16_t rhead, rtail;
	uint16_t seq[RING_HALVES];
	volatile uint32_t halves, overruns, halfFixes, restarts;
	volatile uint32_t isrCycMax, isrCycSum, isrCycN;
	/* передача */
	volatile uint32_t txN, txSlots, txUnderruns;
	volatile uint32_t prodBytes, consBytes;
	uint16_t framesTotal, framesMade;
	volatile uint8_t prodDone;
} ysfProbe_t;

static ysfProbe_t s;

static inline uint8_t *ringBase(void)
{
	return (uint8_t *)(void *)&audioAndHotspotDataBuffer;
}

_Static_assert(sizeof(audioAndHotspotDataBuffer) >= (RING_HALVES * HALF_BYTES), "ysf probe ring does not fit");

/* ---------- Швидкий програмний SPI до HR-C6000 (PE2 CS, PE3 CLK, PE4 MOSI, PE5 MISO) ----------
 * Та сама послідовність, що в SPI0Write/SPI0Read (MOSI, CLK низ, читання MISO, CLK верх), але прямими записами в
 * BSRR: ~2,5 МГц замість ~1 МГц через HAL. Кличеться з переривання HR-C6000 або з задачі з вимкненими
 * перериваннями HR-C6000 (задачні SPI0* -- у критичних секціях, що маскують EXTI з пріоритетом 5). */
#define SPI_DELAY() do { __NOP(); __NOP(); __NOP(); __NOP(); __NOP(); __NOP(); __NOP(); __NOP(); } while (0)

static YSF_FAR uint8_t spiByte(uint8_t out)
{
	uint8_t in = 0;

	for (int i = 0; i < 8; i++)
	{
		GPIOE->BSRR = (out & 0x80u) ? DMR_SPI_MOSI_Pin : ((uint32_t)DMR_SPI_MOSI_Pin << 16);
		GPIOE->BSRR = (uint32_t)DMR_SPI_CLK_Pin << 16;
		SPI_DELAY();
		out <<= 1;
		in = (uint8_t)((in << 1) | ((GPIOE->IDR & DMR_SPI_MISO_Pin) ? 1u : 0u));
		GPIOE->BSRR = DMR_SPI_CLK_Pin;
		SPI_DELAY();
	}
	return in;
}

static inline void csLow(void)
{
	GPIOE->BSRR = (uint32_t)DMR_SPI_CS_Pin << 16;
}

static inline void csHigh(void)
{
	GPIOE->BSRR = DMR_SPI_CS_Pin;
}

/* З задачі -- у критичній секції, як SPI0*(): інакше інша задача з SPI0* могла б перервати обмін посеред байта.
 * У перериванні HR-C6000 (EXTI, пріоритет 5) задачні обміни вже замасковані -- секція не потрібна. */
static inline uint32_t spiEnter(void)
{
	if (__get_IPSR() == 0u)
	{
		taskENTER_CRITICAL();
		return 1u;
	}
	return 0u;
}

static inline void spiLeave(uint32_t t)
{
	if (t)
	{
		taskEXIT_CRITICAL();
	}
}

static YSF_FAR void wr(uint8_t page, uint8_t reg, uint8_t val)
{
	uint32_t t = spiEnter();
	csLow();
	spiByte(page);
	spiByte(reg);
	spiByte(val);
	csHigh();
	spiLeave(t);
}

static YSF_FAR uint8_t rd(uint8_t page, uint8_t reg)
{
	uint32_t t = spiEnter();
	csLow();
	spiByte((uint8_t)(0x80u | page));
	spiByte(reg);
	uint8_t v = spiByte(0xFF);
	csHigh();
	spiLeave(t);
	return v;
}

static YSF_FAR void wrBurst(uint8_t page, uint8_t reg, const uint8_t *data, uint16_t len)
{
	uint32_t t = spiEnter();
	csLow();
	spiByte(page);
	spiByte(reg);
	for (uint16_t i = 0; i < len; i++)
	{
		spiByte(data[i]);
	}
	csHigh();
	spiLeave(t);
}

/* Лише з переривання (половини копії). */
static YSF_FAR void rdRam(uint8_t page, uint16_t addr, uint8_t *buf, uint16_t len)
{
	csLow();
	spiByte((uint8_t)(0x80u | 0x40u | page));
	spiByte((uint8_t)(addr & 0xFFu));
	spiByte((uint8_t)((addr >> 8) & 7u));
	for (uint16_t i = 0; i < len; i++)
	{
		buf[i] = spiByte(0xFF);
	}
	csHigh();
}

/* ---------- Спільне ---------- */

static inline uint32_t nowMs(void)
{
	return ticksGetMillis();
}

static YSF_FAR void cycStart(void)
{
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

/* Radio ID: 5 символів 0-9/A-Z з 96-бітного UID процесора (RadioFoundry ysf.md 6.3). */
static YSF_FAR uint32_t ridMix(uint32_t h, uint32_t w)
{
	h ^= w;
	h *= 0x85EBCA6Bu;
	h ^= h >> 13;
	h *= 0xC2B2AE35u;
	h ^= h >> 16;
	return h;
}

static YSF_FAR void ridMake(char out[5])
{
	const uint32_t *uid = (const uint32_t *)UID_BASE;
	uint32_t h = 0x9E3779B9u;

	h = ridMix(h, uid[0]);
	h = ridMix(h, uid[1]);
	h = ridMix(h, uid[2]);
	h = ridMix(h, 3u);
	h %= 60466176u;   /* 36^5 */
	for (int i = 4; i >= 0; i--)
	{
		uint32_t d = h % 36u;
		out[i] = (char)((d < 10u) ? ('0' + d) : ('A' + d - 10u));
		h /= 36u;
	}
}

static YSF_FAR uint8_t scaleMod(uint8_t cal, uint32_t targetHz)
{
	uint32_t v = ((uint32_t)cal * targetHz + CAL_DEV_HZ / 2u) / CAL_DEV_HZ;
	return (uint8_t)((v < 1u) ? 1u : ((v > 255u) ? 255u : v));
}

/* ---------- Прийом: FM-копія ---------- */

static YSF_FAR void copyOn(void)
{
	wr(PAGE_SYS, R_SLOT_CTL, 0x00);
	wr(PAGE_SYS, R_L2_CTL, 0xC3);         /* пасивна синхронізація: своя (0xE3) псує відліки копії */
	wr(PAGE_SYS, R_FM_AUDIO, 0x00);       /* нічого з приймача на лінійний вихід */
	wr(PAGE_SYS, R_FM_TX, 0x00);
	wr(PAGE_SYS, R_FM_FILT, 0x00);        /* усі фільтри прийому вимкнено */
	wr(PAGE_SYS, R_MODE, 0x80);           /* FM */
	wr(PAGE_SYS, R_INT_MASK, (uint8_t)(s.s81 | 0x02u));   /* + переривання «половина RAM прийому повна» */
	wr(PAGE_SYS, R_INT_CLEAR, 0xFF);
	s.lastAny = 0;
}

/* Половина RAM повна (0x82 біт 1). Яка -- та, чий останній відлік змінився; якщо обидві чи жодна -- інша, ніж минулого разу. */
static YSF_FAR void takeHalf(void)
{
	uint32_t c0 = DWT->CYCCNT;
	uint16_t last[2];

	for (int i = 0; i < 2; i++)
	{
		uint8_t b[2];
		rdRam(PAGE_DATA, (uint16_t)(COPY_RAM + i * HALF_BYTES + HALF_BYTES - 2u), b, 2);
		last[i] = (uint16_t)((b[0] << 8) | b[1]);
	}
	uint8_t h = s.ramHalf;
	if (s.lastAny && (((last[0] != s.lastWord[0]) ? 1 : 0) != ((last[1] != s.lastWord[1]) ? 1 : 0)))
	{
		uint8_t seen = (last[1] != s.lastWord[1]) ? 1u : 0u;
		if (seen != h)
		{
			s.halfFixes++;
			h = seen;
		}
	}
	bool first = (s.lastAny == 0);
	s.lastWord[0] = last[0];
	s.lastWord[1] = last[1];
	s.lastAny = 1;
	s.ramHalf = (uint8_t)(h ^ 1u);
	s.lastEventMs = nowMs();
	if (first)
	{
		return;
	}

	uint16_t hd = s.rhead;
	if ((uint16_t)(hd - s.rtail) >= RING_HALVES)
	{
		s.overruns++;
		return;
	}
	uint32_t slot = hd % RING_HALVES;
	rdRam(PAGE_DATA, (uint16_t)(COPY_RAM + h * HALF_BYTES), ringBase() + slot * HALF_BYTES, HALF_BYTES);
	s.seq[slot] = (uint16_t)s.halves;
	__DMB();
	s.rhead = (uint16_t)(hd + 1u);
	s.halves++;

	uint32_t c = DWT->CYCCNT - c0;
	if (c > s.isrCycMax)
	{
		s.isrCycMax = c;
	}
	s.isrCycSum += c;
	s.isrCycN++;
}

/* ---------- Передача ---------- */

/* У перериванні -- лише GPIO і ЦАП: AT1846S (I2C) перемикає задача до старту й після кінця передачі, щоб не
 * зіткнутися з читанням RSSI головного циклу на тій самій шині. */
static YSF_FAR void keyPa(void)
{
	dacOut(1, txDACDrivePower);
	HAL_GPIO_WritePin(PA_EN_1_GPIO_Port, PA_EN_1_Pin, GPIO_PIN_SET);
	if (currentRadioDevice->trxCurrentBand[TRX_TX_FREQ_BAND] == RADIO_BAND_VHF)
	{
		HAL_GPIO_WritePin(PA_SEL_SW_GPIO_Port, PA_SEL_SW_Pin, GPIO_PIN_RESET);
	}
	else
	{
		HAL_GPIO_WritePin(PA_SEL_SW_GPIO_Port, PA_SEL_SW_Pin, GPIO_PIN_SET);
	}
	HAL_GPIO_WritePin(PA_EN_2_GPIO_Port, PA_EN_2_Pin, GPIO_PIN_SET);
	LedWriteDirect(LED_RED, 1);
	s.pa = 1;
}

static YSF_FAR void unkeyPa(void)
{
	HAL_GPIO_WritePin(PA_EN_1_GPIO_Port, PA_EN_1_Pin, GPIO_PIN_RESET);
	HAL_GPIO_WritePin(PA_EN_2_GPIO_Port, PA_EN_2_Pin, GPIO_PIN_RESET);
	dacOut(1, 0);
	s.pa = 0;
	LedWriteDirect(LED_RED, 0);
}

/* Кінець передачі в перериванні: PA вимк., чип зупиняє свою синхронізацію; решту відновлює задача. */
static YSF_FAR void txStopIsr(uint8_t why)
{
	unkeyPa();
	wr(PAGE_SYS, R_SLOT_CTL, 0x00);
	wr(PAGE_SYS, R_L2_CTL, 0xC3);
	s.phase = PH_DONE;
	s.why = why;
	s.state = ST_TX_DONE;
}

static YSF_FAR void writeTxHalf(uint8_t addr, bool data)
{
	uint8_t half[TX_HALF_BYTES];

	memset(half, IDLE_BYTE, sizeof(half));
	if (data)
	{
		uint32_t avail = s.prodBytes - s.consBytes;
		uint32_t n = (avail > TX_HALF_BYTES) ? TX_HALF_BYTES : avail;
		const uint8_t *ring = ringBase();
		for (uint32_t i = 0; i < n; i++)
		{
			half[i] = ring[(s.consBytes + i) % TXRING_BYTES];
		}
		s.consBytes += n;
	}
	wrBurst(PAGE_DATA, addr, half, sizeof(half));
	s.txSlots++;
}

/* Почався слот n (своя синхронізація): готуємо слот n + 1 у половині, яку він читає (RadioFoundry 10.3). */
static YSF_FAR void txSlot(void)
{
	s.txN++;
	uint32_t slot = s.txN + 1u;
	uint8_t addr = ((slot & 1u) == 0u) ? TX_HALF0 : TX_HALF1;

	s.lastEventMs = nowMs();
	switch (s.phase)
	{
		case PH_TAIL:
			if (s.tail >= 1u)
			{
				txStopIsr(WHY_TX_END);
				return;
			}
			writeTxHalf(addr, false);
			s.tail++;
			break;
		case PH_LAST:
			writeTxHalf(addr, false);       /* один слот idle, поки в ефірі останній шматок */
			s.phase = PH_TAIL;
			s.tail = 0;
			break;
		case PH_START:
			if (s.txN == 1u)
			{
				writeTxHalf(addr, false);   /* слот 2 -- idle, PA вмикаємо на його початку, дані -- зі слота 3 */
				break;
			}
			/* fallthrough */
		default:
		{
			uint32_t avail = s.prodBytes - s.consBytes;
			if ((avail >= TX_HALF_BYTES) || (s.prodDone && (avail > 0u)))
			{
				writeTxHalf(addr, true);
				s.phase = (s.prodDone && (s.consBytes == s.prodBytes)) ? PH_LAST : PH_RUN;
			}
			else if (s.prodDone)
			{
				writeTxHalf(addr, false);
				s.phase = PH_TAIL;
				s.tail = 0;
			}
			else
			{
				writeTxHalf(addr, false);
				s.txUnderruns++;
			}
			break;
		}
	}
	wr(PAGE_SYS, R_SLOT_CTL, 0x80);   /* передати в наступному слоті */
	if ((s.pa == 0u) && (s.dry == 0u) && (s.txN >= 2u))
	{
		keyPa();
	}
}

/* ---------- Переривання ---------- */

YSF_FAR bool ysfProbeIsrSys(void)
{
	if ((s.state != ST_RX) && (s.state != ST_TX) && (s.state != ST_TX_DONE))
	{
		return false;
	}
	uint8_t flags = rd(PAGE_SYS, R_INT_FLAGS);
	if (flags != 0u)
	{
		wr(PAGE_SYS, R_INT_CLEAR, flags);
	}
	if ((s.state == ST_RX) && (flags & 0x02u))
	{
		takeHalf();
	}
	return true;
}

YSF_FAR bool ysfProbeIsrTimeslot(void)
{
	if ((s.state != ST_RX) && (s.state != ST_TX) && (s.state != ST_TX_DONE))
	{
		return false;
	}
	if ((s.state == ST_TX) && (s.phase != PH_DONE))
	{
		txSlot();
	}
	return true;
}

YSF_FAR bool ysfProbeIsrRfTx(void)
{
	if ((s.state != ST_RX) && (s.state != ST_TX) && (s.state != ST_TX_DONE))
	{
		return false;
	}
	if ((s.state == ST_TX) && (s.pa == 0u) && (s.dry == 0u) && (s.txN >= 2u) && (s.phase != PH_DONE))
	{
		keyPa();    /* повтор ключа, якщо в слоті не вдалося */
	}
	return true;
}

YSF_FAR bool ysfProbeIsrRfRx(void)
{
	return ((s.state == ST_RX) || (s.state == ST_TX) || (s.state == ST_TX_DONE));
}

/* ---------- Кадри для передачі (задача) ---------- */

static YSF_FAR void padCall(uint8_t *d, const char *src, int n)
{
	memset(d, ' ', YSF_CALLSIGN_LEN);
	for (int i = 0; (i < n) && (i < YSF_CALLSIGN_LEN) && src[i]; i++)
	{
		d[i] = (uint8_t)src[i];
	}
}

static YSF_FAR void destField(uint8_t d[10])
{
	memcpy(d, "*****", 5);
	memcpy(&d[5], s.rid, 5);
}

static YSF_FAR void makeFrame(uint16_t idx, uint8_t f[YSF_FRAME_BYTES])
{
	ysfFich_t fi;
	uint8_t csd1[20], csd2[20], dch[10];

	if (idx == 0u)
	{
		memset(f, IDLE_BYTE, YSF_FRAME_BYTES);     /* преамбула 100 мс */
		return;
	}
	memset(&fi, 0, sizeof(fi));
	fi.cs = 2;
	fi.cm = 1;
	fi.ft = 6;
	fi.dt = YSF_DT_VD2;
	fi.dgid = s.dgid;

	if ((idx == 1u) || (idx == (uint16_t)(s.framesTotal - 1u)))
	{
		fi.fi = (idx == 1u) ? YSF_FI_HEADER : YSF_FI_TERMINATOR;
		destField(csd1);
		padCall(&csd1[10], s.call, YSF_CALLSIGN_LEN);
		memset(csd2, ' ', sizeof(csd2));
		ysfWriteSyncFich(f, &fi);
		ysfWriteCsd(f, csd1, csd2);
		return;
	}

	uint8_t fn = (uint8_t)((idx - 2u) % 7u);
	fi.fi = YSF_FI_COMMS;
	fi.fn = fn;
	ysfWriteSyncFich(f, &fi);
	switch (fn)
	{
		case 0:
			destField(dch);
			break;
		case 1:
			padCall(dch, s.call, YSF_CALLSIGN_LEN);
			break;
		case 5:
			memset(dch, ' ', 5);
			memcpy(&dch[5], s.rid, 5);
			break;
		case 6:
		{
			static const uint8_t FN6[10] = { 0x01, 0x22, 0x61, 0x5F, 0x2B, 0x03, 0x11, 0x00, 0x00, 0x00 };
			memcpy(dch, FN6, 10);
			break;
		}
		default:
			memset(dch, ' ', 10);
			break;
	}
	ysfWriteDch(f, dch);
	for (int b = 0; b < 5; b++)
	{
		ysfWriteVch(f, b, ysfAmbeSilence49);
	}
}

static YSF_FAR void produce(void)
{
	uint8_t f[YSF_FRAME_BYTES];

	while ((s.framesMade < s.framesTotal) && ((s.prodBytes - s.consBytes) <= (TXRING_BYTES - YSF_FRAME_BYTES)))
	{
		makeFrame(s.framesMade, f);
		uint8_t *ring = ringBase();
		uint32_t p = s.prodBytes;
		for (uint32_t i = 0; i < YSF_FRAME_BYTES; i++)
		{
			ring[(p + i) % TXRING_BYTES] = f[i];
		}
		__DMB();
		s.prodBytes = p + YSF_FRAME_BYTES;
		s.framesMade++;
	}
	if (s.framesMade >= s.framesTotal)
	{
		s.prodDone = 1;
	}
}

/* ---------- Старт і стоп (задача HR-C6000) ---------- */

static YSF_FAR void chipQuiet(void)
{
	interruptsDisableC6000Interrupts();
	while (HRC6000IRQHandlerIsRunning())
	{
	}
}

static YSF_FAR void ecoOff(void)
{
	s.savedEco = (int8_t)rxPowerSavingGetLevel();
	if (s.savedEco != 0)
	{
		rxPowerSavingSetLevel(0);
	}
}

static YSF_FAR void ecoBack(void)
{
	if (s.savedEco != 0)
	{
		rxPowerSavingSetLevel(s.savedEco);
	}
}

static YSF_FAR uint8_t checkCommon(void)
{
	if (trxGetMode() != RADIO_MODE_DIGITAL)
	{
		return RES_NOT_DMR;
	}
	if (trxTransmissionEnabled || trxIsTransmitting)
	{
		return RES_TRANSMITTING;
	}
	return RES_OK;
}

static YSF_FAR void startRx(void)
{
	s.why = WHY_NONE;
	ecoOff();
	chipQuiet();
	s.s34 = rd(PAGE_SYS, R_FM_FILT);
	s.s81 = rd(PAGE_SYS, R_INT_MASK);
	s.rhead = s.rtail = 0;
	s.halves = s.overruns = s.halfFixes = s.restarts = 0;
	s.isrCycMax = s.isrCycSum = s.isrCycN = 0;
	s.freqRx = currentRadioDevice->currentRxFrequency;
	s.startMs = s.lastEventMs = nowMs();
	s.state = ST_RX;
	copyOn();
	interruptsEnableC6000Interrupts();
}

static YSF_FAR void restoreChip(bool fromRx)
{
	s.lastDurMs = nowMs() - s.startMs;
	chipQuiet();
	if (fromRx)
	{
		wr(PAGE_SYS, R_INT_MASK, s.s81);
		wr(PAGE_SYS, R_FM_FILT, s.s34);
	}
	else
	{
		wr(PAGE_SYS, R_MOD2, s.sMod2);
		wr(PAGE_SYS, R_MOD1, s.sMod1);
	}
	wr(PAGE_SYS, R_INT_CLEAR, 0xFF);
	s.state = ST_IDLE;
	if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
		if (!fromRx)
		{
			trxIsTransmitting = false;
			trxActivateRx(false);               /* частота прийому, LNA, калібрування HR-C6000 */
		}
		HRC6000InitDigital();                   /* регістри DMR, прийом, переривання увімк., кодек */
	}
	else
	{
		HRC6000SetFMRx();
		interruptsEnableC6000Interrupts();
	}
	ecoBack();
}

static YSF_FAR void startTx(void)
{
	s.why = WHY_NONE;
	ecoOff();
	ridMake(s.rid);
	s.prodBytes = s.consBytes = 0;
	s.framesMade = 0;
	s.framesTotal = (uint16_t)(2u + (uint32_t)s.secs * 10u + 1u);   /* преамбула, header, DN, terminator */
	s.prodDone = 0;
	s.txN = s.txSlots = s.txUnderruns = 0;
	s.tail = 0;
	s.pa = 0;
	s.phase = PH_START;
	produce();

	trxConfigurePA_DAC_ForFrequencyBand();               /* ЦАП потужності для потужності каналу */
	radioSetFrequency(currentRadioDevice->currentTxFrequency, true);
	if (s.dry == 0u)
	{
		/* AT1846S -- на передачу вже тут (PA ще вимкнений): у перериванні лише PA і ЦАП */
		HAL_GPIO_WritePin(R5_V_SW_GPIO_Port, R5_V_SW_Pin, GPIO_PIN_RESET);
		HAL_GPIO_WritePin(R5_U_SW_GPIO_Port, R5_U_SW_Pin, GPIO_PIN_RESET);
		radioWriteReg2byte(0x30, 0x60, 0xC6);
		trxIsTransmitting = true;
	}

	chipQuiet();
	s.sMod2 = rd(PAGE_SYS, R_MOD2);
	s.sMod1 = rd(PAGE_SYS, R_MOD1);
	uint32_t target = ((uint32_t)s.devHz * 1000u + C4FM_SCALE / 2u) / C4FM_SCALE;
	s.txMod2 = scaleMod(s.sMod2, target);
	s.txMod1 = scaleMod(s.sMod1, target);
	wr(PAGE_SYS, R_MOD2, s.txMod2);
	wr(PAGE_SYS, R_MOD1, s.txMod1);

	wr(PAGE_SYS, R_SLOT_CTL, 0x00);
	wr(PAGE_SYS, R_MODE, 0x66);           /* physical layer, передача */
	wr(PAGE_SYS, R_ACCESS0, 0x00);
	wr(PAGE_SYS, R_ACCESS1, 0x02);        /* без очікування вільного каналу */
	wr(PAGE_SYS, R_CODEC, 0x86);
	{
		uint8_t idle[TX_HALF_BYTES];
		memset(idle, IDLE_BYTE, sizeof(idle));
		wrBurst(PAGE_DATA, TX_HALF0, idle, sizeof(idle));
		wrBurst(PAGE_DATA, TX_HALF1, idle, sizeof(idle));
	}
	wr(PAGE_SYS, R_INT_CLEAR, 0xFF);
	s.freqRx = currentRadioDevice->currentRxFrequency;
	s.startMs = s.lastEventMs = nowMs();
	s.state = ST_TX;
	wr(PAGE_SYS, R_L2_CTL, 0xE3);         /* своя синхронізація: перше переривання слота -- до 30 мс */
	interruptsEnableC6000Interrupts();
}

static YSF_FAR void stopNow(uint8_t why)
{
	if (s.state == ST_RX)
	{
		s.why = why;
		restoreChip(true);
	}
	else if ((s.state == ST_TX) || (s.state == ST_TX_DONE))
	{
		chipQuiet();
		if (s.state == ST_TX)
		{
			txStopIsr(why);
		}
		restoreChip(false);
	}
}

YSF_FAR bool ysfProbeTaskTick(void)
{
	uint8_t req = s.req;

	if (req != REQ_NONE)
	{
		s.req = REQ_NONE;
		if (req == REQ_STOP)
		{
			stopNow(WHY_USER);
		}
		else if ((s.state == ST_IDLE) && (checkCommon() == RES_OK))
		{
			cycStart();
			if (req == REQ_RX)
			{
				startRx();
			}
			else
			{
				startTx();
			}
		}
	}

	switch (s.state)
	{
		case ST_RX:
		{
			uint32_t now = nowMs();
			if ((now - s.startMs) > ((uint32_t)s.secs * 1000u))
			{
				stopNow(WHY_TIME);
			}
			else if ((trxGetMode() != RADIO_MODE_DIGITAL) || (currentRadioDevice->currentRxFrequency != s.freqRx))
			{
				stopNow(WHY_CHANNEL);
			}
			else if ((now - s.lastEventMs) > WATCH_MS)
			{
				chipQuiet();      /* копія зупинилась: запустити знову (RadioFoundry: AIR_COPY_STALL_US) */
				copyOn();
				s.restarts++;
				s.lastEventMs = now;
				interruptsEnableC6000Interrupts();
			}
			break;
		}
		case ST_TX:
		{
			uint32_t now = nowMs();
			produce();
			if (((now - s.lastEventMs) > WATCH_MS) || ((now - s.startMs) > (((uint32_t)s.secs + 3u) * 1000u)))
			{
				stopNow(WHY_WATCHDOG);
			}
			else if ((trxGetMode() != RADIO_MODE_DIGITAL) || (currentRadioDevice->currentRxFrequency != s.freqRx))
			{
				stopNow(WHY_CHANNEL);
			}
			break;
		}
		case ST_TX_DONE:
			restoreChip(false);
			break;
		default:
			break;
	}
	return (s.state != ST_IDLE);
}

YSF_FAR void ysfProbeStopForTx(void)
{
	if (s.state == ST_IDLE)
	{
		return;
	}
	s.req = REQ_STOP;
	for (int i = 0; (i < 50) && (s.state != ST_IDLE); i++)
	{
		vTaskDelay(1);
	}
	if (s.state == ST_IDLE)
	{
		s.why = WHY_PTT;
	}
}

/* ---------- USB ---------- */

static YSF_FAR void put32(volatile uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

#define HDR_BYTES 64

static YSF_FAR void hdrFill(volatile uint8_t *o, uint8_t sub, uint8_t res, uint8_t nrec)
{
	for (int i = 0; i < HDR_BYTES; i++)
	{
		o[i] = 0;
	}
	o[0] = YSF_PROBE_VERSION;
	o[1] = sub;
	o[2] = res;
	o[3] = s.state;
	o[4] = s.why;
	o[5] = nrec;
	o[6] = s.phase;
	o[7] = s.dry;
	put32(&o[8], s.halves);
	put32(&o[12], s.overruns);
	put32(&o[16], s.halfFixes);
	put32(&o[20], s.restarts);
	put32(&o[24], s.isrCycMax);
	put32(&o[28], (s.isrCycN != 0u) ? (s.isrCycSum / s.isrCycN) : 0u);
	put32(&o[32], s.txSlots);
	put32(&o[36], s.txUnderruns);
	put32(&o[40], s.txN);
	o[44] = (uint8_t)s.framesMade;
	o[45] = (uint8_t)(s.framesMade >> 8);
	o[46] = (uint8_t)s.framesTotal;
	o[47] = (uint8_t)(s.framesTotal >> 8);
	o[48] = s.s34;
	o[49] = s.s81;
	o[50] = s.sMod2;
	o[51] = s.sMod1;
	o[52] = s.txMod2;
	o[53] = s.txMod1;
	o[54] = s.pa;
	o[55] = (uint8_t)(s.rhead - s.rtail);
	put32(&o[56], currentRadioDevice->currentRxFrequency);
	put32(&o[60], (s.state != ST_IDLE) ? (nowMs() - s.startMs) : s.lastDurMs);
}

YSF_FAR int ysfProbeUsb(const volatile uint8_t *req, int reqLen, volatile uint8_t *out, int outMax)
{
	uint8_t sub = (reqLen > 2) ? req[2] : 0u;
	uint8_t res = RES_OK;
	uint8_t nrec = 0;
	int n = HDR_BYTES;

	if (outMax < (HDR_BYTES + 8))
	{
		return 0;
	}

	switch (sub)
	{
		case 1:   /* запис прийому */
		{
			uint32_t secs = ((uint32_t)req[3] << 8) | req[4];
			if ((secs < 1u) || (secs > RX_SECS_MAX))
			{
				res = RES_ARGS;
			}
			else if ((s.state != ST_IDLE) || (s.req != REQ_NONE))
			{
				res = RES_NOT_IDLE;
			}
			else if ((res = checkCommon()) == RES_OK)
			{
				s.secs = (uint16_t)secs;
				s.req = REQ_RX;
			}
			break;
		}
		case 2:   /* забрати половини */
		{
			while ((nrec < 3u) && (s.rtail != s.rhead) && ((n + 2 + (int)HALF_BYTES) <= outMax))
			{
				uint32_t slot = s.rtail % RING_HALVES;
				const uint8_t *src = ringBase() + slot * HALF_BYTES;
				out[n] = (uint8_t)s.seq[slot];
				out[n + 1] = (uint8_t)(s.seq[slot] >> 8);
				for (uint32_t i = 0; i < HALF_BYTES; i++)
				{
					out[n + 2 + i] = src[i];
				}
				n += 2 + (int)HALF_BYTES;
				__DMB();
				s.rtail = (uint16_t)(s.rtail + 1u);
				nrec++;
			}
			break;
		}
		case 3:
			if (s.state != ST_IDLE)
			{
				s.req = REQ_STOP;
			}
			break;
		case 4:   /* тестова передача */
		{
			uint32_t secs = (reqLen > 3) ? req[3] : 0u;
			uint32_t dg = (reqLen > 4) ? req[4] : 0u;
			uint32_t dev = (reqLen > 6) ? (((uint32_t)req[5] << 8) | req[6]) : 0u;
			if (dev == 0u)
			{
				dev = 2700u;
			}
			if ((secs < 1u) || (secs > TX_SECS_MAX) || (dg > 99u) || (dev < 1000u) || (dev > 3500u) || (reqLen < 18))
			{
				res = RES_ARGS;
			}
			else if ((s.state != ST_IDLE) || (s.req != REQ_NONE))
			{
				res = RES_NOT_IDLE;
			}
			else if ((res = checkCommon()) == RES_OK)
			{
				if (currentRadioDevice->currentRxFrequency != currentRadioDevice->currentTxFrequency)
				{
					res = RES_NOT_SIMPLEX;
				}
				else if (req[8] <= ' ')
				{
					res = RES_NO_CALL;
				}
				else
				{
					for (int i = 0; i < YSF_CALLSIGN_LEN; i++)
					{
						uint8_t c = req[8 + i];
						s.call[i] = (char)(((c >= 'a') && (c <= 'z')) ? (c - 32) : ((c < ' ') ? ' ' : c));
					}
					s.secs = (uint16_t)secs;
					s.dgid = (uint8_t)dg;
					s.devHz = (uint16_t)dev;
					s.dry = (uint8_t)(req[7] & 1u);
					s.req = REQ_TX;
				}
			}
			break;
		}
		case 5:   /* Radio ID (5 символів) */
		{
			char rid[5];
			ridMake(rid);
			for (int i = 0; i < 5; i++)
			{
				out[HDR_BYTES + i] = (uint8_t)rid[i];
			}
			n = HDR_BYTES + 5;
			break;
		}
		default:
			break;
	}
	hdrFill(out, sub, res, nrec);
	return n;
}

#endif
