/* vgmload.c - see vgmload.h */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "zlib.h"
#include "core/vgmload.h"

static void set_err(char *err, unsigned errlen, const char *msg)
{
    if (errlen) {
        strncpy(err, msg, errlen - 1);
        err[errlen - 1] = '\0';
    }
}

int vgm_gunzip(const uint8_t *src, uint32_t srclen, uint32_t max_size,
               uint8_t **out, uint32_t *outlen, char *err, unsigned errlen)
{
    z_stream zs;
    uint32_t cap, isize;
    uint8_t *buf;
    int rc;

    *out = NULL;
    *outlen = 0;
    if (srclen < 18) {
        set_err(err, errlen, "gzip data too short");
        return -1;
    }
    /* ISIZE (size mod 2^32) from the trailer is the starting capacity; a
     * damaged or multi-member file can make it wrong, so the buffer still grows. */
    isize = (uint32_t)src[srclen - 4] | ((uint32_t)src[srclen - 3] << 8) |
            ((uint32_t)src[srclen - 2] << 16) | ((uint32_t)src[srclen - 1] << 24);
    cap = (isize >= 64 && isize <= max_size) ? isize : 64 * 1024;
    if (cap > max_size)
        cap = max_size;

    buf = malloc(cap);
    if (!buf) {
        set_err(err, errlen, "out of memory");
        return -1;
    }
    memset(&zs, 0, sizeof(zs));
    if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
        free(buf);
        set_err(err, errlen, "zlib init failed");
        return -1;
    }
    zs.next_in = (Bytef *)src;
    zs.avail_in = srclen;
    zs.next_out = buf;
    zs.avail_out = cap;

    for (;;) {
        rc = inflate(&zs, Z_NO_FLUSH);
        if (rc == Z_STREAM_END)
            break;
        if (rc == Z_BUF_ERROR && zs.avail_in == 0) {
            set_err(err, errlen, "compressed data is truncated");
            goto fail;
        }
        if (rc != Z_OK && rc != Z_BUF_ERROR) {
            set_err(err, errlen, rc == Z_MEM_ERROR ? "out of memory" : "compressed data is corrupt");
            goto fail;
        }
        if (zs.avail_out == 0) {
            uint32_t ncap = (cap > max_size / 2) ? max_size : cap * 2;
            uint8_t *nb;
            if (ncap <= cap) {
                set_err(err, errlen, "file exceeds the size limit");
                goto fail;
            }
            nb = realloc(buf, ncap);
            if (!nb) {
                set_err(err, errlen, "out of memory");
                goto fail;
            }
            buf = nb;
            zs.next_out = buf + cap;
            zs.avail_out = ncap - cap;
            cap = ncap;
        }
    }
    *outlen = (uint32_t)zs.total_out;
    inflateEnd(&zs);
    *out = buf;
    return 0;

fail:
    inflateEnd(&zs);
    free(buf);
    return -1;
}

int vgm_load(const char *path, uint32_t max_size, vgm_file_t *f, char *err, unsigned errlen)
{
    FILE *fp;
    long len;
    uint8_t *raw;

    memset(f, 0, sizeof(*f));
    fp = fopen(path, "rb");
    if (!fp) {
        set_err(err, errlen, "cannot open file");
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) != 0 || (len = ftell(fp)) < 0 || fseek(fp, 0, SEEK_SET) != 0) {
        fclose(fp);
        set_err(err, errlen, "cannot determine file size");
        return -1;
    }
    if (len == 0 || (unsigned long)len > max_size) {
        fclose(fp);
        set_err(err, errlen, len == 0 ? "file is empty" : "file exceeds the size limit");
        return -1;
    }
    raw = malloc((size_t)len);
    if (!raw) {
        fclose(fp);
        set_err(err, errlen, "out of memory");
        return -1;
    }
    if (fread(raw, 1, (size_t)len, fp) != (size_t)len) {
        fclose(fp);
        free(raw);
        set_err(err, errlen, "read error");
        return -1;
    }
    fclose(fp);
    f->file_size = (uint32_t)len;

    if (len >= 2 && raw[0] == 0x1F && raw[1] == 0x8B) {
        int rc = vgm_gunzip(raw, (uint32_t)len, max_size, &f->data, &f->size, err, errlen);
        free(raw);
        if (rc != 0)
            return -1;
        f->compressed = 1;
    } else {
        f->data = raw;
        f->size = (uint32_t)len;
    }
    return 0;
}

void vgm_unload(vgm_file_t *f)
{
    free(f->data);
    memset(f, 0, sizeof(*f));
}
