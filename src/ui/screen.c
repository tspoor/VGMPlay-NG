/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* screen.c - see screen.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pc.h>
#include <dpmi.h>
#include "ui/screen.h"

#define MAX_ROWS 60

static uint16_t back[MAX_ROWS * SCR_COLS];
static uint16_t front[MAX_ROWS * SCR_COLS];
static uint16_t *saved;
static int      rows, active, saved_row, saved_col, old_mode, old_rows, changed;
static unsigned short old_shape;

static int bios_mode(void)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    r.h.ah = 0x0F;
    __dpmi_int(0x10, &r);
    return r.h.al & 0x7F;
}

static void set_mode(int m)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    r.x.ax = (unsigned short)(m & 0x7F);
    __dpmi_int(0x10, &r);
}

static unsigned short cursor_shape(void)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    r.h.ah = 0x03;
    __dpmi_int(0x10, &r);
    return r.x.cx;
}

static void set_cursor_shape(unsigned short cx)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    r.h.ah = 0x01;
    r.x.cx = cx;
    __dpmi_int(0x10, &r);
}

/* INT 10h AX=1112h: load the 8x8 ROM font, 50 rows on a VGA (43 on an EGA). */
static void font_8x8(void)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    r.x.ax = 0x1112;
    __dpmi_int(0x10, &r);
}

int scr_init(int want_rows)
{
    int text80;

    old_mode = bios_mode();
    text80 = (old_mode == 3 || old_mode == 2 || old_mode == 7) && ScreenCols() == SCR_COLS;
    old_rows = text80 ? ScreenRows() : 25;
    if (text80) {
        saved = malloc((size_t)old_rows * SCR_COLS * 2);
        if (saved)
            ScreenRetrieve(saved);
    }
    ScreenGetCursor(&saved_row, &saved_col);
    old_shape = cursor_shape();
    changed = 0;
    if (!text80 || (want_rows > 25 && (old_mode != 3 || old_rows < want_rows)) ||
        (want_rows <= 25 && old_rows != 25 && old_mode == 3)) {
        set_mode(3);
        changed = 1;
        if (want_rows > 25)
            font_8x8();
    }
    rows = ScreenRows();
    if (rows > MAX_ROWS)
        rows = MAX_ROWS;
    set_cursor_shape(0x2000);           /* hide */
    memset(front, 0xFF, sizeof(front)); /* force the first flush */
    memset(back, 0, sizeof(back));
    active = 1;
    return 0;
}

void scr_shutdown(void)
{
    if (!active)
        return;
    active = 0;
    if (changed) {
        set_mode(old_mode);
        if (old_rows > 25 && old_mode == 3)
            font_8x8();                 /* DOS was in 43/50-line mode */
    }
    if (saved && ScreenRows() == old_rows && ScreenCols() == SCR_COLS) {
        ScreenUpdate(saved);
        ScreenSetCursor(saved_row, saved_col);
    }
    set_cursor_shape(old_shape);
    free(saved);
    saved = NULL;
}

int scr_rows(void)
{
    return rows;
}

void scr_put(int x, int y, int w, uint8_t attr, const char *s)
{
    uint16_t *p;
    int i;
    if (y < 0 || y >= rows || x < 0 || x >= SCR_COLS)
        return;
    if (x + w > SCR_COLS)
        w = SCR_COLS - x;
    p = back + y * SCR_COLS + x;
    for (i = 0; i < w; i++) {
        unsigned char c = (s && *s) ? (unsigned char)*s++ : ' ';
        p[i] = (uint16_t)(c | (attr << 8));
    }
}

void scr_fill(int x, int y, int w, uint8_t attr, char ch)
{
    uint16_t *p;
    int i;
    if (y < 0 || y >= rows || x < 0 || x >= SCR_COLS)
        return;
    if (x + w > SCR_COLS)
        w = SCR_COLS - x;
    p = back + y * SCR_COLS + x;
    for (i = 0; i < w; i++)
        p[i] = (uint16_t)((unsigned char)ch | (attr << 8));
}

int scr_dump(const char *path)
{
    FILE *fp = fopen(path, "w");
    int y, x;
    if (!fp)
        return -1;
    for (y = 0; y < rows; y++) {
        char line[SCR_COLS + 1];
        for (x = 0; x < SCR_COLS; x++)
            line[x] = (char)(back[y * SCR_COLS + x] & 0xFF);
        for (x = SCR_COLS; x > 0 && line[x - 1] == ' '; x--)
            ;
        line[x] = '\0';
        fprintf(fp, "%s\n", line);
    }
    fclose(fp);
    return 0;
}

void scr_flush(void)
{
    int y;
    for (y = 0; y < rows; y++) {
        uint16_t *b = back + y * SCR_COLS, *f = front + y * SCR_COLS;
        if (memcmp(b, f, SCR_COLS * 2) != 0) {
            ScreenUpdateLine(b, y);
            memcpy(f, b, SCR_COLS * 2);
        }
    }
}
