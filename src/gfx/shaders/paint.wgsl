// For wrathblood: fills a square texture with texels from a buffer, in a pass and without a copy.
// A vertex's number is three times the place of the texture's words plus its corner. The first word
// is the side of the square, then come the texels, red in the lowest byte.
@group(0) @binding(0) var<storage, read> texels: array<u32>;

struct Corner { @builtin(position) at: vec4<f32>, @location(0) @interpolate(flat) first: u32 }

@vertex fn vertex(@builtin(vertex_index) i: u32) -> Corner {
    let k = i % 3u;
    return Corner(vec4<f32>(f32(k & 1u) * 4.0 - 1.0, 1.0 - f32(k >> 1u) * 4.0, 0.0, 1.0), i / 3u);
}

@fragment fn fragment(c: Corner) -> @location(0) vec4<f32> {
    let p = vec2<u32>(c.at.xy);
    return unpack4x8unorm(texels[c.first + 1u + p.y * texels[c.first] + p.x]);
}
