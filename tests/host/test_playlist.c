/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test_playlist.c - M3U compatibility suite, playlist editing and play order. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "lib/path.h"
#include "lib/playlist.h"

static int parse(playlist_t *p, const char *text, const char *base, int *skipped)
{
    plist_clear(p);
    return plist_parse_m3u(p, text, strlen(text), base, skipped);
}

static void test_paths(void)
{
    char b[PATH_LEN];
#define NORM(in, out) do { strcpy(b, in); path_normalize(b); CHECK(!strcmp(b, out)); \
        if (strcmp(b, out)) fprintf(stderr, "  normalize(%s) = %s\n", in, b); } while (0)
    NORM("c:/a/./b/../c", "c:/a/c");
    NORM("c:\\a\\b\\", "c:/a/b");
    NORM("c:/a//b", "c:/a/b");
    NORM("c:/../../x", "c:/x");
    NORM("c:/", "c:/");
    NORM("../x/./y", "../x/y");
    NORM("../../x", "../../x");
    NORM("a/../../x", "../x");
    NORM("/a/b/..", "/a");
#undef NORM
    CHECK(path_below("c:/music/game/a.vgz", "c:/music") != NULL);
    CHECK(!strcmp(path_below("C:/Music/Game/a.vgz", "c:/music/"), "Game/a.vgz"));
    CHECK(path_below("c:/musicx/a.vgz", "c:/music") == NULL);
    CHECK(path_below("d:/music/a.vgz", "c:/music") == NULL);
    CHECK(path_below("c:/music", "c:/music") == NULL);
    CHECK(path_is_m3u("a.m3u") && path_is_m3u("A.M3U8") && path_is_m3u("list.M3u"));
    CHECK(!path_is_m3u("a.m3") && !path_is_m3u(".m3u8x") && !path_is_m3u("m3u"));
}

static void test_m3u_read(void)
{
    playlist_t p;
    int sk;

    plist_init(&p);
    /* Winamp style, CR LF, EXTINF. */
    CHECK(parse(&p, "#EXTM3U\r\n#EXTINF:123,Game - Title One\r\nTrack 01.vgz\r\n"
                    "#EXTINF:-1,\r\nsub\\Track 02.vgm\r\n", "c:/music/game", &sk) == 2);
    CHECK(!strcmp(p.it[0].path, "c:/music/game/Track 01.vgz"));
    CHECK(p.it[0].secs == 123 && p.it[0].title && !strcmp(p.it[0].title, "Game - Title One"));
    CHECK(!strcmp(p.it[1].path, "c:/music/game/sub/Track 02.vgm"));
    CHECK(p.it[1].secs == -1 && p.it[1].title == NULL);

    /* foobar2000 style: absolute paths with a drive, no EXTINF. */
    CHECK(parse(&p, "C:\\Music\\VGM\\Some Game\\01 Intro.vgz\nD:\\x.vgm\n", "c:/lists", &sk) == 2);
    CHECK(!strcmp(p.it[0].path, "C:/Music/VGM/Some Game/01 Intro.vgz"));
    CHECK(!strcmp(p.it[1].path, "D:/x.vgm"));
    CHECK(p.it[0].secs == -1);

    /* UTF-8 BOM, LF only, forward slashes, "..", comments, blank lines, spaces. */
    CHECK(parse(&p, "\xEF\xBB\xBF#EXTM3U\n# a comment\n\n  ../other/./y.vgm  \n#EXTINF:5,T\n#PLAYLIST:x\nz.vgz\n",
                "c:/music/game", &sk) == 2);
    CHECK(!strcmp(p.it[0].path, "c:/music/other/y.vgm"));
    CHECK(!strcmp(p.it[1].path, "c:/music/game/z.vgz") && p.it[1].secs == 5);

    /* Root of the playlist's drive; URLs skipped; going above the root. */
    CHECK(parse(&p, "\\VGM\\a.vgz\nhttp://example.org/x.vgz\nhttps://y/z\n..\\..\\..\\b.vgz\n",
                "d:/lists", &sk) == 2);
    CHECK(sk == 2);
    CHECK(!strcmp(p.it[0].path, "d:/VGM/a.vgz"));
    CHECK(!strcmp(p.it[1].path, "d:/b.vgz"));

    /* Empty and comment-only files. */
    CHECK(parse(&p, "", "c:/", &sk) == 0 && p.n == 0);
    CHECK(parse(&p, "#EXTM3U\r\n#EXTINF:1,x\r\n", "c:/", &sk) == 0);

    /* A line longer than any DOS path is skipped and counted, not overrun. */
    {
        char *big = malloc(2000);
        memset(big, 'a', 1998);
        big[1998] = '\n';
        big[1999] = 0;
        CHECK(parse(&p, big, "c:/m", &sk) == 0);
        CHECK(p.n == 0 && sk == 1);
        free(big);
    }
    plist_clear(&p);
}

static void test_m3u_write(void)
{
    playlist_t p, q;
    char *buf = NULL;
    size_t len = 0;
    FILE *fp;
    int i;

    plist_init(&p);
    plist_init(&q);
    plist_add(&p, "c:/music/game/Track 01.vgz", "Game - Title", 123);
    plist_add(&p, "c:/music/game/sub/b.vgm", NULL, -1);
    plist_add(&p, "d:/other/c.vgz", NULL, 61);
    fp = open_memstream(&buf, &len);
    CHECK(plist_write_m3u(&p, fp, "c:/music/game", NULL) == 0);
    fclose(fp);
    CHECK(strstr(buf, "#EXTM3U\r\n") == buf);
    CHECK(strstr(buf, "#EXTINF:123,Game - Title\r\nTrack 01.vgz\r\n") != NULL);
    CHECK(strstr(buf, "#EXTINF:-1,b\r\nsub\\b.vgm\r\n") != NULL);
    CHECK(strstr(buf, "#EXTINF:61,c\r\nd:\\other\\c.vgz\r\n") != NULL);
    /* Round trip. */
    CHECK(plist_parse_m3u(&q, buf, len, "c:/music/game", NULL) == 3);
    for (i = 0; i < 3; i++)
        CHECK(!strcmp(p.it[i].path, q.it[i].path) && p.it[i].secs == q.it[i].secs);
    free(buf);

    /* Editing. */
    CHECK(plist_move(&p, 0, 1) == 1 && !strcmp(p.it[0].path, "c:/music/game/sub/b.vgm"));
    CHECK(plist_move(&p, 0, -1) == 0);
    CHECK(plist_move(&p, 2, 1) == 2);
    plist_remove(&p, 0);
    CHECK(p.n == 2 && !strcmp(p.it[0].path, "c:/music/game/Track 01.vgz"));
    plist_remove(&p, 5);
    CHECK(p.n == 2);
    plist_clear(&p);
    plist_clear(&q);

    /* Scale: 10,000 entries. */
    for (i = 0; i < 10000; i++) {
        char path[64];
        sprintf(path, "c:/music/%05d.vgz", i);
        plist_add(&p, path, NULL, -1);
    }
    CHECK(p.n == 10000 && !strcmp(p.it[9999].path, "c:/music/09999.vgz"));
    plist_clear(&p);
}

static void test_order(void)
{
    plorder_t o;
    int i, seen[50], k;

    plorder_init(&o, 1234);
    CHECK(plorder_build(&o, 5, 0, 2) == 0);
    CHECK(plorder_current(&o) == 2);
    CHECK(plorder_next(&o, 0) == 3 && plorder_next(&o, 0) == 4);
    CHECK(plorder_next(&o, 0) == -1);                  /* repeat off: end */
    o.repeat = RPT_ALL;
    CHECK(plorder_next(&o, 0) == 0);                   /* wraps */
    CHECK(plorder_prev(&o) == 4);                      /* and back */
    o.repeat = RPT_ONE;
    CHECK(plorder_next(&o, 0) == 4);                   /* holds at the end of a track */
    CHECK(plorder_next(&o, 1) == 0);                   /* N moves on (wraps like repeat all) */
    o.repeat = RPT_OFF;
    plorder_build(&o, 5, 0, 0);
    CHECK(plorder_prev(&o) == 0);                      /* stays at the first */

    /* Shuffle: starts with the chosen item, every item once per round. */
    for (k = 0; k < 20; k++) {
        CHECK(plorder_build(&o, 50, 1, 17) == 0);
        CHECK(plorder_current(&o) == 17);
        memset(seen, 0, sizeof(seen));
        seen[17] = 1;
        for (i = 1; i < 50; i++) {
            int n = plorder_next(&o, 0);
            CHECK(n >= 0 && n < 50 && !seen[n]);
            if (n >= 0 && n < 50)
                seen[n] = 1;
        }
        CHECK(plorder_next(&o, 0) == -1);
    }
    /* Shuffle + repeat all: a new round, not starting with the last item. */
    o.repeat = RPT_ALL;
    for (k = 0; k < 50; k++) {
        int last;
        plorder_build(&o, 3, 1, -1);
        plorder_next(&o, 0);
        last = plorder_next(&o, 0);
        CHECK(plorder_next(&o, 0) != last);
    }
    CHECK(plorder_build(&o, 0, 1, 0) == 0 && plorder_current(&o) == -1 && plorder_next(&o, 1) == -1);
    plorder_free(&o);
}

void test_playlist(void)
{
    test_paths();
    test_m3u_read();
    test_m3u_write();
    test_order();
}
