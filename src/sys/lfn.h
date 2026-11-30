/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * lfn.h - detect DOS long-filename services (INT 21h AX=71A0h).
 *
 * DJGPP's libc uses the LFN API transparently when _use_lfn() says it is
 * available. This module reports the details for diagnostics and the UI.
 */
#ifndef VGM_SYS_LFN_H
#define VGM_SYS_LFN_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int      available;     /* 71A0h succeeded for the queried drive */
    uint16_t fs_flags;      /* BX: bit 0 case-sensitive, bit 2 Unicode, bit 14 LFN API, ... */
    uint16_t max_name;      /* CX: maximum filename length */
    uint16_t max_path;      /* DX: maximum path length */
    char     fs_name[32];   /* ES:DI file system name, e.g. "FAT" */
    int      libc_lfn;      /* DJGPP _use_lfn() result (honours LFN=n) */
} lfn_info_t;

/* drive: 'A'..'Z', or 0 for the current drive. */
void lfn_query(char drive, lfn_info_t *li);

/* Short (8.3) form of an existing path via INT 21h AX=7160h CL=1. Returns 0,
 * or -1 if LFN services are missing or the path does not exist. */
int  lfn_short_path(const char *in, char *out, size_t n);

#endif
