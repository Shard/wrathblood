// Frames, passes, reading pictures back, and windows' surfaces.
#include "gx.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

// ---- reading back ----

// The card's rows are padded to 256 bytes. `state` is shared with the callback, which may run
// after the handle is gone: whoever is last frees it.
enum { IDLE, COPIED, MAPPING, READY, BROKEN };
typedef struct { WGPUBuffer buffer; uint32_t w, h, format, tight, row; atomic_int state, holders; } Readback;

static void unhold(Readback *r) {
    if (atomic_fetch_sub(&r->holders, 1) != 1) return;
    if (r->buffer) wgpuBufferRelease(r->buffer);
    free(r);
}

void gx_readback_forget(void *readback) { unhold(readback); }

uint64_t gx_readback(Gx *g, uint32_t w, uint32_t h, uint32_t format, const uint8_t *label, size_t n) {
    gx_enter("readback", label, n);
    uint32_t bytes, side;
    if (!gx_format(format, &bytes, &side) || side != 1) { gx_fail("format %u can't be read back", format); return 0; }
    if (!w || !h || w > g->limits.maxTextureDimension2D || h > g->limits.maxTextureDimension2D) { gx_fail("%ux%u is no size for a picture", w, h); return 0; }
    Readback *r = calloc(1, sizeof *r);
    if (!r) { gx_fail("out of memory"); return 0; }
    r->w = w; r->h = h; r->format = format; r->tight = w * bytes; r->row = (r->tight + 255) & ~255u;
    r->holders = 1;
    WGPUBufferDescriptor d = { .label = gx_text(label, n), .size = (uint64_t)r->row * h, .usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead };
    r->buffer = wgpuDeviceCreateBuffer(g->device, &d);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_READBACK, r, (GxSlot){ .w = w, .h = h, .format = format, .size = (uint64_t)r->tight * h });
    if (!id) unhold(r);
    return id;
}

static void on_map(WGPUMapAsyncStatus s, WGPUStringView m, void *to, void *u) {
    (void)m; (void)u;
    Readback *r = to;
    atomic_store(&r->state, s == WGPUMapAsyncStatus_Success ? READY : BROKEN);
    unhold(r);
}

// 1 when gx_take will work, 0 when not yet, -1 when it never will.
int32_t gx_ready(Gx *g, uint64_t readback, int32_t wait) {
    gx_enter("ready", NULL, 0);
    GxSlot *s = gx_slot(g, readback, GX_READBACK);
    if (!s) return -1;
    Readback *r = s->obj;
    int state = atomic_load(&r->state);
    while (state == MAPPING) {
        wgpuDevicePoll(g->device, wait != 0, NULL);
        state = atomic_load(&r->state);
        if (!wait || atomic_load(&g->lost)) break;
    }
    if (state == READY) return 1;
    if (state == MAPPING && !atomic_load(&g->lost)) return 0;
    gx_fail(atomic_load(&g->lost) ? "the graphics card is gone: %s" : state == BROKEN ? "the card refused to hand it over%s" : "nothing was copied into it%s", g->lost_why);
    return -1;
}

int32_t gx_take(Gx *g, uint64_t readback, uint8_t *out, size_t cap) {
    gx_enter("take", NULL, 0);
    GxSlot *s = gx_slot(g, readback, GX_READBACK);
    if (!s) return false;
    Readback *r = s->obj;
    if (atomic_load(&r->state) != READY) { gx_fail("the picture isn't ready"); return false; }
    if (cap < s->size) { gx_fail("the picture has %llu bytes, there is room for %zu", (unsigned long long)s->size, cap); return false; }
    const uint8_t *from = wgpuBufferGetConstMappedRange(r->buffer, 0, (size_t)r->row * r->h);
    if (!from) { gx_fail("the picture can't be reached"); return false; }
    for (uint32_t y = 0; y < r->h; y++) memcpy(out + (size_t)y * r->tight, from + (size_t)y * r->row, r->tight);
    wgpuBufferUnmap(r->buffer);
    atomic_store(&r->state, IDLE);
    return true;
}

// ---- frames ----

// Drawing calls don't fail one by one: the first thing that goes wrong is kept and told by gx_submit.
#define READS 16
typedef struct {
    WGPUCommandEncoder encoder;
    WGPURenderPassEncoder pass;                  // the open one
    uint64_t pass_id;
    char label[64], pass_label[64];
    char passes[300];                            // all of them, for errors that don't name one
    bool bad;
    char why[1000];
    Readback *reads[READS];
    uint32_t nreads;
} Frame;

static void spoil(Frame *f, const char *call, const char *why) {
    if (f->bad) return;
    f->bad = true;
    if (f->pass) snprintf(f->why, sizeof f->why, "%s in pass '%s': %s", call, f->pass_label, why);
    else snprintf(f->why, sizeof f->why, "%s: %s", call, why);
}

static void copy_label(char *to, size_t cap, const uint8_t *label, size_t n) {
    if (n > cap - 1) n = cap - 1;
    for (size_t i = 0; i < n; i++) to[i] = label[i] < 32 ? ' ' : (char)label[i];
    to[n] = 0;
}

void gx_frame_forget(Gx *g, void *frame) {
    Frame *f = frame;
    if (f->pass_id) gx_drop(g, f->pass_id, NULL);
    if (f->pass) wgpuRenderPassEncoderRelease(f->pass);
    if (f->encoder) wgpuCommandEncoderRelease(f->encoder);
    for (uint32_t i = 0; i < f->nreads; i++) { atomic_store(&f->reads[i]->state, IDLE); unhold(f->reads[i]); }
    free(f);
}

uint64_t gx_frame(Gx *g, const uint8_t *label, size_t n) {
    gx_enter("frame", label, n);
    Frame *f = calloc(1, sizeof *f);
    if (!f) { gx_fail("out of memory"); return 0; }
    copy_label(f->label, sizeof f->label, label, n);
    WGPUCommandEncoderDescriptor d = { .label = gx_text(label, n) };
    f->encoder = wgpuDeviceCreateCommandEncoder(g->device, &d);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_FRAME, f, (GxSlot){ 0 });
    if (!id) gx_frame_forget(g, f);
    return id;
}

typedef struct { uint64_t view, resolve; double clear[4]; uint32_t clears, stores; } GxColour;
typedef struct { uint64_t view; float clear; uint32_t clears, stores, reads; } GxDepth;

// A texture stands for the view of all of itself.
static WGPUTextureView view(Gx *g, uint64_t id) {
    GxSlot *s = gx_find(g, id, id >> 56 == GX_TEXTURE ? GX_TEXTURE : GX_VIEW);
    return !s ? NULL : id >> 56 == GX_TEXTURE ? s->view : s->obj;
}

// The returned pass is always a handle, even of a frame that went wrong: its calls do nothing then.
uint64_t gx_pass(Gx *g, uint64_t frame, const GxColour *colours, size_t nc, const GxDepth *depth, const uint8_t *label, size_t n) {
    gx_enter("pass", label, n);
    GxSlot *s = gx_slot(g, frame, GX_FRAME);
    if (!s) return 0;
    Frame *f = s->obj;
    if (f->pass_id) { spoil(f, "pass", "the pass before it was not ended"); gx_drop(g, f->pass_id, NULL); }
    WGPURenderPassColorAttachment c[8];
    if (nc > 8) { spoil(f, "pass", "more than 8 targets"); nc = 0; }
    for (size_t i = 0; i < nc; i++) {
        WGPUTextureView v = view(g, colours[i].view), to = colours[i].resolve ? view(g, colours[i].resolve) : NULL;
        if (!v || (colours[i].resolve && !to)) { spoil(f, "pass", "a target was released, or belongs to another device"); break; }
        c[i] = (WGPURenderPassColorAttachment){
            .view = v, .resolveTarget = to, .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
            .loadOp = colours[i].clears ? WGPULoadOp_Clear : WGPULoadOp_Load,
            .storeOp = colours[i].stores ? WGPUStoreOp_Store : WGPUStoreOp_Discard,
            .clearValue = { colours[i].clear[0], colours[i].clear[1], colours[i].clear[2], colours[i].clear[3] },
        };
    }
    WGPURenderPassDepthStencilAttachment z = { 0 };
    if (depth->view) {
        z.view = view(g, depth->view);
        if (!z.view) spoil(f, "pass", "the depth target was released, or belongs to another device");
        if (depth->reads) {
            z.depthReadOnly = 1;
        } else {
            z.depthLoadOp = depth->clears ? WGPULoadOp_Clear : WGPULoadOp_Load;
            z.depthStoreOp = depth->stores ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
            z.depthClearValue = depth->clear;
        }
    }
    if (!f->bad) {
        WGPURenderPassDescriptor d = { .label = gx_text(label, n), .colorAttachmentCount = nc, .colorAttachments = c, .depthStencilAttachment = depth->view ? &z : NULL };
        f->pass = wgpuCommandEncoderBeginRenderPass(f->encoder, &d);
        copy_label(f->pass_label, sizeof f->pass_label, label, n);
        size_t at = strlen(f->passes);
        snprintf(f->passes + at, sizeof f->passes - at, "%s'%s'", at ? ", " : "", f->pass_label);
    }
    f->pass_id = gx_put(g, GX_PASS, f, (GxSlot){ 0 });
    return f->pass_id;
}

// The frame of an open pass, or NULL when there is nothing to draw into.
static Frame *drawing(Gx *g, uint64_t pass) {
    GxSlot *s = gx_find(g, pass, GX_PASS);
    Frame *f = s ? s->obj : NULL;
    return f && f->pass && !f->bad ? f : NULL;
}

static void *object(Gx *g, Frame *f, uint64_t id, uint32_t kind, const char *call) {
    GxSlot *s = gx_find(g, id, kind);
    if (s) return s->obj;
    spoil(f, call, id >> 56 == kind ? "it was released, or belongs to another device" : "this is another kind of handle");
    return NULL;
}

void gx_set_pipeline(Gx *g, uint64_t pass, uint64_t pipeline) {
    Frame *f = drawing(g, pass);
    void *x = f ? object(g, f, pipeline, GX_PIPELINE, "pipeline") : NULL;
    if (x) wgpuRenderPassEncoderSetPipeline(f->pass, x);
}

void gx_set_group(Gx *g, uint64_t pass, uint32_t at, uint64_t group, const uint32_t *offsets, size_t n) {
    Frame *f = drawing(g, pass);
    void *x = f ? object(g, f, group, GX_GROUP, "bind") : NULL;
    if (x) wgpuRenderPassEncoderSetBindGroup(f->pass, at, x, n, offsets);
}

void gx_set_vertices(Gx *g, uint64_t pass, uint32_t at, uint64_t buffer, uint64_t offset) {
    Frame *f = drawing(g, pass);
    void *x = f ? object(g, f, buffer, GX_BUFFER, "vertices") : NULL;
    if (x) wgpuRenderPassEncoderSetVertexBuffer(f->pass, at, x, offset, WGPU_WHOLE_SIZE);
}

void gx_set_indices(Gx *g, uint64_t pass, uint64_t buffer, uint32_t wide, uint64_t offset) {
    Frame *f = drawing(g, pass);
    void *x = f ? object(g, f, buffer, GX_BUFFER, "indices") : NULL;
    if (x) wgpuRenderPassEncoderSetIndexBuffer(f->pass, x, wide ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16, offset, WGPU_WHOLE_SIZE);
}

void gx_set_viewport(Gx *g, uint64_t pass, float x, float y, float w, float h, float near, float far) {
    Frame *f = drawing(g, pass);
    if (f) wgpuRenderPassEncoderSetViewport(f->pass, x, y, w, h, near, far);
}

void gx_set_scissor(Gx *g, uint64_t pass, uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    Frame *f = drawing(g, pass);
    if (f) wgpuRenderPassEncoderSetScissorRect(f->pass, x, y, w, h);
}

void gx_draw(Gx *g, uint64_t pass, uint32_t vertices, uint32_t instances, uint32_t first, uint32_t first_instance) {
    Frame *f = drawing(g, pass);
    if (f) wgpuRenderPassEncoderDraw(f->pass, vertices, instances, first, first_instance);
}

void gx_draw_indexed(Gx *g, uint64_t pass, uint32_t indices, uint32_t instances, uint32_t first, int32_t base, uint32_t first_instance) {
    Frame *f = drawing(g, pass);
    if (f) wgpuRenderPassEncoderDrawIndexed(f->pass, indices, instances, first, base, first_instance);
}

static void end(Gx *g, Frame *f) {
    if (f->pass) {
        wgpuRenderPassEncoderEnd(f->pass);
        wgpuRenderPassEncoderRelease(f->pass);
        f->pass = NULL;
    }
    gx_drop(g, f->pass_id, NULL);
    f->pass_id = 0;
}

void gx_end(Gx *g, uint64_t pass) {
    GxSlot *s = gx_find(g, pass, GX_PASS);
    if (!s) return;
    Frame *f = s->obj;
    gx_enter("end", (const uint8_t *)f->pass_label, strlen(f->pass_label));
    end(g, f);
}

void gx_copy_out(Gx *g, uint64_t frame, uint64_t texture, uint32_t layer, uint32_t mip, uint64_t readback) {
    GxSlot *s = gx_find(g, frame, GX_FRAME);
    if (!s) return;
    Frame *f = s->obj;
    if (f->pass) spoil(f, "copy_out", "a pass is still open");
    GxSlot *t = gx_find(g, texture, GX_TEXTURE), *b = gx_find(g, readback, GX_READBACK);
    if (!t || !b) spoil(f, "copy_out", "the texture or the readback was released");
    if (f->bad) return;
    Readback *r = b->obj;
    uint32_t w = mip < 32 ? t->w >> mip : 0, h = mip < 32 ? t->h >> mip : 0;
    if (r->w != (w ? w : 1) || r->h != (h ? h : 1) || r->format != t->format) { spoil(f, "copy_out", "the readback has another size or format than the texture"); return; }
    if (atomic_load(&r->state) != IDLE && atomic_load(&r->state) != BROKEN) { spoil(f, "copy_out", "the readback still holds a picture nobody took"); return; }
    if (f->nreads == READS) { spoil(f, "copy_out", "too many readbacks in one frame"); return; }
    WGPUTexelCopyTextureInfo from = { .texture = t->obj, .mipLevel = mip, .origin = { 0, 0, layer }, .aspect = WGPUTextureAspect_All };
    WGPUTexelCopyBufferInfo to = { .layout = { .bytesPerRow = r->row, .rowsPerImage = r->h }, .buffer = r->buffer };
    WGPUExtent3D size = { r->w, r->h, 1 };
    wgpuCommandEncoderCopyTextureToBuffer(f->encoder, &from, &to, &size);
    atomic_store(&r->state, COPIED);
    atomic_fetch_add(&r->holders, 1);
    f->reads[f->nreads++] = r;
}

void gx_copy_texture(Gx *g, uint64_t frame, uint64_t from, uint64_t to) {
    GxSlot *s = gx_find(g, frame, GX_FRAME);
    if (!s) return;
    Frame *f = s->obj;
    if (f->pass) spoil(f, "copy_texture", "a pass is still open");
    GxSlot *a = gx_find(g, from, GX_TEXTURE), *b = gx_find(g, to, GX_TEXTURE);
    if (!a || !b) spoil(f, "copy_texture", "a texture was released, or belongs to another device");
    if (f->bad) return;
    WGPUTexelCopyTextureInfo x = { .texture = a->obj, .aspect = WGPUTextureAspect_All }, y = { .texture = b->obj, .aspect = WGPUTextureAspect_All };
    WGPUExtent3D size = { a->w, a->h, a->layers };
    wgpuCommandEncoderCopyTextureToTexture(f->encoder, &x, &y, &size);
}

// The frame is gone afterwards, whatever comes of it.
int32_t gx_submit(Gx *g, uint64_t frame) {
    GxSlot *s = gx_find(g, frame, GX_FRAME);
    gx_enter("submit", NULL, 0);
    if (!s) { gx_fail("this frame was submitted already"); return false; }
    Frame *f = s->obj;
    gx_enter("submit", (const uint8_t *)f->label, strlen(f->label));
    if (f->pass_id) {
        if (f->pass) spoil(f, "end", "it was never called");
        end(g, f);
    }
    gx_drop(g, frame, NULL);
    if (f->bad) { gx_fail("%s", f->why); gx_frame_forget(g, f); return false; }
    WGPUCommandBuffer c = wgpuCommandEncoderFinish(f->encoder, NULL);
    // Finishing is where wgpu tells what was wrong with the passes. Submitting such a thing would end the process.
    if (!gx_failed()) wgpuQueueSubmit(g->queue, 1, &c);
    if (c) wgpuCommandBufferRelease(c);
    if (!gx_failed()) {
        for (uint32_t i = 0; i < f->nreads; i++) {
            Readback *r = f->reads[i];
            atomic_store(&r->state, MAPPING);
            // The frame's hold on it passes to the callback.
            WGPUBufferMapCallbackInfo info = { .mode = WGPUCallbackMode_AllowSpontaneous, .callback = on_map, .userdata1 = r };
            wgpuBufferMapAsync(r->buffer, WGPUMapMode_Read, 0, (size_t)r->row * r->h, info);
        }
        f->nreads = 0;
    }
    bool good = !gx_failed();
    if (!good && f->passes[0]) gx_add("(the frame's passes: %s)", f->passes);
    gx_frame_forget(g, f);
    return good;
}

// ---- windows ----

uint64_t gx_surface(Gx *g, uint64_t window) {
    gx_enter("surface", NULL, 0);
    void *layer = gx_window_layer(window);
    if (!layer) { gx_fail("the window has no layer to draw into"); return 0; }
    WGPUSurfaceSourceMetalLayer metal = { .chain = { .sType = WGPUSType_SurfaceSourceMetalLayer }, .layer = layer };
    WGPUSurfaceDescriptor d = { .nextInChain = &metal.chain };
    WGPUSurface x = wgpuInstanceCreateSurface(g->instance, &d);
    if (!x) gx_fail("the system refused");
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_SURFACE, x, (GxSlot){ 0 });
    if (!id && x) wgpuSurfaceRelease(x);
    return id;
}

// Say how large the pictures are, at the start and whenever the window's size changes.
int32_t gx_surface_set(Gx *g, uint64_t surface, uint32_t w, uint32_t h, uint32_t format, int32_t sync, int32_t readable) {
    gx_enter("surface_set", NULL, 0);
    GxSlot *s = gx_slot(g, surface, GX_SURFACE);
    if (!s) return false;
    if (!w || !h || w > g->limits.maxTextureDimension2D || h > g->limits.maxTextureDimension2D) { gx_fail("%ux%u is no size for a window", w, h); return false; }
    WGPUSurfaceCapabilities can = { 0 };
    if (wgpuSurfaceGetCapabilities(s->obj, g->adapter, &can) != WGPUStatus_Success) { gx_fail("this card can't draw into this window"); return false; }
    bool known = false, free_running = false;
    for (size_t i = 0; i < can.formatCount; i++) known |= can.formats[i] == format;
    for (size_t i = 0; i < can.presentModeCount; i++) free_running |= can.presentModes[i] == WGPUPresentMode_Immediate;
    WGPUTextureUsage usage = WGPUTextureUsage_RenderAttachment | (readable ? WGPUTextureUsage_CopySrc : 0);
    bool usable = (can.usages & usage) == usage;
    wgpuSurfaceCapabilitiesFreeMembers(can);
    if (!known) { gx_fail("the window doesn't take format %u", format); return false; }
    if (!usable) { gx_fail("the window's pictures can't be read back here"); return false; }
    WGPUSurfaceConfiguration c = {
        .device = g->device, .format = format, .usage = usage, .width = w, .height = h, .alphaMode = WGPUCompositeAlphaMode_Auto,
        .presentMode = sync || !free_running ? WGPUPresentMode_Fifo : WGPUPresentMode_Immediate,
    };
    wgpuSurfaceConfigure(s->obj, &c);
    if (gx_failed()) return false;
    s->w = w; s->h = h; s->format = format;
    return true;
}

// The next picture, as a texture to draw into. 0 with no error: draw nothing now, the window is
// hidden or in motion. `again`: call gx_surface_set before the next one.
uint64_t gx_surface_next(Gx *g, uint64_t surface, int32_t *again) {
    gx_enter("surface_next", NULL, 0);
    *again = 0;
    GxSlot *s = gx_slot(g, surface, GX_SURFACE);
    if (!s) return 0;
    if (!s->w) { gx_fail("surface_set was not called"); return 0; }
    WGPUSurfaceTexture t = { 0 };
    wgpuSurfaceGetCurrentTexture(s->obj, &t);
    bool good = t.status == WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal || t.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal;
    *again = t.status == WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal || t.status == WGPUSurfaceGetCurrentTextureStatus_Outdated || t.status == WGPUSurfaceGetCurrentTextureStatus_Lost;
    if (!good || !t.texture) { if (t.texture) wgpuTextureRelease(t.texture); return 0; }
    WGPUTextureView v = wgpuTextureCreateView(t.texture, NULL);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_TEXTURE, t.texture, (GxSlot){ .view = v, .w = wgpuTextureGetWidth(t.texture), .h = wgpuTextureGetHeight(t.texture), .layers = 1, .mips = 1, .format = s->format });
    if (!id) { if (v) wgpuTextureViewRelease(v); wgpuTextureRelease(t.texture); }
    return id;
}

// Shows the picture and lets it go.
int32_t gx_surface_show(Gx *g, uint64_t surface, uint64_t picture) {
    gx_enter("surface_show", NULL, 0);
    GxSlot *s = gx_slot(g, surface, GX_SURFACE), *p = gx_slot(g, picture, GX_TEXTURE);
    if (!s || !p) return false;
    wgpuSurfacePresent(s->obj);
    GxSlot was = { 0 };
    void *t = gx_drop(g, picture, &was);
    if (t) { if (was.view) wgpuTextureViewRelease(was.view); wgpuTextureRelease(t); }
    return !gx_failed();
}
