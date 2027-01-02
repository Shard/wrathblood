// The device, the table of handles, and errors that name the call they come from.
#include "gx.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- errors ----

// "call\nlabel\nwhy". wgpu-native reports on the thread that made the call, before the call returns.
static _Thread_local struct { const char *call; char label[96]; bool failed; char text[6000]; } now;

void gx_enter(const char *call, const uint8_t *label, size_t n) {
    now.call = call;
    if (n > sizeof now.label - 1) n = sizeof now.label - 1;
    for (size_t i = 0; i < n; i++) now.label[i] = label[i] < 32 ? ' ' : (char)label[i];
    now.label[n] = 0;
    now.failed = false;
}

// Only the first error of a call is kept: the ones after it follow from it.
void gx_fail(const char *format, ...) {
    if (now.failed) return;
    now.failed = true;
    int at = snprintf(now.text, sizeof now.text, "%s\n%s\n", now.call ? now.call : "gfx", now.label);
    if (at < 0 || (size_t)at >= sizeof now.text) return;
    va_list args;
    va_start(args, format);
    vsnprintf(now.text + at, sizeof now.text - (size_t)at, format, args);
    va_end(args);
}

void gx_add(const char *format, const char *more) {
    size_t at = strlen(now.text);
    while (at && now.text[at - 1] == '\n') at--;
    if (at + 2 < sizeof now.text) { now.text[at++] = ' '; snprintf(now.text + at, sizeof now.text - at, format, more); }
}

bool gx_failed(void) { return now.failed; }
// What went wrong, for a call that passes it on.
void gx_why(char *out, size_t cap) { snprintf(out, cap, "%s", now.failed ? now.text : ""); }

uint64_t gx_error(uint8_t *out, size_t cap) {
    size_t n = now.failed ? strlen(now.text) : 0;
    if (n > cap) n = cap;
    memcpy(out, now.text, n);
    return n;
}

static void on_error(WGPUDevice const *d, WGPUErrorType type, WGPUStringView m, void *u1, void *u2) {
    (void)d; (void)u1; (void)u2;
    const char *kind = type == WGPUErrorType_OutOfMemory ? "out of memory: " : type == WGPUErrorType_Internal ? "internal: " : "";
    gx_fail("%s%.*s", kind, (int)m.length, m.data ? m.data : "");
}

static void on_lost(WGPUDevice const *d, WGPUDeviceLostReason reason, WGPUStringView m, void *u1, void *u2) {
    (void)d; (void)u2;
    Gx *g = u1;
    if (reason == WGPUDeviceLostReason_Destroyed || reason == WGPUDeviceLostReason_CallbackCancelled) return;
    if (atomic_load(&g->lost)) return;
    snprintf(g->lost_why, sizeof g->lost_why, "%.*s", (int)m.length, m.data ? m.data : "");
    atomic_store(&g->lost, 1);
}

int32_t gx_lost(Gx *g, uint8_t *out, size_t cap, uint64_t *len) {
    int lost = atomic_load(&g->lost);
    size_t n = lost ? strlen(g->lost_why) : 0;
    if (n > cap) n = cap;
    memcpy(out, g->lost_why, n);
    *len = n;
    return lost;
}

// ---- handles ----

// Never the same twice in one process, whichever device: 36 bits last for 68 billion handles.
static atomic_uint_fast64_t serial = 1;

static uint32_t place(uint64_t id) { return (uint32_t)(id & 0xfffff); }

static GxSlot *at(Gx *g, uint32_t i) {
    GxSlot *b = atomic_load_explicit(&g->blocks[i / GX_BLOCK], memory_order_acquire);
    return b ? &b[i % GX_BLOCK] : NULL;
}

GxSlot *gx_find(Gx *g, uint64_t id, uint32_t kind) {
    if (id >> 56 != kind) return NULL;
    GxSlot *s = at(g, place(id));
    return s && atomic_load_explicit(&s->id, memory_order_acquire) == id ? s : NULL;
}

static const char *kinds[GX_KINDS] = {
    "?", "buffer", "texture", "view", "sampler", "shader", "layout", "group", "pipeline", "frame",
    "pass", "readback", "surface",
};

GxSlot *gx_slot(Gx *g, uint64_t id, uint32_t kind) {
    GxSlot *s = gx_find(g, id, kind);
    if (s) return s;
    uint64_t is = id >> 56;
    if (is != kind) gx_fail("this is a %s, not a %s", is < GX_KINDS ? kinds[is] : "?", kinds[kind]);
    else gx_fail("the %s was released, or belongs to another device", kinds[kind]);
    return NULL;
}

uint64_t gx_put(Gx *g, uint32_t kind, void *obj, GxSlot like) {
    pthread_mutex_lock(g->lock);
    uint32_t i;
    if (g->free) {
        i = g->free - 1;
        g->free = at(g, i)->next;
    } else {
        i = g->used;
        if (i % GX_BLOCK == 0) {
            GxSlot *b = i / GX_BLOCK < GX_BLOCKS ? calloc(GX_BLOCK, sizeof(GxSlot)) : NULL;
            if (!b) {
                pthread_mutex_unlock(g->lock);
                gx_fail("too many handles are alive");
                return 0;
            }
            atomic_store_explicit(&g->blocks[i / GX_BLOCK], b, memory_order_release);
        }
        g->used++;
    }
    GxSlot *s = at(g, i);
    s->obj = obj;
    s->view = like.view;
    s->size = like.size;
    s->w = like.w; s->h = like.h; s->layers = like.layers; s->mips = like.mips; s->format = like.format;
    s->map = like.map; s->aside = like.aside; s->readable = like.readable; s->window = like.window; s->stretch = like.stretch;
    uint64_t n = atomic_fetch_add(&serial, 1) & 0xfffffffffull;
    uint64_t id = (uint64_t)kind << 56 | n << 20 | i;
    atomic_store_explicit(&s->id, id, memory_order_release);
    atomic_fetch_add(&g->live[kind], 1);
    pthread_mutex_unlock(g->lock);
    return id;
}

void *gx_drop(Gx *g, uint64_t id, GxSlot *was) {
    uint32_t kind = (uint32_t)(id >> 56);
    pthread_mutex_lock(g->lock);
    GxSlot *s = kind < GX_KINDS ? gx_find(g, id, kind) : NULL;
    void *obj = NULL;
    if (s) {
        obj = s->obj;
        if (was) { was->view = s->view; was->obj = obj; was->stretch = s->stretch; }
        s->stretch = NULL;
        atomic_store_explicit(&s->id, 0, memory_order_release);
        s->obj = NULL;
        s->view = NULL;
        s->map = NULL;
        s->next = g->free;
        g->free = place(id) + 1;
        atomic_fetch_sub(&g->live[kind], 1);
    }
    pthread_mutex_unlock(g->lock);
    return obj;
}

static void free_object(Gx *g, uint32_t kind, void *obj, WGPUTextureView view) {
    switch (kind) {
    case GX_BUFFER: wgpuBufferRelease(obj); break;
    case GX_TEXTURE: if (view) wgpuTextureViewRelease(view); wgpuTextureRelease(obj); break;
    case GX_VIEW: wgpuTextureViewRelease(obj); break;
    case GX_SAMPLER: wgpuSamplerRelease(obj); break;
    case GX_SHADER: wgpuShaderModuleRelease(obj); break;
    case GX_LAYOUT: wgpuBindGroupLayoutRelease(obj); break;
    case GX_GROUP: wgpuBindGroupRelease(obj); break;
    case GX_PIPELINE: wgpuRenderPipelineRelease(obj); break;
    case GX_FRAME: gx_frame_forget(g, obj); break;
    case GX_READBACK: gx_readback_forget(obj); break;
    case GX_SURFACE: wgpuSurfaceUnconfigure(obj); wgpuSurfaceRelease(obj); break;
    default: break;                                    // a pass belongs to its frame
    }
}

// Freeing a texture takes 15 microseconds, and a place that is left behind has 1,700 of them. So between
// two frames no more than this are freed. The others wait, and each frame that is sent takes some along.
// Who sends no frames would never get rid of them: from here on they are freed at once.
#define MOST_WAITING 16384u

// Whether it waits now.
static bool put_off(Gx *g, uint32_t kind, void *obj, WGPUTextureView view) {
    if (kind != GX_BUFFER && kind != GX_TEXTURE && kind != GX_GROUP) return false;
    bool waits = false;
    pthread_mutex_lock(g->lock);
    if (g->freed < GX_AT_ONCE) g->freed++;
    else if (g->waiting < MOST_WAITING) {
        if (g->waiting == g->waiting_room) {
            uint32_t room = g->waiting_room ? g->waiting_room * 2 : 256;
            GxOld *more = realloc(g->old, room * sizeof *more);
            if (more) { g->old = more; g->waiting_room = room; }
        }
        if (g->waiting < g->waiting_room) { g->old[g->waiting++] = (GxOld){ obj, view, kind }; waits = true; }
    }
    pthread_mutex_unlock(g->lock);
    return waits;
}

// Frees up to `most` of those that wait.
void gx_free_some(Gx *g, uint32_t most) {
    pthread_mutex_lock(g->lock);
    g->freed = 0;
    pthread_mutex_unlock(g->lock);
    for (uint32_t i = 0; i < most; i++) {
        GxOld x = { 0 };
        pthread_mutex_lock(g->lock);
        if (g->waiting) { x = g->old[--g->waiting]; g->freed++; }
        pthread_mutex_unlock(g->lock);
        if (!x.obj) return;
        free_object(g, x.kind, x.obj, x.view);
    }
}

uint32_t gx_waiting(Gx *g) {
    pthread_mutex_lock(g->lock);
    uint32_t n = g->waiting;
    pthread_mutex_unlock(g->lock);
    return n;
}

// The card keeps what a submitted frame still reads, so this is safe right after submitting.
void gx_release(Gx *g, uint64_t id) {
    gx_enter("release", NULL, 0);
    GxSlot was = { 0 };
    uint32_t kind = (uint32_t)(id >> 56);
    void *obj = gx_drop(g, id, &was);
#ifndef __APPLE__
    gx_stretch_close(was.stretch);
#endif
    if (obj && !put_off(g, kind, obj, was.view)) free_object(g, kind, obj, was.view);
}

int32_t gx_alive(Gx *g, uint64_t id) {
    uint32_t kind = (uint32_t)(id >> 56);
    return kind && kind < GX_KINDS && gx_find(g, id, kind) != NULL;
}

uint32_t gx_live(Gx *g) {
    uint32_t n = 0;
    for (int k = 0; k < GX_KINDS; k++) n += atomic_load(&g->live[k]);
    return n;
}

// ---- how far the card is ----

static void unhold(GxDone *d) { if (atomic_fetch_sub(&d->holders, 1) == 1) free(d); }

static void on_done(WGPUQueueWorkDoneStatus s, WGPUStringView m, void *to, void *number) {
    (void)s; (void)m;
    GxDone *d = to;
    uint64_t n = (uint64_t)(uintptr_t)number, was = atomic_load(&d->done);
    while (was < n && !atomic_compare_exchange_weak(&d->done, &was, n)) {}
    unhold(d);
}

// The number is taken after the submit and before asking for word of its end. So of two threads at
// once, the higher number never ends before the work of the lower one.
uint64_t gx_sent(Gx *g) {
    uint64_t n = atomic_fetch_add(&g->sent, 1) + 1;
    atomic_fetch_add(&g->done->holders, 1);
    WGPUQueueWorkDoneCallbackInfo info = { .mode = WGPUCallbackMode_AllowSpontaneous, .callback = on_done, .userdata1 = g->done, .userdata2 = (void *)(uintptr_t)n };
    wgpuQueueOnSubmittedWorkDone(g->queue, info);
    return n;
}

int32_t gx_passed(Gx *g, uint64_t n, int32_t wait) {
    while (atomic_load(&g->done->done) < n) {
        wgpuDevicePoll(g->device, wait != 0, NULL);
        if (!wait || atomic_load(&g->lost)) break;
    }
    return atomic_load(&g->done->done) >= n;
}

// ---- the device ----

static void on_adapter(WGPURequestAdapterStatus s, WGPUAdapter a, WGPUStringView m, void *to, void *u) {
    (void)u;
    if (s == WGPURequestAdapterStatus_Success) *(WGPUAdapter *)to = a;
    else gx_fail("no graphics card: %.*s", (int)m.length, m.data ? m.data : "");
}

static void on_device(WGPURequestDeviceStatus s, WGPUDevice d, WGPUStringView m, void *to, void *u) {
    (void)u;
    if (s == WGPURequestDeviceStatus_Success) *(WGPUDevice *)to = d;
    else gx_fail("the graphics card refused: %.*s", (int)m.length, m.data ? m.data : "");
}

void gx_close(Gx *g) {
    if (!g) return;
    // In any order: wgpu counts references.
    for (uint32_t i = 0; i < g->used; i++) {
        uint64_t id = atomic_load(&at(g, i)->id);
        if (id) gx_release(g, id);
    }
    if (g->lock) gx_free_some(g, UINT32_MAX);
    free(g->old);
    if (g->loads) gx_loads_close(g);
    if (g->out) gx_out_close(g);
    if (g->queue) wgpuQueueRelease(g->queue);
    if (g->device) { wgpuDeviceDestroy(g->device); wgpuDeviceRelease(g->device); }
    if (g->adapter) wgpuAdapterRelease(g->adapter);
    if (g->instance) wgpuInstanceRelease(g->instance);
    for (uint32_t i = 0; i < GX_BLOCKS; i++) free(atomic_load(&g->blocks[i]));
    if (g->lock) { pthread_mutex_destroy(g->lock); free(g->lock); }
    if (g->done) unhold(g->done);
    free(g);
}

// The version tools/gfx-fetch brings: 29.0.1.1. Its structs are what this file was compiled for.
#define WANTED 0x1d000101u

// `apart`: as on a card with memory of its own, for tests.
Gx *gx_open(int32_t software, int32_t low_power, int32_t apart) {
    gx_enter("open", NULL, 0);
    if (wgpuGetVersion() != WANTED) {
        gx_fail("wgpu-native is version %08x, not %08x: run tools/gfx-fetch", wgpuGetVersion(), WANTED);
        return NULL;
    }
    Gx *g = calloc(1, sizeof *g);
    pthread_mutex_t *lock = calloc(1, sizeof *lock);
    GxDone *done = calloc(1, sizeof *done);
    if (!g || !lock || !done) { free(g); free(lock); free(done); gx_fail("out of memory"); return NULL; }
    atomic_store(&done->holders, 1);
    g->done = done;
    pthread_mutex_init(lock, NULL);
    g->lock = lock;
    WGPUInstanceExtras extras = { .chain = { .sType = (WGPUSType)WGPUSType_InstanceExtras }, .backends = WGPUInstanceBackend_Primary };
    WGPUInstanceDescriptor want = { .nextInChain = &extras.chain };
    g->instance = wgpuCreateInstance(&want);
    if (!g->instance) { gx_fail("no graphics system"); gx_close(g); return NULL; }
    WGPURequestAdapterOptions options = {
        .powerPreference = low_power ? WGPUPowerPreference_LowPower : WGPUPowerPreference_HighPerformance,
        .forceFallbackAdapter = software != 0,
    };
    WGPURequestAdapterCallbackInfo got = { .mode = WGPUCallbackMode_AllowSpontaneous, .callback = on_adapter, .userdata1 = &g->adapter };
    wgpuInstanceRequestAdapter(g->instance, &options, got);
    if (!g->adapter) { gx_fail("no graphics card"); gx_close(g); return NULL; }

    // All the card can do: texture arrays here go past the 256 layers every card must have.
    wgpuAdapterGetLimits(g->adapter, &g->limits);
    WGPULimits limits = g->limits;
    limits.nextInChain = NULL;
    WGPUFeatureName features[2];
    size_t wanted = 0;
    g->bc = wgpuAdapterHasFeature(g->adapter, WGPUFeatureName_TextureCompressionBC);
    if (g->bc) features[wanted++] = WGPUFeatureName_TextureCompressionBC;
    // On a Mac whose processor and card have the same memory, buffers are filled where they are. A
    // buffer's place never changes there, so it is mapped once and written to from then on.
    WGPUAdapterInfo info = { 0 };
    wgpuAdapterGetInfo(g->adapter, &info);
    snprintf(g->name, sizeof g->name, "%.*s", (int)info.device.length, info.device.data ? info.device.data : "");
    g->backend = info.backendType;
    WGPUFeatureName mappable = (WGPUFeatureName)WGPUNativeFeature_MappablePrimaryBuffers;
    g->shared = info.backendType == WGPUBackendType_Metal && info.adapterType == WGPUAdapterType_IntegratedGPU && wgpuAdapterHasFeature(g->adapter, mappable) && !apart;
    if (g->shared) features[wanted++] = mappable;
    wgpuAdapterInfoFreeMembers(info);
    WGPUDeviceDescriptor d = {
        .requiredFeatureCount = wanted,
        .requiredFeatures = features,
        .requiredLimits = &limits,
        .deviceLostCallbackInfo = { .mode = WGPUCallbackMode_AllowSpontaneous, .callback = on_lost, .userdata1 = g },
        .uncapturedErrorCallbackInfo = { .callback = on_error },
    };
    WGPURequestDeviceCallbackInfo made = { .mode = WGPUCallbackMode_AllowSpontaneous, .callback = on_device, .userdata1 = &g->device };
    wgpuAdapterRequestDevice(g->adapter, &d, made);
    if (!g->device) { gx_fail("no device"); gx_close(g); return NULL; }
    g->queue = wgpuDeviceGetQueue(g->device);
    if (g->shared && !gx_loads_open(g)) { gx_close(g); return NULL; }
    return g;
}

typedef struct {
    uint32_t backend, bc, shared, pad, max_side, max_layers;
    uint64_t max_buffer, max_storage;
} GxInfo;

uint64_t gx_info(Gx *g, GxInfo *out, uint8_t *name, size_t cap) {
    *out = (GxInfo){
        .backend = g->backend, .bc = g->bc, .shared = g->shared,
        .max_side = g->limits.maxTextureDimension2D, .max_layers = g->limits.maxTextureArrayLayers,
        .max_buffer = g->limits.maxBufferSize, .max_storage = g->limits.maxStorageBufferBindingSize,
    };
    size_t n = strlen(g->name);
    if (n > cap) n = cap;
    memcpy(name, g->name, n);
    return n;
}

// Hears from the card: readbacks become ready and lost devices are noticed. `wait`: until all that was submitted is done.
void gx_poll(Gx *g, int32_t wait) {
    gx_enter("poll", NULL, 0);
    wgpuDevicePoll(g->device, wait != 0, NULL);
}
