/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* timebase.c - see timebase.h */
#include "core/timebase.h"

uint64_t tb_samples_to_pit(uint32_t samples)
{
    return ((uint64_t)samples * TB_PIT_NUM) / TB_PIT_DEN;
}

uint32_t tb_samples_to_ms(uint32_t samples)
{
    return (uint32_t)(((uint64_t)samples * 1000u) / TB_VGM_RATE);
}

/* 1 PIT clock = 88 / 105 microseconds = 88 / 105000 milliseconds. */
uint32_t tb_pit_to_ms(uint64_t pit_clocks)
{
    return (uint32_t)((pit_clocks * 88u) / 105000u);
}

uint32_t tb_us_to_pit(uint32_t us)
{
    return (uint32_t)(((uint64_t)us * 105u + 87u) / 88u);
}

uint64_t tb_pit_to_ns(uint64_t pit_clocks)
{
    return (pit_clocks * 88000u) / 105u;
}
