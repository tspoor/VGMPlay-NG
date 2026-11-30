/*
 * vgmexec.h - VGM command interpreter.
 *
 * Executes VGM commands from a buffer in RAM and sends OPL register writes to
 * an output callback. It runs until the next wait and returns the wait length
 * in samples, so the caller decides how time passes: the timer ISR on DOS, or
 * a plain loop in the offline dump tool. The same code therefore produces the
 * write stream for real playback and for the reference comparison (AC3).
 *
 * Safe for interrupt context: no allocation, no I/O, no floating point, and
 * every read is bounds-checked against the end of the data.
 */
#ifndef VGM_CORE_VGMEXEC_H
#define VGM_CORE_VGMEXEC_H

#include <stdint.h>
#include "core/vgmhdr.h"

typedef void (*vgm_write_fn)(void *ctx, uint8_t bank, uint8_t reg, uint8_t val);

typedef enum { VGM_RUNNING = 0, VGM_ENDED, VGM_FAILED } vgm_state_t;

typedef enum {
    VGM_X_NONE = 0,
    VGM_X_TRUNCATED,        /* a command runs past the end of the data (stops playback) */
    VGM_X_OPCODE,           /* undefined command byte (stops playback) */
    VGM_X_EMPTY_LOOP        /* a loop pass produced no time: loop abandoned (warning) */
} vgm_xerr_t;

typedef struct {
    const uint8_t *buf;
    uint32_t pos, eof, loop_ofs;
    uint32_t loop_target;   /* body passes to play, 0 = forever */
    uint32_t loop_pass;     /* current body pass, starts at 1 */
    uint32_t samples;       /* samples played so far (wraps after ~27 h) */
    uint32_t pass_samples;  /* samples since the start or the last loop jump */
    uint32_t writes, skipped, dropped;
    uint32_t cmds;          /* commands executed (for per-tick work limits) */
    uint32_t err_pos;
    vgm_write_fn write;
    void    *ctx;
    uint8_t  chip;          /* vgm_chip_t */
    uint8_t  drop_bank1;    /* OPL3 data on OPL2 hardware: discard port-1 writes */
    uint8_t  state;         /* vgm_state_t */
    uint8_t  xerr;          /* vgm_xerr_t */
    uint8_t  err_opcode;
    uint8_t  len[256];      /* command lengths for this file's version, 0 = special/undefined */
} vgm_exec_t;

/* hw_opl3: the output device has a second register bank.
 * loops: body passes from vgm_effective_loops() (0 = forever). */
void     vgm_exec_init(vgm_exec_t *e, const uint8_t *buf, const vgm_header_t *h,
                       uint32_t loops, int hw_opl3, vgm_write_fn write, void *ctx);

/* Execute commands until a wait, the end of the track, or 'max_cmds' commands.
 * Returns the wait in samples (> 0), or 0 if the track ended, failed, or the
 * command budget ran out (check e->state to tell them apart). */
uint32_t vgm_exec_run(vgm_exec_t *e, uint32_t max_cmds);

const char *vgm_xerr_str(vgm_xerr_t x);

#endif
