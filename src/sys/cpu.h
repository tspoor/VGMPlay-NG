/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* cpu.h - CPU class detection (386 / 486 / CPUID-capable). */
#ifndef VGM_SYS_CPU_H
#define VGM_SYS_CPU_H

#include <stdint.h>

typedef struct {
    int      cls;           /* 3 = 386 (no AC flag), 4 = 486 or newer */
    int      has_cpuid;     /* EFLAGS.ID can be toggled */
    char     vendor[13];    /* CPUID vendor string, or "" */
    uint32_t signature;     /* CPUID(1).EAX, or 0 */
    uint32_t features;      /* CPUID(1).EDX, or 0 */
} cpu_info_t;

void cpu_detect(cpu_info_t *ci);

#endif
