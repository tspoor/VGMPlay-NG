/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * screen.h - 80-column text screen with an off-screen buffer.
 *
 * Drawing goes into a buffer; scr_flush() copies only the rows that changed
 * since the last flush to video memory (DJGPP ScreenUpdateLine). No BIOS
 * video calls while running. scr_init() saves the DOS screen and cursor,
 * switches to 80-column colour text mode with the wanted number of rows (50
 * with the 8x8 font, or 25) and hides the cursor; scr_shutdown() puts the
 * mode, the screen and the cursor back.
 */
#ifndef VGM_UI_SCREEN_H
#define VGM_UI_SCREEN_H

#include <stdint.h>

#define SCR_COLS 80

/* want_rows: 50 (or more: whatever the 8x8 font gives) or 25. */
int  scr_init(int want_rows);
void scr_shutdown(void);
int  scr_rows(void);
/* Text at (x, y), clipped to w columns and padded with spaces. */
void scr_put(int x, int y, int w, uint8_t attr, const char *s);
void scr_fill(int x, int y, int w, uint8_t attr, char ch);
void scr_flush(void);
/* Write the current buffer as text (one line per row), for automated tests. */
int  scr_dump(const char *path);

#endif
