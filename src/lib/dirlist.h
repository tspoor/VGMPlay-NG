/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * dirlist.h - the browser's list of entries (portable).
 *
 * Entries are added as the directory scan delivers them (in bounded
 * batches, by the DOS-specific scanner in the UI) and sorted once the scan
 * is complete: parent first, then directories, files and drives, each by
 * case-insensitive natural order.
 */
#ifndef VGM_LIB_DIRLIST_H
#define VGM_LIB_DIRLIST_H

#include <stdint.h>

enum { DL_PARENT = 0, DL_DIR, DL_FILE, DL_DRIVE };

typedef struct {
    char    *name;
    int      kind;
    uint32_t size;              /* bytes (files), set by the scanner */
} dl_entry_t;

typedef struct {
    dl_entry_t *e;
    int         n, cap;
    int         nfiles;
} dirlist_t;

void dirlist_init(dirlist_t *d);
void dirlist_clear(dirlist_t *d);
/* Returns 0, or -1 when out of memory (the entry is not added). */
int  dirlist_add(dirlist_t *d, const char *name, int kind);
void dirlist_sort(dirlist_t *d);
/* Index of the first DL_FILE after 'from' (or before it, dir < 0), or -1. */
int  dirlist_next_file(const dirlist_t *d, int from, int dir);
/* Index of the entry with this name and kind, or -1. */
int  dirlist_find(const dirlist_t *d, const char *name, int kind);

#endif
