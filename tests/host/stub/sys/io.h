/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * Host stand-in for src/sys/io.h, used only to build src/dev/opl.c for the
 * host tests: port I/O goes to a simulated OPL in tests/host/test_opl.c.
 */
#ifndef VGM_SYS_IO_H
#define VGM_SYS_IO_H

#include <stdint.h>

uint8_t io_in8(uint16_t port);
void    io_out8(uint16_t port, uint8_t v);

static inline uint32_t irq_save(void) { return 0; }
static inline void irq_restore(uint32_t f) { (void)f; }

#endif
