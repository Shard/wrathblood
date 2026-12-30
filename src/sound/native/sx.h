// What the package `sound` needs of the system: a speaker that takes samples, and somebody who reads MP3.
// Each system has its own out_*.c and mp3_*.c; ring.c is the same for all.
#pragma once
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define SX_RATE 48000u
// Frames in the ring: more than anybody ever wants ahead, and a power of two.
#define SX_RING 8192u

// One writer, the thread that mixes, and one reader, the system's own thread. Neither ever waits.
typedef struct {
    _Alignas(128) _Atomic uint64_t in;  // frames written
    _Alignas(128) _Atomic uint64_t out; // frames read
    _Alignas(128) float at[SX_RING * 2];
} sx_ring;

// What is known of a speaker. Laid out as `sound.RawSpeaker`.
typedef struct {
    uint64_t cycles;   // how often the system came for samples
    uint64_t late;     // how often there weren't enough
    uint64_t played;   // frames it got
    uint32_t filled;   // frames that wait in the ring
    uint32_t block;    // frames it takes at once
    uint32_t latency;  // frames between its hand and the air, as it says
    uint32_t lost;     // it is gone, or another one is the system's now: open again
} sx_speaker;

uint32_t sx_ring_filled(const sx_ring *r);
uint32_t sx_ring_push(sx_ring *r, const float *from, uint32_t frames);
uint32_t sx_ring_pull(sx_ring *r, float *to, uint32_t frames);
// So many of our frames, 48,000 a second, are `frames` of a device that takes `rate` a second.
uint32_t sx_ours(uint32_t frames, double rate);

// ---- called from Blood ----

// Opens number `device` of sx_device_name, or with 0 the one that the system uses now. In a `rehearsal`
// all is made ready as for real, but the device isn't started: a thread of ours comes for the samples as often as
// it would, and nothing is heard. 0 and `why` if there is none.
uint64_t sx_open(uint32_t device, int32_t rehearsal, uint8_t *why, size_t cap, uint64_t *len);
void sx_close(uint64_t s);
uint32_t sx_push(uint64_t s, const float *samples, size_t n);
void sx_look(uint64_t s, sx_speaker *to);
uint32_t sx_devices(void);
uint64_t sx_device_name(uint32_t i, uint8_t *to, size_t cap);
// This thread has something to do every `period` ns and mustn't be late. 0: no longer.
int32_t sx_hurry(uint64_t period);

// Takes a copy of the file. Then `sx_mp3_read` gives up to `n` samples of 16 bits, the channels in turn, and
// says how many frames these are: 0 at the end, less when it can't go on.
uint64_t sx_mp3_open(const uint8_t *file, size_t n, uint32_t *rate, uint32_t *channels);
int64_t sx_mp3_read(uint64_t s, int16_t *to, size_t n);
int32_t sx_mp3_rewind(uint64_t s);
void sx_mp3_close(uint64_t s);
