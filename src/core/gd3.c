/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* gd3.c - see gd3.h */
#include <string.h>
#include "core/gd3.h"
#include "core/vgmhdr.h"

/* Latin-1 U+00A0..U+00FF -> CP437. Characters CP437 lacks map to a close ASCII letter or '?'. */
static const uint8_t latin1_cp437[96] = {
    /* A0 */ 0xFF, 0xAD, 0x9B, 0x9C, '?',  0x9D, '|',  '?',  '"',  'c',  0xA6, 0xAE, 0xAA, '-',  'R',  '-',
    /* B0 */ 0xF8, 0xF1, 0xFD, '3',  '\'', 0xE6, '?',  0xFA, ',',  '1',  0xA7, 0xAF, 0xAC, 0xAB, '?',  0xA8,
    /* C0 */ 'A',  'A',  'A',  'A',  0x8E, 0x8F, 0x92, 0x80, 'E',  0x90, 'E',  'E',  'I',  'I',  'I',  'I',
    /* D0 */ 'D',  0xA5, 'O',  'O',  'O',  'O',  0x99, 'x',  'O',  'U',  'U',  'U',  0x9A, 'Y',  '?',  0xE1,
    /* E0 */ 0x85, 0xA0, 0x83, 'a',  0x84, 0x86, 0x91, 0x87, 0x8A, 0x82, 0x88, 0x89, 0x8D, 0xA1, 0x8C, 0x8B,
    /* F0 */ '?',  0xA4, 0x95, 0xA2, 0x93, 'o',  0x94, 0xF6, 'o',  0x97, 0xA3, 0x96, 0x81, 'y',  '?',  0x98
};

uint8_t gd3_to_cp437(uint16_t c)
{
    if (c < 0x20)
        return ' ';
    if (c < 0x7F)
        return (uint8_t)c;
    if (c >= 0xA0 && c <= 0xFF)
        return latin1_cp437[c - 0xA0];
    switch (c) {
    case 0x2018: case 0x2019: case 0x2032: return '\'';
    case 0x201C: case 0x201D: case 0x2033: return '"';
    case 0x2010: case 0x2011: case 0x2012:
    case 0x2013: case 0x2014: case 0x2015: return '-';
    case 0x2022: case 0x30FB:              return 0xF9;   /* bullet, katakana middle dot */
    case 0x3000:                           return ' ';    /* ideographic space */
    case 0x03B2:                           return 0xE1;   /* greek beta */
    case 0x03BC:                           return 0xE6;   /* greek mu */
    }
    if (c >= 0xFF01 && c <= 0xFF5E)                       /* fullwidth ASCII */
        return (uint8_t)(c - 0xFF01 + 0x21);
    return '?';
}

int gd3_parse(const uint8_t *buf, uint32_t size, uint32_t ofs, gd3_t *g)
{
    uint32_t len, p, end;
    int f;

    memset(g, 0, sizeof(*g));
    if (ofs == 0 || size < 12 || ofs > size - 12 || memcmp(buf + ofs, "Gd3 ", 4) != 0)
        return 0;
    len = vgm_rd32(buf + ofs + 8);
    p = ofs + 12;
    end = (len > size - p) ? size : p + len;
    g->present = 1;

    for (f = 0; f < GD3_NFIELDS && p + 2 <= end; f++) {
        int n = 0;
        int last_space = 1;             /* collapse runs of spaces, trim leading ones */
        while (p + 2 <= end) {
            uint16_t c = vgm_rd16(buf + p);
            uint8_t b;
            p += 2;
            if (c == 0)
                break;
            if (c >= 0xD800 && c <= 0xDBFF && p + 2 <= end) {   /* surrogate pair */
                p += 2;
                c = 0xFFFF;
            }
            b = gd3_to_cp437(c);
            if (b == ' ' && last_space)
                continue;
            last_space = (b == ' ');
            if (n < GD3_FIELD_MAX - 1)
                g->field[f][n++] = (char)b;
        }
        while (n > 0 && g->field[f][n - 1] == ' ')
            n--;
        g->field[f][n] = '\0';
    }
    return 1;
}

const char *gd3_get(const gd3_t *g, int en_field)
{
    if (en_field >= GD3_DATE)
        return g->field[en_field];
    if (g->field[en_field][0])
        return g->field[en_field];
    return g->field[en_field + 1];
}
