/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * vgmdump.c - host build of the player's register-stream dump (AC3).
 *
 * Usage: vgmdump [-l loops] [-2] file
 *   -l n   loop count (default 2)
 *   -2     assume OPL2 hardware (OPL3 port-1 writes are dropped)
 *
 * Output is identical to "VGMPNG /DUMP:file" on DOS. Exit status:
 * 0 ended, 1 failed during playback, 3 load error, 4 header error.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core/vgmdump.h"
#include "core/vgmhdr.h"
#include "core/vgmload.h"

int main(int argc, char **argv)
{
    uint32_t loops = 2;
    int hw3 = 1, i, rc;
    const char *path = NULL;
    vgm_file_t f;
    vgm_header_t h;
    vgm_err_t he;
    char err[96];

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-l") && i + 1 < argc)
            loops = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "-2"))
            hw3 = 0;
        else
            path = argv[i];
    }
    if (!path) {
        fprintf(stderr, "usage: vgmdump [-l loops] [-2] file\n");
        return 2;
    }
    if (vgm_load(path, VGM_LOAD_MAX_DEFAULT, &f, err, sizeof(err)) != 0) {
        printf("load-error: %s\n", err);
        return 3;
    }
    he = vgm_parse_header(f.data, f.size, &h);
    if (he != VGM_OK) {
        printf("header-error: %s\n", vgm_err_str(he));
        vgm_unload(&f);
        return 4;
    }
    rc = vgm_dump(stdout, f.data, &h, loops, hw3);
    vgm_unload(&f);
    return rc;
}
