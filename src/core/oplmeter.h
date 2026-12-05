/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * oplmeter.h - channel activity meters from the OPL register shadow (portable).
 *
 * There is no audio signal to measure: the chip makes the sound. Each bar is
 * worked out from what the chip was told, about 20-25 times a second:
 *   - a key-on (counted by the OPL driver) starts the bar at the volume of the
 *     carrier (TL, plus the player's fade or pause attenuation);
 *   - while the key is held, the level falls towards the sustain level at the
 *     decay rate (sustained envelope), or on towards silence (percussive);
 *   - after key-off it falls at the release rate.
 * Rates follow the OPL's own timing (96 dB in 39.3 s at rate 1, twice as
 * fast per step); attack, key scaling and 4-operator pairs are ignored. In
 * integer arithmetic only: the z486 and ao486 have no FPU.
 *
 * Bars: per bank 9 channels, or in rhythm mode (bank 0, BDh bit 5) channels
 * 1-6 plus the five drums BD SD TT CY HH.
 */
#ifndef VGM_CORE_OPLMETER_H
#define VGM_CORE_OPLMETER_H

#include <stdint.h>

#define OM_MAX_BARS 20

typedef struct {
    char    lab[3];             /* "1".."9", "BD", "SD", "TT", "CY", "HH" */
    uint8_t level;              /* 0 = silent .. 255 = full volume */
} om_bar_t;

typedef struct {
    /* layout of the last update */
    int      n;
    om_bar_t bar[OM_MAX_BARS];
    int      ngroups;
    struct { int first; const char *name; } group[4];
    /* envelope attenuation per channel and drum, in 1/2048 dB
     * (OM_SILENT = 96 dB); kept apart from TL so volume changes show at once */
    uint32_t env_ch[2][9], env_rhy[5];
    uint8_t  seen_ch[2][9], seen_rhy[5];
} oplmeter_t;

void oplmeter_init(oplmeter_t *m);
/* banks: 1 or 2 (2 for OPL3 files and two-chip files); chips: 2 when two
 * OPL2-family chips are mapped to the banks (group names "chip 1/2").
 * extra_att: the player's attenuation in TL steps (0.75 dB). */
void oplmeter_update(oplmeter_t *m, const uint8_t shadow[2][256],
                     const uint8_t kon[2][9], const uint8_t kon_rhy[5],
                     int banks, int chips, unsigned extra_att, uint32_t dt_ms);

#endif
