/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * vgmgen.c - generate synthetic VGM test files and their expected register streams.
 *
 * Usage: vgmgen <output directory>
 *
 * Every valid file X.vgm comes with X.ref: the exact text that vgm_dump()
 * must print for it (loop count 2, OPL3 hardware), and for OPL3 files also
 * X.r2 for OPL2 hardware. The reference is computed here from the generator's
 * own record of what it wrote, without using any of the player's parsing or
 * interpreter code, so it is an independent check (AC3).
 *
 * The bad_*.vgm files are malformed on purpose (AC8). Their expected outcome
 * is listed in EXPECT.TXT: "<file> <outcome>", where outcome is one of
 * load-error, header-error, ended, failed.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* ---- byte buffer -------------------------------------------------------- */

typedef struct { uint8_t *b; uint32_t n, cap; } buf_t;

static void put8(buf_t *x, uint8_t v)
{
    if (x->n == x->cap) {
        x->cap = x->cap ? x->cap * 2 : 4096;
        x->b = realloc(x->b, x->cap);
        if (!x->b) { perror("realloc"); exit(1); }
    }
    x->b[x->n++] = v;
}
static void put16(buf_t *x, uint16_t v) { put8(x, v & 0xFF); put8(x, v >> 8); }
static void put32(buf_t *x, uint32_t v) { put16(x, v & 0xFFFF); put16(x, v >> 16); }
static void set32(buf_t *x, uint32_t at, uint32_t v)
{
    x->b[at] = v & 0xFF; x->b[at + 1] = (v >> 8) & 0xFF;
    x->b[at + 2] = (v >> 16) & 0xFF; x->b[at + 3] = v >> 24;
}

/* ---- recorded events ---------------------------------------------------- */

/* One OPL write as the VGM states it: chip 0/1 of a dual file, bank 0/1 (OPL3). */
typedef struct { uint32_t t; uint8_t chip, bank, reg, val; } ev_t;

enum { K_YM3526 = 1, K_YM3812 = 2, K_YMF262 = 3, K_Y8950 = 4 };

typedef struct {
    buf_t    f;                 /* file image */
    uint32_t hdr_size;          /* data start */
    uint8_t  cmd_a, cmd_b;      /* VGM commands for bank 0 / bank 1 (0 = none) */
    int      kind;              /* K_*: the chip the file declares */
    int      dual;              /* dual-chip bit set: second-chip commands are played */
    int      cur;               /* chip used by w() and the helpers below */
    uint32_t t;                 /* current time in samples (within section) */
    int      section;           /* 0 = intro, 1 = loop body */
    uint32_t loop_at;           /* file offset of the loop point */
    uint32_t t_intro, t_body;
    ev_t     ev[2][4096];
    uint32_t nev[2];
    uint32_t skipped[2];        /* non-OPL / foreign commands per section */
    uint32_t ncmd_end;          /* 1 if the stream ends with 0x66 */
} gen_t;

static void gen_begin(gen_t *g, uint32_t version, uint32_t hdr_size, uint8_t cmd_a, uint8_t cmd_b)
{
    uint32_t i;
    memset(g, 0, sizeof(*g));
    g->hdr_size = hdr_size;
    g->cmd_a = cmd_a;
    g->cmd_b = cmd_b;
    g->kind = cmd_a == 0x5A ? K_YM3812 : cmd_a == 0x5B ? K_YM3526 :
              cmd_a == 0x5C ? K_Y8950 : K_YMF262;
    put8(&g->f, 'V'); put8(&g->f, 'g'); put8(&g->f, 'm'); put8(&g->f, ' ');
    for (i = 4; i < hdr_size; i++)
        put8(&g->f, 0);
    set32(&g->f, 0x08, version);
    if (version >= 0x150)
        set32(&g->f, 0x34, hdr_size - 0x34);
}

/* Write on chip 'chip' (0/1). The second chip uses the 0xAx form of the command. */
static void wc(gen_t *g, int chip, int bank, uint8_t reg, uint8_t val)
{
    uint8_t cmd = bank ? g->cmd_b : g->cmd_a;
    put8(&g->f, chip ? (uint8_t)(cmd + 0x50) : cmd);
    put8(&g->f, reg);
    put8(&g->f, val);
    if (g->nev[g->section] >= 4096) { fprintf(stderr, "too many events\n"); exit(1); }
    g->ev[g->section][g->nev[g->section]++] = (ev_t){ g->t, (uint8_t)chip, (uint8_t)bank, reg, val };
}

static void w(gen_t *g, int bank, uint8_t reg, uint8_t val)
{
    wc(g, g->cur, bank, reg, val);
}

/* Wait using a mix of encodings, chosen by the amount. */
static void wait(gen_t *g, uint32_t n)
{
    while (n) {
        uint32_t s;
        if (n >= 882 && (n % 2)) { put8(&g->f, 0x63); s = 882; }
        else if (n >= 735 && !(n % 2)) { put8(&g->f, 0x62); s = 735; }
        else if (n <= 16) { put8(&g->f, (uint8_t)(0x70 + n - 1)); s = n; }
        else { s = n > 65535 ? 65535 : n; put8(&g->f, 0x61); put16(&g->f, (uint16_t)s); }
        g->t += s;
        n -= s;
    }
}

/* A command the player must skip (counted as skipped). */
static void foreign(gen_t *g, const uint8_t *bytes, uint32_t len)
{
    uint32_t i;
    for (i = 0; i < len; i++)
        put8(&g->f, bytes[i]);
    g->skipped[g->section]++;
}

static void loop_point(gen_t *g)
{
    g->t_intro = g->t;
    g->t = 0;
    g->section = 1;
    g->loop_at = g->f.n;
}

static void gen_end(gen_t *g)
{
    if (g->section == 1)
        g->t_body = g->t;
    else
        g->t_intro = g->t;
    put8(&g->f, 0x66);
}

/* Header fields that depend on the finished stream. */
static void gen_finish(gen_t *g, int with_loop)
{
    set32(&g->f, 0x18, g->t_intro + g->t_body);
    if (with_loop) {
        set32(&g->f, 0x1C, g->loop_at - 0x1C);
        set32(&g->f, 0x20, g->t_body);
    }
    set32(&g->f, 0x04, g->f.n - 0x04);
}

static void put_utf16(buf_t *x, const char *latin1)
{
    while (*latin1)
        put16(x, (uint8_t)*latin1++);
    put16(x, 0);
}

static void add_gd3(gen_t *g, const char *const fields[11], const uint16_t *jp_title)
{
    buf_t s = { 0 };
    uint32_t i, at = g->f.n;
    for (i = 0; i < 11; i++) {
        if (i == 1 && jp_title) {
            while (*jp_title) put16(&s, *jp_title++);
            put16(&s, 0);
        } else {
            put_utf16(&s, fields[i]);
        }
    }
    put8(&g->f, 'G'); put8(&g->f, 'd'); put8(&g->f, '3'); put8(&g->f, ' ');
    put32(&g->f, 0x100);
    put32(&g->f, s.n);
    for (i = 0; i < s.n; i++)
        put8(&g->f, s.b[i]);
    free(s.b);
    set32(&g->f, 0x14, at - 0x14);
    set32(&g->f, 0x04, g->f.n - 0x04);
}

/* ---- reference output ---------------------------------------------------- */

/*
 * Expected device writes, written from the mapping rules in docs (chipmap.h
 * comment), independently of chipmap.c:
 *  - OPL3 music: chip 2 dropped; bank 1 dropped on OPL2 hardware.
 *  - OPL2 family: reg 01 consumed (WSE, YM3812 only); E0-F5 ignored unless
 *    WSE, masked to 2 bits; Y8950 ADPCM registers ignored, reg 08 & C0.
 *  - Dual on OPL3 hardware: NEW=1 and 4-op off first; chip 2 -> bank 1;
 *    C0-C8 pan chip 1 left (10h), chip 2 right (20h); chip 2 regs < 20h and
 *    BDh dropped. Dual on OPL2 hardware: chip 2 dropped.
 */
typedef struct { uint32_t dropped, filtered, writes; int wse[2]; } refst_t;

static void ref_ev(const gen_t *g, FILE *fp, refst_t *st, const ev_t *e, uint32_t t, int hw3)
{
    int dualmode = g->dual && hw3 && g->kind != K_YMF262;
    uint8_t reg = e->reg, val = e->val;

    st->writes++;
    if (g->kind == K_YMF262) {
        if (e->chip || (e->bank && !hw3)) { st->dropped++; return; }
        fprintf(fp, "%lu %u %02X %02X\n", (unsigned long)t, e->bank, reg, val);
        return;
    }
    if (e->chip && !dualmode) { st->dropped++; return; }
    if (g->kind == K_Y8950) {
        if (reg == 0x07 || (reg >= 0x09 && reg <= 0x12) || (reg >= 0x15 && reg <= 0x1A)) {
            st->filtered++; return;
        }
        if (reg == 0x08) val &= 0xC0;
    }
    if (reg == 0x01) {
        st->wse[e->chip] = (val & 0x20) && g->kind == K_YM3812;
        st->filtered++;
        return;
    }
    if (reg >= 0xE0 && reg <= 0xF5) {
        if (!st->wse[e->chip]) { st->filtered++; return; }
        val &= 3;
    }
    if (dualmode) {
        if (reg >= 0xC0 && reg <= 0xC8) val = (uint8_t)((val & 0x0F) | (e->chip ? 0x20 : 0x10));
        if (e->chip && (reg < 0x20 || reg == 0xBD)) { st->dropped++; return; }
    }
    fprintf(fp, "%lu %u %02X %02X\n", (unsigned long)t, e->chip, reg, val);
}

static void write_ref(const gen_t *g, const char *path, uint32_t passes, int hw_opl3, int has_loop)
{
    FILE *fp = fopen(path, "w");
    uint32_t skipped, i, p, t_end;
    refst_t st;
    if (!fp) { perror(path); exit(1); }

    memset(&st, 0, sizeof(st));
    if (!has_loop)
        passes = 1;
    if (g->dual && hw_opl3 && g->kind != K_YMF262)
        fprintf(fp, "0 1 05 01\n0 1 04 00\n");
    for (i = 0; i < g->nev[0]; i++)
        ref_ev(g, fp, &st, &g->ev[0][i], g->ev[0][i].t, hw_opl3);
    for (p = 0; has_loop && p < passes; p++) {
        uint32_t base = g->t_intro + p * g->t_body;
        for (i = 0; i < g->nev[1]; i++)
            ref_ev(g, fp, &st, &g->ev[1][i], base + g->ev[1][i].t, hw_opl3);
    }
    skipped = g->skipped[0] + (has_loop ? passes * g->skipped[1] : 0);
    t_end = g->t_intro + (has_loop ? passes * g->t_body : 0);
    fprintf(fp, "end %lu samples, %lu writes, %lu skipped, %lu dropped, %lu filtered, pass %lu, ended\n",
            (unsigned long)t_end, (unsigned long)st.writes, (unsigned long)skipped,
            (unsigned long)st.dropped, (unsigned long)st.filtered, (unsigned long)passes);
    fclose(fp);
}

static void write_file(const char *dir, const char *name, const uint8_t *b, uint32_t n)
{
    char path[512];
    FILE *fp;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    fp = fopen(path, "wb");
    if (!fp || fwrite(b, 1, n, fp) != n) { perror(path); exit(1); }
    fclose(fp);
}

static void emit(const char *dir, const char *name, gen_t *g, uint32_t passes, int has_loop, int opl3)
{
    char path[512];
    write_file(dir, name, g->f.b, g->f.n);
    snprintf(path, sizeof(path), "%s/%.*s.ref", dir, (int)(strlen(name) - 4), name);
    write_ref(g, path, passes, 1, has_loop);
    if (opl3) {
        snprintf(path, sizeof(path), "%s/%.*s.r2", dir, (int)(strlen(name) - 4), name);
        write_ref(g, path, passes, 0, has_loop);
    }
    free(g->f.b);
    g->f.b = NULL;
}

/* ---- test songs ---------------------------------------------------------- */

static void instrument(gen_t *g, int bank, int ch)
{
    static const uint8_t mod_ofs[9] = { 0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12 };
    uint8_t m = mod_ofs[ch], c = (uint8_t)(m + 3);
    w(g, bank, 0x20 + m, 0x01); w(g, bank, 0x20 + c, 0x01);
    w(g, bank, 0x40 + m, 0x10); w(g, bank, 0x40 + c, 0x00);
    w(g, bank, 0x60 + m, 0xF0); w(g, bank, 0x60 + c, 0xF0);
    w(g, bank, 0x80 + m, 0x77); w(g, bank, 0x80 + c, 0x77);
    w(g, bank, 0xE0 + m, 0x00); w(g, bank, 0xE0 + c, 0x00);
    w(g, bank, 0xC0 + ch, 0x30 | 0x06);
}

static void note(gen_t *g, int bank, int ch, uint16_t fnum, int block, uint32_t on, uint32_t off)
{
    w(g, bank, 0xA0 + ch, fnum & 0xFF);
    w(g, bank, 0xB0 + ch, (uint8_t)(0x20 | (block << 2) | (fnum >> 8)));
    wait(g, on);
    w(g, bank, 0xB0 + ch, (uint8_t)((block << 2) | (fnum >> 8)));
    wait(g, off);
}

static const char *const gd3_fields[11] = {
    "Test Loop", "", "VGMPlay-NG test corpus", "", "Generated", "", "vgmgen", "",
    "2026", "vgmgen", "Synthetic file\nwith two lines"
};

/* OPL2 with intro + loop, every wait encoding, and commands that must be skipped. */
static void gen_opl2loop(const char *dir)
{
    static const uint8_t sn[] = { 0x50, 0x9F }, gg[] = { 0x4F, 0xFF }, rsv30[] = { 0x30, 0x00 };
    static const uint8_t c0[] = { 0xC0, 0x00, 0x00, 0x00 }, e1[] = { 0xE1, 0x00, 0x00, 0x00, 0x00 };
    static const uint8_t opl3w[] = { 0x5E, 0xB0, 0x20 }, dac0[] = { 0x80 };
    static const uint8_t blk[] = { 0x67, 0x66, 0x00, 0x10, 0x00, 0x00, 0x00,
                                   1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    static const uint8_t pcmw[] = { 0x68, 0x66, 0x00, 0, 0, 0, 0, 0, 0, 0x01, 0, 0 };
    gen_t *g = calloc(1, sizeof(*g));
    int i;

    gen_begin(g, 0x151, 0x80, 0x5A, 0);
    set32(&g->f, 0x50, 3579545);
    w(g, 0, 0x01, 0x20);
    instrument(g, 0, 0);
    instrument(g, 0, 1);
    foreign(g, sn, sizeof(sn));
    foreign(g, blk, sizeof(blk));
    note(g, 0, 0, 0x244, 4, 4410, 4410);
    loop_point(g);
    for (i = 0; i < 4; i++) {
        note(g, 0, i & 1, (uint16_t)(0x200 + i * 0x20), 4, 2205, 735 * 2);
        foreign(g, gg, sizeof(gg));
        foreign(g, rsv30, sizeof(rsv30));
        foreign(g, c0, sizeof(c0));
        foreign(g, e1, sizeof(e1));
        foreign(g, opl3w, sizeof(opl3w));
        foreign(g, dac0, sizeof(dac0));
        foreign(g, pcmw, sizeof(pcmw));
        put8(&g->f, 0x83); g->t += 3; g->skipped[g->section]++;  /* YM2612 DAC + wait 3 */
        wait(g, 882 + 1);
        wait(g, 7);
        wait(g, 16);
        wait(g, 12345);
    }
    gen_end(g);
    gen_finish(g, 1);
    add_gd3(g, gd3_fields, NULL);
    emit(dir, "opl2loop.vgm", g, 2, 1, 0);
    free(g);
}

/* OPL3 on both banks, 4-op and NEW, no loop, Latin-1 and Japanese GD3. */
static void gen_opl3(const char *dir)
{
    static const uint16_t jp[] = { 0x30C6, 0x30B9, 0x30C8, 0x3000, 0xFF21, 0 };
    const char *const f[11] = {
        "Caf\xe9 \xc0 la Cr\xe8me", "", "Stra\xdf" "e", "", "PC", "", "M\xfcller", "",
        "1993", "", ""
    };
    gen_t *g = calloc(1, sizeof(*g));
    int i;

    gen_begin(g, 0x171, 0x100, 0x5E, 0x5F);
    set32(&g->f, 0x5C, 14318180);
    w(g, 1, 0x05, 0x01);
    w(g, 1, 0x04, 0x01);
    instrument(g, 0, 0);
    instrument(g, 0, 3);
    instrument(g, 1, 0);
    for (i = 0; i < 6; i++) {
        note(g, i & 1, 0, (uint16_t)(0x180 + i * 0x31), 5, 1000 + i, 500);
        w(g, 0, 0xBD, (uint8_t)(i & 1 ? 0x20 : 0x00));
    }
    w(g, 1, 0x04, 0x00);
    w(g, 1, 0x05, 0x00);
    wait(g, 44100);
    gen_end(g);
    gen_finish(g, 0);
    add_gd3(g, f, jp);
    emit(dir, "opl3.vgm", g, 2, 0, 1);
    free(g);
}

/* YM3526, data offset 0xC0, loop modifier 0x20 and loop base 1: 2 loops -> 3 passes. */
static void gen_opl1(const char *dir)
{
    gen_t *g = calloc(1, sizeof(*g));
    gen_begin(g, 0x160, 0xC0, 0x5B, 0);
    set32(&g->f, 0x54, 3579545);
    g->f.b[0x7E] = 1;       /* loop base */
    g->f.b[0x7F] = 0x20;    /* loop modifier */
    instrument(g, 0, 2);
    loop_point(g);
    note(g, 0, 2, 0x2AE, 3, 3000, 1000);
    gen_end(g);
    gen_finish(g, 1);
    emit(dir, "opl1.vgm", g, 3, 1, 0);
    free(g);
}

/* Metronome for timing tests: one click per second, 10 s loop body. */
static void gen_metro(const char *dir)
{
    gen_t *g = calloc(1, sizeof(*g));
    int i;
    gen_begin(g, 0x151, 0x80, 0x5A, 0);
    set32(&g->f, 0x50, 3579545);
    w(g, 0, 0x01, 0x20);
    instrument(g, 0, 0);
    loop_point(g);
    for (i = 0; i < 10; i++)
        note(g, 0, 0, i ? 0x244 : 0x2D8, 5, 2205, 44100 - 2205);
    gen_end(g);
    gen_finish(g, 1);
    emit(dir, "metro.vgm", g, 2, 1, 0);
    free(g);
}

/* Two YM3812s: stereo pair on one OPL3, chip-2 registers without a bank-1
 * equivalent, and waveform select enabled on chip 1 only. */
static void gen_dual2(const char *dir)
{
    gen_t *g = calloc(1, sizeof(*g));
    int i;
    gen_begin(g, 0x151, 0x80, 0x5A, 0);
    set32(&g->f, 0x50, 0x40000000UL | 3579545);
    g->dual = 1;
    w(g, 0, 0x01, 0x20);                        /* chip 1: WSE on */
    instrument(g, 0, 0);
    w(g, 0, 0xE3, 0x07);                        /* masked to 03 */
    g->cur = 1;
    w(g, 0, 0x01, 0x00);                        /* chip 2: WSE off */
    instrument(g, 0, 0);                        /* its E0 writes are ignored */
    w(g, 0, 0x04, 0x60);                        /* timer reg: bank 0 only -> dropped */
    w(g, 0, 0x08, 0x40);                        /* CSM/NOTE-SEL: dropped */
    g->cur = 0;
    w(g, 0, 0xBD, 0xC0);                        /* chip 1 rhythm reg: kept */
    loop_point(g);
    for (i = 0; i < 4; i++) {
        g->cur = i & 1;
        note(g, 0, 0, (uint16_t)(0x200 + i * 0x40), 4, 3000, 1410);
        if (i == 1)
            w(g, 0, 0xBD, 0x20);                /* chip 2 rhythm: dropped */
    }
    g->cur = 0;
    gen_end(g);
    gen_finish(g, 1);
    emit(dir, "dual2.vgm", g, 2, 1, 1);
    free(g);
}

/* Two YMF262s: only the first can be played on one OPL3. */
static void gen_dual3(const char *dir)
{
    gen_t *g = calloc(1, sizeof(*g));
    gen_begin(g, 0x171, 0x100, 0x5E, 0x5F);
    set32(&g->f, 0x5C, 0x40000000UL | 14318180);
    g->dual = 1;
    instrument(g, 0, 1);
    g->cur = 1;
    w(g, 1, 0x05, 0x01);
    instrument(g, 1, 1);
    note(g, 0, 1, 0x1A0, 4, 2000, 0);
    g->cur = 0;
    note(g, 0, 1, 0x2A0, 4, 2000, 2000);
    gen_end(g);
    gen_finish(g, 0);
    emit(dir, "dual3.vgm", g, 2, 0, 1);
    free(g);
}

/* Y8950: FM part plays like a YM3526; ADPCM registers are ignored. */
static void gen_y8950(const char *dir)
{
    static const uint8_t opl2w[] = { 0x5A, 0xB0, 0x20 };   /* not this file's chip */
    static const uint8_t adpcm[] = { 0x07, 0x09, 0x0A, 0x10, 0x12, 0x15, 0x17, 0x1A };
    gen_t *g = calloc(1, sizeof(*g));
    unsigned i;
    gen_begin(g, 0x151, 0x80, 0x5C, 0);
    set32(&g->f, 0x58, 3579545);
    w(g, 0, 0x01, 0x20);                        /* no WSE on a Y8950 */
    w(g, 0, 0x08, 0x4F);                        /* NOTE-SEL kept, ADPCM bits cleared */
    for (i = 0; i < sizeof(adpcm); i++)
        w(g, 0, adpcm[i], (uint8_t)(0x11 * i));
    instrument(g, 0, 4);
    foreign(g, opl2w, sizeof(opl2w));
    note(g, 0, 4, 0x158, 4, 4410, 4410);
    gen_end(g);
    gen_finish(g, 0);
    emit(dir, "y8950.vgm", g, 2, 0, 0);
    free(g);
}

/* Long, busy OPL3 track for progressive loading and load tests: 5 minutes at
 * 60 frames/s. Audible: 18 voices (both banks) play a slow pentatonic pattern,
 * one new note every 4 frames; every frame also rewrites the modulator level
 * of all 18 voices with varied values (vibrato-like timbre), so the file stays
 * busy (~1.2 MB) and does not compress to nothing. No reference file: the
 * stream is too large to keep. */
static void gen_long(const char *dir)
{
    static const uint16_t scale[5] = { 0x158, 0x182, 0x1B0, 0x204, 0x244 };
    static const uint8_t mod_ofs[9] = { 0x00, 0x01, 0x02, 0x08, 0x09, 0x0A, 0x10, 0x11, 0x12 };
    gen_t *g = calloc(1, sizeof(*g));
    uint32_t frame, x = 1;
    uint8_t kon[2][9];
    int b, ch;

    memset(kon, 0, sizeof(kon));
    gen_begin(g, 0x171, 0x100, 0x5E, 0x5F);
    set32(&g->f, 0x5C, 14318180);
    w(g, 1, 0x05, 0x01);                                /* OPL3 mode: both banks, stereo */
    for (b = 0; b < 2; b++)
        for (ch = 0; ch < 9; ch++) {
            instrument(g, b, ch);
            w(g, b, 0xC0 + ch, (uint8_t)(((ch + b) & 1 ? 0x20 : 0x10) | 0x06));
        }
    for (frame = 0; frame < 5 * 60 * 60; frame++) {
        for (b = 0; b < 2; b++)
            for (ch = 0; ch < 9; ch++) {
                x = x * 1103515245u + 12345u;
                put8(&g->f, b ? 0x5F : 0x5E);
                put8(&g->f, (uint8_t)(0x40 + mod_ofs[ch]));
                put8(&g->f, (uint8_t)(0x10 + ((x >> 24) & 0x0F)));
            }
        if ((frame & 3) == 0) {
            uint32_t n = frame / 4;
            int vb = (int)(n % 2), vc = (int)((n / 2) % 9);
            uint16_t f = scale[(n * 3 + n / 7) % 5];
            int blk = 3 + (int)((n / 5) % 3);
            if (kon[vb][vc]) {
                put8(&g->f, vb ? 0x5F : 0x5E); put8(&g->f, (uint8_t)(0xB0 + vc));
                put8(&g->f, (uint8_t)((blk << 2) | (f >> 8)));
            }
            put8(&g->f, vb ? 0x5F : 0x5E); put8(&g->f, (uint8_t)(0xA0 + vc)); put8(&g->f, f & 0xFF);
            put8(&g->f, vb ? 0x5F : 0x5E); put8(&g->f, (uint8_t)(0xB0 + vc));
            put8(&g->f, (uint8_t)(0x20 | (blk << 2) | (f >> 8)));
            kon[vb][vc] = 1;
        }
        put8(&g->f, 0x62);
        g->t += 735;
    }
    for (b = 0; b < 2; b++)
        for (ch = 0; ch < 9; ch++)
            w(g, b, 0xB0 + ch, 0x00);
    gen_end(g);
    gen_finish(g, 0);
    write_file(dir, "long.vgm", g->f.b, g->f.n);
    free(g->f.b);
    free(g);
}

/* ---- malformed files ------------------------------------------------------ */

static buf_t base_file(void)
{
    gen_t *g = calloc(1, sizeof(*g));
    buf_t b;
    gen_begin(g, 0x151, 0x80, 0x5A, 0);
    set32(&g->f, 0x50, 3579545);
    instrument(g, 0, 0);
    loop_point(g);
    note(g, 0, 0, 0x244, 4, 4410, 4410);
    gen_end(g);
    gen_finish(g, 1);
    b = g->f;
    free(g);
    return b;
}

static void gen_bad(const char *dir, FILE *expect)
{
    buf_t b;
    uint8_t rnd[4096];
    uint32_t i, x = 12345;

#define BAD(name, outcome) do { write_file(dir, name, b.b, b.n); \
        fprintf(expect, "%s %s\n", name, outcome); free(b.b); } while (0)

    b = base_file(); b.n = 0x80 + 7 * 3 + 2;                         /* ends inside a write command */
    set32(&b, 0x04, 0); set32(&b, 0x1C, 0); set32(&b, 0x20, 0);
    BAD("bad_trnc.vgm", "failed");

    b = base_file(); set32(&b, 0x34, 0x00100000);
    BAD("bad_dofs.vgm", "header-error");

    b = base_file(); set32(&b, 0x1C, 0x7FFFFF00);
    BAD("bad_loop.vgm", "ended");

    b = base_file(); set32(&b, 0x1C, b.n - 1 - 0x1C);                 /* loop on the 0x66 itself */
    BAD("bad_zlp.vgm", "ended");

    b = base_file(); b.n--;                                              /* drop 0x66 */
    put8(&b, 0x67); put8(&b, 0x66); put8(&b, 0x00); put32(&b, 0x7FFFFFF0); put8(&b, 0x66);
    set32(&b, 0x04, b.n - 4);
    BAD("bad_blk.vgm", "failed");

    b = base_file(); b.b[0x80] = 0x01;
    BAD("bad_op.vgm", "failed");

    b = base_file(); set32(&b, 0x14, 0x7FFFFFF0);
    BAD("bad_gd3.vgm", "ended");

    b = base_file(); set32(&b, 0x04, 0xFFFFFFF0);
    BAD("bad_eof.vgm", "ended");

    b = (buf_t){ 0 };
    for (i = 0; i < sizeof(rnd); i++) { x = x * 1103515245u + 12345u; put8(&b, (uint8_t)(x >> 16)); }
    BAD("bad_rnd.vgm", "header-error");

    b = (buf_t){ 0 }; put8(&b, 0x1F); put8(&b, 0x8B); for (i = 0; i < 30; i++) put8(&b, (uint8_t)i);
    BAD("bad_gz.vgz", "load-error");

    b = (buf_t){ 0 }; put8(&b, 'V');
    BAD("bad_shrt.vgm", "header-error");

    /* A v1.50 file cannot declare an OPL chip: rejected as "no supported chip". */
    b = (buf_t){ 0 }; { gen_t *g = calloc(1, sizeof(*g)); gen_begin(g, 0x150, 0x40, 0x5A, 0);
        w(g, 0, 0xB0, 0x20); wait(g, 100); gen_end(g); gen_finish(g, 0); b = g->f; free(g); }
    BAD("v150.vgm", "header-error");
#undef BAD
}

int main(int argc, char **argv)
{
    char path[512];
    FILE *expect;

    if (argc != 2) {
        fprintf(stderr, "usage: vgmgen <dir>\n");
        return 2;
    }
    gen_opl2loop(argv[1]);
    gen_opl3(argv[1]);
    gen_opl1(argv[1]);
    gen_metro(argv[1]);
    gen_dual2(argv[1]);
    gen_dual3(argv[1]);
    gen_y8950(argv[1]);
    gen_long(argv[1]);
    snprintf(path, sizeof(path), "%s/EXPECT.TXT", argv[1]);
    expect = fopen(path, "w");
    if (!expect) { perror(path); return 1; }
    gen_bad(argv[1], expect);
    fclose(expect);
    return 0;
}
