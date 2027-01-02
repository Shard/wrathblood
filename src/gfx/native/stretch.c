// A window's pictures in another size than the window's: they are drawn beside it, and then drawn into it, as large as fits
// and with black beside them. On a Mac the system does that by itself.
#ifndef __APPLE__
#include <stdlib.h>
#include "gx.h"

struct GxStretch {
    WGPUTexture picture;
    WGPUTextureView from;
    WGPUTexture onto;                // the window's picture that is next, until it is shown
    WGPURenderPipeline pipe;
    WGPUBindGroup group;
    uint32_t w, h, over_w, over_h;
};

static const char TEXT[] =
    "@group(0) @binding(0) var picture: texture_2d<f32>;\n"
    "@group(0) @binding(1) var smooth_: sampler;\n"
    "struct Corner { @builtin(position) at: vec4<f32>, @location(0) uv: vec2<f32> }\n"
    "@vertex fn vertex(@builtin(vertex_index) i: u32) -> Corner { let p = vec2<f32>(f32(i & 1u) * 2.0, f32(i >> 1u) * 2.0); return Corner(vec4<f32>(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0), p); }\n"
    "@fragment fn fragment(c: Corner) -> @location(0) vec4<f32> { return textureSampleLevel(picture, smooth_, c.uv, 0.0); }\n";

void gx_stretch_close(GxStretch *s) {
    if (!s) return;
    if (s->group) wgpuBindGroupRelease(s->group);
    if (s->pipe) wgpuRenderPipelineRelease(s->pipe);
    if (s->onto) wgpuTextureRelease(s->onto);
    if (s->from) wgpuTextureViewRelease(s->from);
    if (s->picture) wgpuTextureRelease(s->picture);
    free(s);
}

GxStretch *gx_stretch_open(Gx *g, uint32_t w, uint32_t h, uint32_t format, uint32_t over_w, uint32_t over_h) {
    GxStretch *s = calloc(1, sizeof *s);
    if (!s) { gx_fail("there is no memory"); return NULL; }
    s->w = w; s->h = h; s->over_w = over_w; s->over_h = over_h;
    WGPUTextureDescriptor td = {
        .label = gx_text("stretched", 9), .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc,
        .dimension = WGPUTextureDimension_2D, .size = { w, h, 1 }, .format = format, .mipLevelCount = 1, .sampleCount = 1,
    };
    s->picture = wgpuDeviceCreateTexture(g->device, &td);
    s->from = s->picture ? wgpuTextureCreateView(s->picture, NULL) : NULL;
    WGPUShaderSourceWGSL text = { .chain = { .sType = WGPUSType_ShaderSourceWGSL }, .code = gx_text(TEXT, sizeof TEXT - 1) };
    WGPUShaderModuleDescriptor sd = { .nextInChain = &text.chain, .label = gx_text("stretch", 7) };
    WGPUShaderModule shader = wgpuDeviceCreateShaderModule(g->device, &sd);
    WGPUColorTargetState t = { .format = format, .writeMask = WGPUColorWriteMask_All };
    WGPUFragmentState f = { .module = shader, .entryPoint = gx_text("fragment", 8), .targetCount = 1, .targets = &t };
    WGPURenderPipelineDescriptor pd = {
        .label = gx_text("stretch", 7), .vertex = { .module = shader, .entryPoint = gx_text("vertex", 6) },
        .primitive = { .topology = WGPUPrimitiveTopology_TriangleList, .frontFace = WGPUFrontFace_CCW, .cullMode = WGPUCullMode_None },
        .multisample = { .count = 1, .mask = ~0u }, .fragment = &f,
    };
    if (!gx_failed()) s->pipe = wgpuDeviceCreateRenderPipeline(g->device, &pd);
    WGPUSamplerDescriptor md = {
        .addressModeU = WGPUAddressMode_ClampToEdge, .addressModeV = WGPUAddressMode_ClampToEdge, .addressModeW = WGPUAddressMode_ClampToEdge,
        .magFilter = WGPUFilterMode_Linear, .minFilter = WGPUFilterMode_Linear, .mipmapFilter = WGPUMipmapFilterMode_Nearest, .lodMaxClamp = 1, .maxAnisotropy = 1,
    };
    WGPUSampler sampler = wgpuDeviceCreateSampler(g->device, &md);
    if (!gx_failed()) {
        WGPUBindGroupLayout layout = wgpuRenderPipelineGetBindGroupLayout(s->pipe, 0);
        WGPUBindGroupEntry e[2] = { { .binding = 0, .textureView = s->from }, { .binding = 1, .sampler = sampler } };
        WGPUBindGroupDescriptor gd = { .layout = layout, .entryCount = 2, .entries = e };
        s->group = wgpuDeviceCreateBindGroup(g->device, &gd);
        wgpuBindGroupLayoutRelease(layout);
    }
    if (sampler) wgpuSamplerRelease(sampler);
    if (shader) wgpuShaderModuleRelease(shader);
    if (gx_failed()) { gx_stretch_close(s); return NULL; }
    return s;
}

bool gx_stretch_fits(const GxStretch *s, uint32_t over_w, uint32_t over_h) { return s->over_w == over_w && s->over_h == over_h; }

WGPUTexture gx_stretch_picture(GxStretch *s, WGPUTexture onto) {
    if (s->onto) wgpuTextureRelease(s->onto);
    s->onto = onto;
    wgpuTextureAddRef(s->picture);
    return s->picture;
}

void gx_stretch_show(Gx *g, GxStretch *s) {
    if (!s->onto) return;
    float kx = (float)s->over_w / (float)s->w, ky = (float)s->over_h / (float)s->h, k = kx < ky ? kx : ky;
    float w = (float)s->w * k, h = (float)s->h * k;
    WGPUTextureView to = wgpuTextureCreateView(s->onto, NULL);
    WGPUCommandEncoder c = wgpuDeviceCreateCommandEncoder(g->device, NULL);
    WGPURenderPassColorAttachment a = { .view = to, .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED, .loadOp = WGPULoadOp_Clear, .storeOp = WGPUStoreOp_Store, .clearValue = { 0, 0, 0, 1 } };
    WGPURenderPassDescriptor d = { .colorAttachmentCount = 1, .colorAttachments = &a };
    WGPURenderPassEncoder p = wgpuCommandEncoderBeginRenderPass(c, &d);
    wgpuRenderPassEncoderSetPipeline(p, s->pipe);
    wgpuRenderPassEncoderSetBindGroup(p, 0, s->group, 0, NULL);
    wgpuRenderPassEncoderSetViewport(p, ((float)s->over_w - w) / 2, ((float)s->over_h - h) / 2, w, h, 0, 1);
    wgpuRenderPassEncoderDraw(p, 3, 1, 0, 0);
    wgpuRenderPassEncoderEnd(p);
    wgpuRenderPassEncoderRelease(p);
    WGPUCommandBuffer b = wgpuCommandEncoderFinish(c, NULL);
    if (b) { wgpuQueueSubmit(g->queue, 1, &b); wgpuCommandBufferRelease(b); gx_sent(g); }
    wgpuCommandEncoderRelease(c);
    wgpuTextureViewRelease(to);
}

// Only after it is shown: wgpu takes one that is let go before for one that nobody wants, and its window gets no other.
void gx_stretch_shown(GxStretch *s) {
    if (s->onto) wgpuTextureRelease(s->onto);
    s->onto = NULL;
}
#endif
