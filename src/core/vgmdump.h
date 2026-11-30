/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * vgmdump.h - offline register-write stream, for reference comparisons (AC3).
 *
 * Runs the interpreter without hardware or timer and prints one line per OPL
 * write: "<sample time> <bank> <reg> <value>" (decimal time, hex bytes),
 * followed by a summary line. The host tool and the DOS player (/DUMP) share
 * this code, so their outputs must be byte-identical for the same input.
 */
#ifndef VGM_CORE_VGMDUMP_H
#define VGM_CORE_VGMDUMP_H

#include <stdio.h>
#include <stdint.h>
#include "core/vgmhdr.h"

/* loops: requested loop count (0 is rejected: an endless dump never finishes).
 * Returns 0 if the track ended normally, 1 if it failed. */
int vgm_dump(FILE *out, const uint8_t *buf, const vgm_header_t *h,
             uint32_t loops, int hw_opl3);

#endif
