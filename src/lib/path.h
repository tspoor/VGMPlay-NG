/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * path.h - path strings for the browser (portable).
 *
 * Paths use '/' internally, as DJGPP's _fixpath() returns them
 * ("c:/music/game"); '\' is accepted as well. Long names and spaces are
 * ordinary characters. Display uses '\' and an upper-case drive letter.
 */
#ifndef VGM_LIB_PATH_H
#define VGM_LIB_PATH_H

#include <stddef.h>

#define PATH_LEN 260

/* dir + '/' + name into out. Returns 0, or -1 if it does not fit. */
int         path_join(char *out, size_t n, const char *dir, const char *name);
/* Remove the last component: "c:/a/b" -> "c:/a", "c:/a" -> "c:/". The root stays. */
void        path_parent(char *path);
int         path_is_root(const char *path);
/* Last component ("c:/a/b.vgz" -> "b.vgz"). */
const char *path_basename(const char *path);
/* For display: '\' separators, upper-case drive letter. */
void        path_display(char *out, size_t n, const char *path);
/* .vgm or .vgz, any case. */
int         path_is_vgm(const char *name);
/* .m3u or .m3u8, any case. */
int         path_is_m3u(const char *name);
/* In place: '\' -> '/', remove "." components and empty ones, resolve ".."
 * (never above the root). "c:/a/./b/../c" -> "c:/a/c". */
void        path_normalize(char *path);
/* If 'path' lies below directory 'dir' (case-insensitive), the part after
 * "dir/", else NULL. */
const char *path_below(const char *path, const char *dir);
/* Case-insensitive natural compare: digit runs compare by value. */
int         path_natcmp(const char *a, const char *b);

#endif
