/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* oplmeter.c - see oplmeter.h */
#include <string.h>
#include "core/oplmeter.h"

#define UNIT       2048u                    /* per dB */
#define OM_SILENT  (96u * UNIT)
#define RANGE      (48u * UNIT)             /* shown range: 48 dB, about TL 0..63 */

void oplmeter_init(oplmeter_t *m)
{
    int b, i;
    memset(m, 0, sizeof(*m));
    for (b = 0; b < 2; b++)
        for (i = 0; i < 9; i++)
            m->env_ch[b][i] = OM_SILENT;
    for (i = 0; i < 5; i++)
        m->env_rhy[i] = OM_SILENT;
}

/* Attenuation change at rate r (0-15) over dt ms: 96 dB take 39,280 ms at
 * rate 1 and half as long per step; rate 0 never changes. */
static uint32_t step(unsigned r, uint32_t dt)
{
    if (!r)
        return 0;
    return (uint32_t)((((uint64_t)dt * 96u * UNIT) << (r - 1)) / 39280u);
}

/* One envelope: op is the operator offset whose rates are used. */
static void envelope(uint32_t *env, uint8_t *seen, uint8_t kon, int key,
                     const uint8_t *s, unsigned op, uint32_t dt)
{
    uint32_t sl = (uint32_t)(s[0x80 + op] >> 4) * 3u * UNIT;   /* 3 dB steps */
    unsigned rate;
    uint32_t target;

    if (*seen != kon) {                 /* a new note since the last update */
        *seen = kon;
        *env = 0;
        return;
    }
    if (key && *env < sl) {
        rate = s[0x60 + op] & 15;       /* decay to the sustain level */
        target = sl;
    } else if (key && (s[0x20 + op] & 0x20)) {
        return;                         /* sustained: hold */
    } else {
        rate = s[0x80 + op] & 15;       /* release (or percussive: on to silence) */
        target = OM_SILENT;
    }
    if (*env < target) {
        uint32_t d = step(rate, dt);
        *env = (target - *env > d) ? *env + d : target;
    }
}

static uint8_t level(uint32_t tl_att, uint32_t env)
{
    uint32_t a = tl_att + env;
    return a >= RANGE ? 0 : (uint8_t)((RANGE - a) * 255u / RANGE);
}

static uint32_t tl_of(const uint8_t *s, unsigned op, unsigned extra)
{
    unsigned tl = (s[0x40 + op] & 63u) + extra;
    return (uint32_t)(tl > 127 ? 127 : tl) * 3u * UNIT / 4u;    /* 0.75 dB steps */
}

static void add(oplmeter_t *m, const char *lab, uint8_t lvl)
{
    om_bar_t *b = &m->bar[m->n++];
    strncpy(b->lab, lab, sizeof(b->lab) - 1);
    b->lab[sizeof(b->lab) - 1] = '\0';
    b->level = lvl;
}

static void group(oplmeter_t *m, const char *name)
{
    if (m->ngroups < 4) {
        m->group[m->ngroups].first = m->n;
        m->group[m->ngroups].name = name;
        m->ngroups++;
    }
}

void oplmeter_update(oplmeter_t *m, const uint8_t shadow[2][256],
                     const uint8_t kon[2][9], const uint8_t kon_rhy[5],
                     int banks, int chips, unsigned extra_att, uint32_t dt_ms)
{
    static const char *const digit[9] = { "1", "2", "3", "4", "5", "6", "7", "8", "9" };
    /* drums in display order: kon_rhy / BDh bit, carrier-like operator */
    static const struct { const char *lab; int bit; unsigned op; } drum[5] = {
        { "BD", 4, 0x13 }, { "SD", 3, 0x14 }, { "TT", 2, 0x12 }, { "CY", 1, 0x15 }, { "HH", 0, 0x11 }
    };
    int b, i, rhythm = (shadow[0][0xBD] & 0x20) != 0;

    if (dt_ms > 1000)
        dt_ms = 1000;
    if (banks < 1) banks = 1;
    if (banks > 2) banks = 2;
    m->n = 0;
    m->ngroups = 0;
    for (b = 0; b < banks; b++) {
        const uint8_t *s = shadow[b];
        int nmel = (b == 0 && rhythm) ? 6 : 9;
        if (banks == 1)
            group(m, rhythm ? "melody" : "channels");
        else
            group(m, chips == 2 ? (b ? "chip 2" : "chip 1") : (b ? "bank 1" : "bank 0"));
        for (i = 0; i < 9; i++) {
            unsigned mod = (unsigned)((i / 3) * 8 + i % 3), car = mod + 3;
            uint32_t tl = tl_of(s, car, extra_att);
            if (s[0xC0 + i] & 1) {      /* additive: the modulator is heard too */
                uint32_t t2 = tl_of(s, mod, extra_att);
                if (t2 < tl)
                    tl = t2;
            }
            envelope(&m->env_ch[b][i], &m->seen_ch[b][i], kon[b][i], (s[0xB0 + i] & 0x20) != 0,
                     s, car, dt_ms);
            if (i < nmel)
                add(m, digit[i], level(tl, m->env_ch[b][i]));
        }
        if (b == 0 && rhythm) {
            group(m, "rhythm");
            for (i = 0; i < 5; i++) {
                int k = drum[i].bit;
                envelope(&m->env_rhy[k], &m->seen_rhy[k], kon_rhy[k], (s[0xBD] >> k) & 1,
                         s, drum[i].op, dt_ms);
                add(m, drum[i].lab, level(tl_of(s, drum[i].op, extra_att), m->env_rhy[k]));
            }
        } else if (b == 0) {
            for (i = 0; i < 5; i++)     /* keep the drums' counts current */
                m->seen_rhy[i] = kon_rhy[i], m->env_rhy[i] = OM_SILENT;
        }
    }
}
