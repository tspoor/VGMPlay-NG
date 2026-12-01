/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * cli.c - plain-text front end: play the files given on the command line.
 */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <pc.h>
#include <keys.h>
#include <dpmi.h>
#include <sys/stat.h>
#include "app/cli.h"
#include "app/options.h"
#include "app/player.h"
#include "app/version.h"
#include "core/timebase.h"
#include "lib/path.h"
#include "lib/playlist.h"
#include "sys/timer.h"

static void fmt_time(char *buf, uint32_t samples)
{
    uint32_t s = samples / TB_VGM_RATE;
    sprintf(buf, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void fmt_ms(char *buf, uint32_t ms)
{
    sprintf(buf, "%lu.%03lu s", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000));
}

static unsigned long free_kb(void)
{
    __dpmi_free_mem_info fm;
    if (__dpmi_get_free_memory_information(&fm) != 0)
        return 0;
    return fm.largest_available_free_block_in_bytes / 1024;
}

static void print_tags(const pl_status_t *s)
{
    const gd3_t *g = s->gd3;
    if (!g->present) {
        printf("Tag    : no GD3 tag\n");
        return;
    }
    printf("Title  : %s\n", gd3_get(g, GD3_TRACK_EN));
    printf("Game   : %s\n", gd3_get(g, GD3_GAME_EN));
    printf("System : %s\n", gd3_get(g, GD3_SYSTEM_EN));
    printf("Author : %s\n", gd3_get(g, GD3_AUTHOR_EN));
    if (g->field[GD3_DATE][0] || g->field[GD3_RIPPER][0])
        printf("Date   : %s   Ripped by: %s\n", g->field[GD3_DATE], g->field[GD3_RIPPER]);
}

static void print_info(const pl_status_t *s, int hw_opl3)
{
    const vgm_header_t *h = s->h;
    char t1[16], t2[16];

    printf("File   : %s (%s, %lu bytes", s->path, s->compressed ? "VGZ" : "VGM",
           (unsigned long)s->file_size);
    if (s->compressed)
        printf(" -> %lu", (unsigned long)s->size);
    printf(")\n");
    if (s->tags)
        print_tags(s);
    fmt_time(t1, h->total_samples);
    fmt_time(t2, h->loop_samples);
    printf("Format : VGM %lX.%02lX, %s%s %lu Hz, length %s",
           (unsigned long)(h->version >> 8), (unsigned long)(h->version & 0xFF),
           (h->flags & VGM_F_DUAL_OPL) ? "2x " : "", vgm_chip_name(h->chip),
           (unsigned long)h->chip_clock, t1);
    if (h->loop_offset && s->loops)
        printf(", loop %s played %lu time%s", t2, (unsigned long)s->loops, s->loops == 1 ? "" : "s");
    else if (h->loop_offset)
        printf(", loop %s played endlessly", t2);
    printf("\nMapping: %s\n", s->mapping);
    if ((h->flags & VGM_F_DUAL_OPL) && h->chip == VGM_CHIP_YMF262)
        printf("Note   : the second YMF262 cannot be played on one OPL3; only the first is heard\n");
    else if ((h->flags & VGM_F_DUAL_OPL) && !hw_opl3)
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

static void print_track_stats(const pl_status_t *s)
{
    timer_stats_t ts;
    uint64_t sum, total_clk;
    uint32_t i;
    char b1[24], b2[24];

    timer_get_stats(&ts);
    sum = ((uint64_t)ts.dur_sum_hi << 32) | ts.dur_sum_lo;
    total_clk = (uint64_t)ts.ticks * ts.divisor;
    printf("Stats  : ISR entry latency max %lu us; ISR time max %lu us, average load %lu.%02lu %%\n",
           (unsigned long)(tb_pit_to_ns(ts.lat_max) / 1000),
           (unsigned long)(tb_pit_to_ns(ts.dur_max) / 1000),
           (unsigned long)(total_clk ? sum * 100 / total_clk : 0),
           (unsigned long)(total_clk ? (sum * 10000 / total_clk) % 100 : 0));
    if (ts.win_clk)
        printf("Stats  : peak load %lu.%02lu %% (busiest ~1 s); ",
               (unsigned long)((uint64_t)ts.win_max * 100 / ts.win_clk),
               (unsigned long)(((uint64_t)ts.win_max * 10000 / ts.win_clk) % 100));
    else
        printf("Stats  : ");
    if (ts.ch2)
        printf("lost ticks %lu (stopwatch PIT ch2)\n", (unsigned long)ts.lost);
    else
        printf("stopwatch PIT ch0: latency and ISR time stop at one tick\n");
    printf("Stats  : latency");
    for (i = 0; i < TIMER_HIST_BINS; i++)
        printf(" %s:%lu", timer_hist_label((int)i), (unsigned long)ts.lat_hist[i]);
    printf("\n");
    fmt_ms(b1, tb_samples_to_ms(s->samples));
    fmt_ms(b2, tb_pit_to_ms(total_clk));
    printf("Stats  : music %s, timer %s, waiting for the loader %lu ticks (%lu underruns)\n",
           b1, b2, (unsigned long)s->stall_ticks, (unsigned long)s->underruns);
    if (s->have_gap)
        printf("Stats  : gap after the previous track %lu ms, of which OPL reset %lu ms\n",
               (unsigned long)s->gap_ms, (unsigned long)s->reset_ms);
    printf("Stats  : memory: tracks %lu KB (this + preloaded), largest free block %lu KB\n",
           (unsigned long)(player_track_bytes() / 1024), free_kb());
}

enum { K_NONE, K_QUIT, K_NEXT };

static int keys(void)
{
    if (player_break_requested())
        return K_QUIT;
    while (kbhit()) {
        int k = getkey();
        if (k == 27 || k == 3 || k == 'q' || k == 'Q') return K_QUIT;   /* 3: Ctrl-C as a key */
        if (k == 'n' || k == 'N')            return K_NEXT;
        if (k == K_Space)                    player_pause_toggle();
        if (k == K_Left)                     player_seek_rel(-10);
        if (k == K_Right)                    player_seek_rel(10);
    }
    return K_NONE;
}

/* The files to play: arguments in order, M3U files expanded. */
static int build_list(playlist_t *l, int argc, char **argv)
{
    int i;
    for (i = 1; i < argc; i++) {
        char err[96];
        int skipped = 0, n;
        if (!opt_is_path_arg(argv[i]))
            continue;
        if (!path_is_m3u(argv[i])) {
            plist_add(l, argv[i], NULL, -1);
            continue;
        }
        {
            char full[PATH_LEN];
            _fixpath(argv[i], full);    /* absolute, so the entries are too */
            n = plist_load_m3u(l, full, &skipped, err, sizeof(err));
        }
        if (n < 0)
            printf("Error  : %s: %s\n", argv[i], err);
        else
            printf("List   : %s: %d entries%s\n", argv[i], n, skipped ? " (some lines skipped)" : "");
    }
    return l->n;
}

static int peek_next(const plorder_t *o)
{
    if (o->repeat == RPT_ONE)
        return plorder_current(o);
    if (o->pos + 1 < o->n)
        return o->perm[o->pos + 1];
    if (o->repeat == RPT_ALL && !o->shuffle)
        return o->perm[0];
    return -1;
}

int cli_run(int argc, char **argv)
{
    char msg[120], t1[16], t2[16];
    int a, failures = 0, quit = 0, show = isatty(1), hw_opl3, fails_in_row = 0;
    playlist_t list;
    plorder_t order;
    pl_status_t s;

    printf("VGMPlay-NG " VGM_VERSION " (build " VGM_BUILD_ID ")\n");
    if (player_init(msg, sizeof(msg)) != 0) {
        printf("Error  : %s\n", msg);
        return 1;
    }
    printf("Output : %s\n", player_output_desc());
    if (player_is_z486())
        printf("System : MiSTer z486 core detected\n");
    hw_opl3 = strncmp(player_output_desc(), "OPL3", 4) == 0;

    plist_init(&list);
    plorder_init(&order, timer_ticks() * 2654435761u + 1);
    build_list(&list, argc, argv);
    plorder_build(&order, list.n, opt.shuffle, opt.shuffle ? -1 : 0);
    order.repeat = (repeat_t)opt.repeat;

    for (a = plorder_current(&order); a >= 0 && !quit; ) {
        uint32_t last_shown = 0xFFFFFFFFUL, refresh = 0;
        int started = 0, tags_shown = 0, k = K_NONE, n = peek_next(&order);
        const char *path = list.it[a].path;

        printf("\n");
        player_play(path);
        player_set_next(n >= 0 ? list.it[n].path : NULL);
        for (;;) {
            int ev = player_poll();
            uint32_t now = timer_ticks();

            player_status(&s);
            if (ev & PL_EV_START) {
                started = 1;
                tags_shown = s.tags;
                print_info(&s, hw_opl3);
            }
            if ((ev & PL_EV_TAGS) && started && !tags_shown) {
                tags_shown = 1;
                if (show)
                    printf("\r                                        \r");
                print_tags(&s);
            }
            if (ev & PL_EV_END)
                break;
            k = keys();
            if (k != K_NONE) {
                player_stop();          /* 's' keeps the position from just before */
                break;
            }
            if (show && started && (now - refresh >= opt.divisor / 64 + 1 || refresh == 0)) {
                refresh = now ? now : 1;
                if (s.samples / (TB_VGM_RATE / 10) != last_shown) {
                    last_shown = s.samples / (TB_VGM_RATE / 10);
                    fmt_time(t1, s.samples);
                    fmt_time(t2, s.total);
                    if (!s.h->loop_offset)
                        printf("\r  %s / %s   ", t1, t2);
                    else if (s.fading)
                        printf("\r  %s / %s  fade out  ", t1, t2);
                    else if (s.loops)
                        printf("\r  %s / %s  loop %lu/%lu   ", t1, t2,
                               (unsigned long)s.loop_pass, (unsigned long)s.loops);
                    else
                        printf("\r  %s  loop %lu (endless)   ", t1, (unsigned long)s.loop_pass);
                    printf(s.paused ? "[paused] " : "         ");
                    fflush(stdout);
                }
            }
        }

        if (!started) {                 /* could not be loaded */
            printf("Error  : %s: %s\n", path, s.err);
            failures++;
            if (++fails_in_row >= 10) {
                printf("Error  : stopped after 10 failures in a row\n");
                break;
            }
            a = plorder_next(&order, 1);
            continue;
        }
        if (show)
            printf("\n");
        fmt_time(t1, s.samples);
        printf("Played : %s%s\n", t1, k == K_QUIT ? " (quit)" : k == K_NEXT ? " (skipped)" :
                                     s.time_limited ? " (time limit)" : "");
        if (s.state == PL_FAILED) {
            printf("Error  : %s\n", s.err);
            failures++;
        } else if (s.xerr == VGM_X_EMPTY_LOOP) {
            printf("Note   : %s\n", vgm_xerr_str(s.xerr));
        }
        if (s.dropped)
            printf("Note   : %lu writes had no place on this hardware\n", (unsigned long)s.dropped);
        if (opt.stats)
            print_track_stats(&s);
        if (k == K_QUIT || player_break_requested())
            quit = 1;
        if (s.state != PL_FAILED)
            fails_in_row = 0;
        else if (++fails_in_row >= 10) {
            printf("Error  : stopped after 10 failures in a row\n");
            break;
        }
        a = plorder_next(&order, k == K_NEXT);
    }
    plist_clear(&list);
    plorder_free(&order);

    if (opt.stats) {
        uint32_t music, tm;
        long rtc;
        player_session(&music, &tm, &rtc);
        fmt_ms(t1, music);
        fmt_ms(t2, tm);
        printf("\nSession: music %s, timer %s", t1, t2);
        if (rtc >= 0)
            printf(", RTC %ld s (+-1)", rtc);
        printf("\n");
    }
    player_shutdown();
    return failures ? 1 : 0;
}
