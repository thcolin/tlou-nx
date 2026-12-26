// Étage GCN traduit par gcn-recompiler -> GLSL accepté par UAM.
#pragma once
#include <string>
#include <vector>
#include "gcn_recompiler.h"

struct Unite { int16_t image, sampler; };   // paire image + sampler d'une unité de texture deko3d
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
    bool plans = false;
    int num = -1;
    std::string glsl, erreur;
};
void ProfilMaxwell(gcn_profile* p);
bool VersGlsl(Etage& e);
