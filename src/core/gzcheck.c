/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* gzcheck.c - see gzcheck.h */
#include <string.h>
#include "zlib.h"
#include "core/gzcheck.h"

/* gzip(mtime=0) of "VGMPlay-NG zlib self-test\n" */
static const unsigned char gz_vec[] = {
    0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x03, 0x0b, 0x73,
    0xf7, 0x0d, 0xc8, 0x49, 0xac, 0xd4, 0xf5, 0x73, 0x57, 0xa8, 0xca, 0xc9,
    0x4c, 0x52, 0x28, 0x4e, 0xcd, 0x49, 0xd3, 0x2d, 0x49, 0x2d, 0x2e, 0xe1,
    0x02, 0x00, 0xd9, 0xd3, 0x3e, 0x09, 0x1a, 0x00, 0x00, 0x00
};
static const char gz_expect[] = "VGMPlay-NG zlib self-test\n";

int gzcheck_run(void)
{
    z_stream s;
    unsigned char out[64];
    int rc;

    memset(&s, 0, sizeof(s));
    rc = inflateInit2(&s, 16 + MAX_WBITS);      /* 16+: accept gzip framing only */
    if (rc != Z_OK)
        return rc;
    s.next_in = (Bytef *)gz_vec;
    s.avail_in = sizeof(gz_vec);
    s.next_out = out;
    s.avail_out = sizeof(out);
    rc = inflate(&s, Z_FINISH);
    inflateEnd(&s);
    if (rc != Z_STREAM_END)
        return rc < 0 ? rc : Z_DATA_ERROR;
    if (s.total_out != sizeof(gz_expect) - 1 ||
        memcmp(out, gz_expect, sizeof(gz_expect) - 1) != 0)
        return -100;
    return 0;
}

const char *gzcheck_zlib_version(void)
{
    return zlibVersion();
}
