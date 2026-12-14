const SPEED: f32 = 1.5; // 0 4
const ZOOM = 3.0;
const TEINTE: vec3f = vec3f(0.2, 0.5, 0.9);
const N: i32 = 4;
const STEPS = 8;
const DOUBLE_SPEED = SPEED * 2.0;
fn mainImage(fragCoord: vec2f) -> vec4f {
    let uv = fragCoord / iResolution.xy;
    var acc = 0.0;
    for (var i = 0; i < N; i++) { acc += sin(uv.x * ZOOM * f32(i) + iTime * DOUBLE_SPEED); }
    var a: array<f32, STEPS>;
    return vec4f(TEINTE * acc / f32(N), 1.0);
}
