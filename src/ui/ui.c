/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * ui.c - text-mode user interface (Phase 5: browser, playlist, now playing).
 *
 *   row 0          title: output device, long-filename status
 *   row 1          pane headers
 *   rows 2..n-7    left: directory browser     right: playlist
 *   row n-6        "Now playing" separator
 *   rows n-5..n-4  tag, format and output of the playing track
 *   row n-3        progress
 *   row n-2        messages, or a prompt
 *   row n-1        keys of the focused pane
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
#include <unistd.h>
#include <pc.h>
#include <keys.h>
#include <dpmi.h>
#include <sys/stat.h>
#include "app/options.h"
#include "app/player.h"
#include "app/version.h"
#include "core/timebase.h"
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
#define A_BAR       0x70        /* black on grey: title and key line */
#define A_TEXT      0x17        /* grey on blue */
#define A_DIR       0x1F        /* white on blue */
#define A_LABEL     0x13        /* cyan on blue */
#define A_VALUE     0x1F
#define A_SEL       0x3F        /* white on cyan: selection in the focused pane */
#define A_SEL2      0x1B        /* light cyan on blue: selection in the other pane */
#define A_HEAD      0x30        /* black on cyan: header of the focused pane */
#define A_PLAY      0x1E        /* yellow on blue: the playing entry */
#define A_ERR       0x1C        /* light red on blue */
#define A_DIM       0x18        /* dark grey on blue */

enum { F_BROWSER = 0, F_PLAYLIST = 1 };
enum { P_NONE = 0, P_SAVE, P_OVERWRITE, P_CLEAR };

/* ---- state ---------------------------------------------------------------------- */

static int        focus;

static char       cwd[PATH_LEN];         /* browser directory */
static dirlist_t  list;
static int        bsel, btop;
static DIR       *scan;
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
    r.x.ax = 0x4409;
    r.h.bl = (unsigned char)(letter - 'A' + 1);
    __dpmi_int(0x21, &r);
    return !(r.x.flags & 1);
}

static void update_lfn(void)
{
    lfn_info_t li;
    char d = cwd[0] && cwd[1] == ':' ? (char)(cwd[0] & ~0x20) : 0;
    lfn_query(d, &li);
    if (li.available && li.libc_lfn)
        snprintf(lfn_desc, sizeof(lfn_desc), "LFN %c: on (%s)", d ? d : '?', li.fs_name);
    else
        snprintf(lfn_desc, sizeof(lfn_desc), "LFN %c: off (8.3)", d ? d : '?');
}

/* ---- directory scanning ------------------------------------------------------- */

static void scan_close(void)
{
    if (scan) {
        closedir(scan);
        scan = NULL;
    }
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
    __opendir_flags |= __OPENDIR_NO_HIDDEN;
    scan = opendir(cwd);
    if (!scan) {
        char d[PATH_LEN];
        path_display(d, sizeof(d), cwd);
        say(1, "Cannot open %s: %s", d, strerror(errno));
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
    dirlist_sort(&list);
    bsel = 0;
    if (select_after[0])
        for (i = 0; i < list.n; i++)
            if (!strcmp(list.e[i].name, select_after)) {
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
        struct dirent *de = readdir(scan);
        if (!de) {
            scan_finish();
            return 1;
        }
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
            continue;
        if (de->d_type == DT_DIR)
            dirlist_add(&list, de->d_name, DL_DIR);
        else if (listed_file(de->d_name))
            dirlist_add(&list, de->d_name, DL_FILE);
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

static int list_rows(void)
{
    return scr_rows() - 8;
}

static void fmt_time(char *buf, uint32_t samples)
{
    uint32_t s = samples / TB_VGM_RATE;
    sprintf(buf, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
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

/* One list row: marker column plus text; the selected row of the focused pane scrolls. */
static void list_row(int x, int y, int w, uint8_t attr, char mark, const char *text, int selected, int key)
{
    char m[2] = { mark, 0 };
    if (selected && focus == (x == 0 ? F_BROWSER : F_PLAYLIST)) {
        if (key != last_sel_key) {
            last_sel_key = key;
            sel_since = timer_ticks();
        }
        scr_put(x, y, 1, A_SEL, m);
        put_scroll(x + 1, y, w - 1, A_SEL, text, sel_since);
    } else {
        uint8_t a = selected ? A_SEL2 : attr;
        scr_put(x, y, 1, a, m);
        put_cut(x + 1, y, w - 1, a, text);
    }
}

static const char *playing_path(void)
{
    return (src && cur >= 0 && cur < src->n) ? src->it[cur].path : "";
}

static void draw_title(void)
{
    char t[SCR_COLS + 1];
    int r = (int)strlen(lfn_desc);
    snprintf(t, sizeof(t), " VGMPlay-NG %s  %s", VGM_VERSION, player_output_short());
    scr_put(0, 0, SCR_COLS - r - 2, A_BAR, t);
    scr_put(SCR_COLS - r - 2, 0, 2, A_BAR, "");
    scr_put(SCR_COLS - r, 0, r, A_BAR, lfn_desc);
}

static void draw_browser(void)
{
    int rows = list_rows(), i;
    char d[PATH_LEN];

    path_display(d, sizeof(d), cwd);
    put_tail(0, 1, LW, focus == F_BROWSER ? A_HEAD : A_LABEL, d);
    if (bsel >= list.n)
        bsel = list.n ? list.n - 1 : 0;
    if (bsel < btop)
        btop = bsel;
    if (bsel >= btop + rows)
        btop = bsel - rows + 1;
    for (i = 0; i < rows; i++) {
        int k = btop + i;
        char line[PATH_LEN + 8], mark = ' ';
        uint8_t a = A_TEXT;
        if (k >= list.n) {
            scr_put(0, 2 + i, LW, A_TEXT, (k == list.n && scan) ? "  scanning..." : "");
            continue;
        }
        switch (list.e[k].kind) {
        case DL_PARENT: snprintf(line, sizeof(line), "..\\");                   a = A_DIR; break;
        case DL_DIR:    snprintf(line, sizeof(line), "%s\\", list.e[k].name);   a = A_DIR; break;
        case DL_DRIVE:  snprintf(line, sizeof(line), "[%s]", list.e[k].name);  a = A_DIM; break;
        default: {
            char p[PATH_LEN];
            snprintf(line, sizeof(line), "%s", list.e[k].name);
            if (path_is_m3u(list.e[k].name)) {
                a = A_LABEL;
            } else if (path_join(p, sizeof(p), cwd, list.e[k].name) == 0 && !strcmp(p, playing_path())) {
                mark = 0x0E;
                a = A_PLAY;
            }
        }
        }
        list_row(0, 2 + i, LW, a, mark, line, k == bsel, k);
    }
    for (i = 1; i < scr_rows() - 6; i++)
        scr_put(LW, i, 1, A_TEXT, "\xB3");
}

static void draw_playlist(void)
{
    int rows = list_rows(), i;
    char h[SCR_COLS + 1];
    static const char *const rpt[] = { "", "  repeat all", "  repeat one" };

    snprintf(h, sizeof(h), "Playlist: %d%s%s%s", pl.n, opt.shuffle ? "  shuffle" : "",
             rpt[opt.repeat % 3], pl_dirty ? "  *" : "");
    scr_put(RX, 1, RW, focus == F_PLAYLIST ? A_HEAD : A_LABEL, h);
    if (psel >= pl.n)
        psel = pl.n ? pl.n - 1 : 0;
    if (psel < ptop)
        ptop = psel;
    if (psel >= ptop + rows)
        ptop = psel - rows + 1;
    for (i = 0; i < rows; i++) {
        int k = ptop + i;
        const pl_item_t *e;
        char line[PATH_LEN + 16], mark = ' ';
        uint8_t a = A_TEXT;
        if (k >= pl.n) {
            scr_put(RX, 2 + i, RW, A_TEXT,
                    (k == 0 && pl.n == 0) ? " (empty: Ins adds from the browser)" : "");
            continue;
        }
        e = &pl.it[k];
        snprintf(line, sizeof(line), "%3d %s", k + 1, e->title ? e->title : path_basename(e->path));
        if (src == &pl && k == cur) {
            mark = 0x0E;
            a = A_PLAY;
        } else if (e->bad) {
            mark = '!';
            a = A_DIM;
        }
        list_row(RX, 2 + i, RW, a, mark, line, k == psel, 100000 + k);
    }
}

static void draw_now(const pl_status_t *s)
{
    int y = scr_rows() - 6;
    char b[400], t[16];
    const char *title, *game;

    scr_fill(0, y, SCR_COLS, A_DIM, (char)0xC4);
    scr_put(2, y, 13, A_LABEL, " Now playing ");
    if (s->state == PL_IDLE || !s->h) {
        scr_put(0, y + 1, SCR_COLS, A_TEXT, s->state == PL_LOADING ? "  loading..." :
                "  Enter plays a file (and its folder) or a playlist entry.");
        scr_put(0, y + 2, SCR_COLS, A_TEXT, "");
        return;
    }
    title = (s->tags && s->gd3->present) ? gd3_get(s->gd3, GD3_TRACK_EN) : "";
    game  = (s->tags && s->gd3->present) ? gd3_get(s->gd3, GD3_GAME_EN) : "";
    if (!title[0])
        title = path_basename(s->path);
    snprintf(b, sizeof(b), "%s%s%s", title, game[0] ? "  -  " : "", game);
    scr_put(0, y + 1, 2, A_VALUE, "");
    put_scroll(2, y + 1, SCR_COLS - 2, A_VALUE, b, track_since);

    fmt_time(t, s->h->loop_samples);
    snprintf(b, sizeof(b), "%s%s%s%s%s%s, %s, %s, ",
             (s->tags && s->gd3->present && gd3_get(s->gd3, GD3_AUTHOR_EN)[0]) ? gd3_get(s->gd3, GD3_AUTHOR_EN) : "",
             (s->tags && s->gd3->present && gd3_get(s->gd3, GD3_AUTHOR_EN)[0]) ? " | " : "",
             (s->tags && s->gd3->present && gd3_get(s->gd3, GD3_SYSTEM_EN)[0]) ? gd3_get(s->gd3, GD3_SYSTEM_EN) : "",
             (s->tags && s->gd3->present && gd3_get(s->gd3, GD3_SYSTEM_EN)[0]) ? " | " : "",
             (s->h->flags & VGM_F_DUAL_OPL) ? "2x " : "", vgm_chip_name(s->h->chip),
             s->compressed ? "VGZ" : "VGM", s->mapping);
    if (s->h->loop_offset && s->loops)
        snprintf(b + strlen(b), sizeof(b) - strlen(b), "loop %s x %lu", t, (unsigned long)s->loops);
    else if (s->h->loop_offset)
        snprintf(b + strlen(b), sizeof(b) - strlen(b), "loop %s endless", t);
    else
        snprintf(b + strlen(b), sizeof(b) - strlen(b), "no loop");
    if ((s->h->flags & VGM_F_DUAL_OPL) && s->h->chip == VGM_CHIP_YMF262)
        snprintf(b + strlen(b), sizeof(b) - strlen(b), ", 2nd YMF262 not played");
    if (s->h->flags & VGM_F_Y8950_ADPCM)
        snprintf(b + strlen(b), sizeof(b) - strlen(b), ", ADPCM not played");
    scr_put(0, y + 2, 2, A_TEXT, "");
    put_scroll(2, y + 2, SCR_COLS - 2, A_TEXT, b, track_since);
}

static void draw_progress(const pl_status_t *s)
{
    char t1[16], t2[16], line[SCR_COLS + 1], bar[24];
    const char *st;
    int y = scr_rows() - 3, i, fill = 0;

    switch (s->state) {
    case PL_LOADING: st = "loading"; break;
    case PL_PLAYING: st = s->paused ? "paused" : s->fading ? "fading out" : "playing"; break;
    case PL_ENDED:   st = "ended"; break;
    case PL_FAILED:  st = "error"; break;
    default:         st = "stopped"; break;
    }
    if (!s->h) {
        snprintf(line, sizeof(line), "  %s", st);
        scr_put(0, y, SCR_COLS, A_VALUE, line);
        return;
    }
    fmt_time(t1, s->samples);
    fmt_time(t2, s->total);
    if (s->total)
        fill = (int)((uint64_t)s->samples * 20 / s->total);
    for (i = 0; i < 20; i++)
        bar[i] = (char)(i < fill ? 0xDB : 0xB0);
    bar[20] = '\0';
    if (s->total)
        snprintf(line, sizeof(line), "  %s / %s  %s  ", t1, t2, bar);
    else
        snprintf(line, sizeof(line), "  %s  (endless)  ", t1);
    if (s->h->loop_offset && !s->fading && s->loops)
        snprintf(line + strlen(line), sizeof(line) - strlen(line), "loop %lu/%lu  ",
                 (unsigned long)s->loop_pass, (unsigned long)s->loops);
    else if (s->h->loop_offset && !s->fading)
        snprintf(line + strlen(line), sizeof(line) - strlen(line), "loop %lu  ",
                 (unsigned long)s->loop_pass);
    snprintf(line + strlen(line), sizeof(line) - strlen(line), "%s", st);
    if (s->valid < s->size && s->size)
        snprintf(line + strlen(line), sizeof(line) - strlen(line), "  (loading %lu%%)",
                 (unsigned long)((uint64_t)s->valid * 100 / s->size));
    scr_put(0, y, SCR_COLS, A_VALUE, line);
}

static void draw_bottom(void)
{
    int y = scr_rows() - 2;
    if (prompt == P_SAVE) {
        char b[PATH_LEN + 64];
        snprintf(b, sizeof(b), "Save playlist as: %s%s", pbuf, pfresh ? "   (type a new name or edit)" : "_");
        put_tail(0, y, SCR_COLS, A_VALUE, b);
    } else if (prompt == P_OVERWRITE) {
        char d[PATH_LEN], b[PATH_LEN + 32];
        path_display(d, sizeof(d), pending_save);
        snprintf(b, sizeof(b), "%s exists. Overwrite? (Y/N)", d);
        put_tail(0, y, SCR_COLS, A_ERR, b);
    } else if (prompt == P_CLEAR) {
        scr_put(0, y, SCR_COLS, A_ERR, "Clear the playlist? (Y/N)");
    } else if (opt.stats && !msg[0]) {
        timer_stats_t ts;
        char b[SCR_COLS + 1];
        uint64_t sum, clk;
        timer_get_stats(&ts);
        sum = ((uint64_t)ts.dur_sum_hi << 32) | ts.dur_sum_lo;
        clk = (uint64_t)ts.ticks * ts.divisor;
        snprintf(b, sizeof(b), "  latency max %lu us, ISR max %lu us, load %lu.%02lu %%, peak %lu.%02lu %%, lost %lu%s",
                 (unsigned long)(tb_pit_to_ns(ts.lat_max) / 1000),
                 (unsigned long)(tb_pit_to_ns(ts.dur_max) / 1000),
                 (unsigned long)(clk ? sum * 100 / clk : 0),
                 (unsigned long)(clk ? (sum * 10000 / clk) % 100 : 0),
                 (unsigned long)(ts.win_clk ? (uint64_t)ts.win_max * 100 / ts.win_clk : 0),
                 (unsigned long)(ts.win_clk ? ((uint64_t)ts.win_max * 10000 / ts.win_clk) % 100 : 0),
                 (unsigned long)ts.lost, ts.ch2 ? "" : " (ch0)");
        scr_put(0, y, SCR_COLS, A_DIM, b);
    } else {
        scr_put(0, y, SCR_COLS, msg_err ? A_ERR : A_TEXT, msg);
    }
    if (prompt)
        scr_put(0, y + 1, SCR_COLS, A_BAR, prompt == P_SAVE ? " Enter save  Esc cancel" : " Y yes  N no");
    else if (focus == F_BROWSER)
        scr_put(0, y + 1, SCR_COLS, A_BAR,
                " Enter play/open  Ins add  Tab list  Spc pause \x1B\x1A seek N/P F shuf R rpt F2 save");
    else
        scr_put(0, y + 1, SCR_COLS, A_BAR,
                " Enter play  Del remove  Ctrl\x18\x19 move  F8 clear  Tab files  F/R shuf/rpt  F2 save");
}

static void draw(void)
{
    pl_status_t s;
    player_status(&s);
    draw_title();
    draw_browser();
    draw_playlist();
    draw_now(&s);
    draw_progress(&s);
    draw_bottom();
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
    scr_init();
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
    draw();

    while (!quit) {
        int ev, dirty = 0;
        uint32_t now = timer_ticks();

        while (kbhit() && !quit) {
            quit = handle_key(getkey());
            dirty = 1;
        }
        if (player_break_requested())
            quit = 1;                   /* Ctrl-Break / Ctrl-C: as Esc */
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
        if (scan_step())
            dirty = 1;
        if (dirty || now - last_draw >= opt.divisor / 20) {
            draw();
            last_draw = now;
        }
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
