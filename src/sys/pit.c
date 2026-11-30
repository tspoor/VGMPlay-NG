/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* pit.c - see pit.h */
#include "sys/io.h"
#include "sys/pit.h"

#define PIT_CH0   0x40
#define PIT_CMD   0x43

static int      pit_mode2;
static uint32_t pit_per = 65536;

static void pit_program_ch0(uint8_t mode_bits, uint32_t divisor)
{
    uint32_t f = irq_save();
    io_out8(PIT_CMD, (uint8_t)(0x30 | mode_bits));  /* ch0, lo/hi, mode, binary */
    io_out8(PIT_CH0, (uint8_t)(divisor & 0xFF));    /* 65536 is written as 0 */
    io_out8(PIT_CH0, (uint8_t)((divisor >> 8) & 0xFF));
    pit_per = divisor;
    irq_restore(f);
}

void pit_init(void)
{
    if (pit_mode2)
        return;
    pit_program_ch0(0x04, 65536);   /* mode 2 */
    pit_mode2 = 1;
}

void pit_set_divisor(uint32_t divisor)
{
    if (divisor < 2 || divisor > 65536)
        divisor = 65536;
    pit_program_ch0(0x04, divisor);
    pit_mode2 = 1;
}

void pit_restore(void)
{
    if (!pit_mode2)
        return;
    pit_program_ch0(0x06, 65536);   /* mode 3, BIOS default */
    pit_mode2 = 0;
}

int pit_active(void)
{
    return pit_mode2;
}

uint32_t pit_period(void)
{
    return pit_per;
}

int pit_ch0_mode(void)
{
    uint8_t st;
    uint32_t f = irq_save();
    io_out8(PIT_CMD, 0xE2);         /* read-back: status only (count not latched), ch0 */
    st = io_in8(PIT_CH0);
    irq_restore(f);
    return (st >> 1) & 0x07;        /* modes 6 and 7 are aliases of 2 and 3 */
}

uint16_t pit_read(void)
{
    uint8_t lo, hi;
    uint32_t f = irq_save();
    io_out8(PIT_CMD, 0x00);         /* counter latch command, ch0 */
    lo = io_in8(PIT_CH0);
    hi = io_in8(PIT_CH0);
    irq_restore(f);
    return (uint16_t)(lo | (hi << 8));
}

/* A mode-2 count runs from the period down to 1. A read of 0 (seen at the
 * reload instant in DOSBox-X, and the encoding of 65536) or of a value above
 * the period (right after reprogramming) is taken as "just reloaded". */
uint32_t pit_count_norm(uint16_t c)
{
    return (c == 0 || c > pit_per) ? pit_per : c;
}

uint32_t pit_elapsed_p(uint16_t start, uint16_t now)
{
    uint32_t s = pit_count_norm(start), n = pit_count_norm(now);
    return s >= n ? s - n : s + pit_per - n;
}

/* The first counted decrement can come right after the starting read, so
 * 'clocks' decrements may span only clocks - 1 full periods. Waiting for one
 * more guarantees at least 'clocks' full periods (0.84 us each). */
void pit_delay(uint32_t clocks)
{
    uint16_t last = pit_read();
    uint32_t acc = 0;

    if (clocks == 0)
        return;
    while (acc <= clocks) {
        uint16_t now = pit_read();
        acc += pit_elapsed_p(last, now);
        last = now;
    }
}
