// Étage GCN traduit par gcn-recompiler -> GLSL accepté par UAM. Sert sur le Mac (compilation d'avance) et sur la Switch (repli).
#pragma once
#include <string>
#include <vector>
#include "gcn_recompiler.h"
#include "etage.h"

struct Etage {
    gcn_shader* sh = nullptr;
    gcn_shader_info info{};
    std::vector<gcn_buffer_binding> buf;
    std::vector<gcn_image_binding> img;
    std::vector<gcn_sampler_binding> smp;
    std::vector<gcn_vertex_attrib> att;
    std::vector<Unite> unites;
    std::vector<int16_t> stockage;          // image de chaque unité d'image deko3d
    std::vector<uint32_t> taille_max;       // plus grande taille vue, en octets, par tampon : 0 si inconnue
    std::vector<int32_t> pas;               // pas du V#, qui fait partie de la spécialisation
    std::vector<Emplacement> places;
    std::vector<ChampInfo> champs;          // attributs de sommet tirés des tampons
    std::vector<uint8_t> echelles;          // unités lues par texelFetch, dans l'ordre du bloc Bases
    uint32_t plat_mots = 0;                 // données aplaties et constantes recopiées à la suite
    bool plans = false, bases = false, groupable = false;
    int num = -1;
    std::string glsl, erreur;
};
void ProfilMaxwell(gcn_profile* p);
void Lister(Etage& e);                                   // info, tampons, images et samplers de e.sh
bool VersGlsl(Etage& e, bool grouper = false);           // demande le SPIR-V de e.sh
std::vector<uint8_t> Serrer(const Etage& e, const void* dksh, size_t taille); // forme lue par LireEtage
