/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * vgmload.h - load a .vgm or .vgz file into RAM, in bounded steps.
 *
 * The destination buffer is allocated once, at its final size, when the file
 * is opened: the file size for .vgm, the gzip trailer's ISIZE for .vgz. It
 * never moves, so the timer ISR can play from it while later steps are still
 * filling it ('valid' grows). Each step reads at most 'chunk' bytes from disk
 * and inflates them, so the foreground stays responsive (ARCHITECTURE.md 6.1).
 * There is no temporary file.
 *
 * A .vgz whose real size differs from its ISIZE (multi-member or damaged
 * gzip) is rejected when the mismatch is found.
 *
 * Foreground only (stdio, malloc).
 */
#ifndef VGM_CORE_VGMLOAD_H
#define VGM_CORE_VGMLOAD_H

#include <stdio.h>
#include <stdint.h>

#define VGM_LOAD_MAX_DEFAULT (32UL * 1024 * 1024)
#define VGM_LOAD_CHUNK       (16UL * 1024)

typedef enum { VGM_LD_LOADING = 0, VGM_LD_DONE, VGM_LD_ERROR } vgm_ld_state_t;

typedef struct {
    uint8_t  *data;         /* malloc'ed, 'size' bytes, filled up to 'valid' */
    uint32_t  size;         /* final uncompressed size */
    uint32_t  valid;        /* bytes of data loaded so far */
    uint32_t  file_size;    /* bytes on disk */
    uint32_t  file_read;    /* bytes of the file consumed so far */
    int       compressed;
    int       state;        /* vgm_ld_state_t */
    char      err[80];
    /* private */
    FILE     *fp;
    void     *zs;           /* z_stream */
    uint8_t  *in;
} vgm_file_t;

/* Open and size the file; no data is read yet. Returns 0, or -1 with f->err set. */
int  vgm_load_open(vgm_file_t *f, const char *path, uint32_t max_size);
/* Read and decode up to 'chunk' bytes of the file. Returns f->state. */
int  vgm_load_step(vgm_file_t *f, uint32_t chunk);
/* Release everything (also valid after errors). */
void vgm_unload(vgm_file_t *f);

/* Convenience: open and load completely. Returns 0, or -1 with err set. */
int  vgm_load(const char *path, uint32_t max_size, vgm_file_t *f, char *err, unsigned errlen);

#endif
