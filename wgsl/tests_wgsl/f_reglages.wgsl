var<private> SPEED: f32 = 1.5;
var<private> SIZE2: f32 = 3.0;
var<private> TEINTE: vec3f = vec3f(0.2, 0.5, 0.9);
fn mainImage(fragCoord: vec2f) -> vec4f {
    let uv = fragCoord / iResolution.xy;
    return vec4f(TEINTE * sin(uv.x * SIZE2 + iTime * SPEED), 1.0);
}
