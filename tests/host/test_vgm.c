/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test_vgm.c - header, GD3 and interpreter tests, including a mutation fuzz run. */
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "core/chipmap.h"
#include "core/gd3.h"
#include "core/vgmexec.h"
#include "core/vgmhdr.h"

static void w32(uint8_t *p, uint32_t v)
{
    p[0] = v & 0xFF; p[1] = (v >> 8) & 0xFF; p[2] = (v >> 16) & 0xFF; p[3] = v >> 24;
}

/* Minimal v1.51 YM3812 file: header 0x80 bytes, then 'data', then 0x66. */
static uint32_t mk(uint8_t *buf, const uint8_t *data, uint32_t n)
{
    memset(buf, 0, 0x80);
    memcpy(buf, "Vgm ", 4);
    w32(buf + 0x08, 0x151);
    w32(buf + 0x34, 0x80 - 0x34);
    w32(buf + 0x50, 3579545);
    memcpy(buf + 0x80, data, n);
    buf[0x80 + n] = 0x66;
    w32(buf + 0x04, 0x80 + n + 1 - 4);
    return 0x80 + n + 1;
}

typedef struct { uint32_t n; uint8_t bank[64], reg[64], val[64]; } log_t;

static void log_write(void *ctx, uint8_t bank, uint8_t reg, uint8_t val)
{
    log_t *l = ctx;
    if (l->n < 64) {
        l->bank[l->n] = bank; l->reg[l->n] = reg; l->val[l->n] = val;
    }
    l->n++;
}

static void sink(void *ctx, uint8_t bank, uint8_t reg, uint8_t val)
{
    (void)ctx; (void)bank; (void)reg; (void)val;
}

static void test_header(void)
{
    uint8_t buf[512];
    vgm_header_t h;
    static const uint8_t d[] = { 0x5A, 0x20, 0x01, 0x61, 0x10, 0x00 };
    uint32_t n = mk(buf, d, sizeof(d));

    CHECK(vgm_parse_header(buf, n, &h) == VGM_OK);
    CHECK(h.chip == VGM_CHIP_YM3812);
    CHECK_EQ_U64(h.chip_clock, 3579545);
    CHECK_EQ_U64(h.data_start, 0x80);
    CHECK_EQ_U64(h.eof, n);
    CHECK(h.flags == 0);

    CHECK(vgm_parse_header(buf, 0x3F, &h) == VGM_E_SHORT);
    buf[0] = 'X';
    CHECK(vgm_parse_header(buf, n, &h) == VGM_E_MAGIC);
    buf[0] = 'V';

    /* Dual-chip bit and OPL3 preference. */
    w32(buf + 0x5C, 0x40000000UL | 14318180);
    CHECK(vgm_parse_header(buf, n, &h) == VGM_OK);
    CHECK(h.chip == VGM_CHIP_YMF262);
    CHECK(h.flags & VGM_F_DUAL_OPL);
    w32(buf + 0x5C, 0);

    /* Before v1.51 the OPL clocks do not exist. */
    w32(buf + 0x08, 0x150);
    CHECK(vgm_parse_header(buf, n, &h) == VGM_E_NO_CHIP);
    w32(buf + 0x08, 0x151);

    /* Fields at or beyond the data start read as zero. */
    w32(buf + 0x34, 0x4C - 0x34);           /* data starts at 0x4C, before the 0x50 clock */
    CHECK(vgm_parse_header(buf, n, &h) == VGM_E_NO_CHIP);
    w32(buf + 0x34, 0x80 - 0x34);

    /* Other chips flagged, loop sanity, EOF clamp, offset overflow. */
    w32(buf + 0x0C, 3579545);
    w32(buf + 0x1C, 0xFFFFFFF0);
    w32(buf + 0x20, 100);
    w32(buf + 0x04, 0xFFFFFFFF);
    CHECK(vgm_parse_header(buf, n, &h) == VGM_OK);
    CHECK(h.flags & VGM_F_OTHER_CHIPS);
    CHECK(h.flags & VGM_F_BAD_LOOP);
    CHECK(h.flags & VGM_F_BAD_EOF);
    CHECK_EQ_U64(h.loop_offset, 0);
    CHECK_EQ_U64(h.eof, n);
}

static void test_loops(void)
{
    vgm_header_t h;
    memset(&h, 0, sizeof(h));
    CHECK_EQ_U64(vgm_effective_loops(&h, 0), 0);
    CHECK_EQ_U64(vgm_effective_loops(&h, 2), 2);
    h.loop_mod = 0x20; h.loop_base = 1;
    CHECK_EQ_U64(vgm_effective_loops(&h, 2), 3);
    h.loop_mod = 0x08; h.loop_base = 0;
    CHECK_EQ_U64(vgm_effective_loops(&h, 3), 2);    /* (3*8+8)/16 = 2 */
    h.loop_mod = 0; h.loop_base = 10;
    CHECK_EQ_U64(vgm_effective_loops(&h, 2), 1);    /* clamped to 1 */
    h.loop_base = -2;
    CHECK_EQ_U64(vgm_effective_loops(&h, 1), 3);

    memset(&h, 0, sizeof(h));
    h.total_samples = 1000; h.loop_offset = 0x80; h.loop_samples = 300;
    CHECK_EQ_U64(vgm_play_samples(&h, 1), 1000);
    CHECK_EQ_U64(vgm_play_samples(&h, 3), 1600);
}

static void test_exec(void)
{
    uint8_t buf[512];
    vgm_header_t h;
    vgm_exec_t e;
    log_t l;
    static const uint8_t d[] = {
        0x5A, 0x20, 0x01,               /* write */
        0x61, 0x34, 0x12,               /* wait 0x1234 */
        0x62, 0x63, 0x70, 0x7F,         /* 735, 882, 1, 16 */
        0x87,                           /* DAC + wait 7 */
        0x5E, 0xB0, 0x20,               /* YMF262 write on a YM3812 file: skipped */
        0x41, 0x00, 0x00,               /* reserved, 2 operands (v1.60+); 1 before */
        0x5A, 0xB0, 0x31
    };
    uint32_t n = mk(buf, d, sizeof(d)), s, waits[8], i = 0;

    w32(buf + 0x08, 0x160);
    CHECK(vgm_parse_header(buf, n, &h) == VGM_OK);
    memset(&l, 0, sizeof(l));
    vgm_exec_init(&e, buf, &h, 1, h.eof, log_write, &l);
    while ((s = vgm_exec_run(&e, 100)) != 0 && i < 8)
        waits[i++] = s;
    CHECK_EQ_U64(i, 6);
    CHECK_EQ_U64(waits[0], 0x1234);
    CHECK_EQ_U64(waits[1], 735);
    CHECK_EQ_U64(waits[2], 882);
    CHECK_EQ_U64(waits[3], 1);
    CHECK_EQ_U64(waits[4], 16);
    CHECK_EQ_U64(waits[5], 7);
    CHECK(e.state == VGM_ENDED);
    CHECK_EQ_U64(e.samples, 0x1234 + 735 + 882 + 1 + 16 + 7);
    CHECK_EQ_U64(l.n, 2);
    CHECK(l.reg[1] == 0xB0 && l.val[1] == 0x31);
    CHECK_EQ_U64(e.skipped, 3);

    /* Same file as v1.51: 0x41 takes one operand, so the stream is misparsed
     * differently but must still terminate inside the buffer. */
    w32(buf + 0x08, 0x151);
    CHECK(vgm_parse_header(buf, n, &h) == VGM_OK);
    vgm_exec_init(&e, buf, &h, 1, h.eof, sink, NULL);
    for (i = 0; i < 100 && e.state == VGM_RUNNING; i++)
        vgm_exec_run(&e, 100);
    CHECK(e.state != VGM_RUNNING);

    /* OPL3 file on OPL2 hardware: the chip map drops port-1 writes. */
    {
        static const uint8_t d3[] = { 0x5F, 0x05, 0x01, 0x5E, 0xB0, 0x20, 0x5F, 0xB0, 0x20 };
        chipmap_t m;
        n = mk(buf, d3, sizeof(d3));
        w32(buf + 0x50, 0);
        w32(buf + 0x5C, 14318180);
        CHECK(vgm_parse_header(buf, n, &h) == VGM_OK);
        memset(&l, 0, sizeof(l));
        chipmap_init(&m, &h, 0, CHIPMAP_PAN_STEREO, log_write, &l);
        vgm_exec_init(&e, buf, &h, 1, h.eof, chipmap_write, &m);
        vgm_exec_run(&e, 100);
        CHECK(e.state == VGM_ENDED);
        CHECK_EQ_U64(e.writes, 3);
        CHECK_EQ_U64(l.n, 1);
        CHECK_EQ_U64(m.dropped, 2);
        memset(&l, 0, sizeof(l));
        chipmap_init(&m, &h, 1, CHIPMAP_PAN_STEREO, log_write, &l);
        vgm_exec_init(&e, buf, &h, 1, h.eof, chipmap_write, &m);
        vgm_exec_run(&e, 100);
        CHECK_EQ_U64(l.n, 3);
        CHECK(l.bank[0] == 1 && l.reg[0] == 0x05);
    }
}

/* Progressive loading: execution stops at 'avail' and resumes when it grows,
 * producing exactly the same writes and time as a fully loaded run. */
static void test_progressive(void)
{
    uint8_t buf[512];
    vgm_header_t h;
    vgm_exec_t e, f;
    log_t l1, l2;
    static const uint8_t d[] = {
        0x5A, 0x20, 0x01, 0x61, 0x10, 0x00, 0x67, 0x66, 0x00, 0x08, 0x00, 0x00, 0x00,
        1, 2, 3, 4, 5, 6, 7, 8, 0x5A, 0xB0, 0x20, 0x7F, 0x5A, 0xB0, 0x00, 0x62
    };
    uint32_t n = mk(buf, d, sizeof(d)), avail, total = 0, stalls = 0;

    CHECK(vgm_parse_header(buf, n, &h) == VGM_OK);
    memset(&l1, 0, sizeof(l1));
    memset(&l2, 0, sizeof(l2));
    vgm_exec_init(&f, buf, &h, 1, h.eof, log_write, &l1);
    while (f.state == VGM_RUNNING)
        vgm_exec_run(&f, 100);

    avail = h.data_start;
    vgm_exec_init(&e, buf, &h, 1, avail, log_write, &l2);
    while (e.state == VGM_RUNNING) {
        uint32_t w = vgm_exec_run(&e, 100);
        total += w;
        if (e.stalled) {
            CHECK(w == 0 && e.state == VGM_RUNNING);
            stalls++;
            avail += 1;                         /* loader delivers one byte at a time */
            e.avail = avail < h.eof ? avail : h.eof;
        }
        if (stalls > 1000) break;
    }
    CHECK(e.state == VGM_ENDED);
    CHECK(stalls > 5);
    CHECK_EQ_U64(e.underruns, stalls);
    CHECK_EQ_U64(e.samples, f.samples);
    CHECK_EQ_U64(total, f.samples);
    CHECK_EQ_U64(l2.n, l1.n);
    CHECK(memcmp(l1.reg, l2.reg, sizeof(l1.reg)) == 0 && memcmp(l1.val, l2.val, sizeof(l1.val)) == 0);
}

static void test_loop_exec(void)
{
    uint8_t buf[512];
    vgm_header_t h;
    vgm_exec_t e;
    static const uint8_t d[] = { 0x5A, 0x20, 0x01, 0x61, 0x64, 0x00, 0x5A, 0xB0, 0x20, 0x61, 0x0A, 0x00 };
    uint32_t n = mk(buf, d, sizeof(d)), passes;

    w32(buf + 0x18, 110);
    w32(buf + 0x1C, 0x80 + 6 - 0x1C);
    w32(buf + 0x20, 10);
    CHECK(vgm_parse_header(buf, n, &h) == VGM_OK);
    for (passes = 1; passes <= 4; passes++) {
        vgm_exec_init(&e, buf, &h, passes, h.eof, sink, NULL);
        while (e.state == VGM_RUNNING)
            vgm_exec_run(&e, 7);        /* small budget exercises resumption */
        CHECK(e.state == VGM_ENDED);
        CHECK_EQ_U64(e.samples, 100 + 10 * passes);
        CHECK_EQ_U64(e.loop_pass, passes);
        CHECK_EQ_U64(e.samples, vgm_play_samples(&h, passes));
    }
    /* Forever: still running after many passes. */
    vgm_exec_init(&e, buf, &h, 0, h.eof, sink, NULL);
    while (e.samples < 100000 && e.state == VGM_RUNNING)
        vgm_exec_run(&e, 64);
    CHECK(e.state == VGM_RUNNING);
}

static void test_gd3(void)
{
    uint8_t buf[256];
    gd3_t g;
    static const uint16_t s[] = {
        'A', 0xE9, ' ', ' ', 'b', 0,            /* track EN: "A\x82 b" */
        0x30C6, 0,                              /* track JP */
        0, 0x30B2, 0x30FC, 0,                   /* game EN empty -> JP "??" */
        0, 0, 0, 0, 0, 0, 0, 0
    };
    uint32_t i, p = 12;

    memcpy(buf, "Gd3 ", 4);
    w32(buf + 4, 0x100);
    for (i = 0; i < sizeof(s) / 2; i++) {
        buf[p++] = s[i] & 0xFF;
        buf[p++] = s[i] >> 8;
    }
    w32(buf + 8, p - 12);
    CHECK(gd3_parse(buf, p, 0, &g) == 0);           /* offset 0 means none */
    CHECK(gd3_parse(buf, p - 1, 1, &g) == 0);       /* no magic there */
    {
        uint8_t big[300];
        memset(big, 0, sizeof(big));
        memcpy(big + 16, buf, p);
        CHECK(gd3_parse(big, 16 + p, 16, &g) == 1);
        CHECK(strcmp(gd3_get(&g, GD3_TRACK_EN), "A\x82 b") == 0);
        CHECK(strcmp(gd3_get(&g, GD3_GAME_EN), "??") == 0);
        /* Truncated tag: whatever is readable, no overrun. */
        CHECK(gd3_parse(big, 16 + 15, 16, &g) == 1);
        CHECK(strcmp(g.field[GD3_TRACK_EN], "A") == 0);
    }
    CHECK(gd3_to_cp437(0xFF2D) == 'M');
    CHECK(gd3_to_cp437(0x00FC) == 0x81);
    CHECK(gd3_to_cp437(0x2019) == '\'');
    CHECK(gd3_to_cp437('\n') == ' ');
}

/* Random mutations of a valid file: parsing and execution must stay inside the
 * buffer (ASan) and terminate. */
static void test_fuzz(void)
{
    static const uint8_t d[] = {
        0x5A, 0x20, 0x01, 0x61, 0x64, 0x00, 0x67, 0x66, 0x00, 0x04, 0x00, 0x00, 0x00,
        1, 2, 3, 4, 0x5A, 0xB0, 0x20, 0x7F, 0x62, 0xE0, 0, 0, 0, 0, 0x50, 0x10, 0x63
    };
    uint8_t base[512];
    uint32_t n = mk(base, d, sizeof(d)), iter, x = 0xC0FFEE;

    w32(base + 0x1C, 0x80 + 3 - 0x1C);
    w32(base + 0x20, 50);
    for (iter = 0; iter < 50000; iter++) {
        uint8_t *buf;
        uint32_t len = n, k, muts, steps;
        vgm_header_t h;
        vgm_exec_t e;

        x = x * 1664525u + 1013904223u;
        muts = 1 + (x >> 28);
        if ((x >> 8) % 7 == 0)
            len = (x >> 12) % n;            /* truncated copy */
        buf = malloc(len ? len : 1);
        memcpy(buf, base, len);
        for (k = 0; k < muts && len; k++) {
            x = x * 1664525u + 1013904223u;
            buf[(x >> 8) % len] = (uint8_t)(x >> 24);
        }
        if (vgm_parse_header(buf, len, &h) == VGM_OK) {
            CHECK(h.eof <= len && h.data_start < h.eof);
            vgm_exec_init(&e, buf, &h, 1 + (x & 3), (x & 8) ? h.eof : h.data_start, sink, NULL);
            for (steps = 0; steps < 100000 && e.state == VGM_RUNNING; steps++) {
                vgm_exec_run(&e, 256);
                if (e.stalled)                  /* loader catches up in growing steps */
                    e.avail = (e.avail + 7 < h.eof) ? e.avail + 7 : h.eof;
            }
            CHECK(e.state != VGM_RUNNING);
            CHECK(e.pos <= h.eof);
        }
        free(buf);
    }
}

void test_vgm(void)
{
    test_header();
    test_loops();
    test_exec();
    test_loop_exec();
    test_progressive();
    test_gd3();
    test_fuzz();
}
