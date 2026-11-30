/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * vgmhdr.h - VGM header parsing and validation.
 *
 * Version-aware: the data offset (0x34) exists from v1.50, the OPL clock
 * fields from v1.51. Fields that lie at or beyond the data start are treated
 * as zero. Every offset is checked against the buffer before it is used.
 *
 * Portable C, no floating point. Used on the host (tests, reference tools)
 * and in the DOS player.
 */
#ifndef VGM_CORE_VGMHDR_H
#define VGM_CORE_VGMHDR_H

#include <stdint.h>

typedef enum {
    VGM_CHIP_NONE   = 0,
    VGM_CHIP_YM3526 = 1,    /* OPL   */
    VGM_CHIP_YM3812 = 2,    /* OPL2  */
    VGM_CHIP_YMF262 = 3,    /* OPL3  */
    VGM_CHIP_Y8950  = 4     /* MSX-AUDIO: OPL + ADPCM (FM part only) */
} vgm_chip_t;

typedef enum {
    VGM_OK = 0,
    VGM_E_SHORT,            /* buffer smaller than a minimal header */
    VGM_E_MAGIC,            /* no "Vgm " identifier */
    VGM_E_DATA_OFS,         /* data start outside the file */
    VGM_E_NO_CHIP           /* no supported OPL chip in the header */
} vgm_err_t;

/* Bits for vgm_header_t.flags */
#define VGM_F_DUAL_OPL      0x01    /* selected chip has the dual-chip bit set */
#define VGM_F_OTHER_CHIPS   0x02    /* header declares other chips (ignored), incl. a second OPL type */
#define VGM_F_Y8950_ADPCM   0x04    /* Y8950 selected: its ADPCM part is not played */
#define VGM_F_BAD_LOOP      0x08    /* loop offset invalid or zero-length: loop ignored */
#define VGM_F_BAD_GD3       0x10    /* GD3 offset outside the file: ignored */
#define VGM_F_BAD_EOF       0x20    /* EOF offset outside the file: clamped */

typedef struct {
    uint32_t   version;         /* BCD, e.g. 0x00000171 */
    uint32_t   eof;             /* absolute end of data (<= buffer size) */
    uint32_t   gd3;             /* absolute GD3 offset, 0 = none */
    uint32_t   total_samples;
    uint32_t   loop_offset;     /* absolute, 0 = no loop */
    uint32_t   loop_samples;
    uint32_t   rate;
    uint32_t   data_start;      /* absolute */
    uint32_t   clk_ym3812, clk_ym3526, clk_y8950, clk_ymf262;   /* raw, incl. flag bits */
    uint8_t    volume_mod;
    int8_t     loop_base;
    uint8_t    loop_mod;
    vgm_chip_t chip;            /* the OPL chip this player will drive */
    uint32_t   chip_clock;      /* its clock in Hz (flag bits removed) */
    uint32_t   flags;           /* VGM_F_* */
} vgm_header_t;

vgm_err_t   vgm_parse_header(const uint8_t *buf, uint32_t size, vgm_header_t *h);
const char *vgm_err_str(vgm_err_t e);
const char *vgm_chip_name(vgm_chip_t c);

/* Number of times the loop body is played for a requested loop count,
 * applying the header's loop modifier and loop base (VGMPlay semantics).
 * requested == 0 means "forever" and returns 0. Otherwise the result is >= 1. */
uint32_t    vgm_effective_loops(const vgm_header_t *h, uint32_t requested);

/* Total play length in samples for 'loops' body passes (0 = forever -> intro + one pass). */
uint32_t    vgm_play_samples(const vgm_header_t *h, uint32_t loops);

static inline uint32_t vgm_rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline uint16_t vgm_rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

#endif
