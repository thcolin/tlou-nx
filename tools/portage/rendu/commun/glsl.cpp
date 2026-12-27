#include "glsl.h"
#include "../../../rejeu-image/commun/srt.h"
#include "api/gcn_shader_internal.h"
#include <algorithm>
#include <cstring>
#include <set>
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
    p->max_shared_memory_size = 48 << 10; // Maxwell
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

// min(X, taille - 1) -> X
static std::string SansBorne(const std::string& x) {
    if (x.compare(0, 4, "min(") || Ferme(x, 4, '(', ')') != x.size() - 1) return x;
    for (size_t i = 4, n = 0; i < x.size(); i++) {
        if (x[i] == '(' || x[i] == '[') n++;
        else if (x[i] == ')' || x[i] == ']') n--;
        else if (x[i] == ',' && !n) return x.find("- 1u)", i) != std::string::npos ? x.substr(4, i - 4) : x;
    }
    return x;
}

// Index linéaire en gl_VertexID ou en numéro d'invocation : sym * mul + add
struct Lin { int sym = 0; uint32_t mul = 0, add = 0; bool ok = false; };   // sym : 0 constante, 1 sommet, 2 invocation
struct Lineaire {
    const std::map<std::string, std::string>& defs;
    std::string s; size_t i = 0; int prof;
    void Blanc() { while (i < s.size() && s[i] == ' ') i++; }
    Lin Atome() {
        Blanc();
        if (s[i] == '(') { i++; Lin r = Somme(); Blanc(); if (s[i] != ')') return {}; i++; return r; }
        if (s.compare(i, 4, "min(") == 0) { // une borne de tampon ne change rien dans le tampon
            const size_t f = Ferme(s, i + 4, '(', ')');
            const std::string t = s.substr(i, f + 1 - i), x = SansBorne(t);
            if (x == t) return {};
            i = f + 1;
            Lineaire l{defs, x, 0, prof + 1};
            const Lin r = l.Somme();
            return l.i == l.s.size() ? r : Lin{};
        }
        if (isdigit((unsigned char)s[i])) { char* f; const unsigned long v = strtoul(&s[i], &f, 10); i = f - s.data(); if (s[i] == 'u') i++; if (i < s.size() && (s[i] == '.' || isalpha((unsigned char)s[i]))) return {}; return {0, 0, (uint32_t)v, true}; }
        for (auto& [t, y] : {std::pair<std::string, int>{"uint(gl_VertexID)", 1}, {"gl_LocalInvocationID.x", 2}, {"gl_GlobalInvocationID.x", 2}, {"gl_WorkGroupID.x", 2}})
            if (s.compare(i, t.size(), t) == 0) { i += t.size(); return {y, 1, 0, true}; }
        size_t j = i;
        while (j < s.size() && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
        const auto d = defs.find(s.substr(i, j - i));
        if (j == i || d == defs.end() || prof > 12) return {};
        i = j;
        Lineaire l{defs, d->second, 0, prof + 1};
        const Lin r = l.Somme();
        l.Blanc();
        return l.i == l.s.size() ? r : Lin{};
    }
    Lin Produit() {
        Lin a = Atome();
        for (Blanc(); a.ok && i < s.size() && s[i] == '*'; Blanc()) {
            i++;
            const Lin b = Atome();
            if (!b.ok || (a.sym && b.sym)) return {};
            const Lin &v = a.sym ? a : b, &k = a.sym ? b : a;
            a = {v.sym, v.mul * k.add, v.add * k.add, true};
        }
        return a;
    }
    Lin Somme() {
        Lin a = Produit();
        for (Blanc(); a.ok && i < s.size() && s[i] == '+'; Blanc()) {
            i++;
            const Lin b = Produit();
            if (!b.ok || (a.sym && b.sym && a.sym != b.sym)) return {};
            a = {std::max(a.sym, b.sym), a.mul + b.mul, a.add + b.add, true};
        }
        return a;
    }
};

// Reste d'un index modulo 4 quand il ne dépend pas de l'invocation, -1 sinon
struct Reste4 {
    const std::map<std::string, std::string>& defs;
    std::string s; size_t i = 0; int prof;
    void Blanc() { while (i < s.size() && s[i] == ' ') i++; }
    int Atome() {
        Blanc();
        if (s[i] == '(') { i++; const int r = Somme(); Blanc(); if (i >= s.size() || s[i] != ')') { i = s.size() + 1; return -1; } i++; return r; }
        if (isdigit((unsigned char)s[i])) { char* f; const unsigned long v = strtoul(&s[i], &f, 10); i = f - s.data(); if (i < s.size() && s[i] == 'u') i++; return v & 3; }
        size_t j = i;
        while (j < s.size() && (isalnum((unsigned char)s[j]) || strchr("_.", s[j]))) j++;
        const std::string nom = s.substr(i, j - i);
        if (j == i) { i = s.size() + 1; return -1; }
        if (j < s.size() && (s[j] == '(' || s[j] == '[')) { // appel ou tableau : valeur inconnue, sauf une borne de tampon
            const size_t f = Ferme(s, j + 1, s[j], s[j] == '(' ? ')' : ']');
            const std::string t = s.substr(i, f + 1 - i), x = SansBorne(t);
            i = f + 1;
            if (i < s.size() && s[i] == '.') while (i < s.size() && (isalnum((unsigned char)s[i]) || s[i] == '.')) i++;
            return x == t || prof > 12 ? -1 : Reste4{defs, x, 0, prof + 1}.Tout();
        }
        i = j;
        const auto d = defs.find(nom);
        return d == defs.end() || prof > 12 ? -1 : Reste4{defs, d->second, 0, prof + 1}.Tout();
    }
    int Produit() {
        int a = Atome();
        for (Blanc(); i < s.size() && s[i] == '*'; Blanc()) { i++; const int b = Atome(); a = a == 0 || b == 0 ? 0 : a < 0 || b < 0 ? -1 : a * b & 3; }
        return a;
    }
    int Somme() {
        int a = Produit();
        for (Blanc(); i < s.size(); Blanc()) {
            if (s[i] == '+') { i++; const int b = Produit(); a = a < 0 || b < 0 ? -1 : (a + b) & 3; }
            else if (s.compare(i, 2, "<<") == 0) { i += 2; Blanc(); const char* p = &s[i]; char* f; const long n = isdigit((unsigned char)*p) ? strtol(p, &f, 10) : -1; Atome(); a = n >= 2 ? 0 : n < 0 || a < 0 ? -1 : a << n & 3; }
            else break;
        }
        return a;
    }
    int Tout() { const int r = Somme(); Blanc(); return i == s.size() ? r : -1; }
};

// Où lit chaque tampon : constantes du jeu recopiées après les données aplaties, petits tampons à index calculé en UBO,
// flux de sommets en attributs, le reste en SSBO, avec un décalage en mots quand la base n'est pas alignée.
// Au-delà de l'unité 14, un SSBO se lit dans la mémoire du jeu entière.
static void Tampons(Etage& e, std::string& s, bool grouper) {
    struct Nom { std::string nom; int n; bool flottant; };
    std::vector<Nom> noms;
    std::map<std::string, std::string> defs;
    for (size_t d = 0; (d = s.find("uint _", d)) != std::string::npos; d++) {
        if (d && s[d - 1] != ' ') continue;
        const size_t eg = s.find(" = ", d), f = s.find(";\n", d);
        if (eg == std::string::npos || f < eg || s.find('\n', d) < eg) continue;
        const std::string nom = s.substr(d + 5, eg - d - 5);
        if (nom.find_first_not_of("_0123456789") == std::string::npos) defs[nom] = s.substr(eg + 3, f - eg - 3);
    }
    for (auto it = defs.begin(); it != defs.end();) it = s.find("  " + it->first + " = ") != std::string::npos ? defs.erase(it) : std::next(it); // réaffectée
    for (size_t d = 0; (d = s.find("layout(binding = ", d)) != std::string::npos;) {
        const size_t fin = s.find('\n', d);
        if (s.substr(d, fin - d).find(" buffer buf") == std::string::npos) { d = fin; continue; }
        const size_t acc = s.find('}', d), pv = s.find(';', acc);
        const std::string corps = s.substr(fin, acc - fin);
        const bool f = corps.find("float data[") != std::string::npos;
        if (!f && corps.find("uint data[") == std::string::npos) { e.erreur = "tampon ni uint ni float : " + corps; return; }
        noms.push_back({s.substr(acc + 2, pv - acc - 2), atoi(&s[d + 17]), f});
        d = pv;
    }
    const uint32_t nb = (uint32_t)e.buf.size();
    e.places.assign(nb, Emplacement{});
    e.champs.clear();
    e.taille_max.resize(nb);
    e.pas.resize(nb);
        e.plat_mots = (std::max(16u, e.info.flatbuf_size_dw) + 3) & ~3u;
    struct Vu { bool lu = false, constant = true, flux = true, invocation = false; uint32_t maxi = 0; std::map<uint32_t, bool> comp; };
    std::vector<Vu> vus(nb);
    const bool cs = e.info.sw_stage == GCN_SW_COMPUTE;
    for (auto& q : noms) {
        Vu& v = vus[q.n];
        const std::string acces = q.nom + ".data[";
        for (size_t i = 0; (i = s.find(acces, i)) != std::string::npos; i += acces.size()) {
            const size_t x = i + acces.size();
            const Lin l = Lineaire{defs, SansBorne(s.substr(x, Ferme(s, x, '[', ']') - x)), 0, 0}.Somme();
            v.lu = true;
            if (l.ok && !l.sym) v.maxi = std::max(v.maxi, l.add);
            else v.constant = false;
            v.invocation |= l.ok && l.sym;
            if (l.ok && l.sym == 1 && e.pas[q.n] > 0 && l.mul * 4 == (uint32_t)e.pas[q.n] && l.add < l.mul) {
                const auto [it, neuf] = v.comp.insert({l.add, q.flottant});
                v.flux &= neuf || it->second == q.flottant;
            } else v.flux = false;
        }
    }
    uint32_t fente_ubo = cs ? 4 : 4, lieu = 0, fente_flux = 0;
    const uint32_t fin_ubo = cs ? 6 : 12;
    for (uint32_t n = 0; n < nb; n++) {
        const Vu& v = vus[n];
        Emplacement& p = e.places[n];
        if (e.buf[n].type != GCN_BUFFER_GUEST || e.buf[n].is_written || !v.lu) continue;
        if (v.constant && v.maxi < 2048) {
            p = {PLACE_PLAT, 0, (uint16_t)e.plat_mots, (uint16_t)(v.maxi + 1), 0};
            e.plat_mots = (e.plat_mots + v.maxi + 4) & ~3u;
        } else if (v.flux && e.att.empty() && fente_flux < 16) {
            std::vector<ChampInfo> c;
            for (auto& [k, f] : v.comp) {
                if (!c.empty() && c.back().composantes < 4 && c.back().entier == !f && c.back().decalage + c.back().composantes * 4u == k * 4) c.back().composantes++;
                else c.push_back({0, (uint8_t)fente_flux, 1, (uint8_t)!f, (uint16_t)(k * 4), 0});
            }
            if (lieu + c.size() > 16) continue;
            for (auto& x : c) x.lieu = lieu++;
            e.champs.insert(e.champs.end(), c.begin(), c.end());
            p = {PLACE_FLUX, (uint8_t)fente_flux++, 0, 0, 0};
        } else if (!v.invocation && e.taille_max[n] && e.taille_max[n] <= 65536 - 256 && fente_ubo < fin_ubo) p = {PLACE_UBO, (uint8_t)fente_ubo++, 0, 0, 0};
    }

    if (grouper) for (auto& q : noms) { // tout par la mémoire du jeu, sauf les constantes ; les vec4 d'un bloc à part, aligné sur 16
        Emplacement& p = e.places[q.n];
        if (p.sorte != PLACE_PLAT) p = {};
        const std::string acces = q.nom + ".data[";
        if (p.sorte || e.buf[q.n].is_written || e.buf[q.n].type != GCN_BUFFER_GUEST) continue;
        std::string t = s;
        bool tous = false;
        for (size_t i = 0; (i = t.find("uvec4(" + acces, i)) != std::string::npos;) {
            const size_t f = Ferme(t, i + 6, '(', ')');
            std::string idx[4];
            size_t k = i + 6;
            for (int c = 0; c < 4 && t.compare(k, acces.size(), acces) == 0; c++) { const size_t z = Ferme(t, k + acces.size(), '[', ']'); idx[c] = SansBorne(t.substr(k + acces.size(), z - k - acces.size())); k = z + 3; }
            tous = true;
            for (int c = 1; c < 4; c++) tous &= idx[c] == "(" + idx[0] + " + " + std::to_string(c) + "u)";
            if (!tous) break;
            t.replace(i, f + 1 - i, "aligne.d[(" + idx[0] + " + lot.t[J + " + std::to_string(q.n >> 2) + "u]." + "xyzw"[q.n & 3] + ") >> 2u]");
        }
        if (!tous || t.find(acces) != std::string::npos) continue;
        s = t;
        p.sorte = PLACE_ALIGNE;
    }
    std::string blocs;
    bool bases = false, plat = false, plans = false, global[2][2] = {}; // [flottant][écrit par l'étage]
    static const char* const noms_jeu[2][2] = {{"jeu_u", "jeu_ue"}, {"jeu_f", "jeu_fe"}};
    for (auto& q : noms) {
        const uint32_t type = e.buf[q.n].type;
        const Emplacement p = e.places[q.n];
        const bool u = type == GCN_BUFFER_FLATBUF || p.sorte == PLACE_PLAT, c = type == GCN_BUFFER_CLIP_PLANES;
        const bool g = !u && !c && !p.sorte && (grouper || q.n >= 15), ecrit = e.buf[q.n].is_written;
        if (u || c || g || p.sorte) {
            const size_t acc = s.find("} " + q.nom + ";\n"), d = s.rfind("layout(binding = ", acc);
            s.erase(d, acc + q.nom.size() + 4 - d);
        }
        const std::string base = std::string(grouper ? "lot.t[J + " : "bases.b[") + std::to_string(q.n >> 2) + "u]." + "xyzw"[q.n & 3], acces = q.nom + ".data[";
        for (size_t i = 0; (i = s.find(acces, i)) != std::string::npos;) {
            const size_t x = i + acces.size(), y = Ferme(s, x, '[', ']');
            const std::string idx = s.substr(x, y - x), nu = SansBorne(idx);
            const Lin l = Lineaire{defs, nu, 0, 0}.Somme();
            std::string neuf;
            if (p.sorte == PLACE_FLUX) {
                for (auto& k : e.champs) if (k.fente == p.fente && l.add * 4 >= k.decalage && l.add * 4 < k.decalage + k.composantes * 4u) {
                    neuf = "flux" + std::to_string(k.lieu);
                    if (k.composantes > 1) neuf += std::string(".") + "xyzw"[l.add - k.decalage / 4];
                }
            } else if (u || c || p.sorte == PLACE_UBO) {
                const std::string bloc = c ? "plans.d" : u ? (grouper ? "lot.t" : "plat.d") : "ubo" + std::to_string(p.fente) + ".d";
                if (u && l.ok && !l.sym) { const uint32_t k = l.add + p.debut; neuf = bloc + (grouper ? "[J + " : "[") + std::to_string((k >> 2) + (grouper ? 6 : 0)) + "u]." + "xyzw"[k & 3]; }
                else {
                    std::string k = "(" + nu + ")";
                    if (p.sorte == PLACE_PLAT) k = "(min" + ("(" + nu) + ", " + std::to_string(p.mots - 1) + "u) + " + std::to_string(p.debut) + "u)";
                    if (p.sorte == PLACE_UBO) k = "(" + k + " + " + base + ")", bases = true;
                    const bool decale = p.sorte == PLACE_UBO;
                    const int r = decale ? -1 : Reste4{defs, nu, 0, 0}.Tout();
                    // une composante calculée demande le correctif de olympus-uam.patch, UAM lit sinon toujours x
                    neuf = bloc + (grouper ? "[J + 6u + (" : "[(") + k + " >> 2u)]" + (r >= 0 ? std::string(".") + "xyzw"[r] : "[" + k + " & 3u]");
                }
                if (q.flottant) neuf = "uintBitsToFloat(" + neuf + ")";
            } else if (g) neuf = std::string(noms_jeu[q.flottant][ecrit]) + ".data[(" + idx + ") + " + base + "]", bases = true;
            else if (e.buf[q.n].type == GCN_BUFFER_GUEST) neuf = acces + "(" + idx + ") + " + base + "]", bases = true;
            else { i = y; continue; }
            s.replace(i, y + 1 - i, neuf);
            i += u || c || g || p.sorte ? 1 : acces.size();
        }
        plat |= u; plans |= c;
        if (g) global[q.flottant][ecrit] = true;
    }
    e.bases = bases;
    if (grouper) blocs += "layout(binding = 1, std140) uniform Lot { uvec4 t[4096]; } lot;\nlayout(binding = 2, std140) uniform Repartition { uvec4 g[4096]; } repartition;\nlayout(binding = 14, std430) readonly buffer Aligne { uvec4 d[]; } aligne;\nuint J, premier;\n";
    else if (plat) blocs += "layout(binding = 1, std140) uniform Plat { uvec4 d[" + std::to_string(e.plat_mots / 4) + "]; } plat;\n";
    if (plans) blocs += "layout(binding = 2, std140) uniform Plans { uvec4 d[6]; } plans;\n";
    if (bases && !grouper) blocs += "layout(binding = 3, std140) uniform Bases { uvec4 b[16]; } bases;\n";
    for (auto& p : e.places) if (p.sorte == PLACE_UBO) { const std::string k = std::to_string(p.fente); blocs += "layout(binding = " + k + ", std140) uniform Ubo" + k + " { uvec4 d[4096]; } ubo" + k + ";\n"; }
    for (auto& k : e.champs) blocs += "layout(location = " + std::to_string(k.lieu) + ") in " + (k.composantes == 1 ? (k.entier ? "uint" : "float") : std::string(k.entier ? "uvec" : "vec") + std::to_string(k.composantes)) + " flux" + std::to_string(k.lieu) + ";\n";
    // Ce que l'étage écrit se relit par-dessus une barrière : sans « coherent », UAM le lirait dans le cache L1, qui ne la voit pas.
    // Le reste garde ce cache.
    for (int f = 0; f < 2; f++) for (int w = 0; w < 2; w++) if (global[f][w])
        blocs += std::string("layout(binding = 15, std430) ") + (w ? "coherent" : "readonly") + " buffer Jeu" + "UF"[f] + (w ? "e" : "") + " { " + (f ? "float" : "uint") + " data[]; } " + noms_jeu[f][w] + ";\n";
    e.plans = plans;
    size_t at = 0;
    while (s[at] == '#' || s[at] == '\n') at = s.find('\n', at) + 1;
    s.insert(at, blocs);
}

// textureGrad à gradient nul sur une carte d'ombre : nouveau la fait en quatre lectures sous boucle. Les cartes d'ombre du
// jeu n'ont qu'un niveau, texture() y lit la même chose.
static void OmbreSansGradient(std::string& s) {
    for (size_t i = 0; (i = s.find("textureGrad(tex", i)) != std::string::npos;) {
        const size_t v = s.find(',', i), f = Ferme(s, i + 12, '(', ')');
        const std::string nom = s.substr(i + 12, v - i - 12), fin = ", vec2(0.0), vec2(0.0)";
        const size_t d = s.find(" " + nom + ";"), l = s.rfind('\n', d);
        if (f < fin.size() || s.compare(f - fin.size(), fin.size(), fin)) { i = f; continue; }
        const bool ombre = s.substr(l, d - l).find("Shadow") != std::string::npos;
        s.replace(f - fin.size(), fin.size(), ombre ? "" : ", 0.0");
        s.replace(i, 11, ombre ? "texture" : "textureLod");
    }
}

// Rendu interne réduit : le shader garde les coordonnées du jeu, le bloc Bases donne l'échelle réelle de chaque surface lue
// par texelFetch et l'inverse de celle de la cible.
static void Echelles(Etage& e, std::string& s) {
    const auto valeur = [](size_t k) { return "uintBitsToFloat(bases.b[" + std::to_string(14 + k / 4) + "u]." + "xyzw"[k % 4] + ")"; };
    e.echelles.clear();
    for (size_t u = 0; u < e.unites.size(); u++) {
        const std::string f = "texelFetch(tex" + std::to_string(u) + ", ivec2(";
        bool vu = false;
        for (size_t d = 0; (d = s.find(f, d)) != std::string::npos;) {
            const size_t a = d + f.size() - 6, z = Ferme(s, a + 6, '(', ')');
            if (e.echelles.size() == 7) { e.erreur = "trop d'unités lues par texelFetch"; return; }
            s.replace(a, z + 1 - a, "ivec2((vec2(" + s.substr(a, z + 1 - a) + ") + 0.5) * " + valeur(1 + e.echelles.size()) + ")"); // le demi-texel absorbe l'arrondi
            d = a;
            vu = true;
        }
        if (vu) e.echelles.push_back((uint8_t)u);
    }
    if (e.info.sw_stage == GCN_SW_FRAGMENT && s.find("gl_FragCoord") != std::string::npos) {
        Tout(s, "gl_FragCoord", "pixel_jeu");
        const size_t m = s.find("void main()\n{\n");
        s.insert(m + 14, "    pixel_jeu = vec4((floor(gl_FragCoord.xy) + 0.5) * " + valeur(0) + ", gl_FragCoord.zw);\n");
        s.insert(m, "vec4 pixel_jeu;\n");
        e.bases = true;
    }
    if (!e.echelles.empty()) e.bases = true;
    if (e.bases && s.find("uniform Bases {") == std::string::npos) {
        size_t at = 0;
        while (s[at] == '#' || s[at] == '\n') at = s.find('\n', at) + 1;
        s.insert(at, "layout(binding = 3, std140) uniform Bases { uvec4 b[16]; } bases;\n");
    }
}

// Un seul calcul pour tous les travaux d'un même programme : chaque groupe de 32 invocations lit son travail (adresses,
// tailles, constantes) et son premier élément dans une table remplie par le processeur.
static void Grouper(Etage& e, std::string& s) {
    static const std::string local = "layout(local_size_x = 1024, local_size_y = 1, local_size_z = 1) in;", inv = "(gl_WorkGroupID.x * 1024u) + gl_LocalInvocationID.x";
    const size_t l = s.find(local), i = s.find(inv);
    e.groupable = false;
    if (l == std::string::npos || i == std::string::npos || s.find("shared ") != std::string::npos || !e.unites.empty() || !e.stockage.empty() || e.buf.size() > 12 || e.plat_mots > 72) return;
    s.replace(i, inv.size(), "premier + gl_LocalInvocationID.x");
    if (s.find("gl_WorkGroupID", 0) != std::string::npos || s.find("gl_GlobalInvocationID") != std::string::npos) return;
    s.replace(s.find(local), local.size(), "layout(local_size_x = 32, local_size_y = 1, local_size_z = 1) in;");
    Tout(s, "push_data.buf_sizes[", "lot.t[J + 3u + ");
    const size_t d = s.find("layout(binding = 0, std140) uniform AuxData");
    if (d != std::string::npos) s.erase(d, s.find("push_data;", d) + 10 - d);
    s.insert(s.find("void main()\n{\n") + 14, "    uint lu = repartition.g[gl_WorkGroupID.x >> 2u][gl_WorkGroupID.x & 3u];\n    J = (lu >> 16u) * 24u;\n    premier = (lu & 65535u) * 32u;\n");
    e.groupable = true;
}

bool VersGlsl(Etage& e, bool grouper) try {
    e.unites.clear(), e.stockage.clear(), e.erreur.clear();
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
    Tampons(e, e.glsl, grouper);
    if (grouper) Grouper(e, e.glsl);
    if (!grouper) Echelles(e, e.glsl);
    OmbreSansGradient(e.glsl);
    // l'ordre des accès à la mémoire partagée est déjà tenu par barrier() ; MEMBAR attend toute la mémoire
    Tout(e.glsl, "memoryBarrierShared();", "");
    if (e.buf.size() < 16) {
        Tout(e.glsl, "groupMemoryBarrier();", "");
        Tout(e.glsl, ") coherent ", ") ");
    }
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
        e.unites[u].compare = decl.find("Shadow") != std::string::npos;
        e.unites[u].type = (decl.find("3D") != std::string::npos ? 1 : decl.find("Cube") != std::string::npos ? 2 : decl.find("2DArray") != std::string::npos ? 3 : 0);
        e.unites[u].entier = (decl.find("isampler") != std::string::npos || decl.find("usampler") != std::string::npos);
    }
    if (!e.erreur.empty()) return false;
    return true;
} catch (const std::exception& x) {
    e.erreur = std::string("SPIRV-Cross : ") + x.what();
    return false;
}

void Lister(Etage& e) {
    gcn_shader_get_info(e.sh, &e.info);
    e.buf.resize(e.info.num_buffers), e.img.resize(e.info.num_images), e.smp.resize(e.info.num_samplers), e.att.resize(e.info.num_vertex_attribs);
    for (uint32_t i = 0; i < e.info.num_buffers; i++) gcn_shader_get_buffer(e.sh, i, &e.buf[i]);
    for (uint32_t i = 0; i < e.info.num_images; i++) gcn_shader_get_image(e.sh, i, &e.img[i]);
    for (uint32_t i = 0; i < e.info.num_samplers; i++) gcn_shader_get_sampler(e.sh, i, &e.smp[i]);
    for (uint32_t i = 0; i < e.info.num_vertex_attribs; i++) gcn_shader_get_vertex_attrib(e.sh, i, &e.att[i]);
}

template <class T> static void Mettre(std::vector<uint8_t>& o, const T* p, size_t n) { o.insert(o.end(), (const uint8_t*)p, (const uint8_t*)(p + n)); }
std::vector<uint8_t> Serrer(const Etage& e, const void* dksh, size_t taille) {
    std::vector<uint8_t> o;
    const auto prog = srt_serrer(e.sh->info.srt_info.program);
    EtageRendu r{};
    EtageInfo& i = r.i;
    i.stade = e.info.sw_stage == GCN_SW_VERTEX ? 0 : e.info.sw_stage == GCN_SW_FRAGMENT ? 1 : 2;
    i.hash = (uint32_t)e.info.pgm_hash;
    i.nprog = (uint32_t)prog.size();
    i.plat = std::max(16u, e.info.flatbuf_size_dw);
    i.ntampons = e.buf.size(), i.nimages = e.img.size(), i.nsamplers = e.smp.size(), i.nattributs = e.att.size(), i.nunites = e.unites.size(), i.nstockage = e.stockage.size();
    i.plans = e.plans, i.memoire_jeu = e.info.uses_guest_memory, i.partage = e.info.shared_memory_size, i.dksh = (uint32_t)taille;
    r.s = {e.plat_mots, (uint32_t)e.champs.size(), e.bases, 0};
    r.nechelles = (uint32_t)e.echelles.size(), r.groupable = e.groupable;
    std::copy(e.echelles.begin(), e.echelles.end(), r.echelles);
    Mettre(o, &r, 1);
    Mettre(o, prog.data(), prog.size());
    for (auto& b : e.buf) {
        Tampon t{};
        memcpy(&t.v, &b.sharp, sizeof t.v);
        t.v.post = b.post_op;
        t.type = b.type, t.masque_dw1 = b.post_op_dw1_mask, t.decalage_dw2 = b.post_op_dw2_shift, t.ecrit = b.is_written, t.unite = b.buffer_slot;
        Mettre(o, &t, 1);
    }
    for (auto& b : e.img) { Image_ t{}; memcpy(&t.v, &b.sharp, sizeof t.v); Mettre(o, &t, 1); }
    for (auto& b : e.smp) { Sampler_ t{}; memcpy(&t.v, &b.sharp, sizeof t.v); t.v.post = b.post_op, t.post_dw3 = b.post_op_tsharp_dw3_off; Mettre(o, &t, 1); }
    for (auto& b : e.att) { Attribut t{}; t.lieu = b.location, t.sgpr = b.sgpr_base, t.mot = b.dword_offset, t.nb = b.num_elements, t.decalage = b.inst_offset, t.diviseur = b.divisor; Mettre(o, &t, 1); }
    Mettre(o, e.places.data(), e.places.size());
    Mettre(o, e.champs.data(), e.champs.size());
    Mettre(o, e.unites.data(), e.unites.size());
    std::vector<int16_t> u(e.stockage);
    if (u.size() & 1) u.push_back(0);
    Mettre(o, u.data(), u.size());
    Mettre(o, (const uint8_t*)dksh, taille);
    return o;
}
