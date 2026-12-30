// Where the program and the card have the same memory: how textures are filled.
//
// wgpu's own way takes a new buffer from the system for each write and gives it back later, both on
// the thread that draws. A place has ten thousand such writes. Here they gather in chunks of a few
// megabytes that are used again. A chunk is copied by a submit of its own, on the thread that filled
// it, so that drawing never waits for what a loader brings.
#include "gx.h"
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <time.h>

#define CHUNK (8ull << 20)
#define MOST 8                       // so many chunks at most, unless the card is very far behind
#define REST 1000000000ull           // after so long without work the last ones go

typedef struct Chunk {
    struct Chunk *next;
    WGPUBuffer buffer;
    uint8_t *map;
    uint64_t size, used;
    uint64_t sent;                   // the submit that reads it
    atomic_uint writers;             // who still writes into it
    GxCopy *copies;
    uint64_t *from;
    uint32_t count, room;
} Chunk;

struct GxLoads {
    pthread_mutex_t lock;
    Chunk *open[2];                  // for the thread that draws, and for loaders
    Chunk *away;                     // what the card reads, or has read
    uint32_t chunks;
    atomic_uint sending;             // full ones that another thread is about to submit
    uint64_t used_at;
};

static uint64_t clock_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}

bool gx_loads_open(Gx *g) {
    g->loads = calloc(1, sizeof *g->loads);
    if (!g->loads) { gx_fail("out of memory"); return false; }
    pthread_mutex_init(&g->loads->lock, NULL);
    return true;
}

static void forget_copies(Chunk *c) {
    for (uint32_t i = 0; i < c->count; i++) wgpuTextureRelease(c->copies[i].to);
    c->count = 0;
    c->used = 0;
}

static void drop_chunk(Chunk *c) {
    if (!c) return;
    forget_copies(c);
    if (c->buffer) wgpuBufferRelease(c->buffer);
    free(c->copies);
    free(c->from);
    free(c);
}

void gx_loads_close(Gx *g) {
    GxLoads *l = g->loads;
    drop_chunk(l->open[0]);
    drop_chunk(l->open[1]);
    for (Chunk *c = l->away, *n; c; c = n) { n = c->next; drop_chunk(c); }
    pthread_mutex_destroy(&l->lock);
    free(l);
    g->loads = NULL;
}

// The buffer of a chunk is written to while wgpu believes that it isn't mapped. See core.c for why
// that is sound here; `sent` keeps the card and the program from using it at the same time.
static Chunk *make_chunk(Gx *g, uint64_t size) {
    Chunk *c = calloc(1, sizeof *c);
    if (!c) { gx_fail("out of memory"); return NULL; }
    WGPUBufferDescriptor d = { .label = gx_text("loads", 5), .size = size, .usage = WGPUBufferUsage_MapWrite | WGPUBufferUsage_CopySrc, .mappedAtCreation = 1 };
    c->buffer = wgpuDeviceCreateBuffer(g->device, &d);
    if (!gx_failed()) c->map = wgpuBufferGetMappedRange(c->buffer, 0, size);
    if (!c->map) { gx_fail("no memory to fill"); drop_chunk(c); return NULL; }
    wgpuBufferUnmap(c->buffer);
    c->size = size;
    return c;
}

// One that the card is done with, a new one, or the one that will be free first. The lock is held.
static Chunk *find_chunk(Gx *g, uint64_t size) {
    GxLoads *l = g->loads;
    for (int tries = 0;; tries++) {
        for (Chunk **p = &l->away; *p; p = &(*p)->next) {
            Chunk *c = *p;
            if (c->size < size || !gx_passed(g, c->sent, 0)) continue;
            *p = c->next;
            c->next = NULL;
            return c;
        }
        // Half a second: then the card is stuck, or all chunks are too small.
        if (l->chunks < MOST || size > CHUNK || tries > 2500) break;
        pthread_mutex_unlock(&l->lock);
        nanosleep(&(struct timespec){ .tv_nsec = 200000 }, NULL);
        pthread_mutex_lock(&l->lock);
    }
    Chunk *c = make_chunk(g, size > CHUNK ? size : CHUNK);
    if (c) l->chunks++;
    return c;
}

// What a chunk holds, as commands.
static WGPUCommandBuffer copies_of(Gx *g, Chunk *c) {
    while (atomic_load_explicit(&c->writers, memory_order_acquire)) sched_yield();
    WGPUCommandEncoderDescriptor d = { .label = gx_text("loads", 5) };
    WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(g->device, &d);
    for (uint32_t i = 0; i < c->count; i++) {
        GxCopy *q = &c->copies[i];
        WGPUTexelCopyBufferInfo from = { .buffer = c->buffer, .layout = { .offset = c->from[i], .bytesPerRow = q->row, .rowsPerImage = q->rows } };
        WGPUTexelCopyTextureInfo to = { .texture = q->to, .mipLevel = q->mip, .origin = q->at, .aspect = WGPUTextureAspect_All };
        wgpuCommandEncoderCopyBufferToTexture(e, &from, &to, &q->size);
    }
    WGPUCommandBuffer b = wgpuCommandEncoderFinish(e, NULL);
    wgpuCommandEncoderRelease(e);
    if (gx_failed()) { if (b) wgpuCommandBufferRelease(b); return NULL; }
    return b;
}

void gx_loads_took(Gx *g, void *chunk, uint64_t sent) {
    Chunk *c = chunk;
    forget_copies(c);
    pthread_mutex_lock(&g->loads->lock);
    c->sent = sent;
    c->next = g->loads->away;
    g->loads->away = c;
    pthread_mutex_unlock(&g->loads->lock);
}

static bool send_chunk(Gx *g, Chunk *c) {
    WGPUCommandBuffer b = copies_of(g, c);
    uint64_t n = 0;
    if (b) {
        wgpuQueueSubmit(g->queue, 1, &b);
        wgpuCommandBufferRelease(b);
        n = gx_sent(g);
    }
    gx_loads_took(g, c, n);
    return !gx_failed();
}

uint8_t *gx_loads_room(Gx *g, uint32_t aside, uint64_t size, const GxCopy *copy, void **chunk) {
    GxLoads *l = g->loads;
    uint32_t who = aside ? 1 : 0;
    pthread_mutex_lock(&l->lock);
    Chunk *c;
    while ((c = l->open[who]) && c->size - c->used < size) {
        l->open[who] = c->next;
        c->next = NULL;
        if (!c->count) { c->next = l->away; l->away = c; continue; }
        // Without the lock, or all others would wait for this submit.
        atomic_fetch_add(&l->sending, 1);
        pthread_mutex_unlock(&l->lock);
        send_chunk(g, c);
        atomic_fetch_sub(&l->sending, 1);
        pthread_mutex_lock(&l->lock);
    }
    if (!c) {
        c = find_chunk(g, size);
        if (!c) { pthread_mutex_unlock(&l->lock); return NULL; }
        // Another thread may have opened one meanwhile. Both are sent.
        c->next = l->open[who];
        l->open[who] = c;
    }
    if (c->count == c->room) {
        uint32_t room = c->room ? c->room * 2 : 256;
        GxCopy *a = realloc(c->copies, room * sizeof *a);
        if (a) c->copies = a;
        uint64_t *b = realloc(c->from, room * sizeof *b);
        if (b) c->from = b;
        if (!a || !b) { pthread_mutex_unlock(&l->lock); gx_fail("out of memory"); return NULL; }
        c->room = room;
    }
    c->from[c->count] = c->used;
    c->copies[c->count++] = *copy;
    wgpuTextureAddRef(copy->to);
    uint8_t *at = c->map + c->used;
    c->used += (size + 255) & ~255ull;
    if (c->used > c->size) c->used = c->size;
    atomic_fetch_add(&c->writers, 1);
    pthread_mutex_unlock(&l->lock);
    *chunk = c;
    return at;
}

void gx_loads_filled(Gx *g, void *chunk) {
    (void)g;
    atomic_fetch_sub_explicit(&((Chunk *)chunk)->writers, 1, memory_order_release);
}

static Chunk *take_open(GxLoads *l, int who) {
    pthread_mutex_lock(&l->lock);
    Chunk *c = l->open[who];
    // An empty one stays for the next.
    if (c && !c->count && !c->next) c = NULL;
    else if (c) l->open[who] = NULL;
    if (c) l->used_at = clock_ns();
    pthread_mutex_unlock(&l->lock);
    return c;
}

WGPUCommandBuffer gx_loads_take(Gx *g, void **chunk) {
    *chunk = NULL;
    Chunk *c = take_open(g->loads, 0);
    if (!c) return NULL;
    // More than one only when several threads fill textures for the one that draws.
    for (Chunk *q = c->next, *n; q; q = n) { n = q->next; q->next = NULL; send_chunk(g, q); }
    c->next = NULL;
    WGPUCommandBuffer b = copies_of(g, c);
    if (!b) { gx_loads_took(g, c, 0); return NULL; }
    *chunk = c;
    return b;
}

// Everything that loaders have put aside goes to the card. Call it when all of them are done.
int32_t gx_flush(Gx *g) {
    gx_enter("flush", NULL, 0);
    if (!g->shared) return true;                       // wgpu does it with the next submit
    for (Chunk *q = take_open(g->loads, 1), *n; q; q = n) { n = q->next; q->next = NULL; send_chunk(g, q); }
    while (atomic_load(&g->loads->sending)) sched_yield();
    return !gx_failed();
}

void gx_loads_rest(Gx *g) {
    GxLoads *l = g->loads;
    if (!l->chunks || clock_ns() - l->used_at < REST || pthread_mutex_trylock(&l->lock)) return;
    Chunk *gone = NULL;
    for (Chunk **p = &l->away; *p;) {
        Chunk *c = *p;
        if (atomic_load(&g->done->done) < c->sent) { p = &c->next; continue; }
        *p = c->next;
        c->next = gone;
        gone = c;
        l->chunks--;
    }
    for (int who = 0; who < 2; who++) {
        Chunk *c = l->open[who];
        if (c && !c->count && !c->next) { l->open[who] = NULL; c->next = gone; gone = c; l->chunks--; }
    }
    pthread_mutex_unlock(&l->lock);
    for (Chunk *n; gone; gone = n) { n = gone->next; drop_chunk(gone); }
}
