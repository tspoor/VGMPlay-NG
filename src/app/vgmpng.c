/*
 * vgmpng.c - VGMPlay-NG command-line player (Phase 1).
 *
 * Usage: VGMPNG [options] file [file...]
 *
 * Plays VGM/VGZ files for YM3526, YM3812 and YMF262 on an OPL2/OPL3 at a
 * configurable port. The whole file is decompressed into locked RAM, and an
 * IRQ0 handler running at a fixed rate (scheduler A, default 4.4 kHz)
 * interprets it. The foreground only shows progress and polls the keyboard.
 *
 * Every exit path (end, Esc, Ctrl-C/Ctrl-Break, fatal error, CPU exception)
 * restores the INT 8 vector and the PIT, and leaves the OPL silent and
 * OPL2-compatible.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <pc.h>
#include <dpmi.h>
#include <crt0.h>
#include "core/gd3.h"
#include "core/timebase.h"
#include "core/vgmdump.h"
#include "core/vgmexec.h"
#include "core/vgmhdr.h"
#include "core/vgmload.h"
#include "dev/opl.h"
#include "dev/opl_detect.h"
#include "sys/io.h"
#include "sys/pit.h"
#include "sys/timer.h"
#include "sys/z486.h"

#ifndef VGM_BUILD_ID
#define VGM_BUILD_ID "unknown"
#endif
#define VGM_VERSION "0.1.0-phase1"

/* Lock every page of code, data, stack and heap: the timer ISR touches the
 * track buffer, the interpreter and the OPL device. */
int _crt0_startup_flags = _CRT0_FLAG_LOCK_MEMORY;

#define DEFAULT_DIVISOR   271u      /* 1193182 / 271 = 4403 Hz, 227 us quantum */
#define MAX_CMDS_PER_TICK 2048u

/* ---- options ------------------------------------------------------------ */

static struct {
    uint16_t    port;
    uint32_t    loops;          /* requested loop count, 0 = forever */
    uint32_t    divisor;
    int         delay;          /* -1 = auto, else opl_delay_t */
    int         hw;             /* 0 = detect, 2 = OPL2, 3 = OPL3 */
    int         stats;
    int         z486_probe;
    const char *dump;
} opt = { 0x388, 2, DEFAULT_DIVISOR, -1, 0, 0, 1, NULL };

/* ---- playback state shared with the ISR --------------------------------- */

static opl_t          opl;
static vgm_exec_t     eng;
static tb_acc_t       tacc;
static volatile int   play_active;
static int32_t        credit;           /* PIT clocks the timeline may advance */
static uint32_t       tick_period;
static int            opl_open_ok;

static void play_tick(void)
{
    uint32_t start;

    if (!play_active)
        return;
    credit += (int32_t)tick_period;
    start = eng.cmds;
    while (credit > 0) {
        uint32_t used = eng.cmds - start, w;
        if (used >= MAX_CMDS_PER_TICK)
            break;                      /* continue on the next tick; the time is kept */
        w = vgm_exec_run(&eng, MAX_CMDS_PER_TICK - used);
        if (w == 0) {
            if (eng.state != VGM_RUNNING)
                play_active = 0;
            break;
        }
        credit -= (int32_t)tb_step(&tacc, w);
    }
}

/* ---- cleanup ------------------------------------------------------------ */

static volatile int cleaning;

static void cleanup(void)
{
    if (cleaning)
        return;
    cleaning = 1;
    play_active = 0;
    timer_stop();
    if (opl_open_ok)
        opl_reset(&opl);
    opl_open_ok = 0;
    pit_restore();
    cleaning = 0;
}

static void on_fatal_signal(int sig)
{
    cleanup();
    signal(sig, SIG_DFL);
    raise(sig);
}

/* ---- helpers ------------------------------------------------------------ */

static void usage(void)
{
    puts("VGMPlay-NG " VGM_VERSION " (build " VGM_BUILD_ID ")\n"
         "Usage: VGMPNG [options] file.vgm|file.vgz [...]\n"
         "  /P:hhh      OPL base port in hex (default 388)\n"
         "  /L:n        loop count, 0 = forever (default 2)\n"
         "  /HZ:n       timer rate in Hz, 1000-18000 (default 4403)\n"
         "  /DELAY:x    write delays NONE, OPL3 or OPL2 (default: OPL3 on OPL3 and z486)\n"
         "  /HW:x       assume OPL2 or OPL3 instead of detecting it\n"
         "  /NOZ486     skip the z486 signature probe\n"
         "  /STATS      measure timer latency, ISR time and drift\n"
         "  /DUMP:file  write the register stream to a file, no playback\n"
         "Keys: Esc/Q quit, N next file");
}

static int opt_eq(const char *a, const char *name, const char **val)
{
    size_t n = strlen(name);
    if (strncasecmp(a, name, n) != 0)
        return 0;
    if (val) {
        if (a[n] != ':' || !a[n + 1])
            return 0;
        *val = a + n + 1;
        return 1;
    }
    return a[n] == '\0';
}

static void fmt_time(char *buf, uint32_t samples)
{
    uint32_t s = samples / TB_VGM_RATE;
    sprintf(buf, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void print_bcd_version(uint32_t v)
{
    printf("%lX.%02lX", (unsigned long)(v >> 8), (unsigned long)(v & 0xFF));
}

/* RTC time of day in seconds via INT 1Ah AH=02h, or -1. */
static long rtc_seconds(void)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    r.h.ah = 0x02;
    r.x.flags = 0;
    __dpmi_int(0x1A, &r);
    if (r.x.flags & 1)
        return -1;
#define BCD(x) ((((x) >> 4) & 0x0F) * 10 + ((x) & 0x0F))
    return BCD(r.h.ch) * 3600L + BCD(r.h.cl) * 60L + BCD(r.h.dh);
#undef BCD
}

/* Wait for the next RTC second boundary (at most ~1 s). */
static long rtc_sync(void)
{
    long s0 = rtc_seconds(), s;
    if (s0 < 0)
        return -1;
    do {
        s = rtc_seconds();
    } while (s == s0);
    return s;
}

static void print_info(const char *path, const vgm_file_t *f, const vgm_header_t *h,
                       const gd3_t *g, uint32_t loops)
{
    char t1[16], t2[16];

    printf("File   : %s (%s, %lu bytes", path, f->compressed ? "VGZ" : "VGM",
           (unsigned long)f->file_size);
    if (f->compressed)
        printf(" -> %lu", (unsigned long)f->size);
    printf(")\n");
    if (g->present) {
        printf("Title  : %s\n", gd3_get(g, GD3_TRACK_EN));
        printf("Game   : %s\n", gd3_get(g, GD3_GAME_EN));
        printf("System : %s\n", gd3_get(g, GD3_SYSTEM_EN));
        printf("Author : %s\n", gd3_get(g, GD3_AUTHOR_EN));
        if (g->field[GD3_DATE][0] || g->field[GD3_RIPPER][0])
            printf("Date   : %s   Ripped by: %s\n", g->field[GD3_DATE], g->field[GD3_RIPPER]);
    } else {
        printf("Tag    : no GD3 tag\n");
    }
    fmt_time(t1, h->total_samples);
    fmt_time(t2, h->loop_samples);
    printf("Format : VGM ");
    print_bcd_version(h->version);
    printf(", %s %lu Hz%s, length %s", vgm_chip_name(h->chip),
           (unsigned long)h->chip_clock, (h->flags & VGM_F_DUAL_OPL) ? " (dual)" : "", t1);
    if (h->loop_offset && loops)
        printf(", loop %s played %lu time%s", t2, (unsigned long)loops, loops == 1 ? "" : "s");
    else if (h->loop_offset)
        printf(", loop %s played endlessly", t2);
    printf("\n");
    if (h->flags & VGM_F_DUAL_OPL)
        printf("Note   : second OPL chip is not supported yet; only the first is played\n");
    if (h->flags & VGM_F_OTHER_CHIPS)
        printf("Note   : non-OPL chips in this file are ignored\n");
    if (h->flags & VGM_F_BAD_LOOP)
        printf("Note   : invalid loop point ignored\n");
    if (h->flags & (VGM_F_BAD_GD3 | VGM_F_BAD_EOF))
        printf("Note   : damaged header offsets were corrected\n");
}

static void print_stats(uint32_t samples, long rtc0, long rtc1)
{
    timer_stats_t s;
    uint64_t sum, total_clk;
    uint32_t i, ms_tl, ms_tm;

    timer_get_stats(&s);
    sum = ((uint64_t)s.dur_sum_hi << 32) | s.dur_sum_lo;
    total_clk = (uint64_t)s.ticks * s.divisor;
    ms_tl = tb_samples_to_ms(samples);
    ms_tm = tb_pit_to_ms(total_clk);

    printf("Stats  : %lu ticks at divisor %lu, %lu passed to BIOS\n",
           (unsigned long)s.ticks, (unsigned long)s.divisor, (unsigned long)s.chained);
    printf("Stats  : ISR entry latency max %lu us; ISR time max %lu us, average load %lu.%02lu %%\n",
           (unsigned long)tb_pit_to_ns(s.lat_max) / 1000,
           (unsigned long)tb_pit_to_ns(s.dur_max) / 1000,
           (unsigned long)(total_clk ? sum * 100 / total_clk : 0),
           (unsigned long)(total_clk ? (sum * 10000 / total_clk) % 100 : 0));
    printf("Stats  : latency");
    for (i = 0; i < TIMER_HIST_BINS; i++)
        printf(" %s:%lu", timer_hist_label((int)i), (unsigned long)s.lat_hist[i]);
    printf("\n");
    printf("Stats  : music timeline %lu.%03lu s, timer %lu.%03lu s",
           (unsigned long)(ms_tl / 1000), (unsigned long)(ms_tl % 1000),
           (unsigned long)(ms_tm / 1000), (unsigned long)(ms_tm % 1000));
    if (rtc0 >= 0 && rtc1 >= 0) {
        long d = rtc1 - rtc0;
        if (d < 0)
            d += 86400;
        printf(", RTC %ld s (+-1)", d);
    }
    printf("\n");
}

/* ---- per-file actions --------------------------------------------------- */

enum { R_DONE, R_NEXT, R_QUIT, R_FAIL };

static int dump_file(FILE *out, const vgm_file_t *f, const vgm_header_t *h)
{
    int hw3 = (opt.hw == 2) ? 0 : 1;
    return vgm_dump(out, f->data, h, opt.loops ? opt.loops : 1, hw3) ? R_FAIL : R_DONE;
}

static int play_file(const vgm_file_t *f, const vgm_header_t *h, uint32_t loops)
{
    uint32_t total = vgm_play_samples(h, loops ? loops : 1);
    uint32_t last_shown = 0xFFFFFFFFUL, refresh = 0;
    long rtc0 = -1, rtc1 = -1;
    int result = R_DONE, show;
    char t1[16], t2[16];

    opl_reset(&opl);
    vgm_exec_init(&eng, f->data, h, loops, opl.opl3, opl_write, &opl);
    tb_reset(&tacc);
    credit = 0;
    tick_period = opt.divisor;

    if (opt.stats)
        rtc0 = rtc_sync();
    play_active = 1;
    if (timer_start(opt.divisor, play_tick, opt.stats) != 0) {
        play_active = 0;
        printf("Error  : cannot install the timer interrupt\n");
        return R_FAIL;
    }

    fmt_time(t2, total);
    show = isatty(1);           /* no progress line when output goes to a file */
    while (play_active) {
        uint32_t now = timer_ticks();
        if (kbhit()) {
            int k = getkey();
            if (k == 27 || k == 'q' || k == 'Q') { result = R_QUIT; break; }
            if (k == 'n' || k == 'N')            { result = R_NEXT; break; }
        }
        if (show && (now - refresh >= opt.divisor / 64 + 1 || refresh == 0)) {
            uint32_t smp, pass;
            uint32_t fl = irq_save();
            smp = eng.samples;
            pass = eng.loop_pass;
            irq_restore(fl);
            refresh = now ? now : 1;
            if (smp / (TB_VGM_RATE / 10) != last_shown) {
                last_shown = smp / (TB_VGM_RATE / 10);
                fmt_time(t1, smp);
                if (!h->loop_offset)
                    printf("\r  %s / %s   ", t1, t2);
                else if (loops)
                    printf("\r  %s / %s  loop %lu/%lu   ", t1, t2,
                           (unsigned long)pass, (unsigned long)loops);
                else
                    printf("\r  %s  loop %lu (endless)   ", t1, (unsigned long)pass);
                fflush(stdout);
            }
        }
    }
    play_active = 0;
    timer_stop();
    if (opt.stats)
        rtc1 = rtc_seconds();
    opl_reset(&opl);
    if (show)
        printf("\n");
    fmt_time(t1, eng.samples);
    printf("Played : %s%s\n", t1, result == R_QUIT ? " (quit)" : result == R_NEXT ? " (skipped)" : "");

    if (eng.state == VGM_FAILED) {
        printf("Error  : playback stopped: %s (command %02Xh at offset %lXh)\n",
               vgm_xerr_str((vgm_xerr_t)eng.xerr), eng.err_opcode, (unsigned long)eng.err_pos);
        result = (result == R_QUIT) ? R_QUIT : R_FAIL;
    } else if (eng.xerr == VGM_X_EMPTY_LOOP) {
        printf("Note   : %s\n", vgm_xerr_str((vgm_xerr_t)eng.xerr));
    }
    if (eng.dropped)
        printf("Note   : %lu OPL3 port-1 writes dropped (OPL2 hardware)\n", (unsigned long)eng.dropped);
    if (opt.stats)
        print_stats(eng.samples, rtc0, rtc1);
    return result;
}

static int setup_hardware(void)
{
    z486_info_t zi;
    opl_detect_t od;
    int kind, delay;

    memset(&zi, 0, sizeof(zi));
    if (opt.z486_probe)
        z486_probe(&zi);
    if (opt.hw) {
        kind = opt.hw;
    } else {
        opl_detect(opt.port, &od);
        if (od.kind == OPL_NONE) {
            printf("Error  : no OPL found at %03Xh (status %02Xh -> %02Xh). Use /P:hhh or /HW:OPL3.\n",
                   opt.port, od.status1, od.status2);
            return -1;
        }
        kind = od.kind;
    }
    /* z486: writes without delay are lost on dense music (R5, verified on the
     * core 2026-11-30), so the core gets the OPL3 profile even in OSD OPL2 mode,
     * where the FPGA chip is the same. */
    delay = opt.delay >= 0 ? opt.delay
          : (zi.present || kind == 3) ? OPL_DELAY_OPL3 : OPL_DELAY_OPL2;
    opl_open(&opl, opt.port, kind == 3, (opl_delay_t)delay);
    opl_open_ok = 1;
    printf("Output : %s at %03Xh%s, write delays %s, timer %lu Hz\n",
           kind == 3 ? "OPL3" : "OPL2", opt.port, opt.hw ? " (assumed)" : "",
           opl_delay_name((opl_delay_t)delay),
           (unsigned long)((1193182UL + opt.divisor / 2) / opt.divisor));
    if (zi.present)
        printf("System : MiSTer z486 core detected (SYSCTL ABI %u)\n", zi.abi);
    return 0;
}

int main(int argc, char **argv)
{
    int i, nfiles = 0, failures = 0, rc;
    FILE *dump_out = NULL;
    char err[96];

    for (i = 1; i < argc; i++) {
        const char *a = argv[i], *v;
        if (a[0] != '/' && a[0] != '-') {
            nfiles++;
            continue;
        }
        a++;
        if (opt_eq(a, "P", &v)) {
            char *end;
            unsigned long p = strtoul(v, &end, 16);
            if (*end || p == 0 || p > 0xFFFC) { usage(); return 2; }
            opt.port = (uint16_t)p;
        } else if (opt_eq(a, "L", &v)) {
            opt.loops = strtoul(v, NULL, 10);
        } else if (opt_eq(a, "HZ", &v)) {
            unsigned long hz = strtoul(v, NULL, 10);
            if (hz < 1000 || hz > 18000) { usage(); return 2; }
            opt.divisor = (uint32_t)((1193182UL + hz / 2) / hz);
        } else if (opt_eq(a, "DELAY", &v)) {
            if (!strcasecmp(v, "NONE"))      opt.delay = OPL_DELAY_NONE;
            else if (!strcasecmp(v, "OPL3")) opt.delay = OPL_DELAY_OPL3;
            else if (!strcasecmp(v, "OPL2")) opt.delay = OPL_DELAY_OPL2;
            else { usage(); return 2; }
        } else if (opt_eq(a, "HW", &v)) {
            if (!strcasecmp(v, "OPL3"))      opt.hw = 3;
            else if (!strcasecmp(v, "OPL2")) opt.hw = 2;
            else { usage(); return 2; }
        } else if (opt_eq(a, "DUMP", &v)) {
            opt.dump = v;
        } else if (opt_eq(a, "STATS", NULL)) {
            opt.stats = 1;
        } else if (opt_eq(a, "NOZ486", NULL)) {
            opt.z486_probe = 0;
        } else {
            usage();
            return (!strcmp(a, "?") || !strcasecmp(a, "H")) ? 0 : 2;
        }
    }
    if (nfiles == 0) {
        usage();
        return 2;
    }

    if (opt.dump) {
        dump_out = fopen(opt.dump, "w");
        if (!dump_out) {
            printf("Error  : cannot create %s\n", opt.dump);
            return 1;
        }
    } else {
        atexit(cleanup);
        signal(SIGINT, on_fatal_signal);
        signal(SIGSEGV, on_fatal_signal);
        signal(SIGFPE, on_fatal_signal);
        signal(SIGILL, on_fatal_signal);
        signal(SIGABRT, on_fatal_signal);
        pit_init();
        printf("VGMPlay-NG " VGM_VERSION " (build " VGM_BUILD_ID ")\n");
        if (setup_hardware() != 0)
            return 1;
    }

    for (i = 1; i < argc; i++) {
        const char *path = argv[i];
        vgm_file_t f;
        vgm_header_t h;
        vgm_err_t he;
        gd3_t g;
        uint32_t loops;

        if (path[0] == '/' || path[0] == '-')
            continue;
        if (!opt.dump)
            printf("\n");
        if (vgm_load(path, VGM_LOAD_MAX_DEFAULT, &f, err, sizeof(err)) != 0) {
            printf("Error  : %s: %s\n", path, err);
            failures++;
            continue;
        }
        he = vgm_parse_header(f.data, f.size, &h);
        if (he != VGM_OK) {
            printf("Error  : %s: %s\n", path, vgm_err_str(he));
            vgm_unload(&f);
            failures++;
            continue;
        }
        if (opt.dump) {
            if (dump_file(dump_out, &f, &h) != R_DONE)
                failures++;
            vgm_unload(&f);
            continue;
        }
        gd3_parse(f.data, f.size, h.gd3, &g);
        loops = vgm_effective_loops(&h, opt.loops);
        print_info(path, &f, &h, &g, loops);
        if (h.chip == VGM_CHIP_YMF262 && !opl.opl3)
            printf("Note   : OPL3 music on OPL2 hardware: the second register bank is dropped\n");
        rc = play_file(&f, &h, loops);
        vgm_unload(&f);
        if (rc == R_FAIL)
            failures++;
        if (rc == R_QUIT)
            break;
    }

    if (dump_out)
        fclose(dump_out);
    cleanup();
    return failures ? 1 : 0;
}
