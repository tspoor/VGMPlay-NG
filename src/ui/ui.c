/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * ui.c - text-mode user interface: browser, playlist, now playing, meters.
 *
 * 80x50 (8x8 font; /ROWS:25 for 80x25), framed panels on blue with black
 * rows between them (see get_layout()):
 *   header         program, output device, long-filename status
 *   now playing    tag fields, chip and mapping, state, time, progress
 *   browser view:  folder list (name, type, size) and the playlist, with a
 *                  status line (counts, shuffle, repeat)
 *   player view:   channel meters (V switches) and the next entries
 *   row n-3        messages, or a prompt
 *   rows n-2..n-1  keys
 *
 * The main loop never blocks for long: each pass polls the keyboard, does one
 * bounded player step (loading/preloading), reads at most SCAN_BATCH
 * directory entries, and redraws at most 20 times per second, writing only
 * rows that changed. Audio runs in the timer ISR and never waits for any of
 * this.
 *
 * Two sources can play: the playlist, or a folder (Enter on a file in the
 * browser plays the music files of that folder). Shuffle and repeat apply to
 * both. Files that cannot be played are marked and skipped.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <dirent.h>
#include <dir.h>
#include <unistd.h>
#include <pc.h>
#include <keys.h>
#include <dpmi.h>
#include <sys/stat.h>
#include "app/options.h"
#include "app/player.h"
#include "app/trace.h"
#include "app/version.h"
#include "core/oplmeter.h"
#include "core/timebase.h"
#include "dev/opl.h"
#include "lib/dirlist.h"
#include "lib/path.h"
#include "lib/playlist.h"
#include "sys/lfn.h"
#include "sys/timer.h"
#include "ui/screen.h"
#include "ui/ui.h"

#define SCAN_BATCH  32
#define LW          39                  /* browser width */
#define RX          40                  /* playlist x */
#define RW          (SCR_COLS - RX)
#define MAX_FAILS   10

/* Colours: background in the high nibble. */
#define A_GAP       0x00        /* black: between panels */
#define A_BAR       0x70        /* black on grey: title line in 25-row mode */
#define A_TEXT      0x17        /* grey on blue */
#define A_FRAME     0x17        /* panel frames */
#define A_FRAMEHI   0x1F        /* frame of the focused list */
#define A_LBL       0x1F        /* white on blue: labels */
#define A_VAL       0x1E        /* yellow on blue: values, keys */
#define A_DIR       0x1F        /* folders and drives */
#define A_M3U       0x1B        /* light cyan: playlists */
#define A_PLAY      0x1E        /* yellow on blue: the playing entry */
#define A_SELF      0x5F        /* white on magenta: selection in the focused list */
#define A_SEL2      0x1B        /* light cyan on blue: selection in the other list */
#define A_DIM       0x18        /* dark grey on blue */
#define A_DOT       0x18        /* empty meter cell */
#define A_ERRBLUE   0x1C        /* light red on blue */
#define A_GREEN     0x1A
#define A_YELLOW    0x1E
#define A_RED       0x1C
#define A_BARFULL   0x1B        /* progress bar */
#define A_BAREMPTY  0x19
#define A_MSG       0x07        /* message line, on black */
#define A_MSGHI     0x0F
#define A_MSGERR    0x0C
#define A_MSGDIM    0x08

enum { F_BROWSER = 0, F_PLAYLIST = 1 };
enum { V_BROWSER = 0, V_PLAYER = 1, V_HELP = 2 };
enum { P_NONE = 0, P_SAVE, P_OVERWRITE, P_CLEAR };

/* ---- state ---------------------------------------------------------------------- */

static int        focus;
static int        view;                  /* V_BROWSER, V_PLAYER (T key) or V_HELP */
static int        help_from;             /* view to return to from the help */
static oplmeter_t meter;
static uint32_t   meter_tick;

static char       cwd[PATH_LEN];         /* browser directory */
static dirlist_t  list;
static int        bsel, btop;
static int        scan;                  /* a findfirst/findnext scan is open */
static struct ffblk ff;                  /* its next entry */
static char       select_after[PATH_LEN];
static char       lfn_desc[48];

static playlist_t pl;                    /* the user's playlist */
static int        psel, ptop, pl_dirty;
static char       pl_file[PATH_LEN];     /* last loaded or saved M3U */

static playlist_t folder;                /* folder snapshot when playing from the browser */
static playlist_t *src;                  /* what is playing: &pl, &folder or NULL */
static plorder_t  order;
static int        cur = -1;              /* index in *src of the playing entry, -1 = none */
static int        cur_removed = -1;      /* the playing entry was removed from here */
static int        fails, nfailed;
static char       last_err[400];

static char       msg[SCR_COLS + 1];
static int        msg_err;
static int        prompt;
static char       pbuf[PATH_LEN];
static char       pending_save[PATH_LEN];
static int        pfresh;                /* the prompt still shows its suggestion */

static int        last_sel_key = -1;
static uint32_t   sel_since, track_since;

/* ---- messages ----------------------------------------------------------------- */

static void say(int err, const char *fmt, const char *a, const char *b)
{
    char tmp[640];
    snprintf(tmp, sizeof(tmp), fmt, a ? a : "", b ? b : "");
    strncpy(msg, tmp, SCR_COLS);
    msg[SCR_COLS] = '\0';
    msg_err = err;
}

static void sayn(int err, const char *fmt, long n, const char *a)
{
    char tmp[640];
    snprintf(tmp, sizeof(tmp), fmt, n, a ? a : "");
    strncpy(msg, tmp, SCR_COLS);
    msg[SCR_COLS] = '\0';
    msg_err = err;
}

/* ---- drives and LFN ---------------------------------------------------------- */

/* INT 21h AX=4409h: valid for local and network (redirector) drives without
 * touching the media; error 0Fh means the drive does not exist. */
static int drive_exists(int letter)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    trace_step(TRACE_DRIVE, (char)letter);
    r.x.ax = 0x4409;
    r.h.bl = (unsigned char)(letter - 'A' + 1);
    __dpmi_int(0x21, &r);
    return !(r.x.flags & 1);
}

static void update_lfn(void)
{
    lfn_info_t li;
    char d = cwd[0] && cwd[1] == ':' ? (char)(cwd[0] & ~0x20) : 0;
    trace_step(TRACE_LFN, d ? d : '?');
    lfn_query(d, &li);
    if (li.available && li.libc_lfn)
        snprintf(lfn_desc, sizeof(lfn_desc), "LFN %c: on (%s)", d ? d : '?', li.fs_name);
    else
        snprintf(lfn_desc, sizeof(lfn_desc), "LFN %c: off (8.3)", d ? d : '?');
}

/* ---- directory scanning ------------------------------------------------------- */

/* Abandoning a scan early: an LFN search handle stays open until closed
 * (INT 21h AX=71A1h), as DJGPP's closedir does. */
static void scan_close(void)
{
    if (scan && !memcmp(ff.lfn_magic, "LFN32", 6)) {
        __dpmi_regs r;
        memset(&r, 0, sizeof(r));
        trace_step(TRACE_FCLOSE, ' ');
        r.x.ax = 0x71A1;
        r.x.bx = (unsigned short)ff.lfn_handle;
        __dpmi_int(0x21, &r);
    }
    scan = 0;
}

static void open_dir(const char *path, const char *select_name)
{
    char fixed[PATH_LEN];

    scan_close();
    dirlist_clear(&list);
    _fixpath(path, fixed);
    strcpy(cwd, fixed);
    bsel = btop = 0;
    strcpy(select_after, select_name ? select_name : "");
    if (!path_is_root(cwd))
        dirlist_add(&list, "..", DL_PARENT);
    {
        char pat[PATH_LEN + 8];
        snprintf(pat, sizeof(pat), "%s%s*.*", cwd, cwd[strlen(cwd) - 1] == '/' ? "" : "/");
        errno = 0;
        /* Hidden and system entries are left out (no FA_HIDDEN / FA_SYSTEM). */
        trace_step(TRACE_FFIRST, cwd[0]);
        if (findfirst(pat, &ff, FA_DIREC | FA_RDONLY | FA_ARCH) == 0) {
            scan = 1;
        } else if (errno != ENOENT && errno != ENMFILE) {
            char d[PATH_LEN];
            path_display(d, sizeof(d), cwd);
            say(1, "Cannot open %s: %s", d, strerror(errno));
        } else {
            scan = 1;                   /* empty: finish on the next step */
            ff.ff_name[0] = '\0';
        }
    }
    update_lfn();
}

static void scan_finish(void)
{
    int c, i;
    if (!select_after[0] && bsel > 0 && bsel < list.n)
        strcpy(select_after, list.e[bsel].name);   /* keep what the user moved to */
    scan_close();
    for (c = 'A'; c <= 'Z'; c++)
        if (drive_exists(c)) {
            char n[3] = { (char)c, ':', 0 };
            dirlist_add(&list, n, DL_DRIVE);
        }
    trace_step(TRACE_SORT, ' ');
    dirlist_sort(&list);
    bsel = 0;
    if (select_after[0])                /* _fixpath lowercases names like FADE */
        for (i = 0; i < list.n; i++)
            if (!strcasecmp(list.e[i].name, select_after)) {
                bsel = i;
                break;
            }
}

/* Music files and playlists are listed as DL_FILE. */
static int listed_file(const char *name)
{
    return path_is_vgm(name) || path_is_m3u(name);
}

static int scan_step(void)
{
    int i;
    if (!scan)
        return 0;
    for (i = 0; i < SCAN_BATCH; i++) {
        const char *n = ff.ff_name;
        if (!n[0]) {                    /* the previous findnext found no more */
            scan = 0;                   /* libc has closed the search */
            scan_finish();
            return 1;
        }
        if (strcmp(n, ".") && strcmp(n, "..")) {
            if (ff.ff_attrib & FA_DIREC) {
                dirlist_add(&list, n, DL_DIR);
            } else if (listed_file(n) && dirlist_add(&list, n, DL_FILE) == 0) {
                list.e[list.n - 1].size = (uint32_t)ff.ff_fsize;
            }
        }
        trace_step(TRACE_FNEXT, (char)('0' + i % 10));
        if (findnext(&ff) != 0)
            ff.ff_name[0] = '\0';
    }
    return 1;
}

/* Music files of a directory in browser order, read in one go (Ins on a folder). */
static int add_folder(playlist_t *dst, const char *dir)
{
    dirlist_t d;
    DIR *dp;
    struct dirent *de;
    int i, n = 0;

    dirlist_init(&d);
    trace_step(TRACE_FOLDER, ' ');
    dp = opendir(dir);
    if (!dp)
        return -1;
    while ((de = readdir(dp)) != NULL)
        if (de->d_type != DT_DIR && path_is_vgm(de->d_name))
            dirlist_add(&d, de->d_name, DL_FILE);
    closedir(dp);
    dirlist_sort(&d);
    for (i = 0; i < d.n; i++) {
        char p[PATH_LEN];
        if (path_join(p, sizeof(p), dir, d.e[i].name) == 0 && plist_add(dst, p, NULL, -1) >= 0)
            n++;
    }
    dirlist_clear(&d);
    return n;
}

/* ---- playing ------------------------------------------------------------------- */

static int peek_next(void)
{
    if (!src || !order.n)
        return -1;
    if (order.repeat == RPT_ONE)
        return plorder_current(&order);
    if (order.pos + 1 < order.n)
        return order.perm[order.pos + 1];
    if (order.repeat == RPT_ALL && !order.shuffle)
        return order.perm[0];
    return -1;                          /* shuffle starts a new round: not known yet */
}

static void play_item(int i)
{
    int nx;
    if (!src || i < 0 || i >= src->n) {
        player_stop();
        cur = -1;
        if (nfailed)
            say(1, "%s", last_err, NULL);
        else
            say(0, "End of the %s.", src == &pl ? "playlist" : "folder", NULL);
        return;
    }
    cur = i;
    cur_removed = -1;
    player_play(src->it[i].path);
    nx = peek_next();
    player_set_next(nx >= 0 ? src->it[nx].path : NULL);
    msg[0] = '\0';
}

static void start_source(playlist_t *s, int item)
{
    src = s;
    fails = nfailed = 0;
    plorder_build(&order, s->n, opt.shuffle, item);
    order.repeat = (repeat_t)opt.repeat;
    play_item(plorder_current(&order));
}

static void advance(int user)
{
    if (!src)
        return;
    if (cur < 0 && cur_removed >= 0) {          /* the playing entry was removed */
        int at = cur_removed < src->n ? cur_removed : (order.repeat == RPT_ALL ? 0 : -1);
        if (at >= 0)
            plorder_build(&order, src->n, order.shuffle, at);
        play_item(at);
        return;
    }
    play_item(plorder_next(&order, user));
}

static void go_back(void)
{
    if (src && cur >= 0)
        play_item(plorder_prev(&order));
}

/* The playlist changed while it plays: keep the order consistent. */
static void playlist_edited(void)
{
    pl_dirty = 1;
    if (src == &pl && cur >= 0) {
        repeat_t r = order.repeat;
        plorder_build(&order, pl.n, order.shuffle, cur);
        order.repeat = r;
    }
}

static void stop_all(void)
{
    player_stop();
    cur = -1;
    cur_removed = -1;
    src = NULL;
}

/* ---- playlist editing ------------------------------------------------------- */

static void pl_remove(int i)
{
    if (i < 0 || i >= pl.n)
        return;
    plist_remove(&pl, i);
    if (src == &pl) {
        if (i < cur)
            cur--;
        else if (i == cur) {
            cur = -1;
            cur_removed = i;
        } else if (cur < 0 && cur_removed > i) {
            cur_removed--;
        }
    }
    if (psel >= pl.n && psel > 0)
        psel--;
    playlist_edited();
}

static void pl_move(int delta)
{
    int j;
    if (psel < 0 || psel >= pl.n)
        return;
    j = plist_move(&pl, psel, delta);
    if (j == psel)
        return;
    if (src == &pl) {
        if (cur == psel)
            cur = j;
        else if (cur == j)
            cur = psel;
    }
    psel = j;
    playlist_edited();
}

static void pl_load(const char *file, int replace)
{
    char err[96], d[PATH_LEN];
    int skipped = 0, n;

    if (replace) {
        if (src == &pl)
            stop_all();
        plist_clear(&pl);
        psel = ptop = 0;
    }
    n = plist_load_m3u(&pl, file, &skipped, err, sizeof(err));
    path_display(d, sizeof(d), path_basename(file));
    if (n < 0) {
        say(1, "%s: %s", d, err);
        return;
    }
    if (replace) {
        snprintf(pl_file, sizeof(pl_file), "%s", file);
        pl_dirty = 0;
    } else {
        playlist_edited();
    }
    if (skipped)
        sayn(0, "Loaded %ld entries from %s (URLs and over-long lines skipped).", n, d);
    else
        sayn(0, "Loaded %ld entries from %s.", n, d);
    focus = F_PLAYLIST;
}

static int short_path(const char *in, char *out, size_t n)
{
    return lfn_short_path(in, out, n);
}

static void pl_save(const char *file)
{
    char err[96], d[PATH_LEN];
    path_display(d, sizeof(d), file);
    if (plist_save_m3u(&pl, file, opt.m3u_short ? short_path : NULL, err, sizeof(err)) != 0) {
        say(1, "%s: %s", d, err);
        return;
    }
    snprintf(pl_file, sizeof(pl_file), "%s", file);
    pl_dirty = 0;
    sayn(0, "Saved %ld entries to %s.", pl.n, d);
    {   /* show the new file if it was saved into the browsed folder */
        char dir[PATH_LEN];
        snprintf(dir, sizeof(dir), "%s", file);
        path_parent(dir);
        if (!strcasecmp(dir, cwd))
            open_dir(cwd, path_basename(file));
    }
}

/* ---- prompt ------------------------------------------------------------------- */

static void prompt_save(void)
{
    char p[PATH_LEN];
    if (pl_file[0])
        path_display(pbuf, sizeof(pbuf), pl_file);
    else if (path_join(p, sizeof(p), cwd, "PLAYLIST.M3U") == 0)
        path_display(pbuf, sizeof(pbuf), p);
    else
        strcpy(pbuf, "PLAYLIST.M3U");
    prompt = P_SAVE;
    pfresh = 1;
}

static void prompt_done(void)
{
    char path[PATH_LEN];
    struct stat st;

    switch (prompt) {
    case P_SAVE:
        prompt = P_NONE;
        if (!pbuf[0])
            return;
        if (!(isalpha((unsigned char)pbuf[0]) && pbuf[1] == ':') && pbuf[0] != '\\' && pbuf[0] != '/') {
            if (path_join(path, sizeof(path), cwd, pbuf) != 0)
                return;
        } else {
            snprintf(path, sizeof(path), "%s", pbuf);
        }
        _fixpath(path, pending_save);
        if (!path_is_m3u(pending_save) && strlen(pending_save) + 4 < sizeof(pending_save))
            strcat(pending_save, ".m3u");
        if (stat(pending_save, &st) == 0 && strcasecmp(pending_save, pl_file) != 0) {
            prompt = P_OVERWRITE;
            return;
        }
        pl_save(pending_save);
        break;
    default:
        prompt = P_NONE;
        break;
    }
}

/* Returns 1 when the key was used by the prompt. */
static int prompt_key(int k)
{
    size_t l = strlen(pbuf);
    if (prompt == P_OVERWRITE || prompt == P_CLEAR) {
        if (k == 'y' || k == 'Y') {
            if (prompt == P_OVERWRITE)
                pl_save(pending_save);
            else {
                if (src == &pl)
                    stop_all();
                plist_clear(&pl);
                psel = ptop = 0;
                pl_dirty = 0;
                pl_file[0] = '\0';
                say(0, "Playlist cleared.", NULL, NULL);
            }
        }
        prompt = P_NONE;
        return 1;
    }
    if (k == K_Escape) {
        prompt = P_NONE;
    } else if (k == K_Return || k == 0x00A || k == 0x11C || k == 0x1E0) {
        prompt_done();
    } else if (k == K_BackSpace) {
        pfresh = 0;                     /* edit the suggestion */
        if (l)
            pbuf[l - 1] = '\0';
    } else if (k >= 0x20 && k <= 0xFE && k != 0x7F) {
        if (pfresh) {                   /* typing replaces the suggestion */
            pbuf[0] = '\0';
            l = 0;
            pfresh = 0;
        }
        if (l + 1 < sizeof(pbuf)) {
            pbuf[l] = (char)k;
            pbuf[l + 1] = '\0';
        }
    }
    return 1;
}

/* ---- drawing -------------------------------------------------------------------- */

/* Screen layout, from the number of rows (50 with the 8x8 font, or 25). */
typedef struct {
    int big;                    /* framed header and the full now-playing panel */
    int np_y, np_h;             /* now playing */
    int br_y, br_h;             /* browser view: files and playlist */
    int pv_np_y, pv_np_h;       /* player view: now playing */
    int me_y, me_h;             /* player view: channel meters */
    int up_y, up_h;             /* player view: up next (0 = none) */
    int msg_y;                  /* messages and prompts; the buttons follow (3 rows) */
} layout_t;

static void get_layout(layout_t *L)
{
    int R = scr_rows(), avail;
    memset(L, 0, sizeof(*L));
    L->msg_y = R - 4;
    L->big = R >= 43;
    if (L->big) {
        L->np_y = L->pv_np_y = 4;
        L->np_h = L->pv_np_h = 8;
        avail = R - 17;                 /* rows 13 .. R-5 */
        L->br_y = 13;
        L->br_h = avail;
        L->me_y = 13;
        if (avail >= 30) {
            L->me_h = avail - 10;
            L->up_y = L->me_y + L->me_h + 1;
            L->up_h = avail - L->me_h - 1;
        } else {
            L->me_h = avail;
        }
    } else {
        L->br_y = 1;
        L->br_h = R - 11;
        L->np_y = R - 10;
        L->np_h = 6;
        L->pv_np_y = 1;
        L->pv_np_h = 6;
        L->me_y = 7;
        L->me_h = R - 11;
    }
}

static int list_rows(void)
{
    layout_t L;
    get_layout(&L);
    return L.br_h - 6;
}

static void fmt_time(char *buf, uint32_t samples)
{
    uint32_t s = samples / TB_VGM_RATE;
    sprintf(buf, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static void fmt_size(char *buf, uint32_t bytes)
{
    uint32_t kb = (bytes + 1023) / 1024;
    if (kb < 10000)
        sprintf(buf, "%lu KB", (unsigned long)kb);
    else
        sprintf(buf, "%lu MB", (unsigned long)((kb + 1023) / 1024));
}

/* Text that keeps its end when too long ("...abc"). */
static void put_tail(int x, int y, int w, uint8_t attr, const char *s)
{
    int l = (int)strlen(s);
    if (l > w && w > 3) {
        char t[SCR_COLS + 1];
        snprintf(t, sizeof(t), "...%s", s + l - (w - 3));
        scr_put(x, y, w, attr, t);
    } else {
        scr_put(x, y, w, attr, s);
    }
}

/* Marquee: text wider than its field holds for HOLD_MS, scrolls left STEP_MS
 * per character to its end, holds again, and starts over. */
#define HOLD_MS 2000u
#define STEP_MS 200u

static int marquee_offset(int excess, uint32_t since)
{
    uint32_t ms = tb_pit_to_ms((uint64_t)(timer_ticks() - since) * opt.divisor);
    uint32_t cycle = 2 * HOLD_MS + (uint32_t)excess * STEP_MS, t = ms % cycle;
    if (t < HOLD_MS)
        return 0;
    t -= HOLD_MS;
    return t >= (uint32_t)excess * STEP_MS ? excess : (int)(t / STEP_MS);
}

static void put_scroll(int x, int y, int w, uint8_t attr, const char *s, uint32_t since)
{
    int l = (int)strlen(s);
    scr_put(x, y, w, attr, l > w ? s + marquee_offset(l - w, since) : s);
}

/* Cut with a '\xAF' (>>) marker when too long. */
static void put_cut(int x, int y, int w, uint8_t attr, const char *s)
{
    scr_put(x, y, w, attr, s);
    if ((int)strlen(s) > w)
        scr_put(x + w - 1, y, 1, attr, "\xAF");
}

/* Text without padding (labels next to each other). */
static int put_at(int x, int y, uint8_t attr, const char *s)
{
    int l = (int)strlen(s);
    scr_put(x, y, l, attr, s);
    return x + l;
}

static void frame(int x, int y, int w, int h, uint8_t attr, const char *title)
{
    int j;
    scr_fill(x, y, 1, attr, (char)0xDA);
    scr_fill(x + 1, y, w - 2, attr, (char)0xC4);
    scr_fill(x + w - 1, y, 1, attr, (char)0xBF);
    for (j = 1; j < h - 1; j++) {
        scr_fill(x, y + j, 1, attr, (char)0xB3);
        scr_fill(x + 1, y + j, w - 2, A_TEXT, ' ');
        scr_fill(x + w - 1, y + j, 1, attr, (char)0xB3);
    }
    scr_fill(x, y + h - 1, 1, attr, (char)0xC0);
    scr_fill(x + 1, y + h - 1, w - 2, attr, (char)0xC4);
    scr_fill(x + w - 1, y + h - 1, 1, attr, (char)0xD9);
    if (title) {
        char t[SCR_COLS + 1];
        snprintf(t, sizeof(t), " %s ", title);
        put_at(x + 2, y, A_LBL, t);
    }
}

static const char *playing_path(void)
{
    return (src && cur >= 0 && cur < src->n) ? src->it[cur].path : "";
}

/* Entry number v, right-aligned to the width of the largest number n, so
 * the names after it line up however long the list is. */
static const char *num_col(char *buf, int v, int n)
{
    char t[12];
    int w = sprintf(buf, "%d", n), l = sprintf(t, "%d", v);
    memset(buf, ' ', (size_t)(w - l));
    strcpy(buf + w - l, t);
    return buf;
}

static const char *item_name(const pl_item_t *e)
{
    return e->title ? e->title : path_basename(e->path);
}

static void draw_header(const layout_t *L)
{
    char l[SCR_COLS + 1], r[SCR_COLS + 1];
    int y = L->big ? 1 : 0, w;
    uint8_t a = L->big ? A_TEXT : A_BAR;

    snprintf(l, sizeof(l), "\x0D VGMPlay-NG %s", VGM_VERSION);
    snprintf(r, sizeof(r), "%s   %s", player_output_short(), lfn_desc);
    if ((int)strlen(l) + (int)strlen(r) + 6 > SCR_COLS)
        snprintf(r, sizeof(r), "%s", player_output_short());
    if (L->big)
        frame(0, 0, SCR_COLS, 3, A_FRAME, NULL);
    else
        scr_fill(0, 0, SCR_COLS, A_BAR, ' ');
    put_at(2, y, L->big ? A_VAL : A_BAR, l);
    w = (int)strlen(r);
    put_at(SCR_COLS - 2 - w, y, L->big ? A_LBL : a, r);
}

/* Shorter forms of chipmap_describe() for the panel. */
static const char *short_mapping(const char *m)
{
    if (!m)
        return "-";
    if (!strncmp(m, "OPL3 music on OPL2", 18))
        return "OPL2, no bank 2";
    if (!strncmp(m, "two chips", 9))
        return strstr(m, "left") ? "2 chips, L/R" : "2 chips, centre";
    if (!strncmp(m, "single", 6))
        return "single chip";
    return m;
}

static const char *tag(const pl_status_t *s, int f)
{
    const char *v = (s->tags && s->gd3->present) ? gd3_get(s->gd3, f) : "";
    return v[0] ? v : "-";
}

static void label_value(int x, int y, int w, const char *label, const char *value)
{
    put_at(x, y, A_LBL, label);
    put_cut(x + 8, y, w, A_VAL, value);
}

static void draw_state(int x, int y, const pl_status_t *s)
{
    const char *t;
    uint8_t a = A_VAL;
    switch (s->state) {
    case PL_LOADING: t = "loading"; break;
    case PL_PLAYING:
        if (s->paused)      t = "\xBA paused";
        else if (s->fading) { t = "\x10 fading out"; a = A_GREEN; }
        else                { t = "\x10 playing"; a = A_GREEN; }
        break;
    case PL_ENDED:   t = "\xFE ended"; a = A_TEXT; break;
    case PL_FAILED:  t = "error"; a = A_ERRBLUE; break;
    default:         t = "\xFE stopped"; a = A_TEXT; break;
    }
    scr_put(x, y, 20, a, t);
}

/* "YM3812 (OPL2), 3579545 Hz": the chip and its clock from the header, with
 * a note when only part of the music plays. When it does not fit in 'width',
 * the chip family in brackets goes first, then the note. */
static void chip_line(char *buf, size_t n, const vgm_header_t *h, int width)
{
    const char *name = vgm_chip_name(h->chip), *br = strchr(name, '(');
    const char *pre = (h->flags & VGM_F_DUAL_OPL) ? "2x " : "";
    const char *note = (h->flags & VGM_F_Y8950_ADPCM) ? ", FM only" :
                       ((h->flags & VGM_F_DUAL_OPL) && h->chip == VGM_CHIP_YMF262) ? ", 1st only" : "";
    int full = (int)strlen(name), nl = full, i;

    if (br) {
        nl = (int)(br - name);
        while (nl > 0 && name[nl - 1] == ' ')
            nl--;
    }
    for (i = 0; i < 4; i++) {           /* full; short name; short, no note; full, no note */
        snprintf(buf, n, "%s%.*s%s, %lu Hz", pre, (i == 0 || i == 3) ? full : nl, name,
                 i < 2 ? note : "", (unsigned long)h->chip_clock);
        if ((int)strlen(buf) <= width)
            return;
    }
    snprintf(buf, n, "%s%.*s, %lu Hz", pre, nl, name, (unsigned long)h->chip_clock);
}

static void draw_now(int y, int h, const pl_status_t *s)
{
    char b[GD3_FIELD_MAX * 2 + 8], t1[16], t2[16], chip[48], fmt[24];
    int full = h >= 8, bar = 60, fill = 0, i;
    const char *title;

    frame(0, y, SCR_COLS, h, A_FRAME, "Now playing");
    if (s->state == PL_IDLE || !s->h) {
        if (s->state == PL_LOADING)
            draw_state(58, y + 1, s);
        return;                         /* empty until a track plays */
    }
    put_at(2, y + 1, A_LBL, "Title");
    title = tag(s, GD3_TRACK_EN);
    if (!strcmp(title, "-"))
        title = path_basename(s->path);
    put_scroll(10, y + 1, 46, A_VAL, title, track_since);
    draw_state(58, y + 1, s);

    chip_line(chip, sizeof(chip), s->h, 28);
    snprintf(fmt, sizeof(fmt), "VGM %lx.%02lx%s", (unsigned long)(s->h->version >> 8),
             (unsigned long)(s->h->version & 0xFF), s->compressed ? ", gzip" : "");
    fmt_time(t1, s->samples);
    if (s->total)
        fmt_time(t2, s->total);
    else
        strcpy(t2, "endless");
    if (s->h->loop_offset && s->fading)
        strcpy(b, "fade");
    else if (s->h->loop_offset && s->loops)
        sprintf(b, "%lu/%lu", (unsigned long)s->loop_pass, (unsigned long)s->loops);
    else if (s->h->loop_offset)
        sprintf(b, "%lu", (unsigned long)s->loop_pass);
    else
        strcpy(b, "-");

    if (full) {
        char tr[16];
        if (src && cur >= 0)
            sprintf(tr, "%d/%d", cur + 1, src->n);
        else
            strcpy(tr, "-");
        label_value(2, y + 2, 28, "Game", tag(s, GD3_GAME_EN));
        label_value(2, y + 3, 28, "Author", tag(s, GD3_AUTHOR_EN));
        label_value(2, y + 4, 28, "System", tag(s, GD3_SYSTEM_EN));
        label_value(2, y + 5, 28, "Chip", chip);
        label_value(39, y + 2, 15, "Date", tag(s, GD3_DATE));
        label_value(39, y + 3, 15, "Ripper", tag(s, GD3_RIPPER));
        label_value(39, y + 4, 15, "Format", fmt);
        label_value(39, y + 5, 15, "Output", short_mapping(s->mapping));
        put_at(63, y + 2, A_LBL, "Track");  put_cut(69, y + 2, 9, A_VAL, tr);
        put_at(63, y + 3, A_LBL, "Time");   put_cut(69, y + 3, 9, A_VAL, t1);
        put_at(63, y + 4, A_LBL, "Total");  put_cut(69, y + 4, 9, A_VAL, s->total ? t2 : "-");
        put_at(63, y + 5, A_LBL, "Loop");   put_cut(69, y + 5, 9, A_VAL, b);
    } else {
        label_value(2, y + 2, 28, "Game", tag(s, GD3_GAME_EN));
        label_value(2, y + 3, 28, "Chip", chip);
        label_value(39, y + 2, 15, "Author", tag(s, GD3_AUTHOR_EN));
        label_value(39, y + 3, 15, "Output", short_mapping(s->mapping));
        put_at(63, y + 2, A_LBL, "Time");   put_cut(69, y + 2, 9, A_VAL, t1);
        put_at(63, y + 3, A_LBL, "Total");  put_cut(69, y + 3, 9, A_VAL, s->total ? t2 : "-");
        put_at(63, y + 4, A_LBL, "Loop");   put_cut(69, y + 4, 9, A_VAL, b);
    }
    i = y + h - 2;
    if (s->total)
        fill = (int)((uint64_t)(s->samples > s->total ? s->total : s->samples) * bar / s->total);
    scr_fill(2, i, fill, A_BARFULL, (char)0xDB);
    scr_fill(2 + fill, i, bar - fill, A_BAREMPTY, (char)0xB0);
    if (!s->total)
        scr_put(2, i, 9, A_VAL, " endless ");
    if (s->valid < s->size && s->size) {
        sprintf(b, "loading %lu%%", (unsigned long)((uint64_t)s->valid * 100 / s->size));
        if (full)
            scr_put(66, i, 12, A_TEXT, b);
    }
}

static void browser_row(int y, int k, int selected)
{
    char name[PATH_LEN + 4], type[8] = "", size[16] = "", mark[2] = " ";
    const dl_entry_t *e = &list.e[k];
    uint8_t a = A_TEXT;

    switch (e->kind) {
    case DL_PARENT: strcpy(name, ".."); strcpy(type, "<DIR>"); a = A_DIR; break;
    case DL_DIR:    snprintf(name, sizeof(name), "%s", e->name); strcpy(type, "<DIR>"); a = A_DIR; break;
    case DL_DRIVE:  snprintf(name, sizeof(name), "%s", e->name); strcpy(type, "<DRV>"); a = A_DIR; break;
    default: {
        const char *dot = strrchr(e->name, '.');
        char p[PATH_LEN];
        int i;
        snprintf(name, sizeof(name), "%s", e->name);
        for (i = 0; dot && dot[i + 1] && i < 3; i++)
            type[i] = (char)toupper((unsigned char)dot[i + 1]);
        type[i] = '\0';
        fmt_size(size, e->size);
        if (path_is_m3u(e->name)) {
            a = A_M3U;
        } else if (path_join(p, sizeof(p), cwd, e->name) == 0 && !strcmp(p, playing_path())) {
            mark[0] = 0x10;
            a = A_PLAY;
        }
    }
    }
    if (selected)
        a = focus == F_BROWSER ? A_SELF : A_SEL2;
    scr_put(2, y, 51, a, mark);
    if (selected && focus == F_BROWSER) {
        if (k != last_sel_key) {
            last_sel_key = k;
            sel_since = timer_ticks();
        }
        put_scroll(3, y, 33, a, name, sel_since);
    } else {
        put_cut(3, y, 33, a, name);
    }
    scr_put(37, y, 5, a, type);
    {
        char r[16];
        snprintf(r, sizeof(r), "%9s", size);
        scr_put(43, y, 9, a, r);
    }
}

static void playlist_row(int y, int k, int selected)
{
    const pl_item_t *e = &pl.it[k];
    char line[PATH_LEN + 16], mark[2] = " ";
    uint8_t a = A_TEXT;

    if (src == &pl && k == cur) {
        mark[0] = 0x10;
        a = A_PLAY;
    } else if (e->bad) {
        mark[0] = '!';
        a = A_DIM;
    }
    if (selected)
        a = focus == F_PLAYLIST ? A_SELF : A_SEL2;
    char nb[12];
    snprintf(line, sizeof(line), "%s %s", num_col(nb, k + 1, pl.n), item_name(e));
    scr_put(56, y, 1, a, mark);
    if (selected && focus == F_PLAYLIST) {
        if (100000 + k != last_sel_key) {
            last_sel_key = 100000 + k;
            sel_since = timer_ticks();
        }
        put_scroll(57, y, 21, a, line, sel_since);
    } else {
        put_cut(57, y, 21, a, line);
    }
}

static void draw_modes(int x, int y);

static void draw_browser(int y, int h)
{
    int rows = h - 6, i, nd = 0, nm = 0, np = 0, x;
    char d[PATH_LEN], n[32];

    frame(0, y, SCR_COLS, h, A_FRAME, NULL);
    path_display(d, sizeof(d), cwd);
    put_at(2, y + 1, A_LBL, "Directory");
    put_tail(12, y + 1, 41, A_VAL, d);
    x = put_at(56, y + 1, A_LBL, "Playlist ");
    sprintf(n, "%d", pl.n);
    x = put_at(x, y + 1, A_VAL, n);
    put_at(x, y + 1, A_LBL, pl.n == 1 ? " entry" : " entries");
    if (pl_dirty)
        put_at(76, y + 1, A_VAL, "*");
    frame(1, y + 2, 53, h - 4, focus == F_BROWSER ? A_FRAMEHI : A_FRAME, NULL);
    frame(55, y + 2, 24, h - 4, focus == F_PLAYLIST ? A_FRAMEHI : A_FRAME, NULL);

    if (bsel >= list.n)
        bsel = list.n ? list.n - 1 : 0;
    if (bsel < btop)
        btop = bsel;
    if (bsel >= btop + rows)
        btop = bsel - rows + 1;
    for (i = 0; i < rows; i++) {
        int k = btop + i;
        if (k < list.n)
            browser_row(y + 3 + i, k, k == bsel);
        else if (k == list.n && scan)
            scr_put(3, y + 3 + i, 30, A_DIM, "reading the folder...");
    }

    if (psel >= pl.n)
        psel = pl.n ? pl.n - 1 : 0;
    if (psel < ptop)
        ptop = psel;
    if (psel >= ptop + rows)
        ptop = psel - rows + 1;
    for (i = 0; i < rows; i++) {
        int k = ptop + i;
        if (k < pl.n)
            playlist_row(y + 3 + i, k, k == psel);
        else if (k == 0)
            scr_put(57, y + 3, 21, A_DIM, "empty: Ins adds");
    }

    for (i = 0; i < list.n; i++) {
        if (list.e[i].kind == DL_DIR)
            nd++;
        else if (list.e[i].kind == DL_FILE)
        {
            if (path_is_m3u(list.e[i].name))
                np++;
            else
                nm++;
        }
    }
    x = 3;
    sprintf(n, "%d", nd);  x = put_at(x, y + h - 2, A_VAL, n);
    x = put_at(x, y + h - 2, A_LBL, nd == 1 ? " folder   " : " folders   ");
    sprintf(n, "%d", nm);  x = put_at(x, y + h - 2, A_VAL, n);
    x = put_at(x, y + h - 2, A_LBL, nm == 1 ? " music file   " : " music files   ");
    sprintf(n, "%d", np);  x = put_at(x, y + h - 2, A_VAL, n);
    put_at(x, y + h - 2, A_LBL, np == 1 ? " playlist" : " playlists");
    draw_modes(55, y + h - 2);
}

static void draw_meters(int y, int h, const pl_status_t *s)
{
    int n = meter.n, bw, x0, hgt = h - 4, c, r, g;

    frame(0, y, SCR_COLS, h, A_FRAME, "Channels");
    (void)s;
    if (n <= 0 || hgt < 1)
        return;
    bw = 74 / n - 1;
    if (bw < 1)
        bw = 1;
    if (bw > 6)
        bw = 6;
    x0 = 1 + (78 - (n * (bw + 1) - 1)) / 2;
    for (c = 0; c < n; c++) {
        int x = x0 + c * (bw + 1), lvl = meter.bar[c].level * hgt * 2 / 255;
        for (r = 0; r < hgt; r++) {
            int yy = y + hgt - r;
            uint8_t a = r * 5 >= hgt * 4 ? A_RED : r * 20 >= hgt * 11 ? A_YELLOW : A_GREEN;
            if (lvl >= r * 2 + 2) {
                scr_fill(x, yy, bw, a, (char)0xDB);
            } else if (lvl == r * 2 + 1) {
                scr_fill(x, yy, bw, a, (char)0xDC);
            } else {
                scr_fill(x, yy, bw, A_TEXT, ' ');
                scr_fill(x + (bw - 1) / 2, yy, 1, A_DOT, (char)0xFA);
            }
        }
        scr_put(x + (bw - (int)strlen(meter.bar[c].lab) + 1) / 2, y + hgt + 1,
                (int)strlen(meter.bar[c].lab), A_LBL, meter.bar[c].lab);
    }
    for (g = 0; g < meter.ngroups; g++)
        put_at(x0 + meter.group[g].first * (bw + 1), y + hgt + 2, A_TEXT, meter.group[g].name);
}

static void draw_upnext(int y, int h)
{
    int i, k;
    frame(0, y, SCR_COLS, h, A_FRAME, "Up next");
    if (!src || cur < 0 || !order.n) {
        scr_put(2, y + 1, 76, A_DIM, "Nothing is playing.");
        return;
    }
    for (i = 0, k = order.pos; i < h - 2; i++, k++) {
        char line[PATH_LEN + 16];
        int idx;
        if (k >= order.n) {
            if (order.repeat != RPT_ALL || order.shuffle)
                break;
            k = 0;
            if (i >= order.n)
                break;
        }
        idx = order.perm[k];
        if (idx < 0 || idx >= src->n)
            continue;
        char nb[12];
        snprintf(line, sizeof(line), "%c %s  %s", i == 0 ? 0x10 : ' ', num_col(nb, idx + 1, src->n),
                 item_name(&src->it[idx]));
        put_cut(2, y + 1 + i, 76, i == 0 ? A_PLAY : A_TEXT, line);
    }
}

/* "[√] Shuffle  Repeat all" (23 columns). */
static void draw_modes(int x, int y)
{
    static const char *const rpt[] = { "off", "all", "one" };
    scr_fill(x - 1, y, 25, A_TEXT, ' ');    /* also on a frame line */
    put_at(x, y, A_VAL, opt.shuffle ? "[\xFB]" : "[ ]");
    put_at(x + 4, y, A_LBL, "Shuffle  Repeat");
    put_at(x + 20, y, A_VAL, rpt[opt.repeat % 3]);
}

/* A button: its key letter (at hot) in yellow, the rest white; lit = frame
 * in white (the view or list it stands for is active). */
static void button(int x, int y, int w, const char *label, int hot, int lit)
{
    int l = (int)strlen(label), tx = x + (w - l) / 2;
    char c[2] = { label[hot], 0 };
    frame(x, y, w, 3, lit ? A_FRAMEHI : A_FRAME, NULL);
    scr_put(tx, y + 1, l, A_LBL, label);
    scr_put(tx + hot, y + 1, 1, A_VAL, c);
}

static void draw_bottom(const layout_t *L)
{
    int y = L->msg_y;

    scr_fill(0, y, SCR_COLS, A_MSG, ' ');
    if (prompt == P_SAVE) {
        char b[PATH_LEN + 64];
        snprintf(b, sizeof(b), " Save playlist as: %s%s", pbuf,
                 pfresh ? "   (Enter saves, Esc cancels)" : "_");
        put_tail(0, y, SCR_COLS, A_MSGHI, b);
    } else if (prompt == P_OVERWRITE) {
        char d[PATH_LEN], b[PATH_LEN + 32];
        path_display(d, sizeof(d), pending_save);
        snprintf(b, sizeof(b), " %s exists. Overwrite? (Y/N)", d);
        put_tail(0, y, SCR_COLS, A_MSGERR, b);
    } else if (prompt == P_CLEAR) {
        scr_put(0, y, SCR_COLS, A_MSGERR, " Clear the playlist? (Y/N)");
    } else if (opt.stats && !msg[0]) {
        timer_stats_t ts;
        char b[SCR_COLS + 1];
        uint64_t sum, clk;
        timer_get_stats(&ts);
        sum = ((uint64_t)ts.dur_sum_hi << 32) | ts.dur_sum_lo;
        clk = (uint64_t)ts.ticks * ts.divisor;
        snprintf(b, sizeof(b), " latency max %lu us  ISR max %lu us  load %lu.%02lu %%  peak %lu.%02lu %%  lost %lu%s",
                 (unsigned long)(tb_pit_to_ns(ts.lat_max) / 1000),
                 (unsigned long)(tb_pit_to_ns(ts.dur_max) / 1000),
                 (unsigned long)(clk ? sum * 100 / clk : 0),
                 (unsigned long)(clk ? (sum * 10000 / clk) % 100 : 0),
                 (unsigned long)(ts.win_clk ? (uint64_t)ts.win_max * 100 / ts.win_clk : 0),
                 (unsigned long)(ts.win_clk ? ((uint64_t)ts.win_max * 10000 / ts.win_clk) % 100 : 0),
                 (unsigned long)ts.lost, ts.ch2 ? "" : " (ch0)");
        scr_put(0, y, SCR_COLS, A_MSGDIM, b);
    } else if (msg[0]) {
        char b[SCR_COLS + 2];
        snprintf(b, sizeof(b), " %s", msg);
        scr_put(0, y, SCR_COLS, msg_err ? A_MSGERR : A_MSG, b);
    }
    button(1, y + 1, 18, "Help", 0, view == V_HELP);
    button(21, y + 1, 18, "Toggle player", 0, view == V_PLAYER);
    button(41, y + 1, 18, "Playlist", 4, view == V_BROWSER && focus == F_PLAYLIST);
    button(61, y + 1, 18, "Quit", 0, 0);
}

static void draw_help(int y, int h)
{
    static const char *const left[] = {
        "\x01" "File list",
        "Enter       open a folder or drive;",
        "            play a file and its folder;",
        "            load a playlist",
        "Ins or +    add to the playlist",
        "Backspace   parent folder",
        "",
        "\x01" "Playlist",
        "Enter       play from this entry",
        "Del or -    remove the entry",
        "Ctrl+\x18\x19     move the entry ([ and ])",
        "F8          clear the playlist",
        "F2          save the playlist",
        NULL };
    static const char *const right[] = {
        "\x01" "Playing",
        "Space       pause / continue",
        "\x1B \x1A         10 seconds back / forward",
        "N / P       next / previous track",
        "S           stop",
        "F           shuffle on / off",
        "R           repeat off / all / one",
        "",
        "\x01" "Screen",
        "T           player view / browser",
        "L or Tab    file list / playlist",
        "\x18\x19 PgUp PgDn Home End  move",
        "H or F1     this help",
        "Q or Esc    quit",
        NULL };
    int i;

    frame(0, y, SCR_COLS, h, A_FRAME, "Help");
    for (i = 0; left[i] && i < h - 4; i++)
        if (left[i][0] == 1)
            put_at(3, y + 2 + i, A_VAL, left[i] + 1);
        else
            put_at(3, y + 2 + i, A_LBL, left[i]);
    for (i = 0; right[i] && i < h - 4; i++)
        if (right[i][0] == 1)
            put_at(42, y + 2 + i, A_VAL, right[i] + 1);
        else
            put_at(42, y + 2 + i, A_LBL, right[i]);
    if (h >= 20)
        put_at(3, y + h - 2, A_TEXT, "Any key closes this help; Q quits.");
}

static void update_meters(const pl_status_t *s)
{
    const opl_t *o = player_opl();
    uint32_t now = timer_ticks(), dt = tb_pit_to_ms((uint64_t)(now - meter_tick) * opt.divisor);
    int banks = 1, chips = 1;

    if (dt < 1)
        return;
    meter_tick = now;
    if (o->opl3 && s->h && (s->h->chip == VGM_CHIP_YMF262 || (s->h->flags & VGM_F_DUAL_OPL)))
        banks = 2;
    if (s->h && (s->h->flags & VGM_F_DUAL_OPL) && s->h->chip != VGM_CHIP_YMF262)
        chips = 2;
    oplmeter_update(&meter, (const uint8_t (*)[256])o->shadow, (const uint8_t (*)[9])o->kon, o->kon_rhy,
                    banks, chips, s->state == PL_PLAYING ? o->att : 63u, dt);
}

static void draw(void)
{
    pl_status_t s;
    layout_t L;
    int y;

    trace_step(TRACE_DRAW, ' ');

    player_status(&s);
    get_layout(&L);
    update_meters(&s);
    for (y = 0; y < scr_rows(); y++)
        scr_fill(0, y, SCR_COLS, A_GAP, ' ');
    draw_header(&L);
    if (view == V_PLAYER) {
        draw_now(L.pv_np_y, L.pv_np_h, &s);
        draw_meters(L.me_y, L.me_h, &s);
        if (L.up_h) {
            draw_upnext(L.up_y, L.up_h);
            draw_modes(55, L.up_y);
        } else {
            draw_modes(55, L.me_y);
        }
    } else if (view == V_HELP) {
        if (L.big) {
            draw_now(L.np_y, L.np_h, &s);
            draw_help(L.br_y, L.br_h);
        } else {
            draw_help(1, L.msg_y - 1);  /* 25 rows: the whole screen */
        }
    } else {
        draw_now(L.np_y, L.np_h, &s);
        draw_browser(L.br_y, L.br_h);
    }
    draw_bottom(&L);
    scr_flush();
}

/* ---- input ------------------------------------------------------------------------ */

static int is_enter(int k)
{
    return k == K_Return || k == 0x00A || k == 0x11C || k == 0x1E0;
}

static void browser_enter(void)
{
    char p[PATH_LEN], base[PATH_LEN];
    dl_entry_t *e;
    int i, start = -1;

    if (!list.n)
        return;
    if (scan) {
        say(0, "Still reading the folder, a moment...", NULL, NULL);
        return;
    }
    e = &list.e[bsel];
    switch (e->kind) {
    case DL_PARENT:
        strcpy(base, path_basename(cwd));
        strcpy(p, cwd);
        path_parent(p);
        open_dir(p, base);
        break;
    case DL_DIR:
        if (path_join(p, sizeof(p), cwd, e->name) == 0)
            open_dir(p, NULL);
        break;
    case DL_DRIVE:
        snprintf(p, sizeof(p), "%c:/", e->name[0]);
        open_dir(p, NULL);
        break;
    default:
        if (path_join(p, sizeof(p), cwd, e->name) != 0)
            return;
        if (path_is_m3u(e->name)) {
            pl_load(p, 1);
            return;
        }
        /* Play the folder's music files, starting with this one. */
        if (src == &folder)
            stop_all();
        plist_clear(&folder);
        for (i = 0; i < list.n; i++) {
            char q[PATH_LEN];
            if (list.e[i].kind != DL_FILE || !path_is_vgm(list.e[i].name) ||
                path_join(q, sizeof(q), cwd, list.e[i].name) != 0)
                continue;
            if (i == bsel)
                start = folder.n;
            plist_add(&folder, q, NULL, -1);
        }
        if (start >= 0)
            start_source(&folder, start);
        break;
    }
}

static void browser_add(void)
{
    char p[PATH_LEN], d[PATH_LEN];
    dl_entry_t *e;
    int n;

    if (!list.n || scan)
        return;
    e = &list.e[bsel];
    if (e->kind == DL_PARENT || e->kind == DL_DRIVE || path_join(p, sizeof(p), cwd, e->name) != 0)
        return;
    path_display(d, sizeof(d), e->name);
    if (e->kind == DL_DIR) {
        n = add_folder(&pl, p);
        if (n < 0)
            say(1, "Cannot read %s", d, NULL);
        else
            sayn(0, "Added %ld files from %s.", n, d);
        if (n > 0)
            playlist_edited();
    } else if (path_is_m3u(e->name)) {
        pl_load(p, 0);
        focus = F_BROWSER;
    } else if (plist_add(&pl, p, NULL, -1) >= 0) {
        say(0, "Added %s.", d, NULL);
        playlist_edited();
    }
    if (bsel + 1 < list.n)
        bsel++;
}

/* Returns 1 to quit. */
static int handle_key(int k)
{
    int rows = list_rows();
    int *sel = focus == F_BROWSER ? &bsel : &psel;
    int n = focus == F_BROWSER ? list.n : pl.n;

    if (prompt)
        return prompt_key(k), 0;
    if (view == V_HELP) {               /* any key but Q closes the help */
        if (k == 'q' || k == 'Q' || k == 3)
            return 1;
        view = help_from;
        return 0;
    }
    switch (k) {
    case 'h': case 'H': case K_F1:
        help_from = view;
        view = V_HELP;
        return 0;
    case 't': case 'T': case 'v': case 'V':
        view = view == V_PLAYER ? V_BROWSER : V_PLAYER;
        return 0;
    case 'l': case 'L':
        if (view == V_PLAYER) {
            view = V_BROWSER;
            focus = F_PLAYLIST;
        } else {
            focus ^= 1;
        }
        return 0;
    case 'q': case 'Q':
        return 1;
    }
    if (view == V_PLAYER) {             /* the lists are hidden: their keys wait */
        switch (k) {
        case K_Up: case K_Down: case K_PageUp: case K_PageDown: case K_Home: case K_End:
        case K_Tab: case K_BackTab: case K_BackSpace: case K_Insert: case '+': case K_Delete:
        case '-': case K_Control_Up: case K_Control_Down: case '[': case ']': case K_F2: case K_F8:
            say(0, "T shows the browser and the playlist.", NULL, NULL);
            return 0;
        default:
            if (is_enter(k)) {
                say(0, "T shows the browser and the playlist.", NULL, NULL);
                return 0;
            }
        }
    }
    if (is_enter(k)) {
        if (focus == F_BROWSER)
            browser_enter();
        else if (pl.n)
            start_source(&pl, psel);
        return 0;
    }
    switch (k) {
    case K_Escape:
    case 3:             return 1;   /* Ctrl-C read as a key */
    case K_Tab:
    case K_BackTab:     focus ^= 1; break;
    case K_Up:          if (*sel > 0) (*sel)--; break;
    case K_Down:        if (*sel + 1 < n) (*sel)++; break;
    case K_PageUp:      *sel = *sel > rows ? *sel - rows : 0; break;
    case K_PageDown:    *sel = *sel + rows < n ? *sel + rows : (n ? n - 1 : 0); break;
    case K_Home:        *sel = 0; break;
    case K_End:         *sel = n ? n - 1 : 0; break;
    case K_BackSpace:
        if (focus == F_BROWSER && !path_is_root(cwd) && !scan) {
            char p[PATH_LEN], base[PATH_LEN];
            strcpy(base, path_basename(cwd));
            strcpy(p, cwd);
            path_parent(p);
            open_dir(p, base);
        }
        break;
    case K_Insert: case '+':
        if (focus == F_BROWSER)
            browser_add();
        break;
    case K_Delete: case '-':
        if (focus == F_PLAYLIST)
            pl_remove(psel);
        break;
    case K_Control_Up: case '[':
        if (focus == F_PLAYLIST)
            pl_move(-1);
        break;
    case K_Control_Down: case ']':
        if (focus == F_PLAYLIST)
            pl_move(1);
        break;
    case K_F2:
        prompt_save();
        break;
    case K_F8:
        if (pl.n)
            prompt = P_CLEAR;
        break;
    case K_Space:       player_pause_toggle(); break;
    case K_Left:        player_seek_rel(-10); break;
    case K_Right:       player_seek_rel(10); break;
    case 'n': case 'N': fails = 0; advance(1); break;
    case 'p': case 'P': fails = 0; go_back(); break;
    case 's': case 'S': stop_all(); break;
    case 'f': case 'F':
        opt.shuffle = !opt.shuffle;
        if (src && cur >= 0) {
            repeat_t r = order.repeat;
            plorder_build(&order, src->n, opt.shuffle, cur);
            order.repeat = r;
        }
        say(0, opt.shuffle ? "Shuffle on." : "Shuffle off.", NULL, NULL);
        break;
    case 'r': case 'R': {
        static const char *const names[] = { "Repeat off.", "Repeat all.", "Repeat one." };
        opt.repeat = (opt.repeat + 1) % 3;
        order.repeat = (repeat_t)opt.repeat;
        say(0, names[opt.repeat], NULL, NULL);
        break;
    }
    default: {
        char b[8];
        snprintf(b, sizeof(b), "%03Xh", (unsigned)k & 0xFFF);
        say(0, "Key code %s has no function here.", b, NULL);
        break;
    }
    }
    return 0;
}

/* ---- main loop ------------------------------------------------------------------ */

int ui_run(const char *start_dir)
{
    char init_msg[120], d[PATH_LEN];
    uint32_t last_draw = 0;
    int quit = 0;

    if (player_init(init_msg, sizeof(init_msg)) != 0) {
        printf("VGMPlay-NG " VGM_VERSION ": %s\n", init_msg);
        return 1;
    }
    scr_init((int)opt.rows);
    atexit(scr_shutdown);               /* runs before player_shutdown (LIFO) */
    dirlist_init(&list);
    plist_init(&pl);
    plist_init(&folder);
    plorder_init(&order, timer_ticks() * 2654435761u + 1);
    if (!start_dir) {
        if (!getcwd(d, sizeof(d)))
            strcpy(d, "c:/");
        start_dir = d;
    }
    open_dir(start_dir, NULL);
    oplmeter_init(&meter);
    memcpy(meter.seen_ch, player_opl()->kon, sizeof(meter.seen_ch));
    memcpy(meter.seen_rhy, player_opl()->kon_rhy, sizeof(meter.seen_rhy));
    meter_tick = timer_ticks();
    say(0, "Enter plays a file (and its folder) or a playlist entry. H shows all keys.", NULL, NULL);
    draw();

    while (!quit) {
        static unsigned loops;
        int ev, dirty = 0;
        uint32_t now = timer_ticks();

        trace_spin(79, ++loops);
        trace_step(TRACE_KEY, ' ');
        while (kbhit() && !quit) {
            int k = getkey();
            trace_step(TRACE_CMD, k >= 0x20 && k < 0x7F ? (char)k : '#');
            quit = handle_key(k);
            dirty = 1;
            trace_step(TRACE_KEY, ' ');
        }
        if (player_break_requested())
            quit = 1;                   /* Ctrl-Break / Ctrl-C: as Esc */
        trace_step(TRACE_POLL, ' ');
        ev = player_poll();
        if (ev & PL_EV_ERROR) {
            pl_status_t s;
            player_status(&s);
            say(1, "%s: %s", path_basename(s.path), s.err);
            snprintf(last_err, sizeof(last_err), "Could not play %s: %s", path_basename(s.path), s.err);
            nfailed++;
            if (src && cur >= 0 && cur < src->n)
                src->it[cur].bad = 1;
            dirty = 1;
            if (++fails >= MAX_FAILS) {
                say(1, "Stopped after 10 failures in a row.", NULL, NULL);
                player_stop();
                cur = -1;
            } else {
                advance(0);
            }
        } else if (ev & PL_EV_END) {
            fails = 0;
            advance(0);
            dirty = 1;
        } else if (ev) {
            if (ev & PL_EV_START)
                fails = 0;
            dirty = 1;
        }
        if (ev & (PL_EV_START | PL_EV_TAGS))
            track_since = timer_ticks();
        if ((ev & PL_EV_START) && src && cur >= 0 && cur < src->n && src->it[cur].secs < 0) {
            pl_status_t s;                      /* length for #EXTINF: one pass, from the header */
            player_status(&s);
            if (s.h)
                src->it[cur].secs = (int32_t)(s.h->total_samples / TB_VGM_RATE);
        }
        trace_step(TRACE_SCAN, ' ');
        if (scan_step())
            dirty = 1;
        if (dirty || tb_pit_to_ms((uint64_t)(now - last_draw) * opt.divisor) >= 40) {
            draw();
            last_draw = now;
        }
        trace_step(TRACE_IDLE, ' ');
    }

    if (opt.scrdump) {
        draw();
        scr_dump(opt.scrdump);
    }
    player_stop();
    scan_close();
    scr_shutdown();
    player_shutdown();
    if (pl_dirty && pl.n)
        printf("Note: the playlist was not saved.\n");
    dirlist_clear(&list);
    plist_clear(&pl);
    plist_clear(&folder);
    plorder_free(&order);
    if (opt.stats) {
        uint32_t music, tm;
        long rtc;
        player_session(&music, &tm, &rtc);
        printf("Session: music %lu.%03lu s, timer %lu.%03lu s",
               (unsigned long)(music / 1000), (unsigned long)(music % 1000),
               (unsigned long)(tm / 1000), (unsigned long)(tm % 1000));
        if (rtc >= 0)
            printf(", RTC %ld s (+-1)", rtc);
        printf("\n");
    }
    return 0;
}
