// ShaderToyFX - plugin FFGL (effet ou source selon STFX_SOURCE)
#pragma once
#include <ffgl/FFGLPluginSDK.h>
#include <chrono>
#include <string>
#include <vector>
#include <memory>
#include <mutex>
#include "Renderer.h"
#include "Instance.h"

enum ParamIndex : unsigned int
{
	PT_SHADER = 0,
	PT_BROWSE,
	PT_RANDOM,
	PT_RANDOM_FROM,  // liste déroulante : Bibliothèque / Shadertoy en ligne / dossiers
	PT_RANDOM_FOLDER,// texte caché : nom du dossier choisi (sauvé dans la composition)
	PT_RESTART,
	PT_SPEED,
	PT_MOUSE_X,
	PT_MOUSE_Y,
	PT_MOUSE_CLICK,
	PT_SHADER_ALPHA,
	PT_AUDIO_GAIN,
	PT_FFT,
	PT_MASK_ON,
	PT_MASK_SOURCE,
	PT_MASK_THRESHOLD,
	PT_MASK_SOFTNESS,
	PT_MASK_INVERT,
	PT_CH_FIRST,// pour chaque iChannel : source (option) puis image (fichier)
	PT_CH_LAST = PT_CH_FIRST + 7,
	PT_INPUT_FIT,// cadrage de l'entrée Resolume : étirer / contenir / remplir / 1:1
	PT_ASPECT_FIX,// pour les shaders qui étirent uv.x par le ratio de l'écran
	PT_USER0,
	// ajoutés après les sliders pour ne pas décaler les paramètres des compositions existantes
	PT_MODEL0 = PT_USER0 + 24,// modèles .obj d'un projet SHADERed, remplaçables
	PT_MODEL1,
	PT_MODEL_FIT,
	PT_SAVE_DEFAULTS,// bouton : valeurs actuelles des sliders -> valeurs par défaut du shader
	PT_USER_EXTRA0,// sliders 25 à 64 (ajoutés en fin de liste, même raison)
	PT_COUNT = PT_USER_EXTRA0 + stfx::kMaxUserParams - 24
};

// numéro de paramètre FFGL du slider i (0..63), et inversement (-1 si ce n'est pas un slider)
inline unsigned int UserParamId( size_t i ) { return i < 24 ? PT_USER0 + (unsigned)i : PT_USER_EXTRA0 + (unsigned)( i - 24 ); }
inline int UserParamOf( unsigned int index )
{
	if( index >= PT_USER0 && index < PT_USER0 + 24 )
		return (int)( index - PT_USER0 );
	if( index >= PT_USER_EXTRA0 && index < PT_COUNT )
		return 24 + (int)( index - PT_USER_EXTRA0 );
	return -1;
}

class ShaderToyFX : public CFFGLPlugin
{
public:
	ShaderToyFX();
	~ShaderToyFX() override;

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult DeInitGL() override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;

	FFResult SetFloatParameter( unsigned int index, float value ) override;
	float GetFloatParameter( unsigned int index ) override;
	FFResult SetTextParameter( unsigned int index, const char* value ) override;
	char* GetTextParameter( unsigned int index ) override;
	char* GetParameterDisplay( unsigned int index ) override;

private:
	void ApplyPending();
	void ApplyUserParams( const std::vector< stfx::UserParam >& params, bool resetValues, bool keepHostValues );
	void ResetClock();
	void UpdateChannelParams( bool raiseEvents );
	void RequestChannelImage( int ch, const std::string& path );
	static unsigned int ChSrc( int ch ) { return PT_CH_FIRST + ch * 2; }
	static unsigned int ChImg( int ch ) { return PT_CH_FIRST + ch * 2 + 1; }
	void RefreshRandomSources( bool force, bool raiseEvents );
	std::string RandomSource() const;

	stfx::SharedPtr shared;
	stfx::Renderer renderer;
	bool glReady = false;

	std::string shaderPath;
	// images choisies pour iChannel0..3 (décodées sur un thread, envoyées au GPU dans ProcessOpenGL)
	struct ImageSlots
	{
		std::mutex m;
		std::shared_ptr< stfx::ImageData > pending[ 4 ];
		bool hasPending[ 4 ] = {};
		uint64_t gen[ 4 ]   = {};
		std::string error;
	};
	std::shared_ptr< ImageSlots > imageSlots = std::make_shared< ImageSlots >();
	std::string chImagePath[ 4 ];
	std::string modelPath[ 2 ];
	bool chUsed[ 4 ] = { true, true, true, true };
	std::vector< std::string > randomSources;// "" = bibliothèque, kRandomOnline, dossiers
	std::string randomFolder;                 // source choisie (persistée)
	std::chrono::steady_clock::time_point lastFolderScan;
	float values[ PT_COUNT ] = {};
	std::vector< stfx::UserParam > userParams;
	bool firstShaderApplied = false;
	bool resetUserAfterApply = false;// après « Save as Default » : sliders remis au milieu (= nouvelle valeur)
	void SaveCurrentAsDefaults();
	void CaptureIfRequested( GLuint hostFbo, int x, int y, int w, int h );
	void ExportIfRequested();
	bool userTouched[ stfx::kMaxUserParams ] = {};
	bool userDirect[ stfx::kMaxUserParams ]  = {};// interrupteur / liste d'un plugin exporté : valeur réelle, pas 0..1
	float UserReal( size_t i ) const;// valeur restaurée par Resolume (composition)
	std::vector< float > fftScratch;
	char displayBuf[ 64 ] = {};

	std::chrono::steady_clock::time_point lastTick;
	bool clockStarted = false;
	double shaderTime = 0.0;
	float frameRate   = 60.0f;
	int frame         = 0;
	bool prevClick    = false;
	float clickPos[ 2 ] = {};
	bool clickFirstFrame = false;
};
