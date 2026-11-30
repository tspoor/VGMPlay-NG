/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * timer.h - IRQ0 playback timer (scheduler A: fixed rate, PIT mode 2).
 *
 * timer_start() hooks the protected-mode INT 8 vector and programs PIT
 * channel 0 to the given divisor. On every interrupt the tick callback runs
 * with interrupts disabled, on a private locked stack, with DS/ES set to the
 * program's data alias (valid even while DJGPP's Ctrl-C handling has
 * invalidated DS). Elapsed PIT clocks are accumulated; each time they reach
 * 65536 the interrupt is passed on to the previous handler, so the BIOS
 * clock (0040:006C), INT 1Ch users and the floppy motor timeout keep working
 * at the normal 18.2 Hz. Otherwise the stub sends EOI itself.
 *
 * Under DPMI, hardware interrupts that arrive in real mode (during DOS or
 * BIOS calls) are also routed to the protected-mode handler.
 *
 * Requires all code and data the callback touches to be locked; the player
 * sets _CRT0_FLAG_LOCK_MEMORY.
 */
#ifndef VGM_SYS_TIMER_H
#define VGM_SYS_TIMER_H

#include <stdint.h>

typedef void (*timer_tick_fn)(void);

#define TIMER_HIST_BINS 8

typedef struct {
    uint32_t divisor;
    uint32_t ticks;             /* interrupts handled */
    uint32_t chained;           /* interrupts passed to the BIOS handler */
    uint32_t lat_max;           /* max entry latency in PIT clocks (counter vs reload) */
    uint32_t dur_max;           /* max callback time in PIT clocks */
    uint32_t dur_sum_lo, dur_sum_hi;    /* total callback time (64-bit) */
    uint32_t lat_hist[TIMER_HIST_BINS]; /* latency histogram, see timer_hist_label() */
} timer_stats_t;

/* stats: also measure entry latency and callback time (costs 2 PIT reads per tick). */
int         timer_start(uint32_t divisor, timer_tick_fn fn, int stats);
void        timer_stop(void);
int         timer_running(void);
/* Interrupt count, readable at any time. */
uint32_t    timer_ticks(void);
void        timer_get_stats(timer_stats_t *s);
/* Zero the statistics (the timer keeps running). */
void        timer_reset_stats(void);
const char *timer_hist_label(int bin);

#endif
