/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* opl.c - see opl.h */
#include <stdio.h>
#include <string.h>
#include "core/oplvol.h"
#include "core/timebase.h"
#include "sys/io.h"
#include "sys/pit.h"
#include "dev/opl.h"

#define op_ofs oplvol_op_ofs

void opl_open(opl_t *o, uint16_t base, int opl3, opl_delay_t delay, unsigned a, unsigned d)
{
    memset(o, 0, sizeof(*o));
    o->base = base;
    o->opl3 = (uint8_t)(opl3 != 0);
    o->delay = (uint8_t)delay;
    switch (delay) {
    case OPL_DELAY_NONE: break;
    case OPL_DELAY_OPL3: o->d_addr = 1; o->d_data = 1; break;
    case OPL_DELAY_Z486: o->d_addr = (uint16_t)tb_us_to_pit(3);
                         o->d_data = (uint16_t)tb_us_to_pit(3); break;
    case OPL_DELAY_OPL2: o->d_addr = (uint16_t)tb_us_to_pit(4);
                         o->d_data = (uint16_t)tb_us_to_pit(24); break;
    case OPL_DELAY_US:   if (a > 1000) a = 1000;
                         if (d > 1000) d = 1000;
                         o->d_addr = (uint16_t)tb_us_to_pit(a);
                         o->d_data = (uint16_t)tb_us_to_pit(d); break;
    case OPL_DELAY_IO:   if (a > 1000) a = 1000;
                         if (d > 1000) d = 1000;
                         o->d_addr = (uint16_t)a;
                         o->d_data = (uint16_t)d; break;
    }
    o->arg_a = (uint16_t)a;
    o->arg_d = (uint16_t)d;
    memset(o->tl_hw, 0xFF, sizeof(o->tl_hw));
}

static int is_tl(uint8_t reg)
{
    return reg >= 0x40 && reg <= 0x55 && (reg & 7) < 6;
}

/* One register write to the chip, with the configured delays. No shadow update. */
static void hw_write(opl_t *o, unsigned bank, uint8_t reg, uint8_t val)
{
    uint16_t port = (uint16_t)(o->base + (bank << 1));
    if (is_tl(reg)) {
        if (bank && !(o->shadow[1][0x05] & 1)) {
            /* NEW = 0 (or not known to be 1): the chip may take a bank-1
             * write as bank 0, so neither copy can be trusted. */
            o->tl_hw[0][reg - 0x40] = 0xFFFF;
            o->tl_hw[1][reg - 0x40] = 0xFFFF;
        } else {
            o->tl_hw[bank][reg - 0x40] = val;
        }
    }
    if (o->delay == OPL_DELAY_IO) {
        unsigned i;
        io_out8(port, reg);
        for (i = 0; i < o->d_addr; i++)
            (void)io_in8(o->base);
        io_out8((uint16_t)(port + 1), val);
        for (i = 0; i < o->d_data; i++)
            (void)io_in8(o->base);
    } else {
        io_out8(port, reg);
        if (o->d_addr)
            pit_delay(o->d_addr);
        io_out8((uint16_t)(port + 1), val);
        if (o->d_data)
            pit_delay(o->d_data);
    }
}

static int nbanks(const opl_t *o)
{
    return o->opl3 ? 2 : 1;
}

/* Write every operator's TL from the shadow, with the attenuation on carriers. */
/* Send the TL registers whose attenuated value differs from what the chip
 * holds, at most max_writes of them. Returns 1 if more remain. */
static int apply_tl(opl_t *o, unsigned max_writes)
{
    int b, i;
    unsigned n = 0;
    for (b = 0; b < nbanks(o); b++)
        for (i = 0; i < 18; i++) {
            uint8_t r = (uint8_t)(0x40 + op_ofs[i]), v = o->shadow[b][r];
            if (o->att && oplvol_is_carrier((const uint8_t (*)[256])o->shadow, b, op_ofs[i]))
                v = oplvol_tl(v, o->att);
            if (o->tl_hw[b][r - 0x40] == v)     /* a fade step changes only the carriers */
                continue;
            if (n == max_writes)
                return 1;
            hw_write(o, (unsigned)b, r, v);
            n++;
        }
    o->tl_dirty = 0;
    return 0;
}

int opl_update_tl(opl_t *o, unsigned max_writes)
{
    return o->tl_dirty ? apply_tl(o, max_writes) : 0;
}

void opl_write(void *dev, uint8_t bank, uint8_t reg, uint8_t val)
{
    opl_t *o = dev;

    bank &= 1;
    if (bank && !o->opl3)
        return;
    o->shadow[bank][reg] = val;
    if (o->att && is_tl(reg) &&
        oplvol_is_carrier((const uint8_t (*)[256])o->shadow, bank, (uint8_t)(reg - 0x40)))
        val = oplvol_tl(val, o->att);
    hw_write(o, bank, reg, val);
    if (o->att && oplvol_affects_carriers(bank, reg))
        o->tl_dirty = 1;                /* the set of carriers may have changed */
}

void opl_write_shadow(void *dev, uint8_t bank, uint8_t reg, uint8_t val)
{
    opl_t *o = dev;
    bank &= 1;
    if (bank && !o->opl3)
        return;
    o->shadow[bank][reg] = val;
}

void opl_set_atten(opl_t *o, unsigned att)
{
    if (att > 63)
        att = 63;
    if (att == o->att)
        return;
    o->att = (uint8_t)att;
    apply_tl(o, ~0u);
}

void opl_set_atten_lazy(opl_t *o, unsigned att)
{
    if (att > 63)
        att = 63;
    if (att == o->att)
        return;
    o->att = (uint8_t)att;
    o->tl_dirty = 1;
}

/* Silence without touching the shadow: fastest release, key off, rhythm off. */
static void raw_silence(opl_t *o)
{
    int b, i;
    if (o->opl3)
        hw_write(o, 1, 0x05, 0x01);
    for (b = 0; b < nbanks(o); b++) {
        for (i = 0; i < 18; i++) {
            hw_write(o, (unsigned)b, (uint8_t)(0x80 + op_ofs[i]), 0xFF);
            hw_write(o, (unsigned)b, (uint8_t)(0x40 + op_ofs[i]), 0x3F);
        }
        for (i = 0; i < 9; i++)
            hw_write(o, (unsigned)b, (uint8_t)(0xB0 + i), 0x00);
        if (b == 0)
            hw_write(o, 0, 0xBD, 0x00);
    }
}

void opl_shadow_reset(opl_t *o)
{
    int b, i;
    memset(o->shadow, 0, sizeof(o->shadow));
    for (b = 0; b < 2; b++)
        for (i = 0; i < 18; i++)
            o->shadow[b][0x40 + op_ofs[i]] = 0x3F;
    o->shadow[0][0x04] = 0x80;
}

void opl_flush(opl_t *o)
{
    static const uint8_t groups[6] = { 0x20, 0x40, 0x60, 0x80, 0xE0, 0 };
    int b, g, i;

    raw_silence(o);
    pit_delay(tb_us_to_pit(5000));
    /* NEW is 1 from raw_silence (OPL3), so both banks are addressable now. */
    for (b = 0; b < nbanks(o); b++) {
        for (g = 0; groups[g]; g++)
            for (i = 0; i < 18; i++) {
                uint8_t r = (uint8_t)(groups[g] + op_ofs[i]), v = o->shadow[b][r];
                if (groups[g] == 0x40 && o->att &&
                    oplvol_is_carrier((const uint8_t (*)[256])o->shadow, b, op_ofs[i]))
                    v = oplvol_tl(v, o->att);
                hw_write(o, (unsigned)b, r, v);
            }
        for (i = 0; i < 9; i++) {
            hw_write(o, (unsigned)b, (uint8_t)(0xA0 + i), o->shadow[b][0xA0 + i]);
            hw_write(o, (unsigned)b, (uint8_t)(0xC0 + i), o->shadow[b][0xC0 + i]);
        }
    }
    hw_write(o, 0, 0x08, o->shadow[0][0x08]);
    if (o->opl3)
        hw_write(o, 1, 0x04, o->shadow[1][0x04]);
    hw_write(o, 0, 0xBD, o->shadow[0][0xBD]);
    for (b = 0; b < nbanks(o); b++)
        for (i = 0; i < 9; i++)
            hw_write(o, (unsigned)b, (uint8_t)(0xB0 + i), o->shadow[b][0xB0 + i]);
    if (o->opl3)
        hw_write(o, 1, 0x05, o->shadow[1][0x05]);
}

void opl_silence(opl_t *o)
{
    int b, i;
    uint8_t new_bit = o->shadow[1][0x05];

    if (o->opl3)
        opl_write(o, 1, 0x05, 0x01);            /* NEW = 1: bank 1 addressable */
    for (b = 0; b < nbanks(o); b++) {
        for (i = 0; i < 18; i++) {
            opl_write(o, (uint8_t)b, (uint8_t)(0x80 + op_ofs[i]), 0xFF);  /* SL = 15, RR = 15 */
            opl_write(o, (uint8_t)b, (uint8_t)(0x40 + op_ofs[i]), 0x3F);  /* TL = max attenuation */
        }
        for (i = 0; i < 9; i++)
            opl_write(o, (uint8_t)b, (uint8_t)(0xB0 + i),
                      (uint8_t)(o->shadow[b][0xB0 + i] & ~0x20));          /* key off */
        opl_write(o, (uint8_t)b, 0xBD, 0x00);   /* rhythm off (bank 0 only, harmless on 1) */
    }
    if (o->opl3)
        opl_write(o, 1, 0x05, new_bit);         /* NEW as the music left it */
    pit_delay(tb_us_to_pit(10000));             /* let the fastest release finish */
}

void opl_reset(opl_t *o)
{
    int b, r;

    o->att = 0;
    opl_silence(o);
    if (o->opl3)
        opl_write(o, 1, 0x05, 0x01);            /* NEW = 1 while bank 1 is cleared */
    for (b = 0; b < nbanks(o); b++) {
        for (r = 0x20; r <= 0xF5; r++)
            opl_write(o, (uint8_t)b, (uint8_t)r, 0x00);
        for (r = 0; r < 18; r++)
            opl_write(o, (uint8_t)b, (uint8_t)(0x40 + op_ofs[r]), 0x3F);
        opl_write(o, (uint8_t)b, 0x08, 0x00);
        opl_write(o, (uint8_t)b, 0x01, 0x00);
    }
    opl_write(o, 0, 0x04, 0x60);                /* mask and reset the timers */
    opl_write(o, 0, 0x04, 0x80);
    if (o->opl3) {
        opl_write(o, 1, 0x04, 0x00);            /* 4-operator connections off */
        opl_write(o, 1, 0x05, 0x00);            /* NEW = 0: OPL2-compatible */
    }
}

const char *opl_delay_name(const opl_t *o)
{
    static char buf[32];
    switch (o->delay) {
    case OPL_DELAY_NONE: return "none";
    case OPL_DELAY_OPL3: return "OPL3";
    case OPL_DELAY_OPL2: return "OPL2";
    case OPL_DELAY_Z486: return "z486 (3/3 us)";
    case OPL_DELAY_US:
        sprintf(buf, "%u/%u us", o->arg_a, o->arg_d);
        return buf;
    case OPL_DELAY_IO:
        sprintf(buf, "%u/%u port reads", o->arg_a, o->arg_d);
        return buf;
    }
    return "?";
}
