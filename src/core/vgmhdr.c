/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* vgmhdr.c - see vgmhdr.h. Field layout per the VGM 1.71 specification. */
#include <string.h>
#include "core/vgmhdr.h"

#define CLK_MASK 0x3FFFFFFFUL
#define CLK_DUAL 0x40000000UL

/* Clock fields of chips this player does not drive (only checked for a warning). */
static const uint8_t other_clock_ofs[] = {
    0x0C, 0x10, 0x2C, 0x30, 0x38, 0x40, 0x44, 0x48, 0x4C, 0x60, 0x64, 0x68,
    0x6C, 0x70, 0x74, 0x80, 0x84, 0x88, 0x8C, 0x90, 0x98, 0x9C, 0xA0, 0xA4,
    0xA8, 0xAC, 0xB0, 0xB4, 0xB8, 0xC0, 0xC4, 0xC8, 0xCC, 0xD0, 0xD8, 0xDC, 0xE0
};

/* Read a 32-bit header field, or 0 if it lies beyond the header or the buffer. */
static uint32_t field32(const uint8_t *buf, uint32_t hdr_end, uint32_t ofs)
{
    return (ofs + 4 <= hdr_end) ? vgm_rd32(buf + ofs) : 0;
}

static uint8_t field8(const uint8_t *buf, uint32_t hdr_end, uint32_t ofs)
{
    return (ofs + 1 <= hdr_end) ? buf[ofs] : 0;
}

/* Relative offset field at 'ofs' -> absolute offset. 0 stays 0 ("none"); an
 * offset that wraps past 4 GB becomes 0xFFFFFFFF, which every range check rejects. */
static uint32_t rel_ofs(uint32_t ofs, uint32_t val)
{
    uint32_t abs;
    if (val == 0)
        return 0;
    abs = ofs + val;
    return abs < val ? 0xFFFFFFFFUL : abs;
}

vgm_err_t vgm_parse_header(const uint8_t *buf, uint32_t size, vgm_header_t *h)
{
    uint32_t hdr_end, v, i;

    memset(h, 0, sizeof(*h));
    if (size < 0x40)
        return VGM_E_SHORT;
    if (memcmp(buf, "Vgm ", 4) != 0)
        return VGM_E_MAGIC;

    h->version = vgm_rd32(buf + 0x08);

    /* End of data. */
    h->eof = rel_ofs(0x04, vgm_rd32(buf + 0x04));
    if (h->eof == 0 || h->eof > size) {
        if (h->eof != 0)
            h->flags |= VGM_F_BAD_EOF;
        h->eof = size;
    }

    /* Data start: 0x40 before v1.50, otherwise 0x34 + offset (0 means 0x40). */
    h->data_start = 0x40;
    if (h->version >= 0x150) {
        v = vgm_rd32(buf + 0x34);
        if (v != 0)
            h->data_start = rel_ofs(0x34, v);
    }
    /* A data start inside the fixed header is legal: the fields beyond it read as zero. */
    if (h->data_start == 0 || h->data_start >= h->eof)
        return VGM_E_DATA_OFS;

    /* Header fields exist up to the data start; older versions define fewer fields. */
    hdr_end = h->data_start;
    if (h->version < 0x151 && hdr_end > 0x40)
        hdr_end = 0x40;

    h->total_samples = field32(buf, hdr_end, 0x18);
    h->loop_samples  = field32(buf, hdr_end, 0x20);
    h->rate          = field32(buf, hdr_end, 0x24);

    h->gd3 = rel_ofs(0x14, field32(buf, hdr_end, 0x14));
    if (h->gd3 != 0 && (h->gd3 < h->data_start || h->gd3 > size - 12)) {
        h->flags |= VGM_F_BAD_GD3;
        h->gd3 = 0;
    }

    h->loop_offset = rel_ofs(0x1C, field32(buf, hdr_end, 0x1C));
    if (h->loop_offset != 0 &&
        (h->loop_offset < h->data_start || h->loop_offset >= h->eof || h->loop_samples == 0)) {
        h->flags |= VGM_F_BAD_LOOP;
        h->loop_offset = 0;
    }
    if (h->loop_offset == 0)
        h->loop_samples = 0;

    if (h->version >= 0x151) {
        h->clk_ym3812 = field32(buf, hdr_end, 0x50);
        h->clk_ym3526 = field32(buf, hdr_end, 0x54);
        h->clk_y8950  = field32(buf, hdr_end, 0x58);
        h->clk_ymf262 = field32(buf, hdr_end, 0x5C);
        h->loop_mod   = field8(buf, hdr_end, 0x7F);
    }
    if (h->version >= 0x160) {
        h->volume_mod = field8(buf, hdr_end, 0x7C);
        h->loop_base  = (int8_t)field8(buf, hdr_end, 0x7E);
    }

    for (i = 0; i < sizeof(other_clock_ofs); i++) {
        uint32_t o = other_clock_ofs[i];
        if (h->version < 0x151 && o >= 0x38)
            break;
        if (field32(buf, hdr_end, o) & CLK_MASK)
            h->flags |= VGM_F_OTHER_CHIPS;
    }
    /* Prefer the most capable OPL declared; any other OPL type is ignored. */
    {
        static const struct { uint8_t chip; uint8_t ofs; } pref[4] = {
            { VGM_CHIP_YMF262, 0x5C }, { VGM_CHIP_YM3812, 0x50 },
            { VGM_CHIP_YM3526, 0x54 }, { VGM_CHIP_Y8950, 0x58 }
        };
        uint32_t clk = 0;
        for (i = 0; i < 4; i++) {
            uint32_t c = field32(buf, hdr_end, pref[i].ofs);
            if (h->version < 0x151 || !(c & CLK_MASK))
                continue;
            if (h->chip == VGM_CHIP_NONE) {
                h->chip = (vgm_chip_t)pref[i].chip;
                clk = c;
            } else {
                h->flags |= VGM_F_OTHER_CHIPS;
            }
        }
        if (h->chip == VGM_CHIP_NONE)
            return VGM_E_NO_CHIP;
        h->chip_clock = clk & CLK_MASK;
        if (clk & CLK_DUAL)
            h->flags |= VGM_F_DUAL_OPL;
        if (h->chip == VGM_CHIP_Y8950)
            h->flags |= VGM_F_Y8950_ADPCM;
    }
    return VGM_OK;
}

const char *vgm_err_str(vgm_err_t e)
{
    switch (e) {
    case VGM_OK:          return "OK";
    case VGM_E_SHORT:     return "file too short for a VGM header";
    case VGM_E_MAGIC:     return "not a VGM file";
    case VGM_E_DATA_OFS:  return "invalid data offset";
    case VGM_E_NO_CHIP:   return "no OPL chip (YM3526/YM3812/Y8950/YMF262) in this VGM";
    }
    return "unknown error";
}

const char *vgm_chip_name(vgm_chip_t c)
{
    switch (c) {
    case VGM_CHIP_YM3526: return "YM3526 (OPL)";
    case VGM_CHIP_YM3812: return "YM3812 (OPL2)";
    case VGM_CHIP_YMF262: return "YMF262 (OPL3)";
    case VGM_CHIP_Y8950:  return "Y8950 (MSX-AUDIO)";
    default:              return "none";
    }
}

uint32_t vgm_effective_loops(const vgm_header_t *h, uint32_t requested)
{
    uint32_t mod = h->loop_mod ? h->loop_mod : 0x10;
    int32_t n;

    if (requested == 0)
        return 0;
    if (requested > 0xFFFF)
        requested = 0xFFFF;
    n = (int32_t)((requested * mod + 8) / 16) - h->loop_base;
    return n < 1 ? 1 : (uint32_t)n;
}

uint32_t vgm_play_samples(const vgm_header_t *h, uint32_t loops)
{
    uint64_t t = h->total_samples;
    if (h->loop_offset && loops > 1)
        t += (uint64_t)h->loop_samples * (loops - 1);
    return t > 0xFFFFFFFFULL ? 0xFFFFFFFFUL : (uint32_t)t;
}
