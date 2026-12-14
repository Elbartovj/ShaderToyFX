#include "Updates.h"
#include "Version.h"
#include "Net.h"
#include <nlohmann/json.hpp>
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>
#include <cctype>

using json = nlohmann::json;

namespace stfx
{
namespace updates
{
namespace
{
std::atomic< bool > g_started{ false };
std::mutex g_mutex;
std::string g_version, g_url;

std::vector< int > Numbers( const std::string& s )
{
	// « ShaderLoader_v1.2 », « v1.25.1 » -> { 1, 25, 1 } (à partir du premier chiffre)
	std::vector< int > out;
	size_t i = 0;
	while( i < s.size() && !std::isdigit( (unsigned char)s[ i ] ) )
		++i;
	while( i < s.size() )
	{
		if( !std::isdigit( (unsigned char)s[ i ] ) )
			break;
		int n = 0;
		while( i < s.size() && std::isdigit( (unsigned char)s[ i ] ) )
			n = n * 10 + ( s[ i++ ] - '0' );
		out.push_back( n );
		if( i < s.size() && s[ i ] == '.' )
			++i;
		else
			break;
	}
	return out;
}
}//namespace

int CompareVersions( const std::string& a, const std::string& b )
{
	std::vector< int > x = Numbers( a ), y = Numbers( b );
	for( size_t i = 0; i < std::max( x.size(), y.size() ); ++i )
	{
		int u = i < x.size() ? x[ i ] : 0, v = i < y.size() ? y[ i ] : 0;
		if( u != v )
			return u < v ? -1 : 1;
	}
	return 0;
}

void Check()
{
	if( g_started.exchange( true ) )
		return;
	std::thread( [] {
		HttpResult r = HttpGet( "https://api.github.com/repos/" STFX_GITHUB_REPO "/releases/latest", 10000 );
		if( !r.Ok() )
			return;
		json j = json::parse( r.Text(), nullptr, false );
		if( j.is_discarded() || !j.is_object() )
			return;
		std::string tag = j.value( "tag_name", std::string() );
		std::string url = j.value( "html_url", std::string() );
		if( tag.empty() || j.value( "draft", false ) || j.value( "prerelease", false ) )
			return;
		if( CompareVersions( tag, STFX_VERSION ) > 0 )
		{
			std::lock_guard< std::mutex > lock( g_mutex );
			g_version = tag;
			g_url     = url.empty() ? "https://github.com/" STFX_GITHUB_REPO "/releases/latest" : url;
		}
	} ).detach();
}

bool Newer( std::string& version, std::string& url )
{
	std::lock_guard< std::mutex > lock( g_mutex );
	if( g_version.empty() )
		return false;
	version = g_version;
	url     = g_url;
	return true;
}
}//namespace updates
}//namespace stfx
