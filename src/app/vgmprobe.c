/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * vgmprobe.c - VGMPlay-NG environment probe (Phase 0 "hello world").
 *
 * Reports the facts the player depends on, so that every test environment
 * (DOSBox-X, 86Box, MiSTer z486, real hardware) can be documented the same way:
 * build info, CPU class, FPU, DPMI host, free memory, LFN services, z486
 * signature, OPL detection and port-read cost.
 *
 * Usage: VGMPROBE [/P:hhh] [/NOOPL] [/NOZ486]
 * Redirect to a file to keep a record:  VGMPROBE > PROBE.TXT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <dpmi.h>
#include "core/gzcheck.h"
#include "core/timebase.h"
#include "sys/cpu.h"
#include "sys/lfn.h"
#include "sys/pit.h"
#include "sys/z486.h"
#include "dev/opl_detect.h"

#include "app/version.h"

extern int _8087;   /* DJGPP libc: 0 = no FPU, otherwise 287/387 */

static void cleanup(void)
{
    pit_restore();
}

static void on_signal(int sig)
{
    cleanup();
    signal(sig, SIG_DFL);
    raise(sig);
}

static void usage(void)
{
    puts("Usage: VGMPROBE [/P:hhh] [/NOOPL] [/NOZ486]\n"
         "  /P:hhh   OPL base port in hex (default 388)\n"
         "  /NOOPL   skip OPL detection\n"
         "  /NOZ486  skip the z486 signature probe (ports 888A-888F)");
}

static void report_cpu(void)
{
    cpu_info_t ci;
    cpu_detect(&ci);
    printf("CPU        : %s", ci.cls >= 4 ? "486 or later" : "386 (unsupported)");
    if (ci.has_cpuid)
        printf(", CPUID %s family %lu model %lu stepping %lu",
               ci.vendor,
               (unsigned long)((ci.signature >> 8) & 0xF),
               (unsigned long)((ci.signature >> 4) & 0xF),
               (unsigned long)(ci.signature & 0xF));
    else if (ci.cls >= 4)
        printf(", no CPUID");
    printf("\nFPU        : %s\n", _8087 ? "present (not used by VGMPlay-NG)" : "none");
}

static void report_dpmi(void)
{
    __dpmi_version_ret v;
    __dpmi_free_mem_info fm;
    unsigned short cs;

    __asm__ __volatile__("movw %%cs, %0" : "=r"(cs));
    if (__dpmi_get_version(&v) == 0)
        printf("DPMI       : %d.%02d, %s host, %s, VM %s, CPU %d, ring %d\n",
               v.major, v.minor,
               (v.flags & 1) ? "32-bit" : "16-bit",
               (v.flags & 2) ? "real-mode switching" : "V86 mode",
               (v.flags & 4) ? "supported" : "not supported",
               v.cpu, cs & 3);
    if (__dpmi_get_free_memory_information(&fm) == 0)
        printf("Memory     : largest free block %lu KB\n",
               fm.largest_available_free_block_in_bytes / 1024);
}

static void report_lfn(void)
{
    lfn_info_t li;
    const char *env = getenv("LFN");

    lfn_query(0, &li);
    if (li.available)
        printf("LFN        : available (%s, max name %u, max path %u, flags %04Xh)",
               li.fs_name, li.max_name, li.max_path, li.fs_flags);
    else
        printf("LFN        : not available (8.3 names only)");
    printf(", libc %s, LFN env=%s\n", li.libc_lfn ? "uses LFN" : "8.3",
           env ? env : "(unset)");
}

static void report_z486(void)
{
    z486_info_t zi;
    z486_probe(&zi);
    if (zi.present)
        printf("z486       : detected, SYSCTL ABI %u, speed mask %02Xh\n",
               zi.abi, zi.speed_mask);
    else
        printf("z486       : not detected (888A: %02X %02X %02X %02X)\n",
               zi.raw[0], zi.raw[1], zi.raw[2], zi.raw[3]);
}

static void report_opl(uint16_t base)
{
    opl_detect_t od;
    static const char *names[] = { "none", "?", "OPL2", "OPL3" };

    opl_detect(base, &od);
    printf("OPL @%03Xh  : %s (status %02Xh -> %02Xh)\n",
           base, names[od.kind], od.status1, od.status2);
    printf("Port read  : %lu.%lu ns per status read (PIT-timed, incl. loop)\n",
           (unsigned long)(od.in_ns_x10 / 10), (unsigned long)(od.in_ns_x10 % 10));
}

/* DOS time of day against the RTC (AC7: after a long session the DOS clock,
 * which counts timer ticks, must still agree with the RTC). Read just after
 * the RTC second changes, so the two differ by the DOS clock's error plus at
 * most ~0.1 s. */
static long rtc_secs(void)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    r.h.ah = 0x02;
    __dpmi_int(0x1A, &r);
    if (r.x.flags & 1)
        return -1;
#define BCD(x) ((((x) >> 4) & 0x0F) * 10 + ((x) & 0x0F))
    return BCD(r.h.ch) * 3600L + BCD(r.h.cl) * 60L + BCD(r.h.dh);
#undef BCD
}

static void report_clock(void)
{
    __dpmi_regs r;
    long s0 = rtc_secs(), s, dos_cs, d;
    int n = 0;

    if (s0 < 0) {
        printf("Clock      : RTC not readable\n");
        return;
    }
    do {
        s = rtc_secs();
    } while (s == s0 && ++n < 2000000);
    memset(&r, 0, sizeof(r));
    r.h.ah = 0x2C;
    __dpmi_int(0x21, &r);
    dos_cs = (r.h.ch * 3600L + r.h.cl * 60L + r.h.dh) * 100L + r.h.dl;
    d = dos_cs - s * 100L;                      /* hundredths, DOS - RTC */
    if (d > 4320000L) d -= 8640000L;            /* across midnight */
    if (d < -4320000L) d += 8640000L;
    printf("Clock      : DOS %02d:%02d:%02d, RTC %02ld:%02ld:%02ld, DOS %s RTC by %ld.%02ld s\n",
           r.h.ch, r.h.cl, r.h.dh, s / 3600, (s / 60) % 60, s % 60,
           d < 0 ? "behind" : "ahead of", (d < 0 ? -d : d) / 100, (d < 0 ? -d : d) % 100);
}

int main(int argc, char **argv)
{
    uint16_t base = 0x388;
    int do_opl = 1, do_z486 = 1, i, rc;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if ((a[0] == '/' || a[0] == '-') && (a[1] == 'P' || a[1] == 'p') && a[2] == ':') {
            char *end;
            unsigned long p = strtoul(a + 3, &end, 16);
            if (*end || p == 0 || p > 0xFFFC) { usage(); return 2; }
            base = (uint16_t)p;
        } else if (!strcasecmp(a + 1, "NOOPL")) {
            do_opl = 0;
        } else if (!strcasecmp(a + 1, "NOZ486")) {
            do_z486 = 0;
        } else {
            usage();
            return (!strcmp(a + 1, "?") || !strcasecmp(a + 1, "H")) ? 0 : 2;
        }
    }

    atexit(cleanup);
    signal(SIGINT, on_signal);

    printf("VGMPlay-NG probe %s (build %s)\n", VGM_VERSION, VGM_BUILD_ID);
    printf("Compiler   : GCC %s, zlib %s\n", __VERSION__, gzcheck_zlib_version());
    report_cpu();
    report_dpmi();
    report_lfn();
    if (do_z486)
        report_z486();

    /* State left by the previous program: used as a post-exit check (AC7). */
    rc = pit_ch0_mode();
    printf("PIT start  : mode %d (%s)\n", rc,
           (rc & 3) == 3 ? "BIOS default" : "NOT the BIOS default");
    report_clock();

    pit_init();
    if (do_opl)
        report_opl(base);
    {
        /* Sanity check of the PIT itself: 10 ms busy wait measured in clocks. */
        uint16_t t0 = pit_read();
        uint16_t t1;
        pit_delay(tb_us_to_pit(10000));
        t1 = pit_read();
        printf("PIT        : 10 ms wait took %u clocks (expect >= %lu)\n",
               pit_elapsed(t0, t1), (unsigned long)tb_us_to_pit(10000));
    }
    {
        int m_before = pit_ch0_mode(), m_after;
        pit_restore();
        m_after = pit_ch0_mode();
        printf("PIT restore: mode %d -> %d (%s)\n", m_before, m_after,
               (m_after & 3) == 3 ? "OK, BIOS mode 3" : "NOT RESTORED");
        if ((m_after & 3) != 3)
            return 1;
    }

    rc = gzcheck_run();
    printf("zlib test  : %s (%d)\n", rc == 0 ? "OK" : "FAILED", rc);
    return rc == 0 ? 0 : 1;
}
