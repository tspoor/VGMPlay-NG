/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * z486.h - MiSTer z486 core identification.
 *
 * Per z486_MiSTer doc/sysctl.md: byte reads at 888Ah..888Dh return "Z486",
 * 888Eh returns the capability ABI revision and 888Fh the speed mask.
 *
 * On a plain ISA machine, ports above 3FFh alias the low 10 bits (888Ah ->
 * 08Ah, a DMA page register). Reading those is harmless, but the probe can be
 * disabled anyway.
 */
#ifndef VGM_SYS_Z486_H
#define VGM_SYS_Z486_H

#include <stdint.h>

typedef struct {
    int     present;
    uint8_t abi;
    uint8_t speed_mask;
    uint8_t raw[6];         /* bytes read from 888Ah..888Fh */
} z486_info_t;

void z486_probe(z486_info_t *zi);

#endif
