/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test_timebase.c - exactness of sample <-> PIT conversions. */
#include <stdint.h>
#include "test.h"
#include "core/timebase.h"

/* Deterministic xorshift so the test is reproducible. */
static uint32_t rng = 0x12345678u;
static uint32_t next_rand(void)
{
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}

void test_timebase(void)
{
    tb_acc_t acc;
    uint64_t sum_pit = 0, sum_samples = 0;
    int i;

    /* The ratio is exact: 105e6 / 88 / 44100 == 43750 / 1617. */
    CHECK_EQ_U64(105000000ull * TB_PIT_DEN, 88ull * 44100ull * TB_PIT_NUM);

    /* TB_MAX_STEP is the largest step that cannot overflow 32 bits. */
    CHECK((uint64_t)TB_MAX_STEP * TB_PIT_NUM + (TB_PIT_DEN - 1) <= 0xFFFFFFFFull);
    CHECK((uint64_t)(TB_MAX_STEP + 1) * TB_PIT_NUM + (TB_PIT_DEN - 1) > 0xFFFFFFFFull);

    /* One second of samples is 1193181 whole PIT clocks (1193181.818...). */
    CHECK_EQ_U64(tb_samples_to_pit(44100), 1193181);

    /* Accumulated steps never drift from the exact conversion. Random wait sizes
     * cover the VGM range (1..65535) plus the 735/882 shortcuts. */
    tb_reset(&acc);
    for (i = 0; i < 2000000; i++) {
        uint32_t w;
        switch (next_rand() & 3) {
        case 0:  w = 735; break;
        case 1:  w = 1 + (next_rand() & 15); break;
        case 2:  w = 882; break;
        default: w = 1 + next_rand() % 65535u; break;
        }
        sum_pit += tb_step(&acc, w);
        sum_samples += w;
        CHECK(acc.rem < TB_PIT_DEN);
    }
    CHECK_EQ_U64(sum_pit, (sum_samples * TB_PIT_NUM) / TB_PIT_DEN);

    /* Largest step is handled without overflow. */
    tb_reset(&acc);
    acc.rem = TB_PIT_DEN - 1;
    CHECK_EQ_U64(tb_step(&acc, TB_MAX_STEP),
                 ((uint64_t)TB_MAX_STEP * TB_PIT_NUM + TB_PIT_DEN - 1) / TB_PIT_DEN);

    /* Display helpers. */
    CHECK_EQ_U64(tb_samples_to_ms(44100), 1000);
    CHECK_EQ_U64(tb_samples_to_ms(441), 10);
    CHECK_EQ_U64(tb_pit_to_ms(1193182), 1000);
    CHECK_EQ_U64(tb_us_to_pit(0), 0);
    CHECK_EQ_U64(tb_us_to_pit(1), 2);          /* 1.19 clocks, rounded up */
    CHECK_EQ_U64(tb_us_to_pit(23), 28);        /* 27.44 -> 28 */
    CHECK_EQ_U64(tb_us_to_pit(1000000), 1193182);
    CHECK_EQ_U64(tb_pit_to_ns(105), 88000);
}
