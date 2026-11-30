/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* oplvol.c - see oplvol.h */
#include "core/oplvol.h"

const uint8_t oplvol_op_ofs[18] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x08, 0x09, 0x0A,
    0x0B, 0x0C, 0x0D, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15
};

/* Register offset -> channel (0-8) and operator (0 = op1, 1 = op2), or -1. */
static int op_channel(uint8_t ofs, int *op)
{
    unsigned grp = ofs >> 3, low = ofs & 7;
    if (grp > 2 || low > 5)
        return -1;
    *op = low >= 3;
    return (int)(grp * 3 + low % 3);
}

int oplvol_is_carrier(const uint8_t shadow[2][256], int bank, uint8_t ofs)
{
    int op, ch = op_channel(ofs, &op);
    const uint8_t *s;

    if (ch < 0)
        return 0;
    bank &= 1;
    s = shadow[bank];

    /* OPL3 4-operator pair: channels 0-2 with 3-5 in either bank. */
    if ((shadow[1][0x05] & 1) && ch < 6 &&
        (shadow[1][0x04] & (1u << (bank * 3 + ch % 3)))) {
        int p = ch % 3, second = ch >= 3;
        int c1 = s[0xC0 + p] & 1, c2 = s[0xC0 + p + 3] & 1;
        int idx = second * 2 + op;               /* A=0 B=1 C=2 D=3 */
        switch (c1 * 2 + c2) {
        case 0: return idx == 3;
        case 2: return idx == 0 || idx == 3;
        case 1: return idx == 1 || idx == 3;
        default: return idx == 0 || idx == 2 || idx == 3;
        }
    }

    if (bank == 0 && (s[0xBD] & 0x20) && ch >= 6) {
        if (ch == 6)
            return op == 1;                      /* bass drum */
        return 1;                                /* HH/SD, TOM/CY */
    }

    return op == 1 || (s[0xC0 + ch] & 1);
}

int oplvol_affects_carriers(int bank, uint8_t reg)
{
    if (reg >= 0xC0 && reg <= 0xC8)
        return 1;
    if (bank == 0 && reg == 0xBD)
        return 1;
    return bank == 1 && (reg == 0x04 || reg == 0x05);
}
