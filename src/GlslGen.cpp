#include "GlslGen.h"
#include "Wgsl.h"
#include <set>
#include <sstream>
#include <regex>

namespace stfx
{
const char* kVertexSource = R"(#version 410 core
layout( location = 0 ) in vec4 vPosition;
void main()
{
	gl_Position = vPosition;
}
)";

static const char* SamplerType( ChannelKind k )
{
	switch( k )
	{
	case ChannelKind::Cubemap:
		return "samplerCube";
	case ChannelKind::Volume:
		return "sampler3D";
	default:
		return "sampler2D";
	}
}

// texture(iChannelN, …) -> stfx_texN(iChannelN, …) pour les canaux 2D
static std::string RewriteChannelReads( const std::string& code, const PassDesc& pass )
{
	std::string out = code;
	for( int i = 0; i < 4; ++i )
	{
		if( pass.ch[ i ].kind == ChannelKind::Cubemap || pass.ch[ i ].kind == ChannelKind::Volume )
			continue;
		std::string n = std::to_string( i );
		out = std::regex_replace( out, std::regex( "\\b(texture|texture2D)\\s*\\(\\s*iChannel" + n + "\\s*," ), "stfx_tex" + n + "( iChannel" + n + "," );
		out = std::regex_replace( out, std::regex( "\\b(textureLod|texture2DLod|texture2DLodEXT)\\s*\\(\\s*iChannel" + n + "\\s*," ), "stfx_texLod" + n + "( iChannel" + n + "," );
	}
	return out;
}

std::string BuildFragmentSource( const ShaderDoc& doc, const PassDesc& pass, int glslVersion )
{
	std::ostringstream s;
	s << "#version " << glslVersion << " core\n";
	// WGSL : traduit en GLSL par naga ; en cas d'erreur, #error porte le message (le Renderer l'affiche aussi)
	std::string wgslExt, wgslBody, wgslErr;
	if( doc.wgsl )
	{
		if( TranslateWgslPass( doc, pass, wgslExt, wgslBody, wgslErr ) )
			s << wgslExt;
		else
		{
			std::string one = wgslErr;
			for( char& c : one )
				if( c == '\n' || c == '\r' )
					c = ' ';
			s << "#error " << one << "\n";
		}
	}
	if( glslVersion < 420 )
		s << "#extension GL_ARB_shading_language_packing : enable\n";
	s << ""
		 "#define HW_PERFORMANCE 1\n"
		 "#define SHADERTOYFX 1\n"
		 "uniform vec3  iResolution;\n"
		 "uniform float iTime;\n"
		 "uniform float iTimeDelta;\n"
		 "uniform float iFrameRate;\n"
		 "uniform int   iFrame;\n"
		 "uniform float iChannelTime[4];\n"
		 "uniform vec3  iChannelResolution[4];\n"
		 "uniform vec4  iMouse;\n"
		 "uniform vec4  iDate;\n"
		 "uniform float iSampleRate;\n";
	for( int i = 0; i < 4; ++i )
		s << "uniform " << SamplerType( pass.ch[ i ].kind ) << " iChannel" << i << ";\n";
	// lecture des iChannel 2D via une fonction : permet de recaler l'entrée (Aspect Fix) sans toucher au code
	s << "uniform vec2 stfx_ChScale[4];\n";
	for( int i = 0; i < 4; ++i )
		if( pass.ch[ i ].kind != ChannelKind::Cubemap && pass.ch[ i ].kind != ChannelKind::Volume )
			s << "vec4 stfx_tex" << i << "( sampler2D s, vec2 uv ) { return texture( s, uv * stfx_ChScale[" << i << "] ); }\n"
			  << "vec4 stfx_tex" << i << "( sampler2D s, vec2 uv, float b ) { return texture( s, uv * stfx_ChScale[" << i << "], b ); }\n"
			  << "vec4 stfx_texLod" << i << "( sampler2D s, vec2 uv, float l ) { return textureLod( s, uv * stfx_ChScale[" << i << "], l ); }\n";
	s << "uniform vec2 stfx_Offset;\n"
		 "uniform int  stfx_ForceAlpha;\n"
		 "uniform vec4 stfx_Mask; // mode, seuil, douceur, inversion\n"
		 "out vec4 stfx_FragColor;\n"
		 // compatibilité GLSL ES / WebGL1
		 "#define texture2D texture\n"
		 "#define textureCube texture\n"
		 "#define texture2DLod textureLod\n"
		 "#define texture2DLodEXT textureLod\n"
		 "#define textureCubeLod textureLod\n"
		 "#define textureCubeLodEXT textureLod\n"
		 "#define texture2DGradEXT textureGrad\n"
		 // pow(x<0, entier) : comme les constantes repliées par le compilateur de Shadertoy (sinon NaN)
		 "float stfx_pow( float x, float y ) { return ( x < 0.0 && y == floor( y ) ) ? ( ( mod( y, 2.0 ) == 0.0 ) ? pow( -x, y ) : -pow( -x, y ) ) : pow( x, y ); }\n"
		 "vec2 stfx_pow( vec2 x, vec2 y ) { return vec2( stfx_pow( x.x, y.x ), stfx_pow( x.y, y.y ) ); }\n"
		 "vec3 stfx_pow( vec3 x, vec3 y ) { return vec3( stfx_pow( x.x, y.x ), stfx_pow( x.y, y.y ), stfx_pow( x.z, y.z ) ); }\n"
		 "vec4 stfx_pow( vec4 x, vec4 y ) { return vec4( stfx_pow( x.x, y.x ), stfx_pow( x.y, y.y ), stfx_pow( x.z, y.z ), stfx_pow( x.w, y.w ) ); }\n"
		 ;
	if( doc.wgsl )
	{
		// réglages : les « var<private> » du WGSL deviennent des uniforms (déclaration retirée par le traducteur)
		std::set< std::string > declared;
		for( auto& p : doc.params )
			if( p.source == ParamSource::Const && declared.insert( p.uniform ).second )
				s << "uniform " << ( p.vecSize > 1 ? "vec" + std::to_string( p.vecSize ) : ( p.isInt ? "int" : "float" ) ) << " " << p.uniform << ";\n";
		s << RewriteChannelReads( wgslBody, pass ) << "\n";
	}
	else
		s << "#line 1 1\n"
	  << RewritePowCalls( RenameReservedWords( RewriteChannelReads( ZeroInitLocals( ApplyParamRewrites( doc.common, doc.params ) ), pass ) ) ) << "\n"
	  << "#line 1 2\n"
	  << RewritePowCalls( RenameReservedWords( RewriteChannelReads( ZeroInitLocals( ApplyParamRewrites( pass.code, doc.params ) ), pass ) ) ) << "\n"
	  ;
	s << "#line 1 3\n"
		 // le code du shader peut redéfinir max(), clamp()… en macros : on les annule pour notre main()
		 "#undef max\n#undef min\n#undef clamp\n#undef smoothstep\n#undef dot\n#undef vec3\n#undef vec4\n#undef mainImage\n"
		 "void main()\n"
		 "{\n"
		 "\tvec4 stfx_c = vec4( 0.0, 0.0, 0.0, 1.0 );\n"
		 "\tmainImage( stfx_c, gl_FragCoord.xy - stfx_Offset );\n"
		 "\tvec4 stfx_o = ( stfx_ForceAlpha != 0 ) ? vec4( stfx_c.rgb, 1.0 ) : stfx_c;\n"
		 "\tif( stfx_Mask.x > 0.5 )\n"
		 "\t{\n"
		 "\t\tvec3 stfx_rgb = clamp( stfx_c.rgb, 0.0, 1.0 );\n"
		 "\t\tfloat stfx_l = dot( stfx_rgb, vec3( 0.2126, 0.7152, 0.0722 ) );\n"
		 "\t\tif( stfx_Mask.x > 1.5 && stfx_Mask.x < 2.5 ) stfx_l = max( stfx_rgb.r, max( stfx_rgb.g, stfx_rgb.b ) );\n"
		 "\t\tif( stfx_Mask.w > 0.5 ) stfx_l = 1.0 - stfx_l;\n"
		 "\t\tfloat stfx_m = smoothstep( stfx_Mask.y, stfx_Mask.y + max( stfx_Mask.z, 0.0001 ), stfx_l );\n"
		 "\t\tif( stfx_Mask.x > 2.5 ) stfx_m *= clamp( stfx_c.a, 0.0, 1.0 );\n"
		 "\t\tstfx_o.a = stfx_m;\n"
		 "\t}\n"
		 "\tstfx_FragColor = stfx_o;\n"
		 "}\n";
	return s.str();
}

std::string PrettifyLog( const std::string& log, const std::string& passName )
{
	// Mesa : "2:14(7): error"   AMD/Intel : "ERROR: 2:14: ..."   NVIDIA : "2(14) : error C0000: ..."
	static const std::regex reMesa( R"(\b([123]):(\d+)\(\d+\))" );
	static const std::regex reAmd( R"(\b([123]):(\d+):)" );
	static const std::regex reNv( R"(\b([123])\((\d+)\))" );
	auto repl = [ & ]( const std::smatch& m ) {
		int src           = std::stoi( m[ 1 ] );
		std::string where = src == 1 ? "Common" : src == 2 ? passName : "main";
		return "[" + where + " ligne " + m[ 2 ].str() + "]";
	};
	std::string out;
	std::istringstream in( log );
	std::string line;
	while( std::getline( in, line ) )
	{
		std::smatch m;
		if( std::regex_search( line, m, reMesa ) || std::regex_search( line, m, reAmd ) || std::regex_search( line, m, reNv ) )
			line = m.prefix().str() + repl( m ) + m.suffix().str();
		if( !line.empty() )
			out += line + "\n";
	}
	return out;
}
}//namespace stfx
