/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* vgmdump.c - see vgmdump.h */
#include "core/vgmdump.h"
#include "core/chipmap.h"
#include "core/vgmexec.h"

typedef struct {
    FILE             *out;
    const vgm_exec_t *e;
} dump_ctx_t;

static void dump_write(void *ctx, uint8_t bank, uint8_t reg, uint8_t val)
{
    dump_ctx_t *d = ctx;
    fprintf(d->out, "%lu %u %02X %02X\n", (unsigned long)d->e->samples, bank, reg, val);
}

int vgm_dump(FILE *out, const uint8_t *buf, const vgm_header_t *h,
             uint32_t loops, int hw_opl3)
{
    vgm_exec_t e;
    chipmap_t m;
    dump_ctx_t d;

    if (loops == 0)
        loops = 1;
    d.out = out;
    d.e = &e;
    chipmap_init(&m, h, hw_opl3, CHIPMAP_PAN_STEREO, dump_write, &d);
    vgm_exec_init(&e, buf, h, vgm_effective_loops(h, loops), h->eof, chipmap_write, &m);
    chipmap_start(&m);
    while (e.state == VGM_RUNNING)
        vgm_exec_run(&e, 4096);
    fprintf(out, "end %lu samples, %lu writes, %lu skipped, %lu dropped, %lu filtered, pass %lu, %s",
            (unsigned long)e.samples, (unsigned long)e.writes, (unsigned long)e.skipped,
            (unsigned long)m.dropped, (unsigned long)m.filtered, (unsigned long)e.loop_pass,
            e.state == VGM_FAILED ? "FAILED" : "ended");
    if (e.xerr != VGM_X_NONE)
        fprintf(out, " (%s at %lXh)", vgm_xerr_str((vgm_xerr_t)e.xerr), (unsigned long)e.err_pos);
    fputc('\n', out);
    return e.state == VGM_FAILED;
}
