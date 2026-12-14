// ShaderToyFX - modèle CPU d'un shader Shadertoy (passes, entrées, médias)
#pragma once
#include <string>
#include <vector>
#include <memory>
#include <cstdint>

namespace stfx
{
enum class ChannelKind
{
	None,
	Input,   // la texture d'entrée Resolume (clip/couche sous l'effet)
	Audio,   // FFT Resolume -> texture 512x2 façon Shadertoy
	Keyboard,// texture 256x3 vide
	Buffer,  // Buffer A..D
	Texture, // image 2D
	Cubemap, // 6 faces
	Volume   // texture 3D (.bin Shadertoy)
};

enum class Filter
{
	Nearest,
	Linear,
	Mipmap
};

struct ImageData
{
	int width  = 0;
	int height = 0;
	int depth  = 1;// >1 pour les volumes
	int faces  = 1;// 6 pour les cubemaps
	int comps  = 4;// 1 ou 4 composantes
	bool isFloat = false;
	std::vector< uint8_t > data;// faces contiguës
};

struct ChannelDesc
{
	ChannelKind kind = ChannelKind::None;
	int buffer       = -1;// index du buffer (0..3) si kind == Buffer
	Filter filter    = Filter::Linear;
	bool repeat      = false;
	bool vflip       = true;
	std::string src; // chemin média Shadertoy (/media/a/xxx.png) ou fichier local
	std::shared_ptr< const ImageData > image;
};

struct PassDesc
{
	std::string name;     // "Image", "Buffer A", ...
	bool isImage    = false;
	int bufferIndex = -1; // 0..3 pour Buffer A..D
	int jsonIndex   = -1; // index dans renderpass[] du JSON d'origine
	std::string code;
	ChannelDesc ch[ 4 ];
};

// Paramètre exposé dans Resolume (slider). Sources :
//  - uniform float/int déclaré par l'utilisateur ("uniform float vitesse; // 0 5 1")
//  - #define NOM 1.5 et const float/int/vecN globaux, convertis en uniforms à la compilation
enum class ParamSource
{
	Uniform,
	Define,
	Const
};

struct UserParam
{
	std::string name;   // nom affiché ("SPEED", "COLOR.g")
	std::string uniform;// identifiant GLSL
	ParamSource source = ParamSource::Uniform;
	int comp    = -1;// composante 0..3 pour un vecN, -1 = scalaire
	int vecSize = 1;
	bool isInt  = false;
	float minV  = 0.0f;
	float maxV  = 1.0f;
	float def   = 0.5f;
	std::vector< std::string > labels;// « // 0 3 : Lisse|Rouille|… » : liste déroulante dans un plugin exporté
};

// entier 0..1 sans libellés : interrupteur ; entier avec un libellé par valeur : liste déroulante
inline bool UserParamIsBool( const UserParam& p ) { return p.isInt && p.vecSize == 1 && p.minV == 0.0f && p.maxV == 1.0f && p.labels.empty(); }
inline bool UserParamIsOption( const UserParam& p )
{
	return p.isInt && p.vecSize == 1 && !p.labels.empty() && (int)p.labels.size() == (int)( p.maxV - p.minV ) + 1;
}

static const int kMaxUserParams = 96;

// Slider Resolume (0..1) -> valeur réelle. Le milieu (0.5 = valeur par défaut de tout slider FFGL)
// donne toujours la valeur d'origine du shader. Pour les plages détectées automatiquement (symétriques
// autour de cette valeur), c'est exactement une échelle linéaire min..max.
inline float UserParamValue( const UserParam& p, float n )
{
	n       = n < 0.0f ? 0.0f : ( n > 1.0f ? 1.0f : n );
	float d = p.def < p.minV ? p.minV : ( p.def > p.maxV ? p.maxV : p.def );
	if( n <= 0.5f )
		return p.minV + ( n / 0.5f ) * ( d - p.minV );
	return d + ( ( n - 0.5f ) / 0.5f ) * ( p.maxV - d );
}
static const float kUserParamDefaultNorm = 0.5f;

namespace sed
{
struct Project;
}

struct ShaderDoc
{
	std::string id;// id Shadertoy (6 caractères) si connu
	std::string title;
	std::string author;
	std::string description;
	std::string sourcePath;// fichier d'où vient le shader
	std::string common;
	std::vector< PassDesc > passes;// buffers dans l'ordre d'exécution, puis Image en dernier
	std::vector< UserParam > params;
	std::vector< std::string > warnings;
	std::string rawJson;// JSON Shadertoy normalisé (vide pour un .glsl)
	// projet SHADERed (.sprj) ou shader Godot : rendu par sed::Renderer au lieu des passes Shadertoy
	std::shared_ptr< sed::Project > sed;
	std::string languages;// langages du projet (« HLSL, GLSL »…), pour l'affichage
	bool wgsl = false;    // code des passes (et Common) en WGSL, traduit en GLSL par naga (Wgsl.h)
	bool IsShadered() const { return sed != nullptr; }

	const PassDesc* ImagePass() const;
	int BufferCount() const;
};

// Modification d'un shader (pont Claude Desktop, améliorateur) : code, branchement des canaux, passes ajoutées
struct PassEdit
{
	std::string name;// "Image", "Buffer A".."Buffer D" (un buffer absent est ajouté)
	bool hasCode = false;
	std::string code;
	std::vector< std::pair< int, std::string > > channels;// (0..3, "input" | "buffer A".."buffer D" | "audio" | "none")
};
// common : nouveau code Common (nullptr = inchangé). Faux + err si une consigne est invalide.
bool ApplyDocEdits( ShaderDoc& doc, const std::string* common, const std::vector< PassEdit >& edits, std::string& err );

// Analyse un texte (JSON Shadertoy ou GLSL "mainImage") -> ShaderDoc (sans médias)
bool ParseShaderSource( const std::string& text, const std::string& pathHint, ShaderDoc& doc, std::string& err );

// Charge les images/cubemaps/volumes référencés (cache local, téléchargement si absent)
void ResolveMedia( ShaderDoc& doc, bool allowDownload );

// Charge une image (png, jpg, bmp, tga, gif, hdr…) en RGBA8, retournée verticalement si vflip
std::shared_ptr< ImageData > LoadImageFile( const std::string& path, bool vflip, std::string& err );

// Lecture + analyse + médias (Shadertoy .json/.glsl, projet SHADERed .sprj, shader Godot .gdshader)
bool LoadShaderFile( const std::string& path, ShaderDoc& doc, std::string& err );
bool IsShaderedPath( const std::string& path );

// Plage automatique d'un slider autour de la valeur v (milieu = v)
void GuessRange( UserParam& p, float v );

// Détecte les paramètres réglables (uniforms, #define et const numériques) -> doc.params
void ExtractUserParams( ShaderDoc& doc );

// Réécrit le code (Common et passes) pour que la valeur par défaut de chaque paramètre devienne value[ i ]
// (valeurs réelles, dans l'ordre de doc.params). La plage actuelle est gardée (« // min max défaut »).
// Retourne le nombre de valeurs modifiées.
int RewriteParamDefaults( ShaderDoc& doc, const std::vector< float >& values );
// Réécrit le code pour transformer les #define / const retenus en uniforms (numéros de ligne conservés)
std::string ApplyParamRewrites( const std::string& code, const std::vector< UserParam >& params );
// Même chose en WGSL : les const retenues deviennent des « var<private> » (uniforms après traduction)
std::string ApplyWgslParamRewrites( const std::string& code, const std::vector< UserParam >& params );
// Initialise à zéro les variables locales déclarées sans valeur (« vec3 c; »), comme WebGL/ANGLE sur
// Shadertoy : sans ça, certains drivers renvoient des valeurs aléatoires.
std::string ZeroInitLocals( const std::string& code );
// Renomme les identifiants autorisés en WebGL2 mais réservés en GLSL desktop (char, sample, buffer…)
std::string RenameReservedWords( const std::string& code );
// pow() -> stfx_pow() dans le corps des fonctions (hors initialisations constantes)
std::string RewritePowCalls( const std::string& code );

// Re-sérialise le shader (après édition) : JSON si d'origine JSON, sinon GLSL
std::string SerializeDoc( const ShaderDoc& doc, std::string& extension );

// Le shader par défaut (passthrough pour l'effet, dégradé pour la source)
ShaderDoc DefaultDoc( bool isSource );

// Normalise une réponse d'API / un export Shadertoy en objet "Shader" JSON (texte)
bool NormalizeShadertoyJson( const std::string& text, std::string& normalized, std::string& err );
}//namespace stfx
