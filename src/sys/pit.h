/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * pit.h - 8254 PIT channel 0 access for timing measurements and delays.
 *
 * The BIOS leaves channel 0 in mode 3 (square wave). In mode 3 the counter
 * decrements by two, which makes elapsed-time reads ambiguous. pit_init()
 * switches channel 0 to mode 2 (rate generator) with the same 65536 divisor.
 * The IRQ0 rate stays at 18.2 Hz, and the counter then decrements by exactly
 * one per PIT clock. pit_set_divisor() changes the mode-2 period for the
 * playback timer. pit_restore() puts mode 3 with divisor 65536 back. All of
 * them may be called more than once.
 */
#ifndef VGM_SYS_PIT_H
#define VGM_SYS_PIT_H

#include <stdint.h>

void     pit_init(void);
void     pit_restore(void);
int      pit_active(void);
/* Mode 2 with the given divisor (2..65536; 65536 is written as 0). */
void     pit_set_divisor(uint32_t divisor);
/* Current mode-2 period in PIT clocks (65536 after pit_init()). */
uint32_t pit_period(void);
/* Current channel 0 mode (0..7) via the 8254 read-back command. */
int      pit_ch0_mode(void);

/* Latch and read the current channel 0 count (interrupt-safe). */
uint16_t pit_read(void);

/* Busy-wait for at least 'clocks' full PIT clocks (1 clock = 0.838 us); the
 * wait is up to one clock longer, depending on the phase of the counter.
 * Requires mode 2 (pit_init() or pit_set_divisor()). Interrupts may stay
 * enabled; elapsed time is measured, not counted, so the wait is correct even
 * if an interrupt intervenes. Safe to call from the timer ISR. */
void     pit_delay(uint32_t clocks);

/* Elapsed clocks between two reads, for intervals shorter than one period.
 * The mode-2 counter runs from the period down to 1, then reloads. */
uint32_t pit_elapsed_p(uint16_t start, uint16_t now);
/* A raw mode-2 count as a value in 1..period. */
uint32_t pit_count_norm(uint16_t c);

/* Channel 2 as a free-running stopwatch (mode 2, period 65536, ~54.9 ms),
 * for /STATS only. pit2_start() opens the gate (port 61h bit 0) with the
 * speaker output off (bit 1 = 0) and checks that the counter runs; it
 * returns 0, or -1 if channel 2 does not count (then nothing is changed).
 * pit2_stop() restores port 61h. pit2_read() is interrupt-safe; elapsed
 * clocks between two reads are (uint16_t)(start - now). */
int      pit2_start(void);
void     pit2_stop(void);
uint16_t pit2_read(void);

/* Elapsed-time stopwatch for the 65536 period (intervals up to ~54.9 ms). */
static inline uint16_t pit_elapsed(uint16_t start, uint16_t now)
{
    return (uint16_t)(start - now);
}

#endif
