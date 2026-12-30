#include "sx.h"
#include <string.h>

uint32_t sx_ring_filled(const sx_ring *r) {
    uint64_t out = atomic_load_explicit(&((sx_ring *)r)->out, memory_order_acquire);
    uint64_t in = atomic_load_explicit(&((sx_ring *)r)->in, memory_order_acquire);
    return (uint32_t)(in - out);
}

uint32_t sx_ring_push(sx_ring *r, const float *from, uint32_t frames) {
    uint64_t in = atomic_load_explicit(&r->in, memory_order_relaxed);
    uint64_t out = atomic_load_explicit(&r->out, memory_order_acquire);
    uint32_t room = SX_RING - (uint32_t)(in - out);
    if (frames > room) frames = room;
    uint32_t at = (uint32_t)(in % SX_RING);
    uint32_t first = frames < SX_RING - at ? frames : SX_RING - at;
    memcpy(r->at + at * 2, from, first * 2 * sizeof(float));
    memcpy(r->at, from + first * 2, (frames - first) * 2 * sizeof(float));
    atomic_store_explicit(&r->in, in + frames, memory_order_release);
    return frames;
}

uint32_t sx_ring_pull(sx_ring *r, float *to, uint32_t frames) {
    uint64_t out = atomic_load_explicit(&r->out, memory_order_relaxed);
    uint64_t in = atomic_load_explicit(&r->in, memory_order_acquire);
    uint32_t have = (uint32_t)(in - out);
    if (frames > have) frames = have;
    uint32_t at = (uint32_t)(out % SX_RING);
    uint32_t first = frames < SX_RING - at ? frames : SX_RING - at;
    memcpy(to, r->at + at * 2, first * 2 * sizeof(float));
    memcpy(to + first * 2, r->at, (frames - first) * 2 * sizeof(float));
    atomic_store_explicit(&r->out, out + frames, memory_order_release);
    return frames;
}

uint32_t sx_ours(uint32_t frames, double rate) {
    if (!(rate >= 1000 && rate <= 1e6)) return frames;
    double n = frames * (SX_RATE / rate);
    uint32_t whole = (uint32_t)n;
    return whole < n ? whole + 1 : whole;
}
