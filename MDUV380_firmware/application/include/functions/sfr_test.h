/*
 * sfr_test.h -- SFR-TEST: стендовий тест «чи чує рація DMO-виклик, якщо у вільному слоті вона щось робить».
 *
 * Етап 0 показав: передача в кожному вільному слоті піднімає втрати пакетів з 0,8% до 7-8% і биті кадри з 1,5%
 * до 16-26%. Етап 1 розкладає передачу на складники («проби»), щоб знайти, який з них шкодить прийому:
 *
 *   NONE      нічого не робити (базова лінія; лічильники все одно діляться на групи)
 *   TX        справжня передача, як в етапі 0 (HR-C6000 + AT1846S + підсилювач)
 *   C6K       лише HR-C6000 передає у слоті; AT1846S лишається в прийомі, підсилювач вимкнено -- нічого не випромінюється
 *   RFDRY     лише AT1846S перемикається на передачу й назад (як для TX), підсилювач вимкнено, HR-C6000 не передає
 *   CARRIER   як RFDRY, але з увімкненим підсилювачем: немодульована несуча 50/250 мВт
 *   RESTORE   нічого не передавати; лише повне повернення в прийом (trxActivateRx) на початку прийомного слота
 *   SETDMR    лише HRC6000SetDMR() на початку прийомного слота
 *   RETUNE    лише radioSetFrequency(RX) (AT1846S: RX вимк./частота/RX увімк.) на початку прийомного слота
 *
 * Етап 1 показав: шкодить саме RETUNE на початку прийомного слота (C6K, SETDMR і RESTORE на 30 мс раніше -- чисті).
 * Етап 2 розкладає RETUNE і пробує легше перемикання TX<->RX:
 *
 *   RXCYCLE   лише 0x30: RX вимк. -> RX увімк. на початку прийомного слота (без запису частоти)
 *   FREQREGS  лише запис регістрів частоти (0x05, 0x29, 0x2A, 0x49) тим самим значенням, без 0x30
 *   FASTDRY   у вільному слоті: LNA вимк., частота передачі (+3 кГц), 0x30 = цифрова передача, PA вимкнено;
 *             на початку прийомного слота: 0x30 = прийом, частота прийому, LNA увімк. Без RX вимк./увімк.
 *   FASTTX    як FASTDRY, але по RF_TX: справжній пакет HR-C6000 з PA (50/250 мВт) -- кандидат для SFR
 *   Опції: NOFREQ -- не міняти частоту (передача на 3 кГц нижче, лише стенд); KEEPLNA -- FASTDRY без вимкнення LNA.
 *
 * Етап 2 показав: шкодить лише RX вимк./увімк. (0x30); FASTTX (пакет 50 мВт з легким перемиканням) для прийому чистий.
 * Етап 3 перевіряє другий бік: чи добре чують передачу, якщо між пакетами рація повертається в прийом. Це дві рації:
 *
 *   SFRTX     (рація Б) під час звичайного голосового виклику після кожного пакета, крім вимкнення PA (як завжди
 *             на MD-UV380), ставить частоту прийому, ЦАП VHF = 0 і вмикає LNA; перед наступним пакетом -- назад
 *             (LNA вимк., частота передачі з поправкою +3 кГц, ЦАП потужності). Опції: ALT -- лише кожен другий
 *             виклик (1-й звичайний, 2-й SFR, ...), NOFREQ -- без зміни частоти (лише LNA і ЦАП).
 *   RXPARITY  (рація А) нічого не робить, лише ділить прийняті виклики на групи за парністю: 1-й, 3-й ... -- група 0,
 *             2-й, 4-й ... -- група 1. З ALT на Б це «звичайні» і «SFR» виклики в одному прогоні.
 *
 * Етап 3 показав: передача з перемиканням між пакетами така ж чиста, як звичайна. Прототип SFR (етап П1):
 *
 *   REPEAT    (рація Б) кожен прийнятий DMO-пакет того самого виклику (заголовок LC, голос A..F, термінатор)
 *             передається ще раз у вільному слоті, з легким перемиканням AT1846S, як FASTTX. Передачу в слоті k+1
 *             замовляємо на початку слота k (0x41 = 0x80) і даємо тип за попереднім прийнятим пакетом; вміст --
 *             те, що HR-C6000 тримає на сторінках 0x02 (LC) і 0x03 (AMBE). Опція COPY: після прийому голосового
 *             пакета ще й записати його AMBE (і LC із заголовка) на ці сторінки -- на випадок, якщо буфери прийому
 *             й передачі в HR-C6000 різні. Термінатор передаємо, а вихід із прийому (RX_END) відкладаємо на два
 *             слоти, щоб передача встигла. Лише 50/250 мВт, лише DMO, не в Hotspot і не під час власного PTT.
 *             П1б: опція MARK -- перед кожною передачею записати LC з груповим TG 99 (позивний той самий), щоб
 *             приймач показав, що декодує саме Б; загублений пакет (до SFR_RPT_HOLD_MS) замінюється тишею.
 *
 * Проба виконується в кожному N-му вільному слоті (everyN). Прийомні слоти діляться на дві групи: «після проби»
 * (у попередньому вільному слоті була проба) і «чисті». Так одна серія дає порівняння A/B в однакових умовах.
 * Для кожної групи рахуються втрачені пакети, помилки AMBE за позицією кадру в пакеті (0 -- початок пакета,
 * 2 -- кінець) і час від початку слота до обробки пакета.
 *
 * Лінія RF_TX від HR-C6000 (переривання EXTI2) на час тесту ловиться і по задньому фронту: якщо це рівень
 * «передаю», його тривалість ~27,5 мс, і HWEND може вимикати передавач точно в кінці пакета, лишаючи ~2,5 мс
 * на повернення в прийом до наступного пакета.
 *
 * ЛИШЕ ДЛЯ СТЕНДА: антена -- еквівалент навантаження, потужність 50 або 250 мВт. Прапорець збірки SFR_ENABLED=1,
 * за замовчуванням ВИМКНЕНО: без нього цей файл і всі гачки зникають, збірка байт-у-байт як була.
 * Керування й лічильники -- USB CPS, опкод 0xB8 (tools/sfr_test.py). Режим сам вимикається через заданий час.
 */
#ifndef _OPENGD77_SFR_TEST_H_
#define _OPENGD77_SFR_TEST_H_

#include <stdint.h>
#include <stdbool.h>

#if defined(SFR_ENABLED)

#define SFR_TEST_FORMAT_VERSION      7
// Код тесту лежить у флеші за кодеком (STM32F405VGTX_FLASH_RODATA_AFTER_CODEC.ld, .sfr_test_text): до кодека місця немає
#define SFR_TEST_FAR                 __attribute__((section(".sfr_test_text")))
#define SFR_TEST_MAX_POWER_LEVEL     1      // 0 = 50 мВт, 1 = 250 мВт; на вищій потужності тест НЕ випромінює
#define SFR_TEST_DEFAULT_MINUTES     10
#define SFR_TEST_MAX_MINUTES         60
#define SFR_TEST_MAX_EVERY_N         8
#define SFR_TEST_CALL_GAP_MS         500    // пауза між голосовими пакетами, після якої вважаємо, що почався новий виклик
#define SFR_TEST_WATCHDOG_MS         80     // аварійне вимкнення передавача, якщо таймслот-переривання не прийшло
#define SFR_TEST_HWEND_MIN_US        15000  // задній фронт RF_TX раніше за це -- не кінець пакета, HWEND його не бере
#define SFR_RPT_HOLD_MS              360    // REPEAT: без жодного прийнятого пакета довше за це (суперкадр) -- повтор виклику зупиняємо;
                                            //  до того замість загубленого пакета йде тиша
#define SFR_RPT_MARK_TG              99     // REPEAT з MARK: TG, з яким Б повторює виклик (доказ, що приймач чує саме Б)

enum
{
	SFR_PROBE_NONE = 0,
	SFR_PROBE_TX,
	SFR_PROBE_C6K,
	SFR_PROBE_RFDRY,
	SFR_PROBE_CARRIER,
	SFR_PROBE_RESTORE,
	SFR_PROBE_SETDMR,
	SFR_PROBE_RETUNE,
	SFR_PROBE_RXCYCLE,      // етап 2
	SFR_PROBE_FREQREGS,
	SFR_PROBE_FASTDRY,
	SFR_PROBE_FASTTX,
	SFR_PROBE_SFRTX,        // етап 3: рація Б
	SFR_PROBE_RXPARITY,     // етап 3: рація А
	SFR_PROBE_REPEAT,       // прототип П1: рація Б повторює виклик у вільному слоті
	SFR_PROBE_COUNT
};

// Біти opts
#define SFR_OPT_LEAN       0x01   // TX/RFDRY/CARRIER: швидке повернення в прийом (без radioSetRx/HRC6000SetDMR)
#define SFR_OPT_HWEND      0x02   // TX: вимикати передавач по задньому фронту RF_TX (кінець пакета), а не таймслотом
#define SFR_OPT_EARLY      0x04   // RESTORE/SETDMR/RETUNE: робити на початку ВІЛЬНОГО слота (за 30 мс до пакета)
#define SFR_OPT_NOFREQ     0x08   // FASTDRY/FASTTX: не перестроювати частоту (лише стенд, передача на 3 кГц нижче)
#define SFR_OPT_KEEPLNA    0x10   // FASTDRY: не вимикати LNA
#define SFR_OPT_ALT        0x20   // SFRTX: перемикання лише в кожному другому виклику (2-й, 4-й, ...)
#define SFR_OPT_COPY       0x40   // REPEAT: записувати прийняті AMBE/LC на сторінки передачі HR-C6000
#define SFR_OPT_MARK       0x80   // REPEAT: передавати з LC «груповий TG 99, той самий позивний» замість справжнього
#define SFR_OPT_RETUNE     0x01   // REPEAT (П1в; той самий біт, що LEAN, яка в REPEAT не діє): повне перелаштування AT1846S
                                  // (прийом вимк., частота, прийом увімк.) перед кожним пакетом і після нього
#define SFR_OPT_COPYNOW    0x02   // REPEAT (П1г; біт HWEND): COPY як у П1в -- писати AMBE одразу по прийому (посеред своєї передачі)
#define SFR_OPT_CCEARLY    0x04   // REPEAT (П1г; біт EARLY): TXCC ставити разом із замовленням передачі (на початку прийомного слота)
#define SFR_TXCC_OFF       0xFF   // sfrTestConfig.txcc: повтор із CC каналу
#define SFR_OPT_MASK       0xFF

// Способи повернення в прийом (trxSfrTestRestoreRx)
enum { SFR_TEST_RESTORE_FULL = 0, SFR_TEST_RESTORE_LEAN = 1, SFR_TEST_RESTORE_FAST = 2 };

// Група прийомного слота: 0 -- у попередньому вільному слоті нічого не робили, 1 -- була проба
typedef struct
{
	uint32_t rxSlots;        // прийомних слотів під час виклику (таймслот-переривання на початку прийомного слота)
	uint32_t bursts;         // з них прийнято голосових пакетів
	uint32_t frames;         // кадрів AMBE (по 3 на пакет)
	uint32_t errC0;          // виправлено біт даних у C0 (Голей 23,12), сума
	uint32_t errC1;          // те саме для C1
	uint32_t errF0;          // C0+C1 у кадрі 0 пакета (початок пакета, до синхрослова)
	uint32_t errF1;          // ... у кадрі 1 (посередині, навколо синхрослова)
	uint32_t errF2;          // ... у кадрі 2 (кінець пакета)
	uint32_t zero;           // кадрів без жодного виправлення
	uint32_t bad;            // кадрів, найімовірніше зіпсованих (C0+C1 >= 4 або C0 == 3)
	uint32_t rxDelayUsSum;   // від початку прийомного слота до обробки пакета, мкс, сума
	uint32_t rxDelayUsMin;
	uint32_t rxDelayUsMax;
	uint32_t rxDelayCount;
} sfrTestGroup_t;

// Порядок полів = порядок uint32 LE у відповіді 0xB8 (tools/sfr_test.py, FIELDS). Додавати лише в кінець.
typedef struct
{
	uint32_t calls;          // викликів (перший голосовий пакет після паузи > SFR_TEST_CALL_GAP_MS)
	uint32_t callMs;         // сумарна тривалість викликів, мс
	uint32_t missedBySeq;    // пропущених пакетів за номером у суперкадрі (A..F)
	uint32_t missedByTime;   // пропущених пакетів за часом (пауза > 90 мс між сусідніми)
	uint32_t actRequested;   // вільних слотів, де тест запланував пробу
	uint32_t actStarted;     // з них проба справді почалась (для TX/C6K -- прийшло RF_TX)
	uint32_t actEndedAtTs;   // передавач вимкнено таймслот-перериванням
	uint32_t actEndedHw;     // передавач вимкнено по задньому фронту RF_TX (HWEND)
	uint32_t actWatchdog;    // передавач вимкнено аварійним таймером
	uint32_t skipPower;      // пропущено: потужність вища за 250 мВт (лише для проб, що випромінюють)
	uint32_t skipNotReady;   // пропущено: попередня проба ще не закінчилась
	uint32_t restoreUsSum;   // тривалість повернення в прийом / дії проби, мкс (без часу самої передачі)
	uint32_t restoreUsMax;
	uint32_t restoreCount;
	uint32_t txIsrDelayUsSum;// від початку вільного слота до переривання RF_TX, мкс
	uint32_t txIsrDelayUsMax;
	uint32_t txIsrCount;
	uint32_t activateUsSum;  // тривалість вмикання передавача в перериванні RF_TX (I2C до AT1846S), мкс
	uint32_t activateUsMax;
	uint32_t riseCount;      // задніх фронтів RF_TX після тестового пакета
	uint32_t riseMissing;    // тестових пакетів, після яких заднього фронту так і не було до кінця слота
	uint32_t riseUsMin;      // тривалість низького рівня RF_TX, мкс
	uint32_t riseUsMax;
	uint32_t riseUsSum;
	uint32_t riseShort;      // < 1 мс -- це імпульс, а не рівень «передаю»
	uint32_t riseMid;        // 1..20 мс
	uint32_t riseLong;       // 20..29 мс -- рівень на весь пакет
	uint32_t riseOver;       // >= 29 мс
	uint32_t riseToTsUsSum;  // від заднього фронту RF_TX до початку прийомного слота, мкс -- запас на повернення в RX
	uint32_t riseToTsCount;
	sfrTestGroup_t g[2];
	// Етап 3, рація Б (SFRTX). Індекс 0 -- звичайні виклики, 1 -- з перемиканням між пакетами.
	uint32_t txCalls[2];     // викликів (перше вмикання передавача)
	uint32_t txBursts[2];    // пакетів (вмикань передавача по RF_TX)
	uint32_t swapRxCount;    // повернень у прийом між пакетами (частота RX, ЦАП, LNA)
	uint32_t swapRxUsSum;
	uint32_t swapRxUsMax;
	uint32_t swapTxCount;    // повернень на передачу перед пакетом (LNA, частота TX, ЦАП)
	uint32_t swapTxUsSum;
	uint32_t swapTxUsMax;
	// Прототип П1, рація Б (REPEAT). Пакети тут -- замовлені передачі (0x41 = 0x80); почались -- actStarted.
	uint32_t rptCalls;       // викликів, які почали повторювати
	uint32_t rptHeaders;     // замовлено заголовків LC
	uint32_t rptVoice;       // замовлено голосових пакетів
	uint32_t rptTerm;        // замовлено термінаторів
	uint32_t rptStale;       // голосових пакетів замовлено без нового прийнятого (пакет загубився -- піде старий вміст)
	uint32_t rptStopLost;    // повтор зупинено: довше SFR_RPT_HOLD_MS нічого не прийнято
	uint32_t rptCopied;      // COPY: записано AMBE на сторінку 0x03
	uint32_t rptLcCopied;    // записано LC на сторінку 0x02 (COPY -- справжнє, MARK -- з TG 99)
	uint32_t rptRetuneTx;    // П1в: повних перелаштувань на передачу
	uint32_t rptRetuneRx;    // П1в: повних перелаштувань назад на прийом
	uint32_t rptDac;         // ЦАП потужності, записаний перед останнім пакетом повтору
	uint32_t rptTxFreq;      // частота передачі останнього пакета (одиниці 10 Гц, як currentTxFrequency)
	uint32_t rptRxFreq;      // частота прийому, на яку повертались
	uint32_t rptCcTx;        // П1г: пакетів повтору, переданих з TXCC
	uint32_t rptAmbeQueued;  // П1г: AMBE записано на сторінку 0x03 перед передачею (COPY без COPYNOW)
} sfrTestCounters_t;

typedef struct
{
	bool     enabled;
	uint8_t  probe;          // SFR_PROBE_*
	uint8_t  opts;           // SFR_OPT_*
	uint8_t  everyN;         // проба в кожному N-му вільному слоті (1..8)
	uint8_t  txcc;           // П1г: CC пакетів повтору (0..15) або SFR_TXCC_OFF
	uint32_t expiresAtMs;    // ticksGetMillis(), після якого режим вимикається сам
} sfrTestConfig_t;

/* CLEAN-7: SFR_BENCH -- стендова збірка (make SFR_ENABLED=1): усі проби, опції, лічильники й USB 0xB8 (tools/sfr_test.py).
 * Без SFR_BENCH (make ENABLE_SFR=1) -- робочий SFR: лише REPEAT + COPY з CC каналу, саме те, що ставить sfrUserSet();
 * інших налаштувань без USB 0xB8 задати нема чим, тож тут вони сталі, і компілятор сам викидає гілки інших проб.
 * Лічильники й заміри часу (sfrTestNote*) -- лише для стенда. */
#if defined(SFR_BENCH)
extern volatile sfrTestCounters_t sfrTestCounters;
#define SFR_CNT(expr)   (expr)
#define SFR_CFG_PROBE   (sfrTestConfig.probe)
#define SFR_CFG_OPTS    (sfrTestConfig.opts)
#define SFR_CFG_TXCC    (sfrTestConfig.txcc)
#else
#define SFR_CNT(expr)   ((void)0)
#define SFR_CFG_PROBE   ((uint8_t)SFR_PROBE_REPEAT)
#define SFR_CFG_OPTS    ((uint8_t)SFR_OPT_COPY)
#define SFR_CFG_TXCC    ((uint8_t)SFR_TXCC_OFF)
#endif
extern volatile sfrTestConfig_t   sfrTestConfig;
extern volatile bool              sfrTestBurstPending;   // заплановано передачу HR-C6000 у наступному слоті, RF_TX ще не прийшов
extern volatile bool              sfrTestBurstActive;    // проба триває (передавач або AT1846S у передачі)
extern volatile bool              sfrTestRiseExpected;   // чекаємо задній фронт RF_TX тестового пакета

void sfrTestReset(void);
void sfrTestConfigure(bool enable, uint8_t probe, uint8_t minutes, uint8_t everyN, uint8_t opts, uint8_t txccReq);
bool sfrTestActiveNow(void);                             // увімкнено, не прострочено
bool sfrTestProbeRadiates(uint8_t probe);                // проба вмикає підсилювач
bool sfrTestProbeUsesC6kTx(uint8_t probe);               // проба планує передачу в HR-C6000 (є RF_TX)
uint8_t sfrTestRestoreModeFor(uint8_t probe);

// Розклад. Цикл = вільний слот + наступний за ним прийомний. sfrTestCycleAct() -- чи є проба в поточному циклі:
//  на початку прийомного слота (до sfrTestRxSlotStart) -- у циклі, що закінчується цим слотом;
//  після sfrTestRxSlotStart і на початку вільного слота -- у наступному циклі.
// sfrTestRxSlotStart викликається на початку прийомного слота (стан RX_1, TS захоплено): запам'ятовує групу
// цього слота й вирішує, чи робити пробу в наступному вільному слоті.
void sfrTestRxSlotStart(uint32_t slotStartCyc);
bool sfrTestCycleAct(void);
void sfrTestCancelNextAct(void);
// Етап 3, рація Б: перше вмикання передавача у виклику. -1 -- SFRTX вимкнено; 0 -- звичайний виклик; 1 -- з перемиканням
int  sfrTestTxCallStart(void);                         // пробу не зроблено -- наступний прийомний слот «чистий»

#if defined(SFR_BENCH)
void sfrTestOnVoiceBurst(const uint8_t *ambe27, int sequenceNumber, uint32_t nowMs);
void sfrTestNoteRestore(uint32_t us);
void sfrTestNoteTxIsr(uint32_t delayUs, uint32_t activateUs);
void sfrTestNoteRise(uint32_t widthUs);
void sfrTestNoteRiseToTs(uint32_t us);
void sfrTestNoteSwap(bool toTx, uint32_t us);
#else   // CLEAN-7: робочий SFR -- замірів нема (аргументи лише обчислюються, як і було)
#define sfrTestOnVoiceBurst(ambe27, seq, nowMs)  ((void)0)
#define sfrTestNoteRestore(us)                   ((void)(us))
#define sfrTestNoteTxIsr(delayUs, activateUs)    ((void)(delayUs), (void)(activateUs))
#define sfrTestNoteRise(widthUs)                 ((void)(widthUs))
#define sfrTestNoteRiseToTs(us)                  ((void)(us))
#define sfrTestNoteSwap(toTx, us)                ((void)(toTx), (void)(us))
#endif
uint32_t sfrTestCycToUs(uint32_t cycles);
bool sfrTestRepeatOn(void);                              // REPEAT увімкнено й не прострочено (у робочому режимі -- ще й дозволено зараз)
// SFR-UI: робочий режим з меню (плитка «SFR ретранслятор»). Не зберігається: після вмикання рації -- Off.
void sfrUserSet(bool on);
bool sfrUserIsOn(void);                                  // увімкнено з меню
bool sfrUserMode(void);
bool sfrUserShowLabel(void);                              // напис «SFR» у шапці: увімкнено й повтор на цьому каналі дозволено
void sfrStopForTx(void);                                 // trx.c: своя передача -- SFR відступає до її кінця
bool sfrUserRepeatAllowed(void);                         // канал/режим дозволяють повтор (як PTT: RX only, TX inhibit, межі, DMO)
void sfrUserTick(void);                                  // головний цикл: перерахувати дозвіл (кеш для переривання)
bool sfrRptPowerTooHigh(void);                           // межа 250 мВт -- лише для тестів по USB
bool hrc6000SfrRptIsActive(void);                        // HR-C6000.c: зараз повторюємо виклик (для напису SFR у шапці)
#if defined(SFR_BENCH)
int  sfrTestDump(uint8_t *out, int maxLen);               // відповідь 0xB8 (без 'C', len)
#endif

#if defined(SFR_BENCH)
// codec.c: кількість виправлених біт даних у C0 і C1 одного кадру AMBE (9 байт), як mbelib (errs / errs2 - errs)
void codecAmbeFrameErrors(const uint8_t *indata, uint8_t *errC0, uint8_t *errC1);
#endif

// trx.c: повернення в прийом після проби; вмикання AT1846S на передачу без підсилювача
void trxSfrTestRestoreRx(uint8_t restoreMode);
void trxSfrTestActivateTxNoPA(void);

// radioHardwareInterface.c: AT1846S у цифрову передачу без PA_EN (для RFDRY)
void radioSfrTestSetTxNoPA(uint8_t band);
// етап 2: частини перестройки AT1846S і легке перемикання TX<->RX
void radioSfrTestRxCycle(void);                          // 0x30: RX вимк. -> RX увімк.
void radioSfrTestWriteFreqRegs(uint32_t f_in, bool tx);  // 0x05/0x29/0x2A/0x49, з поправкою +3 кГц для tx
void radioSfrTestFastTx(bool pa, bool changeFreq, bool lnaOff);
void radioSfrTestFastRx(bool changeFreq);
void radioSfrTestFullTuneTx(void);
void radioSfrTestFullTuneRx(void);
// етап 3: між пакетами звичайного виклику (0x30 і PA тут не чіпаємо -- це робить radioFastTx)
void radioSfrTestTxSwap(bool toTx, bool changeFreq);

#endif // SFR_ENABLED

#endif // _OPENGD77_SFR_TEST_H_
