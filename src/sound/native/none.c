// Where nobody has written a speaker and a reader of MP3 yet. The program runs on without sound; a WAV file
// can still be read, and mixed into a file.
#ifndef __APPLE__
#include "sx.h"
#include <string.h>

uint64_t sx_open(uint32_t device, int32_t rehearsal, uint8_t *why, size_t cap, uint64_t *len) {
    (void)device;
    (void)rehearsal;
    static const char text[] = "there is no speaker for this system yet";
    size_t n = sizeof text - 1 < cap ? sizeof text - 1 : cap;
    memcpy(why, text, n);
    *len = n;
    return 0;
}
void sx_close(uint64_t s) { (void)s; }
uint32_t sx_push(uint64_t s, const float *samples, size_t n) { (void)s; (void)samples; (void)n; return 0; }
void sx_look(uint64_t s, sx_speaker *to) { (void)s; memset(to, 0, sizeof *to); to->lost = 1; }
uint32_t sx_devices(void) { return 0; }
uint64_t sx_device_name(uint32_t i, uint8_t *to, size_t cap) { (void)i; (void)to; (void)cap; return 0; }
int32_t sx_hurry(uint64_t period) { (void)period; return 0; }
uint64_t sx_mp3_open(const uint8_t *file, size_t n, uint32_t *rate, uint32_t *channels) { (void)file; (void)n; (void)rate; (void)channels; return 0; }
int64_t sx_mp3_read(uint64_t s, int16_t *to, size_t n) { (void)s; (void)to; (void)n; return -1; }
int32_t sx_mp3_rewind(uint64_t s) { (void)s; return 0; }
void sx_mp3_close(uint64_t s) { (void)s; }
#endif
