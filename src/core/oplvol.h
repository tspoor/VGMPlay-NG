/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * oplvol.h - which OPL operators are carriers, and attenuated TL values.
 *
 * Volume changes (fade-out, pause) must only raise the total level (TL) of
 * carriers, the operators whose output is heard. Raising a modulator's TL
 * would change the timbre instead. Which operators are carriers depends on
 * the register state:
 *
 *   2-op channel, CNT (C0 bit 0) = 0 (FM)      op2
 *   2-op channel, CNT = 1 (additive)           op1 and op2
 *   OPL3 4-op pair (NEW = 1, bit in 104h), ops A B (first channel) C D (second):
 *     CNT1 CNT2 = 0 0                          D
 *                 1 0                          A, D
 *                 0 1                          B, D
 *                 1 1                          A, C, D
 *   Rhythm mode (BD bit 5, bank 0), channel 6 (bass drum)   op2
 *                                   channels 7 and 8         op1 and op2
 *
 * Portable, no state of its own; safe in interrupt context.
 */
#ifndef VGM_CORE_OPLVOL_H
#define VGM_CORE_OPLVOL_H

#include <stdint.h>

/* Operator register offsets (the low part of 20h/40h/60h/80h/E0h registers)
 * of the 18 operators in a bank. */
extern const uint8_t oplvol_op_ofs[18];

/* Is the operator at register offset 'ofs' (00h-15h) in 'bank' a carrier,
 * given the shadow registers? Invalid offsets return 0. */
int     oplvol_is_carrier(const uint8_t shadow[2][256], int bank, uint8_t ofs);

/* Does a write to this register change which operators are carriers? */
int     oplvol_affects_carriers(int bank, uint8_t reg);

/* A TL register value (KSL in bits 6-7, TL in bits 0-5) with 'att' more
 * attenuation in 0.75 dB steps, saturating at 3Fh. */
static inline uint8_t oplvol_tl(uint8_t reg, unsigned att)
{
    unsigned tl = (reg & 0x3Fu) + att;
    return (uint8_t)((reg & 0xC0u) | (tl > 0x3Fu ? 0x3Fu : tl));
}

#endif
