/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * player.h - playback engine for the CLI and the text-mode UI.
 *
 * Owns the OPL device, the IRQ0 timer, two track slots (current and
 * preloaded next) and the playback state. The caller drives it with
 * player_poll() from its main loop; nothing here blocks for long:
 *
 *   player_play(path)       start loading a file; it starts playing as soon
 *                           as its header and the first 64 KB are decoded
 *   player_set_next(path)   file to preload once the current one is loaded
 *   player_poll()           bounded background work; returns PL_EV_* events
 *
 * The timer runs from player_init() to player_shutdown(). Every exit path
 * must reach player_shutdown() (it is registered with atexit and the fatal
 * signals): it restores INT 8 and the PIT and leaves the OPL silent and
 * OPL2-compatible.
 */
#ifndef VGM_APP_PLAYER_H
#define VGM_APP_PLAYER_H

#include <stdint.h>
#include "core/gd3.h"
#include "core/vgmexec.h"
#include "core/vgmhdr.h"
#include "dev/opl.h"

typedef enum { PL_IDLE = 0, PL_LOADING, PL_PLAYING, PL_ENDED, PL_FAILED } pl_state_t;

enum {
    PL_EV_START = 0x01,     /* a track started playing (header and mapping known) */
    PL_EV_TAGS  = 0x02,     /* the GD3 tag of the current track is now available */
    PL_EV_END   = 0x04,     /* the track ended (normally, by time limit, or failed) */
    PL_EV_ERROR = 0x08      /* the file could not be loaded or played: see err */
};

typedef struct {
    pl_state_t   state;
    const char  *path;
    char         err[96];
    const vgm_header_t *h;          /* valid from PL_EV_START */
    const gd3_t *gd3;               /* valid from PL_EV_TAGS (present == 0: no tag) */
    int          tags;              /* gd3 is valid */
    const char  *mapping;
    uint32_t     loops;             /* effective body passes, 0 = forever */
    uint32_t     samples;           /* position */
    uint32_t     total;             /* expected length incl. fade, 0 if endless */
    uint32_t     loop_pass;
    int          paused, fading, time_limited;
    uint32_t     file_size, size, valid;
    int          compressed;
    uint32_t     dropped;           /* writes with no place on this hardware */
    vgm_xerr_t   xerr;              /* interpreter warning or error */
    int          failed;            /* interpreter stopped on an error */
    uint8_t      err_opcode;
    uint32_t     err_pos;
    /* statistics */
    uint32_t     underruns, stall_ticks;
    int          have_gap;
    uint32_t     gap_ms, reset_ms;
} pl_status_t;

/* Detect and open the OPL, start the timer. Returns 0, or -1 with msg set. */
int         player_init(char *msg, unsigned msglen);
void        player_shutdown(void);
/* "OPL3 at 388h, write delays z486 (8/8 us), timer 4403 Hz" */
const char *player_output_desc(void);
/* Compact form for the UI title: "OPL3 388h   delay z486 (8/8 us)   4403 Hz" */
const char *player_output_short(void);
int         player_is_z486(void);
/* The OPL device, read-only: register shadow and key-on counts for the meters. */
const opl_t *player_opl(void);

void        player_play(const char *path);
void        player_set_next(const char *path);
void        player_stop(void);
int         player_poll(void);
void        player_pause_toggle(void);
void        player_seek_rel(int seconds);
void        player_status(pl_status_t *s);

/* Session totals for /STATS. */
void        player_session(uint32_t *music_ms, uint32_t *timer_ms, long *rtc_s);
/* Bytes of the two track slots. */
uint32_t    player_track_bytes(void);
/* Ctrl-Break or Ctrl-C was pressed: the front end should quit as with Esc. */
int         player_break_requested(void);

#endif
