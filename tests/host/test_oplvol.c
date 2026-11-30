/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test_oplvol.c - carrier detection and TL attenuation. */
#include <string.h>
#include "test.h"
#include "core/oplvol.h"

static uint8_t sh[2][256];

/* Carrier flags of the 4 operators of 4-op pair p in 'bank': A B C D. */
static unsigned pair_mask(int bank, int p)
{
    /* A = op1 of ch p, B = op2 of ch p, C = op1 of ch p+3, D = op2 of ch p+3 */
    static const uint8_t op1[9] = { 0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12 };
    unsigned m = 0;
    m |= (unsigned)oplvol_is_carrier(sh, bank, op1[p]) << 0;
    m |= (unsigned)oplvol_is_carrier(sh, bank, (uint8_t)(op1[p] + 3)) << 1;
    m |= (unsigned)oplvol_is_carrier(sh, bank, op1[p + 3]) << 2;
    m |= (unsigned)oplvol_is_carrier(sh, bank, (uint8_t)(op1[p + 3] + 3)) << 3;
    return m;
}

void test_oplvol(void)
{
    int ch;

    memset(sh, 0, sizeof(sh));
    /* 2-op FM: op2 only; additive: both. */
    CHECK(!oplvol_is_carrier(sh, 0, 0x00));
    CHECK(oplvol_is_carrier(sh, 0, 0x03));
    sh[0][0xC0] = 0x01;
    CHECK(oplvol_is_carrier(sh, 0, 0x00));
    CHECK(oplvol_is_carrier(sh, 0, 0x03));
    sh[0][0xC0] = 0x00;
    CHECK(oplvol_is_carrier(sh, 0, 0x13));      /* ch 8 op2 */
    CHECK(!oplvol_is_carrier(sh, 0, 0x06));     /* invalid offsets */
    CHECK(!oplvol_is_carrier(sh, 0, 0x16));
    CHECK(!oplvol_is_carrier(sh, 0, 0x1D));

    /* Rhythm mode in bank 0 only. */
    sh[0][0xBD] = 0x20;
    CHECK(!oplvol_is_carrier(sh, 0, 0x10));     /* BD op1 */
    CHECK(oplvol_is_carrier(sh, 0, 0x13));      /* BD op2 */
    CHECK(oplvol_is_carrier(sh, 0, 0x11));      /* HH */
    CHECK(oplvol_is_carrier(sh, 0, 0x14));      /* SD */
    CHECK(oplvol_is_carrier(sh, 0, 0x12));      /* TOM */
    CHECK(oplvol_is_carrier(sh, 0, 0x15));      /* CY */
    sh[0][0xBD] = 0x20;
    CHECK(!oplvol_is_carrier(sh, 1, 0x11));     /* bank 1 has no rhythm */
    sh[0][0xBD] = 0;

    /* 4-op pairs: need NEW = 1 and the 104h bit. */
    sh[1][0x04] = 0x01;
    CHECK_EQ_U64(pair_mask(0, 0), 0x0A);        /* without NEW: two 2-op FM channels */
    sh[1][0x05] = 0x01;
    CHECK_EQ_U64(pair_mask(0, 0), 0x08);        /* FM-FM: D */
    sh[0][0xC0] = 1;
    CHECK_EQ_U64(pair_mask(0, 0), 0x09);        /* AM-FM: A, D */
    sh[0][0xC0] = 0; sh[0][0xC3] = 1;
    CHECK_EQ_U64(pair_mask(0, 0), 0x0A);        /* FM-AM: B, D */
    sh[0][0xC0] = 1;
    CHECK_EQ_U64(pair_mask(0, 0), 0x0D);        /* AM-AM: A, C, D */
    CHECK_EQ_U64(pair_mask(0, 1), 0x0A);        /* pair 1 not enabled */
    CHECK_EQ_U64(pair_mask(1, 0), 0x0A);        /* bank-1 pair 0 not enabled */
    sh[1][0x04] = 0x08;                         /* bank 1, pair 0 */
    CHECK_EQ_U64(pair_mask(1, 0), 0x08);
    CHECK_EQ_U64(pair_mask(0, 0), 0x0F);        /* bank 0 back to 2-op, both additive */

    for (ch = 0; ch < 18; ch++)
        CHECK(oplvol_op_ofs[ch] <= 0x15);

    CHECK(oplvol_affects_carriers(0, 0xC4));
    CHECK(oplvol_affects_carriers(0, 0xBD));
    CHECK(!oplvol_affects_carriers(1, 0xBD));
    CHECK(oplvol_affects_carriers(1, 0x04));
    CHECK(oplvol_affects_carriers(1, 0x05));
    CHECK(!oplvol_affects_carriers(0, 0x04));
    CHECK(!oplvol_affects_carriers(0, 0x40));

    CHECK(oplvol_tl(0x80, 0) == 0x80);
    CHECK(oplvol_tl(0x85, 10) == 0x8F);
    CHECK(oplvol_tl(0x7F, 10) == 0x7F);
    CHECK(oplvol_tl(0x30, 63) == 0x3F);
}
