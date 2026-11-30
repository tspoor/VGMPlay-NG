/*
 * ui.c - text-mode user interface (Phase 4).
 *
 *   row 0         title: output device, long-filename status
 *   rows 1..n-4   left: directory browser   right: now playing (GD3, format)
 *   row n-3       progress
 *   row n-2       messages
 *   row n-1       keys
 *
 * The main loop never blocks for long: each pass polls the keyboard, does one
 * bounded player step (loading/preloading), reads at most SCAN_BATCH
 * directory entries, and redraws at most 20 times per second, writing only
 * rows that changed. Audio runs in the timer ISR and never waits for any of
 * this.
 *
 * Starting a file makes the music files of its directory the play queue, so
 * playback continues through the directory while browsing elsewhere.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
#include "sys/lfn.h"
#include "sys/timer.h"
#include "ui/screen.h"
#include "ui/ui.h"

#define SCAN_BATCH  32
#define LEFT_W      46
#define RIGHT_X     47
#define RIGHT_W     (SCR_COLS - RIGHT_X)
#define MAX_FAILS   10

/* Colours: background in the high nibble. */
#define A_BAR       0x70        /* black on grey: title and key line */
#define A_TEXT      0x17        /* grey on blue */
#define A_DIR       0x1F        /* white on blue */
#define A_LABEL     0x13        /* cyan on blue */
#define A_VALUE     0x1F
#define A_SEL       0x3F        /* white on cyan */
#define A_PLAY      0x1E        /* yellow on blue: the playing file */
#define A_ERR       0x1C        /* light red on blue */
#define A_DIM       0x18        /* dark grey on blue */

/* ---- browser state ---------------------------------------------------------- */

static char      cwd[PATH_LEN];
static dirlist_t list;
static int       sel, top;
static int       last_sel = -1;
static uint32_t  sel_since, track_since;    /* timer_ticks() when the marquees restart */
static DIR      *scan;
static char      select_after[PATH_LEN];  /* entry to select when the scan ends */
static char      lfn_desc[48];

/* ---- play queue ------------------------------------------------------------- */

static char    **queue;
static int       qn, qi = -1, fails, nfailed;
static char      last_err[400];   /* last file that could not be played */
static char      playing[PATH_LEN];

/* ---- messages --------------------------------------------------------------- */

static char      msg[SCR_COLS + 1];
static int       msg_err;

static void say(int err, const char *fmt, const char *a, const char *b)
{
    char tmp[640];
    snprintf(tmp, sizeof(tmp), fmt, a ? a : "", b ? b : "");
    strncpy(msg, tmp, SCR_COLS);
    msg[SCR_COLS] = '\0';
    msg_err = err;
}

/* ---- drives ------------------------------------------------------------------ */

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

/* ---- directory scanning ------------------------------------------------------ */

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
    sel = top = 0;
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
    /* Keep the entry the user moved to while the folder was being read. */
    if (!select_after[0] && sel > 0 && sel < list.n)
        strcpy(select_after, list.e[sel].name);
    scan_close();
    for (c = 'A'; c <= 'Z'; c++)
        if (drive_exists(c)) {
            char n[3] = { (char)c, ':', 0 };
            dirlist_add(&list, n, DL_DRIVE);
        }
    dirlist_sort(&list);
    sel = 0;
    if (select_after[0]) {
        for (i = 0; i < list.n; i++)
            if (!strcmp(list.e[i].name, select_after)) {
                sel = i;
                break;
            }
    }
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
        else if (path_is_vgm(de->d_name))
            dirlist_add(&list, de->d_name, DL_FILE);
    }
    return 1;
}

/* ---- queue and playing -------------------------------------------------------- */

static void queue_clear(void)
{
    int i;
    for (i = 0; i < qn; i++)
        free(queue[i]);
    free(queue);
    queue = NULL;
    qn = 0;
    qi = -1;
}

static void queue_from_list(int start_entry)
{
    int i;
    queue_clear();
    queue = malloc((size_t)(list.nfiles ? list.nfiles : 1) * sizeof(*queue));
    if (!queue)
        return;
    for (i = 0; i < list.n; i++) {
        char p[PATH_LEN];
        if (list.e[i].kind != DL_FILE || path_join(p, sizeof(p), cwd, list.e[i].name) != 0)
            continue;
        if (i == start_entry)
            qi = qn;
        queue[qn] = malloc(strlen(p) + 1);
        if (queue[qn])
            strcpy(queue[qn++], p);
    }
}

static void play_index(int i)
{
    if (i < 0 || i >= qn) {
        player_stop();
        playing[0] = '\0';
        qi = -1;
        if (nfailed)
            say(1, "%s", last_err, NULL);      /* keep the reason visible */
        else
            say(0, "End of the directory.", NULL, NULL);
        return;
    }
    qi = i;
    strcpy(playing, queue[i]);
    player_play(playing);
    player_set_next(i + 1 < qn ? queue[i + 1] : NULL);
    msg[0] = '\0';
}

/* ---- drawing ------------------------------------------------------------------ */

static int list_rows(void)
{
    return scr_rows() - 5;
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

static void draw_title(void)
{
    char t[SCR_COLS + 1];
    int r = (int)strlen(lfn_desc);
    snprintf(t, sizeof(t), " VGMPlay-NG %s  %s", VGM_VERSION, player_output_short());
    scr_put(0, 0, SCR_COLS - r - 2, A_BAR, t);      /* cut before the LFN status */
    scr_put(SCR_COLS - r - 2, 0, 2, A_BAR, "");
    scr_put(SCR_COLS - r, 0, r, A_BAR, lfn_desc);
}

/* ---- long text: marquee ------------------------------------------------------
 * Text wider than its field holds for HOLD_MS, scrolls left STEP_MS per
 * character to its end, holds again, and starts over. */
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

static void draw_browser(void)
{
    int rows = list_rows(), i;
    char d[PATH_LEN];

    path_display(d, sizeof(d), cwd);
    put_tail(0, 1, LEFT_W, A_VALUE, d);
    if (sel >= list.n)
        sel = list.n ? list.n - 1 : 0;
    if (sel < top)
        top = sel;
    if (sel >= top + rows)
        top = sel - rows + 1;
    for (i = 0; i < rows; i++) {
        int k = top + i;
        char line[PATH_LEN + 8];
        uint8_t a = A_TEXT;
        if (k >= list.n) {
            scr_put(0, 2 + i, LEFT_W, A_TEXT, (k == list.n && scan) ? "  scanning..." : "");
            continue;
        }
        switch (list.e[k].kind) {
        case DL_PARENT: snprintf(line, sizeof(line), " ..\\");                    a = A_DIR; break;
        case DL_DIR:    snprintf(line, sizeof(line), " %s\\", list.e[k].name);    a = A_DIR; break;
        case DL_DRIVE:  snprintf(line, sizeof(line), " [%s]", list.e[k].name);   a = A_DIM; break;
        default: {
            char p[PATH_LEN];
            int is_playing = path_join(p, sizeof(p), cwd, list.e[k].name) == 0 && !strcmp(p, playing);
            snprintf(line, sizeof(line), "%c%s", is_playing ? 0x0E : ' ', list.e[k].name);
            if (is_playing)
                a = A_PLAY;
        }
        }
        if (k == sel) {
            if (sel != last_sel) {
                last_sel = sel;
                sel_since = timer_ticks();
            }
            scr_put(0, 2 + i, 1, A_SEL, line);      /* marker column stays put */
            put_scroll(1, 2 + i, LEFT_W - 1, A_SEL, line + 1, sel_since);
        } else {
            put_cut(0, 2 + i, LEFT_W, a, line);
        }
    }
    for (i = 1; i < scr_rows() - 3; i++)
        scr_put(LEFT_W, i, 1, A_TEXT, "\xB3");
}

static void field(int y, const char *label, const char *value)
{
    scr_put(RIGHT_X, y, 8, A_LABEL, label);
    put_scroll(RIGHT_X + 8, y, RIGHT_W - 8, A_VALUE, value, track_since);
}

static void draw_now(const pl_status_t *s)
{
    int y = 1, i;
    char b[96];

    for (i = 1; i < scr_rows() - 3; i++)
        scr_put(RIGHT_X, i, RIGHT_W, A_TEXT, "");
    scr_put(RIGHT_X, y++, RIGHT_W, A_LABEL, "Now playing");
    if (s->state == PL_IDLE) {
        scr_put(RIGHT_X, y + 1, RIGHT_W, A_DIM, "Select a file and press Enter.");
        return;
    }
    y++;
    field(y++, "File", path_basename(s->path));
    if (!s->h) {
        field(y++, "", s->state == PL_LOADING ? "loading..." : "");
        return;
    }
    if (s->tags && s->gd3->present) {
        field(y++, "Title",  gd3_get(s->gd3, GD3_TRACK_EN));
        field(y++, "Game",   gd3_get(s->gd3, GD3_GAME_EN));
        field(y++, "System", gd3_get(s->gd3, GD3_SYSTEM_EN));
        field(y++, "Author", gd3_get(s->gd3, GD3_AUTHOR_EN));
        field(y++, "Date",   s->gd3->field[GD3_DATE]);
        field(y++, "Ripper", s->gd3->field[GD3_RIPPER]);
    } else {
        field(y++, "Title", s->tags ? "(no GD3 tag)" : "(loading tag...)");
        y += 5;
    }
    y++;
    snprintf(b, sizeof(b), "%s%s", (s->h->flags & VGM_F_DUAL_OPL) ? "2x " : "", vgm_chip_name(s->h->chip));
    field(y++, "Chip", b);
    snprintf(b, sizeof(b), "VGM %lX.%02lX, %s%s",
             (unsigned long)(s->h->version >> 8), (unsigned long)(s->h->version & 0xFF),
             s->compressed ? "VGZ " : "", s->compressed ? "" : "uncompressed");
    field(y++, "Format", b);
    field(y++, "Output", s->mapping);
    if (s->h->loop_offset) {
        char t[16];
        fmt_time(t, s->h->loop_samples);
        if (s->loops)
            snprintf(b, sizeof(b), "%s x %lu%s", t, (unsigned long)s->loops, opt.fade ? " + fade" : "");
        else
            snprintf(b, sizeof(b), "%s, endless", t);
    } else {
        snprintf(b, sizeof(b), "none");
    }
    field(y++, "Loop", b);
    b[0] = '\0';
    if ((s->h->flags & VGM_F_DUAL_OPL) && s->h->chip == VGM_CHIP_YMF262)
        strcpy(b, "2nd YMF262 not played");
    else if (s->h->flags & VGM_F_Y8950_ADPCM)
        strcpy(b, "Y8950 ADPCM not played");
    else if (s->h->flags & VGM_F_OTHER_CHIPS)
        strcpy(b, "other chips ignored");
    if (b[0])
        field(y++, "Note", b);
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
    if (opt.stats && !msg[0]) {
        timer_stats_t ts;
        char b[SCR_COLS + 1];
        uint64_t sum, clk;
        timer_get_stats(&ts);
        sum = ((uint64_t)ts.dur_sum_hi << 32) | ts.dur_sum_lo;
        clk = (uint64_t)ts.ticks * ts.divisor;
        snprintf(b, sizeof(b), "  ISR latency max %lu us, ISR max %lu us, load %lu.%02lu %%",
                 (unsigned long)(tb_pit_to_ns(ts.lat_max) / 1000),
                 (unsigned long)(tb_pit_to_ns(ts.dur_max) / 1000),
                 (unsigned long)(clk ? sum * 100 / clk : 0),
                 (unsigned long)(clk ? (sum * 10000 / clk) % 100 : 0));
        scr_put(0, y, SCR_COLS, A_DIM, b);
    } else {
        scr_put(0, y, SCR_COLS, msg_err ? A_ERR : A_TEXT, msg);
    }
    scr_put(0, y + 1, SCR_COLS, A_BAR,
            " Enter play/open  Bksp up  Space pause  \x1B\x1A seek  N/P next/prev  S stop  Esc quit");
}

static void draw(void)
{
    pl_status_t s;
    player_status(&s);
    draw_title();
    draw_browser();
    draw_now(&s);
    draw_progress(&s);
    draw_bottom();
    scr_flush();
}

/* ---- input ------------------------------------------------------------------- */

static void activate(void)
{
    char p[PATH_LEN], base[PATH_LEN];
    dl_entry_t *e;

    if (!list.n)
        return;
    if (scan) {
        say(0, "Still reading the folder, a moment...", NULL, NULL);
        return;
    }
    e = &list.e[sel];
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
        queue_from_list(sel);
        fails = nfailed = 0;
        play_index(qi);
        break;
    }
}

/* Returns 1 to quit. */
static int handle_key(int k)
{
    int rows = list_rows();
    switch (k) {
    case K_Escape:      return 1;
    case K_Up:          if (sel > 0) sel--; break;
    case K_Down:        if (sel + 1 < list.n) sel++; break;
    case K_PageUp:      sel = sel > rows ? sel - rows : 0; break;
    case K_PageDown:    sel = sel + rows < list.n ? sel + rows : (list.n ? list.n - 1 : 0); break;
    case K_Home:        sel = 0; break;
    case K_End:         sel = list.n ? list.n - 1 : 0; break;
    case K_Return:                      /* Enter as getkey() may report it: plain, */
    case 0x00A:                         /* Ctrl+Enter, */
    case 0x11C:                         /* BIOS with AL=E0h (getkey -> 100h + scan 1Ch), */
    case 0x1E0:                         /* keypad Enter as AH=E0h with AL=0 */
        activate();
        break;
    case K_BackSpace:
        if (!path_is_root(cwd) && !scan) {
            char p[PATH_LEN], base[PATH_LEN];
            strcpy(base, path_basename(cwd));
            strcpy(p, cwd);
            path_parent(p);
            open_dir(p, base);
        }
        break;
    case K_Space:       player_pause_toggle(); break;
    case K_Left:        player_seek_rel(-10); break;
    case K_Right:       player_seek_rel(10); break;
    case 'n': case 'N': if (qi >= 0) { fails = 0; play_index(qi + 1); } break;
    case 'p': case 'P': if (qi > 0) { fails = 0; play_index(qi - 1); } break;
    case 's': case 'S': player_stop(); playing[0] = '\0'; qi = -1; break;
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
        ev = player_poll();
        if (ev & PL_EV_ERROR) {
            pl_status_t s;
            player_status(&s);
            say(1, "%s: %s", path_basename(s.path), s.err);
            snprintf(last_err, sizeof(last_err), "Could not play %s: %s", path_basename(s.path), s.err);
            nfailed++;
            dirty = 1;
            if (++fails >= MAX_FAILS) {
                say(1, "Stopped after 10 failures in a row.", NULL, NULL);
                player_stop();
                qi = -1;
            } else if (qi >= 0) {
                play_index(qi + 1);
            }
        } else if (ev & PL_EV_END) {
            fails = 0;
            if (qi >= 0)
                play_index(qi + 1);
            dirty = 1;
        } else if (ev) {
            if (ev & (PL_EV_START | PL_EV_TAGS))
                track_since = timer_ticks();
            if (ev & PL_EV_START)
                fails = 0;
            dirty = 1;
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
    dirlist_clear(&list);
    queue_clear();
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
