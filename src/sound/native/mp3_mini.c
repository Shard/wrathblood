// MP3 on Linux, read by minimp3 from a file in memory.
#ifndef __APPLE__
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_STDIO
#include "minimp3/minimp3_ex.h"
#include "sx.h"

typedef struct {
    uint8_t *file;
    mp3dec_ex_t dec;
} mp3;

void sx_mp3_close(uint64_t h) {
    mp3 *m = (mp3 *)(uintptr_t)h;
    if (!m) return;
    mp3dec_ex_close(&m->dec);
    free(m->file);
    free(m);
}

uint64_t sx_mp3_open(const uint8_t *file, size_t n, uint32_t *rate, uint32_t *channels) {
    if (n < 4) return 0;
    mp3 *m = calloc(1, sizeof *m);
    if (!m) return 0;
    m->file = malloc(n);
    if (!m->file) { free(m); return 0; }
    memcpy(m->file, file, n);
    if (mp3dec_ex_open_buf(&m->dec, m->file, n, MP3D_SEEK_TO_BYTE | MP3D_DO_NOT_SCAN) || m->dec.info.hz < 1000 || m->dec.info.channels < 1 || m->dec.info.channels > 2) {
        sx_mp3_close((uint64_t)(uintptr_t)m);
        return 0;
    }
    *rate = (uint32_t)m->dec.info.hz;
    *channels = (uint32_t)m->dec.info.channels;
    return (uint64_t)(uintptr_t)m;
}

int64_t sx_mp3_read(uint64_t h, int16_t *to, size_t n) {
    mp3 *m = (mp3 *)(uintptr_t)h;
    if (!m) return -1;
    size_t ch = (size_t)m->dec.info.channels, got = mp3dec_ex_read(&m->dec, to, n - n % ch);
    return got || !m->dec.last_error ? (int64_t)(got / ch) : -1;
}

int32_t sx_mp3_rewind(uint64_t h) {
    mp3 *m = (mp3 *)(uintptr_t)h;
    return m && !mp3dec_ex_seek(&m->dec, 0);
}
#endif
