const SPEED: f32 = 1.5; // 0 4
fn palette(t: f32) -> vec3f {
    return 0.5 + 0.5 * cos(6.28318 * (t + vec3f(0.0, 0.33, 0.67)));
}
fn mainImage(fragCoord: vec2f) -> vec4f {
    let uv = fragCoord / iResolution.xy;
    let tex = textureSample(iChannel0, bilinear, uv);
    let col = palette(uv.x + iTime * SPEED) * 0.8 + tex.rgb * 0.2;
    return vec4f(col, 1.0);
}
