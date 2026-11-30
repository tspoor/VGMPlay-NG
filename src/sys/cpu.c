/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* cpu.c - see cpu.h */
#include <string.h>
#include "sys/cpu.h"

#define EFLAGS_AC  0x00040000u
#define EFLAGS_ID  0x00200000u

/* Returns nonzero if the EFLAGS bits in 'mask' can be changed. */
static uint32_t eflags_toggles(uint32_t mask)
{
    uint32_t before, after;
    __asm__ __volatile__(
        "pushfl\n\t"
        "popl  %0\n\t"
        "movl  %0, %1\n\t"
        "xorl  %2, %1\n\t"
        "pushl %1\n\t"
        "popfl\n\t"
        "pushfl\n\t"
        "popl  %1\n\t"
        "pushl %0\n\t"          /* restore original flags */
        "popfl"
        : "=&r"(before), "=&r"(after)
        : "ri"(mask)
        : "cc");
    return (before ^ after) & mask;
}

static void cpuid(uint32_t leaf, uint32_t r[4])
{
    __asm__ __volatile__("cpuid"
                         : "=a"(r[0]), "=b"(r[1]), "=c"(r[2]), "=d"(r[3])
                         : "a"(leaf), "c"(0));
}

void cpu_detect(cpu_info_t *ci)
{
    uint32_t r[4];

    memset(ci, 0, sizeof(*ci));
    ci->cls = eflags_toggles(EFLAGS_AC) ? 4 : 3;
    if (ci->cls < 4)
        return;
    ci->has_cpuid = eflags_toggles(EFLAGS_ID) != 0;
    if (!ci->has_cpuid)
        return;
    cpuid(0, r);
    memcpy(ci->vendor + 0, &r[1], 4);
    memcpy(ci->vendor + 4, &r[3], 4);
    memcpy(ci->vendor + 8, &r[2], 4);
    ci->vendor[12] = '\0';
    if (r[0] >= 1) {
        cpuid(1, r);
        ci->signature = r[0];
        ci->features = r[3];
    }
}
