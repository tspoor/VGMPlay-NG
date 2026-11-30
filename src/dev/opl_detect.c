/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* opl_detect.c - see opl_detect.h */
#include <string.h>
#include "core/timebase.h"
#include "sys/io.h"
#include "sys/pit.h"
#include "dev/opl_detect.h"

/* Conservative OPL2 delays (AdLib programming guide: 12 / 84 OPL clocks at
 * 3.58 MHz = 3.3 us after the address write, 23 us after the data write),
 * rounded up. */
#define DLY_ADDR_US   4
#define DLY_DATA_US   24
#define IN_SAMPLES    1000

static void opl_w(uint16_t base, uint8_t reg, uint8_t val)
{
    io_out8(base, reg);
    pit_delay(tb_us_to_pit(DLY_ADDR_US));
    io_out8((uint16_t)(base + 1), val);
    pit_delay(tb_us_to_pit(DLY_DATA_US));
}

static uint32_t measure_in(uint16_t base)
{
    uint16_t t0, t1;
    uint32_t f;
    int i;

    f = irq_save();
    t0 = pit_read();
    for (i = 0; i < IN_SAMPLES; i++)
        (void)io_in8(base);
    t1 = pit_read();
    irq_restore(f);
    /* elapsed clocks -> 0.1 ns per read: clocks * 880000 / 105 / N */
    return (uint32_t)(((uint64_t)pit_elapsed(t0, t1) * 880000u) / (105u * IN_SAMPLES));
}

void opl_detect(uint16_t base, opl_detect_t *res)
{
    memset(res, 0, sizeof(*res));

    opl_w(base, 0x04, 0x60);            /* mask and reset both timers */
    opl_w(base, 0x04, 0x80);            /* reset IRQ flags */
    res->status1 = io_in8(base);
    opl_w(base, 0x02, 0xFF);            /* timer 1 = 255 -> overflow after 80 us */
    opl_w(base, 0x04, 0x21);            /* start timer 1, mask timer 2 */
    pit_delay(tb_us_to_pit(200));       /* PIT-timed, independent of bus speed */
    res->status2 = io_in8(base);
    opl_w(base, 0x04, 0x60);
    opl_w(base, 0x04, 0x80);

    if ((res->status1 & 0xE0) == 0x00 && (res->status2 & 0xE0) == 0xC0)
        res->kind = (res->status2 & 0x06) ? OPL_OPL2 : OPL_OPL3;
    else
        res->kind = OPL_NONE;

    res->in_ns_x10 = measure_in(base);
}
