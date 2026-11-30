/* opl.c - see opl.h */
#include <stdio.h>
#include <string.h>
#include "core/timebase.h"
#include "sys/io.h"
#include "sys/pit.h"
#include "dev/opl.h"

/* Operator register offsets within a 0x20/0x40/0x60/0x80/0xE0 group. */
static const uint8_t op_ofs[18] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x08, 0x09, 0x0A,
    0x0B, 0x0C, 0x0D, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15
};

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
}

void opl_write(void *dev, uint8_t bank, uint8_t reg, uint8_t val)
{
    opl_t *o = dev;
    uint16_t port;

    bank &= 1;
    if (bank && !o->opl3)
        return;
    port = (uint16_t)(o->base + (bank << 1));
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
    o->shadow[bank][reg] = val;
}

static int nbanks(const opl_t *o)
{
    return o->opl3 ? 2 : 1;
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
