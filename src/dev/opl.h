/*
 * opl.h - OPL2/OPL3 output device (direct port I/O).
 *
 * Bank 0 is at base/base+1, bank 1 (OPL3 only) at base+2/base+3.
 * Write delays are PIT-timed busy waits, never port-read loops, because port
 * reads are about 20 times faster on the z486 than on ISA (ARCHITECTURE.md 3.4):
 *
 *   OPL_DELAY_NONE  0 / 0 PIT clocks       for experiments only: loses writes on z486
 *   OPL_DELAY_OPL3  1 / 1 (>= 0.84 us)     YMF262 needs about 0.28 us; z486 default
 *   OPL_DELAY_OPL2  5 / 29 (>= 4 / 24 us)  YM3812: 3.3 us after address, 23 us after data
 *
 * A shadow copy of every register written is kept for later use (mute,
 * fade, flush after seek).
 *
 * opl_write() is safe in the timer ISR. opl_silence() and opl_reset() are for
 * the foreground, with the playback ISR stopped; they need the PIT in mode 2.
 */
#ifndef VGM_DEV_OPL_H
#define VGM_DEV_OPL_H

#include <stdint.h>

typedef enum { OPL_DELAY_NONE = 0, OPL_DELAY_OPL3, OPL_DELAY_OPL2 } opl_delay_t;

typedef struct {
    uint16_t base;
    uint8_t  opl3;              /* second register bank present */
    uint8_t  delay;             /* opl_delay_t */
    uint16_t d_addr, d_data;    /* PIT clocks after the address / data write */
    uint8_t  shadow[2][256];
} opl_t;

void        opl_open(opl_t *o, uint16_t base, int opl3, opl_delay_t delay);
/* Signature matches vgm_write_fn, so the interpreter can call it directly. */
void        opl_write(void *dev, uint8_t bank, uint8_t reg, uint8_t val);
/* Key off every channel with the fastest release, then wait for the release. */
void        opl_silence(opl_t *o);
/* Silence, then clear every register. Leaves the chip OPL2-compatible (NEW = 0). */
void        opl_reset(opl_t *o);
const char *opl_delay_name(opl_delay_t d);

#endif
