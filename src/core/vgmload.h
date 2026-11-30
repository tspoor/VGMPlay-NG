/*
 * vgmload.h - load a .vgm or .vgz file completely into RAM.
 *
 * Gzip input (magic 1F 8B) is inflated in memory with zlib; there is no
 * temporary file. Phase 1 loads the whole file before playback starts;
 * progressive decoding is a Phase 2 item (docs/ARCHITECTURE.md section 6.1).
 *
 * Foreground only (uses stdio and malloc).
 */
#ifndef VGM_CORE_VGMLOAD_H
#define VGM_CORE_VGMLOAD_H

#include <stdint.h>

#define VGM_LOAD_MAX_DEFAULT (32UL * 1024 * 1024)

typedef struct {
    uint8_t  *data;         /* uncompressed VGM, malloc'ed */
    uint32_t  size;
    uint32_t  file_size;    /* bytes on disk */
    int       compressed;
} vgm_file_t;

/* Returns 0 on success. On failure, err holds a short message. */
int  vgm_load(const char *path, uint32_t max_size, vgm_file_t *f, char *err, unsigned errlen);
void vgm_unload(vgm_file_t *f);

/* Inflate a gzip image held in memory. Exposed for tests. */
int  vgm_gunzip(const uint8_t *src, uint32_t srclen, uint32_t max_size,
                uint8_t **out, uint32_t *outlen, char *err, unsigned errlen);

#endif
