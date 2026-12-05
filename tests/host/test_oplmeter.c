/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test_oplmeter.c - channel meters from register values. */
#include <string.h>
#include "test.h"
#include "core/oplmeter.h"

static uint8_t sh[2][256], kon[2][9], rhy[5];
static oplmeter_t m;

static void upd(uint32_t ms) { oplmeter_update(&m, (const uint8_t (*)[256])sh, (const uint8_t (*)[9])kon, rhy, 1, 1, 0, ms); }

void test_oplmeter(void)
{
    memset(sh, 0, sizeof(sh)); memset(kon, 0, sizeof(kon)); memset(rhy, 0, sizeof(rhy));
    oplmeter_init(&m);
    upd(0);
    CHECK(m.n == 9 && m.ngroups == 1);
    CHECK(m.bar[0].level == 0);                     /* nothing played */

    /* Channel 1: carrier (op 03h) TL 0, sustained, SL 0; key on. */
    sh[0][0x23] = 0x20; sh[0][0x83] = 0x0F; sh[0][0xB0] = 0x20; kon[0][0] = 1;
    upd(50);
    CHECK(m.bar[0].level == 255);
    upd(5000);
    CHECK(m.bar[0].level == 255);                   /* held at the sustain level */
    sh[0][0xB0] = 0x00;                             /* key off, RR 15: gone at once */
    upd(50);
    CHECK(m.bar[0].level == 0);

    /* Release rate 0: the note never fades (as on the chip). */
    sh[0][0x83] = 0x00; sh[0][0xB0] = 0x20; kon[0][0]++;
    upd(50);
    sh[0][0xB0] = 0x00;
    upd(10000);
    CHECK(m.bar[0].level == 255);

    /* Percussive, DR 4: about 19.5 dB per second -> 151 of 255 after 1 s. */
    sh[0][0x23] = 0x00; sh[0][0x63] = 0x04; sh[0][0x83] = 0xF4; sh[0][0xB0] = 0x20; kon[0][0]++;
    upd(40);
    { int i; for (i = 0; i < 25; i++) upd(40); }    /* many small steps add up */
    CHECK(m.bar[0].level >= 145 && m.bar[0].level <= 157);

    /* Carrier TL 3Fh: 47 dB, nearly silent; additive modulator TL 0 is heard. */
    sh[0][0x43] = 0x3F; sh[0][0x63] = 0; kon[0][0]++;
    upd(10);
    CHECK(m.bar[0].level < 8);
    sh[0][0xC0] = 0x01;
    upd(10);
    CHECK(m.bar[0].level == 255);

    /* Rhythm mode: 6 melodic channels and 5 drums; SD key-on. */
    sh[0][0xBD] = 0x20 | 0x08; rhy[3] = 1;
    sh[0][0x34] = 0x20;                             /* SD operator sustained */
    upd(10);
    CHECK(m.n == 11 && m.ngroups == 2);
    CHECK(!strcmp(m.bar[6].lab, "BD") && !strcmp(m.bar[7].lab, "SD") && !strcmp(m.bar[10].lab, "HH"));
    CHECK(m.bar[7].level == 255 && m.bar[6].level == 0);

    /* OPL3: two banks, 20 bars with rhythm; the player's attenuation applies. */
    oplmeter_update(&m, (const uint8_t (*)[256])sh, (const uint8_t (*)[9])kon, rhy, 2, 1, 63, 10);
    CHECK(m.n == 20 && m.ngroups == 3);
    CHECK(m.bar[7].level < 8);
}
