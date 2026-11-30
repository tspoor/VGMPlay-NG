/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Toshio Spoor */
/* vgmload.c - see vgmload.h */
#include <stdlib.h>
#include <string.h>
#include "zlib.h"
#include "core/vgmload.h"

static int fail(vgm_file_t *f, const char *msg)
{
    strncpy(f->err, msg, sizeof(f->err) - 1);
    f->err[sizeof(f->err) - 1] = '\0';
    f->state = VGM_LD_ERROR;
    if (f->fp) {
        fclose(f->fp);
        f->fp = NULL;
    }
    return -1;
}

int vgm_load_open(vgm_file_t *f, const char *path, uint32_t max_size)
{
    long len;
    uint8_t magic[2], trailer[4];

    memset(f, 0, sizeof(*f));
    f->fp = fopen(path, "rb");
    if (!f->fp)
        return fail(f, "cannot open file");
    if (fseek(f->fp, 0, SEEK_END) != 0 || (len = ftell(f->fp)) < 0)
        return fail(f, "cannot determine file size");
    if (len == 0)
        return fail(f, "file is empty");
    if ((unsigned long)len > max_size)
        return fail(f, "file exceeds the size limit");
    f->file_size = (uint32_t)len;

    if (fseek(f->fp, 0, SEEK_SET) != 0 || fread(magic, 1, 2, f->fp) != (len >= 2 ? 2u : 1u))
        return fail(f, "read error");
    f->compressed = (len >= 2 && magic[0] == 0x1F && magic[1] == 0x8B);

    if (f->compressed) {
        z_stream *zs;
        if (len < 18)
            return fail(f, "compressed data is truncated");
        if (fseek(f->fp, len - 4, SEEK_SET) != 0 || fread(trailer, 1, 4, f->fp) != 4)
            return fail(f, "read error");
        f->size = (uint32_t)trailer[0] | ((uint32_t)trailer[1] << 8) |
                  ((uint32_t)trailer[2] << 16) | ((uint32_t)trailer[3] << 24);
        if (f->size == 0)
            return fail(f, "compressed file is empty");
        if (f->size > max_size)
            return fail(f, "gzip size field is invalid, or the file exceeds the size limit");
        f->zs = zs = calloc(1, sizeof(z_stream));
        f->in = malloc(VGM_LOAD_CHUNK);
        if (!zs || !f->in)
            return fail(f, "out of memory");
        if (inflateInit2(zs, 16 + MAX_WBITS) != Z_OK) {
            free(zs);
            f->zs = NULL;
            return fail(f, "zlib init failed");
        }
    } else {
        f->size = f->file_size;
    }
    if (fseek(f->fp, 0, SEEK_SET) != 0)
        return fail(f, "seek error");
    f->data = malloc(f->size);
    if (!f->data)
        return fail(f, "out of memory");
    f->state = VGM_LD_LOADING;
    return 0;
}

int vgm_load_step(vgm_file_t *f, uint32_t chunk)
{
    if (f->state != VGM_LD_LOADING)
        return f->state;

    if (!f->compressed) {
        uint32_t n = f->size - f->valid;
        if (n > chunk)
            n = chunk;
        if (fread(f->data + f->valid, 1, n, f->fp) != n)
            { fail(f, "read error"); return VGM_LD_ERROR; }
        f->valid += n;
        f->file_read = f->valid;
    } else {
        z_stream *zs = f->zs;
        uint32_t n = f->file_size - f->file_read;
        int rc = Z_OK;
        if (n > chunk)
            n = chunk;
        if (n > VGM_LOAD_CHUNK)
            n = VGM_LOAD_CHUNK;
        if (n == 0)
            { fail(f, "compressed data is truncated"); return VGM_LD_ERROR; }
        if (fread(f->in, 1, n, f->fp) != n)
            { fail(f, "read error"); return VGM_LD_ERROR; }
        f->file_read += n;
        zs->next_in = f->in;
        zs->avail_in = n;
        while (zs->avail_in > 0) {
            uint8_t spare;
            int full = (f->valid == f->size);
            /* When the buffer is full, the gzip trailer may still be pending:
             * offer one spare byte. Any data written there is an overflow. */
            zs->next_out = full ? &spare : f->data + f->valid;
            zs->avail_out = full ? 1 : f->size - f->valid;
            rc = inflate(zs, Z_NO_FLUSH);
            if (full) {
                if (zs->avail_out == 0) {
                    rc = Z_BUF_ERROR;
                    break;
                }
            } else {
                f->valid = f->size - zs->avail_out;
            }
            if (rc != Z_OK)
                break;
        }
        if (rc == Z_STREAM_END) {
            if (f->valid != f->size)
                { fail(f, "uncompressed size does not match the gzip trailer"); return VGM_LD_ERROR; }
        } else if (rc == Z_BUF_ERROR && f->valid == f->size && zs->avail_out == 0) {
            { fail(f, "uncompressed size does not match the gzip trailer"); return VGM_LD_ERROR; }
        } else if (rc != Z_OK && rc != Z_BUF_ERROR) {
            { fail(f, rc == Z_MEM_ERROR ? "out of memory" : "compressed data is corrupt"); return VGM_LD_ERROR; }
        } else if (f->file_read == f->file_size) {
            { fail(f, "compressed data is truncated"); return VGM_LD_ERROR; }
        }
        if (rc != Z_STREAM_END)
            return f->state;
    }
    if (f->valid == f->size) {
        f->state = VGM_LD_DONE;
        fclose(f->fp);
        f->fp = NULL;
        if (f->zs) {
            inflateEnd(f->zs);
            free(f->zs);
            f->zs = NULL;
        }
        free(f->in);
        f->in = NULL;
    }
    return f->state;
}

void vgm_unload(vgm_file_t *f)
{
    if (f->fp)
        fclose(f->fp);
    if (f->zs) {
        inflateEnd(f->zs);
        free(f->zs);
    }
    free(f->in);
    free(f->data);
    memset(f, 0, sizeof(*f));
}

int vgm_load(const char *path, uint32_t max_size, vgm_file_t *f, char *err, unsigned errlen)
{
    if (vgm_load_open(f, path, max_size) == 0)
        while (vgm_load_step(f, 1024 * 1024) == VGM_LD_LOADING)
            ;
    if (f->state == VGM_LD_DONE)
        return 0;
    if (errlen) {
        strncpy(err, f->err, errlen - 1);
        err[errlen - 1] = '\0';
    }
    vgm_unload(f);
    return -1;
}
