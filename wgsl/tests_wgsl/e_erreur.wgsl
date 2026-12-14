fn mainImage(fragCoord: vec2f) -> vec4f {
    let uv = fragCoord / iResolution.xy
    return vec4f(uv, 0.0, 1.0);
}
