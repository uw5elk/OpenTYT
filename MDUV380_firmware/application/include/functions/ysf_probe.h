/*
 * ysf_probe.h -- етап 0 YSF (ENABLE_YSF_PROBE, лише стендова збірка): вимірювання без меню.
 *
 * 1. Запис прийому: HR-C6000 у режимі «FM-копії» (дискримінатор без фільтрів, 8 кГц, 16 біт, page 2 0x030, дві
 *    половини по 256 відліків), відліки йдуть по USB на ПК (tools/ysf_probe.py rx).
 * 2. Тестова передача YSF DN: преамбула, header, кадри DN з тишею AMBE і позивним, terminator -- через режим
 *    physical layer HR-C6000 (TX RAM page 2 0x00/0x24 по 288 біт на слот 30 мс) (tools/ysf_probe.py tx).
 *
 * Послідовності регістрів HR-C6000 взято з опису RadioFoundry (MIT, docs/spec/modem-hrc6000.md розд. 10.3, 10.6,
 * Copyright (c) 2026 The RadioFoundry Authors); код -- наш.
 *
 * Умови: канал DMR (AT1846S у DMR-налаштуванні дає дискримінатор без фільтрів), для передачі -- симплекс;
 * SFR вимкнено; не натискати кнопок. PTT, зміна каналу чи частоти -- проба зупиняється й відновлює DMR.
 */
#ifndef _OPENTYT_YSF_PROBE_H_
#define _OPENTYT_YSF_PROBE_H_

#include <stdint.h>
#include <stdbool.h>

#if defined(ENABLE_YSF_PROBE)

#define YSF_PROBE_OPCODE      0xB9
#define YSF_PROBE_VERSION     1

/* Переривання HR-C6000: true -- подію забрала проба (DMR-обробник не кличемо). */
bool ysfProbeIsrSys(void);
bool ysfProbeIsrTimeslot(void);
bool ysfProbeIsrRfTx(void);
bool ysfProbeIsrRfRx(void);

/* Задача HR-C6000 (кожну 1 мс): true -- чип у проби, hrc6000Tick() не кличемо. */
bool ysfProbeTaskTick(void);

/* trxSetTX(): своя передача -- проба зупиняється синхронно. */
void ysfProbeStopForTx(void);

/* USB: запит ['C', 0xB9, sub, ...] -> відповідь у out (без 3 байт заголовка CPS). Формат -- ysf_probe.c. */
int ysfProbeUsb(const volatile uint8_t *req, int reqLen, volatile uint8_t *out, int outMax);

#endif
#endif
