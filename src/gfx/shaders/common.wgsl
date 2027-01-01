// What the other shaders import from Bevy, in one file. wgsl.blood appends the parts a shader's
// #import lines ask for. Each function answers what Bevy 0.18.1's does for the cases WrathPlus
// uses; where a line is Bevy's own (MIT or Apache-2.0), its file is named.
//
// Group 0 belongs to the view and is the same for every world shader: 0 `view`, 11 `globals`,
// 90 `wow_light`. Group 1 is the instances, group 2 the material.

#ifdef COMMON_VIEW
// For Blood: camera.blood's `Camera.view`.
struct View {
    clip_from_world: mat4x4<f32>,
    view_from_world: mat4x4<f32>,
    clip_from_view: mat4x4<f32>,
    world_from_clip: mat4x4<f32>,
    viewport: vec4<f32>,          // x, y, width, height in pixels
    world_position: vec3<f32>,    // the camera
    mip_bias: f32,
}
#endif

#ifdef COMMON_GLOBALS
struct Globals {
    time: f32,                    // seconds
    delta_time: f32,
    frame_count: u32,
    unused: u32,
}
#endif

#ifdef COMMON_VIEW_BINDINGS
@group(0) @binding(0) var<uniform> view: View;
@group(0) @binding(11) var<uniform> globals: Globals;
#endif

#ifdef COMMON_AO
@group(0) @binding(17) var screen_space_ambient_occlusion_texture: texture_2d<f32>;
#endif

#ifdef COMMON_CLIP
fn position_world_to_clip(p: vec3<f32>) -> vec4<f32> { return view.clip_from_world * vec4<f32>(p, 1.0); }
// Of an endless projection with reversed depth, the only kind here.
fn view_z_to_depth_ndc(z: f32) -> f32 { return -view.clip_from_view[3][2] / z; }
#endif

#ifdef COMMON_MESH
// For Blood: camera.blood's `instance`. Three rows of the matrix, then WrathPlus's MeshTag.
struct Instance { r0: vec4<f32>, r1: vec4<f32>, r2: vec4<f32>, tag: u32, flags: u32, unused0: u32, unused1: u32 }
@group(1) @binding(0) var<storage, read> mesh: array<Instance>;
fn get_tag(i: u32) -> u32 { return mesh[i].tag; }
fn get_world_from_local(i: u32) -> mat4x4<f32> {
    let m = mesh[i];
    return transpose(mat4x4<f32>(m.r0, m.r1, m.r2, vec4<f32>(0.0, 0.0, 0.0, 1.0)));
}
fn mesh_position_local_to_world(m: mat4x4<f32>, p: vec4<f32>) -> vec4<f32> { return m * p; }
// Bevy keeps the inverse transpose beside the matrix. The cofactors are the same up to a positive
// scale once the determinant's sign is put back. A zero normal stays zero.
fn mesh_normal_local_to_world(n: vec3<f32>, i: u32) -> vec3<f32> {
    if (!any(n != vec3<f32>(0.0))) { return n; }
    let m = get_world_from_local(i);
    let x = cross(m[1].xyz, m[2].xyz);
    let c = mat3x3<f32>(x, cross(m[2].xyz, m[0].xyz), cross(m[0].xyz, m[1].xyz));
    return normalize(c * n) * select(1.0, -1.0, dot(m[0].xyz, x) < 0.0);
}
#endif

#ifdef COMMON_MESH2D
fn mesh2d_position_local_to_world(m: mat4x4<f32>, p: vec4<f32>) -> vec4<f32> { return m * p; }
fn mesh2d_position_world_to_clip(p: vec4<f32>) -> vec4<f32> { return view.clip_from_world * p; }
#endif

#ifdef COMMON_IO
// Bevy's forward_io.wgsl: attribute and varying numbers.
struct Vertex {
    @builtin(instance_index) instance_index: u32,
    @location(0) position: vec3<f32>,
#ifdef VERTEX_NORMALS
    @location(1) normal: vec3<f32>,
#endif
#ifdef VERTEX_UVS_A
    @location(2) uv: vec2<f32>,
#endif
#ifdef VERTEX_UVS_B
    @location(3) uv_b: vec2<f32>,
#endif
#ifdef VERTEX_COLORS
    @location(5) color: vec4<f32>,
#endif
}
struct VertexOutput {
    @builtin(position) position: vec4<f32>,
    @location(0) world_position: vec4<f32>,
    @location(1) world_normal: vec3<f32>,
#ifdef VERTEX_UVS_A
    @location(2) uv: vec2<f32>,
#endif
#ifdef VERTEX_UVS_B
    @location(3) uv_b: vec2<f32>,
#endif
#ifdef VERTEX_COLORS
    @location(5) color: vec4<f32>,
#endif
#ifdef VERTEX_OUTPUT_INSTANCE_INDEX
    @location(6) @interpolate(flat) instance_index: u32,
#endif
}
#endif

#ifdef COMMON_PREPASS_IO
// Bevy's prepass_io.wgsl.
struct VertexOutput {
    @builtin(position) position: vec4<f32>,
#ifdef VERTEX_UVS_A
    @location(0) uv: vec2<f32>,
#endif
#ifdef VERTEX_UVS_B
    @location(1) uv_b: vec2<f32>,
#endif
    @location(4) world_position: vec4<f32>,
#ifdef UNCLIPPED_DEPTH_ORTHO_EMULATION
    @location(6) unclipped_depth: f32,
#endif
#ifdef VERTEX_OUTPUT_INSTANCE_INDEX
    @location(7) @interpolate(flat) instance_index: u32,
#endif
#ifdef VERTEX_COLORS
    @location(8) color: vec4<f32>,
#endif
}
#endif

#ifdef COMMON_MATERIAL
// The part of Bevy's StandardMaterial that WrathPlus reads. For Blood: camera.blood's `material`.
struct StandardMaterial {
    base_color: vec4<f32>,
    uv_transform: mat3x3<f32>,
    flags: u32,
    alpha_cutoff: f32,
}
// Bevy's pbr_types.wgsl.
const STANDARD_MATERIAL_FLAGS_BASE_COLOR_TEXTURE_BIT: u32 = 1u;
const STANDARD_MATERIAL_FLAGS_DOUBLE_SIDED_BIT: u32 = 16u;
const STANDARD_MATERIAL_FLAGS_ALPHA_MODE_RESERVED_BITS: u32 = 7u << 29u;
const STANDARD_MATERIAL_FLAGS_ALPHA_MODE_OPAQUE: u32 = 0u;
const STANDARD_MATERIAL_FLAGS_ALPHA_MODE_MASK: u32 = 1u << 29u;
@group(2) @binding(0) var<uniform> material: StandardMaterial;
@group(2) @binding(1) var base_color_texture: texture_2d<f32>;
@group(2) @binding(2) var base_color_sampler: sampler;
#endif

#ifdef COMMON_PBR_INPUT
struct PbrInput { material: StandardMaterial, world_normal: vec3<f32> }
// Bevy's pbr_fragment.wgsl, down to the base colour and the normal.
fn pbr_input_from_standard_material(in: VertexOutput, is_front: bool) -> PbrInput {
    var o: PbrInput;
    o.material = material;
#ifdef VERTEX_COLORS
    o.material.base_color = in.color * material.base_color;
#endif
#ifdef VERTEX_UVS_A
    let uv = (material.uv_transform * vec3<f32>(in.uv, 1.0)).xy;
    let texel = textureSampleBias(base_color_texture, base_color_sampler, uv, view.mip_bias);
    if ((material.flags & STANDARD_MATERIAL_FLAGS_BASE_COLOR_TEXTURE_BIT) != 0u) { o.material.base_color *= texel; }
#endif
    let turned = (material.flags & STANDARD_MATERIAL_FLAGS_DOUBLE_SIDED_BIT) != 0u && !is_front;
    o.world_normal = select(in.world_normal, -in.world_normal, turned);
    return o;
}
#endif

#ifdef COMMON_ALPHA_DISCARD
// Bevy's pbr_functions.wgsl. Bevy leaves the mask out of pipelines that never see one; here every
// pipeline has it and the material's mode decides.
fn alpha_discard(material: StandardMaterial, output_color: vec4<f32>) -> vec4<f32> {
    var color = output_color;
    let mode = material.flags & STANDARD_MATERIAL_FLAGS_ALPHA_MODE_RESERVED_BITS;
    if (mode == STANDARD_MATERIAL_FLAGS_ALPHA_MODE_OPAQUE) {
        color.a = 1.0;
    } else if (mode == STANDARD_MATERIAL_FLAGS_ALPHA_MODE_MASK) {
        if (color.a < material.alpha_cutoff) { discard; }
        color.a = 1.0;
    }
    return color;
}
#endif

#ifdef COMMON_SHADOWS
// WrathPlus's Plus mode takes the sun's shadows from Bevy's cascades. There are none here yet, so
// there is no light that casts one, and the shaders' loops over them end at once.
const MESH_FLAGS_SHADOW_RECEIVER_BIT: u32 = 1u << 29u;
const DIRECTIONAL_LIGHT_FLAGS_SHADOWS_ENABLED_BIT: u32 = 1u;
struct DirectionalLight { flags: u32 }
struct Lights { directional_lights: array<DirectionalLight, 1>, n_directional_lights: u32 }
var<private> lights: Lights;
fn fetch_directional_shadow(light: u32, position: vec4<f32>, normal: vec3<f32>, view_z: f32) -> f32 { return 1.0; }
#endif

#ifdef COMMON_SUN_SHADOWS
// The map of the sun's shadows, as scene/sun.blood draws it. The rows take a place, measured from the map's middle,
// to where it lies on the map: -1 to 1 across and up, and in depth, 1 being nearest to the sun.
struct SunMap {
    across: vec4<f32>, // w: 1 while there is a map
    up: vec4<f32>,     // w: how wide a texel is, as a share of the map
    toward: vec4<f32>, // w: the same in yards
    middle: vec4<f32>,
}
@group(3) @binding(0) var<uniform> sun_map: SunMap;
@group(3) @binding(1) var sun_depths: texture_depth_2d;
@group(3) @binding(2) var sun_sampler: sampler_comparison;
// How much of the sun reaches a place whose surface looks along `n`: 1 where nothing stands between them, and
// wherever the map doesn't go. The place is taken a little off its surface, or that would shade itself.
fn sun_seen(p: vec3<f32>, n: vec3<f32>) -> f32 {
    if (sun_map.across.w < 0.5) { return 1.0; }
    let q = p + n * (sun_map.toward.w * 2.0) - sun_map.middle.xyz;
    let at = vec2<f32>(dot(sun_map.across.xyz, q), dot(sun_map.up.xyz, q));
    let edge = max(abs(at.x), abs(at.y));
    if (edge >= 1.0) { return 1.0; }
    let depth = 0.5 + dot(sun_map.toward.xyz, q) + 0.00005;
    let uv = vec2<f32>(0.5 + at.x * 0.5, 0.5 - at.y * 0.5);
    var sum = 0.0;
    for (var y = -1; y <= 1; y += 1) {
        for (var x = -1; x <= 1; x += 1) {
            sum += textureSampleCompareLevel(sun_depths, sun_sampler, uv + vec2<f32>(f32(x), f32(y)) * sun_map.up.w, depth);
        }
    }
    return mix(sum / 9.0, 1.0, smoothstep(0.85, 1.0, edge));
}
#endif

#ifdef COMMON_FULLSCREEN
// Bevy's fullscreen.wgsl: one triangle over the whole target, drawn as three vertices.
struct FullscreenVertexOutput { @builtin(position) position: vec4<f32>, @location(0) uv: vec2<f32> }
@vertex
fn fullscreen_vertex(@builtin(vertex_index) i: u32) -> FullscreenVertexOutput {
    let uv = vec2<f32>(f32(i >> 1u), f32(i & 1u)) * 2.0;
    return FullscreenVertexOutput(vec4<f32>(uv * vec2<f32>(2.0, -2.0) + vec2<f32>(-1.0, 1.0), 0.0, 1.0), uv);
}
#endif

#ifdef COMMON_UI_NODE
// Bevy's ui_vertex_output.wgsl and the vertex stage of ui_material.wgsl.
struct UiVertexOutput {
    @location(0) uv: vec2<f32>,
    @location(1) border_widths: vec4<f32>,
    @location(2) border_radius: vec4<f32>,
    @location(3) @interpolate(flat) size: vec2<f32>,
    @builtin(position) position: vec4<f32>,
}
@vertex
fn vertex(
    @location(0) vertex_position: vec3<f32>,
    @location(1) vertex_uv: vec2<f32>,
    @location(2) size: vec2<f32>,
    @location(3) border_widths: vec4<f32>,
    @location(4) border_radius: vec4<f32>,
) -> UiVertexOutput {
    var out: UiVertexOutput;
    out.uv = vertex_uv;
    out.position = view.clip_from_world * vec4<f32>(vertex_position, 1.0);
    out.size = size;
    out.border_widths = border_widths;
    out.border_radius = border_radius;
    return out;
}
#endif
