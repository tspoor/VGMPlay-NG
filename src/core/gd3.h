/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * gd3.h - GD3 tag parsing (UTF-16LE -> code page 437).
 *
 * ASCII passes through, the Latin-1 range is mapped to CP437 or to a close
 * ASCII letter, a few common punctuation marks are mapped, and everything
 * else becomes '?'. Control characters (e.g. newlines in the notes) become
 * spaces. English fields are preferred, Japanese ones are the fallback.
 */
#ifndef VGM_CORE_GD3_H
#define VGM_CORE_GD3_H

#include <stdint.h>

#define GD3_FIELD_MAX 128       /* bytes per field including the terminator */

enum {
    GD3_TRACK_EN, GD3_TRACK_JP, GD3_GAME_EN, GD3_GAME_JP, GD3_SYSTEM_EN,
    GD3_SYSTEM_JP, GD3_AUTHOR_EN, GD3_AUTHOR_JP, GD3_DATE, GD3_RIPPER,
    GD3_NOTES, GD3_NFIELDS
};

typedef struct {
    int  present;
    char field[GD3_NFIELDS][GD3_FIELD_MAX];
} gd3_t;

/* Parse the GD3 block at absolute offset 'ofs' (0 = none). Never fails hard:
 * a damaged tag yields the fields that could be read. Returns 1 if a tag was found. */
int         gd3_parse(const uint8_t *buf, uint32_t size, uint32_t ofs, gd3_t *g);

/* Preferred display value: English field, else Japanese, else "". */
const char *gd3_get(const gd3_t *g, int en_field);

/* Map one UTF-16 code unit to a CP437 byte. */
uint8_t     gd3_to_cp437(uint16_t c);

#endif
