// Shader Loader - shaders WGSL (WebGPU), traduits en GLSL 4.10 par naga (bibliothèque Rust, dossier wgsl/)
//
// Formats acceptés pour une passe (le Common est placé devant) :
//  - façon Shadertoy : fn mainImage(fragCoord: vec2f) -> vec4f
//                      ou fn mainImage(fragColor: ptr<function, vec4f>, fragCoord: vec2f)
//    iResolution, iTime, iTimeDelta, iFrame, iMouse, iDate… et les textures iChannel0..3 sont fournis
//    (samplers iChannel0_sampler.., nearest, bilinear, trilinear, nearest_repeat, bilinear_repeat) ;
//  - WGSL WebGPU : @fragment fn …(@builtin(position) p: vec4f) -> @location(0) vec4f, avec ses propres
//    uniforms (time, resolution, mouse, frame… remplis d'après leur nom) et textures (iChannel0..3
//    dans l'ordre des bindings).
#pragma once
#include <string>
#include "ShaderDoc.h"

namespace stfx
{
// Vrai si le plugin a été compilé avec le traducteur WGSL
bool WgslAvailable();

// Le texte ressemble-t-il à du WGSL (fn …, @fragment, vec4f…) plutôt qu'à du GLSL ?
bool LooksLikeWgsl( const std::string& text );

// Traduit une passe WGSL. extensions : directives #extension à placer après #version.
// body : GLSL qui définit void mainImage( out vec4, in vec2 ). err : « [Image ligne 3] … ».
bool TranslateWgslPass( const ShaderDoc& doc, const PassDesc& pass, std::string& extensions, std::string& body, std::string& err );
}//namespace stfx
