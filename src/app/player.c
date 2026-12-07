/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* player.c - see player.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <dpmi.h>
#include <crt0.h>
#include "app/options.h"
#include "app/player.h"
#include "app/trace.h"
#include "core/chipmap.h"
#include "core/timebase.h"
#include "core/vgmload.h"
#include "dev/opl.h"
#include "dev/opl_detect.h"
#include "sys/io.h"
#include "sys/pit.h"
#include "sys/timer.h"
#include "sys/z486.h"

/* Lock every page of code, data, stack and heap, including memory allocated
 * later (the track buffers): the timer ISR reads them. */
int _crt0_startup_flags = _CRT0_FLAG_LOCK_MEMORY;

#define MAX_CMDS_PER_TICK 2048u
#define START_AHEAD       (64UL * 1024) /* decoded bytes past the data start before playing */

/* ---- state shared with the ISR -------------------------------------------- */

static opl_t          opl;
static chipmap_t      cmap;
static vgm_exec_t     eng;
static tb_acc_t       tacc;
static volatile int   play_active;      /* the ISR advances the track */
static volatile int   paused;           /* timeline held, carriers muted (also while seeking) */
static int32_t        credit;           /* PIT clocks the timeline may advance */
static uint32_t       tick_period;
static volatile uint32_t end_tick;      /* timer_ticks() when the last track ended */
static volatile uint32_t stall_ticks;   /* ticks spent waiting for the loader */
static uint32_t       fade_start;       /* sample position where the fade begins, 0 = none */
static uint32_t       fade_len;         /* fade length in samples */
static volatile unsigned fade_att;      /* current fade attenuation (0..63) */

/* A burst of register writes is spread over several ticks rather than
 * holding the interrupt for longer than a tick: commands run in small
 * chunks, and the tick ends when less than a third of the period is left
 * before the next reload (measured on PIT channel 0). Ticks are then never
 * merged by the interrupt controller, so the timeline (and the BIOS clock,
 * which this interrupt also drives) loses no time. Unused credit carries
 * over, so the writes keep their order and the music catches up. On the
 * z486 a chunk of 4 writes takes about 30 us. */
#define TICK_CHUNK 4u

static void play_tick(void)
{
    uint32_t start, left = 0, reserve;
    uint16_t last = 0;
    int timing = 0;
    static unsigned spin;

    if (opt.trace && (++spin & 31) == 0)
        trace_spin(76, spin >> 5);
    if (!play_active || paused)
        return;
    credit += (int32_t)tick_period;
    start = eng.cmds;
    reserve = tick_period / 3;
    while (credit > 0) {
        uint32_t used = eng.cmds - start, w;
        if (used >= MAX_CMDS_PER_TICK)
            break;                      /* continue on the next tick; the time is kept */
        /* Most ticks run a few commands; the PIT is read only once a tick
         * has used a chunk, so quiet ticks cost no port reads. */
        if (used >= TICK_CHUNK) {
            uint16_t now = pit_read();
            if (!timing) {
                left = pit_count_norm(now);     /* clocks until the next reload */
                timing = 1;
                if (left <= reserve)
                    break;
            } else {
                uint32_t el = pit_elapsed_p(last, now);
                if (el + reserve >= left)
                    break;              /* out of time: continue on the next tick */
                left -= el;
            }
            last = now;
        }
        w = vgm_exec_run(&eng, TICK_CHUNK);
        if (w == 0) {
            if (eng.state != VGM_RUNNING) {
                play_active = 0;
                end_tick = timer_ticks();
                break;
            }
            if (eng.stalled) {
                credit = 0;             /* hold the timeline until data arrives */
                stall_ticks++;
                break;
            }
            continue;                   /* chunk used up in the middle of a burst */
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
            opl_set_atten_lazy(&opl, att);
        }
    }
    /* At most this many TL writes per tick for fade steps (about 100 us on
     * the z486); a step with 18 carriers is spread over three ticks. */
    opl_update_tl(&opl, 6);
}

#define BARRIER() __asm__ __volatile__("" ::: "memory")

/* ---- hardware, timer, cleanup --------------------------------------------- */

static int  opl_open_ok;
static int  is_z486;
static char out_desc[96];
static char out_short[64];
static volatile int cleaning;

void player_shutdown(void)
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
    player_shutdown();
    signal(sig, SIG_DFL);
    raise(sig);
}

/* Ctrl-Break (and Ctrl-C) raise SIGINT. The first one only asks the front
 * end to quit, so it leaves through its normal path (screen restored, as
 * with Esc); a second one, for a program that does not respond, takes the
 * fatal path above. DJGPP delivers SIGINT in the main program, never in the
 * timer ISR (which runs on its own data selector). */
static volatile int break_req;

static void on_break(int sig)
{
    if (break_req) {
        on_fatal_signal(sig);
        return;
    }
    break_req = 1;
    signal(sig, on_break);
}

int player_break_requested(void)
{
    return break_req;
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

static struct {
    uint32_t music_ms;
    uint32_t t0;
    long     rtc0;
    int      have_end;          /* previous track ended by itself: the gap is measurable */
} sess;

int player_init(char *msg, unsigned msglen)
{
    z486_info_t zi;
    opl_detect_t od;
    int kind, delay;

    atexit(player_shutdown);
    signal(SIGINT, on_break);
    signal(SIGSEGV, on_fatal_signal);
    signal(SIGFPE, on_fatal_signal);
    signal(SIGILL, on_fatal_signal);
    signal(SIGABRT, on_fatal_signal);
    pit_init();

    memset(&zi, 0, sizeof(zi));
    if (opt.z486_probe)
        z486_probe(&zi);
    is_z486 = zi.present;
    if (opt.hw) {
        kind = opt.hw;
    } else {
        opl_detect(opt.port, &od);
        if (od.kind == OPL_NONE) {
            snprintf(msg, msglen, "no OPL found at %03Xh (status %02Xh -> %02Xh). Use /P:hhh or /HW:OPL3.",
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
    opl_reset(&opl);
    snprintf(out_desc, sizeof(out_desc), "%s at %03Xh%s, write delays %s, timer %lu Hz",
             kind == 3 ? "OPL3" : "OPL2", opt.port, opt.hw ? " (assumed)" : "",
             opl_delay_name(&opl), (unsigned long)((1193182UL + opt.divisor / 2) / opt.divisor));

    snprintf(out_short, sizeof(out_short), "%s %03Xh   delay %s   %lu Hz",
             kind == 3 ? "OPL3" : "OPL2", opt.port, opl_delay_name(&opl),
             (unsigned long)((1193182UL + opt.divisor / 2) / opt.divisor));
    sess.rtc0 = opt.stats ? rtc_sync() : -1;
    tick_period = opt.divisor;
    if (timer_start(opt.divisor, play_tick, opt.stats) != 0) {
        snprintf(msg, msglen, "cannot install the timer interrupt");
        return -1;
    }
    sess.t0 = timer_ticks();
    return 0;
}

const char *player_output_desc(void)
{
    return out_desc;
}

const char *player_output_short(void)
{
    return out_short;
}

const opl_t *player_opl(void)
{
    return &opl;
}

int player_is_z486(void)
{
    return is_z486;
}

/* ---- track slots ----------------------------------------------------------- */

typedef struct {
    char        *path;          /* malloc'ed copy, NULL = empty slot */
    int          opened;        /* loading has started (a preload slot may wait) */
    vgm_file_t   f;
    vgm_header_t h;
    int          hdr;           /* 0 = not yet, 1 = ok, -1 = invalid */
    vgm_err_t    herr;
    gd3_t        g;
    int          tags;          /* g parsed */
} slot_t;

static slot_t   slots[2];
static int      cur;            /* index of the current slot */
static pl_state_t state;
static char     err[96];
static uint32_t loops_eff;
static int      time_limited, tags_reported;
static uint32_t gap_ticks, reset_ticks;
static int      have_gap;

static void slot_free(slot_t *s)
{
    vgm_unload(&s->f);
    free(s->path);
    memset(s, 0, sizeof(*s));
}

/* Remember a path without opening it. */
static void slot_set(slot_t *s, const char *path)
{
    slot_free(s);
    s->path = malloc(strlen(path) + 1);
    if (s->path)
        strcpy(s->path, path);
}

/* Start loading the slot's file (errors end up in s->f). */
static void slot_start(slot_t *s)
{
    s->opened = 1;
    if (!s->path) {
        memset(&s->f, 0, sizeof(s->f));
        s->f.state = VGM_LD_ERROR;
        strcpy(s->f.err, "out of memory");
        return;
    }
    trace_step(TRACE_OPEN, (char)('0' + (s - slots)));
    vgm_load_open(&s->f, s->path, opt.max_mb * 1024UL * 1024UL);
}

static void slot_pump(slot_t *s)
{
    if (s->f.state == VGM_LD_LOADING) {
        trace_step(TRACE_READ, (char)('0' + (s - slots)));
        vgm_load_step(&s->f, VGM_LOAD_CHUNK);
    }
    if (s->hdr == 0 && s->f.state != VGM_LD_ERROR &&
        (s->f.state == VGM_LD_DONE || s->f.valid >= 0x100)) {
        s->herr = vgm_parse_header(s->f.data, s->f.size, &s->h);
        s->hdr = (s->herr == VGM_OK) ? 1 : -1;
    }
    if (s->f.state == VGM_LD_DONE && s->hdr == 1 && !s->tags) {
        gd3_parse(s->f.data, s->f.size, s->h.gd3, &s->g);
        s->tags = 1;
    }
}

static int slot_failed(const slot_t *s)
{
    return s->f.state == VGM_LD_ERROR || s->hdr < 0;
}

static int slot_ready(const slot_t *s)
{
    uint32_t need;
    if (s->hdr != 1)
        return 0;
    if (s->f.state == VGM_LD_DONE)
        return 1;
    need = s->h.data_start + START_AHEAD;
    return s->f.valid >= (need < s->h.eof ? need : s->h.eof);
}

/* ---- playback control ------------------------------------------------------ */

static unsigned fade_att_at(uint32_t pos)
{
    if (!fade_start || pos < fade_start)
        return 0;
    pos -= fade_start;
    return pos >= fade_len ? 63 : (unsigned)((pos * 64ULL) / fade_len);
}

static uint32_t engine_loops(void)
{
    return fade_start ? 0 : loops_eff;  /* with a fade the loop runs on until it is done */
}

static void stop_isr(void)
{
    play_active = 0;
    BARRIER();
}

/* Jump to sample position 'target' (see ARCHITECTURE.md 6.4): the ISR is held,
 * the interpreter runs silently into the shadow registers (from the start
 * when going back) and the whole register state is then sent to the chip. */
static void seek_to(slot_t *t, uint32_t target)
{
    uint32_t f = irq_save();
    int user_paused = paused;
    paused = 1;
    irq_restore(f);
    BARRIER();

    if (target < eng.samples) {
        opl_shadow_reset(&opl);
        chipmap_init(&cmap, &t->h, opl.opl3, (chipmap_pan_t)opt.pan, opl_write_shadow, &opl);
        vgm_exec_init(&eng, t->f.data, &t->h, engine_loops(), t->f.valid, chipmap_write, &cmap);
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

    tb_reset(&tacc);
    credit = (eng.samples > target) ? -(int32_t)tb_samples_to_pit(eng.samples - target) : 0;
    fade_att = fade_att_at(eng.samples);
    opl.att = (uint8_t)(user_paused ? 63 : fade_att);
    opl_flush(&opl);
    if (eng.state != VGM_RUNNING && play_active) {
        play_active = 0;
        end_tick = timer_ticks();
    }
    BARRIER();
    paused = user_paused;
}

static void start_track(slot_t *t)
{
    uint32_t r0;

    stop_isr();
    paused = 0;
    loops_eff = vgm_effective_loops(&t->h, opt.loops);
    chipmap_init(&cmap, &t->h, opl.opl3, (chipmap_pan_t)opt.pan, opl_write, &opl);
    r0 = timer_ticks();
    opl_reset(&opl);
    reset_ticks = timer_ticks() - r0;
    fade_len = opt.fade * TB_VGM_RATE;
    fade_start = (t->h.loop_offset && loops_eff && fade_len) ? vgm_play_samples(&t->h, loops_eff) : 0;
    fade_att = 0;
    vgm_exec_init(&eng, t->f.data, &t->h, engine_loops(), t->f.valid, chipmap_write, &cmap);
    chipmap_start(&cmap);
    tb_reset(&tacc);
    credit = 0;
    stall_ticks = 0;
    tick_period = opt.divisor;
    time_limited = 0;
    tags_reported = 0;
    if (opt.stats)
        timer_reset_stats();
    have_gap = sess.have_end;
    gap_ticks = timer_ticks() - end_tick;
    BARRIER();
    play_active = 1;
    if (opt.start)
        seek_to(t, opt.start * TB_VGM_RATE);
}

/* The current track stops for good: account for it. */
static void finish_track(int natural)
{
    stop_isr();
    sess.have_end = natural;
    sess.music_ms += tb_samples_to_ms(eng.samples);
}

void player_play(const char *path)
{
    slot_t *nx = &slots[cur ^ 1];

    if (state == PL_PLAYING)
        finish_track(0);
    stop_isr();
    if (nx->path && !strcmp(nx->path, path)) {
        slot_free(&slots[cur]);
        cur ^= 1;
    } else {
        slot_set(&slots[cur], path);
    }
    if (!slots[cur].opened)
        slot_start(&slots[cur]);
    err[0] = '\0';
    state = PL_LOADING;
}

void player_set_next(const char *path)
{
    slot_t *nx = &slots[cur ^ 1];
    if (path && nx->path && !strcmp(nx->path, path))
        return;
    slot_free(nx);
    if (path)
        slot_set(nx, path);             /* opened once the current track is fully loaded */
}

void player_stop(void)
{
    if (state == PL_PLAYING)
        finish_track(0);
    stop_isr();
    if (opl_open_ok)
        opl_silence(&opl);
    state = PL_IDLE;
}

static void set_err(const char *msg)
{
    snprintf(err, sizeof(err), "%s", msg);
}

int player_poll(void)
{
    slot_t *t = &slots[cur], *nx = &slots[cur ^ 1];
    int ev = 0;

    switch (state) {
    case PL_LOADING:
        slot_pump(t);
        if (slot_failed(t)) {
            set_err(t->f.state == VGM_LD_ERROR ? t->f.err : vgm_err_str(t->herr));
            state = PL_FAILED;
            sess.have_end = 0;
            return PL_EV_ERROR | PL_EV_END;
        }
        if (slot_ready(t)) {
            start_track(t);
            state = PL_PLAYING;
            ev |= PL_EV_START;
        }
        break;

    case PL_PLAYING:
        if (opt.time_limit && eng.samples / TB_VGM_RATE >= opt.time_limit) {
            time_limited = 1;
            finish_track(0);
            state = PL_ENDED;
            return PL_EV_END;
        }
        if (t->f.state == VGM_LD_LOADING) {
            slot_pump(t);
            eng.avail = t->f.valid < t->h.eof ? t->f.valid : t->h.eof;
            if (t->f.state == VGM_LD_ERROR) {
                set_err(t->f.err);
                finish_track(0);
                state = PL_FAILED;
                return PL_EV_ERROR | PL_EV_END;
            }
        } else if (nx->path) {
            if (!nx->opened)
                slot_start(nx);
            else if (!slot_failed(nx) && nx->f.state == VGM_LD_LOADING)
                slot_pump(nx);
        }
        break;

    default:
        break;
    }

    if (state == PL_PLAYING) {
        if (t->tags && !tags_reported) {
            tags_reported = 1;
            ev |= PL_EV_TAGS;
        }
        if (!play_active) {
            BARRIER();
            finish_track(eng.state != VGM_FAILED);  /* end of data or end of fade */
            state = (eng.state == VGM_FAILED) ? PL_FAILED : PL_ENDED;
            if (eng.state == VGM_FAILED)
                snprintf(err, sizeof(err), "playback stopped: %s (command %02Xh at offset %lXh)",
                         vgm_xerr_str((vgm_xerr_t)eng.xerr), eng.err_opcode, (unsigned long)eng.err_pos);
            ev |= PL_EV_END | (eng.state == VGM_FAILED ? PL_EV_ERROR : 0);
        }
    }
    return ev;
}

void player_pause_toggle(void)
{
    if (state != PL_PLAYING)
        return;
    if (!paused) {
        paused = 1;                     /* the ISR stops before the chip is touched */
        BARRIER();
        opl_set_atten(&opl, 63);
    } else {
        opl_set_atten(&opl, fade_att);
        BARRIER();
        paused = 0;
    }
}

void player_seek_rel(int seconds)
{
    uint32_t pos, step;
    if (state != PL_PLAYING)
        return;
    pos = eng.samples;
    step = (uint32_t)(seconds < 0 ? -seconds : seconds) * TB_VGM_RATE;
    pos = seconds >= 0 ? pos + step : (pos > step ? pos - step : 0);
    seek_to(&slots[cur], pos);
}

void player_status(pl_status_t *s)
{
    slot_t *t = &slots[cur];
    uint32_t f;

    memset(s, 0, sizeof(*s));
    s->state = state;
    s->path = t->path ? t->path : "";
    strcpy(s->err, err);
    s->file_size = t->f.file_size;
    s->size = t->f.size;
    s->valid = t->f.valid;
    s->compressed = t->f.compressed;
    if (state != PL_PLAYING && state != PL_ENDED && !(state == PL_FAILED && t->hdr == 1))
        return;
    s->h = &t->h;
    s->gd3 = &t->g;
    s->tags = t->tags;
    s->mapping = chipmap_describe(&cmap);
    s->loops = loops_eff;
    f = irq_save();
    s->samples = eng.samples;
    s->loop_pass = eng.loop_pass;
    irq_restore(f);
    s->total = (t->h.loop_offset && !loops_eff) ? 0 :
               vgm_play_samples(&t->h, loops_eff ? loops_eff : 1) + (fade_start ? fade_len : 0);
    s->paused = paused;
    s->fading = fade_start && s->samples >= fade_start;
    s->time_limited = time_limited;
    s->dropped = cmap.dropped;
    s->xerr = (vgm_xerr_t)eng.xerr;
    s->failed = eng.state == VGM_FAILED;
    s->err_opcode = eng.err_opcode;
    s->err_pos = eng.err_pos;
    s->underruns = eng.underruns;
    s->stall_ticks = stall_ticks;
    s->have_gap = have_gap;
    s->gap_ms = tb_pit_to_ms((uint64_t)gap_ticks * opt.divisor);
    s->reset_ms = tb_pit_to_ms((uint64_t)reset_ticks * opt.divisor);
}

void player_session(uint32_t *music_ms, uint32_t *timer_ms, long *rtc_s)
{
    long rtc1 = rtc_seconds();
    *music_ms = sess.music_ms;
    *timer_ms = tb_pit_to_ms((uint64_t)(timer_ticks() - sess.t0) * opt.divisor);
    *rtc_s = -1;
    if (sess.rtc0 >= 0 && rtc1 >= 0) {
        long d = rtc1 - sess.rtc0;
        *rtc_s = d < 0 ? d + 86400 : d;
    }
}

uint32_t player_track_bytes(void)
{
    return slots[0].f.size + slots[1].f.size;
}
