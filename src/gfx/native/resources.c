// Buffers, textures, samplers, shaders, layouts, groups and pipelines.
#include "gx.h"
#include <stdlib.h>
#include <string.h>

// The numbers of gfx.blood's enums are webgpu.h's own. These hold them to it.
_Static_assert(WGPUTextureFormat_R8Unorm == 0x01 && WGPUTextureFormat_R16Float == 0x09 && WGPUTextureFormat_RG8Unorm == 0x0a, "Format");
_Static_assert(WGPUTextureFormat_R32Float == 0x0e && WGPUTextureFormat_RGBA8Unorm == 0x16 && WGPUTextureFormat_RGBA8UnormSrgb == 0x17, "Format");
_Static_assert(WGPUTextureFormat_BGRA8Unorm == 0x1b && WGPUTextureFormat_BGRA8UnormSrgb == 0x1c && WGPUTextureFormat_RGBA16Float == 0x28 && WGPUTextureFormat_RGBA32Float == 0x29, "Format");
_Static_assert(WGPUTextureFormat_Depth32Float == 0x30 && WGPUTextureFormat_BC1RGBAUnorm == 0x32 && WGPUTextureFormat_BC1RGBAUnormSrgb == 0x33, "Format");
_Static_assert(WGPUTextureFormat_BC2RGBAUnorm == 0x34 && WGPUTextureFormat_BC2RGBAUnormSrgb == 0x35, "Format");
_Static_assert(WGPUTextureFormat_BC3RGBAUnorm == 0x36 && WGPUTextureFormat_BC3RGBAUnormSrgb == 0x37, "Format");
_Static_assert(WGPUVertexFormat_Uint8x4 == 0x03 && WGPUVertexFormat_Unorm8x4 == 0x09 && WGPUVertexFormat_Snorm8x4 == 0x0c, "Attr");
_Static_assert(WGPUVertexFormat_Uint16x4 == 0x0f && WGPUVertexFormat_Unorm16x2 == 0x14 && WGPUVertexFormat_Float16x2 == 0x1a && WGPUVertexFormat_Float16x4 == 0x1b, "Attr");
_Static_assert(WGPUVertexFormat_Float32 == 0x1c && WGPUVertexFormat_Float32x2 == 0x1d && WGPUVertexFormat_Float32x3 == 0x1e, "Attr");
_Static_assert(WGPUVertexFormat_Float32x4 == 0x1f && WGPUVertexFormat_Uint32 == 0x20, "Attr");
_Static_assert(WGPUBlendFactor_Zero == 1 && WGPUBlendFactor_One == 2 && WGPUBlendFactor_Src == 3 && WGPUBlendFactor_OneMinusSrc == 4, "Factor");
_Static_assert(WGPUBlendFactor_SrcAlpha == 5 && WGPUBlendFactor_OneMinusSrcAlpha == 6 && WGPUBlendFactor_Dst == 7, "Factor");
_Static_assert(WGPUBlendFactor_OneMinusDst == 8 && WGPUBlendFactor_DstAlpha == 9 && WGPUBlendFactor_OneMinusDstAlpha == 10, "Factor");
_Static_assert(WGPUCompareFunction_Never == 1 && WGPUCompareFunction_Less == 2 && WGPUCompareFunction_Equal == 3, "Compare");
_Static_assert(WGPUCompareFunction_LessEqual == 4 && WGPUCompareFunction_Greater == 5 && WGPUCompareFunction_NotEqual == 6, "Compare");
_Static_assert(WGPUCompareFunction_GreaterEqual == 7 && WGPUCompareFunction_Always == 8, "Compare");
_Static_assert(WGPUCullMode_None == 1 && WGPUCullMode_Front == 2 && WGPUCullMode_Back == 3, "Cull");
_Static_assert(WGPUPrimitiveTopology_LineList == 2 && WGPUPrimitiveTopology_TriangleList == 4 && WGPUPrimitiveTopology_TriangleStrip == 5, "Shape");
_Static_assert(WGPUAddressMode_ClampToEdge == 1 && WGPUAddressMode_Repeat == 2 && WGPUAddressMode_MirrorRepeat == 3, "Edge");

bool gx_format(uint32_t format, uint32_t *bytes, uint32_t *side) {
    *side = 1;
    switch (format) {
    case WGPUTextureFormat_R8Unorm: *bytes = 1; return true;
    case WGPUTextureFormat_RG8Unorm: case WGPUTextureFormat_R16Float: *bytes = 2; return true;
    case WGPUTextureFormat_R32Float: case WGPUTextureFormat_Depth32Float:
    case WGPUTextureFormat_RGBA8Unorm: case WGPUTextureFormat_RGBA8UnormSrgb:
    case WGPUTextureFormat_BGRA8Unorm: case WGPUTextureFormat_BGRA8UnormSrgb: *bytes = 4; return true;
    case WGPUTextureFormat_RGBA16Float: *bytes = 8; return true;
    case WGPUTextureFormat_RGBA32Float: *bytes = 16; return true;
    case WGPUTextureFormat_BC1RGBAUnorm: case WGPUTextureFormat_BC1RGBAUnormSrgb: *bytes = 8; *side = 4; return true;
    case WGPUTextureFormat_BC2RGBAUnorm: case WGPUTextureFormat_BC2RGBAUnormSrgb:
    case WGPUTextureFormat_BC3RGBAUnorm: case WGPUTextureFormat_BC3RGBAUnormSrgb: *bytes = 16; *side = 4; return true;
    default: *bytes = 0; return false;
    }
}

// ---- buffers ----

// gfx.blood's CHANGES. Its contents are written for each picture, straight into the memory that the card
// reads. Whoever does so makes sure that no picture before still needs them: gx_passed says so.
#define CHANGES 0x10000u

// The place of a buffer that was made with `mappedAtCreation`. wgpu won't draw from a mapped buffer, so it
// is unmapped again, and the place is used all the same. On Metal it is the buffer's own `contents`, which
// stay where they are as long as it lives. That is why this is only done there: see gx_open.
static uint8_t *keep_mapped(WGPUBuffer b, uint64_t size) {
    uint8_t *at = wgpuBufferGetMappedRange(b, 0, size);
    wgpuBufferUnmap(b);
    return at;
}

uint64_t gx_buffer(Gx *g, uint64_t size, uint32_t usage, const uint8_t *label, size_t n) {
    gx_enter("buffer", label, n);
    bool changes = usage & CHANGES;
    usage &= ~CHANGES;
    // Writes are in whole words, so a buffer holds whole words too.
    WGPUBufferDescriptor d = { .label = gx_text(label, n), .size = (size + 3) & ~3ull, .usage = usage | WGPUBufferUsage_CopyDst };
    if (size == 0) { gx_fail("it has no size"); return 0; }
    if (size > g->limits.maxBufferSize) { gx_fail("%llu bytes are more than this card's %llu", (unsigned long long)size, (unsigned long long)g->limits.maxBufferSize); return 0; }
    if (g->shared && changes) { d.usage |= WGPUBufferUsage_MapWrite; d.mappedAtCreation = 1; }
    WGPUBuffer b = wgpuDeviceCreateBuffer(g->device, &d);
    if (gx_failed()) { if (b) wgpuBufferRelease(b); return 0; }
    uint64_t id = gx_put(g, GX_BUFFER, b, (GxSlot){ .size = d.size, .map = d.mappedAtCreation ? keep_mapped(b, d.size) : NULL });
    if (!id) wgpuBufferRelease(b);
    return id;
}

static bool write(Gx *g, uint64_t id, uint64_t offset, const void *data, size_t n) {
    gx_enter("write", NULL, 0);
    GxSlot *s = gx_slot(g, id, GX_BUFFER);
    if (!s) return false;
    if (n == 0) return true;
    if (offset % 4 || n % 4) { gx_fail("offset %llu and length %zu must be multiples of 4", (unsigned long long)offset, n); return false; }
    if (offset > s->size || n > s->size - offset) {
        gx_fail("%zu bytes at %llu go past the end of a buffer of %llu", n, (unsigned long long)offset, (unsigned long long)s->size);
        return false;
    }
    if (s->map) { memcpy(s->map + offset, data, n); return true; }
    wgpuQueueWriteBuffer(g->queue, s->obj, offset, data, n);
    return !gx_failed();
}

// A buffer that holds these bytes from the start. Where the program and the card share memory they go
// there directly: no copy, and nothing to wait for.
uint64_t gx_buffer_of(Gx *g, const uint8_t *data, size_t bytes, uint32_t usage, const uint8_t *label, size_t n) {
    gx_enter("buffer", label, n);
    if (!g->shared || bytes == 0 || bytes % 4 || bytes > g->limits.maxBufferSize) {
        uint64_t id = gx_buffer(g, bytes, usage, label, n);
        if (!id || write(g, id, 0, data, bytes)) return id;
        // The error of the write is the one to tell.
        wgpuBufferRelease(gx_drop(g, id, NULL));
        return 0;
    }
    WGPUBufferDescriptor d = { .label = gx_text(label, n), .size = bytes, .usage = usage | WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapWrite, .mappedAtCreation = 1 };
    WGPUBuffer b = wgpuDeviceCreateBuffer(g->device, &d);
    void *to = gx_failed() ? NULL : wgpuBufferGetMappedRange(b, 0, bytes);
    if (to) { memcpy(to, data, bytes); wgpuBufferUnmap(b); } else gx_fail("there is no place to write to");
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_BUFFER, b, (GxSlot){ .size = bytes });
    if (!id && b) wgpuBufferRelease(b);
    return id;
}

int32_t gx_write(Gx *g, uint64_t id, uint64_t offset, const uint8_t *data, size_t n) { return write(g, id, offset, data, n); }
int32_t gx_write_floats(Gx *g, uint64_t id, uint64_t offset, const float *data, size_t n) { return write(g, id, offset, data, n * 4); }
int32_t gx_write_words(Gx *g, uint64_t id, uint64_t offset, const uint32_t *data, size_t n) { return write(g, id, offset, data, n * 4); }

uint64_t gx_buffer_of_floats(Gx *g, const float *data, size_t count, uint32_t usage, const uint8_t *label, size_t n) { return gx_buffer_of(g, (const uint8_t *)data, count * 4, usage, label, n); }
uint64_t gx_buffer_of_words(Gx *g, const uint32_t *data, size_t count, uint32_t usage, const uint8_t *label, size_t n) { return gx_buffer_of(g, (const uint8_t *)data, count * 4, usage, label, n); }

// ---- textures ----

typedef struct { uint32_t w, h, layers, mips, samples, format, usage, array, aside, pad; } GxTexture;

// The same bytes as numbers that nobody decodes, or 0.
static WGPUTextureFormat bytes_of(uint32_t format) {
    return format == WGPUTextureFormat_BGRA8UnormSrgb ? WGPUTextureFormat_BGRA8Unorm : format == WGPUTextureFormat_RGBA8UnormSrgb ? WGPUTextureFormat_RGBA8Unorm : 0;
}

static WGPUTextureView view_of(WGPUTexture t, uint32_t format, bool array, uint32_t layer, uint32_t layers, uint32_t mip, uint32_t mips) {
    WGPUTextureViewDescriptor d = {
        .format = format, .dimension = array ? WGPUTextureViewDimension_2DArray : WGPUTextureViewDimension_2D,
        .baseMipLevel = mip, .mipLevelCount = mips, .baseArrayLayer = layer, .arrayLayerCount = layers,
        .aspect = WGPUTextureAspect_All,
    };
    return wgpuTextureCreateView(t, &d);
}

uint64_t gx_texture(Gx *g, const GxTexture *t, const uint8_t *label, size_t n) {
    gx_enter("texture", label, n);
    uint32_t bytes, side;
    if (!gx_format(t->format, &bytes, &side)) { gx_fail("unknown format %u", t->format); return 0; }
    if (side == 4 && !g->bc) { gx_fail("this card can't read block-compressed textures: decode it to Rgba8"); return 0; }
    WGPUTextureDescriptor d = {
        .label = gx_text(label, n), .usage = t->usage & WGPUTextureUsage_TransientAttachment ? WGPUTextureUsage_RenderAttachment | GX_PASSING : t->usage, .dimension = WGPUTextureDimension_2D,
        .size = { t->w, t->h, t->layers }, .format = t->format, .mipLevelCount = t->mips, .sampleCount = t->samples,
    };
    // Reading a picture back looks at its bytes with a shader: see draw.c.
    WGPUTextureFormat bare = bytes_of(t->format);
    bool readable = g->shared && t->usage & WGPUTextureUsage_CopySrc && t->usage & WGPUTextureUsage_RenderAttachment && t->samples == 1 && t->layers == 1 && t->mips == 1;
    if (readable) {
        d.usage |= WGPUTextureUsage_TextureBinding;
        if (bare) { d.viewFormatCount = 1; d.viewFormats = &bare; }
    }
    WGPUTexture x = wgpuDeviceCreateTexture(g->device, &d);
    WGPUTextureView v = gx_failed() ? NULL : view_of(x, t->format, t->array != 0, 0, t->layers, 0, t->mips);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_TEXTURE, x, (GxSlot){ .view = v, .w = t->w, .h = t->h, .layers = t->layers, .mips = t->mips, .format = t->format, .aside = t->aside, .readable = readable });
    if (!id) { if (v) wgpuTextureViewRelease(v); if (x) wgpuTextureRelease(x); }
    return id;
}

uint64_t gx_view(Gx *g, uint64_t texture, uint32_t layer, uint32_t layers, uint32_t mip, uint32_t mips, int32_t array) {
    gx_enter("view", NULL, 0);
    GxSlot *s = gx_slot(g, texture, GX_TEXTURE);
    if (!s) return 0;
    WGPUTextureView v = view_of(s->obj, s->format, array != 0, layer, layers, mip, mips);
    uint32_t w = s->w >> (mip < 31 ? mip : 31), h = s->h >> (mip < 31 ? mip : 31);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_VIEW, v, (GxSlot){ .w = w ? w : 1, .h = h ? h : 1, .layers = layers, .mips = mips, .format = s->format });
    if (!id && v) wgpuTextureViewRelease(v);
    return id;
}

typedef struct { uint32_t layer, layers, mip, x, y, w, h; } GxRegion;

// w and h of 0 mean the whole mip.
int32_t gx_upload(Gx *g, uint64_t texture, const GxRegion *r, const uint8_t *data, size_t n) {
    gx_enter("upload", NULL, 0);
    GxSlot *s = gx_slot(g, texture, GX_TEXTURE);
    if (!s) return false;
    if (r->mip >= s->mips || r->layer >= s->layers || r->layers > s->layers - r->layer) {
        gx_fail("mip %u, layers %u to %u: the texture has %u mips and %u layers", r->mip, r->layer, r->layer + r->layers, s->mips, s->layers);
        return false;
    }
    uint32_t bytes, side;
    if (!gx_format(s->format, &bytes, &side)) { gx_fail("unknown format %u", s->format); return false; }
    uint32_t mw = s->w >> r->mip, mh = s->h >> r->mip;
    if (!mw) mw = 1;
    if (!mh) mh = 1;
    uint32_t w = r->w ? r->w : mw, h = r->h ? r->h : mh;
    if (r->x > mw || w > mw - r->x || r->y > mh || h > mh - r->y) {
        gx_fail("%ux%u at %u,%u is outside of mip %u, which is %ux%u", w, h, r->x, r->y, r->mip, mw, mh);
        return false;
    }
    // A block-compressed mip smaller than a block still takes a whole block.
    uint32_t across = (w + side - 1) / side, down = (h + side - 1) / side;
    uint64_t need = (uint64_t)across * bytes * down * r->layers;
    if (n < need) { gx_fail("%ux%u and %u layers need %llu bytes, not %zu", w, h, r->layers, (unsigned long long)need, n); return false; }
    if (g->shared) {
        // The card wants each row to begin at a multiple of 256 bytes.
        uint32_t tight = across * bytes, row = (tight + 255) & ~255u;
        GxCopy copy = { .to = s->obj, .mip = r->mip, .at = { r->x, r->y, r->layer }, .size = { across * side, down * side, r->layers }, .row = row, .rows = down };
        void *chunk;
        uint8_t *at = gx_loads_room(g, s->aside, (uint64_t)row * down * r->layers, &copy, &chunk);
        if (!at) return false;
        uint64_t rows = (uint64_t)down * r->layers;
        if (row == tight) memcpy(at, data, need); else for (uint64_t y = 0; y < rows; y++) memcpy(at + y * row, data + y * tight, tight);
        gx_loads_filled(g, chunk);
        return !gx_failed();
    }
    WGPUTexelCopyTextureInfo to = { .texture = s->obj, .mipLevel = r->mip, .origin = { r->x, r->y, r->layer }, .aspect = WGPUTextureAspect_All };
    WGPUTexelCopyBufferLayout rows = { .bytesPerRow = across * bytes, .rowsPerImage = down };
    WGPUExtent3D size = { across * side, down * side, r->layers };
    wgpuQueueWriteTexture(g->queue, &to, data, need, &rows, &size);
    return !gx_failed();
}

typedef struct { uint32_t edge_u, edge_v, mag, min, mip, anisotropy, compare; float lod_max; } GxSampler;

uint64_t gx_sampler(Gx *g, const GxSampler *s, const uint8_t *label, size_t n) {
    gx_enter("sampler", label, n);
    WGPUSamplerDescriptor d = {
        .label = gx_text(label, n), .addressModeU = s->edge_u, .addressModeV = s->edge_v, .addressModeW = WGPUAddressMode_ClampToEdge,
        .magFilter = s->mag ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest,
        .minFilter = s->min ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest,
        .mipmapFilter = s->mip ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest,
        .lodMaxClamp = s->lod_max, .compare = s->compare, .maxAnisotropy = s->anisotropy ? (uint16_t)s->anisotropy : 1,
    };
    WGPUSampler x = wgpuDeviceCreateSampler(g->device, &d);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_SAMPLER, x, (GxSlot){ 0 });
    if (!id && x) wgpuSamplerRelease(x);
    return id;
}

// ---- shaders and what they read ----

uint64_t gx_shader(Gx *g, const uint8_t *text, size_t len, const uint8_t *label, size_t n) {
    gx_enter("shader", label, n);
    WGPUShaderSourceWGSL w = { .chain = { .sType = WGPUSType_ShaderSourceWGSL }, .code = gx_text(text, len) };
    WGPUShaderModuleDescriptor d = { .nextInChain = &w.chain, .label = gx_text(label, n) };
    WGPUShaderModule x = wgpuDeviceCreateShaderModule(g->device, &d);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_SHADER, x, (GxSlot){ 0 });
    if (!id && x) wgpuShaderModuleRelease(x);
    return id;
}

// `kind` is wgsl.blood's Kind.
enum { UNIFORM, STORAGE, TEXTURE, TEXTURE_ARRAY, DEPTH, DEPTH_ARRAY, SAMPLER, SAMPLER_COMPARE, UNIFORM_MOVES, STORAGE_MOVES };
typedef struct { uint32_t binding, kind; } GxSlotKind;

uint64_t gx_layout(Gx *g, const GxSlotKind *slots, size_t count, const uint8_t *label, size_t n) {
    gx_enter("layout", label, n);
    WGPUBindGroupLayoutEntry e[32];
    if (count > 32) { gx_fail("%zu bindings are too many", count); return 0; }
    for (size_t i = 0; i < count; i++) {
        e[i] = (WGPUBindGroupLayoutEntry){ .binding = slots[i].binding, .visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment };
        switch (slots[i].kind) {
        case UNIFORM: e[i].buffer.type = WGPUBufferBindingType_Uniform; break;
        case UNIFORM_MOVES: e[i].buffer.type = WGPUBufferBindingType_Uniform; e[i].buffer.hasDynamicOffset = 1; break;
        case STORAGE: e[i].buffer.type = WGPUBufferBindingType_ReadOnlyStorage; break;
        case STORAGE_MOVES: e[i].buffer.type = WGPUBufferBindingType_ReadOnlyStorage; e[i].buffer.hasDynamicOffset = 1; break;
        case TEXTURE: e[i].texture = (WGPUTextureBindingLayout){ .sampleType = WGPUTextureSampleType_Float, .viewDimension = WGPUTextureViewDimension_2D }; break;
        case TEXTURE_ARRAY: e[i].texture = (WGPUTextureBindingLayout){ .sampleType = WGPUTextureSampleType_Float, .viewDimension = WGPUTextureViewDimension_2DArray }; break;
        case DEPTH: e[i].texture = (WGPUTextureBindingLayout){ .sampleType = WGPUTextureSampleType_Depth, .viewDimension = WGPUTextureViewDimension_2D }; break;
        case DEPTH_ARRAY: e[i].texture = (WGPUTextureBindingLayout){ .sampleType = WGPUTextureSampleType_Depth, .viewDimension = WGPUTextureViewDimension_2DArray }; break;
        case SAMPLER: e[i].sampler.type = WGPUSamplerBindingType_Filtering; break;
        case SAMPLER_COMPARE: e[i].sampler.type = WGPUSamplerBindingType_Comparison; break;
        default: gx_fail("binding %u has the unknown kind %u", slots[i].binding, slots[i].kind); return 0;
        }
    }
    WGPUBindGroupLayoutDescriptor d = { .label = gx_text(label, n), .entryCount = count, .entries = e };
    WGPUBindGroupLayout x = wgpuDeviceCreateBindGroupLayout(g->device, &d);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_LAYOUT, x, (GxSlot){ 0 });
    if (!id && x) wgpuBindGroupLayoutRelease(x);
    return id;
}

// `what` is a buffer, a texture, a view or a sampler. `size` 0: the buffer's rest.
typedef struct { uint64_t what, offset, size; uint32_t binding, pad; } GxBound;

uint64_t gx_group(Gx *g, uint64_t layout, const GxBound *bound, size_t count, const uint8_t *label, size_t n) {
    gx_enter("group", label, n);
    GxSlot *l = gx_slot(g, layout, GX_LAYOUT);
    if (!l) return 0;
    WGPUBindGroupEntry e[32];
    if (count > 32) { gx_fail("%zu bindings are too many", count); return 0; }
    for (size_t i = 0; i < count; i++) {
        e[i] = (WGPUBindGroupEntry){ .binding = bound[i].binding };
        uint32_t kind = (uint32_t)(bound[i].what >> 56);
        GxSlot *s = kind < GX_KINDS ? gx_find(g, bound[i].what, kind) : NULL;
        if (!s) { gx_fail("what binding %u names was released, or belongs to another device", bound[i].binding); return 0; }
        switch (kind) {
        case GX_BUFFER:
            if (bound[i].offset >= s->size) { gx_fail("binding %u starts at %llu in a buffer of %llu bytes", bound[i].binding, (unsigned long long)bound[i].offset, (unsigned long long)s->size); return 0; }
            e[i].buffer = s->obj;
            e[i].offset = bound[i].offset;
            e[i].size = bound[i].size ? bound[i].size : s->size - bound[i].offset;
            break;
        case GX_TEXTURE: e[i].textureView = s->view; break;
        case GX_VIEW: e[i].textureView = s->obj; break;
        case GX_SAMPLER: e[i].sampler = s->obj; break;
        default: gx_fail("binding %u can't hold this kind of handle", bound[i].binding); return 0;
        }
    }
    WGPUBindGroupDescriptor d = { .label = gx_text(label, n), .layout = l->obj, .entryCount = count, .entries = e };
    WGPUBindGroup x = wgpuDeviceCreateBindGroup(g->device, &d);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_GROUP, x, (GxSlot){ 0 });
    if (!id && x) wgpuBindGroupRelease(x);
    return id;
}

// ---- pipelines ----

typedef struct { uint32_t format, offset, location, buffer; } GxAttr;
typedef struct { uint32_t stride, instanced; } GxStride;
typedef struct { uint32_t format, blends, src, dst, src_alpha, dst_alpha, writes; } GxTarget;
typedef struct {
    uint64_t shader;
    uint32_t shape, cull, depth_format, depth_write, depth_compare, samples, alpha_to_coverage;
    int32_t bias;
    float bias_slope, bias_clamp;
} GxPipeline;

uint64_t gx_pipeline(Gx *g, const GxPipeline *p, const uint8_t *vertex, size_t vn, const uint8_t *fragment, size_t fn,
                     const uint64_t *layouts, size_t nl, const GxStride *strides, size_t ns, const GxAttr *attrs, size_t na,
                     const GxTarget *targets, size_t nt, const uint8_t *label, size_t n) {
    gx_enter("pipeline", label, n);
    GxSlot *shader = gx_slot(g, p->shader, GX_SHADER);
    if (!shader) return 0;
    if (nl > 8 || ns > 8 || na > 32 || nt > 8) { gx_fail("too many layouts, vertex buffers, attributes or targets"); return 0; }
    WGPUBindGroupLayout ls[8];
    for (size_t i = 0; i < nl; i++) {
        GxSlot *s = gx_slot(g, layouts[i], GX_LAYOUT);
        if (!s) return 0;
        ls[i] = s->obj;
    }
    WGPUVertexAttribute at[8][32];
    WGPUVertexBufferLayout vb[8];
    for (size_t b = 0; b < ns; b++) {
        size_t k = 0;
        for (size_t i = 0; i < na; i++) {
            if (attrs[i].buffer == b) at[b][k++] = (WGPUVertexAttribute){ .format = attrs[i].format, .offset = attrs[i].offset, .shaderLocation = attrs[i].location };
        }
        vb[b] = (WGPUVertexBufferLayout){
            .stepMode = strides[b].instanced ? WGPUVertexStepMode_Instance : WGPUVertexStepMode_Vertex,
            .arrayStride = strides[b].stride, .attributeCount = k, .attributes = at[b],
        };
    }
    WGPUBlendState blends[8];
    WGPUColorTargetState ts[8];
    for (size_t i = 0; i < nt; i++) {
        blends[i] = (WGPUBlendState){
            .color = { .operation = WGPUBlendOperation_Add, .srcFactor = targets[i].src, .dstFactor = targets[i].dst },
            .alpha = { .operation = WGPUBlendOperation_Add, .srcFactor = targets[i].src_alpha, .dstFactor = targets[i].dst_alpha },
        };
        ts[i] = (WGPUColorTargetState){ .format = targets[i].format, .blend = targets[i].blends ? &blends[i] : NULL, .writeMask = targets[i].writes };
    }
    WGPUDepthStencilState depth = {
        .format = p->depth_format, .depthWriteEnabled = p->depth_write ? WGPUOptionalBool_True : WGPUOptionalBool_False,
        .depthCompare = p->depth_compare,
        .stencilFront = { .compare = WGPUCompareFunction_Always }, .stencilBack = { .compare = WGPUCompareFunction_Always },
        .depthBias = p->bias, .depthBiasSlopeScale = p->bias_slope, .depthBiasClamp = p->bias_clamp,
    };
    WGPUPipelineLayoutDescriptor ld = { .label = gx_text(label, n), .bindGroupLayoutCount = nl, .bindGroupLayouts = ls };
    WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(g->device, &ld);
    if (gx_failed()) { if (layout) wgpuPipelineLayoutRelease(layout); return 0; }
    WGPUFragmentState fs = { .module = shader->obj, .entryPoint = gx_text(fragment, fn), .targetCount = nt, .targets = ts };
    WGPURenderPipelineDescriptor d = {
        .label = gx_text(label, n), .layout = layout,
        .vertex = { .module = shader->obj, .entryPoint = gx_text(vertex, vn), .bufferCount = ns, .buffers = vb },
        .primitive = { .topology = p->shape, .frontFace = WGPUFrontFace_CCW, .cullMode = p->cull },
        .depthStencil = p->depth_format ? &depth : NULL,
        .multisample = { .count = p->samples, .mask = ~0u, .alphaToCoverageEnabled = p->alpha_to_coverage != 0 },
        .fragment = fn ? &fs : NULL,             // without one, only depth is written
    };
    WGPURenderPipeline x = wgpuDeviceCreateRenderPipeline(g->device, &d);
    wgpuPipelineLayoutRelease(layout);
    uint64_t id = gx_failed() ? 0 : gx_put(g, GX_PIPELINE, x, (GxSlot){ 0 });
    if (!id && x) wgpuRenderPipelineRelease(x);
    return id;
}
