#include "glsl.h"
#include <cstring>
#include <map>
#include <unordered_set>
#include "spirv_glsl.hpp"

void ProfilMaxwell(gcn_profile* p) {
    gcn_profile_default_metal(p);
    p->support_int8 = p->support_int16 = p->support_int64 = p->support_float16 = false;
    p->supports_shader_stencil_export = false;
    p->needs_unorm_fixup = false;
    p->supports_depth_clip_control = true; // DkDepthMode réglé par draw
    p->needs_lds_barriers = true;
}

static void Tout(std::string& s, const std::string& a, const std::string& b) {
    for (size_t i = s.find(a); i != std::string::npos; i = s.find(a, i + b.size())) s.replace(i, a.size(), b);
}

// Reprend AdaptForUam d'OlympusPort : ce que le GLSL de SPIRV-Cross demande et qu'UAM n'a pas.
static void PourUam(std::string& s) {
    static const char* blocs[][4] = {
        {"#if defined(GL_EXT_shader_explicit_arithmetic_types_int8)", "int8_t", "i8vec", "u8vec"},
        {"#if defined(GL_EXT_shader_explicit_arithmetic_types_int16)", "int16_t", "i16vec", "u16vec"},
        {"#if defined(GL_ARB_gpu_shader_int64)", "int64_t", "i64vec", "u64vec"}};
    for (auto& b : blocs) {
        const size_t d = s.find(b[0]);
        if (d == std::string::npos) continue;
        const size_t f = s.find("#endif\n", d);
        const std::string reste = s.substr(0, d) + s.substr(f + 7);
        bool utile = false;
        for (int k = 1; k < 4; k++) utile |= reste.find(b[k]) != std::string::npos;
        if (!utile) s = reste;
    }
    for (const char* e : {"#extension GL_ARB_derivative_control : require\n", "#extension GL_ARB_derivative_control : enable\n"}) Tout(s, e, "");
    for (const char* f : {"dFdx", "dFdy", "fwidth"}) {
        Tout(s, std::string(f) + "Fine(", std::string(f) + "(");
        Tout(s, std::string(f) + "Coarse(", std::string(f) + "(");
    }
    // Sous-groupes : UAM a ARB_shader_ballot et ARB_shader_group_vote, un groupe Maxwell fait 32 invocations.
    bool groupes = false;
    for (const char* tete : {"#if defined(GL_KHR_shader_subgroup", "#ifndef GL_KHR_shader_subgroup"})
        for (size_t d; (d = s.find(tete)) != std::string::npos;) {
            size_t i = d;
            for (int n = 0;;) {
                if (s.compare(i, 3, "#if") == 0) n++;
                const bool fin = s.compare(i, 6, "#endif") == 0 && --n == 0;
                i = s.find('\n', i) + 1;
                if (fin || !i) break;
            }
            s.erase(d, i - d);
            groupes = true;
        }
    for (size_t d; (d = s.find("#extension GL_KHR_shader_subgroup")) != std::string::npos;) s.erase(d, s.find('\n', d) + 1 - d);
    if (s.find("subgroup") != std::string::npos || s.find("gl_Subgroup") != std::string::npos || groupes) {
        Tout(s, "gl_SubgroupInvocationID", "gl_SubGroupInvocationARB");
        s.insert(s.find('\n') + 1,
            "#extension GL_ARB_shader_group_vote : require\n#extension GL_ARB_gpu_shader_int64 : require\n#extension GL_ARB_shader_ballot : require\n");
        size_t at = 0;
        while (s.compare(at, 1, "#") == 0 || s[at] == '\n') at = s.find('\n', at) + 1;
        s.insert(at,
            "bool subgroupAny(bool v) { return anyInvocationARB(v); }\nbool subgroupAll(bool v) { return allInvocationsARB(v); }\n"
            "uvec4 subgroupBallot(bool v) { return uvec4(unpackUint2x32(ballotARB(v)), 0u, 0u); }\n"
            "uint subgroupBallotFindLSB(uvec4 v) { return uint(findLSB(v.x)); }\nbool subgroupInverseBallot(uvec4 v) { return ((v.x >> gl_SubGroupInvocationARB) & 1u) != 0u; }\n"
            "uint subgroupBroadcastFirst(uint v) { return readFirstInvocationARB(v); }\nuint subgroupBroadcast(uint v, uint i) { return readInvocationARB(v, i); }\n"
            "uint subgroupShuffle(uint v, uint i) { return readInvocationARB(v, i); }\nuint subgroupShuffleXor(uint v, uint m) { return readInvocationARB(v, gl_SubGroupInvocationARB ^ m); }\n"
            "uint subgroupQuadBroadcast(uint v, uint i) { return readInvocationARB(v, (gl_SubGroupInvocationARB & ~3u) + i); }\n");
        Tout(s, "subgroupMemoryBarrierShared()", "memoryBarrierShared()");
        Tout(s, "subgroupBarrier()", "memoryBarrierShared()");
    }
    // unpackUint2x32(packUint2x32(x)) est x
    const std::string paire = "unpackUint2x32(packUint2x32(";
    for (size_t d = s.find(paire); d != std::string::npos; d = s.find(paire, d)) {
        const size_t x = d + paire.size();
        size_t i = x;
        for (int n = 1; n; i++) n += s[i] == '(' ? 1 : s[i] == ')' ? -1 : 0;
        if (s[i] != ')') { d = i; continue; } // un vrai calcul sur 64 bits
        s.replace(d, i + 1 - d, "(" + s.substr(x, i - 1 - x) + ")");
    }
    Tout(s, "uniform int SPIRV_Cross_BaseInstance;\n", "#define SPIRV_Cross_BaseInstance 0\n");
}

static size_t Ferme(const std::string& s, size_t i, char o, char f) { // i juste après l'ouvrante ; rend la position de la fermante
    for (int n = 1;; i++) if (s[i] == o) n++; else if (s[i] == f && !--n) return i;
}

// Les tampons deviennent : données aplaties et plans de coupe en UBO, tampons du jeu en SSBO avec un décalage en mots
// quand leur base n'est pas alignée sur 16, et au-delà de l'unité 14 une lecture dans la mémoire du jeu entière.
static void Tampons(Etage& e, std::string& s) {
    std::string ubo;
    bool bases = false, plat = false, plans = false, globalf = false, globalu = false;
    for (size_t d = 0; (d = s.find("layout(binding = ", d)) != std::string::npos;) {
        const size_t fin = s.find('\n', d);
        const std::string ligne = s.substr(d, fin - d);
        if (ligne.find(" buffer buf") == std::string::npos) { d = fin; continue; }
        const int n = atoi(ligne.c_str() + 17);
        const size_t acc = s.find('}', d), pv = s.find(';', acc);
        const std::string nom = s.substr(acc + 2, pv - acc - 2), corps = s.substr(fin, acc - fin);
        const bool flottant = corps.find("float data[") != std::string::npos;
        const uint32_t type = e.buf[n].type;
        const bool u = type == GCN_BUFFER_FLATBUF, c = type == GCN_BUFFER_CLIP_PLANES;
        const bool global = !u && !c && n >= 15;
        if (corps.find("uint data[") == std::string::npos && !flottant) { e.erreur = "tampon ni uint ni float : " + corps; return; }
        if (u || c || global) s.erase(d, pv + 2 - d);
        const std::string acces = nom + ".data[";
        for (size_t i = 0; (i = s.find(acces, i)) != std::string::npos;) {
            const size_t x = i + acces.size(), y = Ferme(s, x, '[', ']');
            const std::string idx = s.substr(x, y - x);
            std::string neuf;
            if (u || c) {
                const char* bloc = u ? "plat.d" : "plans.d";
                char* reste;
                const unsigned long k = strtoul(idx.c_str(), &reste, 10);
                if (*reste == 'u' && !reste[1]) neuf = std::string(bloc) + "[" + std::to_string(k >> 2) + "u]." + "xyzw"[k & 3];
                else neuf = std::string(bloc) + "[(" + idx + ") >> 2u][(" + idx + ") & 3u]";
                if (flottant) neuf = "uintBitsToFloat(" + neuf + ")";
            } else {
                const std::string base = "bases.b[" + std::to_string(n >> 2) + "u]." + "xyzw"[n & 3];
                if (global) neuf = std::string(flottant ? "jeu_f" : "jeu_u") + ".data[(" + idx + ") + " + base + "]";
                else if (e.decales >> n & 1) neuf = acces + "(" + idx + ") + " + base + "]";
                else { i = y; continue; }
                bases = true;
            }
            s.replace(i, y + 1 - i, neuf);
            i += global || u || c ? 1 : acces.size();
        }
        plat |= u; plans |= c;
        if (global) e.decales |= 1u << 31, (flottant ? globalf : globalu) = true;
        if (!(u || c || global)) d = pv;
    }
    if (plat) ubo += "layout(binding = 1, std140) uniform Plat { uvec4 d[" + std::to_string((e.info.flatbuf_size_dw + 3) / 4) + "]; } plat;\n";
    if (plans) ubo += "layout(binding = 2, std140) uniform Plans { uvec4 d[6]; } plans;\n";
    if (bases) ubo += "layout(binding = 3, std140) uniform Bases { uvec4 b[14]; } bases;\n";
    if (globalf) ubo += "layout(binding = 15, std430) buffer JeuF { float data[]; } jeu_f;\n";
    if (globalu) ubo += "layout(binding = 15, std430) buffer JeuU { uint data[]; } jeu_u;\n";
    e.plans = plans;
    if (!ubo.empty()) {
        size_t at = 0;
        while (s[at] == '#' || s[at] == '\n') at = s.find('\n', at) + 1;
        s.insert(at, ubo);
    }
}

bool VersGlsl(Etage& e) try {
    e.unites.clear(), e.stockage.clear(), e.types.clear(), e.entiers.clear(), e.erreur.clear();
    size_t n = 0;
    const uint32_t* mots = gcn_shader_spirv(e.sh, &n);
    spirv_cross::CompilerGLSL g(mots, n);
    spirv_cross::CompilerGLSL::Options o;
    o.version = 450;
    o.es = false;
    o.vulkan_semantics = false;
    o.enable_420pack_extension = true;
    o.emit_push_constant_as_uniform_buffer = true;
    o.separate_shader_objects = true;
    g.set_common_options(o);
    g.set_enabled_interface_variables(g.get_active_interface_variables());
    g.build_dummy_sampler_for_combined_images();
    g.build_combined_image_samplers();
    std::map<uint32_t, int> ib, sb, bb;
    for (size_t i = 0; i < e.buf.size(); i++) bb[e.buf[i].spirv_binding] = (int)i;
    for (size_t i = 0; i < e.img.size(); i++) ib[e.img[i].spirv_binding] = (int)i;
    for (size_t i = 0; i < e.smp.size(); i++) sb[e.smp[i].spirv_binding] = (int)i;
    for (const auto& c : g.get_combined_image_samplers()) {
        const bool a = g.has_decoration(c.sampler_id, spv::DecorationBinding);
        const int u = (int)e.unites.size();
        e.unites.push_back({(int16_t)ib.at(g.get_decoration(c.image_id, spv::DecorationBinding)),
                            (int16_t)(a ? sb.at(g.get_decoration(c.sampler_id, spv::DecorationBinding)) : -1)});
        g.set_name(c.combined_id, "tex" + std::to_string(u));
        g.set_decoration(c.combined_id, spv::DecorationBinding, u);
    }
    auto r = g.get_shader_resources();
    for (const auto& b : r.storage_buffers) {
        const int i = bb.at(g.get_decoration(b.id, spv::DecorationBinding));
        g.unset_decoration(b.id, spv::DecorationDescriptorSet);
        g.set_decoration(b.id, spv::DecorationBinding, i);
        g.set_name(b.id, "buf" + std::to_string(i) + "_" + std::to_string(b.id));
    }
    for (const auto& im : r.storage_images) {
        g.set_name(im.id, "img" + std::to_string(e.stockage.size()));
        const int i = ib.at(g.get_decoration(im.id, spv::DecorationBinding));
        g.unset_decoration(im.id, spv::DecorationDescriptorSet);
        g.set_decoration(im.id, spv::DecorationBinding, (uint32_t)e.stockage.size());
        e.stockage.push_back((int16_t)i);
    }
    for (const auto& p : r.push_constant_buffers) g.set_decoration(p.id, spv::DecorationBinding, 0);
    e.glsl = g.compile();
    PourUam(e.glsl);
    Tout(e.glsl, "sample in ", "in "); // une seule image par pixel ici
    Tampons(e, e.glsl);
    // Multiplications GCN « legacy » : zéro fois tout vaut zéro, par le mode FMZ (UAM d'OlympusPort lit cette ligne)
    size_t apres = e.glsl.find('\n') + 1;
    while (e.glsl[apres] == '#' || e.glsl[apres] == '\n') apres = e.glsl.find('\n', apres) + 1;
    e.glsl.insert(apres, "#define GOW3_FMZ 1\n");
    // « return » dans main donne un PRET ; dans une fonction, Mesa le remplace par des conditions en l'intégrant
    if (const size_t m = e.glsl.find("void main()"); m != std::string::npos && e.glsl.find("return;", m) != std::string::npos)
        e.glsl.replace(m, 11, "void corps()"), e.glsl += "\nvoid main() { corps(); }\n";
    for (size_t u = 0; u < e.unites.size(); u++) {
        const std::string nom = " tex" + std::to_string(u) + ";";
        const size_t p = e.glsl.find(nom), l = e.glsl.rfind('\n', p) + 1;
        const std::string decl = p == std::string::npos ? "" : e.glsl.substr(l, p - l);
        e.types.push_back(decl.find("3D") != std::string::npos ? 1 : decl.find("Cube") != std::string::npos ? 2 : decl.find("2DArray") != std::string::npos ? 3 : 0);
        e.entiers.push_back(decl.find("isampler") != std::string::npos || decl.find("usampler") != std::string::npos);
    }
    if (!e.erreur.empty()) return false;
    return true;
} catch (const std::exception& x) {
    e.erreur = std::string("SPIRV-Cross : ") + x.what();
    return false;
}
