#include "crypto/dmr_aes_hook.h"
#ifdef ENABLE_AES
#include "crypto/dmr_aes.h"
#include "functions/codeplug.h"
#include "functions/settings.h"   /* currentChannelData, потрібен для канального гейта RX-детекції нижче */
#include "hardware/SPI_Flash.h"
#include "functions/aes_key_name.h"   /* R64C: імена слотів ключів (лише з ENABLE_AES_KEY_NAMES) */
#include <stddef.h>
#include <string.h>

#define DMR_AMBE_BURST 27

/* AES key store.
 *
 * Key MATERIAL lives in the STOCK TYT MD-UV390 AES key table in SPI flash, so keys
 * survive a fork<->stock firmware swap on the same radio and the regular CHIRP
 * Read/Write carries them (no separate key path). The table + wrap were reverse-
 * engineered from the stock firmware and verified byte-exact against a real KEY1
 * capture (see the stock-tyt-aes-key-storage note).
 *   - table base 0xD9F9C, 100-byte entries, entry keyId = base + 0x64*keyId;
 *   - entry = [type:4][name UTF-16LE:32][wrapped key:32][pad:32];
 *   - type 0x04 (or 0x07) = AES-256; keyId 0 slot is unused; fork uses keyId 1..15.
 *   - WRAP a 32-byte key to store it: byte-reverse it, then AES-256-ECB-ENCRYPT the
 *     two 16-byte halves under keyA (bytes 0..15) and keyB (bytes 16..31). READ =
 *     inverse (ECB-DECRYPT halves under keyA/keyB, then un-reverse).
 *   - a stock "unset" slot carries type 0x04 + default name + the wrapped BLANK key
 *     (unwraps to 00..0001), which we treat as empty.
 *
 * The global TX-key selector (a fork-only setting with no stock equivalent) stays in
 * the fork's OpenGD77 custom-data AESK header (below); its block size is unchanged. */
#define AESK_HDR_LEN   8
#define AESK_ENTRY_LEN 36
#define AESK_SLOTS     DMR_AES_MAX_KEYS
#define AESK_BLOCK_LEN (AESK_HDR_LEN + AESK_SLOTS * AESK_ENTRY_LEN)

/* Stock key-table geometry (raw SPI-flash addresses; SPI_Flash_read/write take them
 * verbatim, and SPI_Flash_write does a full sector read-modify-erase-write so a
 * 100-byte entry write preserves the rest of the table). keyId 1..15 all fall inside
 * the single 4 KB sector at 0xDA000, so no entry write ever crosses a sector. */
#define STOCK_KEY_TABLE_BASE   0xD9F9Cu
#define STOCK_KEY_ENTRY_LEN    0x64        /* 100 bytes */
#define STOCK_KEY_TYPE_OFF     0
#define STOCK_KEY_NAME_OFF     4           /* UTF-16LE, 32 bytes */
#define STOCK_KEY_KEY_OFF      36          /* wrapped 32-byte key */
#define STOCK_KEY_TYPE_AES256  0x04
#define STOCK_KEY_TYPE_AES256B 0x07        /* also AES-256 per the RE */
#define STOCK_KEY_MIN_ID       1
#define STOCK_KEY_MAX_ID       15          /* fork menu exposes keyId 1..15 */
#define stockKeyEntryAddr(id)  (STOCK_KEY_TABLE_BASE + STOCK_KEY_ENTRY_LEN * (uint32_t)(id))

/* Fixed GLOBAL wrap constants (identical on every radio; NOT device/UID-derived).
 * These are const -> .rodata (flash); do NOT place them in .aes_ccmram, which the
 * startup code does not initialize (see dmrAesInit) so their initializers would be
 * lost. Only write-before-read RAM state belongs in CCM. */
static const uint8_t s_stockKeyA[32] = {
    0x01,0x23,0x45,0x67,0x89,0xab,0xcd,0xef, 0x23,0x45,0x67,0x89,0xab,0xcd,0xef,0x01,
    0x45,0x67,0x89,0xab,0xcd,0xef,0x01,0x23, 0x67,0x89,0xab,0xcd,0xef,0x01,0x23,0x45 };
static const uint8_t s_stockKeyB[32] = {
    0x45,0x67,0x89,0xab,0xcd,0xef,0x01,0x23, 0x67,0x89,0xab,0xcd,0xef,0x01,0x23,0x45,
    0x15,0x32,0x3a,0x3c,0x3f,0x48,0x60,0x62, 0x65,0x66,0x7f,0x06,0x07,0x08,0x09,0x0a };
/* Stock's "unset slot" key (a wrapped copy of this is what stock writes for a blank
 * slot; it unwraps to this). We both write it on clear and treat it as empty on read. */
static const uint8_t s_stockBlankKey[32] = {
    0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0, 0,0,0,0,0,0,0,0x01 };

/* R12: CCM при старті -- сміття; ВЕСЬ стан нижче скидає dmrAesInit() (applicationMain.c, одразу після HRC6000Init()).
 * check_ccm_init.py перевіряє це за директивою: */
/* CCM-INIT-FILE(dmrAesInit) */
static dmr_aes_ctx_t s_rx DMR_AES_CCM, s_tx DMR_AES_CCM;
static size_t        s_rxOff DMR_AES_CCM, s_txOff DMR_AES_CCM;
static int           s_rxActive DMR_AES_CCM, s_txActive DMR_AES_CCM, s_keysLoaded DMR_AES_CCM;
static size_t        s_rxBurstBase DMR_AES_CCM;  /* absolute keystream bit offset of the current burst's frame 0 */
static int           s_rxBurstEnc DMR_AES_CCM;   /* 1 if the current burst is an active encrypted stream */
static int           s_rxIvReady DMR_AES_CCM;    /* 0 = (re)generate IV from s_rx.mi on the next burst */
static int           s_rxLastSeq DMR_AES_CCM;    /* previous burst's seq, to detect superframe wrap */
static uint32_t      s_rxNextMi DMR_AES_CCM;     /* LFSR-advanced MI for the next superframe */
static uint32_t      s_rxInitMi DMR_AES_CCM;     /* the current call's CONSTANT initial MI (from its PI) */
static uint8_t       s_rxFrag[7][3] DMR_AES_CCM; /* Late-Entry MI fragment nibbles read from the AMBE bits */
static uint8_t       s_rxKeyId DMR_AES_CCM;      /* keyId of the last successful seed (late-entry bootstrap fallback) */
/* AES-fix1: прапорці стану MI на прийомі в ОДНОМУ слові (нових змінних у CCM немає -- запас там малий):
 *   RXMI_PISEEDED -- виклик засіяно з PI-LC чипа (є якір MI); 0 = швидкий виклик, піднятий із late entry;
 *   RXMI_LECUR    -- вивчена конвенція late entry: передавач шле MI ПОТОЧНОГО суперфрейму (а не наступного).
 *                    Живе МІЖ викликами (стокова поводиться однаково), скидається лише dmrAesInit;
 *   RXMI_LELOCK   -- конвенцію підтверджено в цьому виклику (збіг із якорем) або вже було перебирання MI:
 *                    далі не вчимося, бо зсунутий на крок приймач виглядає як «інша конвенція». */
#define RXMI_PISEEDED 0x01
#define RXMI_LECUR    0x02
#define RXMI_LELOCK   0x04
static int           s_rxMiFlags DMR_AES_CCM;
static uint32_t      s_rxPendMi DMR_AES_CCM;     /* непідтверджений кандидат PI, побачений у режимі очікування (див. dmrAesRxPI) */
static uint8_t       s_rxPendKeyId DMR_AES_CCM;
/* Останній зашифрований виклик, який ми НЕ змогли розшифрувати -- щоб інтерфейс міг
 * пояснити оператору, чому тиша, замість того щоб просто мовчати.
 * why: 0 = нема чого показувати, 1 = такого ключа в нас немає, 2 = канал вимагає інший ключ. */
static uint8_t       s_rxDeniedKeyId DMR_AES_CCM;
static uint8_t       s_rxDeniedWhy   DMR_AES_CCM;
static uint8_t       s_rxPendValid DMR_AES_CCM;  /* 1 = s_rxPendMi/s_rxPendKeyId містять кандидата, що чекає підтвердження */

/* Shared scratch for the (non-reentrant, foreground-only) key-store helpers. One
 * buffer instead of three per-function statics keeps CCM usage down. */
static uint8_t       s_aesBlk[AESK_BLOCK_LEN] DMR_AES_CCM;   /* CCM-OK(чернетка: кожен шлях спершу заповнює її з флеша/з ключа, лише потім читає) */
static uint32_t      s_txPiMi DMR_AES_CCM;   /* MI to advertise in the PI header (the call's initial MI) */
static uint8_t       s_txKeyId DMR_AES_CCM;  /* selected TX key (AESK header byte 5); 0 = enc TX off */
static uint32_t      s_txFrameCnt DMR_AES_CCM; /* free-running encoded voice frame index (encode==transmit order) */
static int           s_txIvReady DMR_AES_CCM;  /* 0 = generate IV from s_tx.mi on the next encoded frame */
static uint32_t      s_txNextMi DMR_AES_CCM;   /* LFSR-advanced MI for the next TX superframe */
static uint8_t       s_txFrag[7][3] DMR_AES_CCM; /* Late-Entry MI fragment nibbles for the call (vc 1..6, cw 0..2) */
/* AES-fix2: фаза шифрування TX = позиція burst в ЕФІРІ, а не порядок кодування. Коли черга кодувальника порожня (<3 кадрів),
 * HR-C6000.c шле в ефір SILENCE_AUDIO, який НЕ проходив через dmrAesTxCodecFrame, -- ефірна позиція просунулась на 3 кадри,
 * лічильник кодувальника ні. dmrAesTxSkipBurst() (ISR) лише рахує такі burst-и; застосовує їх кодувальник на початку наступного
 * dmrAesTxCodecFrame (див. txApplySkipped). Два лічильники з ОДНИМ записувачем кожен -- гонки немає й без вимкнення переривань:
 * s_txSkipIsr пише лише ISR, s_txSkipSeen -- лише кодувальник; різниця (mod 256) = ще не врахованих тихих burst-ів. */
static volatile uint8_t s_txSkipIsr  DMR_AES_CCM;
static volatile uint8_t s_txSkipSeen DMR_AES_CCM;
static uint8_t       s_rxSilentBlk DMR_AES_CCM;  /* AES-fix2 B3: 1, поки codecDecode обробляє блок канонічної тиші (розшифровку пропускаємо) */

/* Zero the AES state at boot. REQUIRED: this state lives in .ccmram, which the
 * startup code does NOT initialize (it only copies .data and zeroes .bss), so at
 * power-on s_keysLoaded / s_rxActive / s_keys etc. are garbage — which leaves keys
 * unloaded and the decrypt stream falsely "active", producing garbled encrypted RX.
 * Standard OpenGD77 .ccmram vars tolerate this (all write-before-read); ours don't. */
void dmrAesInit(void)
{
    memset(&s_rx, 0, sizeof s_rx);
    memset(&s_tx, 0, sizeof s_tx);
    s_rxOff = s_txOff = 0;
    s_rxActive = s_txActive = s_keysLoaded = 0;
    s_rxBurstBase = 0;
    s_rxBurstEnc = 0;
    s_rxIvReady = 0;
    s_rxLastSeq = -1;
    s_rxNextMi = 0;
    s_rxInitMi = 0;
    memset(s_rxFrag, 0, sizeof s_rxFrag);
    s_rxKeyId = 0;
    /* типова конвенція late entry на прийомі збігається з тим, що передає ЦЯ збірка (так наша <-> наша
     * працює навіть у швидкому виклику без PI, де вчитись нема з чого); PI-якір її перевчить */
    s_rxMiFlags = 0;
    s_rxPendMi = 0;
    s_rxPendKeyId = 0;
    s_rxDeniedKeyId = 0;
    s_rxDeniedWhy = 0;
    s_rxPendValid = 0;
    s_txPiMi = 0;
    s_txKeyId = 0;
    s_txFrameCnt = 0;
    s_txIvReady = 0;
    s_txNextMi = 0;
    memset(s_txFrag, 0, sizeof s_txFrag);
    s_txSkipIsr = 0;
    s_txSkipSeen = 0;
    s_rxSilentBlk = 0;
    dmr_aes_clear_keys();   /* zeroes the s_keys/s_have store in dmr_aes.c */
}

/* ---- stock key-table wrap + entry access (foreground/main-loop only) --------
 * All of these run in the UI/main-loop or CPS thread context (never an ISR): they
 * touch SPI flash (SPI_Flash_write uses osDelay) and reuse the shared s_aesBlk
 * scratch, matching the existing non-reentrant key-store helpers. */

/* Byte-reverse key32 then AES-256-ECB-ENCRYPT the two halves under keyA/keyB. */
static void stockWrapKey(const uint8_t *key32, uint8_t *wrapped32)
{
    for (int i = 0; i < 32; i++) { wrapped32[i] = key32[31 - i]; }
    aes256_ecb_encrypt(s_stockKeyA, wrapped32);
    aes256_ecb_encrypt(s_stockKeyB, wrapped32 + 16);
}

/* Inverse of stockWrapKey: ECB-DECRYPT the halves under keyA/keyB, then un-reverse. */
static void stockUnwrapKey(const uint8_t *wrapped32, uint8_t *key32)
{
    uint8_t tmp[32];
    memcpy(tmp, wrapped32, 16);
    memcpy(tmp + 16, wrapped32 + 16, 16);
    aes256_ecb_decrypt(s_stockKeyA, tmp);
    aes256_ecb_decrypt(s_stockKeyB, tmp + 16);
    for (int i = 0; i < 32; i++) { key32[i] = tmp[31 - i]; }
}

/* A key is "present" (a real, usable key) unless it is all-zero or the stock BLANK
 * sentinel — both of which a stock radio leaves in an unset slot. */
static int stockKeyIsPresent(const uint8_t *key32)
{
    static const uint8_t zero[32] = { 0 };
    if (memcmp(key32, zero, 32) == 0) { return 0; }
    if (memcmp(key32, s_stockBlankKey, 32) == 0) { return 0; }
    return 1;
}

/* Default UTF-16LE slot name = decimal keyId ("1".."15"), matching stock defaults. */
static void stockDefaultName(uint8_t keyId, uint8_t *name32)
{
    char dec[4];
    int n = 0;
    if (keyId >= 10) { dec[n++] = (char)('0' + keyId / 10); }
    dec[n++] = (char)('0' + keyId % 10);
    memset(name32, 0, 32);
    for (int i = 0; i < n; i++) { name32[i * 2] = (uint8_t)dec[i]; name32[i * 2 + 1] = 0; }
}

/* Read + unwrap one stock table entry into keyOut[32]. Returns 1 iff the slot holds
 * a present (non-blank) AES-256 key. Uses s_aesBlk as the entry scratch. */
static int stockKeyRead(uint8_t keyId, uint8_t *keyOut)
{
    uint8_t *e = s_aesBlk;
    if (!SPI_Flash_read(stockKeyEntryAddr(keyId), e, STOCK_KEY_ENTRY_LEN)) { return 0; }
    if ((e[STOCK_KEY_TYPE_OFF] != STOCK_KEY_TYPE_AES256) &&
        (e[STOCK_KEY_TYPE_OFF] != STOCK_KEY_TYPE_AES256B)) { return 0; }
    stockUnwrapKey(e + STOCK_KEY_KEY_OFF, keyOut);
    return stockKeyIsPresent(keyOut);
}

/* Write one stock table entry: type = AES-256, name (preserved if the slot already
 * had one, else default), the wrapped key, pad = 0. Returns 1 on success. */
static int stockKeyWrite(uint8_t keyId, const uint8_t *key32)
{
    uint8_t *e = s_aesBlk;
    uint8_t  name[32];
    int      haveName;
    if (!SPI_Flash_read(stockKeyEntryAddr(keyId), e, STOCK_KEY_ENTRY_LEN)) { return 0; }
    haveName = ((e[STOCK_KEY_TYPE_OFF] == STOCK_KEY_TYPE_AES256) ||
                (e[STOCK_KEY_TYPE_OFF] == STOCK_KEY_TYPE_AES256B)) &&
               (e[STOCK_KEY_NAME_OFF] != 0x00) && (e[STOCK_KEY_NAME_OFF] != 0xFF);
    memcpy(name, e + STOCK_KEY_NAME_OFF, 32);
    memset(e, 0, STOCK_KEY_ENTRY_LEN);
    e[STOCK_KEY_TYPE_OFF] = STOCK_KEY_TYPE_AES256;
    if (haveName) { memcpy(e + STOCK_KEY_NAME_OFF, name, 32); }
    else          { stockDefaultName(keyId, e + STOCK_KEY_NAME_OFF); }
    stockWrapKey(key32, e + STOCK_KEY_KEY_OFF);
    return SPI_Flash_write(stockKeyEntryAddr(keyId), e, STOCK_KEY_ENTRY_LEN) ? 1 : 0;
}

#if defined(AES_KEY_NAMES_ENABLED)
/* R64C: ім'я слота ключа -- поле імені (UTF-16LE, 32 Б, зсув 4) того самого стокового запису; стокова CPS показує те саме ім'я. Перетворення cp1251 <-> UTF-16LE --
 * functions/aes_key_name.c (тестується на хості). Нової статичної пам'яті нема: буфери на стеку (до ~70 Б). */
int dmrAesKeyNameGet(uint8_t keyId, char *out)
{
    uint8_t head[STOCK_KEY_KEY_OFF];   /* тип + поле імені */
    out[0] = 0;
    if ((keyId < STOCK_KEY_MIN_ID) || (keyId > STOCK_KEY_MAX_ID)) { return 0; }
    if (!SPI_Flash_read(stockKeyEntryAddr(keyId), head, sizeof head)) { return 0; }
    if ((head[STOCK_KEY_TYPE_OFF] != STOCK_KEY_TYPE_AES256) &&
        (head[STOCK_KEY_TYPE_OFF] != STOCK_KEY_TYPE_AES256B)) { return 0; }
    if (aesNameIsDefault(keyId, head + STOCK_KEY_NAME_OFF)) { return 0; }
    return (aesNameFromField(head + STOCK_KEY_NAME_OFF, out) != 0U) ? 1 : 0;
}

int dmrAesKeyNameSet(uint8_t keyId, const char *cp1251)
{
    uint8_t head[STOCK_KEY_KEY_OFF];
    uint8_t want[AESN_FIELD_LEN];
    if ((keyId < STOCK_KEY_MIN_ID) || (keyId > STOCK_KEY_MAX_ID) || (cp1251 == NULL)) { return 0; }
    if (!SPI_Flash_read(stockKeyEntryAddr(keyId), head, sizeof head)) { return 0; }
    if ((head[STOCK_KEY_TYPE_OFF] != STOCK_KEY_TYPE_AES256) &&
        (head[STOCK_KEY_TYPE_OFF] != STOCK_KEY_TYPE_AES256B))
    {
        /* Слот ще не в таблиці (стерта флеш): створюємо порожній стоковий слот, як це робить «Очистити». */
        if (!stockKeyWrite(keyId, s_stockBlankKey)) { return 0; }
        if (!SPI_Flash_read(stockKeyEntryAddr(keyId), head, sizeof head)) { return 0; }
    }
    if (aesNameToField(cp1251, want) == 0U) { stockDefaultName(keyId, want); }   /* порожнє ім'я = стандартне «keyId» */
    if (memcmp(head + STOCK_KEY_NAME_OFF, want, AESN_FIELD_LEN) == 0) { return 1; }   /* вже саме це -- флеш не зношуємо */
    if (!SPI_Flash_write(stockKeyEntryAddr(keyId) + STOCK_KEY_NAME_OFF, want, AESN_FIELD_LEN)) { return 0; }
    if (!SPI_Flash_read(stockKeyEntryAddr(keyId) + STOCK_KEY_NAME_OFF, head + STOCK_KEY_NAME_OFF, AESN_FIELD_LEN)) { return 0; }
    return (memcmp(head + STOCK_KEY_NAME_OFF, want, AESN_FIELD_LEN) == 0) ? 1 : 0;
}
#endif /* AES_KEY_NAMES_ENABLED */

/* Load a key straight into RAM (bypasses the flash custom-data store). Marks keys
 * as loaded so the lazy flash-load in dmrAesRxPI won't clear it. For bench use. */
void dmrAesSetKeyRam(uint8_t keyId, const uint8_t *key32)
{
    dmr_aes_set_key(keyId, key32);
    s_keysLoaded = 1;
}

/* Load keys into the RAM store. Key MATERIAL comes from the stock TYT key table in
 * SPI flash (unwrapped per entry); the global TX-key selector comes from the fork's
 * OpenGD77 custom-data AESK header. Called at boot (eager) and after every key edit. */
void dmrAesLoadKeys(void)
{
    uint8_t key[DMR_AES_KEY_BYTES];
    s_keysLoaded = 1;
    dmr_aes_clear_keys();
    s_txKeyId = 0;
    /* TX-key selector (fork-only; no stock equivalent). Read it before the loop below
     * reuses s_aesBlk. Absent block -> selector stays 0 (encrypted TX disabled). */
    if (codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_AES_KEYS, s_aesBlk, AESK_BLOCK_LEN) &&
        (memcmp(s_aesBlk, "AESK", 4) == 0))
    {
        s_txKeyId = s_aesBlk[5];
    }
    for (uint8_t id = STOCK_KEY_MIN_ID; id <= STOCK_KEY_MAX_ID; id++)
    {
        if (stockKeyRead(id, key)) { dmr_aes_set_key(id, key); }
    }
}

uint8_t dmrAesTxKeyId(void)
{
    /* Keys are eager-loaded at boot (applicationMain) and reloaded by the thread-context
     * CPS/menu writers; never lazy-load here — this runs in the HR-C6000 timeslot ISR. */
    return s_txKeyId;
}

int dmrAesSetTxKeyId(uint8_t keyId)
{
    uint8_t *blk = s_aesBlk;
    if (!codeplugGetOpenGD77CustomDataBounded(CODEPLUG_CUSTOM_DATA_TYPE_AES_KEYS, blk, AESK_BLOCK_LEN) || memcmp(blk, "AESK", 4) != 0)
    {
        memset(blk, 0, AESK_BLOCK_LEN); memcpy(blk, "AESK", 4); blk[4] = 1;
    }
    blk[5] = keyId;
    int ok = codeplugSetOpenGD77CustomData(CODEPLUG_CUSTOM_DATA_TYPE_AES_KEYS, blk, AESK_BLOCK_LEN) ? 1 : 0;
    dmrAesLoadKeys();
    return ok;
}

int dmrAesStoreKey(uint8_t keyId, const uint8_t *key32)
{
    if ((keyId < STOCK_KEY_MIN_ID) || (keyId > STOCK_KEY_MAX_ID)) { return 0; }
    int ok = stockKeyWrite(keyId, key32);
    dmrAesLoadKeys();
    return ok;
}

/* Ensure the OpenGD77 custom-data region carries its "OpenGD77" magic, so the
 * codeplugSet/GetOpenGD77CustomData block chain works. Only the TX-key selector
 * (dmrAesSetTxKeyId, AESK header) needs this now — key material lives in the stock
 * table and no longer depends on the OpenGD77 magic. On a radio whose region was
 * never initialized it reads all-0xFF (no magic) and dmrAesSetTxKeyId would
 * silently fail. Writing the 12-byte magic leaves offset 12 onward
 * as a CODEPLUG_CUSTOM_DATA_TYPE_EMPTY (0xFFFFFFFF) block, which the append path
 * then fills. SPI_Flash_write does a read-modify-write of the whole 4 KB sector,
 * so the rest of the region is preserved. MUST run in the UI/main-loop task
 * (SPI_Flash_write uses osDelay) — never from the CPS critical section. */
int dmrAesEnsureCustomDataRegion(void)
{
    uint8_t hdr[12];
    SPI_Flash_read(FLASH_ADDRESS_OFFSET + 0, hdr, 12);
    if (memcmp(hdr, "OpenGD77", 8) == 0) { return 1; }   /* already initialized */
    memcpy(hdr, "OpenGD77", 8);
    hdr[8] = hdr[9] = hdr[10] = hdr[11] = 0xFF;
    return SPI_Flash_write(FLASH_ADDRESS_OFFSET + 0, hdr, 12) ? 1 : 0;
}

/* Clear the stored key for keyId by writing the stock "unset slot" marker (type
 * AES-256, default name, wrapped BLANK key), so a stock radio sees a normal empty
 * slot. Returns 1 on success (incl. nothing to do). */
int dmrAesClearKey(uint8_t keyId)
{
    if ((keyId < STOCK_KEY_MIN_ID) || (keyId > STOCK_KEY_MAX_ID)) { return 1; }
    int ok = stockKeyWrite(keyId, s_stockBlankKey);
    dmrAesLoadKeys();
    return ok;
}

/* Bitmask of stored key ids (bit k set => keyId k has a key), for the menu's
 * set/empty display. Never returns key material. keyId 0 is the "off" sentinel. */
uint16_t dmrAesGetKeyMask(void)
{
    uint8_t  key[DMR_AES_KEY_BYTES];
    uint16_t mask = 0;
    for (uint8_t id = STOCK_KEY_MIN_ID; id <= STOCK_KEY_MAX_ID; id++)
    {
        if (stockKeyRead(id, key)) { mask |= (uint16_t)(1u << id); }
    }
    return mask;
}

/* Гейт RX-детекції: повністю пропускати розпізнавання AES на каналі, де користувач
 * явно поставив "Encrypt TX: Off" у Channel Details (CodeplugChannel_t.encrypt == 0xFF) -
 * той самий канальний байт, який hrc6000ResolveAesTxKeyId() уже враховує для TX.
 * "Off" - це свідома заява "цей канал лише з чистим голосом", тому RX сприймає це
 * буквально й навіть не намагається розпізнати заголовок PI чи MI з late entry на
 * такому каналі. Це прибирає будь-яку можливість, що хибне спрацювання CRC/Golay
 * помилково позначить чистий голос як зашифрований на цьому каналі (див. dmrAesRxPI /
 * dmrAesRxBurst нижче).
 * Компроміс: справді зашифрований трафік, почутий на каналі з позначкою Off, більше не
 * розшифровуватиметься автоматично - якщо на каналі законно можуть з'являтись
 * зашифровані виклики, лишай там Inherit або конкретний ключ, а не Off.
 * Слот читаємо через codeplugChannelGetAesKeySlot(), а не з байта encrypt напряму: на
 * каналі з власним DMR ID той байт зайнятий під ID, і 0xFF там означав би байт ID, а не
 * "Off". Хелпер бере значення з _UNUSED_2 з міткою 0xA0 (див. codeplug.h). */
static int rxChannelAllowsAesDetect(void)
{
    if ((currentChannelData != NULL) &&
        (codeplugChannelGetAesKeySlot(currentChannelData) == 0xFF))
    {
        return 0;
    }
    return 1;
}

/* Слот ключа, ДОЗВОЛЕНИЙ на цьому каналі для прийому.
 *   1..15 -> лише цей keyId; виклик, зашифрований будь-яким іншим ключем, лишається
 *            нерозшифрованим, навіть якщо той ключ у нас завантажений;
 *   0     -> обмеження немає (канал на Inherit): поводимось як раніше -- приймаємо той
 *            keyId, який називає передавач у заголовку PI, якщо він у нас є.
 * Канал, позначений Off, сюди не доходить: його відсікає rxChannelAllowsAesDetect(). */
static uint8_t rxChannelKeyFilter(void)
{
    if (currentChannelData != NULL)
    {
        uint8_t slot = codeplugChannelGetAesKeySlot(currentChannelData);

        if ((slot >= 1) && (slot < DMR_AES_MAX_KEYS)) { return slot; }
    }
    return 0;
}

/* ---- RX --------------------------------------------------------------------
 * The OFB keystream is applied to the 49 DECODED AMBE voice bits (in codecDecode),
 * not the 27 raw FEC octets — validated against DSD-FME (ground truth) on 690 frames.
 * The PI carries the call's CONSTANT initial 32-bit MI; the receiver advances it per
 * superframe via the LFSR. So we seed the MI when it changes (a new call) and advance
 * it on each superframe wrap; the per-frame keystream offset is absolute (seq-based). */
void dmrAesRxPI(const uint8_t *pi, int len)
{
    dmr_pi_t p;
    /* ISR context (HR-C6000 sys-interrupt): never lazy-load keys here — they are
     * eager-loaded at boot. An unloaded store simply yields clear passthrough. */
    if (!s_rxActive && !rxChannelAllowsAesDetect()) { return; }  /* канал позначено Off: тут ніколи не (пере)ініціалізовуємо */
    if (dmr_pi_parse(pi, (size_t)len, &p) && p.valid)
    {
        /* Канал із явно заданим слотом приймає ТІЛЬКИ свій ключ. Заодно це прибирає цілий
         * клас хибних спрацювань: пошкоджений LC, що випадково назвав інший наш ключ, більше
         * не може запустити розшифровку на такому каналі. */
        uint8_t onlyKeyId = rxChannelKeyFilter();

        if ((onlyKeyId != 0) && (p.key_id != onlyKeyId))
        {
            s_rxPendValid = 0;   /* чужий ключ не має лишатись кандидатом на підтвердження */
            if (!s_rxActive) { s_rxDeniedKeyId = p.key_id; s_rxDeniedWhy = 2; }
            return;
        }

        /* Seed only when NOT already active. The per-superframe MI is now driven by the
         * Late-Entry MI read directly from the AMBE bits (dmrAesRxBurst), which tracks the
         * transmitter and jumps immediately on a new call. We must NOT reseed on a chip-LC
         * MI change mid-call: that resets s_rxLastSeq and kills the late-entry wrap-resync,
         * and on a rapid call the HR-C6000 re-feeds the previous call's (laggy) LC. A new
         * call is re-detected via the Voice LC Header reset (dmrAesRxEnd) + the late entry. */
        if (!s_rxActive)
        {
            /* Вимагаємо ОДНАКОВИЙ (keyId, MI) на двох поспіль CRC-валідних LC, перш ніж
             * довіряти цьому настільки, щоб почати розшифровку. dmrAesRxPI отримує КОЖЕН
             * CRC-валідний LC, який читає чип (заголовок voice LC, termination LC, вбудовані
             * фрагменти talker-alias/GPS - див. hrc6000HandleLCData), а dmr_pi_parse
             * перевіряє лише 2 сигнатурні байти й збіг key_id із завантаженими слотами.
             * На слабкому/зашумленому сигналі пошкоджений по бітах LC усе ще може пройти
             * (короткий) CRC чипа й, зрідка, випадково потрапити саме в ці кілька байтів -
             * раніше це миттєво вмикало розшифровку й накладало keystream (XOR) на інакше
             * ЧИСТИЙ голос до кінця прийому (саме про це були повідомлення "хрипить ніби
             * зашифроване й не декодується" на явно незашифрованому трафіку).
             *
             * Справжній заголовок PI чип повторно видає вже на наступному прочитанні LC,
             * поки реально зашифрований виклик щойно починається (див. коментар про
             * late entry нижче: "чип повторно видає той самий PI-LC кожен burst протягом
             * виклику"), тому справжній виклик завжди підтверджується за ще один цикл LC -
             * це один додатковий burst, десятки мс, непомітно на слух. Одноразове хибне
             * спрацювання CRC на випадковому пошкодженні бітів практично ніколи не повторює
             * той самий keyId+MI на наступному прочитанні, тому тут воно відхиляється, а не
             * приймається з першого разу. Це не стосується шляху bootstrap із late entry
             * нижче (dmrAesRxBurst), у якого вже є власна логіка самокорекції для швидких
             * повторних натискань PTT, для яких чип узагалі не видає PI-LC. */
            if (s_rxPendValid && s_rxPendKeyId == p.key_id && s_rxPendMi == p.mi)
            {
                s_rxActive = (dmr_aes_rx_init(&s_rx, &p) == 0);  /* load key for keyId + seed MI */
                if (!s_rxActive) { s_rxDeniedKeyId = p.key_id; s_rxDeniedWhy = 1; }
                if (s_rxActive)
                {
                    s_rxInitMi = p.mi;
                    s_rxKeyId = p.key_id;  /* remember for late-entry bootstrap of a later rapid call */
                    /* chip PI-LC seed: є якір MI. Конвенцію late entry (RXMI_LECUR) зберігаємо, LELOCK скидаємо */
                    s_rxMiFlags = (s_rxMiFlags & RXMI_LECUR) | RXMI_PISEEDED;
                    s_rxIvReady = 0;     /* generate IV from the seeded MI on the next burst */
                    s_rxLastSeq = -1;
                }
                s_rxPendValid = 0;   /* кандидата спожито в будь-якому разі */
            }
            else
            {
                s_rxPendKeyId = p.key_id;
                s_rxPendMi = p.mi;
                s_rxPendValid = 1;    /* очікує підтвердження на наступному CRC-валідному LC */
            }
        }
    }
}
/* Called per voice burst from the HR-C6000 ISR. seq is the 1..6 burst sequence
 * (A..F); each burst carries 3 AMBE frames, 6 bursts = one 18-frame superframe. */
void dmrAesRxBurst(int seq)
{
    /* Guard the burst sequence (1..6 = A..F, raw rxDataType&7 from the chip). A stray 0
     * fakes a superframe wrap (advancing the MI mid-stream); a 7 sets an out-of-range
     * keystream base. Matches the same guard in dmrAesRxLateEntry. */
    if (seq < 1 || seq > 6) { return; }
    int wrapped = (s_rxLastSeq >= 0 && seq < s_rxLastSeq);

    if (s_rxActive && !s_rxIvReady)
    {
        /* First burst after a PI (re)seed: generate the IV for the CURRENT superframe from
         * s_rx.mi. Works whether we joined at burst A or mid-superframe (the absolute
         * seq-based offset below covers the partial superframe). */
        dmr_lfsr128d(s_rx.mi, s_rx.iv, &s_rxNextMi);
        s_rxIvReady = 1;
    }
    else if (wrapped)
    {
        /* Superframe boundary. Decode the Late-Entry MI assembled from the AMBE bits of the
         * just-completed superframe (Golay(24,12)+CRC4 over ambe_fr[3][0..3], like dsd-fme).
         * Стандартно воно несе MI НАСТУПНОГО суперфрейму (look-ahead) == MI, у який ми входимо
         * зараз, == передбачення самопросування LFSR (s_rxNextMi) на тривалому виклику. Нижче
         * leNext -- те саме значення незалежно від конвенції передавача (див. RXMI_LECUR).
         * Виклик, піднятий late entry (чип PI-LC не віддав), приймає розбіжне MI одразу; виклик,
         * засіяний PI, -- за правилами підтвердження в гілці «активний» нижче. Прогноз просувається
         * кожен суперфрейм навіть у простої, тож MI нового виклику видно, щойно він декодується. */
        uint32_t leMi;
        uint8_t  ivTmp[16];   /* лише приймач результату dmr_lfsr128d: тут потрібен next_mi, а не IV */
        int leok = dmr_le_mi_decode(s_rxFrag, &leMi);
        /* AES-fix1: конвенція late entry. Стандартна (look-ahead): слова передавача кажуть MI НАСТУПНОГО
         * суперфрейму == s_rxNextMi. Альтернативна («поточний», можливо,
         * в інших радіостанцій): слова кажуть MI суперфрейму, що ЩОЙНО скінчився == s_rx.mi. Вчимося лише з виклику,
         * засіяного PI (там s_rx.mi/s_rxNextMi прив'язані до MI з заголовка), і лише до першого збігу:
         * збіг 32-бітного MI з одним із двох передбачень випадковим бути не може. */
        if (leok && s_rxActive && (s_rxMiFlags & RXMI_PISEEDED) && !(s_rxMiFlags & RXMI_LELOCK))
        {
            if (leMi == s_rxNextMi)      { s_rxMiFlags = (s_rxMiFlags & ~RXMI_LECUR) | RXMI_LELOCK; }
            else if (leMi == s_rx.mi)    { s_rxMiFlags |= (RXMI_LECUR | RXMI_LELOCK); }
        }
        /* leNext -- MI наступного суперфрейму за словами передавача, незалежно від конвенції */
        uint32_t leNext = leMi;
        if (leok && (s_rxMiFlags & RXMI_LECUR)) { dmr_lfsr128d(leMi, ivTmp, &leNext); }
        int diverge = (leok && (leNext != s_rxNextMi));
        uint32_t mi = diverge ? leNext : s_rxNextMi;
        if (!s_rxActive)
        {
            /* BOOTSTRAP швидкого виклику: тільки late entry, що РОЗХОДИТЬСЯ з поточним станом,
             * позначає справді новий виклик, а не залишковий потік попереднього виклику, який
             * чип може ще й далі подавати. Повторно використовуємо keyId попереднього виклику
             * (швидкі виклики зазвичай ділять канал/ключ); інакше - будь-який завантажений ключ.
             * Гейтиться через rxChannelAllowsAesDetect(): цей шлях виконується кожен суперфрейм
             * (~360 мс) для БУДЬ-ЯКОГО прийому на БУДЬ-ЯКОМУ каналі, зашифрованому чи ні,
             * читаючи прямо з сирих бітів AMBE - це найбільше вікно ризику хибного спрацювання
             * Golay+CRC4 на слабкому/зашумленому сигналі. Канал із позначкою "Off" ніколи цього
             * не пробує, так само як і dmrAesRxPI вище. */
            int act = 0;
            if (diverge && rxChannelAllowsAesDetect())
            {
                dmr_pi_t p;
                p.alg_id = DMR_ALG_AES256; p.mfid = DMR_MFID_DMRA;
                uint8_t onlyKeyId = rxChannelKeyFilter();

                p.key_id = (onlyKeyId != 0) ? onlyKeyId : s_rxKeyId; p.mi = leNext; p.valid = 1;
                act = (dmr_aes_rx_init(&s_rx, &p) == 0);   /* sets s_rx.mi = leNext + loads key */
                /* Здогадка "візьмемо перший завантажений ключ" лишається тільки для каналів
                 * без заданого слота. Там, де слот заданий, вгадувати нічого: або наш ключ,
                 * або взагалі не розшифровуємо. */
                if (!act && (onlyKeyId == 0)) { int fk = dmr_aes_first_keyid(); if (fk >= 0) { p.key_id = (uint8_t)fk; act = (dmr_aes_rx_init(&s_rx, &p) == 0); } }
                if (act)
                {
                    s_rxActive = 1; s_rxInitMi = leNext; s_rxKeyId = s_rx.key_id;
                    /* без якоря PI: PISEEDED=0, LELOCK=1 (навчання з нього було б хибним), LECUR зберігаємо */
                    s_rxMiFlags = (s_rxMiFlags & RXMI_LECUR) | RXMI_LELOCK;
                    s_rxPendValid = 0;   /* поле кандидата PI тут не мусить містити сміття: далі його читає гілка «активний» */
                }
            }
            if (!act) { s_rx.mi = mi; }   /* rx_init already set s_rx.mi = leNext when act; else keep predicting */
            dmr_lfsr128d(s_rx.mi, s_rx.iv, &s_rxNextMi);  /* IV for the entering superframe (used once active) */
            s_rxIvReady = 1;
        }
        else
        {
            /* AES-fix1: РЕСИНХРОНІЗАЦІЯ ПО MI. Стокова шле MI у кожному суперфреймі, і біти захищені
             * (Golay(24,12) по трьох кодових словах + CRC4), тому слово, що пройшло перевірку, надійне,
             * а ось ІГНОРУВАТИ його -- значить розійтися назавжди після першого ж пропущеного суперфрейму
             * (самопросування LFSR не знає, що суперфрейм пропущено; саме так звук пропадав на 5-35 с).
             * Правила прийняття розбіжного MI (leNext != очікуваного):
             *   - виклик підняло late entry (без якоря PI): приймаємо одразу, як і раніше -- самокоригується;
             *   - виклик засіяно PI: приймаємо, лише коли
             *       (1) leNext == dmr_lfsr128d(s_rxNextMi) -- пропущено рівно ОДИН суперфрейм
             *           (випадковий збіг 32 біт після Golay+CRC4 практично неможливий), або
             *       (2) leNext збігається з s_rxPendMi -- кандидатом, що його ми запам'ятали на
             *           попередньому суперфреймі (як MI, який ТРЕБА побачити, якщо потік справді інший).
             *           Це «двічі поспіль» у сенсі «два узгоджені між собою суперфрейми, що не
             *           узгоджуються з нами»: буквально однакового MI двічі бути не може, бо LFSR
             *           рухає його щосуперфрейму. Випадкове спрацювання CRC4 двічі поспіль ще й
             *           у правильній послідовності нереальне.
             *     Поодинокий розбіжний MI лише запам'ятовується (s_rxPendMi) і НЕ застосовується. */
            int adopt = 0;
            if (diverge)
            {
                if (!(s_rxMiFlags & RXMI_PISEEDED))
                {
                    adopt = 1;
                }
                else
                {
                    uint32_t ahead;
                    dmr_lfsr128d(s_rxNextMi, ivTmp, &ahead);
                    if (leNext == ahead)
                    {
                        adopt = 1;
                    }
                    else if (s_rxPendValid && (leNext == s_rxPendMi))
                    {
                        adopt = 1;
                    }
                    else
                    {
                        /* кандидат: якщо потік справді інший, на наступному суперфреймі ми побачимо саме це */
                        uint32_t cand;
                        dmr_lfsr128d(leNext, ivTmp, &cand);
                        s_rxPendMi = cand; s_rxPendValid = 1;
                    }
                }
            }
            else if (s_rxPendValid)
            {
                /* збіг із власним передбаченням (або late entry не прочитано): кандидат або марний,
                 * або лишається чинним -- у другому разі просуваємо його разом із потоком */
                if (leok) { s_rxPendValid = 0; }
                else { uint32_t nx; dmr_lfsr128d(s_rxPendMi, ivTmp, &nx); s_rxPendMi = nx; }
            }
            if (adopt)
            {
                s_rxInitMi = leNext;
                s_rxPendValid = 0;
                s_rxMiFlags |= RXMI_LELOCK;   /* після перебирання MI конвенцію вже не вчимо */
            }
            s_rx.mi = adopt ? leNext : s_rxNextMi;
            dmr_lfsr128d(s_rx.mi, s_rx.iv, &s_rxNextMi);
        }
    }

    if (wrapped || s_rxLastSeq < 0) { memset(s_rxFrag, 0, sizeof s_rxFrag); } /* new superframe */
    s_rxLastSeq = seq;
    s_rxBurstEnc = s_rxActive ? 1 : 0;
    s_rxBurstBase = (size_t)((seq >= 1 ? seq - 1 : 0)) * (3 * 56);  /* frame 0 of this burst */
}
/* Read the Late-Entry MI nibbles from one received voice burst's 3 AMBE codewords and
 * store them for the superframe MI decode. Called per burst (seq 1..6) from the ISR with
 * the 27-byte AMBE (3 x 9-byte OTA codewords). The 4 MI bits are OTA bits 71/67/63/59 of
 * each codeword (= ambe_fr[3][0..3]) — the same bits dmrAesTxStuffMI writes on TX. Collected
 * for EVERY burst (not gated on an active decrypt) so a rapid new call can be bootstrapped. */
void dmrAesRxLateEntry(int seq, const uint8_t *ambe27)
{
    if (seq < 1 || seq > 6) { return; }
    for (int cw = 0; cw < 3; cw++)
    {
        const uint8_t *c = ambe27 + cw * 9;        /* one 9-byte (72-bit) codeword */
        uint8_t nib = (uint8_t)(((c[8] & 0x01) << 3) |   /* OTA bit 71 */
                                ((c[8] & 0x10) ? 0x04 : 0) |  /* OTA bit 67 */
                                ((c[7] & 0x01) << 1) |        /* OTA bit 63 */
                                ((c[7] & 0x10) ? 0x01 : 0));  /* OTA bit 59 */
        s_rxFrag[seq][cw] = nib;
    }
}
/* Called per decoded AMBE frame from codecDecode (idxInBurst 0..2). Applies the
 * OFB keystream to the 49-bit decoded voice vector in place. */
void dmrAesRxCodecFrame(uint16_t *b49, int idxInBurst)
{
    if (!s_rxActive || !s_rxBurstEnc) { return; }
    if (s_rxSilentBlk) { return; }   /* AES-fix2 B3: канонічна тиша йде незашифрованою; фаза RX прив'язана до seq, а не до лічильника, тож нічого не збивається */
    dmr_aes_voice_frame(&s_rx, b49, s_rxBurstBase + (size_t)idxInBurst * 56);
}
/* AES-fix2 B3: чи є 27-байтний блок прийнятого AMBE канонічною тишею (silence27 -- той самий SILENCE_AUDIO, що його шле
 * HR-C6000.c; своєї копії тут нема). Порівняння з маскою на 4 біти late entry кожного кодового слова (OTA-біти 71/67/63/59 =
 * c[8]&0x11 та c[7]&0x11): стокова може класти туди шматки MI навіть у тихий кадр, і тоді точний збіг байтів не спрацював би. */
int dmrAesRxIsSilence(const uint8_t *blk27, const uint8_t *silence27)
{
    for (int i = 0; i < DMR_AMBE_BURST; i++)
    {
        uint8_t m = ((i % 9) == 7 || (i % 9) == 8) ? 0xEEu : 0xFFu;
        if ((blk27[i] & m) != (silence27[i] & m)) { return 0; }
    }
    return 1;
}
/* Виставляється HR-C6000.c перед codecDecode блоку й знімається одразу після нього (той самий потік, ISR сюди не пише). */
void dmrAesRxSilentBlock(int silent) { s_rxSilentBlk = silent ? 1 : 0; }
void dmrAesRxEnd(void) { s_rxActive = 0; s_rxBurstEnc = 0; s_rxPendValid = 0; }

/* R98-FIX2 Е: перенастроювання приймача на ІНШИЙ канал (картки A <-> B режиму «Подвійний прийом»). Окрім кінця виклику (dmrAesRxEnd) скидає стан, що міг лишитись
 * від попереднього каналу й вплинути на наступний: s_rxKeyId (ключ останнього успішного виклику -- запасний варіант bootstrap із late entry на каналі БЕЗ власного слота),
 * кандидат PI (s_rxPendMi / s_rxPendKeyId) і діагностику «відмовлено». Ключ ФІЛЬТРА каналу тут не зберігається -- він читається з currentChannelData
 * у момент кожного PI/late entry (rxChannelKeyFilter), тож іде за каналом сам. Нових змінних нема. Лише зі збіркою ENABLE_DUAL_CHANNEL. */
#if defined(ENABLE_DUAL_CHANNEL) && defined(LANGUAGE_BUILD_UKRAINIAN) && defined(PLATFORM_MDUV380)   /* = DUAL_CHANNEL_ENABLED (functions/dual_channel.h) */
void dmrAesRxRetune(void)
{
    s_rxActive = 0;
    s_rxBurstEnc = 0;
    s_rxPendValid = 0;
    s_rxKeyId = 0;
    s_rxPendMi = 0;
    s_rxPendKeyId = 0;
    s_rxDeniedKeyId = 0;
    s_rxDeniedWhy = 0;
}
#endif
/* 1, поки триває розшифрування поточного виклику (дзеркально до s_txActive/dmrAesTxActive).
 * Лише для UI: menuAESKeys/uiUtilities опитують це, щоб показати живу позначку "виклик зашифровано". */
int dmrAesRxActive(void) { return s_rxActive; }

/* Одноразове читання: віддає причину невдалої розшифровки й одразу скидає її, щоб той самий
 * виклик не показувався двічі. Викликається з потоку інтерфейсу, пише лише сюди. */
int dmrAesRxDenied(uint8_t *keyId, uint8_t *why)
{
    if (s_rxDeniedWhy == 0) { return 0; }
    if (keyId != NULL) { *keyId = s_rxDeniedKeyId; }
    if (why != NULL)   { *why = s_rxDeniedWhy; }
    s_rxDeniedWhy = 0;
    return 1;
}

/* ---- TX (mirror of RX: encrypt the 49 AMBE params at the codec layer) ---- */
void dmrAesTxStart(uint8_t keyId, uint32_t miSeed)
{
    /* ISR context (HR-C6000 timeslot interrupt): keys are eager-loaded at boot; never
     * do the blocking SPI-flash load here. Unloaded -> dmr_aes_tx_init fails -> clear TX. */
    s_txActive = (dmr_aes_tx_init(&s_tx, DMR_ALG_AES256, keyId, miSeed) == 0); /* sets s_tx.mi = miSeed */
    s_txOff = 0;
    s_txPiMi = miSeed;     /* the call's CONSTANT initial MI: advertised for late entry, advanced by RX */
    s_txFrameCnt = 0;
    s_txIvReady = 0;
    memset(s_txFrag, 0, sizeof s_txFrag);  /* built per-superframe in dmrAesTxCodecFrame (conveys the NEXT MI) */
    s_txSkipSeen = s_txSkipIsr;            /* AES-fix2: тихі burst-и до цього виклику не рахуються */
}
/* AES-fix1 A2: у late entry передаємо MI НАСТУПНОГО суперфрейму (look-ahead, s_txNextMi) -- так розуміє заводська TYT.
 * Наш приймач розуміє обидві конвенції (RXMI_LECUR). */
#define TX_CONVEY_MI (s_txNextMi)
/* AES-fix2 B1: у ефір пішов burst тиші (SILENCE_AUDIO), якого кодувальник не шифрував, -- ефірна позиція просунулась на 3 кадри
 * ключового потоку, а s_txFrameCnt ні. Викликається З ISR (HR-C6000.c, DMR_STATE_TX_2, гілка «черга < 3 кадрів») лише при
 * активній шифрованій передачі. Тут тільки лічильник: самі s_txFrameCnt/MI/s_txFrag належать кодувальнику (інша задача), і
 * зміна їх з ISR посеред dmrAesTxCodecFrame..dmrAesTxStuffMI зіпсувала б (vc,cw) кадру, що саме кодується. Застосовує
 * зібране txApplySkipped() на початку наступного dmrAesTxCodecFrame.
 *
 * ЧОМУ це безпечно для наступних кадрів, а не для всіх: «<3 кадрів у черзі» -- не те саме, що «черга порожня». Якщо там лишилось
 * 1-2 вже зашифровані кадри, вони за правилом черги підуть у НАСТУПНИЙ burst, тобто на 3 кадри пізніше, ніж їхня фаза шифрування
 * (їх уже не перешифрувати: відкритого тексту нема) -- це до двох кадрів (<= 40 мс) на кожен underrun. Усі кадри, що кодуються
 * ПІСЛЯ цього виклику, дістають фазу з урахуванням тихого burst-а й лягають в ефір правильно. Нічого тут «не спрощувати»:
 * прибрати цей виклик -- це повернути зсув на 3 кадри на КОЖЕН PTT (перший голосовий burst майже завжди тиша). */
void dmrAesTxSkipBurst(void)
{
#ifndef AES_TX_PHASE_FIX_OFF   /* лише для тесту test_aes_txphase_nofix: без фіксу тест мусить знайти зсув */
    if (!s_txActive) { return; }
    s_txSkipIsr = (uint8_t)(s_txSkipIsr + 1u);
#endif
}
/* Застосувати накопичені тихі burst-и (по 3 кадри кожен): s_txFrameCnt += 3*k, і якщо при цьому пройдено межу(і) 18 кадрів --
 * просунути MI рівно стільки разів, скільки меж пропущено (рівно те, що dmrAesTxCodecFrame робить на межі). Викликається лише
 * з dmrAesTxCodecFrame, тобто з контексту кодувальника. */
static void txApplySkipped(uint32_t frames)
{
    uint32_t old = s_txFrameCnt, nw = old + frames;
    s_txFrameCnt = nw;
    if (!s_txIvReady || old == 0)
    {
        /* жоден кадр ще не кодувався: перший dmrAesTxCodecFrame візьме IV від s_tx.mi -- тож це має бути MI суперфрейму
         * нового кадру. s_tx.mi зараз = MI суперфрейму old/18 (на старті old=0 -> початковий MI з PI), тому кроків
         * рівно nw/18 - old/18 (кілька викликів поспіль не задвоюють кроки) */
        for (uint32_t n = nw / 18 - old / 18; n > 0; n--)
        {
            uint8_t iv[16]; uint32_t nx;
            dmr_lfsr128d(s_tx.mi, iv, &nx);
            s_tx.mi = nx;
        }
        return;
    }
    /* s_tx.mi -- MI суперфрейму останнього закодованого кадру (old-1). Перед кодуванням кадру nw потрібен MI суперфрейму кадру
     * nw-1: кадр nw, якщо nw%18==0, сам зробить крок на межі. Кадр на межі, який ми перестрибнули, самого кроку не зробить. */
    uint32_t steps = (nw - 1) / 18 - (old - 1) / 18;
    if (steps == 0) { return; }
    for (; steps > 0; steps--)
    {
        s_tx.mi = s_txNextMi;
        dmr_lfsr128d(s_tx.mi, s_tx.iv, &s_txNextMi);
    }
    dmr_le_mi_build(TX_CONVEY_MI, s_txFrag);
}
int dmrAesTxBuildPI(uint8_t *piOut7)   /* build PI header LC to emit at call start / late entry */
{
    if (!s_txActive) { return 0; }
    dmr_pi_build(DMR_ALG_AES256, s_tx.key_id, s_txPiMi, piOut7);
    return 7;
}
/* Encrypt one encoded voice frame's 49 AMBE params in place, during codecEncodeBlock
 * (after AMBE_ENCODE, before AMBE_ENCODE_ECC). The encode order equals the transmit
 * order, so a free-running frame counter gives the superframe position: IV=lfsr(MI),
 * MI advances each 18-frame superframe, offset=(frame%18)*56, silence frames skipped —
 * exactly what the receiver (a stock TYT, or our own RX) expects. */
void dmrAesTxCodecFrame(uint16_t *b49)
{
    if (!s_txActive) { return; }
    {   /* AES-fix2: врахувати тихі burst-и, що пішли в ефір, поки ми кодували (див. dmrAesTxSkipBurst) */
        uint8_t isr = s_txSkipIsr;
        uint8_t d = (uint8_t)(isr - s_txSkipSeen);
        if (d != 0) { s_txSkipSeen = isr; txApplySkipped(3u * (uint32_t)d); }
    }
    if (!s_txIvReady)
    {
        dmr_lfsr128d(s_tx.mi, s_tx.iv, &s_txNextMi);
        /* LOOK-AHEAD conveyance: the receiver assembles the late-entry MI over a whole
         * superframe and applies it (as the IV) to the NEXT superframe — DSD-FME dmr_le.c
         * assembles at vc==6, then LFSR128d packs aes_iv and that drives the next superframe;
         * the HR-C6000 chip path mirrors this. So we encrypt THIS superframe with LFSR(s_tx.mi)
         * but must convey s_txNextMi (the NEXT superframe's MI), so the receiver's IV for the
         * next superframe == our encryption IV for the next superframe. (Conveying s_tx.mi here
         * decodes one superframe early -> garble; confirmed on-air via the constant-plaintext
         * diagnostic = encryption ran one LFSR step ahead of the conveyed MI.) */
        dmr_le_mi_build(TX_CONVEY_MI, s_txFrag);
        s_txIvReady = 1;
    }
    else if ((s_txFrameCnt % 18) == 0)
    {
        s_tx.mi = s_txNextMi;
        dmr_lfsr128d(s_tx.mi, s_tx.iv, &s_txNextMi);
        dmr_le_mi_build(TX_CONVEY_MI, s_txFrag);   /* look-ahead: MI наступного суперфрейму */
    }
    dmr_aes_voice_frame(&s_tx, b49, (size_t)(s_txFrameCnt % 18) * 56);
    s_txFrameCnt++;
}
/* Stuff the DMRA "Late Entry MI" into the post-ECC AMBE codeword. Called in
 * codecEncodeBlock AFTER AMBE_ENCODE_ECC (bitbuffer_encode now holds the 72-bit
 * codeword) and BEFORE the byte packing. The 4 MI bits overwrite ambe_fr[3][0..3]
 * = OTA bits 71/67/63/59 — plaintext signalling, on top of the encrypted voice —
 * which a stock TYT (and DSD-FME) read to bootstrap the keystream. Uses the same
 * free-running counter dmrAesTxCodecFrame just advanced: f = s_txFrameCnt-1. */
void dmrAesTxStuffMI(uint16_t *b72)
{
    /* s_txFrameCnt==0 would underflow f to 0xFFFFFFFF (stale frag nibble): can happen if an
     * ISR dmrAesTxStart resets the counter between the encode and this stuff. Guard both. */
    if (!s_txActive || s_txFrameCnt == 0) { return; }
    uint32_t f = s_txFrameCnt - 1;          /* the codeword dmrAesTxCodecFrame just processed */
    int cw = (int)(f % 3);                   /* codeword index within the burst (0..2) */
    int vc = (int)((f / 3) % 6) + 1;         /* voice frame within the superframe (1..6) */
    uint8_t nib = s_txFrag[vc][cw];
    b72[71] = (nib >> 3) & 1u;               /* ambe_fr[3][0] */
    b72[67] = (nib >> 2) & 1u;               /* ambe_fr[3][1] */
    b72[63] = (nib >> 1) & 1u;               /* ambe_fr[3][2] */
    b72[59] = (nib >> 0) & 1u;               /* ambe_fr[3][3] */
}
/* The old 27-byte FEC-octet TX crypt is gone — encryption is at the codec layer above. */
void dmrAesTxVoice(uint8_t *ambe, int seq) { (void)ambe; (void)seq; }
int  dmrAesTxActive(void) { return s_txActive; }
void dmrAesTxEnd(void)    { s_txActive = 0; }

/* DMRA "Late Entry Single Block": the burst-F EMB that announces the encryption alg + key,
 * which a stock TYT (and our own RX via the chip's reconstructed PI-LC) reads to auto-engage
 * decryption — without it, only DSD-FME with a forced alg (-M 25) can decode our TX. The chip
 * does NOT BPTC-encode its 0x29/0x2A enc registers in this mode (it emits page-0x02 0x29..0x2C
 * RAW into the burst-F EMB data), so we supply the 4 already-BPTC(16x2)-encoded octets via
 * dmr_emb_sb_build (key_id 1 / AES256 -> 44 42 88 81). Returns 0 if no encrypted TX is active. */
int dmrAesTxEmbSb(uint8_t out4[4])
{
    if (!s_txActive) { return 0; }
    dmr_emb_sb_build(s_tx.key_id, (uint8_t)(s_tx.alg_id & 0x07), out4);
    return 1;
}
#endif
