# Shader Loader — notes pour Claude Code

Shader Loader (ancien nom : ShaderToyFX, qui reste le nom du dépôt et du namespace) est un plugin **FFGL 2 pour Resolume** (Windows 64 bits). Il charge et joue des shaders de **Shadertoy, SHADERed, ShaderKit, FragCoord, Shaderoo et NEORT**, expose leurs réglages comme paramètres Resolume, et peut :
- exporter un shader en **plugin FFGL autonome** (une DLL à son nom) ;
- être piloté par **Claude Desktop / Claude Code** via un serveur MCP local ;
- améliorer un shader avec l'API Claude.

L'utilisateur parle français : réponds en français. Les textes de l'interface sont en français.

## Compiler

Windows, Visual Studio (C++) + CMake + **Rust (cargo)** pour le WGSL. Les dépendances (glslang, SPIRV-Cross, pugixml, miniz, glm) sont téléchargées à la configuration (FetchContent) ; le reste est dans `third_party/`. Le traducteur WGSL (`wgsl/`, crate Rust avec naga) est compilé par cargo en bibliothèque statique (runtime C statique via `wgsl/.cargo/config.toml`) ; sans cargo, `STFX_WGSL` passe à OFF et le plugin est compilé sans WGSL.

```
cmake -B build -A x64
cmake --build build --config Release
```

Sortie dans `build\Release\` :
- `ShaderLoader.dll` (effet) et `ShaderLoader_Source.dll` (source) : même code, `STFX_SOURCE` défini pour la source ;
- `ShaderLoaderMCP.exe` : serveur MCP, **intégré dans les DLL** à la compilation (`tools/mcp/embed.cmake` génère `McpExeBlob.cpp`).

Installation : copier les deux DLL dans `C:\Users\daren\Documents\Resolume Arena\Extra Effects`, **Resolume fermé** (sinon fichiers verrouillés), puis relancer Resolume.

La CI GitHub (`.github/workflows/build.yml`, MSVC) produit `ShaderLoader-win64.zip` et l'extension Claude Desktop `.mcpb` (`npx -y @anthropic-ai/mcpb pack`). Les releases GitHub sont créées par l'utilisateur.

Une compilation MinGW (Linux) existe aussi : `mingw.cmake`, `cmake/mingw-compat`.

## Organisation du code (`src/`, namespace `stfx`)

| Fichier | Rôle |
|---|---|
| `Plugin.cpp/.h` | Le plugin FFGL : paramètres Resolume, cycle de vie, rendu, export, valeurs par défaut |
| `Instance.cpp/.h` | État partagé d'une instance (`InstanceShared`) entre le rendu, le panneau et le pont MCP |
| `Panel.cpp/.h` | Fenêtre ImGui « Shader Library » : onglets SHADERTOY, AUTRES SITES, LIEN, FICHIER, LOCAL, ÉDITEUR, PRÉFÉRENCES |
| `Preview.cpp/.h` | Aperçus animés dans le panneau |
| `ShaderDoc.cpp/.h` | Modèle d'un shader (passes, canaux, réglages) ; lecture JSON Shadertoy / GLSL ; `SerializeDoc` ; `ApplyDocEdits` (code, rebranchement des canaux, ajout de Buffer A–D) |
| `Params.cpp` | Détection des réglages dans le code → sliders (voir plus bas) ; `RewriteParamDefaults` |
| `GlslGen.cpp`, `Renderer.cpp` | Génération GLSL et rendu multi-passes (buffers en `GL_RGBA32F`) |
| `Sites.cpp`, `SitesWeb.cpp` | Conversion et téléchargement depuis chaque site |
| `ShadertoyApi.cpp`, `Net.cpp` | API Shadertoy, HTTP (WinHTTP) |
| `Export.cpp/.h` | Plugin autonome (`standalone::`) |
| `Wgsl.cpp/.h`, `wgsl/` | Shaders WGSL : traduction en GLSL 4.10 par naga (Rust, `wgsl/src/lib.rs`, interface C `stfx_wgsl_to_glsl`), cache des traductions |
| `Updates.cpp/.h`, `Version.h` | Version du plugin ; bandeau « nouvelle version » (dernière release GitHub, une fois par session) |
| `Bridge.cpp/.h` | Serveur de tube nommé par instance pour le MCP |
| `Claude.cpp/.h` | Améliorateur via l'API Claude ; `CheckCompiles` (glslang) |
| `ClaudeDesktop.cpp/.h` | Bouton « Connecter à Claude Desktop » (écrit `claude_desktop_config.json`) |
| `Recipes.h` | Recettes d'amélioration prêtes à l'emploi (ex. diffusion selon la texture d'entrée) |
| `License.cpp/.h` | Détection indicative de la licence d'un shader |
| `sed/` | Projets SHADERed (et Godot) : archive, compilation, géométrie, modèles .obj |
| `tools/mcp/` | `ShaderLoaderMCP.cpp` (serveur MCP stdio), `manifest.json` (extension .mcpb) |

## Concepts à connaître

**Réglages (sliders).** `Params.cpp` transforme en uniforms les `const float/int`, `#define` numériques et `const vecN` au niveau global du code. Un commentaire en fin de ligne fixe la plage :
```glsl
const float SPEED   = 1.0;  // 0 4                  min max (un 3e nombre = défaut : éviter des nombres dans la description)
const int   SHADOWS = 1;    // 0 1                  entier 0..1 = interrupteur
const int   MODE    = 0;    // 0 3 : Lisse|Rouille|Brillant|Brossé   libellés après « : » = liste déroulante
```
Interrupteurs et listes ne sont de vrais interrupteurs/listes que dans un plugin exporté (le type d'un paramètre FFGL est fixé à la création).

**Jusqu'à 96 sliders, numéros de paramètres stables.** Les 24 premiers sont `PT_USER0..+23` ; les suivants sont **ajoutés en fin d'enum** (`PT_USER_EXTRA0`) pour ne pas décaler les paramètres des compositions Resolume existantes. Toujours passer par `UserParamId(i)` / `UserParamOf(index)`, et **ne jamais insérer ni réordonner un paramètre** dans l'enum de `Plugin.h` : ajouter à la fin.

**Plugin autonome.** Copie de la DLL + en fin de fichier : `[JSON][uint64 taille]["STFXPLAY"]`. Le JSON contient `name` (16 caractères max), `id` (4 caractères, `MakePluginId`), `type` (effect|source), `doc` (le shader), `params`, `kinds` (type de chaque réglage), `media` (base64). Au chargement, `standalone::Get()` donne nom, ID et type au plugin ; le shader est déposé dans `Documents\ShaderToyFX\media\plugins\`. Modifier ce fichier déposé ne change pas le plugin.

**Pont MCP.** Chaque instance ouvre `\\.\pipe\ShaderLoaderBridge-<pid>-<effect|source>-<adresse>`. Commandes JSON : list, get, update, save, revert, capture, export. `ShaderLoaderMCP.exe` les expose en outils : `list_instances`, `get_shader`, `update_shader`, `capture_output`, `save_shader`, `revert_shader`, `export_plugin` ; prompts `ameliorer_effet` et `diffuser_texture`. Ajouter un outil = commande dans `Bridge.cpp` + outil dans `ShaderLoaderMCP.cpp` + entrée dans `manifest.json`.

**WGSL.** `ShaderDoc::wgsl` : le code des passes et du Common est en WGSL (fichier `.wgsl`, code collé reconnu par `LooksLikeWgsl`, ou JSON dont les passes ont `"language": "wgsl"`). Il reste en WGSL dans l'éditeur, le MCP et les fichiers ; `BuildFragmentSource` le traduit à chaque compilation. Formats : `fn mainImage(fragCoord: vec2f) -> vec4f`, `fn mainImage(fragColor: ptr<function, vec4f>, fragCoord: vec2f)`, ou un `@fragment` WebGPU (ses uniforms `time`, `resolution`, `mouse`, `frame`… sont remplis d'après leur nom, ses textures vont sur iChannel0..3 dans l'ordre des bindings, ses `@location` d'entrée reçoivent l'uv). Le traducteur ajoute après le code de l'utilisateur un préambule (`var<private> iTime…`, textures `iChannelN`, samplers `iChannelN_sampler`, `bilinear`, `nearest`…), puis retouche le GLSL de naga (déclarations retirées, noms rétablis, `main` → `stfx_wgsl_main`, enveloppe `mainImage`). Sliders : `const NOM: f32 = 1.0; // min max` devient `var<private>` puis uniform (`ExtractWgslParams`, `ApplyWgslParamRewrites`). Non pris en charge : `@compute` (compute.toys). Test sans Resolume : `cmake --build build --config Release --target wgsl_check`, puis `build\Release\wgsl_check.exe fichier… [-v]` ; exemples dans `wgsl/tests_wgsl/`.

**Bibliothèque de l'utilisateur** : `C:\Users\daren\Documents\ShaderToyFX\` (un dossier par site, `Local` pour ses propres shaders).

## Règles

- **Versions** : quand on publie, monter la version dans `src/Version.h`, `tools/mcp/manifest.json` et `kVersion` de `ShaderLoaderMCP.cpp`. Le tag de la release GitHub (`v1.27.0`) doit correspondre : le bandeau « nouvelle version » compare `STFX_VERSION` au tag de la dernière release.
- **Pas de `thread_local std::string`** (ni objet non trivial en `thread_local`) dans la DLL : a fait planter Resolume.
- Les appels réseau et l'export tournent dans des threads ; ne jamais toucher à OpenGL hors du thread de rendu Resolume.
- **Sites** : utiliser les API ou pages publiques ; **ne jamais contourner Cloudflare** ni extraire/réutiliser une clé d'API d'un site.
- **Dépôt public** : ne pas y mettre de shaders d'autres auteurs (ils ont leur licence), ni de clés.
- Commits : messages en français, auteur indifférent.
- Code : C++17, tabulations, accolades sur leur propre ligne, commentaires en français.

## Tester

- **Windows** : compiler, installer, relancer Resolume. Avec Claude, `list_instances` puis `capture_output` permettent de voir le rendu d'une instance dont le clip joue.
- **Linux** (`tests/`, voir `tests/README.md`) : bancs d'essai OpenGL 4.1 sous `xvfb-run` (`gltest`, `fidelity`, `paramtest`…). Lancer depuis `tests/fixtures`. `minihost.cpp` est un mini hôte FFGL.
