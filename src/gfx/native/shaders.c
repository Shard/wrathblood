// The shaders' text, part of the program: it needs no files beside it.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static const uint8_t celestial[] = {
#embed "../shaders/celestial.wgsl"
};
static const uint8_t cloud[] = {
#embed "../shaders/cloud.wgsl"
};
static const uint8_t common[] = {
#embed "../shaders/common.wgsl"
};
static const uint8_t ffx_glow[] = {
#embed "../shaders/ffx_glow.wgsl"
};
static const uint8_t ffx_plus[] = {
#embed "../shaders/ffx_plus.wgsl"
};
static const uint8_t liquid[] = {
#embed "../shaders/liquid.wgsl"
};
static const uint8_t paint[] = {
#embed "../shaders/paint.wgsl"
};
static const uint8_t sky[] = {
#embed "../shaders/sky.wgsl"
};
static const uint8_t sky_vertex[] = {
#embed "../shaders/sky_vertex.wgsl"
};
static const uint8_t star[] = {
#embed "../shaders/star.wgsl"
};
static const uint8_t static_gx[] = {
#embed "../shaders/static_gx.wgsl"
};
static const uint8_t terrain[] = {
#embed "../shaders/terrain.wgsl"
};
static const uint8_t ui_add[] = {
#embed "../shaders/ui_add.wgsl"
};
static const uint8_t ui_gamma[] = {
#embed "../shaders/ui_gamma.wgsl"
};
static const uint8_t ui_node_gamma[] = {
#embed "../shaders/ui_node_gamma.wgsl"
};
static const uint8_t ui_quad[] = {
#embed "../shaders/ui_quad.wgsl"
};
static const uint8_t ui_slice_gamma[] = {
#embed "../shaders/ui_slice_gamma.wgsl"
};
static const uint8_t wdl[] = {
#embed "../shaders/wdl.wgsl"
};
static const uint8_t wow_effect[] = {
#embed "../shaders/wow_effect.wgsl"
};
static const uint8_t wow_model[] = {
#embed "../shaders/wow_model.wgsl"
};
static const uint8_t wow_shadow[] = {
#embed "../shaders/wow_shadow.wgsl"
};

#define TEXT(name) { #name, sizeof #name - 1, name, sizeof name }
static const struct { const char *name; size_t name_len; const uint8_t *text; size_t len; } all[] = {
    TEXT(celestial),
    TEXT(cloud),
    TEXT(common),
    TEXT(ffx_glow),
    TEXT(ffx_plus),
    TEXT(liquid),
    TEXT(paint),
    TEXT(sky),
    TEXT(sky_vertex),
    TEXT(star),
    TEXT(static_gx),
    TEXT(terrain),
    TEXT(ui_add),
    TEXT(ui_gamma),
    TEXT(ui_node_gamma),
    TEXT(ui_quad),
    TEXT(ui_slice_gamma),
    TEXT(wdl),
    TEXT(wow_effect),
    TEXT(wow_model),
    TEXT(wow_shadow),
};

// Copies one shader's text, and tells its whole length. 0: there is no such shader.
uint64_t gx_shader_text(const uint8_t *name, size_t n, uint8_t *out, size_t cap) {
    for (size_t i = 0; i < sizeof all / sizeof *all; i++) {
        if (all[i].name_len != n || memcmp(all[i].name, name, n)) continue;
        memcpy(out, all[i].text, all[i].len < cap ? all[i].len : cap);
        return all[i].len;
    }
    return 0;
}
