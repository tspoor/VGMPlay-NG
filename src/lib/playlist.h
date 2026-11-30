/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * playlist.h - playlist entries, M3U reading/writing, play order (portable).
 *
 * M3U reading (ARCHITECTURE.md 6.8):
 *   - #EXTM3U and #EXTINF:seconds,title are understood; other # lines are
 *     ignored; a UTF-8 BOM is skipped; CR LF and LF line ends are accepted.
 *   - '\' and '/' are both separators. "c:\x\y.vgz" is absolute, "\x\y.vgz"
 *     is on the playlist's drive, anything else is relative to the
 *     playlist's directory. "." and ".." are resolved.
 *   - URLs (anything with "://") and paths too long for DOS are skipped
 *     and counted.
 *   - Byte values above 127 are kept as they are (DOS code page names).
 * M3U writing: #EXTM3U, #EXTINF per entry, paths relative to the playlist's
 * directory when the file lies below it, absolute otherwise; '\' separators
 * and CR LF line ends, as DOS and Windows players expect.
 *
 * Play order: sequential or shuffled (a permutation: every entry once before
 * any repeats), with repeat off / all / one.
 */
#ifndef VGM_LIB_PLAYLIST_H
#define VGM_LIB_PLAYLIST_H

#include <stdio.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char    *path;          /* absolute, '/' separators */
    char    *title;         /* from #EXTINF, or NULL */
    int32_t  secs;          /* from #EXTINF, -1 = unknown */
    uint8_t  bad;           /* could not be played */
} pl_item_t;

typedef struct {
    pl_item_t *it;
    int        n, cap;
} playlist_t;

void plist_init(playlist_t *p);
void plist_clear(playlist_t *p);
/* Append; returns the index, or -1 when out of memory. */
int  plist_add(playlist_t *p, const char *path, const char *title, int32_t secs);
void plist_remove(playlist_t *p, int i);
/* Move entry i by delta (-1 up, +1 down); returns its new index. */
int  plist_move(playlist_t *p, int i, int delta);

/* Parse M3U text. base_dir: the playlist's directory ('/' separators).
 * Returns the number of entries added; *skipped counts URLs. */
int  plist_parse_m3u(playlist_t *p, const char *buf, size_t len, const char *base_dir, int *skipped);
/* Read an M3U file (at most 4 MB). Returns entries added, or -1 (err set). */
int  plist_load_m3u(playlist_t *p, const char *file, int *skipped, char *err, size_t errlen);

/* Optional path conversion when saving (e.g. to 8.3 names). Returns 0 and
 * fills out, or -1 to keep the path unchanged. */
typedef int (*plist_xform_fn)(const char *in, char *out, size_t n);
int  plist_write_m3u(const playlist_t *p, FILE *fp, const char *base_dir, plist_xform_fn xf);
/* Returns 0, or -1 (err set). */
int  plist_save_m3u(const playlist_t *p, const char *file, plist_xform_fn xf, char *err, size_t errlen);

/* ---- play order ---------------------------------------------------------- */

typedef enum { RPT_OFF = 0, RPT_ALL, RPT_ONE } repeat_t;

typedef struct {
    int     *perm;          /* order of item indices */
    int      n, pos;
    int      shuffle;
    repeat_t repeat;
    uint32_t seed;
} plorder_t;

void plorder_init(plorder_t *o, uint32_t seed);
void plorder_free(plorder_t *o);
/* (Re)build for n items, starting with item 'first' (or -1). Returns 0 or -1. */
int  plorder_build(plorder_t *o, int n, int shuffle, int first);
int  plorder_current(const plorder_t *o);
/* Next item to play after the current one ends (user = 0) or on request
 * (user = 1: repeat-one does not hold). -1 = end. */
int  plorder_next(plorder_t *o, int user);
int  plorder_prev(plorder_t *o);

#endif
