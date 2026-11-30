/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test.h - minimal unit-test harness for host builds (no dependencies). */
#ifndef VGM_TEST_H
#define VGM_TEST_H

#include <stdio.h>

extern int test_failures;
extern int test_checks;

#define CHECK(cond) do { \
        test_checks++; \
        if (!(cond)) { \
            test_failures++; \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

#define CHECK_EQ_U64(a, b) do { \
        unsigned long long va_ = (unsigned long long)(a), vb_ = (unsigned long long)(b); \
        test_checks++; \
        if (va_ != vb_) { \
            test_failures++; \
            fprintf(stderr, "%s:%d: CHECK_EQ failed: %s == %llu, %s == %llu\n", \
                    __FILE__, __LINE__, #a, va_, #b, vb_); \
        } \
    } while (0)

/* Each test file defines one or more of these, listed in test_main.c. */
typedef void (*test_fn)(void);

#endif
