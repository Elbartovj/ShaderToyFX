@group(0) @binding(0) var<uniform> time: f32;
struct VOut { @builtin(position) pos: vec4f, @location(0) uv: vec2f };
@fragment
fn main(in: VOut) -> @location(0) vec4f {
    return vec4f(in.uv, 0.5 + 0.5 * sin(time), 1.0);
}
