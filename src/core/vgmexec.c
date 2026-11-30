/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/*
 * vgmexec.c - see vgmexec.h.
 *
 * Command lengths follow the VGM 1.71 specification, including the reserved
 * ranges (0x30-0x3F: 1 operand; 0x40-0x4E: 2 operands from v1.60, 1 before;
 * 0xA0-0xBF: 2; 0xC0-0xDF: 3; 0xE0-0xFF: 4), so unknown commands are skipped
 * at their defined length instead of derailing the parser.
 */
#include <string.h>
#include "core/vgmexec.h"

static void build_len_table(uint8_t *len, uint32_t version)
{
    int i;
    memset(len, 0, 256);
    for (i = 0x30; i <= 0x3F; i++) len[i] = 2;
    for (i = 0x40; i <= 0x4E; i++) len[i] = (version >= 0x160) ? 3 : 2;
    len[0x4F] = 2;
    len[0x50] = 2;
    for (i = 0x51; i <= 0x5F; i++) len[i] = 3;
    len[0x68] = 12;
    len[0x90] = 5; len[0x91] = 5; len[0x92] = 6;
    len[0x93] = 11; len[0x94] = 2; len[0x95] = 5;
    for (i = 0xA0; i <= 0xBF; i++) len[i] = 3;
    for (i = 0xC0; i <= 0xDF; i++) len[i] = 4;
    for (i = 0xE0; i <= 0xFF; i++) len[i] = 5;
    /* Handled explicitly in vgm_exec_run(): 0x61-0x63, 0x66, 0x67, 0x70-0x8F. */
}

void vgm_exec_init(vgm_exec_t *e, const uint8_t *buf, const vgm_header_t *h,
                   uint32_t loops, uint32_t avail, vgm_write_fn write, void *ctx)
{
    memset(e, 0, sizeof(*e));
    e->buf = buf;
    e->pos = h->data_start;
    e->eof = h->eof;
    e->avail = avail < h->eof ? avail : h->eof;
    e->loop_ofs = h->loop_offset;
    e->loop_target = loops;
    e->loop_pass = 1;
    e->write = write;
    e->ctx = ctx;
    e->chip = (uint8_t)h->chip;
    e->dual = (h->flags & VGM_F_DUAL_OPL) != 0;
    e->state = VGM_RUNNING;
    build_len_table(e->len, h->version);
}

static void fail(vgm_exec_t *e, vgm_xerr_t x)
{
    e->state = VGM_FAILED;
    e->xerr = (uint8_t)x;
    e->err_pos = e->pos;
    e->err_opcode = (e->pos < e->avail) ? e->buf[e->pos] : 0;
}

/* End of data (0x66 or the EOF offset): loop or stop. Returns 1 to continue. */
static int at_end(vgm_exec_t *e)
{
    if (e->loop_ofs && (e->loop_target == 0 || e->loop_pass < e->loop_target)) {
        if (e->pass_samples == 0) {
            e->xerr = VGM_X_EMPTY_LOOP;      /* would spin forever without time passing */
            e->err_pos = e->pos;
            e->state = VGM_ENDED;
            return 0;
        }
        e->pos = e->loop_ofs;
        e->loop_pass++;
        e->pass_samples = 0;
        return 1;
    }
    e->state = VGM_ENDED;
    return 0;
}

static uint32_t waited(vgm_exec_t *e, uint32_t n)
{
    e->samples += n;
    e->pass_samples += n;
    return n;
}

/* Which chip a write command addresses: VGM_CHIP_* in the low byte, bank in
 * bit 8, second chip in bit 9. 0 for anything that is not an OPL write. */
static unsigned opl_cmd(uint8_t op)
{
    unsigned second = (op & 0xF0) == 0xA0 ? 0x200 : 0;
    switch (op & 0x0F) {
    case 0x0A: return second | VGM_CHIP_YM3812;
    case 0x0B: return second | VGM_CHIP_YM3526;
    case 0x0C: return second | VGM_CHIP_Y8950;
    case 0x0E: return second | VGM_CHIP_YMF262;
    case 0x0F: return second | 0x100 | VGM_CHIP_YMF262;
    }
    return 0;
}

uint32_t vgm_exec_run(vgm_exec_t *e, uint32_t max_cmds)
{
    const uint8_t *b = e->buf;
    uint32_t avail = e->avail;          /* one snapshot per call */

    e->stalled = 0;
    if (e->state != VGM_RUNNING)
        return 0;

/* Make sure n bytes at pos are present: fail if the file ends first, stall
 * if they are not loaded yet. */
#define NEED(n) do { \
        if (e->eof - pos < (n)) { fail(e, VGM_X_TRUNCATED); return 0; } \
        if (avail - pos < (n)) { e->stalled = 1; e->underruns++; return 0; } \
    } while (0)

    while (max_cmds--) {
        uint32_t pos = e->pos, n;
        uint8_t op;

        if (pos >= e->eof) {
            if (!at_end(e))
                return 0;
            continue;
        }
        NEED(1);
        op = b[pos];
        e->cmds++;

        if ((op & 0xF0) == 0x50 || (op & 0xF0) == 0xA0) {
            unsigned c = opl_cmd(op);         /* 0x5A-0x5F / 0xAA-0xAF except 0x5D/0xAD */
            if (c) {
                NEED(3);
                if ((c & 0xFF) == e->chip && (!(c & 0x200) || e->dual)) {
                    e->write(e->ctx, (uint8_t)(((c >> 8) & 1) | ((c >> 8) & 2)),
                             b[pos + 1], b[pos + 2]);
                    e->writes++;
                } else {
                    e->skipped++;
                }
                e->pos = pos + 3;
                continue;
            }
        }

        switch (op) {
        case 0x61:
            NEED(3);
            e->pos = pos + 3;
            n = (uint32_t)b[pos + 1] | ((uint32_t)b[pos + 2] << 8);
            if (n)
                return waited(e, n);
            break;

        case 0x62:
            e->pos = pos + 1;
            return waited(e, 735);

        case 0x63:
            e->pos = pos + 1;
            return waited(e, 882);

        case 0x66:
            e->pos = pos + 1;
            if (!at_end(e))
                return 0;
            break;

        case 0x67: {
            /* 0x67 0x66 tt ss ss ss ss <data>. The size may be huge in a
             * damaged file: compare against the remaining bytes, never add. */
            uint32_t size;
            NEED(7);
            if (b[pos + 1] != 0x66) { fail(e, VGM_X_TRUNCATED); return 0; }
            size = ((uint32_t)b[pos + 3] | ((uint32_t)b[pos + 4] << 8) |
                    ((uint32_t)b[pos + 5] << 16) | ((uint32_t)b[pos + 6] << 24)) & 0x7FFFFFFFUL;
            if (size > e->eof - pos - 7) { fail(e, VGM_X_TRUNCATED); return 0; }
            NEED(7 + size);
            e->pos = pos + 7 + size;
            e->skipped++;
            break;
        }

        default:
            if (op >= 0x70 && op <= 0x7F) {
                e->pos = pos + 1;
                return waited(e, (uint32_t)(op & 0x0F) + 1);
            }
            if (op >= 0x80 && op <= 0x8F) {     /* YM2612 DAC write + wait n */
                e->pos = pos + 1;
                e->skipped++;
                if (op & 0x0F)
                    return waited(e, op & 0x0F);
                break;
            }
            n = e->len[op];
            if (n == 0) { fail(e, VGM_X_OPCODE); return 0; }
            NEED(n);
            e->pos = pos + n;
            e->skipped++;
            break;
        }
    }
#undef NEED
    return 0;
}

const char *vgm_xerr_str(vgm_xerr_t x)
{
    switch (x) {
    case VGM_X_NONE:       return "none";
    case VGM_X_TRUNCATED:  return "truncated command";
    case VGM_X_OPCODE:     return "undefined command";
    case VGM_X_EMPTY_LOOP: return "loop without time, loop ignored";
    }
    return "?";
}
