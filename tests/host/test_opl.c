/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * test_opl.c - src/dev/opl.c against a simulated OPL.
 *
 * The simulated chip has two register banks; with NEW (bank 1, reg 05h
 * bit 0) clear, a write addressed to bank 1 lands in bank 0, except reg 05h
 * itself (as on the z486 core). The tests check that opl_reset() always
 * leaves the chip in the full reset state, whatever was played, faded,
 * paused or seeked before, while writing far less after a track than the
 * first, complete reset; that no TL is ever lowered below 3Fh during a
 * reset; and that release rates are cleared only after the release wait.
 */
#include <stdint.h>
#include <string.h>
#include "test.h"
#include "core/oplvol.h"
#include "dev/opl.h"
#include "sys/pit.h"

#define BASE 0x388

static uint8_t  chip[2][256];
static unsigned latch_bank, latch_reg;
static unsigned writes;
static int      in_reset;               /* checks below apply */
static int      waited;                 /* a pit_delay of >= 5 ms since silence */
static int      bad_tl, early_rr;

uint8_t io_in8(uint16_t port)
{
    (void)port;
    return 0;
}

static int is_tl(unsigned r) { return r >= 0x40 && r <= 0x55 && (r & 7) < 6; }
static int is_rr(unsigned r) { return r >= 0x80 && r <= 0x95 && (r & 7) < 6; }

void io_out8(uint16_t port, uint8_t v)
{
    unsigned off = (unsigned)(port - BASE);
    if (off == 0 || off == 2) {
        latch_bank = off >> 1;
        latch_reg = v;
        return;
    }
    if (off == 1 || off == 3) {
        unsigned b = latch_bank;
        if (b == 1 && !(chip[1][0x05] & 1) && latch_reg != 0x05)
            b = 0;                                  /* NEW = 0: bank 1 aliases bank 0 */
        chip[b][latch_reg] = v;
        writes++;
        if (in_reset) {
            if (is_tl(latch_reg) && (v & 0x3F) != 0x3F)
                bad_tl++;
            if (is_rr(latch_reg) && (v & 0x0F) != 0x0F && !waited)
                early_rr++;
        }
    }
}

void pit_delay(uint32_t clocks)
{
    if (clocks >= 5000)                             /* 5 ms = 5966 clocks */
        waited = 1;
}

/* The state a complete reset leaves (the registers it is responsible for). */
static int chip_is_reset(int opl3)
{
    unsigned b, r;
    for (b = 0; b < (opl3 ? 2u : 1u); b++) {
        for (r = 0x20; r <= 0xF5; r++) {
            uint8_t want = is_tl(r) ? 0x3F : 0x00;
            if (chip[b][r] != want) {
                fprintf(stderr, "  bank %u reg %02X = %02X, want %02X\n", b, r, chip[b][r], want);
                return 0;
            }
        }
        if (chip[b][0x08] || chip[b][0x01])
            return 0;
    }
    if (chip[0][0x04] != 0x80)
        return 0;
    if (opl3 && (chip[1][0x04] || chip[1][0x05]))
        return 0;
    return 1;
}

static unsigned do_reset(opl_t *o)
{
    unsigned w0 = writes;
    in_reset = 1;
    waited = 0;
    opl_reset(o);
    in_reset = 0;
    return writes - w0;
}

static uint32_t rng = 12345;
static unsigned rnd(unsigned n)
{
    rng = rng * 1103515245u + 12345u;
    return (rng >> 16) % n;
}

/* Some "music": random writes to the registers a track uses. */
static void play(opl_t *o, int opl3, unsigned n, int allow_alias)
{
    unsigned i;
    if (opl3 && !allow_alias)
        opl_write(o, 1, 0x05, 0x01);                /* NEW = 1 first, as OPL3 music does */
    for (i = 0; i < n; i++) {
        unsigned b = opl3 ? rnd(2) : 0, r;
        switch (rnd(8)) {
        case 0:  r = 0xBD; b = 0; break;
        case 1:  r = 0x08; break;
        case 2:  r = opl3 ? 0x04 : 0x08; b = opl3 ? 1 : 0; break;
        default: r = 0x20 + rnd(0xD6); break;
        }
        opl_write(o, (uint8_t)b, (uint8_t)r, (uint8_t)rnd(256));
        if (opl3 && allow_alias && rnd(40) == 0)
            opl_write(o, 1, 0x05, (uint8_t)rnd(2));  /* NEW on and off */
    }
}

static void run(int opl3)
{
    opl_t o;
    unsigned full, w, i, maxw = 0;

    memset(chip, 0xA5, sizeof(chip));               /* whatever another program left */
    chip[1][0x05] = 0;
    opl_open(&o, BASE, opl3, OPL_DELAY_NONE, 0, 0);
    bad_tl = early_rr = 0;

    full = do_reset(&o);
    CHECK(chip_is_reset(opl3));
    CHECK(o.known == 1);

    /* An idle reset writes next to nothing. */
    w = do_reset(&o);
    CHECK(chip_is_reset(opl3));
    CHECK(w <= 4);

    /* Tracks of different sizes, with fade and pause attenuation. */
    for (i = 0; i < 300; i++) {
        play(&o, opl3, 20 + rnd(300), 0);
        if (rnd(3) == 0) {
            opl_set_atten_lazy(&o, rnd(64));
            while (opl_update_tl(&o, 6))
                ;
        }
        if (rnd(5) == 0)
            opl_set_atten(&o, 63);                  /* paused when stopped */
        if (rnd(4) == 0)
            opl_silence(&o);                        /* S key, then the next track */
        w = do_reset(&o);
        if (w > maxw)
            maxw = w;
        CHECK(chip_is_reset(opl3));
    }
    CHECK(maxw < full);

    /* A small track: much less than a full reset. */
    play(&o, opl3, 30, 0);
    w = do_reset(&o);
    CHECK(chip_is_reset(opl3));
    CHECK(w * 2 < full);

    /* Only bank 0 used (OPL2 music on an OPL3): bank 1 is left alone. */
    for (i = 0; i < 20; i++)
        opl_write(&o, 0, (uint8_t)(0xA0 + rnd(9)), (uint8_t)rnd(256));
    w = do_reset(&o);
    CHECK(chip_is_reset(opl3));
    CHECK(w <= 20 + 18 + 9 + 4);                    /* the notes, their RRs, key offs */
    CHECK(do_reset(&o) <= 4);                       /* idle: timer reset, NEW on and off */

    /* Bank-1 writes with NEW = 0 alias bank 0: the next reset is complete. */
    if (opl3) {
        for (i = 0; i < 100; i++) {
            play(&o, opl3, 50 + rnd(200), 1);
            CHECK(do_reset(&o) > 0);
            CHECK(chip_is_reset(opl3));
        }
        opl_write(&o, 1, 0x05, 0x00);
        opl_write(&o, 1, 0x40, 0x00);               /* lands in bank 0 */
        CHECK(o.known == 0);
        w = do_reset(&o);
        CHECK(w >= full - 2);
        CHECK(chip_is_reset(opl3));
    }

    /* A seek rebuilds the shadow without the chip; flush sends it. */
    for (i = 0; i < 50; i++) {
        unsigned r;
        play(&o, opl3, 100, 0);
        opl_shadow_reset(&o);
        for (r = 0; r < 200; r++)
            opl_write_shadow(&o, (uint8_t)(opl3 ? rnd(2) : 0), (uint8_t)(0x20 + rnd(0xD6)),
                             (uint8_t)rnd(256));
        opl_flush(&o);
        do_reset(&o);
        CHECK(chip_is_reset(opl3));
    }

    CHECK(bad_tl == 0);
    CHECK(early_rr == 0);
}

void test_opl(void)
{
    run(1);
    run(0);
}
