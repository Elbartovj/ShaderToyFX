// Vérifie des shaders sans Resolume : lecture, réglages, traduction WGSL, GLSL validé par glslang.
// wgsl_check fichier... (-v : affiche le GLSL de la passe Image)
#include "ShaderDoc.h"
#include "GlslGen.h"
#include "Claude.h"
#include <cstdio>
#include <string>

int main( int argc, char** argv )
{
	using namespace stfx;
	bool verbose = false;
	int bad      = 0;
	for( int i = 1; i < argc; ++i )
	{
		std::string a = argv[ i ];
		if( a == "-v" )
		{
			verbose = true;
			continue;
		}
		ShaderDoc doc;
		std::string err;
		if( !ParseShaderSource( [ & ] {
				FILE* f = fopen( a.c_str(), "rb" );
				std::string t;
				if( f )
				{
					char buf[ 4096 ];
					size_t n;
					while( ( n = fread( buf, 1, sizeof( buf ), f ) ) > 0 )
						t.append( buf, n );
					fclose( f );
				}
				return t;
			}(),
				a, doc, err ) )
		{
			printf( "ECHEC LECTURE %s : %s\n", a.c_str(), err.c_str() );
			++bad;
			continue;
		}
		std::string log = claude::CheckCompiles( doc );
		printf( "%s %s  (wgsl=%d, %d réglage(s)%s)\n", log.empty() ? "OK   " : "ERREUR", a.c_str(), (int)doc.wgsl, (int)doc.params.size(), "" );
		for( auto& p : doc.params )
			printf( "        slider %s [%g %g] défaut %g\n", p.name.c_str(), p.minV, p.maxV, p.def );
		if( !log.empty() )
		{
			printf( "%s\n", log.c_str() );
			++bad;
		}
		if( verbose && doc.ImagePass() )
			printf( "%s\n", BuildFragmentSource( doc, *doc.ImagePass() ).c_str() );
	}
	return bad;
}
