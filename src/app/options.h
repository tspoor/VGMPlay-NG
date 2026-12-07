/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * options.h - settings from VGMPNG.CFG and the command line.
 */
#ifndef VGM_APP_OPTIONS_H
#define VGM_APP_OPTIONS_H

#include <stdint.h>

typedef struct {
    uint16_t    port;
    uint32_t    loops;          /* requested loop count, 0 = forever */
    uint32_t    divisor;        /* PIT divisor of the playback timer */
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
    const char *dump;           /* /DUMP output file, NULL = play */
    int         cli;            /* /CLI: plain text output even without file arguments */
    const char *scrdump;        /* /SCRDUMP:file: UI screen as text at exit (tests) */
    int         shuffle;        /* playlist order */
    int         repeat;         /* repeat_t */
    int         m3u_short;      /* save playlists with 8.3 paths */
    uint32_t    rows;           /* UI text rows: 50 (8x8 font) or 25 */
    int         trace;          /* /TRACE: progress marks top right (hang hunting) */
} vgm_opts_t;

extern vgm_opts_t opt;

/* One setting (KEY, VALUE or NULL for a flag). Returns 0, or -1 if invalid. */
int  opt_set(const char *key, const char *val);
/* Read VGMPNG.CFG (or /CFG:file, or none with /NOCFG). Returns 0 or -1. */
int  opt_load_config(int argc, char **argv);
/* Apply the command-line options. Returns 0, 1 if help was shown, -1 on error
 * (usage printed). */
int  opt_parse_args(int argc, char **argv);
void opt_usage(void);
/* A command-line argument that names a file or directory (not an option). */
int  opt_is_path_arg(const char *a);

#endif
