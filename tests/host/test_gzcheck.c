/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test_gzcheck.c - zlib built from the pinned tarball inflates gzip correctly. */
#include <string.h>
#include "test.h"
#include "core/gzcheck.h"

void test_gzcheck(void)
{
    CHECK(gzcheck_run() == 0);
    CHECK(strcmp(gzcheck_zlib_version(), "1.3.1") == 0);
}
