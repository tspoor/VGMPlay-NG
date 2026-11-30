/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test_load.c - incremental loader: chunked .vgz/.vgm loading and error cases. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "test.h"
#include "core/vgmload.h"

/* gzip(mtime=0) of "VGMPlay-NG zlib self-test\n" (same vector as gzcheck.c) */
static const unsigned char gz[] = {
    0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x03, 0x0b, 0x73,
    0xf7, 0x0d, 0xc8, 0x49, 0xac, 0xd4, 0xf5, 0x73, 0x57, 0xa8, 0xca, 0xc9,
    0x4c, 0x52, 0x28, 0x4e, 0xcd, 0x49, 0xd3, 0x2d, 0x49, 0x2d, 0x2e, 0xe1,
    0x02, 0x00, 0xd9, 0xd3, 0x3e, 0x09, 0x1a, 0x00, 0x00, 0x00
};
static const char text[] = "VGMPlay-NG zlib self-test\n";

static void put(const char *path, const void *b, size_t n)
{
    FILE *fp = fopen(path, "wb");
    CHECK(fp != NULL);
    if (fp) {
        fwrite(b, 1, n, fp);
        fclose(fp);
    }
}

/* Load in steps of 'chunk'; returns the final state and checks 'valid' only grows. */
static int load_steps(const char *path, uint32_t chunk, vgm_file_t *f)
{
    uint32_t last = 0;
    int st, steps = 0;
    if (vgm_load_open(f, path, VGM_LOAD_MAX_DEFAULT) != 0)
        return f->state;
    do {
        st = vgm_load_step(f, chunk);
        CHECK(f->valid >= last && f->valid <= f->size);
        last = f->valid;
        steps++;
    } while (st == VGM_LD_LOADING && steps < 10000);
    return st;
}

void test_load(void)
{
    char path[64];
    unsigned char bad[sizeof(gz)];
    vgm_file_t f;
    uint32_t chunk;

    snprintf(path, sizeof(path), "/tmp/vgmpng-test-%d.bin", (int)getpid());

    put(path, gz, sizeof(gz));
    for (chunk = 1; chunk <= 64; chunk = chunk * 2 + 1) {
        CHECK(load_steps(path, chunk, &f) == VGM_LD_DONE);
        CHECK(f.compressed);
        CHECK_EQ_U64(f.size, strlen(text));
        CHECK(f.data && memcmp(f.data, text, f.size) == 0);
        vgm_unload(&f);
    }

    put(path, text, strlen(text));
    CHECK(load_steps(path, 5, &f) == VGM_LD_DONE);
    CHECK(!f.compressed && f.size == strlen(text) && memcmp(f.data, text, f.size) == 0);
    vgm_unload(&f);

    /* ISIZE too small and too large: rejected, no overrun. */
    memcpy(bad, gz, sizeof(gz));
    bad[sizeof(gz) - 4] = 0x10;
    put(path, bad, sizeof(bad));
    CHECK(load_steps(path, 7, &f) == VGM_LD_ERROR);
    vgm_unload(&f);
    bad[sizeof(gz) - 4] = 0x30;
    put(path, bad, sizeof(bad));
    CHECK(load_steps(path, 7, &f) == VGM_LD_ERROR);
    vgm_unload(&f);

    /* Truncated stream (trailer kept so the size is plausible). */
    memcpy(bad, gz, sizeof(gz));
    memmove(bad + 20, bad + sizeof(gz) - 8, 8);
    put(path, bad, 28);
    CHECK(load_steps(path, 4, &f) == VGM_LD_ERROR);
    vgm_unload(&f);

    /* Empty and missing files. */
    put(path, "", 0);
    CHECK(load_steps(path, 4, &f) == VGM_LD_ERROR);
    vgm_unload(&f);
    remove(path);
    CHECK(load_steps(path, 4, &f) == VGM_LD_ERROR);
    vgm_unload(&f);
}
