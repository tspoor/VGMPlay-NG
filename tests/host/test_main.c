/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* test_main.c - host unit-test runner. */
#include <stdio.h>
#include "test.h"

int test_failures;
int test_checks;

void test_timebase(void);
void test_gzcheck(void);
void test_vgm(void);
void test_load(void);
void test_oplvol(void);
void test_lib(void);
void test_playlist(void);
void test_opl(void);
void test_oplmeter(void);

static const struct { const char *name; test_fn fn; } tests[] = {
    { "timebase", test_timebase },
    { "gzcheck",  test_gzcheck  },
    { "vgm",      test_vgm      },
    { "load",     test_load     },
    { "oplvol",   test_oplvol   },
    { "lib",      test_lib      },
    { "playlist", test_playlist },
    { "opl",      test_opl      },
    { "oplmeter", test_oplmeter },
};

int main(void)
{
    unsigned i;
    for (i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
        int before = test_failures;
        tests[i].fn();
        printf("%-10s %s\n", tests[i].name, test_failures == before ? "ok" : "FAIL");
    }
    printf("%d checks, %d failures\n", test_checks, test_failures);
    return test_failures ? 1 : 0;
}
