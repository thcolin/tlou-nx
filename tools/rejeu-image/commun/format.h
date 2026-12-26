// Fichier d'une image à rejouer (image.tlr), écrit sur le Mac par convertir, lu sur la Switch.
// Suite de blocs : Bloc puis `fichier` octets (zlib si fichier != brut). Tout est en petit boutiste.
#pragma once
#include <stdint.h>

#define TLR_MAGIE 0x31524C54u          // "TLR1"
#define TLR_BASE 0x1000000000ull       // première adresse du jeu couverte par la table
#define TLR_DECALAGE 18                // blocs de 256 Kio
#define TLR_NBLOCS 32768u

enum { B_ENTETE = 1, B_TABLE, B_MEMOIRE, B_PM4, B_ETAGE, B_TEXTURE, B_CIBLE, B_PASSES, B_VUES, B_SAMPLERS, B_RESTAURE, B_REGISTRES, B_JEU, B_ATTENDU, B_PLATS };
typedef struct { uint32_t type, id; uint64_t brut, fichier; } Bloc;

typedef struct {
    uint32_t magie, version, npasses, netages, ntextures, ncibles, nvues, nsamplers;
    uint32_t memoire, npm4;            // octets de mémoire du jeu compactée, mots PM4
    uint32_t largeur, hauteur, vue_finale, cible_finale;
    char scene[64];
} Entete;

// Étage : EtageInfo, puis prog[nprog], Tampon[ntampons], Image_[nimages], Sampler_[nsamplers], Attribut[nattributs],
// int16 unites[4 * nunites] (image, sampler, type, entier), int16 stockage[nstockage] (complété à 4 octets), puis le DKSH.
typedef struct {
    uint32_t stade;                    // 0 VS, 1 PS, 2 CS
    uint32_t hash, nprog, plat;        // plat : mots des données utilisateur aplaties
    uint16_t ntampons, nimages, nsamplers, nattributs, nunites, nstockage, plans, memoire_jeu;
    uint32_t decales;                  // tampons lus avec un décalage (base non alignée sur 16, ou au-delà de l'unité 14)
    uint32_t partage;                  // octets de mémoire partagée d'un compute shader
    uint32_t dksh, code;               // adresse du programme >> 8 dans `code`
} EtageInfo;
// Étage optimisé (bloc B_JEU + jeu) : EtageInfo avec plans |= 2, EtageSuite, puis la suite habituelle, où Emplacement[ntampons]
// et ChampInfo[nchamps] viennent après les attributs.
typedef struct { uint32_t plat_mots, nchamps, drapeaux, vide; } EtageSuite;   // drapeaux : 1 lit le bloc des décalages
typedef struct { uint8_t sorte, fente; uint16_t debut, mots, vide; } Emplacement;
typedef struct { uint8_t lieu, fente, composantes, entier; uint16_t decalage, vide; } ChampInfo;
typedef struct { uint8_t sorte, n, masque, post; uint16_t ou[8]; uint32_t imm[8]; } Lecture;   // gcn_sharp_fetch
typedef struct { Lecture v; uint32_t type, masque_dw1, decalage_dw2; uint8_t ecrit, unite, r0, r1; } Tampon;
typedef struct { Lecture v; } Image_;
typedef struct { Lecture v; uint32_t post_dw3; } Sampler_;
typedef struct { uint8_t lieu, sgpr, mot, format, nb, r0; uint16_t decalage; uint32_t diviseur; } Attribut; // format : DkVtxAttribSize | type << 6

typedef struct { uint32_t format, type, largeur, hauteur, profondeur, couches, niveaux, bloc; } TexInfo;     // type : 2D 0, 3D 1, cube 2, réseau 3
typedef struct { uint64_t adresse; uint32_t format, largeur, hauteur, couches, profondeur, stockage, initiale, taille; } CibleInfo;
typedef struct {
    uint32_t t[8];                     // T# tel que lu, clé de la recherche
    uint8_t stockage, cible, type, mode;   // mode : 0 couleur, 1 stencil
    uint32_t index, format;
    uint16_t niveau, nniveaux, couche, ncouches;
    uint8_t swizzle[4];
} Vue;
typedef struct { uint32_t s[4]; uint32_t compare; uint8_t min, mag, mip, bord, u, v, w, fonction; float lod_min, lod_max, biais, aniso; } SamplerInfo;

enum { PLACE_SSBO = 0, PLACE_PLAT, PLACE_UBO, PLACE_FLUX, PLACE_ALIGNE }; // où un étage optimisé lit un tampon

enum { P_DESSIN = 0, P_CALCUL, P_COPIE, P_RIEN };
enum { F_BARRIERE = 1, F_EFFACE_PROF = 2, F_EFFACE_STENCIL = 4, F_EFFACE_COUL = 8, F_INUTILE = 16, F_LIT_GPU = 32 }; // F_LIT_GPU : lit ce qu'un calcul de la même image vient d'écrire
typedef struct {
    uint8_t type, drapeaux, efface_coul, groupe_debut;
    int16_t vs, ps;                    // pour un calcul, vs = compute shader
    int16_t source, dest;              // copie de surface
    uint32_t groupe;
    float profondeur, couleur[4];
    uint32_t mots_verif;               // empreinte des données aplaties attendues
} Passe;
typedef struct { uint32_t offset, taille; } Plage;
typedef struct { uint64_t adresse; uint32_t taille, passe, tampon, vide; } Attendu;   // B_ATTENDU : ce qu'un calcul a écrit sur le Mac, puis ses octets
// Calculs regroupés (JEU_GROUPE du NRO) : 24 uvec4 par travail, adresses des tampons en mots dans la mémoire du jeu (3), leurs
// tailles en octets (3), données aplaties et constantes (18). Un tampon PLACE_ALIGNE est recopié dans un bloc aligné sur 16.
// B_PLATS : données aplaties des passes dont les tables sortent d'un calcul de la même image, que le processeur lirait trop tôt.
// Suite de PlatPret puis `mots` mots.
typedef struct { uint32_t passe, etage, mots, differe; } PlatPret;   // etage : 0 vertex ou calcul, 1 pixel
