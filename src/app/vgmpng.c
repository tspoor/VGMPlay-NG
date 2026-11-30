/*
 * vgmpng.c - VGMPlay-NG command-line player (Phase 2).
 *
 * Usage: VGMPNG [options] file [file...]
 *
 * Plays VGM/VGZ files for YM3526, YM3812, Y8950 (FM part) and YMF262, single
 * or dual, on an OPL2/OPL3 at a configurable port. An IRQ0 handler at a fixed
 * rate (scheduler A, default 4.4 kHz) interprets the music from locked RAM.
 *
 * The foreground loads in bounded steps: a track starts as soon as its header
 * and the first 64 KB are decoded, the rest is decoded while it plays, and
 * then the next file is loaded in the background so the change of track is
 * immediate. The timer runs for the whole session.
 *
 * Every exit path (end, Esc, Ctrl-C/Ctrl-Break, fatal error, CPU exception)
 * restores the INT 8 vector and the PIT, and leaves the OPL silent and
 * OPL2-compatible.
 *
 * Settings come from VGMPNG.CFG (current directory, else the program's
 * directory), then from the command line.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <signal.h>
#include <unistd.h>
#include <pc.h>
#include <dpmi.h>
#include <crt0.h>
#include <keys.h>
#include "core/chipmap.h"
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
#define VGM_VERSION "0.2.0-phase2"

/* Lock every page of code, data, stack and heap, including memory allocated
 * later (the track buffers): the timer ISR reads them. */
int _crt0_startup_flags = _CRT0_FLAG_LOCK_MEMORY;

#define DEFAULT_DIVISOR   271u          /* 1193182 / 271 = 4403 Hz, 227 us quantum */
#define MAX_CMDS_PER_TICK 2048u
#define START_AHEAD       (64UL * 1024) /* decoded bytes past the data start before playing */

/* ---- options ------------------------------------------------------------ */

static struct {
    uint16_t    port;
    uint32_t    loops;          /* requested loop count, 0 = forever */
    uint32_t    divisor;
    int         delay;          /* -1 = auto, else opl_delay_t */
    unsigned    delay_a, delay_d;
    int         hw;             /* 0 = detect, 2 = OPL2, 3 = OPL3 */
    int         pan;            /* chipmap_pan_t */
    int         stats;
    int         z486_probe;
    uint32_t    max_mb;
    uint32_t    time_limit;     /* seconds per track, 0 = none */
    uint32_t    fade;           /* fade-out after the last loop, seconds, 0 = none */
    uint32_t    start;          /* start each track at this second */
    const char *dump;
} opt = { 0x388, 2, DEFAULT_DIVISOR, -1, 0, 0, 0, CHIPMAP_PAN_STEREO, 0, 1, 32, 0, 5, 0, NULL };

/* ---- playback state shared with the ISR --------------------------------- */

static opl_t          opl;
static chipmap_t      cmap;
static vgm_exec_t     eng;
static tb_acc_t       tacc;
static volatile int   play_active;
static int32_t        credit;           /* PIT clocks the timeline may advance */
static uint32_t       tick_period;
static volatile uint32_t end_tick;      /* timer_ticks() when the last track ended */
static volatile uint32_t stall_ticks;   /* ticks spent waiting for the loader */
static volatile int   paused;           /* timeline held, carriers muted (also while seeking) */
static uint32_t       fade_start;       /* sample position where the fade begins, 0 = no fade */
static uint32_t       fade_len;         /* fade length in samples */
static volatile unsigned fade_att;      /* current fade attenuation (0..63) */
static int            opl_open_ok;

static void play_tick(void)
{
    uint32_t start;

    if (!play_active || paused)
        return;
    credit += (int32_t)tick_period;
    start = eng.cmds;
    while (credit > 0) {
        uint32_t used = eng.cmds - start, w;
        if (used >= MAX_CMDS_PER_TICK)
            break;                      /* continue on the next tick; the time is kept */
        w = vgm_exec_run(&eng, MAX_CMDS_PER_TICK - used);
        if (w == 0) {
            if (eng.state != VGM_RUNNING) {
                play_active = 0;
                end_tick = timer_ticks();
            } else if (eng.stalled) {
                credit = 0;             /* hold the timeline until data arrives */
                stall_ticks++;
            }
            break;
        }
        credit -= (int32_t)tb_step(&tacc, w);
    }
    if (fade_start && eng.samples >= fade_start) {
        uint32_t pos = eng.samples - fade_start;
        unsigned att = pos >= fade_len ? 64 : (unsigned)((pos * 64ULL) / fade_len);
        if (att >= 64) {                /* fade complete: end of track */
            if (play_active) {
                play_active = 0;
                end_tick = timer_ticks();
            }
        } else if (att != fade_att) {
            fade_att = att;
            opl_set_atten(&opl, att);
        }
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

/* ---- options and configuration ------------------------------------------ */

static void usage(void)
{
    puts("VGMPlay-NG " VGM_VERSION " (build " VGM_BUILD_ID ")\n"
         "Usage: VGMPNG [options] file.vgm|file.vgz [...]\n"
         "  /P:hhh       OPL base port in hex (default 388)\n"
         "  /L:n         loop count, 0 = forever (default 2)\n"
         "  /HZ:n        timer rate in Hz, 1000-18000 (default 4403)\n"
         "  /DELAY:x     write delays: AUTO (default), Z486, OPL3, OPL2, NONE,\n"
         "               a,d (microseconds) or IO:a,d (status-port reads)\n"
         "  /HW:x        assume OPL2 or OPL3 instead of detecting it\n"
         "  /PAN:x       dual-chip files: STEREO (default) or CENTRE\n"
         "  /FADE:s      fade out over s seconds after the last loop (default 5, 0 = off)\n"
         "  /START:s     start each track at second s\n"
         "  /TIME:s      stop each track after s seconds (0 = no limit)\n"
         "  /NOZ486      skip the z486 signature probe\n"
         "  /STATS       timer latency, ISR load, gaps, memory and drift vs RTC\n"
         "  /DUMP:file   write the register stream to a file, no playback\n"
         "  /CFG:file    read settings from this file; /NOCFG reads none\n"
         "Keys: Esc/Q quit, N next file, Space pause, Left/Right seek 10 s");
}

static int parse_pair(const char *v, unsigned *a, unsigned *d)
{
    char *end;
    unsigned long x = strtoul(v, &end, 10), y;
    if (end == v || *end != ',')
        return -1;
    v = end + 1;
    y = strtoul(v, &end, 10);
    if (end == v || *end || x > 1000 || y > 1000)
        return -1;
    *a = (unsigned)x;
    *d = (unsigned)y;
    return 0;
}

static int is_true(const char *v)
{
    return v == NULL || !strcmp(v, "1") || !strcasecmp(v, "YES") || !strcasecmp(v, "ON");
}

/* One setting, from the command line (/KEY:VAL) or the config file (KEY = VAL).
 * Returns 0, or -1 if the key or value is invalid. */
static int set_option(const char *k, const char *v)
{
    if (!strcasecmp(k, "P") || !strcasecmp(k, "PORT")) {
        char *end;
        unsigned long p;
        if (!v) return -1;
        p = strtoul(v, &end, 16);
        if (*end || p == 0 || p > 0xFFFC) return -1;
        opt.port = (uint16_t)p;
    } else if (!strcasecmp(k, "L") || !strcasecmp(k, "LOOPS")) {
        if (!v || !isdigit((unsigned char)*v)) return -1;
        opt.loops = strtoul(v, NULL, 10);
    } else if (!strcasecmp(k, "HZ")) {
        unsigned long hz = v ? strtoul(v, NULL, 10) : 0;
        if (hz < 1000 || hz > 18000) return -1;
        opt.divisor = (uint32_t)((1193182UL + hz / 2) / hz);
    } else if (!strcasecmp(k, "DELAY")) {
        if (!v) return -1;
        if (!strcasecmp(v, "NONE"))      opt.delay = OPL_DELAY_NONE;
        else if (!strcasecmp(v, "OPL3")) opt.delay = OPL_DELAY_OPL3;
        else if (!strcasecmp(v, "OPL2")) opt.delay = OPL_DELAY_OPL2;
        else if (!strcasecmp(v, "Z486")) opt.delay = OPL_DELAY_Z486;
        else if (!strcasecmp(v, "AUTO")) opt.delay = -1;
        else if (!strncasecmp(v, "IO:", 3) && parse_pair(v + 3, &opt.delay_a, &opt.delay_d) == 0)
            opt.delay = OPL_DELAY_IO;
        else if (parse_pair(v, &opt.delay_a, &opt.delay_d) == 0)
            opt.delay = OPL_DELAY_US;
        else return -1;
    } else if (!strcasecmp(k, "HW")) {
        if (!v) return -1;
        if (!strcasecmp(v, "OPL3"))      opt.hw = 3;
        else if (!strcasecmp(v, "OPL2")) opt.hw = 2;
        else if (!strcasecmp(v, "AUTO")) opt.hw = 0;
        else return -1;
    } else if (!strcasecmp(k, "PAN")) {
        if (!v) return -1;
        if (!strcasecmp(v, "STEREO"))                                  opt.pan = CHIPMAP_PAN_STEREO;
        else if (!strcasecmp(v, "CENTRE") || !strcasecmp(v, "CENTER")) opt.pan = CHIPMAP_PAN_CENTRE;
        else return -1;
    } else if (!strcasecmp(k, "STATS")) {
        opt.stats = is_true(v);
    } else if (!strcasecmp(k, "NOZ486")) {
        opt.z486_probe = !is_true(v);
    } else if (!strcasecmp(k, "Z486")) {
        opt.z486_probe = is_true(v);
    } else if (!strcasecmp(k, "TIME")) {
        if (!v || !isdigit((unsigned char)*v)) return -1;
        opt.time_limit = strtoul(v, NULL, 10);
        if (opt.time_limit > 86400) return -1;
    } else if (!strcasecmp(k, "FADE")) {
        if (!v || !isdigit((unsigned char)*v)) return -1;
        opt.fade = strtoul(v, NULL, 10);
        if (opt.fade > 60) return -1;
    } else if (!strcasecmp(k, "START")) {
        if (!v || !isdigit((unsigned char)*v)) return -1;
        opt.start = strtoul(v, NULL, 10);
        if (opt.start > 86400) return -1;
    } else if (!strcasecmp(k, "MAXMB")) {
        unsigned long mb = v ? strtoul(v, NULL, 10) : 0;
        if (mb < 1 || mb > 256) return -1;
        opt.max_mb = (uint32_t)mb;
    } else {
        return -1;
    }
    return 0;
}

static char *trim(char *s)
{
    char *e;
    while (isspace((unsigned char)*s))
        s++;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1]))
        *--e = '\0';
    return s;
}

/* Returns 0 if read (or absent and optional), -1 on a bad line. */
static int read_config(const char *path, int must_exist)
{
    FILE *fp = fopen(path, "r");
    char line[160];
    int n = 0, rc = 0;

    if (!fp) {
        if (must_exist) {
            printf("Error  : cannot open %s\n", path);
            return -1;
        }
        return 0;
    }
    while (fgets(line, sizeof(line), fp)) {
        char *s = line, *eq, *c, *key;
        n++;
        if ((c = strpbrk(s, ";#")) != NULL)
            *c = '\0';
        s = trim(s);
        if (!*s)
            continue;
        eq = strchr(s, '=');
        if (eq)
            *eq = '\0';
        key = trim(s);
        if (set_option(key, eq ? trim(eq + 1) : NULL) != 0) {
            printf("Error  : %s line %d: invalid setting '%s'\n", path, n, key);
            rc = -1;
        }
    }
    fclose(fp);
    return rc;
}

static int load_default_config(const char *argv0)
{
    char path[260];
    const char *slash = strrchr(argv0, '\\'), *fwd = strrchr(argv0, '/');
    FILE *fp = fopen("VGMPNG.CFG", "r");

    if (fp) {
        fclose(fp);
        return read_config("VGMPNG.CFG", 0);
    }
    if (!slash || (fwd && fwd > slash))
        slash = fwd;
    if (!slash || (size_t)(slash - argv0) + 12 >= sizeof(path))
        return 0;
    memcpy(path, argv0, (size_t)(slash - argv0 + 1));
    strcpy(path + (slash - argv0 + 1), "VGMPNG.CFG");
    return read_config(path, 0);
}

/* ---- helpers ------------------------------------------------------------ */

static void fmt_time(char *buf, uint32_t samples)
{
    uint32_t s = samples / TB_VGM_RATE;
    sprintf(buf, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void fmt_ms(char *buf, uint32_t ms)
{
    sprintf(buf, "%lu.%03lu s", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000));
}

/* RTC time of day in seconds via INT 1Ah AH=02h, or -1. */
static long rtc_seconds(void)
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

static unsigned long free_kb(void)
{
    __dpmi_free_mem_info fm;
    if (__dpmi_get_free_memory_information(&fm) != 0)
        return 0;
    return fm.largest_available_free_block_in_bytes / 1024;
}

static uint32_t ticks_to_ms(uint32_t ticks)
{
    return tb_pit_to_ms((uint64_t)ticks * opt.divisor);
}

/* ---- tracks --------------------------------------------------------------- */

typedef struct {
    int          argi;          /* argv index, -1 = empty slot */
    const char  *path;
    vgm_file_t   f;
    vgm_header_t h;
    int          hdr;           /* 0 = not yet, 1 = ok, -1 = invalid */
    vgm_err_t    herr;
    int          tags_shown;
} track_t;

static track_t trk[2];
static int     g_argc;
static char  **g_argv;

static int next_file_arg(int from)
{
    for (; from < g_argc; from++)
        if (g_argv[from][0] != '/' && g_argv[from][0] != '-')
            return from;
    return -1;
}

static void track_free(track_t *t)
{
    vgm_unload(&t->f);
    memset(t, 0, sizeof(*t));
    t->argi = -1;
}

static void track_open(track_t *t, int argi)
{
    track_free(t);
    t->argi = argi;
    t->path = g_argv[argi];
    vgm_load_open(&t->f, t->path, opt.max_mb * 1024UL * 1024UL);
}

/* One bounded loading step; parses the header as soon as it is decoded. */
static void track_pump(track_t *t)
{
    if (t->f.state == VGM_LD_LOADING)
        vgm_load_step(&t->f, VGM_LOAD_CHUNK);
    if (t->hdr == 0 && t->f.state != VGM_LD_ERROR &&
        (t->f.state == VGM_LD_DONE || t->f.valid >= 0x100)) {
        t->herr = vgm_parse_header(t->f.data, t->f.size, &t->h);
        t->hdr = (t->herr == VGM_OK) ? 1 : -1;
    }
}

static int track_failed(const track_t *t)
{
    return t->f.state == VGM_LD_ERROR || t->hdr < 0;
}

static int track_ready(const track_t *t)
{
    uint32_t need;
    if (t->hdr != 1)
        return 0;
    if (t->f.state == VGM_LD_DONE)
        return 1;
    need = t->h.data_start + START_AHEAD;
    return t->f.valid >= (need < t->h.eof ? need : t->h.eof);
}

static void print_error(const track_t *t)
{
    printf("Error  : %s: %s\n", t->path,
           t->f.state == VGM_LD_ERROR ? t->f.err : vgm_err_str(t->herr));
}

static void print_tags(track_t *t)
{
    gd3_t g;
    t->tags_shown = 1;
    if (!gd3_parse(t->f.data, t->f.size, t->h.gd3, &g)) {
        printf("Tag    : no GD3 tag\n");
        return;
    }
    printf("Title  : %s\n", gd3_get(&g, GD3_TRACK_EN));
    printf("Game   : %s\n", gd3_get(&g, GD3_GAME_EN));
    printf("System : %s\n", gd3_get(&g, GD3_SYSTEM_EN));
    printf("Author : %s\n", gd3_get(&g, GD3_AUTHOR_EN));
    if (g.field[GD3_DATE][0] || g.field[GD3_RIPPER][0])
        printf("Date   : %s   Ripped by: %s\n", g.field[GD3_DATE], g.field[GD3_RIPPER]);
}

static void print_info(track_t *t, uint32_t loops)
{
    const vgm_header_t *h = &t->h;
    char t1[16], t2[16];

    printf("File   : %s (%s, %lu bytes", t->path, t->f.compressed ? "VGZ" : "VGM",
           (unsigned long)t->f.file_size);
    if (t->f.compressed)
        printf(" -> %lu", (unsigned long)t->f.size);
    printf(")\n");
    if (t->f.state == VGM_LD_DONE)
        print_tags(t);
    fmt_time(t1, h->total_samples);
    fmt_time(t2, h->loop_samples);
    printf("Format : VGM %lX.%02lX, %s%s %lu Hz, length %s",
           (unsigned long)(h->version >> 8), (unsigned long)(h->version & 0xFF),
           (h->flags & VGM_F_DUAL_OPL) ? "2x " : "", vgm_chip_name(h->chip),
           (unsigned long)h->chip_clock, t1);
    if (h->loop_offset && loops)
        printf(", loop %s played %lu time%s", t2, (unsigned long)loops, loops == 1 ? "" : "s");
    else if (h->loop_offset)
        printf(", loop %s played endlessly", t2);
    printf("\nMapping: %s\n", chipmap_describe(&cmap));
    if ((h->flags & VGM_F_DUAL_OPL) && h->chip == VGM_CHIP_YMF262)
        printf("Note   : the second YMF262 cannot be played on one OPL3; only the first is heard\n");
    else if ((h->flags & VGM_F_DUAL_OPL) && !opl.opl3)
        printf("Note   : the second chip needs an OPL3; only the first is heard\n");
    if (h->flags & VGM_F_Y8950_ADPCM)
        printf("Note   : the Y8950 ADPCM (sample) part is not played\n");
    if (h->flags & VGM_F_OTHER_CHIPS)
        printf("Note   : other chips in this file are ignored\n");
    if (h->flags & VGM_F_BAD_LOOP)
        printf("Note   : invalid loop point ignored\n");
    if (h->flags & (VGM_F_BAD_GD3 | VGM_F_BAD_EOF))
        printf("Note   : damaged header offsets were corrected\n");
}

/* ---- statistics ----------------------------------------------------------- */

static struct {
    uint32_t music_ms;          /* sum of the tracks' timelines */
    uint32_t t0;                /* timer_ticks() at session start */
    long     rtc0;
    int      have_end;          /* previous track ended by itself: gap is measurable */
} sess;

static void print_track_stats(uint32_t samples, uint32_t gap_ticks, int have_gap, uint32_t reset_ticks)
{
    timer_stats_t s;
    uint64_t sum, total_clk;
    uint32_t i;
    char b1[24], b2[24];

    timer_get_stats(&s);
    sum = ((uint64_t)s.dur_sum_hi << 32) | s.dur_sum_lo;
    total_clk = (uint64_t)s.ticks * s.divisor;
    printf("Stats  : ISR entry latency max %lu us; ISR time max %lu us, average load %lu.%02lu %%\n",
           (unsigned long)(tb_pit_to_ns(s.lat_max) / 1000),
           (unsigned long)(tb_pit_to_ns(s.dur_max) / 1000),
           (unsigned long)(total_clk ? sum * 100 / total_clk : 0),
           (unsigned long)(total_clk ? (sum * 10000 / total_clk) % 100 : 0));
    printf("Stats  : latency");
    for (i = 0; i < TIMER_HIST_BINS; i++)
        printf(" %s:%lu", timer_hist_label((int)i), (unsigned long)s.lat_hist[i]);
    printf("\n");
    fmt_ms(b1, tb_samples_to_ms(samples));
    fmt_ms(b2, ticks_to_ms(s.ticks));
    printf("Stats  : music %s, timer %s, waiting for the loader %lu ticks (%lu underruns)\n",
           b1, b2, (unsigned long)stall_ticks, (unsigned long)eng.underruns);
    if (have_gap)
        printf("Stats  : gap after the previous track %lu ms, of which OPL reset %lu ms\n",
               (unsigned long)ticks_to_ms(gap_ticks), (unsigned long)ticks_to_ms(reset_ticks));
    printf("Stats  : memory: tracks %lu KB (this + preloaded), largest free block %lu KB\n",
           (unsigned long)((trk[0].f.size + trk[1].f.size) / 1024), free_kb());
}

static void print_session_stats(void)
{
    char b1[24], b2[24];
    long rtc1 = rtc_seconds();
    uint32_t tm = ticks_to_ms(timer_ticks() - sess.t0);

    fmt_ms(b1, sess.music_ms);
    fmt_ms(b2, tm);
    printf("\nSession: music %s, timer %s", b1, b2);
    if (sess.rtc0 >= 0 && rtc1 >= 0) {
        long d = rtc1 - sess.rtc0;
        if (d < 0)
            d += 86400;
        printf(", RTC %ld s (+-1)", d);
    }
    printf("\n");
}

/* ---- playing -------------------------------------------------------------- */

enum { R_DONE, R_NEXT, R_QUIT, R_FAIL, R_TIME, R_PAUSE, R_BACK, R_FWD };

static int poll_key(void)
{
    if (kbhit()) {
        int k = getkey();
        if (k == 27 || k == 'q' || k == 'Q') return R_QUIT;
        if (k == 'n' || k == 'N')            return R_NEXT;
        if (k == K_Space)                    return R_PAUSE;
        if (k == K_Left)                     return R_BACK;
        if (k == K_Right)                    return R_FWD;
    }
    return R_DONE;
}

/* Attenuation the fade calls for at sample position 'pos'. */
static unsigned fade_att_at(uint32_t pos)
{
    if (!fade_start || pos < fade_start)
        return 0;
    pos -= fade_start;
    return pos >= fade_len ? 63 : (unsigned)((pos * 64ULL) / fade_len);
}

/*
 * Jump to sample position 'target'. The ISR is held; the interpreter runs
 * silently into the shadow registers (from the start when going back), and
 * then the whole register state is sent to the chip. Stops early at the end
 * of the loaded data. Notes that were sounding start again from their attack.
 */
static void seek_to(track_t *t, uint32_t target, uint32_t loops_run, int user_paused)
{
    uint32_t f = irq_save();
    paused = 1;
    irq_restore(f);

    if (target < eng.samples) {
        opl_shadow_reset(&opl);
        chipmap_init(&cmap, &t->h, opl.opl3, (chipmap_pan_t)opt.pan, opl_write_shadow, &opl);
        vgm_exec_init(&eng, t->f.data, &t->h, loops_run, t->f.valid, chipmap_write, &cmap);
        chipmap_start(&cmap);
    } else {
        cmap.out = opl_write_shadow;
    }
    eng.avail = t->f.valid < t->h.eof ? t->f.valid : t->h.eof;
    while (eng.state == VGM_RUNNING && eng.samples < target) {
        vgm_exec_run(&eng, 4096);
        if (eng.stalled)
            break;
    }
    cmap.out = opl_write;

    /* The next event is due (samples - target) from now. */
    tb_reset(&tacc);
    credit = (eng.samples > target) ? -(int32_t)tb_samples_to_pit(eng.samples - target) : 0;
    fade_att = fade_att_at(eng.samples);
    opl.att = (uint8_t)(user_paused ? 63 : fade_att);
    opl_flush(&opl);
    if (eng.state != VGM_RUNNING) {
        play_active = 0;
        end_tick = timer_ticks();
    }
    paused = user_paused;
}

/* Background work while a track plays: finish it, then preload the next. */
static void background_load(track_t *cur, track_t *nxt)
{
    if (cur->f.state == VGM_LD_LOADING) {
        track_pump(cur);
        eng.avail = cur->f.valid < cur->h.eof ? cur->f.valid : cur->h.eof;
        return;
    }
    if (nxt->argi < 0) {
        int a = next_file_arg(cur->argi + 1);
        if (a >= 0)
            track_open(nxt, a);
        return;
    }
    if (!track_failed(nxt) && nxt->f.state == VGM_LD_LOADING)
        track_pump(nxt);
}

static int play_track(track_t *t, track_t *nxt)
{
    uint32_t loops = vgm_effective_loops(&t->h, opt.loops);
    uint32_t total = vgm_play_samples(&t->h, loops ? loops : 1) +
                     ((t->h.loop_offset && loops) ? opt.fade * TB_VGM_RATE : 0);
    uint32_t last_shown = 0xFFFFFFFFUL, refresh = 0, r0, reset_ticks, gap_ticks;
    int result = R_DONE, show = isatty(1), have_gap = sess.have_end;
    char t1[16], t2[16];

    /* The ISR is idle (play_active == 0) while the chip and the state are set up. */
    chipmap_init(&cmap, &t->h, opl.opl3, (chipmap_pan_t)opt.pan, opl_write, &opl);
    print_info(t, loops);
    r0 = timer_ticks();
    opl_reset(&opl);
    reset_ticks = timer_ticks() - r0;
    /* With a fade, the loop keeps running after the last counted pass until the
     * fade has finished. */
    fade_len = opt.fade * TB_VGM_RATE;
    fade_start = (t->h.loop_offset && loops && fade_len) ? vgm_play_samples(&t->h, loops) : 0;
    fade_att = 0;
    paused = 0;
    vgm_exec_init(&eng, t->f.data, &t->h, fade_start ? 0 : loops, t->f.valid, chipmap_write, &cmap);
    chipmap_start(&cmap);
    tb_reset(&tacc);
    credit = 0;
    stall_ticks = 0;
    if (opt.start)
        seek_to(t, opt.start * TB_VGM_RATE, fade_start ? 0 : loops, 0);
    tick_period = opt.divisor;
    if (opt.stats)
        timer_reset_stats();
    gap_ticks = timer_ticks() - end_tick;
    __asm__ __volatile__("" ::: "memory");     /* all state stored before the ISR may use it */
    play_active = 1;

    fmt_time(t2, total);
    while (play_active) {
        uint32_t now = timer_ticks();
        result = poll_key();
        if (result == R_PAUSE) {
            if (!paused) {
                paused = 1;                     /* ISR stops before the chip is touched */
                opl_set_atten(&opl, 63);
            } else {
                opl_set_atten(&opl, fade_att);
                paused = 0;
            }
            last_shown = 0xFFFFFFFFUL;
            result = R_DONE;
        } else if (result == R_BACK || result == R_FWD) {
            uint32_t pos = eng.samples, step = 10 * TB_VGM_RATE, was = paused;
            pos = (result == R_FWD) ? pos + step : (pos > step ? pos - step : 0);
            seek_to(t, pos, fade_start ? 0 : loops, was);
            last_shown = 0xFFFFFFFFUL;
            result = R_DONE;
        }
        if (result != R_DONE)
            break;
        if (opt.time_limit && eng.samples / TB_VGM_RATE >= opt.time_limit) {
            result = R_TIME;
            break;
        }
        background_load(t, nxt);
        if (t->f.state == VGM_LD_ERROR) {
            play_active = 0;
            printf("%sError  : %s: %s\n", show ? "\n" : "", t->path, t->f.err);
            result = R_FAIL;
            break;
        }
        if (t->f.state == VGM_LD_DONE && !t->tags_shown) {
            if (show)
                printf("\r                                        \r");
            print_tags(t);
        }
        if (show && (now - refresh >= opt.divisor / 64 + 1 || refresh == 0)) {
            uint32_t smp, pass, fl = irq_save();
            smp = eng.samples;
            pass = eng.loop_pass;
            irq_restore(fl);
            refresh = now ? now : 1;
            if (smp / (TB_VGM_RATE / 10) != last_shown) {
                last_shown = smp / (TB_VGM_RATE / 10);
                fmt_time(t1, smp);
                if (!t->h.loop_offset)
                    printf("\r  %s / %s   ", t1, t2);
                else if (loops && pass > loops)
                    printf("\r  %s / %s  fade out  ", t1, t2);
                else if (loops)
                    printf("\r  %s / %s  loop %lu/%lu   ", t1, t2,
                           (unsigned long)pass, (unsigned long)loops);
                else
                    printf("\r  %s  loop %lu (endless)   ", t1, (unsigned long)pass);
                printf(paused ? "[paused] " : "         ");
                fflush(stdout);
            }
        }
    }
    play_active = 0;
    __asm__ __volatile__("" ::: "memory");     /* read the ISR's final state after this */
    sess.have_end = (result == R_DONE && eng.state != VGM_RUNNING);
    sess.music_ms += tb_samples_to_ms(eng.samples);
    if (show)
        printf("\n");
    fmt_time(t1, eng.samples);
    printf("Played : %s%s\n", t1, result == R_QUIT ? " (quit)" : result == R_NEXT ? " (skipped)" :
                                   result == R_TIME ? " (time limit)" : "");
    if (result == R_TIME)
        result = R_DONE;

    if (eng.state == VGM_FAILED) {
        printf("Error  : playback stopped: %s (command %02Xh at offset %lXh)\n",
               vgm_xerr_str((vgm_xerr_t)eng.xerr), eng.err_opcode, (unsigned long)eng.err_pos);
        if (result == R_DONE)
            result = R_FAIL;
    } else if (eng.xerr == VGM_X_EMPTY_LOOP) {
        printf("Note   : %s\n", vgm_xerr_str((vgm_xerr_t)eng.xerr));
    }
    if (cmap.dropped)
        printf("Note   : %lu writes had no place on this hardware\n", (unsigned long)cmap.dropped);
    if (opt.stats)
        print_track_stats(eng.samples, gap_ticks, have_gap, reset_ticks);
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
    /* z486: writes closer than about 1.9 us per half are lost (R5, measured on
     * the core 2026-11-30 with /DELAY:IO), so the core gets its own profile,
     * also in OSD OPL2 mode, where the FPGA chip is the same. */
    delay = opt.delay >= 0 ? opt.delay
          : zi.present ? OPL_DELAY_Z486
          : kind == 3 ? OPL_DELAY_OPL3 : OPL_DELAY_OPL2;
    opl_open(&opl, opt.port, kind == 3, (opl_delay_t)delay, opt.delay_a, opt.delay_d);
    opl_open_ok = 1;
    printf("Output : %s at %03Xh%s, write delays %s, timer %lu Hz\n",
           kind == 3 ? "OPL3" : "OPL2", opt.port, opt.hw ? " (assumed)" : "",
           opl_delay_name(&opl),
           (unsigned long)((1193182UL + opt.divisor / 2) / opt.divisor));
    if (zi.present)
        printf("System : MiSTer z486 core detected (SYSCTL ABI %u)\n", zi.abi);
    return 0;
}

static int run_dump(void)
{
    FILE *out = fopen(opt.dump, "w");
    int i, failures = 0;
    char err[96];

    if (!out) {
        printf("Error  : cannot create %s\n", opt.dump);
        return 1;
    }
    for (i = next_file_arg(1); i >= 0; i = next_file_arg(i + 1)) {
        vgm_file_t f;
        vgm_header_t h;
        vgm_err_t he;
        if (vgm_load(g_argv[i], opt.max_mb * 1024UL * 1024UL, &f, err, sizeof(err)) != 0) {
            printf("Error  : %s: %s\n", g_argv[i], err);
            failures++;
            continue;
        }
        he = vgm_parse_header(f.data, f.size, &h);
        if (he != VGM_OK) {
            printf("Error  : %s: %s\n", g_argv[i], vgm_err_str(he));
            failures++;
        } else if (vgm_dump(out, f.data, &h, opt.loops ? opt.loops : 1, opt.hw != 2)) {
            failures++;
        }
        vgm_unload(&f);
    }
    fclose(out);
    return failures ? 1 : 0;
}

int main(int argc, char **argv)
{
    int i, failures = 0, cur = 0, a, use_cfg = 1, rc = R_DONE;
    const char *cfg = NULL;

    g_argc = argc;
    g_argv = argv;
    trk[0].argi = trk[1].argi = -1;

    for (i = 1; i < argc; i++) {
        if (argv[i][0] != '/' && argv[i][0] != '-')
            continue;
        if (!strcasecmp(argv[i] + 1, "NOCFG"))
            use_cfg = 0;
        else if (!strncasecmp(argv[i] + 1, "CFG:", 4))
            cfg = argv[i] + 5;
    }
    if (cfg ? read_config(cfg, 1) != 0 : use_cfg ? load_default_config(argv[0]) != 0 : 0)
        return 2;

    for (i = 1; i < argc; i++) {
        char key[16], *colon;
        const char *v = NULL;
        if (argv[i][0] != '/' && argv[i][0] != '-')
            continue;
        strncpy(key, argv[i] + 1, sizeof(key) - 1);
        key[sizeof(key) - 1] = '\0';
        if ((colon = strchr(key, ':')) != NULL) {
            *colon = '\0';
            v = strchr(argv[i], ':') + 1;
        }
        if (!strcasecmp(key, "NOCFG") || !strcasecmp(key, "CFG"))
            continue;
        if (!strcasecmp(key, "DUMP") && v && *v) {
            opt.dump = v;
            continue;
        }
        if (set_option(key, v) != 0) {
            usage();
            return (!strcmp(key, "?") || !strcasecmp(key, "H")) ? 0 : 2;
        }
    }
    if (next_file_arg(1) < 0) {
        usage();
        return 2;
    }
    if (opt.dump)
        return run_dump();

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

    sess.rtc0 = opt.stats ? rtc_sync() : -1;
    tick_period = opt.divisor;
    if (timer_start(opt.divisor, play_tick, opt.stats) != 0) {
        printf("Error  : cannot install the timer interrupt\n");
        return 1;
    }
    sess.t0 = timer_ticks();

    for (a = next_file_arg(1); a >= 0 && rc != R_QUIT; ) {
        track_t *t = &trk[cur], *nxt = &trk[cur ^ 1];

        if (t->argi != a)
            track_open(t, a);
        while (!track_ready(t) && !track_failed(t)) {
            if (poll_key() == R_QUIT) { rc = R_QUIT; break; }
            track_pump(t);
        }
        if (rc == R_QUIT)
            break;
        printf("\n");
        if (track_failed(t)) {
            print_error(t);
            failures++;
            sess.have_end = 0;
        } else {
            rc = play_track(t, nxt);
            if (rc == R_FAIL)
                failures++;
        }
        a = next_file_arg(a + 1);
        track_free(t);
        cur ^= 1;
    }

    play_active = 0;
    if (opt.stats)
        print_session_stats();
    track_free(&trk[0]);
    track_free(&trk[1]);
    cleanup();
    return failures ? 1 : 0;
}
