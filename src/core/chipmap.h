/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * chipmap.h - map the VGM's logical OPL ports onto the output device.
 *
 * Sits between the interpreter (vgmexec) and the device (opl.c, or the dump
 * printer). Modes, chosen from the header and the hardware:
 *
 *   OPL3 file, OPL3 hardware    port 0 -> bank 0, port 1 -> bank 1, unchanged.
 *   OPL3 file, OPL2 hardware    bank-1 writes dropped.
 *   OPL3 dual file              second chip dropped (one OPL3 only).
 *   OPL/OPL2/Y8950 file         port 0 -> bank 0, NEW stays 0.
 *   ... dual, OPL3 hardware     chip 1 -> bank 0, chip 2 -> bank 1 with NEW = 1.
 *                               Pan bits in C0-C8 are forced (stereo: chip 1
 *                               left, chip 2 right, like a Sound Blaster Pro 1;
 *                               or centre). Registers with no bank-1
 *                               equivalent (timers, CSM, rhythm, NEW, 4-op)
 *                               are dropped for chip 2.
 *   ... dual, OPL2 hardware     second chip dropped.
 *
 * OPL2-family emulation on any hardware:
 *   - Waveform select (E0-F5) only takes effect while the chip's WSE bit
 *     (reg 01 bit 5) is set, as on a YM3812; YM3526 and Y8950 have no waveform
 *     select at all. Writes the original chip would ignore are dropped, and
 *     values are masked to the four OPL2 waveforms. Reg 01 itself is consumed
 *     here (on an OPL3 it is a test register).
 *   - Y8950: the ADPCM registers (07, 09-12, 15-1A) are dropped and reg 08 is
 *     reduced to its FM bits (CSM, NOTE-SEL).
 *
 * chipmap_write() is safe in interrupt context.
 */
#ifndef VGM_CORE_CHIPMAP_H
#define VGM_CORE_CHIPMAP_H

#include <stdint.h>
#include "core/vgmhdr.h"
#include "core/vgmexec.h"

typedef enum { CHIPMAP_PAN_STEREO = 0, CHIPMAP_PAN_CENTRE } chipmap_pan_t;

enum {
    CHIPMAP_OPL3 = 0,           /* OPL3 data, passed through */
    CHIPMAP_OPL2FAM,            /* OPL/OPL2/Y8950 data on bank 0 */
    CHIPMAP_DUAL                /* two OPL2-family chips on one OPL3 */
};

typedef struct {
    vgm_write_fn out;           /* device: port argument is the hardware bank (0/1) */
    void    *out_ctx;
    uint8_t  mode;
    uint8_t  hw_opl3;
    uint8_t  chip;              /* vgm_chip_t of the music */
    uint8_t  wse[2];            /* waveform select enabled, per chip */
    uint8_t  pan[2];            /* C0 bits 4-5 forced per chip (dual mode) */
    uint32_t dropped;           /* writes with no place on this hardware */
    uint32_t filtered;          /* writes the original chip would ignore */
} chipmap_t;

void chipmap_init(chipmap_t *m, const vgm_header_t *h, int hw_opl3,
                  chipmap_pan_t pan, vgm_write_fn out, void *out_ctx);
/* Writes needed before the music starts (dual mode: NEW = 1). */
void chipmap_start(chipmap_t *m);
/* vgm_write_fn: port = chip * 2 + bank. */
void chipmap_write(void *map, uint8_t port, uint8_t reg, uint8_t val);
/* Short description of the mapping for the user. */
const char *chipmap_describe(const chipmap_t *m);

#endif
