/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* dirlist.c - see dirlist.h */
#include <stdlib.h>
#include <string.h>
#include "lib/dirlist.h"
#include "lib/path.h"

void dirlist_init(dirlist_t *d)
{
    memset(d, 0, sizeof(*d));
}

void dirlist_clear(dirlist_t *d)
{
    int i;
    for (i = 0; i < d->n; i++)
        free(d->e[i].name);
    free(d->e);
    dirlist_init(d);
}

int dirlist_add(dirlist_t *d, const char *name, int kind)
{
    char *copy;
    if (d->n == d->cap) {
        int ncap = d->cap ? d->cap * 2 : 64;
        dl_entry_t *ne = realloc(d->e, (size_t)ncap * sizeof(*ne));
        if (!ne)
            return -1;
        d->e = ne;
        d->cap = ncap;
    }
    copy = malloc(strlen(name) + 1);
    if (!copy)
        return -1;
    strcpy(copy, name);
    d->e[d->n].name = copy;
    d->e[d->n].kind = kind;
    d->e[d->n].size = 0;
    d->n++;
    if (kind == DL_FILE)
        d->nfiles++;
    return 0;
}

static int cmp(const void *pa, const void *pb)
{
    const dl_entry_t *a = pa, *b = pb;
    if (a->kind != b->kind)
        return a->kind < b->kind ? -1 : 1;
    return path_natcmp(a->name, b->name);
}

void dirlist_sort(dirlist_t *d)
{
    if (d->n > 1)
        qsort(d->e, (size_t)d->n, sizeof(d->e[0]), cmp);
}

int dirlist_next_file(const dirlist_t *d, int from, int dir)
{
    int i;
    for (i = from + (dir < 0 ? -1 : 1); i >= 0 && i < d->n; i += (dir < 0 ? -1 : 1))
        if (d->e[i].kind == DL_FILE)
            return i;
    return -1;
}

int dirlist_find(const dirlist_t *d, const char *name, int kind)
{
    int i;
    for (i = 0; i < d->n; i++)
        if (d->e[i].kind == kind && !strcmp(d->e[i].name, name))
            return i;
    return -1;
}
