#include "Wgsl.h"
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <functional>

#ifdef STFX_HAS_WGSL
extern "C"
{
int stfx_wgsl_to_glsl( const char* wgsl, const char* kinds, const char* uniforms, char** out );
void stfx_wgsl_free( char* p );
}
#endif

namespace stfx
{
bool WgslAvailable()
{
#ifdef STFX_HAS_WGSL
	return true;
#else
	return false;
#endif
}

bool LooksLikeWgsl( const std::string& text )
{
	static const std::regex reFn( R"(\bfn\s+[A-Za-z_]\w*\s*\()" );
	static const std::regex reWgsl( R"(@fragment|@compute|@vertex|@group\s*\(|\bvar\s*<|\bvec[234][fhiu]\b|\bvec[234]\s*<\s*(f32|i32|u32)\s*>|\blet\s+[A-Za-z_]\w*\s*(:|=)|->\s*[A-Za-z_])" );
	static const std::regex reGlsl( R"(\bvoid\s+main(Image)?\s*\(|\buniform\s+(float|int|vec[234]|sampler2D)\b|#version)" );
	if( std::regex_search( text, reGlsl ) )
		return false;
	return std::regex_search( text, reFn ) && std::regex_search( text, reWgsl );
}

namespace
{
int CountLines( const std::string& s )
{
	int n = 1;
	for( char c : s )
		if( c == '\n' )
			++n;
	return n;
}

struct CacheEntry
{
	bool ok = false;
	std::string extensions, body, err;
};
std::mutex g_cacheMutex;
std::map< size_t, CacheEntry > g_cache;// traduction déjà faite (le rendu et la vérification la redemandent)
}//namespace

bool TranslateWgslPass( const ShaderDoc& doc, const PassDesc& pass, std::string& extensions, std::string& body, std::string& err )
{
#ifndef STFX_HAS_WGSL
	(void)doc;
	(void)pass;
	(void)extensions;
	(void)body;
	err = "Ce Shader Loader a été compilé sans la prise en charge du WGSL";
	return false;
#else
	// Common devant la passe : les numéros de ligne des erreurs sont ramenés à chacun des deux
	std::string common = ApplyWgslParamRewrites( doc.common, doc.params );
	std::string code   = ApplyWgslParamRewrites( pass.code, doc.params );
	bool hasCommon     = common.find_first_not_of( " \t\r\n" ) != std::string::npos;
	int commonLines    = hasCommon ? CountLines( common ) : 0;
	std::string source = hasCommon ? common + "\n" + code : code;

	std::string kinds;
	for( int i = 0; i < 4; ++i )
		kinds += pass.ch[ i ].kind == ChannelKind::Cubemap ? 'c' : ( pass.ch[ i ].kind == ChannelKind::Volume ? '3' : '2' );
	std::string uniforms;
	std::set< std::string > seen;
	for( auto& p : doc.params )
		if( p.source == ParamSource::Const && seen.insert( p.uniform ).second )
			uniforms += p.uniform + "\n";

	size_t key = std::hash< std::string >()( source + '\x01' + kinds + '\x01' + uniforms );
	{
		std::lock_guard< std::mutex > lock( g_cacheMutex );
		auto it = g_cache.find( key );
		if( it != g_cache.end() )
		{
			extensions = it->second.extensions;
			body       = it->second.body;
			err        = it->second.err;
			return it->second.ok;
		}
	}

	char* out = nullptr;
	int ok    = stfx_wgsl_to_glsl( source.c_str(), kinds.c_str(), uniforms.c_str(), &out );
	std::string text = out ? out : "";
	stfx_wgsl_free( out );

	CacheEntry e;
	e.ok = ok != 0;
	if( e.ok )
	{
		static const std::string marker = "//@@BODY@@\n";
		size_t m                        = text.find( marker );
		e.extensions                    = m == std::string::npos ? std::string() : text.substr( 0, m );
		e.body                          = m == std::string::npos ? text : text.substr( m + marker.size() );
	}
	else
	{
		// « ligne\tcolonne\tmessage »
		int line = 0;
		size_t t1 = text.find( '\t' ), t2 = t1 == std::string::npos ? std::string::npos : text.find( '\t', t1 + 1 );
		std::string msg = t2 == std::string::npos ? text : text.substr( t2 + 1 );
		try
		{
			line = std::stoi( text.substr( 0, t1 ) );
		}
		catch( ... )
		{
		}
		std::string where;
		if( line > 0 && hasCommon && line <= commonLines )
			where = "[Common ligne " + std::to_string( line ) + "] ";
		else if( line > 0 && line - commonLines <= CountLines( code ) )
			where = "[" + pass.name + " ligne " + std::to_string( line - commonLines ) + "] ";
		e.err = where + "WGSL : " + msg;
	}
	{
		std::lock_guard< std::mutex > lock( g_cacheMutex );
		if( g_cache.size() > 64 )
			g_cache.clear();
		g_cache[ key ] = e;
	}
	extensions = e.extensions;
	body       = e.body;
	err        = e.err;
	return e.ok;
#endif
}
}//namespace stfx
