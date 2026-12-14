// cargo run --example essai -- fichier.wgsl [kinds] [uniforms,séparés,par,virgules]
fn main() {
    let a: Vec<String> = std::env::args().collect();
    let src = std::fs::read_to_string(&a[1]).unwrap();
    let mut k = [b'2'; 4];
    if let Some(s) = a.get(2) { for (i, c) in s.bytes().take(4).enumerate() { k[i] = c; } }
    let extra: Vec<String> = a.get(3).map(|s| s.split(',').map(|x| x.to_string()).collect()).unwrap_or_default();
    match stfx_wgsl::wgsl_to_glsl(&src, &k, &extra) {
        Ok(g) => { print!("{}", g.extensions); println!("//@@BODY@@"); print!("{}", g.body); }
        Err(e) => { println!("ERREUR {}:{} {}", e.line, e.column, e.message); std::process::exit(1); }
    }
}
