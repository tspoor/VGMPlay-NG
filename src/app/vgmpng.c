/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * vgmpng.c - VGMPlay-NG for DOS.
 *
 *   VGMPNG [options]                 text-mode UI in the current directory
 *   VGMPNG [options] directory       text-mode UI starting in that directory
 *   VGMPNG [options] file [file...]  play the files with plain text output
 *   VGMPNG /DUMP:out file [...]      write the register streams, no playback
 *
 * Settings come from VGMPNG.CFG (current directory, else the program's
 * directory), then from the command line. See options.c.
 */
#include <stdio.h>
#include <sys/stat.h>
#include "app/cli.h"
#include "app/options.h"
#include "core/vgmdump.h"
#include "core/vgmhdr.h"
#include "core/vgmload.h"
#include "ui/ui.h"

static int run_dump(int argc, char **argv)
{
    FILE *out = fopen(opt.dump, "w");
    int i, failures = 0;
    char err[96];

    if (!out) {
        printf("Error  : cannot create %s\n", opt.dump);
        return 1;
    }
    for (i = 1; i < argc; i++) {
        vgm_file_t f;
        vgm_header_t h;
        vgm_err_t he;
        if (!opt_is_path_arg(argv[i]))
            continue;
        if (vgm_load(argv[i], opt.max_mb * 1024UL * 1024UL, &f, err, sizeof(err)) != 0) {
            printf("Error  : %s: %s\n", argv[i], err);
            failures++;
            continue;
        }
        he = vgm_parse_header(f.data, f.size, &h);
        if (he != VGM_OK) {
            printf("Error  : %s: %s\n", argv[i], vgm_err_str(he));
            failures++;
        } else if (vgm_dump(out, f.data, &h, opt.loops ? opt.loops : 1, opt.hw != 2)) {
            failures++;
        }
        vgm_unload(&f);
    }
    fclose(out);
    return failures ? 1 : 0;
}

int main(int argc, char **argv)
{
    int i, npaths = 0, first = 0, r;
    struct stat st;

    if (opt_load_config(argc, argv) != 0)
        return 2;
    r = opt_parse_args(argc, argv);
    if (r != 0)
        return r > 0 ? 0 : 2;
    for (i = 1; i < argc; i++)
        if (opt_is_path_arg(argv[i]) && npaths++ == 0)
            first = i;

    if (opt.dump) {
        if (!npaths) {
            opt_usage();
            return 2;
        }
        return run_dump(argc, argv);
    }
    if (npaths == 1 && stat(argv[first], &st) == 0 && S_ISDIR(st.st_mode) && !opt.cli)
        return ui_run(argv[first]);
    if (npaths == 0) {
        if (opt.cli) {
            opt_usage();
            return 2;
        }
        return ui_run(NULL);
    }
    return cli_run(argc, argv);
}
