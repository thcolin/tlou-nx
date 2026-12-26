// Étage GCN traduit par gcn-recompiler -> GLSL accepté par UAM.
#pragma once
#include <string>
#include <vector>
#include "gcn_recompiler.h"

struct Unite { int16_t image, sampler; };   // paire image + sampler d'une unité de texture deko3d
struct Place { uint8_t sorte, fente; uint16_t debut, mots; uint16_t vide; };  // voir PLACE_* dans format.h
struct Champ { uint8_t lieu, fente, composantes, entier; uint16_t decalage, vide; };
struct Etage {
    gcn_shader* sh = nullptr;
    gcn_shader_info info{};
    std::vector<gcn_buffer_binding> buf;
    std::vector<gcn_image_binding> img;
    std::vector<gcn_sampler_binding> smp;
    std::vector<gcn_vertex_attrib> att;
    std::vector<Unite> unites;
    std::vector<int16_t> stockage;          // image de chaque unité d'image deko3d
    std::vector<uint8_t> types, entiers;    // par unité : 0 2D, 1 3D, 2 cube, 3 réseau 2D
    uint32_t decales = 0;                   // tampons dont la base n'est pas toujours alignée sur 16
    uint32_t decales256 = 0;                // même chose sur 256, pour une lecture par UBO
    std::vector<uint32_t> taille_max;       // plus grande taille vue, en octets, par tampon
    std::vector<int32_t> pas;               // pas du V#, -1 s'il change
    std::vector<Place> places;
    std::vector<Champ> champs;              // attributs de sommet tirés des tampons
    uint32_t plat_mots = 0;                 // données aplaties et constantes recopiées à la suite
    std::vector<uint8_t> par_gpu;           // tampons qu'un calcul de l'image écrit : le processeur ne peut pas les recopier
    std::vector<uint8_t> img_plein, img_reduit; // images : vues sur une surface pleine, sur une surface réductible
    bool cible_pleine = false, cible_reduite = false;
    bool plans = false, bases = false;
    bool groupable = false;                 // rendu par VersGlsl en mode grouper
    int num = -1;
    std::string glsl, erreur;
};
void ProfilMaxwell(gcn_profile* p);
bool VersGlsl(Etage& e, float echelle = 1, bool grouper = false);  // échelle des surfaces réductibles (960x540 : 0.75)
