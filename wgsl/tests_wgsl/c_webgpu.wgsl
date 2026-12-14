struct Uniforms {
    resolution: vec2f,
    time: f32,
    mouse: vec4f,
    frame: u32,
};
@group(0) @binding(0) var<uniform> u: Uniforms;
@group(0) @binding(1) var tex: texture_2d<f32>;
@group(0) @binding(2) var samp: sampler;

@fragment
fn fs_main(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let uv = pos.xy / u.resolution;
    var c = textureSample(tex, samp, uv).rgb;
    c += vec3f(0.5 + 0.5 * cos(u.time + uv.xyx + vec3f(0.0, 2.0, 4.0)));
    return vec4f(c * 0.5, 1.0);
}
