/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * io.h - port I/O and interrupt-flag primitives (DJGPP / i486).
 */
#ifndef VGM_SYS_IO_H
#define VGM_SYS_IO_H

#include <stdint.h>

static inline uint8_t io_in8(uint16_t port)
{
    uint8_t v;
    __asm__ __volatile__("inb %w1, %b0" : "=a"(v) : "Nd"(port));
    return v;
}

static inline void io_out8(uint16_t port, uint8_t v)
{
    __asm__ __volatile__("outb %b0, %w1" : : "a"(v), "Nd"(port));
}

/* Save EFLAGS and disable interrupts; restore with irq_restore(). */
static inline uint32_t irq_save(void)
{
    uint32_t f;
    __asm__ __volatile__("pushfl\n\tpopl %0\n\tcli" : "=r"(f) : : "memory");
    return f;
}

static inline void irq_restore(uint32_t f)
{
    if (f & 0x200)
        __asm__ __volatile__("sti" : : : "memory");
}

#endif
