/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * trace.h - /TRACE: where is the program when the machine hangs?
 *
 * Four characters are written straight into text memory, top right of the
 * screen (row 0, columns 76-79), so they stay visible whatever else stops:
 *   col 76  turns while the timer interrupt runs (every 32 ticks)
 *   col 77  the step the main program is in (see TRACE_* below)
 *   col 78  a detail for that step (the drive letter being checked, ...)
 *   col 79  turns once per pass of the main loop
 * A hang leaves the last step on screen; if col 76 still turns, the
 * interrupt is alive and only the main program is stuck.
 */
#ifndef VGM_APP_TRACE_H
#define VGM_APP_TRACE_H

#include <go32.h>
#include <sys/farptr.h>
#include "app/options.h"

#define TRACE_KEY     'K'   /* reading the keyboard */
#define TRACE_CMD     'H'   /* handling a key */
#define TRACE_POLL    'P'   /* player: track state */
#define TRACE_OPEN    'O'   /* opening a track file (detail: slot 0/1) */
#define TRACE_READ    'R'   /* reading and unpacking a track (detail: slot) */
#define TRACE_FFIRST  'F'   /* folder: findfirst */
#define TRACE_SCAN    'B'   /* folder: adding entries to the list */
#define TRACE_FNEXT   'N'   /* folder: findnext (detail: entry 0-9 of the batch) */
#define TRACE_FCLOSE  'C'   /* folder: closing an unfinished LFN search */
#define TRACE_DRIVE   'V'   /* checking a drive (detail: its letter) */
#define TRACE_LFN     'L'   /* LFN driver query (detail: drive) */
#define TRACE_FOLDER  'A'   /* reading a whole folder (Ins) */
#define TRACE_SORT    'S'   /* sorting the list */
#define TRACE_DRAW    'D'   /* drawing the screen */
#define TRACE_IDLE    '.'   /* between steps */

static inline void trace_cell(int col, char c)
{
    if (opt.trace)
        _farpokeb(_dos_ds, 0xB8000UL + (unsigned long)col * 2, (unsigned char)c);
}

static inline void trace_step(char step, char detail)
{
    trace_cell(77, step);
    trace_cell(78, detail);
}

static inline void trace_spin(int col, unsigned n)
{
    static const char s[4] = { '|', '/', '-', '\\' };
    trace_cell(col, s[n & 3]);
}

#endif
