fn mainImage(fragColor: ptr<function, vec4f>, fragCoord: vec2f) {
    let uv = fragCoord / iResolution.xy;
    let prev = textureLoad(iChannel1, vec2i(fragCoord), 0);
    *fragColor = vec4f(uv, 0.5 + 0.5 * sin(iTime), 1.0) * 0.5 + prev * 0.5 + f32(iFrame % 2) * 0.0;
}
