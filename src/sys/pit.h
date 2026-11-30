/*
 * pit.h - 8254 PIT channel 0 access for timing measurements and delays.
 *
 * The BIOS leaves channel 0 in mode 3 (square wave). In mode 3 the counter
 * decrements by two, which makes elapsed-time reads ambiguous. pit_init()
 * switches channel 0 to mode 2 (rate generator) with the same 65536 divisor.
 * The IRQ0 rate stays at 18.2 Hz, and the counter then decrements by exactly
 * one per PIT clock. pit_restore() puts mode 3 back. Both may be called more
 * than once.
 */
#ifndef VGM_SYS_PIT_H
#define VGM_SYS_PIT_H

#include <stdint.h>

void     pit_init(void);
void     pit_restore(void);
int      pit_active(void);
/* Current channel 0 mode (0..7) via the 8254 read-back command. */
int      pit_ch0_mode(void);

/* Latch and read the current channel 0 count (interrupt-safe). */
uint16_t pit_read(void);

/* Busy-wait for at least 'clocks' PIT clocks (1 clock = 0.838 us).
 * Requires pit_init(). Interrupts may stay enabled; elapsed time is measured, not
 * counted, so the wait is correct even if an interrupt intervenes. */
void     pit_delay(uint32_t clocks);

/* Elapsed-time stopwatch for intervals up to ~54.9 ms (65535 clocks). */
static inline uint16_t pit_elapsed(uint16_t start, uint16_t now)
{
    return (uint16_t)(start - now);
}

#endif
