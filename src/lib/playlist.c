/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* playlist.c - see playlist.h */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "lib/path.h"
#include "lib/playlist.h"

#define M3U_MAX_BYTES (4UL * 1024 * 1024)

static char *dup_str(const char *s)
{
    char *d;
    if (!s)
        return NULL;
    d = malloc(strlen(s) + 1);
    if (d)
        strcpy(d, s);
    return d;
}

void plist_init(playlist_t *p)
{
    memset(p, 0, sizeof(*p));
}

void plist_clear(playlist_t *p)
{
    int i;
    for (i = 0; i < p->n; i++) {
        free(p->it[i].path);
        free(p->it[i].title);
    }
    free(p->it);
    plist_init(p);
}

int plist_add(playlist_t *p, const char *path, const char *title, int32_t secs)
{
    pl_item_t *e;
    if (p->n == p->cap) {
        int ncap = p->cap ? p->cap * 2 : 64;
        pl_item_t *ni = realloc(p->it, (size_t)ncap * sizeof(*ni));
        if (!ni)
            return -1;
        p->it = ni;
        p->cap = ncap;
    }
    e = &p->it[p->n];
    memset(e, 0, sizeof(*e));
    e->path = dup_str(path);
    if (!e->path)
        return -1;
    e->title = (title && *title) ? dup_str(title) : NULL;
    e->secs = secs;
    return p->n++;
}

void plist_remove(playlist_t *p, int i)
{
    if (i < 0 || i >= p->n)
        return;
    free(p->it[i].path);
    free(p->it[i].title);
    memmove(&p->it[i], &p->it[i + 1], (size_t)(p->n - i - 1) * sizeof(p->it[0]));
    p->n--;
}

int plist_move(playlist_t *p, int i, int delta)
{
    int j = i + delta;
    pl_item_t t;
    if (i < 0 || i >= p->n || j < 0 || j >= p->n)
        return i;
    t = p->it[i];
    p->it[i] = p->it[j];
    p->it[j] = t;
    return j;
}

/* ---- M3U reading ---------------------------------------------------------- */

static void resolve(char *out, size_t n, const char *base_dir, const char *line)
{
    char tmp[PATH_LEN];
    size_t i, l = strlen(line);

    out[0] = '\0';
    if (l + 3 > n || l + 1 > sizeof(tmp))
        return;                                         /* too long: caller skips it */
    for (i = 0; i <= l; i++)
        tmp[i] = line[i] == '\\' ? '/' : line[i];
    if (isalpha((unsigned char)tmp[0]) && tmp[1] == ':') {
        memcpy(out, tmp, l + 1);                        /* drive given */
    } else if (tmp[0] == '/') {
        if (isalpha((unsigned char)base_dir[0]) && base_dir[1] == ':') {
            out[0] = base_dir[0];                       /* root of the playlist's drive */
            out[1] = ':';
            memcpy(out + 2, tmp, l + 1);
        } else {
            memcpy(out, tmp, l + 1);
        }
    } else if (path_join(out, n, base_dir, tmp) != 0) {
        out[0] = '\0';
    }
    path_normalize(out);
}

int plist_parse_m3u(playlist_t *p, const char *buf, size_t len, const char *base_dir, int *skipped)
{
    size_t pos = 0;
    int added = 0, have_inf = 0;
    int32_t inf_secs = -1;
    char inf_title[256];

    if (skipped)
        *skipped = 0;
    inf_title[0] = '\0';
    if (len >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB &&
        (unsigned char)buf[2] == 0xBF)
        pos = 3;

    while (pos < len) {
        char line[PATH_LEN + 64];
        size_t start = pos, l, a = 0;
        while (pos < len && buf[pos] != '\n')
            pos++;
        l = pos - start;
        pos++;                                          /* past '\n' */
        if (l >= sizeof(line))
            l = sizeof(line) - 1;
        memcpy(line, buf + start, l);
        line[l] = '\0';
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == ' ' || line[l - 1] == '\t'))
            line[--l] = '\0';
        while (line[a] == ' ' || line[a] == '\t')
            a++;
        if (!line[a])
            continue;
        if (line[a] == '#') {
            if (!strncmp(line + a, "#EXTINF:", 8)) {
                const char *c = strchr(line + a + 8, ',');
                inf_secs = (int32_t)strtol(line + a + 8, NULL, 10);
                snprintf(inf_title, sizeof(inf_title), "%s", c ? c + 1 : "");
                have_inf = 1;
            }
            continue;
        }
        if (strstr(line + a, "://")) {
            if (skipped)
                (*skipped)++;
        } else {
            char path[PATH_LEN];
            resolve(path, sizeof(path), base_dir, line + a);
            if (!path[0] || strlen(line + a) >= PATH_LEN) {
                if (skipped)
                    (*skipped)++;               /* too long to be a DOS path */
            } else if (plist_add(p, path, have_inf ? inf_title : NULL,
                                 have_inf ? inf_secs : -1) >= 0) {
                added++;
            }
        }
        have_inf = 0;
        inf_secs = -1;
        inf_title[0] = '\0';
    }
    return added;
}

int plist_load_m3u(playlist_t *p, const char *file, int *skipped, char *err, size_t errlen)
{
    FILE *fp = fopen(file, "rb");
    char base[PATH_LEN];
    char *buf;
    long len;
    int n;

    if (!fp) {
        snprintf(err, errlen, "cannot open the playlist");
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) != 0 || (len = ftell(fp)) < 0 || fseek(fp, 0, SEEK_SET) != 0 ||
        (unsigned long)len > M3U_MAX_BYTES) {
        fclose(fp);
        snprintf(err, errlen, "playlist is too large or unreadable");
        return -1;
    }
    buf = malloc((size_t)len + 1);
    if (!buf || fread(buf, 1, (size_t)len, fp) != (size_t)len) {
        free(buf);
        fclose(fp);
        snprintf(err, errlen, "cannot read the playlist");
        return -1;
    }
    fclose(fp);
    snprintf(base, sizeof(base), "%s", file);
    path_normalize(base);
    path_parent(base);
    n = plist_parse_m3u(p, buf, (size_t)len, base, skipped);
    free(buf);
    return n;
}

/* ---- M3U writing ---------------------------------------------------------- */

static void put_dos_path(FILE *fp, const char *s)
{
    for (; *s; s++)
        fputc(*s == '/' ? '\\' : *s, fp);
}

int plist_write_m3u(const playlist_t *p, FILE *fp, const char *base_dir, plist_xform_fn xf)
{
    char base[PATH_LEN];
    int i;

    snprintf(base, sizeof(base), "%s", base_dir);
    if (xf) {
        char sb[PATH_LEN];
        if (xf(base_dir, sb, sizeof(sb)) == 0)
            snprintf(base, sizeof(base), "%s", sb);
    }
    path_normalize(base);
    fputs("#EXTM3U\r\n", fp);
    for (i = 0; i < p->n; i++) {
        const pl_item_t *e = &p->it[i];
        char path[PATH_LEN], name[PATH_LEN];
        const char *rel, *bn;
        size_t l;

        snprintf(path, sizeof(path), "%s", e->path);
        if (xf) {
            char sp[PATH_LEN];
            if (xf(e->path, sp, sizeof(sp)) == 0)
                snprintf(path, sizeof(path), "%s", sp);
        }
        path_normalize(path);
        if (e->title) {
            snprintf(name, sizeof(name), "%s", e->title);
        } else {
            bn = path_basename(e->path);
            snprintf(name, sizeof(name), "%s", bn);
            l = strlen(name);
            if (l > 4 && name[l - 4] == '.')
                name[l - 4] = '\0';
        }
        fprintf(fp, "#EXTINF:%ld,%s\r\n", (long)e->secs, name);
        rel = path_below(path, base);
        put_dos_path(fp, rel ? rel : path);
        fputs("\r\n", fp);
    }
    return ferror(fp) ? -1 : 0;
}

int plist_save_m3u(const playlist_t *p, const char *file, plist_xform_fn xf, char *err, size_t errlen)
{
    char base[PATH_LEN];
    FILE *fp = fopen(file, "wb");
    int rc;

    if (!fp) {
        snprintf(err, errlen, "cannot create the playlist file");
        return -1;
    }
    snprintf(base, sizeof(base), "%s", file);
    path_normalize(base);
    path_parent(base);
    rc = plist_write_m3u(p, fp, base, xf);
    if (fclose(fp) != 0 || rc != 0) {
        snprintf(err, errlen, "write error (disk full?)");
        return -1;
    }
    return 0;
}

/* ---- play order ------------------------------------------------------------ */

static uint32_t rnd(plorder_t *o)
{
    o->seed = o->seed * 1664525u + 1013904223u;
    return o->seed >> 8;
}

void plorder_init(plorder_t *o, uint32_t seed)
{
    memset(o, 0, sizeof(*o));
    o->seed = seed ? seed : 1;
}

void plorder_free(plorder_t *o)
{
    free(o->perm);
    o->perm = NULL;
    o->n = o->pos = 0;
}

int plorder_build(plorder_t *o, int n, int shuffle, int first)
{
    int i;
    free(o->perm);
    o->perm = NULL;
    o->n = o->pos = 0;
    o->shuffle = shuffle;
    if (n <= 0)
        return 0;
    o->perm = malloc((size_t)n * sizeof(int));
    if (!o->perm)
        return -1;
    for (i = 0; i < n; i++)
        o->perm[i] = i;
    if (shuffle)
        for (i = n - 1; i > 0; i--) {            /* Fisher-Yates */
            int j = (int)(rnd(o) % (uint32_t)(i + 1)), t = o->perm[i];
            o->perm[i] = o->perm[j];
            o->perm[j] = t;
        }
    o->n = n;
    if (first >= 0 && first < n) {
        for (i = 0; i < n; i++)
            if (o->perm[i] == first)
                break;
        if (shuffle) {                          /* start with 'first', keep the rest shuffled */
            int t = o->perm[0];
            o->perm[0] = o->perm[i];
            o->perm[i] = t;
            o->pos = 0;
        } else {
            o->pos = i;
        }
    }
    return 0;
}

int plorder_current(const plorder_t *o)
{
    return (o->n && o->pos >= 0 && o->pos < o->n) ? o->perm[o->pos] : -1;
}

int plorder_next(plorder_t *o, int user)
{
    if (!o->n)
        return -1;
    if (o->repeat == RPT_ONE && !user)
        return plorder_current(o);
    if (o->pos + 1 < o->n) {
        o->pos++;
        return o->perm[o->pos];
    }
    if (o->repeat == RPT_OFF)
        return -1;
    if (o->shuffle) {                           /* a new permutation for the next round */
        int last = o->perm[o->n - 1];
        plorder_build(o, o->n, 1, -1);
        if (o->n > 1 && o->perm[0] == last) {   /* avoid playing the same file twice in a row */
            o->perm[0] = o->perm[o->n - 1];
            o->perm[o->n - 1] = last;
        }
    }
    o->pos = 0;
    return o->perm[0];
}

int plorder_prev(plorder_t *o)
{
    if (!o->n)
        return -1;
    if (o->pos > 0)
        o->pos--;
    else if (o->repeat == RPT_ALL)
        o->pos = o->n - 1;
    return o->perm[o->pos];
}
