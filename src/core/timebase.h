/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * timebase.h - exact integer conversion between VGM samples and PIT clocks.
 *
 * VGM time is counted in samples at 44100 Hz. The PIT input clock is
 * 105/88 MHz (1193181.818... Hz), derived from the 14.31818 MHz crystal / 12.
 * Therefore
 *     PIT clocks = samples * 105000000 / (88 * 44100) = samples * 43750 / 1617
 * after reduction.
 *
 * The accumulator form carries the remainder forward, so a sum of converted
 * waits never drifts from the exact value.
 *
 * Portable C, no floating point; safe to use inside an ISR.
 */
#ifndef VGM_CORE_TIMEBASE_H
#define VGM_CORE_TIMEBASE_H

#include <stdint.h>

#define TB_VGM_RATE      44100UL
#define TB_PIT_NUM       43750UL     /* PIT clocks per sample = NUM / DEN */
#define TB_PIT_DEN       1617UL
/* Largest sample count that tb_step() accepts without 32-bit overflow:
 * samples * NUM + (DEN - 1) must be <= 0xFFFFFFFF. */
#define TB_MAX_STEP      98170UL

typedef struct {
    uint32_t rem;   /* remainder in units of 1/DEN PIT clock, always < DEN */
} tb_acc_t;

static inline void tb_reset(tb_acc_t *a) { a->rem = 0; }

/* Convert 'samples' (<= TB_MAX_STEP) to whole PIT clocks and carry the remainder. */
static inline uint32_t tb_step(tb_acc_t *a, uint32_t samples)
{
    uint32_t t = samples * TB_PIT_NUM + a->rem;
    a->rem = t % TB_PIT_DEN;
    return t / TB_PIT_DEN;
}

/* Exact floor(samples * NUM / DEN) for any 32-bit sample count (uses 64-bit math). */
uint64_t tb_samples_to_pit(uint32_t samples);

/* Display helpers (foreground only). */
uint32_t tb_samples_to_ms(uint32_t samples);
uint32_t tb_pit_to_ms(uint64_t pit_clocks);
/* PIT clocks needed to wait at least 'us' microseconds (rounded up). */
uint32_t tb_us_to_pit(uint32_t us);
/* Nanoseconds corresponding to 'pit_clocks' (truncated). */
uint64_t tb_pit_to_ns(uint64_t pit_clocks);

#endif
