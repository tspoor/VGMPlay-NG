/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* options.c - see options.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include "app/options.h"
#include "app/version.h"
#include "core/chipmap.h"
#include "dev/opl.h"

#define DEFAULT_DIVISOR 271u            /* 1193182 / 271 = 4403 Hz, 227 us quantum */

vgm_opts_t opt = {
    0x388, 2, DEFAULT_DIVISOR, -1, 0, 0, 0, CHIPMAP_PAN_STEREO, 0, 1, 32, 0, 5, 0, NULL, 0, NULL,
    0, 0, 0, 50, 0
};

void opt_usage(void)
{
    puts("VGMPlay-NG " VGM_VERSION " (build " VGM_BUILD_ID ")\n"
         "Usage: VGMPNG [options]                      browse and play (text-mode UI)\n"
         "       VGMPNG [options] directory            browse starting in that directory\n"
         "       VGMPNG [options] file.vgm|.vgz|.m3u [...]  play files, plain text output\n"
         "  /P:hhh       OPL base port in hex (default 388)\n"
         "  /L:n         loop count, 0 = forever (default 2)\n"
         "  /FADE:s      fade out over s seconds after the last loop (default 5, 0 = off)\n"
         "  /START:s     start each track at second s\n"
         "  /TIME:s      stop each track after s seconds (0 = no limit)\n"
         "  /HZ:n        timer rate in Hz, 1000-18000 (default 4403)\n"
         "  /DELAY:x     write delays: AUTO (default), Z486, OPL3, OPL2, NONE,\n"
         "               a,d (microseconds) or IO:a,d (status-port reads)\n"
         "  /HW:x        assume OPL2 or OPL3 instead of detecting it\n"
         "  /PAN:x       dual-chip files: STEREO (default) or CENTRE\n"
         "  /SHUFFLE     play playlists in random order\n"
         "  /REPEAT:x    OFF (default), ALL or ONE\n"
         "  /M3USHORT    save playlists with 8.3 paths\n"
         "  /ROWS:n      text-mode UI with 50 (default) or 25 rows\n"
         "  /NOZ486      skip the z486 signature probe\n"
         "  /STATS       timer latency, ISR load, gaps, memory and drift vs RTC\n"
         "  /DUMP:file   write the register stream to a file, no playback\n"
         "  /CFG:file    read settings from this file; /NOCFG reads none\n"
         "Keys: Esc quit, N next, Space pause, Left/Right seek 10 s, T player view, H help\n"
         "\nFree software under the GNU GPL v3 or later; it comes with ABSOLUTELY NO\n"
         "WARRANTY. See LICENSE.TXT; the source is listed in SOURCE.TXT.");
}

static int parse_pair(const char *v, unsigned *a, unsigned *d)
{
    char *end;
    unsigned long x = strtoul(v, &end, 10), y;
    if (end == v || *end != ',')
        return -1;
    v = end + 1;
    y = strtoul(v, &end, 10);
    if (end == v || *end || x > 1000 || y > 1000)
        return -1;
    *a = (unsigned)x;
    *d = (unsigned)y;
    return 0;
}

static int is_true(const char *v)
{
    return v == NULL || !strcmp(v, "1") || !strcasecmp(v, "YES") || !strcasecmp(v, "ON");
}

static int number(const char *v, uint32_t max, uint32_t *out)
{
    char *end;
    unsigned long n;
    if (!v || !isdigit((unsigned char)*v))
        return -1;
    n = strtoul(v, &end, 10);
    if (*end || n > max)
        return -1;
    *out = (uint32_t)n;
    return 0;
}

int opt_set(const char *k, const char *v)
{
    uint32_t n;

    if (!strcasecmp(k, "P") || !strcasecmp(k, "PORT")) {
        char *end;
        unsigned long p;
        if (!v) return -1;
        p = strtoul(v, &end, 16);
        if (*end || p == 0 || p > 0xFFFC) return -1;
        opt.port = (uint16_t)p;
    } else if (!strcasecmp(k, "L") || !strcasecmp(k, "LOOPS")) {
        return number(v, 0xFFFF, &opt.loops);
    } else if (!strcasecmp(k, "HZ")) {
        if (number(v, 18000, &n) != 0 || n < 1000) return -1;
        opt.divisor = (uint32_t)((1193182UL + n / 2) / n);
    } else if (!strcasecmp(k, "DELAY")) {
        if (!v) return -1;
        if (!strcasecmp(v, "NONE"))      opt.delay = OPL_DELAY_NONE;
        else if (!strcasecmp(v, "OPL3")) opt.delay = OPL_DELAY_OPL3;
        else if (!strcasecmp(v, "OPL2")) opt.delay = OPL_DELAY_OPL2;
        else if (!strcasecmp(v, "Z486")) opt.delay = OPL_DELAY_Z486;
        else if (!strcasecmp(v, "AUTO")) opt.delay = -1;
        else if (!strncasecmp(v, "IO:", 3) && parse_pair(v + 3, &opt.delay_a, &opt.delay_d) == 0)
            opt.delay = OPL_DELAY_IO;
        else if (parse_pair(v, &opt.delay_a, &opt.delay_d) == 0)
            opt.delay = OPL_DELAY_US;
        else return -1;
    } else if (!strcasecmp(k, "HW")) {
        if (!v) return -1;
        if (!strcasecmp(v, "OPL3"))      opt.hw = 3;
        else if (!strcasecmp(v, "OPL2")) opt.hw = 2;
        else if (!strcasecmp(v, "AUTO")) opt.hw = 0;
        else return -1;
    } else if (!strcasecmp(k, "PAN")) {
        if (!v) return -1;
        if (!strcasecmp(v, "STEREO"))                                  opt.pan = CHIPMAP_PAN_STEREO;
        else if (!strcasecmp(v, "CENTRE") || !strcasecmp(v, "CENTER")) opt.pan = CHIPMAP_PAN_CENTRE;
        else return -1;
    } else if (!strcasecmp(k, "STATS")) {
        opt.stats = is_true(v);
    } else if (!strcasecmp(k, "NOZ486")) {
        opt.z486_probe = !is_true(v);
    } else if (!strcasecmp(k, "Z486")) {
        opt.z486_probe = is_true(v);
    } else if (!strcasecmp(k, "TIME")) {
        return number(v, 86400, &opt.time_limit);
    } else if (!strcasecmp(k, "FADE")) {
        return number(v, 60, &opt.fade);
    } else if (!strcasecmp(k, "START")) {
        return number(v, 86400, &opt.start);
    } else if (!strcasecmp(k, "SHUFFLE")) {
        opt.shuffle = is_true(v);
    } else if (!strcasecmp(k, "REPEAT")) {
        if (!v) return -1;
        if (!strcasecmp(v, "OFF"))      opt.repeat = 0;
        else if (!strcasecmp(v, "ALL")) opt.repeat = 1;
        else if (!strcasecmp(v, "ONE")) opt.repeat = 2;
        else return -1;
    } else if (!strcasecmp(k, "ROWS")) {
        if (number(v, 50, &n) != 0 || (n != 25 && n != 50)) return -1;
        opt.rows = n;
    } else if (!strcasecmp(k, "M3USHORT")) {
        opt.m3u_short = is_true(v);
    } else if (!strcasecmp(k, "MAXMB")) {
        if (number(v, 256, &n) != 0 || n < 1) return -1;
        opt.max_mb = n;
    } else {
        return -1;
    }
    return 0;
}

static char *trim(char *s)
{
    char *e;
    while (isspace((unsigned char)*s))
        s++;
    e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1]))
        *--e = '\0';
    return s;
}

static int read_config(const char *path, int must_exist)
{
    FILE *fp = fopen(path, "r");
    char line[160];
    int n = 0, rc = 0;

    if (!fp) {
        if (must_exist) {
            printf("Error  : cannot open %s\n", path);
            return -1;
        }
        return 0;
    }
    while (fgets(line, sizeof(line), fp)) {
        char *s = line, *eq, *c, *key;
        n++;
        if ((c = strpbrk(s, ";#")) != NULL)
            *c = '\0';
        s = trim(s);
        if (!*s)
            continue;
        eq = strchr(s, '=');
        if (eq)
            *eq = '\0';
        key = trim(s);
        if (opt_set(key, eq ? trim(eq + 1) : NULL) != 0) {
            printf("Error  : %s line %d: invalid setting '%s'\n", path, n, key);
            rc = -1;
        }
    }
    fclose(fp);
    return rc;
}

static int is_option(const char *a)
{
    return a[0] == '/' || a[0] == '-';
}

int opt_is_path_arg(const char *a)
{
    return !is_option(a);
}

int opt_load_config(int argc, char **argv)
{
    char path[260];
    const char *cfg = NULL, *slash, *fwd;
    int i, use = 1;
    FILE *fp;

    for (i = 1; i < argc; i++) {
        if (!is_option(argv[i]))
            continue;
        if (!strcasecmp(argv[i] + 1, "NOCFG"))
            use = 0;
        else if (!strncasecmp(argv[i] + 1, "CFG:", 4))
            cfg = argv[i] + 5;
    }
    if (cfg)
        return read_config(cfg, 1);
    if (!use)
        return 0;
    fp = fopen("VGMPNG.CFG", "r");
    if (fp) {
        fclose(fp);
        return read_config("VGMPNG.CFG", 0);
    }
    slash = strrchr(argv[0], '\\');
    fwd = strrchr(argv[0], '/');
    if (!slash || (fwd && fwd > slash))
        slash = fwd;
    if (!slash || (size_t)(slash - argv[0]) + 12 >= sizeof(path))
        return 0;
    memcpy(path, argv[0], (size_t)(slash - argv[0] + 1));
    strcpy(path + (slash - argv[0] + 1), "VGMPNG.CFG");
    return read_config(path, 0);
}

int opt_parse_args(int argc, char **argv)
{
    int i;

    for (i = 1; i < argc; i++) {
        char key[16], *colon;
        const char *v = NULL;
        if (!is_option(argv[i]))
            continue;
        strncpy(key, argv[i] + 1, sizeof(key) - 1);
        key[sizeof(key) - 1] = '\0';
        if ((colon = strchr(key, ':')) != NULL) {
            *colon = '\0';
            v = strchr(argv[i], ':') + 1;
        }
        if (!strcasecmp(key, "NOCFG") || !strcasecmp(key, "CFG"))
            continue;
        if (!strcasecmp(key, "DUMP") && v && *v) {
            opt.dump = v;
            continue;
        }
        if (!strcasecmp(key, "SCRDUMP") && v && *v) {
            opt.scrdump = v;
            continue;
        }
        if (!strcasecmp(key, "TRACE") && !v) {
            opt.trace = 1;
            continue;
        }
        if (!strcasecmp(key, "CLI") && !v) {
            opt.cli = 1;
            continue;
        }
        if (opt_set(key, v) != 0) {
            opt_usage();
            return (!strcmp(key, "?") || !strcasecmp(key, "H")) ? 1 : -1;
        }
    }
    return 0;
}
