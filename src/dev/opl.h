/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * opl.h - OPL2/OPL3 output device (direct port I/O).
 *
 * Bank 0 is at base/base+1, bank 1 (OPL3 only) at base+2/base+3.
 * Write delays are PIT-timed busy waits, never port-read loops, because port
 * reads are about 20 times faster on the z486 than on ISA (ARCHITECTURE.md 3.4):
 *
 *   OPL_DELAY_NONE  0 / 0 PIT clocks       for experiments only: loses writes on z486
 *   OPL_DELAY_OPL3  1 / 1 (0.84-1.7 us)    YMF262 needs about 0.28 us
 *   OPL_DELAY_Z486  4 / 4 (3.4-4.2 us)     MiSTer z486 core: loses writes below about
 *                                          1.9 us per half (measured 2026-11-30)
 *   OPL_DELAY_OPL2  5 / 29 (>= 4.2 / 24.3 us)  YM3812: 3.3 us after address, 23 us after data
 *   OPL_DELAY_US    a / d microseconds, PIT-timed (rounded up to 0.84 us steps)
 *   OPL_DELAY_IO    a / d reads of the status port: finer than the PIT, but the
 *                   time per read depends on the machine (about 0.24 us on the
 *                   z486, about 1 us on ISA). For finding the minimum on a given
 *                   machine, not as a portable setting.
 *
 * A shadow copy of every register written is kept. It holds the music's
 * values; the chip may hold attenuated TL values (fade, pause), and after a
 * seek the shadow is sent as a whole (opl_flush).
 *
 * opl_write() is safe in the timer ISR. opl_silence() and opl_reset() are for
 * the foreground, with the playback ISR stopped; they need the PIT in mode 2.
 */
#ifndef VGM_DEV_OPL_H
#define VGM_DEV_OPL_H

#include <stdint.h>

typedef enum {
    OPL_DELAY_NONE = 0, OPL_DELAY_OPL3, OPL_DELAY_OPL2, OPL_DELAY_US, OPL_DELAY_IO,
    OPL_DELAY_Z486
} opl_delay_t;

typedef struct {
    uint16_t base;
    uint8_t  opl3;              /* second register bank present */
    uint8_t  delay;             /* opl_delay_t */
    uint16_t d_addr, d_data;    /* after the address / data write: PIT clocks, or port reads (IO) */
    uint16_t arg_a, arg_d;      /* the values given for US / IO, for display */
    uint8_t  att;               /* extra carrier attenuation, 0.75 dB steps (fade, pause) */
    uint8_t  shadow[2][256];
    uint8_t  tl_dirty;          /* carrier TLs may differ from att (see opl_update_tl) */
    uint8_t  known;             /* the chip holds the shadow's values (TLs: tl_hw), so
                                   opl_reset() may skip registers already at their
                                   reset value; 0 until the first full reset */
    uint8_t  kon[2][9];         /* key-on count per channel (for the UI's meters) */
    uint8_t  kon_rhy[5];        /* key-on count per rhythm instrument: HH CY TT SD BD */
    uint8_t  touched;           /* bit per bank: a sound register (20h+) was written since
                                   the last opl_reset(), so the bank may be sounding */
    uint16_t tl_hw[2][0x16];    /* TL value last sent to the chip, 0xFFFF = unknown;
                                   lets a fade step skip writes that change nothing */
} opl_t;

/* a, d: microseconds (OPL_DELAY_US) or port reads (OPL_DELAY_IO), else ignored. */
void        opl_open(opl_t *o, uint16_t base, int opl3, opl_delay_t delay,
                     unsigned a, unsigned d);
/* Signature matches vgm_write_fn, so the interpreter can call it directly. */
void        opl_write(void *dev, uint8_t bank, uint8_t reg, uint8_t val);
/* Updates the shadow only; nothing is sent (used while seeking). Same signature. */
void        opl_write_shadow(void *dev, uint8_t bank, uint8_t reg, uint8_t val);
/* Set the carrier attenuation (0 = none, 63 = about -47 dB) and rewrite the TL
 * registers. Music writes keep being attenuated until it is set back to 0.
 * Safe in the ISR; from the foreground only while the ISR is not writing. */
void        opl_set_atten(opl_t *o, unsigned att);
/* The same, but only records the new attenuation; opl_update_tl() then sends
 * the changed TL registers a few at a time (fade steps inside the timer
 * interrupt, so that a step never holds the interrupt for long). Music
 * writes that change which operators are carriers also leave the update to
 * opl_update_tl() while an attenuation is set. */
void        opl_set_atten_lazy(opl_t *o, unsigned att);
/* Send at most max_writes outstanding TL changes. Returns 1 if some remain. */
int         opl_update_tl(opl_t *o, unsigned max_writes);
/* Set the shadow to the state opl_reset() leaves the chip in (no chip access). */
void        opl_shadow_reset(opl_t *o);
/* Silence the chip, then send the whole shadow (after a seek). */
void        opl_flush(opl_t *o);
/* Key off every channel with the fastest release, then wait for the release. */
void        opl_silence(opl_t *o);
/* Silence, then clear every register. Leaves the chip OPL2-compatible (NEW = 0). */
void        opl_reset(opl_t *o);
/* Description such as "OPL3" or "2/5 us", in a static buffer. */
const char *opl_delay_name(const opl_t *o);

#endif
