//! Shader Loader : traduction d'un shader WGSL en GLSL 4.10 avec naga (le traducteur de wgpu).
//!
//! Formats acceptés pour une passe (Common est collé devant) :
//!  - façon Shadertoy : `fn mainImage(fragCoord: vec2f) -> vec4f`
//!    ou `fn mainImage(fragColor: ptr<function, vec4f>, fragCoord: vec2f)` ;
//!    iResolution, iTime, iTimeDelta, iFrameRate, iFrame, iChannelTime, iChannelResolution,
//!    iMouse, iDate, iSampleRate et les textures iChannel0..3 sont fournis (samplers
//!    iChannel0_sampler.., nearest, bilinear, trilinear, nearest_repeat, bilinear_repeat) ;
//!  - WGSL « WebGPU » : un `@fragment fn …(@builtin(position) p: vec4f) -> @location(0) vec4f`
//!    avec ses propres uniforms (time, resolution, mouse… remplis d'après leur nom) et ses textures
//!    (branchées sur iChannel0..3 dans l'ordre des bindings).
//!
//! Le GLSL produit définit `void mainImage(out vec4 fragColor, in vec2 fragCoord)` : le reste du
//! plugin le traite comme un shader Shadertoy (uniforms iTime… déclarés par GlslGen).

use std::ffi::{c_char, CStr, CString};
use std::fmt::Write as _;

use naga::back::glsl;
use naga::valid::{Capabilities, ValidationFlags, Validator};
use naga::{AddressSpace, ImageDimension, ScalarKind, ShaderStage, TypeInner};

/// Uniforms Shadertoy (déclarés `var<private>` côté WGSL, `uniform` côté GLSL par GlslGen)
const BUILTINS: &[(&str, &str)] = &[
    ("iResolution", "vec3f"),
    ("iTime", "f32"),
    ("iTimeDelta", "f32"),
    ("iFrameRate", "f32"),
    ("iFrame", "i32"),
    ("iChannelTime", "array<f32, 4>"),
    ("iChannelResolution", "array<vec3f, 4>"),
    ("iMouse", "vec4f"),
    ("iDate", "vec4f"),
    ("iSampleRate", "f32"),
];

const SAMPLER_ALIASES: &[&str] = &["nearest", "bilinear", "trilinear", "nearest_repeat", "bilinear_repeat"];

/// Erreur : ligne et colonne dans le code de l'utilisateur (0 = inconnue), message
pub struct WgslError {
    pub line: u32,
    pub column: u32,
    pub message: String,
}

/// Résultat : directives #extension (à placer en tête du shader) et corps GLSL
pub struct GlslOut {
    pub extensions: String,
    pub body: String,
}

fn err<S: Into<String>>(message: S) -> WgslError {
    WgslError { line: 0, column: 0, message: message.into() }
}

fn is_ident_char(c: char) -> bool {
    c.is_ascii_alphanumeric() || c == '_'
}

/// Remplace un identifiant entier (pas une partie d'un autre identifiant)
fn replace_word(text: &str, from: &str, to: &str) -> String {
    if from.is_empty() || from == to {
        return text.to_string();
    }
    let mut out = String::with_capacity(text.len());
    let bytes = text.as_bytes();
    let mut i = 0;
    while i < text.len() {
        if text[i..].starts_with(from) {
            let before_ok = i == 0 || !is_ident_char(bytes[i - 1] as char);
            let end = i + from.len();
            let after_ok = end >= text.len() || !is_ident_char(bytes[end] as char);
            if before_ok && after_ok {
                out.push_str(to);
                i = end;
                continue;
            }
        }
        let ch = text[i..].chars().next().unwrap();
        out.push(ch);
        i += ch.len_utf8();
    }
    out
}

fn contains_word(text: &str, word: &str) -> bool {
    replace_word(text, word, "\u{1}") != text
}

/// Le code retire les commentaires (pour chercher des déclarations sans se tromper)
fn strip_comments(src: &str) -> String {
    let mut out = String::with_capacity(src.len());
    let mut chars = src.chars().peekable();
    let mut depth = 0;
    while let Some(c) = chars.next() {
        if depth > 0 {
            if c == '*' && chars.peek() == Some(&'/') {
                chars.next();
                depth -= 1;
                out.push(' ');
            } else if c == '/' && chars.peek() == Some(&'*') {
                chars.next();
                depth += 1;
            } else if c == '\n' {
                out.push('\n');
            }
            continue;
        }
        if c == '/' && chars.peek() == Some(&'/') {
            while let Some(&n) = chars.peek() {
                if n == '\n' {
                    break;
                }
                chars.next();
            }
            continue;
        }
        if c == '/' && chars.peek() == Some(&'*') {
            chars.next();
            depth = 1;
            continue;
        }
        out.push(c);
    }
    out
}

/// L'utilisateur déclare-t-il déjà ce nom au niveau du module (var, const, fn, struct…) ?
fn user_declares(stripped: &str, name: &str) -> bool {
    let keywords = ["var", "let", "const", "override", "fn", "struct", "alias"];
    let mut rest = stripped;
    while let Some(pos) = rest.find(name) {
        let abs = stripped.len() - rest.len() + pos;
        let end = abs + name.len();
        let before_ok = abs == 0 || !is_ident_char(stripped.as_bytes()[abs - 1] as char);
        let after_ok = end >= stripped.len() || !is_ident_char(stripped.as_bytes()[end] as char);
        if before_ok && after_ok {
            // mot précédent (en sautant « <private> » éventuel)
            let head = stripped[..abs].trim_end();
            let head = if head.ends_with('>') {
                match head.rfind('<') {
                    Some(k) => head[..k].trim_end(),
                    None => head,
                }
            } else {
                head
            };
            let word: String = head.chars().rev().take_while(|c| is_ident_char(*c)).collect::<Vec<_>>().into_iter().rev().collect();
            if keywords.contains(&word.as_str()) {
                return true;
            }
        }
        rest = &rest[pos + name.len()..];
    }
    false
}

fn location_of<E>(e: &naga::WithSpan<E>, source: &str) -> (u32, u32) {
    match e.location(source) {
        Some(l) => (l.line_number, l.line_position),
        None => (0, 0),
    }
}

fn error_chain(e: &dyn std::error::Error) -> String {
    let mut msg = e.to_string();
    let mut cur = e.source();
    while let Some(s) = cur {
        let t = s.to_string();
        if !msg.contains(&t) {
            msg.push_str(" : ");
            msg.push_str(&t);
        }
        cur = s.source();
    }
    msg
}

fn parse_validate(source: &str) -> Result<(naga::Module, naga::valid::ModuleInfo), WgslError> {
    let module = naga::front::wgsl::parse_str(source).map_err(|e| {
        let (line, column) = match e.location(source) {
            Some(l) => (l.line_number, l.line_position),
            None => (0, 0),
        };
        // le message principal + les étiquettes (« expected … »)
        let full = e.emit_to_string(source);
        let mut message = e.message().to_string();
        for l in full.lines() {
            let t = l.trim();
            if let Some(k) = t.find("^ ") {
                let label = t[k + 2..].trim();
                if !label.is_empty() && !message.contains(label) {
                    message.push_str(" (");
                    message.push_str(label);
                    message.push(')');
                }
            }
        }
        WgslError { line, column, message }
    })?;
    // contrôle de l'uniformité désactivé : les drivers GLSL ne l'exigent pas
    let flags = ValidationFlags::all() & !ValidationFlags::CONTROL_FLOW_UNIFORMITY;
    let info = Validator::new(flags, Capabilities::all()).validate(&module).map_err(|e| {
        let (line, column) = location_of(&e, source);
        let mut message = error_chain(e.as_inner());
        for (span, label) in e.spans() {
            if !label.is_empty() && !message.contains(label.as_str()) && span.is_defined() {
                message.push_str(" (");
                message.push_str(label);
                message.push(')');
                break;
            }
        }
        WgslError { line, column, message }
    })?;
    Ok((module, info))
}

/// Préambule ajouté APRÈS le code de l'utilisateur (le WGSL ignore l'ordre des déclarations :
/// les numéros de ligne des erreurs restent ceux de l'utilisateur).
fn prelude(stripped: &str, kinds: &[u8; 4], extra: &[String]) -> String {
    let mut p = String::from("\n");
    for (name, ty) in BUILTINS {
        if !user_declares(stripped, name) {
            let _ = writeln!(p, "var<private> {}: {};", name, ty);
        }
    }
    let _ = writeln!(p, "var<private> stfx_fc: vec2f;");
    let _ = extra;
    for i in 0..4 {
        let name = format!("iChannel{}", i);
        if !user_declares(stripped, &name) {
            let ty = match kinds[i] {
                b'c' => "texture_cube<f32>",
                b'3' => "texture_3d<f32>",
                _ => "texture_2d<f32>",
            };
            let _ = writeln!(p, "@group(0) @binding({}) var {}: {};", i, name, ty);
        }
        let sname = format!("iChannel{}_sampler", i);
        if !user_declares(stripped, &sname) {
            let _ = writeln!(p, "@group(0) @binding({}) var {}: sampler;", 4 + i, sname);
        }
    }
    for (k, name) in SAMPLER_ALIASES.iter().enumerate() {
        if !user_declares(stripped, name) {
            let _ = writeln!(p, "@group(0) @binding({}) var {}: sampler;", 8 + k, name);
        }
    }
    p
}

enum Style {
    /// fn mainImage(fragCoord: vec2f) -> vec4f
    Returns,
    /// fn mainImage(fragColor: ptr<function, vec4f>, fragCoord: vec2f)
    OutPointer,
    /// @fragment de l'utilisateur
    Entry(String),
}

/// Valeur Shadertoy correspondant au nom d'un uniform de l'utilisateur : (expression GLSL, taille, entier)
fn builtin_for(name: &str) -> Option<(&'static str, u32, bool)> {
    let n: String = name.chars().filter(|c| c.is_ascii_alphanumeric()).collect::<String>().to_ascii_lowercase();
    let n = n.trim_start_matches('u').to_string();
    let t = match n.as_str() {
        "time" | "itime" | "t" | "elapsed" | "globaltime" | "seconds" | "timeelapsed" | "elapsedtime" => ("iTime", 1, false),
        "resolution" | "iresolution" | "res" | "size" | "screensize" | "screen" | "viewport" | "canvas" | "dimensions"
        | "dims" | "canvassize" | "windowsize" | "screenresolution" | "outputsize" | "viewportsize" => ("iResolution", 3, false),
        "mouse" | "imouse" | "cursor" | "mousepos" | "pointer" => ("iMouse", 4, false),
        "frame" | "iframe" | "framecount" | "frameindex" | "framenum" | "framenumber" => ("iFrame", 1, true),
        "deltatime" | "dt" | "timedelta" | "itimedelta" | "delta" | "frametime" => ("iTimeDelta", 1, false),
        "date" | "idate" => ("iDate", 4, false),
        "framerate" | "iframerate" | "fps" => ("iFrameRate", 1, false),
        _ => return None,
    };
    Some(t)
}

/// Expression GLSL de type `glsl_ty` (float, int, uint, vecN, ivecN, uvecN, bool) à partir d'une valeur Shadertoy
fn convert_expr(glsl_ty: &str, src: &str, src_size: u32, src_int: bool) -> Option<String> {
    let (prefix, size) = match glsl_ty {
        "float" => ("", 1),
        "int" => ("i", 1),
        "uint" => ("u", 1),
        _ => {
            let (p, rest) = if let Some(r) = glsl_ty.strip_prefix("ivec") {
                ("i", r)
            } else if let Some(r) = glsl_ty.strip_prefix("uvec") {
                ("u", r)
            } else if let Some(r) = glsl_ty.strip_prefix("vec") {
                ("", r)
            } else {
                return None;
            };
            (p, rest.parse::<u32>().ok()?)
        }
    };
    let scalar = match prefix {
        "i" => "int",
        "u" => "uint",
        _ => "float",
    };
    let one = |s: String| -> String {
        if prefix == "u" {
            format!("uint(max({}, {}))", s, if src_int { "0" } else { "0.0" })
        } else if (prefix == "i") != src_int || prefix == "u" {
            format!("{}({})", scalar, s)
        } else {
            s
        }
    };
    if size == 1 {
        let s = if src_size == 1 { src.to_string() } else { format!("{}.x", src) };
        return Some(one(s));
    }
    let vec_ty = format!("{}vec{}", prefix, size);
    if src_size == 1 {
        return Some(format!("{}({})", vec_ty, one(src.to_string())));
    }
    let swz = &"xyzw"[..size.min(src_size) as usize];
    let mut parts = vec![format!("{}.{}", src, swz)];
    for _ in src_size..size {
        parts.push(format!("{}(0)", scalar));
    }
    Some(format!("{}({})", vec_ty, parts.join(", ")))
}

fn glsl_type_name(module: &naga::Module, ty: naga::Handle<naga::Type>) -> Option<String> {
    let scalar = |s: naga::Scalar| -> Option<(&'static str, &'static str)> {
        match (s.kind, s.width) {
            (ScalarKind::Float, 4) => Some(("float", "")),
            (ScalarKind::Sint, 4) => Some(("int", "i")),
            (ScalarKind::Uint, 4) => Some(("uint", "u")),
            _ => None,
        }
    };
    match module.types[ty].inner {
        TypeInner::Scalar(s) => scalar(s).map(|(n, _)| n.to_string()),
        TypeInner::Vector { size, scalar: s } => scalar(s).map(|(_, p)| format!("{}vec{}", p, size as u32)),
        _ => None,
    }
}

/// Trouve la ligne « … NAME … ; » d'une déclaration globale (hors fonctions) et la renvoie
fn find_global_decl(body: &str, name: &str) -> Option<(usize, usize)> {
    let mut depth = 0i32;
    let mut start = 0;
    for line in body.split_inclusive('\n') {
        let t = line.trim();
        if depth == 0 && t.ends_with(';') && !t.starts_with('#') && contains_word(t, name) {
            // déclaration : « type NAME », « type NAME[4] », « type NAME = … »
            let mut ok = false;
            if let Some(pos) = t.find(name) {
                let before = t[..pos].trim_end();
                let after = t[pos + name.len()..].trim_start();
                ok = !before.is_empty()
                    && before.chars().last().map(|c| is_ident_char(c) || c == ']').unwrap_or(false)
                    && (after.starts_with(';') || after.starts_with('=') || after.starts_with('['));
            }
            if ok {
                return Some((start, start + line.len()));
            }
        }
        for c in line.chars() {
            if c == '{' {
                depth += 1;
            } else if c == '}' {
                depth -= 1;
            }
        }
        start += line.len();
    }
    None
}

/// Nom que naga donne à un identifiant en GLSL (chiffre final ou mot réservé : « _ » ajouté)
fn find_decl_any(body: &str, name: &str) -> Option<(String, (usize, usize))> {
    for cand in [name.to_string(), format!("{}_", name)] {
        if let Some(r) = find_global_decl(body, &cand) {
            return Some((cand, r));
        }
    }
    None
}

pub fn wgsl_to_glsl(user: &str, kinds: &[u8; 4], extra_uniforms: &[String]) -> Result<GlslOut, WgslError> {
    let stripped = strip_comments(user);
    let base = format!("{}{}", user, prelude(&stripped, kinds, extra_uniforms));

    // 1) analyse sans point d'entrée : quel format ?
    let (module, _) = parse_validate(&base)?;
    let style = if let Some(ep) = module.entry_points.iter().find(|ep| ep.stage == ShaderStage::Fragment) {
        Style::Entry(ep.name.clone())
    } else {
        let f = module
            .functions
            .iter()
            .find(|(_, f)| f.name.as_deref() == Some("mainImage"))
            .map(|(_, f)| f)
            .ok_or_else(|| err("Pas de fonction mainImage() ni de point d'entrée @fragment"))?;
        match f.arguments.len() {
            1 if f.result.is_some() => Style::Returns,
            2 if matches!(module.types[f.arguments[0].ty].inner, TypeInner::Pointer { .. }) => Style::OutPointer,
            _ => {
                return Err(err(
                    "mainImage doit être « fn mainImage(fragCoord: vec2f) -> vec4f » ou « fn mainImage(fragColor: ptr<function, vec4f>, fragCoord: vec2f) »",
                ))
            }
        }
    };

    // 2) point d'entrée
    let (source, entry) = match &style {
        Style::Returns => (
            format!("{}@fragment fn stfx_entry() -> @location(0) vec4f {{ return mainImage(stfx_fc); }}\n", base),
            "stfx_entry".to_string(),
        ),
        Style::OutPointer => (
            format!(
                "{}@fragment fn stfx_entry() -> @location(0) vec4f {{ var c = vec4f(0.0, 0.0, 0.0, 1.0); mainImage(&c, stfx_fc); return c; }}\n",
                base
            ),
            "stfx_entry".to_string(),
        ),
        Style::Entry(name) => (base.clone(), name.clone()),
    };
    let (mut module, _) = parse_validate(&source)?;
    // la fonction de l'utilisateur ne doit pas porter le nom de notre mainImage(out vec4, in vec2)
    for (_, f) in module.functions.iter_mut() {
        if f.name.as_deref() == Some("mainImage") {
            f.name = Some("stfx_user_mainImage".into());
        }
    }
    let flags = ValidationFlags::all() & !ValidationFlags::CONTROL_FLOW_UNIFORMITY;
    let info = Validator::new(flags, Capabilities::all()).validate(&module).map_err(|e| err(error_chain(e.as_inner())))?;
    // constantes « override » : valeurs par défaut
    let (module, info) = naga::back::pipeline_constants::process_overrides(
        &module,
        &info,
        Some((ShaderStage::Fragment, entry.as_str())),
        &naga::back::PipelineConstants::default(),
    )
    .map_err(|e| err(format!("override : {}", error_chain(&e))))?;

    // 3) GLSL
    let options = glsl::Options {
        version: glsl::Version::Desktop(410),
        writer_flags: glsl::WriterFlags::empty(),
        binding_map: Default::default(),
        zero_initialize_workgroup_memory: true,
    };
    let pipeline = glsl::PipelineOptions { shader_stage: ShaderStage::Fragment, entry_point: entry.clone(), multiview: None };
    let mut out = String::new();
    let reflection = {
        let mut writer = glsl::Writer::new(&mut out, &module, &info, &options, &pipeline, naga::proc::BoundsCheckPolicies::default())
            .map_err(|e| err(format!("GLSL : {}", error_chain(&e))))?;
        writer.write().map_err(|e| err(format!("GLSL : {}", error_chain(&e))))?
    };

    // 4) retouches du GLSL
    let mut extensions = String::new();
    let mut body = String::new();
    for line in out.lines() {
        let t = line.trim_start();
        if t.starts_with("#version") || t.starts_with("precision ") {
            continue;
        }
        if t.starts_with("#extension") {
            extensions.push_str(line);
            extensions.push('\n');
            continue;
        }
        body.push_str(line);
        body.push('\n');
    }

    // textures : nom combiné (texture + sampler) -> iChannelN
    let mut user_tex: Vec<(u32, u32, naga::Handle<naga::GlobalVariable>)> = Vec::new();
    for (_, map) in reflection.texture_mapping.iter() {
        let gv = &module.global_variables[map.texture];
        let is_ours = gv.name.as_deref().map(|n| n.starts_with("iChannel") && n.len() == 9).unwrap_or(false);
        if !is_ours {
            if let Some(b) = &gv.binding {
                if !user_tex.iter().any(|t| t.2 == map.texture) {
                    user_tex.push((b.group, b.binding, map.texture));
                }
            }
        }
    }
    user_tex.sort();
    let mut channel_of = |h: naga::Handle<naga::GlobalVariable>| -> Option<usize> {
        let gv = &module.global_variables[h];
        if let Some(n) = gv.name.as_deref() {
            if n.len() == 9 && n.starts_with("iChannel") {
                return n[8..].parse::<usize>().ok().filter(|i| *i < 4);
            }
        }
        user_tex.iter().position(|t| t.2 == h).filter(|i| *i < 4)
    };
    let mut renames: Vec<(String, String)> = Vec::new();
    for (combined, map) in reflection.texture_mapping.iter() {
        match channel_of(map.texture) {
            Some(i) => renames.push((combined.clone(), format!("iChannel{}", i))),
            None => return Err(err("Plus de 4 textures : Shader Loader n'en gère que 4 (iChannel0..3)")),
        }
        if let TypeInner::Image { dim, arrayed, class, .. } = module.types[module.global_variables[map.texture].ty].inner {
            if arrayed || !matches!(class, naga::ImageClass::Sampled { .. }) {
                return Err(err("Textures « array », de profondeur ou de stockage non prises en charge"));
            }
            let _ = dim == ImageDimension::D2;
        }
    }
    for (combined, _) in &renames {
        if let Some((s, e)) = find_global_decl(&body, combined) {
            body.replace_range(s..e, "");
        }
    }
    for (from, to) in &renames {
        body = replace_word(&body, from, to);
    }

    // uniforms Shadertoy et réglages (variables privées) : déclaration retirée, nom d'origine rétabli
    let mut names: Vec<String> = BUILTINS.iter().map(|(n, _)| n.to_string()).collect();
    names.extend(extra_uniforms.iter().cloned());
    for n in &names {
        if let Some((actual, (s, e))) = find_decl_any(&body, n) {
            body.replace_range(s..e, "");
            if actual != *n {
                body = replace_word(&body, &actual, n);
            }
        }
    }

    // uniforms de l'utilisateur (WebGPU) : variable globale remplie d'après le nom des champs
    let mut fill = String::new();
    for (h, block) in reflection.uniforms.iter() {
        let gv = &module.global_variables[*h];
        if gv.space != AddressSpace::Uniform {
            continue;
        }
        // « layout(std140) uniform X_block_0Fragment { X _group_0_binding_0_fs; }; » -> « X _group_0_binding_0_fs; »
        let mut decl_type = None;
        let mut gname = String::new();
        if let Some(pos) = body.find(&format!("uniform {} {{", block)) {
            let line_start = body[..pos].rfind('\n').map(|k| k + 1).unwrap_or(0);
            let line_end = body[pos..].find('\n').map(|k| pos + k + 1).unwrap_or(body.len());
            let line = body[line_start..line_end].to_string();
            if let (Some(a), Some(b)) = (line.find('{'), line.rfind('}')) {
                let inner = line[a + 1..b].trim().trim_end_matches(';').trim().to_string();
                let mut words = inner.split_whitespace();
                decl_type = words.next().map(|s| s.to_string());
                gname = words.last().unwrap_or("").to_string();
                body.replace_range(line_start..line_end, &format!("{};\n", inner));
            }
        }
        if gname.is_empty() {
            continue;
        }
        match &module.types[gv.ty].inner {
            TypeInner::Struct { members, .. } => {
                // noms des champs tels qu'écrits en GLSL : « struct X { … }; »
                let Some(tyname) = decl_type else { continue };
                let Some(sp) = body.find(&format!("struct {} {{", tyname)) else { continue };
                let Some(se) = body[sp..].find("};") else { continue };
                let glsl_members: Vec<String> = body[sp..sp + se]
                    .lines()
                    .skip(1)
                    .filter_map(|l| l.trim().strip_suffix(';').and_then(|d| d.split_whitespace().last()).map(|s| s.to_string()))
                    .collect();
                for (k, m) in members.iter().enumerate() {
                    let (Some(mname), Some(gm)) = (m.name.as_deref(), glsl_members.get(k)) else { continue };
                    let Some((src, size, is_int)) = builtin_for(mname) else { continue };
                    let Some(gt) = glsl_type_name(&module, m.ty) else { continue };
                    if let Some(e) = convert_expr(&gt, src, size, is_int) {
                        let _ = writeln!(fill, "\t{}.{} = {};", gname, gm, e);
                    }
                }
            }
            _ => {
                let Some(n) = gv.name.as_deref() else { continue };
                let Some((src, size, is_int)) = builtin_for(n) else { continue };
                let Some(gt) = glsl_type_name(&module, gv.ty) else { continue };
                if let Some(e) = convert_expr(&gt, src, size, is_int) {
                    let _ = writeln!(fill, "\t{} = {};", gname, e);
                }
            }
        }
    }

    // sortie du fragment : variable globale ordinaire ; entrées « varying » : calculées depuis fragCoord
    let mut out_var = None;
    let mut varyings = String::new();
    let mut new_body = String::new();
    for line in body.lines() {
        let t = line.trim();
        if t.starts_with("layout(location = 0) out ") || (t.starts_with("layout(") && t.contains(") out ")) {
            let decl = t[t.find(") out ").unwrap() + 6..].trim_end_matches(';').trim();
            let mut it = decl.split_whitespace();
            let (ty, name) = (it.next().unwrap_or("vec4"), it.next().unwrap_or("stfx_o"));
            if out_var.is_none() {
                out_var = Some((ty.to_string(), name.to_string()));
            }
            let _ = writeln!(new_body, "{} {};", ty, name);
            continue;
        }
        if (t.starts_with("smooth in ") || t.starts_with("flat in ") || t.starts_with("in ")) && t.ends_with(';') && !t.contains('(') {
            let decl = t.trim_end_matches(';');
            let parts: Vec<&str> = decl.split_whitespace().collect();
            if parts.len() >= 2 {
                let (ty, name) = (parts[parts.len() - 2], parts[parts.len() - 1]);
                // ce que produirait un vertex shader plein écran : uv de 0 à 1
                let e = match ty {
                    "vec2" => "stfx_uv",
                    "vec3" => "vec3(stfx_uv, 0.0)",
                    "vec4" => "vec4(stfx_uv, 0.0, 1.0)",
                    "float" => "stfx_uv.x",
                    _ => "",
                };
                if !e.is_empty() {
                    let _ = writeln!(new_body, "{} {};", ty, name);
                    let _ = writeln!(varyings, "\t{} = {};", name, e);
                    continue;
                }
            }
        }
        new_body.push_str(line);
        new_body.push('\n');
    }
    let mut body = new_body;
    // position : origine en haut à gauche en WebGPU, en bas à gauche en GLSL / Shadertoy
    let uses_fc4 = contains_word(&body, "gl_FragCoord");
    if uses_fc4 {
        body = replace_word(&body, "gl_FragCoord", "stfx_fragcoord4");
    }
    // void main() -> fonction appelée par notre mainImage
    let main_pos = body.rfind("void main()").ok_or_else(|| err("GLSL : main() introuvable"))?;
    body.replace_range(main_pos..main_pos + "void main()".len(), "void stfx_wgsl_main()");

    let (_, out_name) = out_var.clone().unwrap_or(("vec4".into(), String::new()));
    let mut w = String::new();
    if uses_fc4 {
        w.push_str("vec4 stfx_fragcoord4;\n");
    }
    w.push_str("void mainImage( out vec4 fragColor, in vec2 fragCoord )\n{\n");
    if find_global_decl(&body, "stfx_fc").is_some() {
        w.push_str("\tstfx_fc = fragCoord;\n");
    }
    if uses_fc4 {
        match style {
            Style::Entry(_) => w.push_str("\tstfx_fragcoord4 = vec4( fragCoord.x, iResolution.y - fragCoord.y, gl_FragCoord.zw );\n"),
            _ => w.push_str("\tstfx_fragcoord4 = vec4( fragCoord, gl_FragCoord.zw );\n"),
        }
    }
    if !varyings.is_empty() {
        w.push_str("\tvec2 stfx_uv = fragCoord / iResolution.xy;\n");
        w.push_str(&varyings);
    }
    w.push_str(&fill);
    w.push_str("\tstfx_wgsl_main();\n");
    if out_name.is_empty() {
        w.push_str("\tfragColor = vec4( 0.0, 0.0, 0.0, 1.0 );\n");
    } else {
        let _ = writeln!(w, "\tfragColor = vec4( {} );", out_name);
    }
    w.push_str("}\n");
    // stfx_fragcoord4 doit être déclaré avant son usage
    let body = if uses_fc4 { format!("vec4 stfx_fragcoord4;\n{}", body) } else { body };
    let w = if uses_fc4 { w.replacen("vec4 stfx_fragcoord4;\n", "", 1) } else { w };
    Ok(GlslOut { extensions, body: format!("{}{}", body, w) })
}

//------------------------------------------------------------------ interface C

/// Traduit `wgsl` (UTF-8). `kinds` : 4 caractères, type de iChannel0..3 ('2' = 2D, 'c' = cubemap,
/// '3' = volume). `uniforms` : noms des réglages (variables privées devenues uniforms), un par ligne.
/// Retour 1 : `*out` = directives #extension, puis une ligne « //@@BODY@@ », puis le GLSL.
/// Retour 0 : `*out` = « ligne\tcolonne\tmessage ». Libérer `*out` avec stfx_wgsl_free.
#[no_mangle]
pub unsafe extern "C" fn stfx_wgsl_to_glsl(wgsl: *const c_char, kinds: *const c_char, uniforms: *const c_char, out: *mut *mut c_char) -> i32 {
    let text = |p: *const c_char| -> String {
        if p.is_null() {
            String::new()
        } else {
            CStr::from_ptr(p).to_string_lossy().into_owned()
        }
    };
    let src = text(wgsl);
    let k = text(kinds).into_bytes();
    let mut kk = [b'2'; 4];
    for i in 0..4.min(k.len()) {
        kk[i] = k[i];
    }
    let extra: Vec<String> = text(uniforms).lines().map(|s| s.trim().to_string()).filter(|s| !s.is_empty()).collect();
    let result = std::panic::catch_unwind(|| wgsl_to_glsl(&src, &kk, &extra));
    let (code, s) = match result {
        Ok(Ok(g)) => (1, format!("{}//@@BODY@@\n{}", g.extensions, g.body)),
        Ok(Err(e)) => (0, format!("{}\t{}\t{}", e.line, e.column, e.message)),
        Err(_) => (0, "0\t0\tErreur interne du traducteur WGSL".to_string()),
    };
    if !out.is_null() {
        *out = CString::new(s.replace('\0', " ")).unwrap_or_default().into_raw();
    }
    code
}

#[no_mangle]
pub unsafe extern "C" fn stfx_wgsl_free(p: *mut c_char) {
    if !p.is_null() {
        drop(CString::from_raw(p));
    }
}
