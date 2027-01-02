// What the C files of gfx share. The calls Blood makes are declared in gpu.blood; the structs with
// a Gx name are its @repr(C) twins and must keep their order.
//
// Everything Blood holds is a handle: kind, a number no other handle ever had, and a place in the
// device's table. A handle that was released, or never was one, is reported and changes nothing.
#ifndef GX_H
#define GX_H
#if !__has_include("webgpu/webgpu.h")
#error "wgpu-native is missing: run tools/gfx-fetch"
#endif
#include "webgpu/webgpu.h"
#include "webgpu/wgpu.h"
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    GX_BUFFER = 1, GX_TEXTURE, GX_VIEW, GX_SAMPLER, GX_SHADER, GX_LAYOUT, GX_GROUP, GX_PIPELINE,
    GX_FRAME, GX_PASS, GX_READBACK, GX_SURFACE, GX_KINDS
};

typedef struct {
    _Atomic uint64_t id;             // the handle, 0 while the place is free
    void *obj;                       // the WGPU object, or this file's own struct for frames and readbacks
    WGPUTextureView view;            // a texture's view of all of itself
    uint64_t size;                   // a buffer's bytes
    uint32_t w, h, layers, mips, format;
    uint32_t next;                   // the next free place
    uint8_t *map;                    // where the program writes a buffer that it shares with the card
    uint32_t aside;                  // a texture that a loader fills
    uint64_t window;                 // a surface's
    struct GxStretch *stretch;       // a surface's, where the system doesn't stretch: see stretch.c
    bool readable;                   // a texture whose bytes a shader may read: see draw.c
} GxSlot;

#define GX_BLOCK 1024u               // places in a block; blocks never move, so finding one takes no lock
#define GX_BLOCKS 1024u

// How far the card has come. It outlives the device, since callbacks may come late.
typedef struct { _Atomic uint64_t done; atomic_int holders; } GxDone;
typedef struct GxLoads GxLoads;
// Released, but not freed yet.
typedef struct { void *obj; WGPUTextureView view; uint32_t kind; } GxOld;

typedef struct Gx {
    WGPUInstance instance;
    WGPUAdapter adapter;
    WGPUDevice device;
    WGPUQueue queue;
    bool bc;
    WGPULimits limits;
    char name[128];
    uint32_t backend;
    atomic_int lost;
    char lost_why[512];
    void *lock;                      // for making and releasing handles
    _Atomic(GxSlot *) blocks[GX_BLOCKS];
    uint32_t used, free;             // places ever used; the first free one, plus 1
    atomic_uint live[GX_KINDS];
    GxOld *old;                      // see gx_release
    uint32_t waiting, waiting_room, freed;   // how many wait; how many were freed since the last frame
    bool shared;                     // the program and the card see the same memory: see load.c
    _Atomic uint64_t sent;           // how often something was submitted
    GxDone *done;
    GxLoads *loads;
    void *out;                       // draw.c's pipelines for reading back
} Gx;

// Errors belong to the thread that made the call. `enter` starts a call and forgets the last error.
void gx_enter(const char *call, const uint8_t *label, size_t label_len);
void gx_fail(const char *format, ...) __attribute__((format(printf, 1, 2)));
void gx_add(const char *format, const char *more);   // to the error that is there
bool gx_failed(void);
void gx_why(char *out, size_t cap);

uint64_t gx_put(Gx *g, uint32_t kind, void *obj, GxSlot like);
GxSlot *gx_slot(Gx *g, uint64_t id, uint32_t kind);   // NULL and an error when it isn't one
GxSlot *gx_find(Gx *g, uint64_t id, uint32_t kind);   // NULL and no error
void *gx_drop(Gx *g, uint64_t id, GxSlot *was);       // forget the handle; `was` gets what it held

void gx_frame_forget(Gx *g, void *frame);             // free a frame or a readback nobody submitted
void gx_readback_forget(void *readback);

// Call it right after each submit. Returns the submit's number, which gx_passed asks for.
#define GX_AT_ONCE 48u              // how many released objects are freed between two frames
void gx_free_some(Gx *g, uint32_t most);
uint64_t gx_sent(Gx *g);
int32_t gx_passed(Gx *g, uint64_t number, int32_t wait);

// load.c: memory that the program fills and the card copies from.
bool gx_loads_open(Gx *g);
void gx_loads_close(Gx *g);
// Room for `size` bytes, which will become this copy. NULL and an error if there is none. Call gx_loads_filled when they are there.
typedef struct { WGPUTexture to; WGPUOrigin3D at; WGPUExtent3D size; uint32_t mip, row, rows; } GxCopy;
uint8_t *gx_loads_room(Gx *g, uint32_t aside, uint64_t size, const GxCopy *copy, void **chunk);
void gx_loads_filled(Gx *g, void *chunk);
// What was put aside for the drawing thread, as commands to submit first, or NULL. Then say how it went.
WGPUCommandBuffer gx_loads_take(Gx *g, void **chunk);
void gx_loads_took(Gx *g, void *chunk, uint64_t sent);
void gx_loads_rest(Gx *g);           // lets go of memory that has not been used for some time

void gx_out_close(Gx *g);

static inline WGPUStringView gx_text(const void *s, size_t n) {
    return (WGPUStringView){ .data = (const char *)s, .length = s ? n : 0 };
}

// A target that no pass keeps and that takes no memory. The header has 0x20 for it, which this version of
// wgpu-native refuses. This is wgpu's own number, and gx_open checks the version.
#define GX_PASSING (WGPUTextureUsage)0x20000

// The bytes of one texel block and its width and height in texels, or false for a format gfx has no name for.
bool gx_format(uint32_t format, uint32_t *bytes, uint32_t *side);

#ifdef __APPLE__
// The window's CAMetalLayer, for gx_surface.
void *gx_window_layer(uint64_t window);
#else
// window_sdl.c: what a window is drawn through, or NULL. Whether its pictures have another size than it has, which is then
// `w` and `h`. And how many pictures wait for it.
WGPUSurface gx_window_surface(WGPUInstance instance, uint64_t window);
bool gx_window_stretched(uint64_t window, uint32_t *w, uint32_t *h);
void gx_window_ahead(uint64_t window, uint32_t ahead);

// stretch.c: pictures of another size than their window's. A surface has one of these while it needs it.
typedef struct GxStretch GxStretch;
GxStretch *gx_stretch_open(Gx *g, uint32_t w, uint32_t h, uint32_t format, uint32_t over_w, uint32_t over_h);
void gx_stretch_close(GxStretch *s);
bool gx_stretch_fits(const GxStretch *s, uint32_t over_w, uint32_t over_h);
WGPUTexture gx_stretch_picture(GxStretch *s, WGPUTexture onto);      // the one to draw into, for this picture of the window
void gx_stretch_show(Gx *g, GxStretch *s);                           // right before the window's picture is shown
void gx_stretch_shown(GxStretch *s);                                 // right after
#endif
#endif
