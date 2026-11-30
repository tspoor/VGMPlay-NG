/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* z486.c - see z486.h */
#include <string.h>
#include "sys/io.h"
#include "sys/z486.h"

void z486_probe(z486_info_t *zi)
{
    int i;

    memset(zi, 0, sizeof(*zi));
    for (i = 0; i < 6; i++)
        zi->raw[i] = io_in8((uint16_t)(0x888A + i));
    if (memcmp(zi->raw, "Z486", 4) == 0) {
        zi->present = 1;
        zi->abi = zi->raw[4];
        zi->speed_mask = zi->raw[5];
    }
}
