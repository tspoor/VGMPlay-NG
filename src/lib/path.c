/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* path.c - see path.h */
#include <ctype.h>
#include <string.h>
#include "lib/path.h"

static int is_sep(char c)
{
    return c == '/' || c == '\\';
}

int path_join(char *out, size_t n, const char *dir, const char *name)
{
    size_t dl = strlen(dir), nl = strlen(name);
    int sep = dl > 0 && !is_sep(dir[dl - 1]);
    if (dl + (size_t)sep + nl + 1 > n)
        return -1;
    memmove(out, dir, dl);
    if (sep)
        out[dl++] = '/';
    memcpy(out + dl, name, nl + 1);
    return 0;
}

/* Length of the root part: "c:/" = 3, "/" = 1, "c:" = 2, else 0. */
static size_t root_len(const char *p)
{
    if (isalpha((unsigned char)p[0]) && p[1] == ':')
        return is_sep(p[2]) ? 3 : 2;
    return is_sep(p[0]) ? 1 : 0;
}

int path_is_root(const char *path)
{
    size_t r = root_len(path), l = strlen(path);
    while (l > r && is_sep(path[l - 1]))
        l--;
    return l <= r;
}

void path_parent(char *path)
{
    size_t r = root_len(path), l = strlen(path);
    while (l > r && is_sep(path[l - 1]))
        l--;
    while (l > r && !is_sep(path[l - 1]))
        l--;
    while (l > r && is_sep(path[l - 1]))
        l--;
    path[l] = '\0';
    if (l == 2 && path[1] == ':')       /* "c:" -> "c:/" */
        strcpy(path + 2, "/");
}

const char *path_basename(const char *path)
{
    const char *b = path, *p;
    for (p = path; *p; p++)
        if (is_sep(*p) || (*p == ':' && p == path + 1))
            b = p + 1;
    return b;
}

void path_display(char *out, size_t n, const char *path)
{
    size_t i;
    if (n == 0)
        return;
    for (i = 0; path[i] && i + 1 < n; i++)
        out[i] = path[i] == '/' ? '\\' : path[i];
    out[i] = '\0';
    if (i >= 2 && out[1] == ':')
        out[0] = (char)toupper((unsigned char)out[0]);
}

int path_is_vgm(const char *name)
{
    size_t l = strlen(name);
    const char *e;
    if (l < 5)
        return 0;
    e = name + l - 4;
    return e[0] == '.' && tolower((unsigned char)e[1]) == 'v' &&
           tolower((unsigned char)e[2]) == 'g' &&
           (tolower((unsigned char)e[3]) == 'm' || tolower((unsigned char)e[3]) == 'z');
}

int path_natcmp(const char *a, const char *b)
{
    while (*a && *b) {
        if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
            const char *sa, *sb;
            size_t la, lb;
            while (*a == '0' && isdigit((unsigned char)a[1])) a++;
            while (*b == '0' && isdigit((unsigned char)b[1])) b++;
            for (sa = a; isdigit((unsigned char)*a); a++) ;
            for (sb = b; isdigit((unsigned char)*b); b++) ;
            la = (size_t)(a - sa);
            lb = (size_t)(b - sb);
            if (la != lb)
                return la < lb ? -1 : 1;
            {
                int c = memcmp(sa, sb, la);
                if (c)
                    return c < 0 ? -1 : 1;
            }
        } else {
            int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
            if (ca != cb)
                return ca < cb ? -1 : 1;
            a++;
            b++;
        }
    }
    return *a ? 1 : *b ? -1 : 0;
}

int path_is_m3u(const char *name)
{
    size_t l = strlen(name);
    const char *e;
    if (l >= 6) {
        e = name + l - 5;
        if (e[0] == '.' && tolower((unsigned char)e[1]) == 'm' && tolower((unsigned char)e[2]) == '3' &&
            tolower((unsigned char)e[3]) == 'u' && e[4] == '8')
            return 1;
    }
    if (l < 5)
        return 0;
    e = name + l - 4;
    return e[0] == '.' && tolower((unsigned char)e[1]) == 'm' && e[2] == '3' &&
           tolower((unsigned char)e[3]) == 'u';
}

void path_normalize(char *path)
{
    char *p, *out, *end;
    size_t r;

    for (p = path; *p; p++)
        if (*p == '\\')
            *p = '/';
    r = root_len(path);
    end = path + strlen(path);          /* fixed: writing may overwrite the old terminator */
    out = path + r;
    p = path + r;
    while (p < end) {
        char *seg = p;
        size_t n;
        while (p < end && *p != '/')
            p++;
        n = (size_t)(p - seg);
        if (p < end)
            p++;
        if (n == 0 || (n == 1 && seg[0] == '.'))
            continue;
        if (n == 2 && seg[0] == '.' && seg[1] == '.') {
            int prev_up = out >= path + r + 3 && out[-1] == '/' && out[-2] == '.' && out[-3] == '.' &&
                          (out == path + r + 3 || out[-4] == '/');
            if (out > path + r && !prev_up) {   /* drop the previous component */
                out--;
                while (out > path + r && out[-1] != '/')
                    out--;
            } else if (r == 0) {                /* relative path: keep leading ".." components */
                memmove(out, "../", 3);
                out += 3;
            }
            continue;
        }
        memmove(out, seg, n);
        out += n;
        *out++ = '/';
    }
    if (out > path + r && out[-1] == '/')
        out--;
    *out = '\0';
}

const char *path_below(const char *path, const char *dir)
{
    size_t dl = strlen(dir);
    size_t i;
    while (dl > 0 && is_sep(dir[dl - 1]))
        dl--;
    for (i = 0; i < dl; i++) {
        char a = path[i], b = dir[i];
        if (!a)
            return NULL;
        if (is_sep(a) && is_sep(b))
            continue;
        if (tolower((unsigned char)a) != tolower((unsigned char)b))
            return NULL;
    }
    if (!is_sep(path[dl]))
        return NULL;
    return path + dl + 1;
}
