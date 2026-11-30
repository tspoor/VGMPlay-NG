/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test_lib.c - path helpers and the browser list. */
#include <stdio.h>
#include <string.h>
#include "test.h"
#include "lib/dirlist.h"
#include "lib/path.h"

static void test_path(void)
{
    char b[PATH_LEN], small[8];

    CHECK(path_join(b, sizeof(b), "c:/music", "My Song.vgz") == 0);
    CHECK(!strcmp(b, "c:/music/My Song.vgz"));
    CHECK(path_join(b, sizeof(b), "c:/", "a.vgm") == 0 && !strcmp(b, "c:/a.vgm"));
    CHECK(path_join(b, sizeof(b), "c:\\dos\\", "x") == 0 && !strcmp(b, "c:\\dos\\x"));
    CHECK(path_join(small, sizeof(small), "c:/abc", "de") == -1);
    CHECK(path_join(small, sizeof(small), "c:/ab", "d") == 0 && !strcmp(small, "c:/ab/d"));

    strcpy(b, "c:/a/b c/d");
    path_parent(b); CHECK(!strcmp(b, "c:/a/b c"));
    path_parent(b); CHECK(!strcmp(b, "c:/a"));
    path_parent(b); CHECK(!strcmp(b, "c:/"));
    CHECK(path_is_root(b));
    path_parent(b); CHECK(!strcmp(b, "c:/"));
    strcpy(b, "d:\\games\\");
    path_parent(b); CHECK(!strcmp(b, "d:\\"));      /* the root keeps its separator */
    strcpy(b, "/usr/x");
    path_parent(b); CHECK(!strcmp(b, "/usr"));
    path_parent(b); CHECK(!strcmp(b, "/") && path_is_root(b));
    CHECK(!path_is_root("c:/a"));

    CHECK(!strcmp(path_basename("c:/a/b.vgz"), "b.vgz"));
    CHECK(!strcmp(path_basename("c:b.vgz"), "b.vgz"));
    CHECK(!strcmp(path_basename("b.vgz"), "b.vgz"));

    path_display(b, sizeof(b), "c:/music/a b");
    CHECK(!strcmp(b, "C:\\music\\a b"));
    path_display(small, 4, "c:/music");
    CHECK(!strcmp(small, "C:\\"));                  /* 3 characters + NUL */

    CHECK(path_is_vgm("a.vgm") && path_is_vgm("A.VGZ") && path_is_vgm("long name.Vgz"));
    CHECK(!path_is_vgm(".vgm") && !path_is_vgm("a.vg") && !path_is_vgm("a.vgmx") && !path_is_vgm("a.vgp"));

    CHECK(path_natcmp("Track 2", "track 10") < 0);
    CHECK(path_natcmp("track 10", "Track 2") > 0);
    CHECK(path_natcmp("a", "A") == 0);
    CHECK(path_natcmp("01 x", "1 x") == 0);
    CHECK(path_natcmp("a", "ab") < 0);
    CHECK(path_natcmp("x9", "x10") < 0);
    CHECK(path_natcmp("x100", "x99") > 0);
}

static void test_dirlist(void)
{
    dirlist_t d;
    dirlist_init(&d);
    CHECK(dirlist_add(&d, "track 10.vgz", DL_FILE) == 0);
    CHECK(dirlist_add(&d, "C:", DL_DRIVE) == 0);
    CHECK(dirlist_add(&d, "Sub", DL_DIR) == 0);
    CHECK(dirlist_add(&d, "..", DL_PARENT) == 0);
    CHECK(dirlist_add(&d, "Track 2.vgm", DL_FILE) == 0);
    CHECK(dirlist_add(&d, "another", DL_DIR) == 0);
    CHECK(dirlist_add(&d, "A:", DL_DRIVE) == 0);
    CHECK_EQ_U64(d.nfiles, 2);
    dirlist_sort(&d);
    CHECK(!strcmp(d.e[0].name, ".."));
    CHECK(!strcmp(d.e[1].name, "another"));
    CHECK(!strcmp(d.e[2].name, "Sub"));
    CHECK(!strcmp(d.e[3].name, "Track 2.vgm"));
    CHECK(!strcmp(d.e[4].name, "track 10.vgz"));
    CHECK(!strcmp(d.e[5].name, "A:"));
    CHECK(!strcmp(d.e[6].name, "C:"));
    CHECK(dirlist_next_file(&d, 0, 1) == 3);
    CHECK(dirlist_next_file(&d, 3, 1) == 4);
    CHECK(dirlist_next_file(&d, 4, 1) == -1);
    CHECK(dirlist_next_file(&d, 4, -1) == 3);
    CHECK(dirlist_next_file(&d, 3, -1) == -1);
    CHECK(dirlist_find(&d, "Sub", DL_DIR) == 2);
    CHECK(dirlist_find(&d, "Sub", DL_FILE) == -1);
    dirlist_clear(&d);
    CHECK(d.n == 0 && d.e == NULL);
    {
        int i;
        char nm[16];
        for (i = 0; i < 3000; i++) {
            sprintf(nm, "f%d.vgm", 2999 - i);
            dirlist_add(&d, nm, DL_FILE);
        }
        dirlist_sort(&d);
        CHECK(!strcmp(d.e[0].name, "f0.vgm") && !strcmp(d.e[2999].name, "f2999.vgm"));
        dirlist_clear(&d);
    }
}

void test_lib(void)
{
    test_path();
    test_dirlist();
}
