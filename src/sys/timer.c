/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * timer.c - see timer.h.
 *
 * The interrupt entry point is a short assembly stub in this file. It is
 * emitted into this file's .s output, so the 486 instruction check (gate A)
 * covers it like compiled code.
 */
#include <string.h>
#include <dpmi.h>
#include <sys/segments.h>
#include "sys/io.h"
#include "sys/pit.h"
#include "sys/timer.h"

#define IRQ0_STACK_SIZE 16384

/* Referenced from the stub. */
uint8_t  irq0_stack[IRQ0_STACK_SIZE] __attribute__((aligned(16)));
struct { uint32_t offset; uint16_t selector; } __attribute__((packed)) irq0_old;
uint32_t irq0_handler(void);

static __dpmi_paddr     old_vec;
static volatile int     running;
static timer_tick_fn    tick_fn;
static int              do_stats;
static uint32_t         period;
static uint32_t         bios_acc;
static volatile timer_stats_t st;
static volatile uint32_t total_ticks;     /* never reset while the program runs */
static int              use_ch2;
static uint16_t         prev_t2;          /* ch2 count at the previous entry */
static uint32_t         prev_frac;        /* ch0 clocks since reload at that entry */
static int              have_prev;
static uint32_t         win_ticks, win_n, win_sum;

extern void irq0_stub(void);

/*
 * Entry: interrupts are disabled (interrupt gate). Save everything, switch
 * to the program's data selector and to the private stack, call the C
 * handler, switch back. The handler returns non-zero to chain to the old
 * vector, which then sends EOI; otherwise EOI is sent here.
 * POPAL and segment POPs do not change EFLAGS, so the TEST survives them.
 */
__asm__(
    ".text\n"
    "    .p2align 4\n"
    "    .globl _irq0_stub\n"
    "_irq0_stub:\n"
    "    pushl %ds\n"
    "    pushl %es\n"
    "    pushl %fs\n"
    "    pushl %gs\n"
    "    pushal\n"
    "    movw %cs:___djgpp_ds_alias, %ax\n"
    "    movw %ax, %ds\n"
    "    movw %ax, %es\n"
    "    movw %ss, %bx\n"
    "    movl %esp, %ecx\n"
    "    movw %ax, %ss\n"
    "    movl $_irq0_stack+" "16384" ", %esp\n"
    "    pushl %ebx\n"
    "    pushl %ecx\n"
    "    cld\n"
    "    call _irq0_handler\n"
    "    popl %ecx\n"
    "    popl %ebx\n"
    "    movw %bx, %ss\n"
    "    movl %ecx, %esp\n"
    "    testl %eax, %eax\n"
    "    popal\n"
    "    popl %gs\n"
    "    popl %fs\n"
    "    popl %es\n"
    "    popl %ds\n"
    "    jnz 1f\n"
    "    pushl %eax\n"
    "    movb $0x20, %al\n"
    "    outb %al, $0x20\n"
    "    popl %eax\n"
    "    iret\n"
    "1:  ljmp *%cs:_irq0_old\n"
);

typedef char irq0_stack_size_matches_stub[(IRQ0_STACK_SIZE == 16384) ? 1 : -1];

static void add64(volatile uint32_t *lo, volatile uint32_t *hi, uint32_t v)
{
    uint32_t n = *lo + v;
    if (n < *lo)
        (*hi)++;
    *lo = n;
}

uint32_t irq0_handler(void)
{
    if (do_stats) {
        uint16_t c0 = pit_read(), t2 = use_ch2 ? pit2_read() : 0;
        uint32_t frac = period - pit_count_norm(c0), lat = frac, dur, us, m = 1;
        int bin;

        if (use_ch2) {
            /* Reloads of channel 0 since the previous entry: more than one
             * means ticks were merged while interrupts were held off. The
             * tick handled now belongs to the oldest of them. */
            if (have_prev) {
                uint32_t x = (uint32_t)(uint16_t)(prev_t2 - t2) + prev_frac;
                x = x > frac ? x - frac : 0;
                m = (x + period / 2) / period;
                if (m < 1)
                    m = 1;
                if (m > 1) {
                    st.lost += m - 1;
                    lat = frac + (m - 1) * period;
                }
            }
            prev_t2 = t2;
            prev_frac = frac;
            have_prev = 1;
        }
        tick_fn();
        if (use_ch2)
            dur = (uint16_t)(t2 - pit2_read());
        else
            dur = pit_elapsed_p(c0, pit_read());
        if (lat > st.lat_max) st.lat_max = lat;
        if (dur > st.dur_max) st.dur_max = dur;
        add64(&st.dur_sum_lo, &st.dur_sum_hi, dur);
        us = (lat * 88) / 105;
        bin = us < 5 ? 0 : us < 10 ? 1 : us < 20 ? 2 : us < 50 ? 3 :
              us < 100 ? 4 : us < 200 ? 5 : us < 500 ? 6 : 7;
        st.lat_hist[bin]++;

        win_sum += dur;
        win_n += m;
        if (win_n >= win_ticks) {
            if (win_sum > st.win_max)
                st.win_max = win_sum;
            st.win_clk = win_ticks * period;
            win_n = 0;
            win_sum = 0;
        }
    } else {
        tick_fn();
    }
    st.ticks++;
    total_ticks++;

    bios_acc += period;
    if (bios_acc >= 65536) {
        bios_acc -= 65536;
        st.chained++;
        return 1;
    }
    return 0;
}

int timer_start(uint32_t divisor, timer_tick_fn fn, int stats)
{
    __dpmi_paddr nv;
    uint32_t f;

    if (running)
        return 0;
    if (divisor < 64 || divisor > 65536)
        return -1;
    memset((void *)&st, 0, sizeof(st));
    st.divisor = divisor;
    tick_fn = fn;
    do_stats = stats;
    period = divisor;
    bios_acc = 0;
    use_ch2 = 0;
    have_prev = 0;
    win_ticks = 1193182UL / divisor;
    if (win_ticks < 1)
        win_ticks = 1;
    win_n = win_sum = 0;

    if (__dpmi_get_protected_mode_interrupt_vector(8, &old_vec) != 0)
        return -1;
    irq0_old.offset = old_vec.offset32;
    irq0_old.selector = old_vec.selector;
    nv.offset32 = (unsigned long)irq0_stub;
    nv.selector = (unsigned short)_my_cs();

    f = irq_save();
    if (__dpmi_set_protected_mode_interrupt_vector(8, &nv) != 0) {
        irq_restore(f);
        return -1;
    }
    running = 1;
    pit_set_divisor(divisor);
    irq_restore(f);
    if (stats && pit2_start() == 0) {
        f = irq_save();
        use_ch2 = 1;
        st.ch2 = 1;
        irq_restore(f);
    }
    return 0;
}

void timer_stop(void)
{
    uint32_t f;

    if (!running)
        return;
    f = irq_save();
    pit_set_divisor(65536);     /* mode 2, 18.2 Hz; pit_restore() later puts mode 3 back */
    __dpmi_set_protected_mode_interrupt_vector(8, &old_vec);
    running = 0;
    use_ch2 = 0;
    irq_restore(f);
    pit2_stop();
}

int timer_running(void)
{
    return running;
}

uint32_t timer_ticks(void)
{
    return total_ticks;
}

void timer_get_stats(timer_stats_t *s)
{
    uint32_t f = irq_save();
    memcpy(s, (const void *)&st, sizeof(*s));
    irq_restore(f);
}

void timer_reset_stats(void)
{
    uint32_t f = irq_save(), d = st.divisor, c = st.ch2;
    memset((void *)&st, 0, sizeof(st));
    st.divisor = d;
    st.ch2 = c;
    win_n = win_sum = 0;
    irq_restore(f);
}

const char *timer_hist_label(int bin)
{
    static const char *const l[TIMER_HIST_BINS] = {
        "<5us", "<10us", "<20us", "<50us", "<100us", "<200us", "<500us", ">=500us"
    };
    return (bin >= 0 && bin < TIMER_HIST_BINS) ? l[bin] : "?";
}
