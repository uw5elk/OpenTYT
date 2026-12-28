/*
 * ysf_modem.c -- YSF (C4FM) DN: прийом і передача на HR-C6000 (етап 1, 2026-12-24). Опис -- ysf_modem.h.
 *
 * Прийом: HR-C6000 у режимі FM з «копією» дискримінатора (8 кГц, дві половини по 256 відліків у RAM сторінки 2,
 * переривання SYS біт 1 кожні 32 мс). Переривання лише читає половину в кільце; задача HR-C6000 демодулює
 * (ysf_demod.c), декодує кадри (ysf_frame.c) і віддає 49 параметрів AMBE+2 у той самий кодек, що й DMR, через
 * кадр DMR 72 біти (ysfAmbe49To72 -> codecDecode).
 * Передача: HR-C6000 у physical layer (0x10 = 0x66, своя синхронізація 0x40 = 0xE3); на кожне переривання слота
 * (30 мс) у половину RAM передачі пишеться 36 байт = 144 символи наступного слота. Голос -- codecEncodeBlock (кадр
 * DMR) -> ysfAmbe72To49 -> VCH.
 * Обидва шляхи перевірено на рації в етапі 0 (ysf_probe.c): Pi-Star декодує передачу з BER 0,2 %, запис прийому
 * декодується повністю.
 *
 * Пам'ять: нової RAM майже немає. На прийомі кільце копії, стан демодулятора і робоча пам'ять Viterbi лежать
 * у буфері кодера AMBE (ambebuffer_encode, 8 КБ, на прийомі не потрібен); на передачі кільце кадрів -- у буфері
 * декодера (ambebuffer_decode, на передачі не потрібен). Перед кожною зміною напрямку codecInitInternalBuffers()
 * повертає кодеку його таблиці.
 */
#include "functions/ysf_modem.h"
#if defined(ENABLE_LC_DISTANCE)
#define LC_POS_YSF   /* позиція абонента з викликів DN (відстань і стрілка на «Ефірі») */
#include "functions/ysf_pos.h"
#endif
#if defined(WIRESX_ENABLED)
#include "functions/ysf_wiresx.h"
#endif

#if defined(YSF_ENABLED)
#include <string.h>
#if defined(YSF_LEVEL)
#include "functions/audio_level.h"
#endif
#include <stdio.h>
#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "functions/ysf.h"
#include "functions/ysf_frame.h"
#include "functions/ysf_demod.h"
#include "functions/trx.h"
#include "functions/ticks.h"
#include "functions/sound.h"
#include "functions/settings.h"
#include "functions/rxPowerSaving.h"
#include "functions/voicePrompts.h"
#include "functions/volume_low.h"
#include "hardware/AT1846S.h"
#include "interfaces/dac.h"
#include "dmr_codec/codec.h"
#include "hardware/HR-C6000.h"
#include "hardware/radioHardwareInterface.h"
#include "interfaces/interrupts.h"
#include "io/LEDs.h"
#include "user_interface/uiGlobals.h"
#include "user_interface/menuSystem.h"
#if defined(ENABLE_CALL_REPLAY)
#include "functions/callReplay.h"
#endif
#include "functions/parrot.h"
#if defined(YSF_DIAG)
#include "ysf_testvoice.h"
#endif
#if defined(YSF_VW_ENABLED)
#include "../imbe/imbe.h"          /* VW: повношвидкісний кодек (RadioFoundry, MIT/ISC) */
#include "../imbe/imbe_frame.h"
#include "../imbe/mbe_est.h"
#endif

#if !defined(ENABLE_RODATA_AFTER_CODEC_LD)
#error "YSF_ENABLED requires ENABLE_RODATA_AFTER_CODEC=1"
#endif

#define YSF_FAR  __attribute__((section(".sfr_test_text")))

/* HR-C6000, сторінка 4 */
#define R_MODE      0x10
#define R_ACCESS0   0x20
#define R_ACCESS1   0x21
#define R_CODEC     0x22
#define R_FM_FILT   0x34
#define R_FM_AUDIO  0x36
#define R_FM_RXDEV  0x3E   /* коефіцієнт девіації прийому FM: масштаб того, що чує демодулятор FM (і копія) */
/* АРП копії: насичення (|відлік| >= AGC_CLIP) спотворює крайні рівні C4FM -- на стенді з записом етапу 0 саме воно
 * дає E ~80-120 і M ~18 % без жодного шуму. Коефіцієнт 0x3E діє навпаки до назви: на ysf1-fix14 крок униз (8 -> 2)
 * підняв насичення до 69-87 % відліків (S694/S873 на рації, 25.12), отже більший коефіцієнт -- тихіша копія.
 * Половина з >= AGC_HITS таких відліків -- коефіцієнт на крок більше (до AGC_G_MAX); AGC_QUIET половин підряд
 * з піком < AGC_LOW -- на крок назад, але не нижче збереженого. */
#define AGC_G_DEF   0x08u
#define AGC_G_MAX   0x20u
#define AGC_CLIP    32000
#define AGC_HITS    2u
#define AGC_LOW     12000
#define AGC_QUIET   60u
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

#define COPY_RAM        0x030u      /* сторінка 2: дві половини по 256 відліків, 16 біт big endian, 8 кГц */
#define HALF_SAMPLES    256u
#define HALF_BYTES      512u
#define TX_HALF0        0x00
#define TX_HALF1        0x24
#define TX_HALF_BYTES   36u         /* 144 символи = 30 мс */
#define IDLE_BYTE       0x77u       /* +3 -3 +3 -3 */

#define RX_HALVES       4u
#define TXRING_BYTES    480u        /* 4 кадри */

#define CAL_DEV_HZ      1944u
#define C4FM_SCALE      946u
#define TX_DEV_HZ       2700u       /* етап 0: найменший BER на Pi-Star */

#define WATCH_MS        250u        /* немає переривань HR-C6000 так довго -- перезапуск / зупинка */
#define CALL_TIMEOUT_MS 450u        /* без доброго кадру -- виклик скінчився */

/* Звук прийому. У режимі FM (0x10 = 0x80), потрібному для копії, PCM з I2S до динаміка не доходить (тест на рації
 * 24.12: позивний є, звуку нема; так само описано в RadioFoundry modem-hrc6000.md 8.1 і gotchas 1.14). Доходить
 * FIFO «prompt tone»: 0x06 біт 1, відліки 16 біт big endian записом на сторінку 3 з адреси 0, по 32 за раз,
 * 0x88 біт 0 = FIFO повний; FIFO на 64 відліки (8 мс) спорожнюється на 8 кГц від годинника чипа. */
#define R_PROMPT_CTL    0x06
#define R_PROMPT_STAT   0x88
#define PAGE_VOCODER    0x03
#define FIFO_CHUNK      32u
#define FIFO_DEPTH      64u
#define FIFO_PRIME_BUFS 12          /* 120 мс до першого запису (тобто 2 кадри): кадри приходять раз на 100 мс +- 32 мс */
#define PCM_PER_BUF     (WAV_BUFFER_SIZE / 2)

enum { M_OFF = 0, M_RX, M_TX, M_TX_DONE };
enum { PH_START = 0, PH_RUN, PH_LAST, PH_TAIL, PH_DONE };

/* Робоча пам'ять прийому (у ambebuffer_encode) */
typedef struct
{
	uint8_t    ring[RX_HALVES][HALF_BYTES];
	ysfDemod_t demod;
	uint16_t   surv[180];
	uint8_t    csd[20];
#if defined(LC_POS_YSF)
	uint8_t    pos[YSF_POS_BYTES];   /* DN: повідомлення FN 6 + FN 7 (позиція абонента) */
	uint8_t    posHalf;              /* FN 6 цього циклу прийнято */
#endif
	uint8_t    pcm[8][64];       /* кільце звуку для FIFO: шматки по 32 відліки big endian (32 мс) */
#if defined(YSF_VW_ENABLED)
	int32_t    vwBuf[MBE_BUF_WORDS];   /* VW: робоча пам'ять синтезу (шум, сума виходу), 2 КБ */
#endif
#if defined(YSF_AMS_ENABLED)
	struct
	{
		float   dc, h1, h2, de;      /* постійна складова, ФВЧ 300 Гц (тон CTCSS геть), деемфазис 750 мкс */
		int16_t buf[PCM_PER_BUF];    /* шматок до повного буфера звуку */
		uint8_t n;
	} fm;
#endif
#if defined(WIRESX_ENABLED)
	wxRx_t     wx;               /* відповідь вузла WIRES-X, що збирається */
	wxReply_t  wxReply;          /* розібрана відповідь (екран копіює, що треба, щойно стан YSF_WX_DONE) */
#endif
#if defined(YSF_GM_ENABLED)
	char       gmCall[YSF_CALLSIGN_LEN + 1];   /* відправник передачі даних (CSD1 заголовка) */
	uint8_t    gmDg;
#endif
} ysfRxWork_t;

_Static_assert(sizeof(ysfRxWork_t) <= CODEC_ENCODE_CONFIG_DATA_LENGTH, "ysf rx work does not fit ambebuffer_encode");
_Static_assert(TXRING_BYTES <= CODEC_DECODE_CONFIG_DATA_LENGTH, "ysf tx ring does not fit ambebuffer_decode");

#if defined(YSF_VW_ENABLED)
/* VW: стан декодера живе в ambebuffer_decode (декодер AMBE під час виклику VW не працює); перед наступним AMBE --
 * codecRestoreDecodeBuffer(). Робоча пам'ять синтезу -- rxw()->vwBuf. */
typedef struct
{
	imbe_dec_state_t st;
	mbe_params_t     pr;
	mbe_state_t      ms;
	mbe_frame_t      prev, cur;
	imbe_mem_t       m;
} vwDec_t;
_Static_assert(sizeof(vwDec_t) <= CODEC_DECODE_CONFIG_DATA_LENGTH, "vw decoder does not fit ambebuffer_decode");
#endif

typedef struct
{
	volatile uint8_t  mode;
	uint8_t  inYsf;              /* чип у режимі YSF, s81/s34 збережено (M_OFF при inYsf -- пауза на голосову підказку) */
	uint32_t magic;              /* стан демодулятора в ambebuffer_encode цілий (codecInit його не затер) */
	uint8_t  s81, s34, sMod2, sMod1;
	uint8_t  s3e, g3e;           /* коефіцієнт девіації прийому FM (0x3E): збережений і поточний (АРП копії) */
	uint8_t  agcQuiet;           /* половин підряд без насичення і з малим піком */
	int8_t   savedEco;
	uint32_t freqRx;
#if defined(YSF_VW_ENABLED)
	uint8_t  vwOn;               /* ambebuffer_decode зараз -- стан декодера VW (не AMBE) */
#endif
	uint8_t  toneIdx;            /* тон CTCSS ретранслятора на freqRx: номер + 1 (0 -- не знайдено); після своєї передачі не шукати знову */
	volatile uint32_t lastIrqMs;
	/* прийом */
	uint8_t  ramHalf, lastAny;
	uint16_t lastWord[2];
	volatile uint8_t rhead, rtail;
	uint8_t  callOpen;
	uint8_t  draining;           /* виклик скінчився, буфери звуку ще догравають */
	uint32_t lastGoodMs;
	uint32_t drainMs;
	uint16_t gainQ8;             /* підсилення звуку прийому, 256 = 1: VW і FM опущені до рівня DN (26.12) */
#if defined(VOLUME_LOW)
	uint16_t vlGain;             /* поточний множник ручки внизу (Q15), рампою до volumeLowDmrGainQ15 */
#endif
#if defined(YSF_AMS_ENABLED)
	uint32_t anyFrameMs;         /* остання синхронізація YSF (будь-який DG-ID, будь-які дані) */
	uint32_t ficOkMs;            /* останній кадр YSF з цілим FICH (CRC): справжній C4FM, а не випадковий збіг синхронізації в голосі FM */
	uint8_t  fm;                 /* AMS: 0 -- тиша, 1 -- несуча є, звук набирається без динаміка, 2 -- грає FM */
	uint8_t  detect;             /* спектр: лише розпізнавання моди (ysfDetectOn) -- без передачі, Parrot, GM, WIRES-X; DG-ID усі; AMS увімк. */
	uint16_t dmrSeen;            /* скільки sync DMR демодулятор уже знайшов (у режимі розпізнавання) */
	uint32_t dmrMs;              /* коли знайдено останній */
	uint8_t  fmHalves;           /* половин копії від початку несучої (стан 1) / без несучої поспіль (стан 2) */
#endif
	uint8_t  fifoOn;             /* звук іде у FIFO «prompt tone» HR-C6000 */
	uint8_t  fifoPrimed;
	uint8_t  fifoPos;            /* відлік у поточному буфері звуку (0..79) */
	uint8_t  fifoLvl;            /* оцінка: скільки відліків зараз у FIFO чипа (0..64) */
	uint32_t fifoCyc;            /* DWT->CYCCNT останньої оцінки */
	uint32_t fifoAcc;            /* такти, ще не зараховані як відіграні відліки */
	volatile uint8_t pcmHead;    /* кільце rxw()->pcm: задача кладе шматки */
	volatile uint8_t pcmTail;    /* переривання бере шматки у FIFO */
	/* передача */
	volatile uint8_t phase;
	volatile uint8_t pa;
	uint8_t  tail;
	uint8_t  ending;             /* PTT відпущено: доробити кадр і термінатор */
	uint8_t  termMade;
	uint8_t  fn;
	uint8_t  vchN;               /* скільки VCH уже є в кадрі, що збирається */
	uint8_t  dgTx;
	uint16_t framesMade;
	volatile uint32_t txN, prodBytes, consBytes;
	char     rid[5];
#if defined(YSF_VW_ENABLED)
	uint8_t  vw;                 /* ця передача -- VW (повна швидкість) */
	uint8_t  vwFrame;            /* VW: 0 -- перший кадр (CSD3 + 2 голосових), 1 -- другий (FN 1), 2 -- решта */
	union
	{
		uint8_t vch[5][7];       /* DN: 49 параметрів AMBE */
		uint8_t vwq[5][11];      /* VW: 88 біт кадру повної швидкості */
	};
#else
	uint8_t  vch[5][7];
#endif
} ysfModem_t;

static ysfModem_t s;
#define RX_MAGIC 0x59534631u   /* "YSF1" */

#if defined(HOTSPOT_YSF_ENABLED)
/* Hotspot YSF (2026-12-28). Черги кадрів -- у буфері звуку / DMR-хотспота (audioAndHotspotDataBuffer): поки модем тримає чип, DMR-частина
 * хотспота його не чіпає, а звуку в хотспоті нема (мікрофон і декодер не працюють). Передача: голова -- задача інтерфейсу (USB), хвіст --
 * задача модема; прийом -- навпаки. Кожну чергу пише лише одна задача. */
#define HS_TXQ_N        16u         /* 1,6 с мережі: хватає на нерівний темп Pi-Star */
#define HS_RXQ_N        4u
#define HS_TX_PREROLL   3u          /* стільки кадрів мережі -- і вмикаємо передачу */
#define HS_TX_START_MS  150u        /* або менше, але вже стільки чекають */
#define HS_TX_HANG_MS   360u        /* мережа мовчить так довго -- кінець передачі */
#define HS_LOST_MS      350u        /* з ефіру нема кадрів так довго -- MMDVM_YSF_LOST */
#define HS_DMR_MS       1000u       /* режим 2: останній sync DMR -- не давніше */
typedef struct
{
	uint8_t tx[HS_TXQ_N][YSF_FRAME_BYTES];
	uint8_t rx[HS_RXQ_N][YSF_FRAME_BYTES + 1u];   /* [0] -- YSF_HS_ITEM_* */
} hsBuf_t;
_Static_assert(sizeof(hsBuf_t) <= sizeof(audioAndHotspotDataBuffer), "hotspot ysf queues do not fit audioAndHotspotDataBuffer");
static inline hsBuf_t *hsb(void)
{
	return (hsBuf_t *)(void *)&audioAndHotspotDataBuffer;
}
static struct
{
	volatile uint8_t mode;               /* YSF_HS_* */
	volatile uint8_t txHead, txTail;
	volatile uint8_t rxHead, rxTail;
	uint8_t  rfOpen;                     /* з ефіру йде виклик (для LOST) */
	volatile uint8_t txOn;               /* передаємо кадри мережі */
	uint32_t rfLastMs;
	volatile uint32_t txPutMs, txFirstMs;
	ysfHsCall_t call;
} hs;
#define HS_ON() (hs.mode != YSF_HS_OFF)
#else
#define HS_ON() (false)
#endif

#if defined(ENABLE_CALL_REPLAY)
/* Прийнятий голос -- у кільце «Переслухати» тими самими кадрами AMBE, що й DMR (по 3 в групі, 27 Б): звідти його бере
 * «Переслухати» і Parrot. */
static uint8_t capGrp[CALL_REPLAY_GROUP_BYTES];
static uint8_t capN;
#endif

#if defined(PARROT_ENABLED)
/* Parrot YSF: виклик записано (HEAR) -> кінець виклику, чекаємо затримку (WAIT) -> передача з кільця (TX). Налаштування
 * (увімкнено, затримка) і умови каналу -- спільні з DMR Parrot (parrot.c). Позивний -- свій, DG-ID -- як у виклику. */
enum { PR_IDLE = 0, PR_HEAR, PR_WAIT, PR_TX };
static struct
{
	uint8_t  st;
	uint8_t  dg;
	uint8_t  sub;        /* 0..2 -- кадр AMBE у групі */
	uint16_t start;      /* фізичний індекс першої групи виклику в кільці */
	uint16_t n;          /* груп у виклику */
	uint16_t pos;        /* скільки груп уже віддано в передачу */
	uint32_t t;          /* кінець виклику */
} pr;

static inline uint16_t replayWriteIdx(void)
{
	return (uint16_t)((callReplayOldestPhysIndex() + callReplayGroupCount()) % CALL_REPLAY_GROUPS);
}
#endif

#if defined(WIRESX_ENABLED)
/* WIRES-X: запит (екран кладе) -> передача пакета Data FR, коли канал вільний -> чекаємо відповідь вузла -> готово / час вийшов.
 * Відповідь бере екран (ysfModemWxReply). Голосу на цій передачі нема, мікрофон не читаємо. */
#define WX_BUSY_MS      4000u   /* канал зайнятий так довго -- запит не відправлено */
#define WX_FIRST_MS     8000u   /* після передачі: перший кадр відповіді (YSFGateway -- за ~1 с, вузли Yaesu -- до 4,5 с) */
#define WX_GAP_MS       2500u   /* між кадрами відповіді */
static struct
{
	uint8_t  req[WX_REQ_MAX];
	uint8_t  len;
	uint8_t  nFrames;
	uint8_t  next;
	uint8_t  expect;             /* wxReplyKind_t, яку чекаємо */
	uint8_t  dgid;               /* DG-ID у FICH запиту */
	uint8_t  seq;
	volatile uint8_t st;         /* YSF_WX_* */
	uint32_t t;                  /* запит покладено / передачу скінчено / останній кадр відповіді */
	uint8_t  replyKind;          /* WX_REPLY_* останньої розібраної відповіді */
#if defined(YSF_GM_ENABLED)
	uint8_t  gmSend;             /* у передачі -- маяк Group Monitor (відповіді не чекаємо) */
	uint8_t  gmOn;               /* екран GM відкрито */
	uint32_t gmLastMs;           /* останній маяк (або відкриття екрана) */
#endif
} wx;
#endif

#if defined(YSF_DIAG)
/* Діагностика звуку прийому (лише збірка ENABLE_YSF_DIAG=1): лічильники за останній виклик, видно на екрані каналу.
 * Режим за DG-ID передачі каналу: 1 -- у FIFO лише нулі (той самий ритм), 2 -- FIFO вимкнено (динамік увімкнено),
 * 3 -- замість голосу рівний тон 1 кГц (той самий ритм), 4 -- подача за оцінкою рівня, як у ysf1-fix4,
 * 5 -- тон у 32 рази тихіше, 6 -- голос у 4 рази голосніше, 7 -- голос у зсунутому коді, 8 -- знак і модуль.
 * 5, 7 і 8 перевіряють, як чип розуміє відліки: тихий тон має бути ледь чутним, а не гучним хрипом.
 * 9 -- голос, але декодування без переривань (як у DMR). У будь-якому режимі кадри йдуть і в «Переслухати».
 * 10 -- замість прийнятого голосу по колу 4 с чистого голосу із запису етапу 0 (ysf_testvoice.h). */
static struct
{
	uint16_t underruns;      /* FIFO спорожнів, поки був голос */
	uint16_t fullHits;       /* чип сказав «повний», хоча оцінка мала місце */
	uint16_t writes;         /* записів по 32 відліки */
	uint32_t gapMaxCyc;      /* найдовша пауза між підживленнями FIFO */
	uint32_t decMaxCyc;      /* найдовший codecDecode одного кадру AMBE */
	uint32_t isrMaxCyc;      /* найдовше переривання копії */
	uint32_t lastFeedCyc;
	uint32_t firstWrMs, lastWrMs;
	uint16_t peak;           /* найбільший |відлік| голосу з декодера за виклик */
	uint64_t cycSum;         /* такти між записами (без довгих пауз) */
	uint32_t cycN;           /* скільки таких проміжків */
	uint16_t dropped;        /* кадрів AMBE не декодовано: усі буфери звуку зайняті */
	uint8_t  maxBufs;        /* найбільше зайнятих буферів звуку (з 30) */
	uint32_t vch;            /* блоків голосу (VCH) за виклик */
	uint32_t vote;           /* з них трійок біт, виправлених голосуванням */
	uint16_t lost;           /* пропущених кадрів за номером FN */
	uint8_t  lastFn, haveFn;
	float    evmSum;         /* сума EVM кадрів голосу */
	uint32_t evmN;   /* перший і останній запис у FIFO -- темп, з яким чип забирає звук */
	uint32_t clip;           /* відліків копії в насиченні за виклик */
	uint32_t samp;           /* відліків копії за виклик */
	uint8_t  mode;
	uint8_t  valid;
} d;
#define DIAG(x) do { x; } while (0)
#else
#define DIAG(x) do { } while (0)
#endif

static inline ysfRxWork_t *rxw(void)
{
	return (ysfRxWork_t *)(void *)ambebuffer_encode;
}

static inline uint8_t *txRing(void)
{
	return ambebuffer_decode;
}

/* ---------- Швидкий програмний SPI до HR-C6000 (як у пробі етапу 0) ---------- */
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

/* Лише з переривання. */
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

static inline uint32_t nowMs(void)
{
	return ticksGetMillis();
}

#if defined(SWEEP_DIAG)
static volatile uint32_t diagTicks;   /* діагностика спектра: скільки разів працювала задача модема */
static volatile uint8_t  diagLeave;   /* 1 -- leaveYsf чекає кінця переривання C6000, 2 -- leaveYsf пройшов */
#endif

static YSF_FAR void chipQuiet(void)
{
	interruptsDisableC6000Interrupts();
	while (HRC6000IRQHandlerIsRunning())
	{
	}
}

/* Radio ID: 5 символів 0-9/A-Z з 96-бітного UID процесора (як у пробі; RadioFoundry ysf.md 6.3). */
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

static YSF_FAR void ecoOff(void)
{
	s.savedEco = (int8_t)rxPowerSavingGetLevel();
	if (s.savedEco != 0)
	{
		rxPowerSavingSetLevel(0);   /* еко-режим вимикає приймач -- копія зупинилась би */
	}
}

static YSF_FAR void ecoBack(void)
{
	if (s.savedEco != 0)
	{
		rxPowerSavingSetLevel(s.savedEco);
		s.savedEco = 0;
	}
}

/* ---------- Прийом: копія, виклик, звук ---------- */

static YSF_FAR void copyOn(void)
{
	wr(PAGE_SYS, R_SLOT_CTL, 0x00);
	wr(PAGE_SYS, R_L2_CTL, 0xC3);         /* пасивна синхронізація: своя (0xE3) псує відліки копії */
	wr(PAGE_SYS, R_FM_AUDIO, 0x00);       /* нічого з приймача на лінійний вихід */
	wr(PAGE_SYS, R_FM_TX, 0x00);
	wr(PAGE_SYS, R_FM_FILT, 0x00);        /* усі фільтри прийому вимкнено */
	wr(PAGE_SYS, R_MODE, 0x80);           /* FM */
	wr(PAGE_SYS, R_INT_MASK, (uint8_t)(s.s81 | 0x02u));   /* + «половина RAM прийому повна» */
	wr(PAGE_SYS, R_INT_CLEAR, 0xFF);
	s.lastAny = 0;
}

/* Половина RAM повна. Яка -- та, чий останній відлік змінився (як у пробі етапу 0). */
static YSF_FAR void takeHalf(void)
{
	uint16_t last[2];

	for (int i = 0; i < 2; i++)
	{
		uint8_t b[2];

		rdRam(PAGE_DATA, (uint16_t)(COPY_RAM + i * HALF_BYTES + HALF_BYTES - 2u), b, 2);
		last[i] = (uint16_t)((b[0] << 8) | b[1]);
	}
	uint8_t h = s.ramHalf;
	bool first = (s.lastAny == 0);
	if (s.lastAny && (((last[0] != s.lastWord[0]) ? 1 : 0) != ((last[1] != s.lastWord[1]) ? 1 : 0)))
	{
		h = (last[1] != s.lastWord[1]) ? 1u : 0u;
	}
	s.lastWord[0] = last[0];
	s.lastWord[1] = last[1];
	s.lastAny = 1;
	s.ramHalf = (uint8_t)(h ^ 1u);
	s.lastIrqMs = nowMs();
	if (first)
	{
		return;   /* перша половина після запуску копії -- неповна */
	}

	uint8_t hd = s.rhead;
	if ((uint8_t)(hd - s.rtail) >= RX_HALVES)
	{
		return;   /* задача не встигає: половину втрачено, демодулятор знайде наступний sync */
	}
	rdRam(PAGE_DATA, (uint16_t)(COPY_RAM + h * HALF_BYTES), rxw()->ring[hd % RX_HALVES], HALF_BYTES);
	__DMB();
	s.rhead = (uint8_t)(hd + 1u);
}

#define PCM_CHUNKS      8u

/* Вирівнювання гучності (26.12, пробні збірки на рації): lvl1 -- DN -32 / -15 дБ, VW -25 / -4; на слух DMR -- «як DN», FM найгучніший.
 * Його рішення (26.12): тихі не підтягувати, а гучні опускати до DN / DMR. DN -- як є, VW -7 дБ (x 0,45), FM (AMS) поки -6 дБ (x 0,5), уточнити вимірюванням.
 * lvl5 (поріг мови нижчий, рівні до ручки): DN -36 / -15, VW -34 / -10 (уже з -7), DMR -32 / -4. VW ще -2 дБ: разом -9 дБ (x 0,355).
 * lvl6: DN -36 / -17, VW -35 / -9 -- вирівняно; FM (AMS) з -6 дБ -- -41 / -6, тобто без множника ~ -35: FM лише -1 дБ (x 0,89). DMR між викликами
 * -32 ... -40 (різні мікрофони в мережі), не чіпаємо. */
#define YSF_GAIN_DN     256u
#define YSF_GAIN_VW     91u
#define YSF_GAIN_FM     228u

/* Звук у FIFO пише лише переривання: тік FreeRTOS кожну 1 мс (vApplicationTickHook) і переривання копії перед
 * читанням половини RAM. Задача тільки перекладає декодований голос у кільце rxw()->pcm на 32 мс. Діагностика
 * ysf1-diag на рації (24.12): коли FIFO підживлювала задача, паузи доходили до 9-10 мс (розбирання кадру голосу до
 * 6,8 мс, читання копії 2,3 мс), а FIFO тримає 8 мс -- звук рвався, це й було рипіння. */
static YSF_FAR void fifoEnable(bool on)
{
	uint8_t v = rd(PAGE_SYS, R_PROMPT_CTL);

	if (on)
	{
		CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
		DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	}
	taskENTER_CRITICAL();   /* тік і переривання копії не бачать стану наполовину */
	s.fifoOn = 0;
	s.fifoPrimed = 0;
	s.fifoPos = 0;
	s.fifoLvl = 0;
	s.fifoAcc = 0;
	s.pcmHead = 0;
	s.pcmTail = 0;
	s.fifoCyc = DWT->CYCCNT;
#if defined(YSF_DIAG)
	if (on)
	{
		memset(&d, 0, sizeof(d));
		d.valid = 1;
		d.lastFeedCyc = s.fifoCyc;
		d.mode = ysfChannelDgTx(currentChannelData);
	}
#endif
	taskEXIT_CRITICAL();
	wr(PAGE_SYS, R_PROMPT_CTL, on ? (uint8_t)(v | 0x02u) : (uint8_t)(v & ~0x02u));
#if defined(YSF_DIAG)
	if (on && (d.mode == 2u))
	{
		wr(PAGE_SYS, R_PROMPT_CTL, v);   /* режим 2: FIFO не вмикати */
	}
#endif
	s.fifoOn = on ? 1u : 0u;
}

#if defined(YSF_DIAG)
/* Скільки відліків у FIFO зараз: FIFO спорожнюється 8000 відліків на секунду, рахуємо за тактами процесора. */
static YSF_FAR void fifoLevelUpdate(void)
{
	const uint32_t cycPerSample = SystemCoreClock / 8000u;
	uint32_t now = DWT->CYCCNT;

	s.fifoAcc += now - s.fifoCyc;
	s.fifoCyc = now;
	uint32_t n = s.fifoAcc / cycPerSample;
	s.fifoAcc -= n * cycPerSample;
	if (n >= s.fifoLvl)
	{
		DIAG(if ((n > s.fifoLvl) && s.fifoPrimed && (s.draining == 0u)) { d.underruns++; });
		s.fifoLvl = 0;
		s.fifoAcc = 0;     /* порожній -- далі рахувати від нуля */
	}
	else
	{
		s.fifoLvl = (uint8_t)(s.fifoLvl - n);
	}
}
#endif

/* Наступні 32 відліки з буферів codecDecode (80 відліків, little endian) у b, big endian; буфер звільняється,
 * коли прочитано весь. Лише задача. */

static YSF_FAR void pcmTake(uint8_t b[FIFO_CHUNK * 2])
{
	for (uint32_t i = 0; i < FIFO_CHUNK; i++)
	{
		int16_t v = 0;

		if (wavbuffer_count > 0)
		{
			const volatile uint8_t *w = audioAndHotspotDataBuffer.wavbuffer[wavbuffer_read_idx];

			v = (int16_t)(w[2 * s.fifoPos] | (w[2 * s.fifoPos + 1] << 8));
			if (++s.fifoPos >= PCM_PER_BUF)
			{
				s.fifoPos = 0;
				soundRetrieveBuffer();   /* буфер прочитано -- звільнити */
			}
		}
		if (s.gainQ8 != 256u)
		{
			int32_t x = ((int32_t)v * (int32_t)s.gainQ8) >> 8;   /* вирівнювання гучності режимів (див. YSF_GAIN_*) */

			v = (int16_t)((x > 32767) ? 32767 : ((x < -32768) ? -32768 : x));
		}
#if defined(YSF_LEVEL)
		audioLevelSample(v);   /* до ручки гучності -- рівні режимів порівнянні за будь-якої ручки */
#endif
#if defined(VOLUME_LOW)
		/* Ручка внизу: те саме цифрове ослаблення, що в DMR (soundRefillData, «Мін.гучність», до -36 дБ у мінімумі). Без нього YSF у мінімумі
		 * гучніший за DMR -- лише регістр 0x37. Рампа -- без клацань при повороті. */
		s.vlGain = vlRamp(s.vlGain, volumeLowDmrGainQ15);
		v = vlApply(v, s.vlGain);
#endif
#if defined(YSF_DIAG)
		{
			uint16_t a = (uint16_t)((v < 0) ? -(int32_t)v : v);

			if (a > d.peak)
			{
				d.peak = a;
			}
		}
		if (d.mode == 1u)
		{
			v = 0;   /* режим 1: той самий ритм, але тиша */
		}
		else if ((d.mode == 3u) || (d.mode == 5u))
		{
			static const int16_t tone1k[8] = { 0, 5657, 8000, 5657, 0, -5657, -8000, -5657 };
			static uint8_t ph;

			v = tone1k[ph++ & 7u];   /* режим 3: тон 1 кГц тим самим шляхом */
			if (d.mode == 5u)
			{
				v = (int16_t)(v / 32);   /* режим 5: той самий тон у 32 рази тихіше (+-250) */
			}
		}
		else if (d.mode == 6u)
		{
			int32_t x = (int32_t)v * 4;   /* режим 6: голос голосніше в 4 рази, як підсилює DMR */

			v = (int16_t)((x > 32767) ? 32767 : ((x < -32768) ? -32768 : x));
		}
		else if (d.mode == 7u)
		{
			v = (int16_t)((uint16_t)v ^ 0x8000u);   /* режим 7: голос у зсунутому коді (без знаку) */
		}
		else if (d.mode == 8u)
		{
			v = (int16_t)((v < 0) ? (0x8000u | (uint16_t)(-v)) : (uint16_t)v);   /* режим 8: знак і модуль */
		}
#endif
		b[2 * i] = (uint8_t)((uint16_t)v >> 8);
		b[2 * i + 1] = (uint8_t)v;
	}
}

static inline int pcmAvail(void)
{
	return ((int)wavbuffer_count * (int)PCM_PER_BUF) - (int)s.fifoPos;
}

/* Задача: перекласти декодований голос у кільце для переривання. Кличеться часто, коштує мало. */
static YSF_FAR void fifoFeed(void)
{
	if (s.fifoOn == 0u)
	{
		return;
	}
	if (s.fifoPrimed == 0u)
	{
		if ((wavbuffer_count < FIFO_PRIME_BUFS) && ((s.draining == 0u) || (wavbuffer_count == 0)))
		{
			return;
		}
	}
	while ((uint8_t)(s.pcmHead - s.pcmTail) < PCM_CHUNKS)
	{
		if ((pcmAvail() < (int)FIFO_CHUNK) && ((s.draining == 0u) || (wavbuffer_count == 0)))
		{
			break;
		}
		pcmTake(rxw()->pcm[s.pcmHead % PCM_CHUNKS]);
		__DMB();
		s.pcmHead = (uint8_t)(s.pcmHead + 1u);
	}
	if ((s.fifoPrimed == 0u) && (s.pcmHead != s.pcmTail))
	{
		__DMB();
		s.fifoPrimed = 1;
	}
}

/* Записати наступні 32 відліки з кільця у FIFO чипа. Лише з переривань. */
static YSF_FAR void fifoWriteChunk(void)
{
#if defined(YSF_DIAG)
	uint32_t now = DWT->CYCCNT;
	TickType_t ms = xTaskGetTickCountFromISR();

	if (d.writes == 0u)
	{
		d.firstWrMs = ms;
	}
	else
	{
		uint32_t dt = now - d.lastFeedCyc;

		if (dt > d.gapMaxCyc)
		{
			d.gapMaxCyc = dt;   /* пауза між записами, без очікування запасу на старті */
		}
		if (dt < (SystemCoreClock / 20u))
		{
			d.cycSum += dt;     /* темп чипа за тактами процесора: тік FreeRTOS губить такти, поки йде читання копії */
			d.cycN++;
		}
	}
	d.lastFeedCyc = now;
	d.lastWrMs = ms;
	if (d.writes < 0xFFFFu)
	{
		d.writes++;
	}
#endif
	wrBurst(PAGE_VOCODER, 0x00, rxw()->pcm[s.pcmTail % PCM_CHUNKS], FIFO_CHUNK * 2u);
	s.pcmTail = (uint8_t)(s.pcmTail + 1u);
}

/* Лише з переривань (тік з маскою або переривання копії): дописати з кільця у FIFO, поки чип каже, що місце є
 * (0x88 біт 0 = повний), не більше двох шматків за раз -- FIFO тримає 64 відліки. Своєї оцінки рівня не ведемо:
 * чип рахує точніше, і його темп (8000 відліків на секунду за його кварцом) може трохи відрізнятися від нашого. */
static YSF_FAR void fifoPush(void)
{
	if ((s.fifoOn == 0u) || (s.fifoPrimed == 0u))
	{
		return;
	}
#if defined(YSF_DIAG)
	if (d.mode == 2u)
	{
		return;
	}
	if (d.mode == 4u)
	{
		/* режим 4: стара подача ysf1-fix4 -- за нашою оцінкою рівня FIFO */
		fifoLevelUpdate();
		while ((s.fifoLvl + FIFO_CHUNK) <= FIFO_DEPTH)
		{
			if (s.pcmTail == s.pcmHead)
			{
				if ((s.draining == 0u) && (s.fifoLvl == 0u))
				{
					s.fifoPrimed = 0;
				}
				return;
			}
			if (rd(PAGE_SYS, R_PROMPT_STAT) & 0x01u)
			{
				d.fullHits++;
				s.fifoLvl = FIFO_DEPTH;
				s.fifoAcc = 0;
				return;
			}
			fifoWriteChunk();
			s.fifoLvl = (uint8_t)(s.fifoLvl + FIFO_CHUNK);
		}
		return;
	}
#endif
	for (uint32_t k = 0; k < (FIFO_DEPTH / FIFO_CHUNK); k++)
	{
		if (rd(PAGE_SYS, R_PROMPT_STAT) & 0x01u)
		{
			return;   /* повний */
		}
		if (s.pcmTail == s.pcmHead)
		{
			if (s.draining == 0u)
			{
				DIAG(d.underruns++);   /* у чипа є місце, а голосу в запасі нема */
				s.fifoPrimed = 0;      /* знову набрати запас, а не рвати звук щоразу */
			}
			return;
		}
		fifoWriteChunk();
	}
}

/* Тік FreeRTOS (1 мс, найнижчий пріоритет переривань). Маска -- як у критичній секції: переривання HR-C6000 не
 * вклиниться посеред обміну по SPI, а задачі й так не можуть (їхні обміни -- у критичних секціях). */
void vApplicationTickHook(void)
{
	if (s.fifoOn == 0u)
	{
		return;
	}
	UBaseType_t m = portSET_INTERRUPT_MASK_FROM_ISR();
	fifoPush();
	portCLEAR_INTERRUPT_MASK_FROM_ISR(m);
}

/* Динамік і звук вимкнути зараз (вихід з прийому, передача, голосова підказка). */
static YSF_FAR void soundOff(void)
{
	s.draining = 0;
	if (s.fifoOn)
	{
		fifoEnable(false);
	}
	audioAmpDisable(AUDIO_AMP_CHANNEL_RF);
	LedWrite(LED_GREEN, 0);
	if ((voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false))
	{
		soundInit();   /* буфери звуку спільні з підказками -- не чіпати, поки вони грають */
	}
}

/* Виклик скінчився (terminator або тиша): екран -- одразу, звук догравати, що вже декодовано. */
static YSF_FAR void callEnd(void)
{
	if (s.callOpen)
	{
		s.callOpen = 0;
		ysfRxEndCall();
		s.draining = 1;
		s.drainMs = nowMs();
#if defined(PARROT_ENABLED)
		if (pr.st == PR_HEAR)
		{
			pr.n = (uint16_t)((replayWriteIdx() + CALL_REPLAY_GROUPS - pr.start) % CALL_REPLAY_GROUPS);
			pr.st = ((pr.n > 0u) && parrotYsfGateOk()) ? PR_WAIT : PR_IDLE;
			pr.t = nowMs();
		}
#endif
	}
}

#if defined(YSF_AMS_ENABLED)
/* ---------- AMS: звичайний FM на каналі YSF ----------
 * Копія приймача -- той самий вихід дискримінатора 8 кГц, з якого демодулятор шукає C4FM. Тож FM граємо з неї ж, програмно:
 * без постійної складової, ФВЧ 300 Гц (тон CTCSS, як фільтр FM-приймача), деемфазис 750 мкс, у ті самі буфери звуку й FIFO,
 * що й голос YSF. Чип не перемикаємо, тож C4FM ловиться далі й одразу перебиває FM.
 * Відкриття: несуча (шумодав каналу) без синхронізації YSF протягом AMS_HOLD половин (~190 мс). Цей час звук уже набирається
 * в буфери без динаміка: початок фрази не губиться, а початок передачі C4FM (до першого sync) не тріщить у динаміку. */
#define AMS_HOLD        6u          /* половин по 32 мс */
#define AMS_MISS        8u          /* половин без несучої до закриття (~256 мс): шумодав за шумом блимає на гучному голосі FM -- з 2 (64 мс) звук рвався, lvl5 */
#define AMS_NO_SYNC_MS  400u        /* стільки після останнього sync YSF -- ще не FM */
#define AMS_GAIN        0.375f      /* x g3e: копія ~ 1/g3e; 1 кГц на повній девіації -> ~ 12000 */
#define DET_DMR_MS      1500u       /* спектр: стільки після останнього sync DMR моду ще вважаємо DMR */

static YSF_FAR void amsDrop(void)
{
	if (s.fm != 0u)
	{
		s.fm = 0;
		ysfAmsFmSet(false);
	}
	s.fmHalves = 0;
}

static YSF_FAR void amsSamples(const int16_t *x, int n)
{
	ysfRxWork_t *w = rxw();
	float k = AMS_GAIN * (float)s.g3e;

	for (int i = 0; i < n; i++)
	{
		float v = (float)x[i];

		w->fm.dc += (v - w->fm.dc) * (1.0f / 512.0f);
		v -= w->fm.dc;
		/* ФВЧ Баттерворта 2-го порядку, 300 Гц при 8 кГц (транспонована пряма форма II) */
		float y = (0.8464581f * v) + w->fm.h1;

		w->fm.h1 = (-1.6929162f * v) + (1.6692009f * y) + w->fm.h2;
		w->fm.h2 = (0.8464581f * v) - (0.7166315f * y);
		w->fm.de += (y - w->fm.de) * 0.1535183f;
		float o = w->fm.de * k;

		w->fm.buf[w->fm.n++] = (int16_t)((o > 32000.0f) ? 32000 : ((o < -32000.0f) ? -32000 : (int32_t)o));
		if (w->fm.n >= PCM_PER_BUF)
		{
			w->fm.n = 0;
			if ((WAV_BUFFER_COUNT - wavbuffer_count) >= 1)
			{
				soundSetupBuffer();
				memcpy((void *)currentWaveBuffer, w->fm.buf, PCM_PER_BUF * 2u);   /* little endian, як у codecDecode */
				soundStoreBuffer();
			}
		}
	}
}

/* Раз на половину копії (32 мс), до демодулятора: чи це FM, який треба чути. */
static YSF_FAR void amsHalf(void)
{
	bool want = false;

	/* Поки FM грає (стан 2), демодулятор час від часу «знаходить» синхронізацію в самому голосі FM (lvl5, рація: звук рвався, шапка -- DN).
	 * Тож у стані 2 FM зупиняє лише кадр з цілим FICH; на відкриття (стани 0, 1) -- як було, будь-яка синхронізація: слабкий C4FM не грати як FM. */
	const uint32_t syncMs = ((s.fm == 2u) ? s.ficOkMs : s.anyFrameMs);

	/* спектр (s.detect): FM модем не грає -- це робить звичайне прослуховування FM після розпізнавання (аналіз 2026-12-27) */
	if (ysfChannelAms(currentChannelData) && (s.detect == 0u) && (HS_ON() == false) && (s.callOpen == 0u) && ((nowMs() - syncMs) > AMS_NO_SYNC_MS) &&
			(voicePromptsIsPlaying() == false) && (soundMelodyIsPlaying() == false))
	{
		want = trxCarrierDetected(RADIO_DEVICE_PRIMARY);
	}
	switch (s.fm)
	{
		case 0:
			if (want && (s.draining == 0u))
			{
				soundInit();
				memset(&rxw()->fm, 0, sizeof(rxw()->fm));
				s.fm = 1;
				s.fmHalves = 0;
			}
			break;
		case 1:
			if (want == false)
			{
				amsDrop();      /* несуча коротка або це був C4FM: набране -- геть */
				soundInit();
			}
			else if (++s.fmHalves >= AMS_HOLD)
			{
				s.fm = 2;
				s.fmHalves = 0;
				s.draining = 0;
				if (s.fifoOn == 0u)
				{
					fifoEnable(true);
				}
				audioAmpEnable(AUDIO_AMP_CHANNEL_RF);
				LedWrite(LED_GREEN, 1);
				ysfAmsFmSet(true);
				s.gainQ8 = YSF_GAIN_FM;
#if defined(YSF_LEVEL)
				audioLevelStart("FM");
#endif
			}
			break;
		default:
			if (want)
			{
				s.fmHalves = 0;
			}
			else if (++s.fmHalves >= AMS_MISS)
			{
				amsDrop();
				s.draining = 1;   /* догравати набране, далі -- soundOff() у drainTick */
				s.drainMs = nowMs();
			}
			break;
	}
}
#endif

static YSF_FAR void callClose(void)
{
#if defined(YSF_VW_ENABLED)
	s.vwOn = 0;   /* хто б не брав кодек далі (підказка, «Переслухати», передача), він його перезапускає */
#endif
#if defined(YSF_AMS_ENABLED)
	if (s.fm != 0u)
	{
		amsDrop();
		soundOff();
	}
#endif
	if (s.callOpen || s.draining)
	{
		if (s.callOpen)
		{
			s.callOpen = 0;
			ysfRxEndCall();
		}
		soundOff();
	}
}

static YSF_FAR void drainTick(void)
{
	if (s.draining == 0u)
	{
		return;
	}
	if ((wavbuffer_count > 0) || (s.pcmHead != s.pcmTail))
	{
		fifoFeed();
		s.drainMs = nowMs();
	}
	else if ((nowMs() - s.drainMs) > 20u)   /* кільце порожнє, FIFO чипа (8 мс) догрався */
	{
		soundOff();
	}
}

static YSF_FAR void callOpenOrUpdate(const char *call, uint8_t dgid, uint8_t dt, bool late)
{
	const ysfCall_t *c = ysfRxCall();

	/* позивний не затирається порожнім (пізній вхід до FN1) */
	ysfRxSetCall(((call[0] == 0) && c->active) ? c->call : call, dgid, dt, late);
	s.gainQ8 = (dt == YSF_DT_VOICE_FR) ? YSF_GAIN_VW : YSF_GAIN_DN;   /* і коли абонент перейшов DN <-> VW посеред виклику */
	if (s.callOpen == 0)
	{
		s.callOpen = 1;
#if defined(YSF_LEVEL)
		audioLevelStart((dt == YSF_DT_VOICE_FR) ? "VW" : "DN");
#endif
#if defined(YSF_AMS_ENABLED)
		amsDrop();   /* виклик YSF -- FM, що набрався чи грав, геть (буфери звуку чистить soundInit нижче) */
#endif
#if defined(ENABLE_CALL_REPLAY)
		capN = 0;
#endif
#if defined(PARROT_ENABLED)
		if (pr.st == PR_WAIT)
		{
			pr.st = PR_IDLE;   /* новий виклик, поки чекали затримку: повторимо вже його */
		}
#endif
		if (s.draining == 0u)
		{
			soundInit();
		}
		s.draining = 0;
		if (s.fifoOn == 0u)
		{
			fifoEnable(true);
		}
		audioAmpEnable(AUDIO_AMP_CHANNEL_RF);
		LedWrite(LED_GREEN, 1);
	}
}

#if defined(LC_POS_YSF)
/* DN: позиція абонента -- повідомлення з DCH FN 6 і FN 7 (з позицією FT = 7). Половину втрачено -- чекаємо наступного циклу. */
static YSF_FAR void takePos(const uint8_t *frame, uint8_t fn, uint8_t ft)
{
	ysfRxWork_t *w = rxw();

	if (fn == 6u)
	{
		w->posHalf = ((ft >= 7u) && ysfReadDch(frame, w->pos, w->surv)) ? 1u : 0u;
		return;
	}
	if (w->posHalf == 0u)
	{
		return;
	}
	w->posHalf = 0;
	if (ysfReadDch(frame, &w->pos[10], w->surv))
	{
		int32_t lat, lon;

		if (ysfPosGet(w->pos, &lat, &lon))
		{
			ysfRxSetPos((float)lat * 1e-7f, (float)lon * 1e-7f);
		}
	}
}
#endif

/* V/D mode 1 (DT 0): у кожному блоці -- 72 біти DCH, далі один кадр AMBE+2 72 біти у форматі DMR, без вибілювання
 * (корисне навантаження + 18 b + 9). Тож кадр іде на декодер як є, без перетворення 49 -> 72. */
static YSF_FAR void playVch(const uint8_t *frame, bool vd1)
{
	if (voicePromptsIsPlaying() || soundMelodyIsPlaying())
	{
		return;   /* як у DMR: підказка й мелодія мають пріоритет над прийомом */
	}
	for (int b = 0; b < 5; b++)
	{
		uint8_t p[7];
		uint8_t ambe[9];

#if defined(YSF_DIAG)
		{
			int fx = ysfReadVch(frame, b, p);

			d.vch++;
			d.vote += (uint32_t)fx;
			if (d.mode == 10u)
			{
				/* режим 10: замість прийнятого -- чистий голос із запису етапу 0, тим самим ритмом */
				static uint16_t tv;

				memcpy(p, ysfTestVoice[tv], 7);
				tv = (uint16_t)((tv + 1u) % YSF_TEST_VOICE_N);
			}
		}
#endif
		if (vd1)
		{
			memcpy(ambe, &frame[30 + (18 * b) + 9], 9);
		}
		else
		{
#if !defined(YSF_DIAG)
			(void)ysfReadVch(frame, b, p);
#endif
			ysfAmbe49To72(p, ambe);
		}
#if defined(ENABLE_CALL_REPLAY)
		memcpy(&capGrp[9u * capN], ambe, 9u);
		if (++capN >= 3u)
		{
			capN = 0;
#if defined(PARROT_ENABLED)
			if (pr.st != PR_HEAR)
			{
				pr.st = PR_HEAR;
				pr.start = replayWriteIdx();
				pr.dg = ysfRxCall()->dgid;
			}
#endif
			callReplayCaptureTick(capGrp, false, ticksGetMillis());
		}
#endif
		DIAG(if ((WAV_BUFFER_COUNT - wavbuffer_count) < 2) { d.dropped++; });
		if ((WAV_BUFFER_COUNT - wavbuffer_count) >= 2)
		{
#if defined(YSF_DIAG)
			uint32_t c0 = DWT->CYCCNT;
			bool crit = (d.mode == 9u);

			if (crit)
			{
				taskENTER_CRITICAL();   /* режим 9: декодувати без переривань, як DMR */
			}
#endif
			codecDecode(ambe, 1);
#if defined(YSF_DIAG)
			if (crit)
			{
				taskEXIT_CRITICAL();
			}
#endif
			DIAG(if ((DWT->CYCCNT - c0) > d.decMaxCyc) { d.decMaxCyc = DWT->CYCCNT - c0; });
			DIAG(if (wavbuffer_count > d.maxBufs) { d.maxBufs = (uint8_t)wavbuffer_count; });
		}
		fifoFeed();
	}
}

#if defined(YSF_VW_ENABLED)
static inline vwDec_t *vwd(void)
{
	return (vwDec_t *)(void *)ambebuffer_decode;
}

/* ambebuffer_decode -- знову декодеру AMBE (DN, підказки, «Переслухати») */
/* Декодер VW: стан -- в ambebuffer_decode, робоча пам'ять синтезу -- rxw()->vwBuf (ambebuffer_encode). */
static YSF_FAR void vwDecStart(void)
{
	vwDec_t *v = vwd();

	memset(v, 0, sizeof(*v));
	v->m.s = &v->st;
	v->m.p = &v->pr;
	v->m.mbe.s = &v->ms;
	v->m.mbe.prev = &v->prev;
	v->m.mbe.cur = &v->cur;
	v->m.mbe.buf = rxw()->vwBuf;
	imbe_dec_init(&v->m);
}

static YSF_FAR void vwPcmOut(const int16_t pcm[MBE_FRAME_LEN])
{
	for (int h = 0; h < 2; h++)
	{
		soundSetupBuffer();
		if (pcm != NULL)
		{
			memcpy((void *)currentWaveBuffer, &pcm[h * PCM_PER_BUF], PCM_PER_BUF * 2u);   /* little endian, як у codecDecode */
		}
		else
		{
			memset((void *)currentWaveBuffer, 0, PCM_PER_BUF * 2u);
		}
		soundStoreBuffer();
	}
}

#if defined(ENABLE_CALL_REPLAY)
/* «Переслухати» (callReplayPlayback.c): група VW з кільця -> два кадри по 20 мс у буфери звуку. Модем у цей час вимкнено
 * (M_OFF), тож ambebuffer_decode / ambebuffer_encode вільні; перед наступною групою AMBE -- ysfVwReplayEnd(). */
static uint8_t s_replayVw;

void ysfVwReplayGroup(const uint8_t *g)
{
	if (s_replayVw == 0u)
	{
		vwDecStart();
		s_replayVw = 1;
	}
	for (unsigned k = 0; k < CALL_REPLAY_VW_FRAMES; k++)
	{
		int16_t pcm[MBE_FRAME_LEN];

		(void)imbe_dec_frame(&vwd()->m, &g[CALL_REPLAY_VW_STRIDE * k], g[(CALL_REPLAY_VW_STRIDE * k) + FEC_IMBE_BYTES], pcm);
		vwPcmOut(pcm);
	}
}

void ysfVwReplaySilence(void)
{
	for (unsigned k = 0; k < 3u; k++)   /* 60 мс, як група тиші AMBE */
	{
		vwPcmOut(NULL);
	}
}

void ysfVwReplayEnd(void)
{
	if (s_replayVw)
	{
		s_replayVw = 0;
		codecRestoreDecodeBuffer();
	}
}

bool ysfVwReplayActive(void)
{
	return (s_replayVw != 0u);
}
#endif

static YSF_FAR void vwRelease(void)
{
	if (s.vwOn)
	{
		s.vwOn = 0;
		codecRestoreDecodeBuffer();
	}
}

/* Кадр VW: п'ять голосових кадрів по 20 мс (у першому після header -- лише 3 і 4, бо 0..2 займає CSD3).
 * Кожен -- 144 біти коду P25 (байти 30 + 18 n кадру) -> 88 біт -> 160 відліків -> два буфери звуку по 80. */
static YSF_FAR void playVw(const uint8_t *frame, bool first)
{
	if (voicePromptsIsPlaying() || soundMelodyIsPlaying())
	{
		return;
	}
	if (s.vwOn == 0u)
	{
		vwDecStart();
		s.vwOn = 1;
	}
	for (int n = (first ? 3 : 0); n < 5; n++)
	{
		uint8_t imbe[FEC_IMBE_BYTES];
		uint8_t e = fec_imbe_get(&frame[30 + (18 * n)], imbe);

#if defined(ENABLE_CALL_REPLAY)
		/* у кільце «Переслухати» -- по два кадри IMBE на групу з позначкою VW: звідти їх бере «Переслухати» і Parrot */
		memcpy(&capGrp[CALL_REPLAY_VW_STRIDE * capN], imbe, FEC_IMBE_BYTES);
		capGrp[(CALL_REPLAY_VW_STRIDE * capN) + FEC_IMBE_BYTES] = e;
		if (++capN >= CALL_REPLAY_VW_FRAMES)
		{
			capN = 0;
			memset(&capGrp[CALL_REPLAY_VW_STRIDE * CALL_REPLAY_VW_FRAMES], 0, CALL_REPLAY_GROUP_BYTES - (CALL_REPLAY_VW_STRIDE * CALL_REPLAY_VW_FRAMES));
#if defined(PARROT_ENABLED)
			if (pr.st != PR_HEAR)
			{
				pr.st = PR_HEAR;
				pr.start = replayWriteIdx();
				pr.dg = ysfRxCall()->dgid;
			}
#endif
			callReplayCaptureTickVw(capGrp, ticksGetMillis());
		}
#endif

		DIAG(d.vch++; d.vote += (uint32_t)(e & 15u));
		DIAG(if ((WAV_BUFFER_COUNT - wavbuffer_count) < 2) { d.dropped++; });
		if ((WAV_BUFFER_COUNT - wavbuffer_count) >= 2)
		{
			int16_t pcm[MBE_FRAME_LEN];

			(void)imbe_dec_frame(&vwd()->m, imbe, e, pcm);
			vwPcmOut(pcm);
		}
		fifoFeed();
	}
}
#endif

#if defined(WIRESX_ENABLED)
static YSF_FAR void pushFrame(const uint8_t f[YSF_FRAME_BYTES]);
static YSF_FAR void startTx(void);
static bool ringHasRoomFn(void);

#if defined(YSF_GM_ENABLED)
/* Group Monitor: коротка передача даних -- заголовок (CSD1: відправник), FN 0, FN 1.. повідомлення, термінатор. Той самий
 * збирач, що й для відповідей WIRES-X (поза запитом він вільний). Не маяк (текст, кімнати, чужі дані) -- мовчки геть. */
static YSF_FAR void gmOnFrame(const uint8_t frame[120], const ysfFich_t *f)
{
	ysfRxWork_t *w = rxw();
	wxRx_t *rx = &w->wx;
	uint8_t dgRx = ysfChannelDgRx(currentChannelData);

	if ((dgRx != 0u) && (f->dgid != dgRx))
	{
		return;
	}
	switch (f->fi)
	{
		case YSF_FI_HEADER:
			wxRxStart(rx);
			w->gmCall[0] = 0;
			w->gmDg = f->dgid;
			if (ysfReadCsd(frame, 1, w->csd, w->surv))
			{
				int n = 0;

				while ((n < YSF_CALLSIGN_LEN) && (w->csd[10 + n] > ' ') && (w->csd[10 + n] < 0x7Fu))
				{
					w->gmCall[n] = (char)w->csd[10 + n];
					n++;
				}
				w->gmCall[n] = 0;
			}
			break;
		case YSF_FI_COMMS:
			if ((rx->active != 0u) && (f->fn <= 3u))   /* маяк -- до 60 байт; довше -- не маяк */
			{
				uint8_t d1[20], d2[20];
				bool o1 = ysfReadCsd(frame, 1, d1, w->surv);
				bool o2 = ysfReadCsd(frame, 2, d2, w->surv);

				wxRxComms(rx, f->bn, f->fn, d1, o1, d2, o2);
			}
			break;
		case YSF_FI_TERMINATOR:
			if ((rx->active != 0u) && (rx->frames != 0u) && (w->gmCall[0] != 0))
			{
				wxGm_t g;

				rx->active = 0;
				if (wxGmParse(rx->buf, rx->len, &g))
				{
					ysfGmHeard(w->gmCall, w->gmDg, g.hasPos, (float)g.lat * 1e-7f, (float)g.lon * 1e-7f);
				}
			}
			rx->active = 0;
			break;
		default:
			break;
	}
}
#endif

static YSF_FAR void wxOnFrame(const uint8_t frame[120], const ysfFich_t *f)
{
	wxRx_t *rx = &rxw()->wx;

	if (wx.st != YSF_WX_WAITING)
	{
		return;
	}
	switch (f->fi)
	{
		case YSF_FI_HEADER:
			wxRxStart(rx);
			wx.t = nowMs();
			break;
		case YSF_FI_COMMS:
		{
			uint8_t d1[20], d2[20];
			bool o1 = ysfReadCsd(frame, 1, d1, rxw()->surv);
			bool o2 = ysfReadCsd(frame, 2, d2, rxw()->surv);

			if (rx->active == 0u)
			{
				wxRxStart(rx);   /* заголовок загубився: збираємо з першого кадру (якщо загубився й FN 1, сума не зійдеться) */
			}
			wxRxComms(rx, f->bn, f->fn, d1, o1, d2, o2);
			wx.t = nowMs();
			break;
		}
		case YSF_FI_TERMINATOR:
			if (rx->active && (rx->frames == 0u))
			{
				rx->active = 0;   /* вузол спершу шле порожню передачу (заголовок і термінатор), відповідь -- згодом */
			}
			else if (rx->active && wxRxFinish(rx, &rxw()->wxReply))
			{
				wx.replyKind = rxw()->wxReply.kind;
				if (wx.replyKind == wx.expect)
				{
					wx.st = YSF_WX_DONE;
				}
				/* інша відповідь (комусь іншому) -- чекаємо далі */
			}
			else
			{
				wx.replyKind = WX_REPLY_BAD;   /* пошкоджено: чекаємо далі до тайм-ауту (екран покаже «пошкоджено») */
			}
			wx.t = nowMs();
			break;
		default:
			break;
	}
}

bool ysfModemWxRequest(wxCmd_t cmd, const char *arg, uint16_t start)
{
	if ((wx.st == YSF_WX_QUEUED) || (wx.st == YSF_WX_SENDING))
	{
		return false;
	}
	wx.seq++;
	wx.len = (uint8_t)wxMakeRequest(wx.req, cmd, arg, start, wx.seq);
	wx.nFrames = (uint8_t)wxFrameCount(wx.len);
	wx.next = 0;
	wx.dgid = (uint8_t)WX_DGID_FOR(cmd);
	wx.expect = (cmd == WX_CMD_DX) ? WX_REPLY_DX : (((cmd == WX_CMD_CONNECT) || (cmd == WX_CMD_DISCONNECT)) ? WX_REPLY_LINK : WX_REPLY_LIST);
	wx.t = nowMs();
	__DMB();
	wx.st = YSF_WX_QUEUED;
	return true;
}

uint8_t ysfModemWxState(void)
{
	return wx.st;
}

const wxReply_t *ysfModemWxReply(void)
{
	return ((wx.st == YSF_WX_DONE) && (s.magic == RX_MAGIC)) ? &rxw()->wxReply : NULL;
}

uint16_t ysfModemWxFrames(void)
{
	return ((wx.st == YSF_WX_WAITING) && (s.magic == RX_MAGIC)) ? rxw()->wx.frames : 0u;
}

wxReply_t *ysfModemWxBuf(void)
{
	return ((s.magic == RX_MAGIC) && (wx.st != YSF_WX_WAITING)) ? &rxw()->wxReply : NULL;
}

void ysfModemWxCancel(void)
{
	if ((wx.st == YSF_WX_QUEUED) || (wx.st == YSF_WX_WAITING) || (wx.st == YSF_WX_DONE) || (wx.st >= YSF_WX_TIMEOUT))
	{
		wx.st = YSF_WX_IDLE;
	}
}

#if defined(YSF_GM_ENABLED)
#define GM_PERIOD_MS  30000u
#define GM_FIRST_MS   3000u    /* перший маяк -- за 3 с після відкриття екрана */

YSF_FAR void ysfModemGmBeacon(bool on)
{
	if (on && (wx.gmOn == 0u))
	{
		wx.gmLastMs = nowMs() - (GM_PERIOD_MS - GM_FIRST_MS);
	}
	wx.gmOn = on ? 1u : 0u;
}

YSF_FAR void ysfModemGmBeaconNow(void)
{
	if (wx.gmOn)
	{
		wx.gmLastMs = nowMs() - GM_PERIOD_MS;
	}
}

YSF_FAR int16_t ysfModemGmNextS(void)
{
	uint32_t el = nowMs() - wx.gmLastMs;

	if ((wx.gmOn == 0u) || (ysfMyCall()[0] == 0))
	{
		return -1;
	}
	return (int16_t)((el >= GM_PERIOD_MS) ? 0 : (((GM_PERIOD_MS - el) + 999u) / 1000u));
}

/* Екран GM відкрито й настав час: маяк у ту саму чергу, що й запити WIRES-X (передасть wxTick, коли канал вільний). */
static YSF_FAR void gmTick(void)
{
	if ((wx.gmOn == 0u) || (wx.st != YSF_WX_IDLE) || ((nowMs() - wx.gmLastMs) < GM_PERIOD_MS) || (ysfMyCall()[0] == 0)
#if defined(YSF_AMS_ENABLED)
			|| (s.fm != 0u)
#endif
			)
	{
		return;
	}
	wx.seq++;
	wx.len = (uint8_t)wxGmMake(wx.req, wx.seq);
	wx.nFrames = (uint8_t)wxFrameCount(wx.len);
	wx.next = 0;
	wx.dgid = ysfChannelDgTx(currentChannelData);
	wx.expect = WX_REPLY_NONE;
	wx.gmSend = 1;
	wx.t = nowMs();
	__DMB();
	wx.st = YSF_WX_QUEUED;
}
#endif

/* Задача, прийом: покладений запит -- у передачу, коли канал вільний; очікування відповіді -- тайм-аут. */
static YSF_FAR bool wxTick(void)
{
	uint32_t now = nowMs();

	if (wx.st == YSF_WX_QUEUED)
	{
		if ((s.callOpen == 0u) && (s.draining == 0u) && (trxCarrierDetected(RADIO_DEVICE_PRIMARY) == false) && (ysfMyCall()[0] != 0))
		{
			wx.st = YSF_WX_SENDING;
			startTx();
			return true;
		}
		if ((now - wx.t) > WX_BUSY_MS)
		{
#if defined(YSF_GM_ENABLED)
			if (wx.gmSend)
			{
				wx.gmSend = 0;          /* канал зайнятий: цей маяк пропускаємо, наступний -- за період */
				wx.gmLastMs = now;
				wx.st = YSF_WX_IDLE;
				return false;
			}
#endif
			wx.st = YSF_WX_BUSY;
		}
	}
	else if (wx.st == YSF_WX_WAITING)
	{
		bool started = (s.magic == RX_MAGIC) && (rxw()->wx.frames > 0u);

		if ((now - wx.t) > (started ? WX_GAP_MS : WX_FIRST_MS))
		{
			wx.st = (wx.replyKind == WX_REPLY_BAD) ? YSF_WX_BAD : YSF_WX_TIMEOUT;
		}
	}
	return false;
}

/* Передача пакета запиту: преамбула, далі кадри пакета, поки є місце в кільці. */
static YSF_FAR void wxProduce(void)
{
	uint8_t f[YSF_FRAME_BYTES];

	if (s.framesMade == 0u)
	{
		memset(f, IDLE_BYTE, YSF_FRAME_BYTES);
		pushFrame(f);
	}
	while ((wx.next < wx.nFrames) && ringHasRoomFn())
	{
		wxMakeFrame(f, wx.req, wx.len, wx.next, ysfMyCall(), s.rid, wx.dgid);
		pushFrame(f);
		wx.next++;
	}
	if (wx.next >= wx.nFrames)
	{
		s.termMade = 1;
	}
}
#endif

#if defined(HOTSPOT_YSF_ENABLED)
/* Позивний з кадру (header / V/D1 FN 0 -- CSD1; V/D2 FN 1 -- DCH) у стан виклику хотспота для екрана. */
static YSF_FAR void hsTakeCall(const uint8_t frame[YSF_FRAME_BYTES], const ysfFich_t *f, uint8_t dir)
{
	char call[YSF_CALLSIGN_LEN + 1];
	bool changed = false;

	call[0] = 0;
	if ((f->fi == YSF_FI_HEADER) || ((f->fi == YSF_FI_COMMS) && (f->dt == YSF_DT_VD1) && (f->fn == 0u)))
	{
		if (ysfReadCsd(frame, 1, rxw()->csd, rxw()->surv))
		{
			memcpy(call, &rxw()->csd[10], YSF_CALLSIGN_LEN);
			call[YSF_CALLSIGN_LEN] = 0;
		}
	}
	else if ((f->fi == YSF_FI_COMMS) && (f->dt == YSF_DT_VD2) && (f->fn == 1u))
	{
		uint8_t dch[10];

		if (ysfReadDch(frame, dch, rxw()->surv))
		{
			memcpy(call, dch, YSF_CALLSIGN_LEN);
			call[YSF_CALLSIGN_LEN] = 0;
		}
	}
	for (int i = YSF_CALLSIGN_LEN - 1; (i >= 0) && ((call[i] == ' ') || (call[i] == 0)); i--)
	{
		call[i] = 0;
	}
	if (hs.call.dir != dir)
	{
		hs.call.dir = dir;
		hs.call.call[0] = 0;   /* новий виклик: старий позивний не показувати */
		changed = true;
	}
	if ((call[0] != 0) && (call[0] != '*') && (strcmp(call, hs.call.call) != 0))
	{
		memcpy(hs.call.call, call, sizeof(hs.call.call));
		changed = true;
	}
	if ((f->fi != YSF_FI_TERMINATOR) && (hs.call.dt != f->dt))
	{
		hs.call.dt = f->dt;   /* дані (WIRES-X) теж ідуть хотспотом -- екран показує, що саме */
		changed = true;
	}
	if (f->fi == YSF_FI_TERMINATOR)
	{
		hs.call.dir = YSF_HS_DIR_NONE;   /* позивний лишається -- «Останній» на екрані */
		changed = true;
	}
	if (changed)
	{
		hs.call.seq++;
	}
}

static YSF_FAR void hsRxPut(uint8_t kind, const uint8_t *frame)
{
	uint8_t next = (uint8_t)((hs.rxHead + 1u) % HS_RXQ_N);

	if (next == hs.rxTail)
	{
		return;   /* USB не встигає -- кадр губиться (MMDVMHost це переживе) */
	}
	hsb()->rx[hs.rxHead][0] = kind;
	if (frame != NULL)
	{
		memcpy(&hsb()->rx[hs.rxHead][1], frame, YSF_FRAME_BYTES);
	}
	__DMB();
	hs.rxHead = next;
}

/* Кадр з ефіру в хотспоті: MMDVMHost (без звуку, без фільтра DG-ID -- групи розбирає Pi-Star) */
static YSF_FAR void hsOnFrame(const uint8_t frame[YSF_FRAME_BYTES], const ysfFich_t *f)
{
	hsRxPut(YSF_HS_ITEM_DATA, frame);
	hs.rfOpen = (uint8_t)((f->fi != YSF_FI_TERMINATOR) ? 1u : 0u);
	hs.rfLastMs = nowMs();
	hsTakeCall(frame, f, YSF_HS_DIR_RF);
}

/* Тік прийому в хотспоті: сигнал з ефіру зник без термінатора -- MMDVM_YSF_LOST. */
static YSF_FAR void hsRxTick(void)
{
	if (hs.rfOpen && ((nowMs() - hs.rfLastMs) > HS_LOST_MS))
	{
		hs.rfOpen = 0;
		hsRxPut(YSF_HS_ITEM_LOST, NULL);
		hs.call.dir = YSF_HS_DIR_NONE;
		hs.call.seq++;
	}
}

static inline uint8_t hsTxCount(void)
{
	return (uint8_t)((hs.txHead + HS_TXQ_N - hs.txTail) % HS_TXQ_N);
}
#endif

static YSF_FAR void onFrame(const uint8_t frame[120], float evm, bool fromLock, void *ctx)
{
	ysfFich_t f;
	int ge;
	uint8_t dgRx;
	char call[YSF_CALLSIGN_LEN + 1];

	(void)evm;
	(void)fromLock;
	(void)ctx;
#if defined(YSF_AMS_ENABLED)
	s.anyFrameMs = nowMs();   /* синхронізація YSF є: це не FM */
#endif
	if (ysfReadFich(frame, &f, &ge) == false)
	{
		return;
	}
#if defined(YSF_AMS_ENABLED)
	s.ficOkMs = s.anyFrameMs;   /* FICH цілий: справжній YSF */
#endif
#if defined(HOTSPOT_YSF_ENABLED)
	if (HS_ON())
	{
		hsOnFrame(frame, &f);
		return;
	}
#endif
#if defined(WIRESX_ENABLED)
	if (f.dt == YSF_DT_DATA_FR)
	{
#if defined(YSF_GM_ENABLED)
		if (wx.st != YSF_WX_WAITING)
		{
			gmOnFrame(frame, &f);   /* поза запитом WIRES-X: може бути маяк Group Monitor (з фільтром DG-ID, як голос) */
			return;
		}
#endif
		wxOnFrame(frame, &f);   /* кадри даних -- лише відповідь WIRES-X, не виклик (і без фільтра DG-ID: вузол відповідає на DG-ID 0) */
		return;
	}
#endif
	dgRx = ysfChannelDgRx(currentChannelData);
#if defined(YSF_AMS_ENABLED)
	if (s.detect)
	{
		dgRx = 0u;   /* спектр: будь-яка група */
	}
#endif
	if ((dgRx != 0u) && (f.dgid != dgRx))
	{
		return;   /* DG-ID прийому не той: як у Yaesu, шумодав не відкривається */
	}
	s.lastGoodMs = nowMs();
	call[0] = 0;

	switch (f.fi)
	{
		case YSF_FI_HEADER:
			if (ysfReadCsd(frame, 1, rxw()->csd, rxw()->surv))
			{
				memcpy(call, &rxw()->csd[10], YSF_CALLSIGN_LEN);
				call[YSF_CALLSIGN_LEN] = 0;
			}
			callOpenOrUpdate(call, f.dgid, f.dt, false);
			break;
		case YSF_FI_COMMS:
			if ((f.dt == YSF_DT_VD2) && (f.fn == 1u))
			{
				uint8_t dch[10];

				if (ysfReadDch(frame, dch, rxw()->surv))
				{
					memcpy(call, dch, YSF_CALLSIGN_LEN);
					call[YSF_CALLSIGN_LEN] = 0;
				}
			}
			else if ((f.dt == YSF_DT_VD1) && (f.fn == 0u))
			{
				/* V/D mode 1: DCH кадру FN 0 -- це CSD1 (призначення, джерело), закодований як у header */
				if (ysfReadCsd(frame, 1, rxw()->csd, rxw()->surv))
				{
					memcpy(call, &rxw()->csd[10], YSF_CALLSIGN_LEN);
					call[YSF_CALLSIGN_LEN] = 0;
				}
			}
			callOpenOrUpdate(call, f.dgid, f.dt, (ysfRxCall()->active == false));
#if defined(LC_POS_YSF)
			if ((f.dt == YSF_DT_VD2) && ((f.fn == 6u) || (f.fn == 7u)))
			{
				takePos(frame, f.fn, f.ft);
			}
#endif
			if (f.dt == YSF_DT_VD2)
			{
#if defined(YSF_DIAG)
				if (d.valid)
				{
					if (d.haveFn && (f.ft > 0u))
					{
						uint8_t exp = (uint8_t)((d.lastFn + 1u) % (f.ft + 1u));

						if (f.fn != exp)
						{
							d.lost += (uint16_t)((f.fn + (f.ft + 1u) - exp) % (f.ft + 1u));
						}
					}
					d.lastFn = f.fn;
					d.haveFn = 1;
					d.evmSum += evm;
					d.evmN++;
				}
#endif
#if defined(YSF_VW_ENABLED)
				vwRelease();
#endif
				playVch(frame, false);
			}
			else if (f.dt == YSF_DT_VD1)
			{
#if defined(YSF_VW_ENABLED)
				vwRelease();
#endif
				playVch(frame, true);   /* V/D mode 1: голос як у DN, але кадри AMBE вже в форматі DMR */
			}
#if defined(YSF_VW_ENABLED)
			else if (f.dt == YSF_DT_VOICE_FR)
			{
				DIAG(if (d.valid) { d.evmSum += evm; d.evmN++; });
				playVw(frame, (f.fn == 0u) && (f.ft == 1u));
			}
#endif
			break;
		case YSF_FI_TERMINATOR:
			callEnd();
			break;
		default:
			break;
	}
}


/* АРП копії на кожну половину (32 мс) */
static YSF_FAR void agcHalf(uint32_t hits, int32_t peak)
{
#if defined(YSF_DIAG)
	if (s.callOpen)
	{
		d.clip += hits;
		d.samp += HALF_SAMPLES;
	}
#endif
	if (hits >= AGC_HITS)
	{
		s.agcQuiet = 0;
		if (s.g3e < AGC_G_MAX)
		{
			s.g3e++;
			wr(PAGE_SYS, R_FM_RXDEV, s.g3e);
		}
	}
	else if ((peak < AGC_LOW) && (s.g3e > s.s3e))
	{
		if (++s.agcQuiet >= AGC_QUIET)
		{
			s.agcQuiet = 0;
			s.g3e--;
			wr(PAGE_SYS, R_FM_RXDEV, s.g3e);
		}
	}
	else
	{
		s.agcQuiet = 0;
	}
}

static YSF_FAR void rxProcess(void)
{
	if (s.magic != RX_MAGIC)
	{
		return;
	}
	fifoFeed();
	/* wx12e на рації (2026-12-27): у спектрі на FM-сигналі задача модема не верталася з цього циклу (розпізнавання шукає ще й sync DMR,
	 * не встигає за копією -- черга не порожніє ніколи), тож не бачила, що розпізнавання скінчилось, і не віддавала чип: FM і DMR мовчали.
	 * Тепер за один тік -- щонайбільше дві половини; решту переривання відкине саме (демодулятор знайде наступний sync). */
	uint8_t budget = 2u;

	while ((s.rtail != s.rhead) && (budget != 0u))
	{
		uint8_t *h = rxw()->ring[s.rtail % RX_HALVES];

		budget--;
		int16_t *x = (int16_t *)(void *)h;

		uint32_t hits = 0u;
		int32_t pk = 0;

		for (uint32_t i = 0; i < HALF_SAMPLES; i++)   /* big endian -> як є, на місці */
		{
			x[i] = (int16_t)((h[2 * i] << 8) | h[2 * i + 1]);
			int32_t a = (x[i] < 0) ? -(int32_t)x[i] : (int32_t)x[i];
			if (a >= AGC_CLIP)
			{
				hits++;
			}
			if (a > pk)
			{
				pk = a;
			}
		}
		agcHalf(hits, pk);
#if defined(YSF_AMS_ENABLED)
		amsHalf();
#endif
		for (uint32_t q = 0; q < HALF_SAMPLES; q += 64u)   /* по 8 мс: між шматками -- підживити FIFO */
		{
			fifoFeed();
#if defined(YSF_AMS_ENABLED)
			if (s.fm != 0u)
			{
				amsSamples(&x[q], 64);   /* до демодулятора: той не міняє x */
			}
#endif
			ysfDemodPush(&rxw()->demod, &x[q], 64, onFrame, NULL);
		}
		s.toneIdx = (uint8_t)(ysfToneGet(&rxw()->demod.tone) + 1);
#if defined(YSF_AMS_ENABLED)
		if ((s.detect
#if defined(HOTSPOT_YSF_ENABLED)
				|| (hs.mode == YSF_HS_YSF_DMR)
#endif
				) && (rxw()->demod.dmrSyncs != s.dmrSeen))
		{
			s.dmrSeen = rxw()->demod.dmrSyncs;
			s.dmrMs = nowMs();
		}
#endif
		__DMB();
		s.rtail = (uint8_t)(s.rtail + 1u);
	}
	if (s.callOpen)
	{
		if ((nowMs() - s.lastGoodMs) > CALL_TIMEOUT_MS)
		{
			callEnd();
		}
	}
	drainTick();
}

static YSF_FAR void enterRx(void)
{
#if defined(YSF_AMS_ENABLED)
	if (s.fm != 0u)
	{
		amsDrop();
		soundOff();   /* інша частота: FM, що грав, -- геть разом із динаміком */
	}
#endif
	chipQuiet();
	codecInitInternalBuffers();      /* кодеку -- свіжий стан декодера; таблиці кодера нам більше не потрібні */
	soundInit();
	memset(rxw(), 0, sizeof(ysfRxWork_t));
#if defined(YSF_VW_ENABLED)
	s.vwOn = 0;   /* codecInitInternalBuffers() вище вже повернув ambebuffer_decode декодеру AMBE */
#endif
	ysfDemodInit(&rxw()->demod);
#if defined(YSF_AMS_ENABLED)
	rxw()->demod.dmrScan = s.detect;   /* спектр: шукати й sync DMR */
#if defined(HOTSPOT_YSF_ENABLED)
	if (hs.mode == YSF_HS_YSF_DMR)
	{
		rxw()->demod.dmrScan = 1;      /* хотспот YSF + DMR: почули DMR -- чип віддаємо DMR-хотспоту */
	}
#endif
	s.dmrSeen = 0;
#endif
	if ((s.toneIdx != 0u) && (s.freqRx == currentRadioDevice->currentRxFrequency))
	{
		ysfToneSet(&rxw()->demod.tone, (int8_t)(s.toneIdx - 1u));
	}
	else
	{
		s.toneIdx = 0u;
	}
	s.gainQ8 = 256u;
	s.magic = RX_MAGIC;
#if defined(PARROT_ENABLED)
	pr.st = PR_IDLE;   /* інший канал, підказка, кінець повтору -- записане не повторюємо */
#endif
	s.rhead = s.rtail = 0;
	s.callOpen = 0;
	s.freqRx = currentRadioDevice->currentRxFrequency;
	s.lastIrqMs = nowMs();
	copyOn();
	s.mode = M_RX;
	interruptsEnableC6000Interrupts();
}

/* Повернути чип у звичайний режим каналу (вихід з YSF: інший канал, режим хотспота, FM). */
static YSF_FAR void finishTx(void);

static YSF_FAR void leaveYsf(void)
{
	if ((s.mode == M_TX) || (s.mode == M_TX_DONE))
	{
		finishTx();
	}
#if defined(SWEEP_DIAG)
	diagLeave = 1;
#endif
	chipQuiet();
	callClose();
	s.magic = 0;
	s.mode = M_OFF;
	s.inYsf = 0;
	wr(PAGE_SYS, R_INT_MASK, s.s81);
	wr(PAGE_SYS, R_FM_FILT, s.s34);
	wr(PAGE_SYS, R_FM_RXDEV, s.s3e);
	wr(PAGE_SYS, R_INT_CLEAR, 0xFF);
	codecInitInternalBuffers();      /* кодеру -- його таблиці назад */
	soundInit();
	if (trxGetMode() == RADIO_MODE_DIGITAL)
	{
		HRC6000InitDigital();
	}
	else
	{
		HRC6000SetFMRx();
		interruptsEnableC6000Interrupts();
	}
	ecoBack();
#if defined(SWEEP_DIAG)
	diagLeave = 2;
#endif
}

/* ---------- Передача ---------- */

/* У перериванні -- лише GPIO і ЦАП (AT1846S по I2C перемикає задача). */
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

static YSF_FAR void txStopIsr(void)
{
	unkeyPa();
	wr(PAGE_SYS, R_SLOT_CTL, 0x00);
	wr(PAGE_SYS, R_L2_CTL, 0xC3);
	s.phase = PH_DONE;
	s.mode = M_TX_DONE;
}

static YSF_FAR void writeTxHalf(uint8_t addr, bool data)
{
	uint8_t half[TX_HALF_BYTES];

	memset(half, IDLE_BYTE, sizeof(half));
	if (data)
	{
		uint32_t avail = s.prodBytes - s.consBytes;
		uint32_t n = (avail > TX_HALF_BYTES) ? TX_HALF_BYTES : avail;
		const uint8_t *ring = txRing();

		for (uint32_t i = 0; i < n; i++)
		{
			half[i] = ring[(s.consBytes + i) % TXRING_BYTES];
		}
		s.consBytes += n;
	}
	wrBurst(PAGE_DATA, addr, half, sizeof(half));
}

/* Почався слот n (своя синхронізація): готуємо слот n + 1 у половині, яку він читає. */
static YSF_FAR void txSlot(void)
{
	s.txN++;
	uint32_t slot = s.txN + 1u;
	uint8_t addr = ((slot & 1u) == 0u) ? TX_HALF0 : TX_HALF1;
	bool prodDone = (s.termMade != 0u);

	s.lastIrqMs = nowMs();
	switch (s.phase)
	{
		case PH_TAIL:
			if (s.tail >= 1u)
			{
				txStopIsr();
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

			if ((avail >= TX_HALF_BYTES) || (prodDone && (avail > 0u)))
			{
				writeTxHalf(addr, true);
				s.phase = (prodDone && (s.consBytes == s.prodBytes)) ? PH_LAST : PH_RUN;
			}
			else if (prodDone)
			{
				writeTxHalf(addr, false);
				s.phase = PH_TAIL;
				s.tail = 0;
			}
			else
			{
				writeTxHalf(addr, false);   /* не мало б статись: задача тримає кільце повним (fillSilence) */
			}
			break;
		}
	}
	wr(PAGE_SYS, R_SLOT_CTL, 0x80);   /* передати в наступному слоті */
	if ((s.pa == 0u) && (s.txN >= 2u))
	{
		keyPa();
	}
}

static YSF_FAR void padCall(uint8_t *d, const char *src)
{
	memset(d, ' ', YSF_CALLSIGN_LEN);
	for (int i = 0; (i < YSF_CALLSIGN_LEN) && src[i]; i++)
	{
		d[i] = (uint8_t)src[i];
	}
}

static YSF_FAR void fichFor(ysfFich_t *fi, uint8_t fiType, uint8_t fn)
{
	memset(fi, 0, sizeof(*fi));
	fi->fi = fiType;
	fi->cs = 2;
	fi->cm = 1;
	fi->fn = fn;
	fi->ft = 6;
	fi->dt = YSF_DT_VD2;
	fi->dgid = s.dgTx;
#if defined(YSF_VW_ENABLED)
	if (s.vw)
	{
		/* VW: header і термінатор -- DT 3, FN 0, FT 0; кадри COMMS: 0/1 (CSD3), 1/1, далі 0/0 */
		fi->dt = YSF_DT_VOICE_FR;
		fi->ft = (uint8_t)(((fiType == YSF_FI_COMMS) && (s.vwFrame < 2u)) ? 1u : 0u);
	}
#endif
}

static YSF_FAR void destField(uint8_t d[10])
{
	memcpy(d, "*****", 5);
	memcpy(&d[5], s.rid, 5);
}

static YSF_FAR void pushFrame(const uint8_t f[YSF_FRAME_BYTES])
{
	uint8_t *ring = txRing();
	uint32_t p = s.prodBytes;

	for (uint32_t i = 0; i < YSF_FRAME_BYTES; i++)
	{
		ring[(p + i) % TXRING_BYTES] = f[i];
	}
	__DMB();
	s.prodBytes = p + YSF_FRAME_BYTES;
	s.framesMade++;
}

static inline bool ringHasRoom(void)
{
	return ((s.prodBytes - s.consBytes) <= (TXRING_BYTES - YSF_FRAME_BYTES));
}

#if defined(WIRESX_ENABLED)
static bool ringHasRoomFn(void)
{
	return ringHasRoom();
}
#endif

/* Header (0 з idx 1) або терминатор. */
static YSF_FAR void makeCsdFrame(uint8_t f[YSF_FRAME_BYTES], uint8_t fiType)
{
	ysfFich_t fi;
	uint8_t csd1[20], csd2[20];

	fichFor(&fi, fiType, 0);
	destField(csd1);
	padCall(&csd1[10], ysfMyCall());
	memset(csd2, ' ', sizeof(csd2));
	ysfWriteSyncFich(f, &fi);
	ysfWriteCsd(f, csd1, csd2);
}

static YSF_FAR void makeCommsFrame(uint8_t f[YSF_FRAME_BYTES])
{
	ysfFich_t fi;
	uint8_t dch[10];

	fichFor(&fi, YSF_FI_COMMS, s.fn);
	ysfWriteSyncFich(f, &fi);
	switch (s.fn)
	{
		case 0:
			destField(dch);
			break;
		case 1:
			padCall(dch, ysfMyCall());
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
		ysfWriteVch(f, b, s.vch[b]);
	}
	s.fn = (uint8_t)((s.fn + 1u) % 7u);
	s.vchN = 0;
}

#if defined(YSF_VW_ENABLED)
/* VW, передача: кодер повної швидкості в ambebuffer_encode (кодер AMBE на передачі VW не працює; перед прийомом
 * codecInitInternalBuffers() поверне йому таблиці). */
typedef struct
{
	imbe_state_t     es;
	mbe_est_state_t  est;
	mbe_params_t     p;
	int32_t          buf[MBE_BUF_WORDS];
	imbe_enc_mem_t   m;
} vwEnc_t;
_Static_assert(sizeof(vwEnc_t) <= CODEC_ENCODE_CONFIG_DATA_LENGTH, "vw encoder does not fit ambebuffer_encode");

static inline vwEnc_t *vwe(void)
{
	return (vwEnc_t *)(void *)ambebuffer_encode;
}

static YSF_FAR void vwEncInit(void)
{
	vwEnc_t *e = vwe();

	memset(e, 0, sizeof(*e));
	e->m.s = &e->es;
	e->m.est = (struct mbe_est_state *)&e->est;
	e->m.p = &e->p;
	e->m.buf = e->buf;
	imbe_enc_init(&e->m);
}

static YSF_FAR void makeVwFrame(uint8_t f[YSF_FRAME_BYTES])
{
	ysfFich_t fi;
	int first = (s.vwFrame == 0u) ? 3 : 0;

	fichFor(&fi, YSF_FI_COMMS, (uint8_t)((s.vwFrame == 1u) ? 1u : 0u));
	memset(&f[30], 0, YSF_FRAME_BYTES - 30);
	ysfWriteSyncFich(f, &fi);
	if (s.vwFrame == 0u)
	{
		uint8_t csd3[20];

		memset(csd3, ' ', sizeof(csd3));
		memcpy(&csd3[15], s.rid, 5);   /* чотири примітки -- пробіли, в кінці radio ID */
		ysfWriteCsd3(f, csd3);
	}
	for (int n = first; n < 5; n++)
	{
		fec_imbe_put(&f[30 + (18 * n)], s.vwq[n - first]);
	}
	if (s.vwFrame < 2u)
	{
		s.vwFrame++;
	}
	s.vchN = 0;
}

/* Голос VW: два буфери мікрофона (20 мс) -> кадр повної швидкості; кадр COMMS -- коли набралось 5 (у першому 2) */
static YSF_FAR void vwProduce(uint8_t f[YSF_FRAME_BYTES])
{
	uint8_t need = (s.vwFrame == 0u) ? 2u : 5u;

#if defined(PARROT_ENABLED)
	/* Parrot VW: кадри IMBE -- прямо з кільця «Переслухати» (без перекодування), темп задає кільце передачі */
	while ((pr.st == PR_TX) && (s.vchN < need) && (s.ending == 0u))
	{
		const uint8_t *g = NULL;
		bool over;

		if (pr.pos >= pr.n)
		{
			s.ending = 1;
			break;
		}
		callReplayRawGroupAt((uint16_t)((pr.start + pr.pos) % CALL_REPLAY_GROUPS), &g, &over);
		memcpy(s.vwq[s.vchN], &g[CALL_REPLAY_VW_STRIDE * pr.sub], IMBE_BYTES);
		s.vchN++;
		if (++pr.sub >= CALL_REPLAY_VW_FRAMES)
		{
			pr.sub = 0;
			pr.pos++;
		}
	}
#endif
	while ((s.vchN < need) && (s.ending == 0u) && (wavbuffer_count >= 2)
#if defined(PARROT_ENABLED)
			&& (pr.st != PR_TX)
#endif
			)
	{
		int16_t pcm[MBE_FRAME_LEN];

		for (int h = 0; h < 2; h++)
		{
			soundRetrieveBuffer();
			memcpy(&pcm[h * PCM_PER_BUF], (const void *)currentWaveBuffer, PCM_PER_BUF * 2u);
		}
		imbe_enc_frame(&vwe()->m, pcm, s.vwq[s.vchN]);
		s.vchN++;
	}
	/* як у DN: кільце майже порожнє -- доповнити тишею; PTT відпущено -- доповнити лише початий кадр */
	if ((s.vchN < need) && ((s.ending && (s.vchN > 0u)) || ((s.ending == 0u) && ((s.prodBytes - s.consBytes) < (uint32_t)(TX_HALF_BYTES * 2u)))))
	{
		while (s.vchN < need)
		{
			memcpy(s.vwq[s.vchN], imbe_silence, IMBE_BYTES);
			s.vchN++;
		}
	}
	if ((s.vchN == need) && ringHasRoom())
	{
		makeVwFrame(f);
		pushFrame(f);
	}
}
#endif

#if defined(HOTSPOT_YSF_ENABLED)
/* Передача хотспота: кадри мережі з черги -- у кільце передачі (вони вже готові: sync, FICH, голос). Мережа замовкла -- кінець. */
static YSF_FAR void hsProduce(void)
{
	if (s.framesMade == 0u)
	{
		uint8_t f[YSF_FRAME_BYTES];

		memset(f, IDLE_BYTE, YSF_FRAME_BYTES);   /* преамбула: приймач встигає зловити синхронізацію */
		pushFrame(f);
	}
	while ((hsTxCount() != 0u) && ringHasRoom())
	{
		const uint8_t *q = hsb()->tx[hs.txTail];
		ysfFich_t fi;
		int ge;

		pushFrame(q);
		if (ysfReadFich(q, &fi, &ge))
		{
			hsTakeCall(q, &fi, YSF_HS_DIR_NET);
		}
		__DMB();
		hs.txTail = (uint8_t)((hs.txTail + 1u) % HS_TXQ_N);
	}
	if ((hsTxCount() == 0u) && ((nowMs() - hs.txPutMs) > HS_TX_HANG_MS))
	{
		s.termMade = 1;   /* кільце догорить, далі -- прийом */
	}
}
#endif

static YSF_FAR void produce(void)
{
	uint8_t f[YSF_FRAME_BYTES];

	if (s.termMade)
	{
		return;
	}
#if defined(HOTSPOT_YSF_ENABLED)
	if (hs.txOn)
	{
		hsProduce();
		return;
	}
#endif
#if defined(WIRESX_ENABLED)
	if (wx.st == YSF_WX_SENDING)
	{
		wxProduce();
		return;
	}
#endif
	/* Преамбула і header -- одразу (поки вони йдуть, мікрофон набирає перші 300 мс) */
	if (s.framesMade == 0u)
	{
		memset(f, IDLE_BYTE, YSF_FRAME_BYTES);
		pushFrame(f);
		makeCsdFrame(f, YSF_FI_HEADER);
		pushFrame(f);
	}
#if defined(YSF_VW_ENABLED)
	if (s.vw)
	{
		vwProduce(f);
		if (s.ending && (s.vchN == 0u) && ringHasRoom())
		{
			makeCsdFrame(f, YSF_FI_TERMINATOR);
			pushFrame(f);
			s.termMade = 1;
		}
		return;
	}
#endif
#if defined(PARROT_ENABLED)
	/* Parrot: голос -- з кільця «Переслухати», темп задає кільце передачі (кадр лише коли в ньому є місце) */
	while ((pr.st == PR_TX) && (s.vchN < 5u) && (s.ending == 0u))
	{
		const uint8_t *g = NULL;
		bool over;

		if (pr.pos >= pr.n)
		{
			s.ending = 1;   /* усе віддано: доповнити почату половину кадру тишею, далі термінатор */
			break;
		}
		callReplayRawGroupAt((uint16_t)((pr.start + pr.pos) % CALL_REPLAY_GROUPS), &g, &over);
		(void)ysfAmbe72To49(&g[9u * pr.sub], s.vch[s.vchN]);
		s.vchN++;
		if (++pr.sub >= 3u)
		{
			pr.sub = 0;
			pr.pos++;
		}
	}
#endif
	/* Голос: два буфери мікрофона (20 мс) -> один кадр AMBE -> 49 параметрів (на повторі Parrot мікрофон не читаємо) */
	while ((s.vchN < 5u) && (s.ending == 0u) && (wavbuffer_count >= 2)
#if defined(PARROT_ENABLED)
			&& (pr.st != PR_TX)
#endif
			)
	{
		uint8_t ambe[9];

		codecEncodeBlock(ambe);
		(void)ysfAmbe72To49(ambe, s.vch[s.vchN]);
		s.vchN++;
	}
	/* Кільце майже порожнє, а голосу на кадр нема -- доповнити тишею: інакше переривання вставить idle посеред
	 * потоку й приймач загубить кадр. PTT відпущено -- доповнити лише почату половину кадру, і далі terminator. */
	if ((s.vchN < 5u) && ((s.ending && (s.vchN > 0u)) || ((s.ending == 0u) && ((s.prodBytes - s.consBytes) < (uint32_t)(TX_HALF_BYTES * 2u)))))
	{
		while (s.vchN < 5u)
		{
			memcpy(s.vch[s.vchN], ysfAmbeSilence49, 7);
			s.vchN++;
		}
	}
	if ((s.vchN == 5u) && ringHasRoom())
	{
		makeCommsFrame(f);
		pushFrame(f);
	}
	if (s.ending && (s.vchN == 0u) && ringHasRoom())
	{
		makeCsdFrame(f, YSF_FI_TERMINATOR);
		pushFrame(f);
		s.termMade = 1;
	}
}

static YSF_FAR void startTx(void)
{
	chipQuiet();
	callClose();
	s.magic = 0;
	if (HS_ON() == false)
	{
		codecInitInternalBuffers();      /* кодеру -- його таблиці (на прийомі там були наші буфери) */
		soundInit();
	}

	ridMake(s.rid);
	s.dgTx = ysfChannelDgTx(currentChannelData);
#if defined(PARROT_ENABLED)
	if (pr.st == PR_TX)
	{
		s.dgTx = pr.dg;   /* Parrot відповідає в ту саму групу DG-ID, з якої прийшов виклик */
	}
#endif
#if defined(WIRESX_ENABLED)
	if (wx.st == YSF_WX_SENDING)
	{
		s.dgTx = wx.dgid; /* команди WIRES-X: DX -- 127, решта -- 0 */
	}
#endif
	s.prodBytes = s.consBytes = 0;
	s.framesMade = 0;
	s.txN = 0;
	s.tail = 0;
	s.pa = 0;
	s.phase = PH_START;
	s.ending = 0;
	s.termMade = 0;
	s.fn = 0;
	s.vchN = 0;
#if defined(YSF_VW_ENABLED)
	/* VW -- голос з мікрофона або повтор Parrot виклику VW (кадри IMBE з «Переслухати»); команди WIRES-X -- кадри даних */
	s.vw = (uint8_t)(ysfChannelVw(currentChannelData) ? 1u : 0u);
	s.vwFrame = 0;
#if defined(PARROT_ENABLED)
	if (pr.st == PR_TX)
	{
		s.vw = (uint8_t)(callReplayRawGroupIsVw((uint16_t)(pr.start % CALL_REPLAY_GROUPS)) ? 1u : 0u);   /* Parrot відповідає тим самим режимом, DN чи VW */
	}
#endif
#if defined(WIRESX_ENABLED)
	if (wx.st == YSF_WX_SENDING)
	{
		s.vw = 0;
	}
#endif
#if defined(HOTSPOT_YSF_ENABLED)
	if (hs.txOn)
	{
		s.vw = 0;   /* кадри мережі вже закодовані */
	}
#endif
	if (s.vw)
	{
		vwEncInit();
	}
#endif
	produce();

	trxConfigurePA_DAC_ForFrequencyBand();
	radioSetFrequency(currentRadioDevice->currentTxFrequency, true);
	/* AT1846S -- на передачу вже тут (PA ще вимкнений): у перериванні лише PA і ЦАП */
	HAL_GPIO_WritePin(R5_V_SW_GPIO_Port, R5_V_SW_Pin, GPIO_PIN_RESET);
	HAL_GPIO_WritePin(R5_U_SW_GPIO_Port, R5_U_SW_Pin, GPIO_PIN_RESET);
	radioWriteReg2byte(0x30, 0x60, 0xC6);
	trxIsTransmitting = true;

	s.sMod2 = rd(PAGE_SYS, R_MOD2);
	s.sMod1 = rd(PAGE_SYS, R_MOD1);
	uint32_t target = ((uint32_t)TX_DEV_HZ * 1000u + C4FM_SCALE / 2u) / C4FM_SCALE;
	wr(PAGE_SYS, R_MOD2, scaleMod(s.sMod2, target));
	wr(PAGE_SYS, R_MOD1, scaleMod(s.sMod1, target));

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
	s.lastIrqMs = nowMs();
	s.mode = M_TX;
	if ((HS_ON() == false)
#if defined(PARROT_ENABLED)
			&& (pr.st != PR_TX)
#endif
#if defined(WIRESX_ENABLED)
			&& (wx.st != YSF_WX_SENDING)
#endif
			)
	{
		soundReceiveData();               /* мікрофон: I2S на прийом у буфери звуку */
	}
	wr(PAGE_SYS, R_L2_CTL, 0xE3);         /* своя синхронізація: перше переривання слота -- до 30 мс */
	interruptsEnableC6000Interrupts();
}

static YSF_FAR void finishTx(void)
{
	chipQuiet();
	if (s.mode == M_TX)
	{
		txStopIsr();
	}
	soundTerminateSound();
	wr(PAGE_SYS, R_MOD2, s.sMod2);
	wr(PAGE_SYS, R_MOD1, s.sMod1);
	wr(PAGE_SYS, R_INT_CLEAR, 0xFF);
	trxIsTransmitting = false;
	trxActivateRx(false);                 /* частота прийому, LNA, калібрування HR-C6000 */
	s.mode = M_OFF;
#if defined(HOTSPOT_YSF_ENABLED)
	if (hs.txOn)
	{
		hs.txOn = 0;
		if (hs.call.dir == YSF_HS_DIR_NET)
		{
			hs.call.dir = YSF_HS_DIR_NONE;
			hs.call.seq++;
		}
	}
#endif
#if defined(PARROT_ENABLED)
	pr.st = PR_IDLE;
#endif
#if defined(WIRESX_ENABLED)
	if (wx.st == YSF_WX_SENDING)
	{
		wx.replyKind = WX_REPLY_NONE;
		wx.t = nowMs();
		wx.st = YSF_WX_WAITING;   /* далі прийом: відповідь вузла */
#if defined(YSF_GM_ENABLED)
		if (wx.gmSend)
		{
			wx.gmSend = 0;
			wx.gmLastMs = wx.t;
			wx.st = YSF_WX_IDLE;  /* маяк: відповіді нема */
		}
#endif
	}
#endif
	HRC6000InitDigital();                 /* стан DMR, з якого копія стартує так само, як з каналу */
}

/* ---------- Переривання HR-C6000 ---------- */

YSF_FAR bool ysfModemIsrSys(void)
{
	if (s.mode == M_OFF)
	{
		return false;
	}
	uint8_t flags = rd(PAGE_SYS, R_INT_FLAGS);

	if (flags != 0u)
	{
		wr(PAGE_SYS, R_INT_CLEAR, flags);
	}
	if ((s.mode == M_RX) && (flags & 0x02u))
	{
#if defined(YSF_DIAG)
		uint32_t c0 = DWT->CYCCNT;
#endif
		fifoPush();   /* спершу звук: читання половини триває 2,3 мс, тік на цей час стоїть */
		takeHalf();
		DIAG(if (s.fifoOn && ((DWT->CYCCNT - c0) > d.isrMaxCyc)) { d.isrMaxCyc = DWT->CYCCNT - c0; });
	}
	return true;
}

YSF_FAR bool ysfModemIsrTimeslot(void)
{
	if (s.mode == M_OFF)
	{
		return false;
	}
	if ((s.mode == M_TX) && (s.phase != PH_DONE))
	{
		txSlot();
	}
	return true;
}

YSF_FAR bool ysfModemIsrRfTx(void)
{
	if (s.mode == M_OFF)
	{
		return false;
	}
	if ((s.mode == M_TX) && (s.pa == 0u) && (s.txN >= 2u) && (s.phase != PH_DONE))
	{
		keyPa();
	}
	return true;
}

/* ---------- Задача HR-C6000 (кожну 1 мс) ---------- */

#if defined(SWEEP_DIAG)
/* Діагностика спектра: «KKmYWdL» -- KK лічильник тіків задачі модема (стоїть -- задача не працює), m режим модема, Y канал YSF,
 * W спектр (модем має бути вимкнений), d розпізнавання, L стан leaveYsf. */
YSF_FAR void ysfModemDiag(char *b, unsigned n)
{
	snprintf(b, n, "%02u%u%c%c%c%u", (unsigned)(diagTicks % 100u), (unsigned)s.mode, (ysfIsCurrent() ? 'Y' : '-'), (ysfSweepOn() ? 'W' : '-'),
			(ysfDetectOn() ? 'd' : '-'), (unsigned)diagLeave);
}
#endif

YSF_FAR bool ysfModemTaskTick(void)
{
	const bool det = ysfDetectOn();
#if defined(SWEEP_DIAG)
	diagTicks++;
#endif
	/* розпізнавання в спектрі -- лише прийом: PTT -- звичайна передача VFO (модем звільняє чип) */
	bool want = (((ysfIsCurrent() && (ysfSweepOn() == false)) || det) && (settingsUsbMode != USB_MODE_HOTSPOT) && (trxGetMode() == RADIO_MODE_DIGITAL) &&
			((det == false) || (trxTransmissionEnabled == false)));
#if defined(HOTSPOT_YSF_ENABLED)
	if (settingsUsbMode == USB_MODE_HOTSPOT)
	{
		/* хотспот: модем працює, поки MMDVMHost хоче YSF; CW ID (FM) і DMR-хотспот чип забирають */
		want = (HS_ON() && (trxGetMode() == RADIO_MODE_DIGITAL));
	}
	else if (HS_ON())
	{
		hs.mode = YSF_HS_OFF;   /* хотспот закрито, а режим лишився: скинути */
		hs.txOn = 0;
	}
#endif

	if (want == false)
	{
		if (s.inYsf)
		{
			leaveYsf();
		}
		return false;
	}

	if (s.inYsf == 0u)
	{
		chipQuiet();
		s.s81 = rd(PAGE_SYS, R_INT_MASK);
		s.s34 = rd(PAGE_SYS, R_FM_FILT);
		s.s3e = rd(PAGE_SYS, R_FM_RXDEV);
		if ((s.s3e == 0u) || (s.s3e > 0x1Fu))
		{
			s.s3e = AGC_G_DEF;
		}
		s.g3e = s.s3e;
		s.agcQuiet = 0;
		ecoOff();
		/* DMR-тік і обробник слотів тут не працюють: стан слота, лишений з DMR-каналу (прийом або RX_END після
		 * перемикання посеред виклику), завис би -- і головний цикл читав би RSSI раз на 10 с (S-метр стоїть), а
		 * шумодав не перевіряв */
		slotState = DMR_STATE_IDLE;
		trxDMRSynchronisedRSSIReadPending = false;
		s.inYsf = 1;
		s.mode = M_OFF;
	}
#if defined(YSF_AMS_ENABLED)
	if (s.detect != (uint8_t)det)
	{
		s.detect = (uint8_t)det;
		s.magic = 0;   /* розпізнавання ввімкнено / вимкнено: прийом з нуля (і Parrot не повторить почуте в спектрі) */
	}
#endif

	/* Голосова підказка й «Переслухати» беруть кодек і буфери звуку собі (і перезапускають кодек), а звук іде DMR-шляхом:
	 * прийом на цей час стоїть */
	if (((s.mode == M_OFF) || (s.mode == M_RX)) && (voicePromptsIsPlaying() || callReplayIsPlaying()) && (trxTransmissionEnabled == false))
	{
		if (s.mode == M_RX)
		{
			chipQuiet();
			callClose();
			s.magic = 0;
			s.mode = M_OFF;
		}
		return true;
	}

#if defined(HOTSPOT_YSF_ENABLED)
	if (HS_ON())
	{
		switch (s.mode)
		{
			case M_OFF:
				enterRx();
				break;
			case M_RX:
			{
				uint8_t n = hsTxCount();

				if ((n != 0u) && (hs.rfOpen == 0u) &&
						((n >= HS_TX_PREROLL) || ((nowMs() - hs.txFirstMs) > HS_TX_START_MS)))
				{
					hs.txOn = 1;
					startTx();
					break;
				}
				if ((currentRadioDevice->currentRxFrequency != s.freqRx) || (s.magic != RX_MAGIC))
				{
					enterRx();
					break;
				}
				rxProcess();
				hsRxTick();
				if ((nowMs() - s.lastIrqMs) > WATCH_MS)
				{
					chipQuiet();
					copyOn();
					s.lastIrqMs = nowMs();
					interruptsEnableC6000Interrupts();
				}
				break;
			}
			case M_TX:
				produce();
				if ((nowMs() - s.lastIrqMs) > WATCH_MS)
				{
					finishTx();
				}
				break;
			case M_TX_DONE:
				finishTx();
				break;
			default:
				break;
		}
		return true;
	}
#endif
	switch (s.mode)
	{
		case M_OFF:
			if (trxTransmissionEnabled)
			{
				startTx();
			}
			else
			{
				enterRx();
			}
			break;
		case M_RX:
			if (trxTransmissionEnabled)
			{
				startTx();
				break;
			}
			if ((currentRadioDevice->currentRxFrequency != s.freqRx) || (s.magic != RX_MAGIC))
			{
				enterRx();   /* інший канал / частота або стан затерто: копію й демодулятор -- з нуля */
				break;
			}
			rxProcess();
#if defined(YSF_AMS_ENABLED)
			if (s.detect)
			{
				break;   /* спектр: лише слухати -- без маяка GM, WIRES-X і Parrot */
			}
#endif
#if defined(YSF_GM_ENABLED)
			gmTick();
#endif
#if defined(WIRESX_ENABLED)
			if (wxTick())
			{
				break;
			}
#endif
#if defined(PARROT_ENABLED)
			if ((pr.st == PR_WAIT) && (s.callOpen == 0u) && (s.draining == 0u) &&
					((nowMs() - pr.t) >= ((uint32_t)parrotDelayS() * 1000u + PARROT_OVER_GAP_MS)))
			{
				if (parrotYsfGateOk() == false)
				{
					pr.st = PR_IDLE;
				}
				else if (parrotYsfTxAllowedNow() && (ysfMyCall()[0] != 0) && (trxCarrierDetected(RADIO_DEVICE_PRIMARY) == false))
				{
					/* межа тривалості -- TOT каналу (tot x 15 с), як у DMR Parrot; група -- 60 мс */
					if ((currentChannelData->tot != 0u) && (pr.n > (uint16_t)(((uint32_t)currentChannelData->tot * 15000u) / 60u)))
					{
						pr.n = (uint16_t)(((uint32_t)currentChannelData->tot * 15000u) / 60u);
					}
					pr.pos = 0;
					pr.sub = 0;
					pr.st = PR_TX;
					startTx();
					break;
				}
			}
#endif
			if ((nowMs() - s.lastIrqMs) > WATCH_MS)
			{
				chipQuiet();     /* копія зупинилась: запустити знову (RadioFoundry: AIR_COPY_STALL_US) */
				copyOn();
				s.lastIrqMs = nowMs();
				interruptsEnableC6000Interrupts();
			}
			break;
		case M_TX:
			if ((trxTransmissionEnabled == false)
#if defined(PARROT_ENABLED)
					&& (pr.st != PR_TX)
#endif
					)
			{
				s.ending = 1;
			}
			produce();
			if ((nowMs() - s.lastIrqMs) > WATCH_MS)
			{
				finishTx();   /* немає переривань слота -- зупинитись, а не тримати несучу */
			}
			break;
		case M_TX_DONE:
			finishTx();   /* далі -- знову прийом */
			break;
		default:
			break;
	}
	return true;
}

#if defined(YSF_DIAG)
/* «U0 K0 B14 R8000»: скільки разів у чипа було місце, а голосу в запасі не було; скільки кадрів AMBE викинуто,
 * бо всі буфери звуку зайняті; найбільше зайнятих буферів (з 30); з яким темпом чип забирав звук (відліків на
 * секунду, за тактами процесора). Попереду -- режим,
 * якщо не звичайний (Z -- нулі, X -- FIFO вимкнено, T -- тон, E -- стара подача, у ній ще F, Q -- тихий тон, L -- голосніше, C -- без переривань,
 * O -- зсунутий код, S -- знак і модуль). false -- ще не було виклику. */
bool ysfModemDiagText(char *buf, int len)
{
	if (d.valid == 0u)
	{
		return false;
	}
	uint32_t k = SystemCoreClock / 10000u;   /* тактів на 0,1 мс */
	uint32_t g = d.gapMaxCyc / k, dc = d.decMaxCyc / k;
	uint32_t span = d.lastWrMs - d.firstWrMs, rate = 0;
	static const char pre[11][2] = { "", "Z", "X", "T", "E", "Q", "L", "O", "S", "C", "V" };

	(void)span;
	if ((d.cycN > 50u) && (d.cycSum > 0u))
	{
		rate = (uint32_t)(((uint64_t)d.cycN * FIFO_CHUNK * SystemCoreClock) / d.cycSum);
	}
	if (d.mode == 4u)
	{
		snprintf(buf, (size_t)len, "EU%u F%u G%lu.%lu R%lu", (unsigned)d.underruns, (unsigned)d.fullHits,
				(unsigned long)(g / 10u), (unsigned long)(g % 10u), (unsigned long)rate);
	}
	else
	{
		(void)dc;
		(void)g;
		/* E -- виправлені трійки на 1000 (0,1 ‰), L -- пропущені кадри, M -- середній EVM, % */
		uint32_t e = (d.vch > 0u) ? (uint32_t)(((uint64_t)d.vote * 10000u) / ((uint64_t)d.vch * 27u)) : 0u;
		uint32_t m = (d.evmN > 0u) ? (uint32_t)((d.evmSum * 100.0f) / (float)d.evmN + 0.5f) : 0u;

		(void)rate;
		/* S -- відліки копії в насиченні, ‰; G -- коефіцієнт 0x3E зараз (АРП) */
		uint32_t sc = (d.samp > 0u) ? (uint32_t)(((uint64_t)d.clip * 1000u) / d.samp) : 0u;

		snprintf(buf, (size_t)len, "%sE%lu L%u M%lu S%lu G%u", pre[(d.mode < 11u) ? d.mode : 0u],
				(unsigned long)((e + 5u) / 10u), (unsigned)d.lost, (unsigned long)m, (unsigned long)sc, (unsigned)s.g3e);
		if (s.toneIdx != 0u)
		{
			/* T -- знайдений тон CTCSS ретранслятора, Гц (S тоді не показуємо: місця мало, насичення вже виправлено) */
			uint16_t hz10 = (s.magic == RX_MAGIC) ? ysfToneHz10(&rxw()->demod.tone) : 0u;

			snprintf(buf, (size_t)len, "%sE%lu L%u M%lu G%u T%u", pre[(d.mode < 11u) ? d.mode : 0u],
					(unsigned long)((e + 5u) / 10u), (unsigned)d.lost, (unsigned long)m, (unsigned)s.g3e, (unsigned)((hz10 + 5u) / 10u));
		}
		if (d.underruns)
		{
			size_t l = strlen(buf);

			snprintf(buf + l, (size_t)len - l, " U%u", (unsigned)d.underruns);
		}
	}
	return true;
}
#endif

/* Прийом YSF (DN / VW / FM через AMS) будить підсвітку, як FM у trx.c: динамік щойно ввімкнено на RF. З головного циклу. */
YSF_FAR void ysfModemLightTick(void)
{
	static bool hearPrev = false;
	const bool hear = (ysfIsCurrent() && ((audioAmpGetStatus() & AUDIO_AMP_CHANNEL_RF) != 0));

	if (hear && (hearPrev == false))
	{
		displayLightTrigger(false);
	}
	hearPrev = hear;
}

#if defined(YSF_AMS_ENABLED)
/* Спектр: модем ще тримає чип -- аналог вмикати лише після звільнення (leaveYsf відновлює свої регістри чипа). */
YSF_FAR bool ysfModemHolding(void)
{
	return (s.inYsf != 0u);
}

/* Спектр: тон CTCSS, знайдений під час розпізнавання (той самий пошук, що вирізає тон ретранслятора під C4FM). */
YSF_FAR uint16_t ysfModemToneHz10(void)
{
	return (((s.inYsf != 0u) && (s.magic == RX_MAGIC) && (s.toneIdx != 0u)) ? ysfToneHz10(&rxw()->demod.tone) : 0u);
}

/* Спектр: що чути на сигналі -- YSF_DET_YSF (з dt виклику), YSF_DET_DMR (sync DMR двічі, останній -- недавно), YSF_DET_FM (AMS грає FM), 0 -- ще невідомо. */
YSF_FAR uint8_t ysfModemDetect(uint8_t *dt)
{
	if ((s.inYsf == 0u) || (s.detect == 0u) || (s.magic != RX_MAGIC))
	{
		return YSF_DET_NONE;
	}
	if (ysfRxCall()->active)
	{
		*dt = ysfRxCall()->dt;
		return YSF_DET_YSF;
	}
	if ((s.dmrSeen >= 2u) && ((nowMs() - s.dmrMs) <= DET_DMR_MS))
	{
		return YSF_DET_DMR;
	}
	if (s.fm == 2u)
	{
		return YSF_DET_FM;
	}
	return YSF_DET_NONE;
}
#endif

bool ysfModemRxBusy(void)
{
#if defined(YSF_AMS_ENABLED)
	if ((s.inYsf != 0u) && (s.fm == 2u))
	{
		return true;   /* AMS: грає FM -- скан і подвійний прийом стоять, як на виклику */
	}
#endif
	return (s.inYsf != 0u) && ((s.callOpen != 0u) || (s.draining != 0u));
}

bool ysfModemIsActive(void)
{
	return (s.inYsf != 0u);
}

void ysfModemParrotAbort(void)
{
#if defined(PARROT_ENABLED)
	if (pr.st == PR_TX)
	{
		s.ending = 1;      /* задача доробить кадр і термінатор, далі -- передача оператора */
	}
	else
	{
		pr.st = PR_IDLE;
	}
#endif
}

bool ysfModemParrotIsTransmitting(void)
{
#if defined(PARROT_ENABLED)
	return (pr.st == PR_TX);
#else
	return false;
#endif
}
#if defined(HOTSPOT_YSF_ENABLED)
/* ---------- Hotspot YSF: API для hotspot.c (задача інтерфейсу) ---------- */
YSF_FAR void ysfModemHotspot(uint8_t mode)
{
	if (hs.mode == mode)
	{
		return;
	}
	hs.mode = YSF_HS_OFF;   /* поки міняємо -- модем черги не чіпає */
	__DMB();
	hs.txHead = hs.txTail = 0;
	hs.rxHead = hs.rxTail = 0;
	hs.rfOpen = 0;
	hs.call.dir = YSF_HS_DIR_NONE;
	hs.call.seq++;
	s.magic = 0;            /* прийом з нуля (пошук sync DMR -- за новим режимом) */
	__DMB();
	hs.mode = mode;
}

YSF_FAR uint8_t ysfModemHotspotMode(void)
{
	return hs.mode;
}

YSF_FAR bool ysfModemHsTxPut(const uint8_t *frame120)
{
	uint8_t next = (uint8_t)((hs.txHead + 1u) % HS_TXQ_N);

	if ((HS_ON() == false) || (next == hs.txTail))
	{
		return false;
	}
	if (hsTxCount() == 0u)
	{
		hs.txFirstMs = nowMs();
	}
	memcpy(hsb()->tx[hs.txHead], frame120, YSF_FRAME_BYTES);
	__DMB();
	hs.txHead = next;
	hs.txPutMs = nowMs();
	return true;
}

YSF_FAR uint8_t ysfModemHsTxSpace(void)
{
	return (uint8_t)((HS_TXQ_N - 1u) - hsTxCount());
}

YSF_FAR uint8_t ysfModemHsRxGet(uint8_t *frame120)
{
	uint8_t kind;

	if (hs.rxTail == hs.rxHead)
	{
		return 0u;
	}
	kind = hsb()->rx[hs.rxTail][0];
	if (kind == YSF_HS_ITEM_DATA)
	{
		memcpy(frame120, &hsb()->rx[hs.rxTail][1], YSF_FRAME_BYTES);
	}
	__DMB();
	hs.rxTail = (uint8_t)((hs.rxTail + 1u) % HS_RXQ_N);
	return kind;
}

YSF_FAR bool ysfModemHsTransmitting(void)
{
	return (hs.txOn != 0u);
}

YSF_FAR bool ysfModemHsDmrHeard(void)
{
#if defined(YSF_AMS_ENABLED)
	return ((hs.mode == YSF_HS_YSF_DMR) && (s.inYsf != 0u) && (s.dmrSeen >= 2u) && ((nowMs() - s.dmrMs) <= HS_DMR_MS));
#else
	return false;
#endif
}

YSF_FAR const ysfHsCall_t *ysfModemHsCall(void)
{
	return &hs.call;
}
#endif
#endif
