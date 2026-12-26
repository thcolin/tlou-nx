// Étage compilé, tel que l'empaqueteur l'écrit et que le rendu le lit.
#pragma once
#include <stdint.h>
#include "../../../rejeu-image/commun/format.h"

struct Unite { int16_t image, sampler; uint8_t type, entier, compare, vide; };   // type : 0 2D, 1 3D, 2 cube, 3 réseau 2D
// EtageRendu, puis prog[i.nprog], Tampon[], Image_[], Sampler_[], Attribut[], Emplacement[ntampons], ChampInfo[nchamps],
// Unite[nunites], int16 stockage[nstockage] complété à pair, DKSH.
struct EtageRendu { EtageInfo i; EtageSuite s; uint8_t echelles[8]; uint32_t nechelles, groupable; };
enum { BASES_MOTS = 64, BASES_ECHELLES = 56 };   // bloc Bases : 56 adresses en mots, puis l'inverse de l'échelle de la cible et 7 échelles d'unité
// Pack : 'RND1', nombre, puis Entree[] triées par hachage, puis les données. Le même hachage revient pour chaque permutation.
struct Entree { uint64_t hachage; uint32_t stade, objet, etage, lot, position, hash_glsl; };   // tailles en octets, l'un derrière l'autre
constexpr uint32_t PACK_MAGIE = 0x31444E52;
