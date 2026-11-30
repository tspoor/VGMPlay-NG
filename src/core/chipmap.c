/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* chipmap.c - see chipmap.h */
#include <string.h>
#include "core/chipmap.h"

void chipmap_init(chipmap_t *m, const vgm_header_t *h, int hw_opl3,
                  chipmap_pan_t pan, vgm_write_fn out, void *out_ctx)
{
    memset(m, 0, sizeof(*m));
    m->out = out;
    m->out_ctx = out_ctx;
    m->hw_opl3 = (uint8_t)(hw_opl3 != 0);
    m->chip = (uint8_t)h->chip;
    if (h->chip == VGM_CHIP_YMF262)
        m->mode = CHIPMAP_OPL3;
    else if ((h->flags & VGM_F_DUAL_OPL) && hw_opl3)
        m->mode = CHIPMAP_DUAL;
    else
        m->mode = CHIPMAP_OPL2FAM;
    if (pan == CHIPMAP_PAN_CENTRE) {
        m->pan[0] = m->pan[1] = 0x30;
    } else {
        m->pan[0] = 0x10;       /* left  (CHA) */
        m->pan[1] = 0x20;       /* right (CHB) */
    }
}

void chipmap_start(chipmap_t *m)
{
    if (m->mode == CHIPMAP_DUAL) {
        m->out(m->out_ctx, 1, 0x05, 0x01);     /* NEW = 1: bank 1 and pan bits active */
        m->out(m->out_ctx, 1, 0x04, 0x00);     /* no 4-operator pairs */
    }
}

static int y8950_adpcm_reg(uint8_t reg)
{
    return reg == 0x07 || (reg >= 0x09 && reg <= 0x12) || (reg >= 0x15 && reg <= 0x1A);
}

void chipmap_write(void *map, uint8_t port, uint8_t reg, uint8_t val)
{
    chipmap_t *m = map;
    unsigned chip = (port >> 1) & 1, bank = port & 1;

    if (m->mode == CHIPMAP_OPL3) {
        if (chip || (bank && !m->hw_opl3)) {
            m->dropped++;
            return;
        }
        m->out(m->out_ctx, (uint8_t)bank, reg, val);
        return;
    }

    /* OPL2 family. Bank bits never occur here (no such commands). */
    if (chip && m->mode != CHIPMAP_DUAL) {
        m->dropped++;
        return;
    }
    if (m->chip == VGM_CHIP_Y8950) {
        if (y8950_adpcm_reg(reg)) { m->filtered++; return; }
        if (reg == 0x08) val &= 0xC0;
    }
    if (reg == 0x01) {                          /* WSE, consumed here */
        m->wse[chip] = (uint8_t)((val & 0x20) && m->chip == VGM_CHIP_YM3812);
        m->filtered++;
        return;
    }
    if (reg >= 0xE0 && reg <= 0xF5) {
        if (!m->wse[chip]) { m->filtered++; return; }
        val &= 0x03;
    }
    if (m->mode == CHIPMAP_DUAL) {
        if (reg >= 0xC0 && reg <= 0xC8)
            val = (uint8_t)((val & 0x0F) | m->pan[chip]);
        if (chip && (reg < 0x20 || reg == 0xBD)) {
            m->dropped++;                       /* timers, CSM, rhythm: bank 0 only */
            return;
        }
    }
    m->out(m->out_ctx, (uint8_t)chip, reg, val);
}

const char *chipmap_describe(const chipmap_t *m)
{
    switch (m->mode) {
    case CHIPMAP_OPL3:
        return m->hw_opl3 ? "OPL3 native" : "OPL3 music on OPL2: second bank dropped";
    case CHIPMAP_DUAL:
        return m->pan[0] == m->pan[1] ? "two chips on one OPL3, centred"
                                      : "two chips on one OPL3, chip 1 left / chip 2 right";
    }
    return "single OPL2-family chip";
}
