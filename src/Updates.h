// Shader Loader - nouvelle version disponible ? (dernière release GitHub du dépôt)
#pragma once
#include <string>

namespace stfx
{
namespace updates
{
// Lance la vérification (une fois par session, dans un thread ; sans effet si déjà faite)
void Check();
// Vrai si une version plus récente que celle du plugin est publiée : numéro et page de la release
bool Newer( std::string& version, std::string& url );
// Compare deux numéros « 1.25.1 » / « v1.26 » : <0, 0, >0
int CompareVersions( const std::string& a, const std::string& b );
}//namespace updates
}//namespace stfx
