/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * opl_detect.h - detect an OPL2/OPL3 at a given base port.
 *
 * Phase 0 diagnostic version. It uses the classic timer-1 overflow test,
 * with the wait measured by the PIT rather than by counting port reads. Port
 * reads are ~20x faster on the z486 than on ISA, see docs/ARCHITECTURE.md
 * section 3.4. It also measures the cost of one status-port read.
 *
 * Requires pit_init().
 */
#ifndef VGM_DEV_OPL_DETECT_H
#define VGM_DEV_OPL_DETECT_H

#include <stdint.h>

typedef enum { OPL_NONE = 0, OPL_OPL2 = 2, OPL_OPL3 = 3 } opl_kind_t;

typedef struct {
    opl_kind_t kind;
    uint8_t    status1;         /* status after timer reset (expect xx0x_xxxx & E0 = 00) */
    uint8_t    status2;         /* status after timer-1 overflow (expect & E0 = C0) */
    uint32_t   in_ns_x10;       /* mean cost of one status read incl. loop, in 0.1 ns */
} opl_detect_t;

void opl_detect(uint16_t base, opl_detect_t *res);

#endif
