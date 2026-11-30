/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * gzcheck.h - built-in zlib/gzip self-test.
 *
 * Inflates an embedded gzip stream and compares the result with the
 * expected text. It checks that zlib was built correctly for the target and
 * that gzip (VGZ) framing is handled.
 */
#ifndef VGM_CORE_GZCHECK_H
#define VGM_CORE_GZCHECK_H

/* Returns 0 on success, otherwise a negative zlib error code or -100 when the
 * output does not match. */
int gzcheck_run(void);

/* zlib version string reported by the linked library. */
const char *gzcheck_zlib_version(void);

#endif
