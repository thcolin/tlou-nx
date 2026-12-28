// Choix du shader d'un dessin : permutations compilées d'avance sur le Mac, retrouvées par le hachage du programme et par la
// spécialisation de gcn-recompiler. Un repli les compile sur place quand le compilateur est lié.
#include <mutex>
#include <condition_variable>
#include <deque>
#include <regex>
#include <sys/stat.h>
#include "interne.h"
#include "commun/glsl.h"
#include "../../rejeu-image/commun/srt.h"

extern "C" __attribute__((weak)) void* gow3_uam_compile(int stage, const char* glsl, size_t* size, char* log, size_t log_size);
extern "C" __attribute__((weak)) void gow3_uam_set_ldg(int);
struct Permutation { std::unique_ptr<Compile> c; const Entree* pack; bool lue; };
struct Prog { std::vector<Permutation> l; std::unordered_map<u64, Compile*> memo; };
static std::unordered_map<u64, Prog> progs;                       // hachage << 3 | stade
struct Place_ { u64 hachage; const u8* pied; Prog* prog; u64 cle[2]; Compile* trouve[2]; };   // cle : les deux derniers choix
static std::unordered_map<u64, Place_> par_adresse;               // adresse du programme << 3 | stade
static std::vector<Entree> entrees;
static FILE* pack;
static gcn_profile profil;
static std::deque<std::vector<u8>> gardes;

static bool LireJeu(void*, u64 a, void* d, u64 n) {
    for (u8* o = (u8*)d; n;) {
        const u8* p = Cpu(a);
        const u64 k = std::min<u64>(n, (1u << BLOC) - (a & ((1u << BLOC) - 1)));
        if (!p) return false;
        memcpy(o, p, k);
        o += k, a += k, n -= k;
    }
    return true;
}

// ---------------------------------------------------------------- programmes
static DkMemBlock bloc_code;
static u8* cpu_code;
static u32 pris_code, taille_code;
bool ChargerCode(DkShader* s, const void* dksh, u32 n, bool tot) {
    u32 at = (pris_code + 255) & ~255u;
    if (!bloc_code || at + n + DK_SHADER_CODE_UNUSABLE_SIZE > taille_code) { // les programmes ne partent jamais : un bloc plein reste
        taille_code = 8 << 20, at = 0;
        DkGpuAddr g;
        if (!(bloc_code = Allouer(U_CODE, taille_code, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code, &cpu_code, &g))) return false;
    }
    memcpy(cpu_code + at, dksh, n);
    u32 po;
    memcpy(&po, (const u8*)dksh + 16, 4);
    if (tot) cpu_code[at + po + 25] = 1; // DkshProgramHeader::frag.early_fragment_tests
    pris_code = at + n;
    DkShaderMaker m;
    dkShaderMakerDefaults(&m, bloc_code, at);
    dkShaderInitialize(s, &m);
    return dkShaderIsValid(s);
}
// Les étages que les réglages coupent ou remplacent. Leur liste vient du jeu : elle est dans roles.txt, à côté du pack, « hachage rôle » par ligne.
static const char* const noms_roles[] = {"", "tissu", "ao", "ao_flou", "capsules", "capsules_dessin", "capsules_flou", "prepare", "vitesse", "bloom", "ton", "flou", "mouvement", "composition", "ecran", "copie"};
static std::unordered_map<u32, u32> roles;
static u32 RoleDe(u32 h) { auto it = roles.find(h); return it == roles.end() ? (u32)ROLE_AUCUN : it->second; }
static void LireRoles(std::string chemin) {
    chemin.replace(chemin.rfind('/') + 1, std::string::npos, "roles.txt");
    FILE* f = fopen(chemin.c_str(), "r");
    if (!f) { Dire("[rendu] roles.txt absent : aucun effet ne peut être coupé"); return; }
    u32 h;
    char n[32];
    while (fscanf(f, "%x %31s", &h, n) == 2) for (u32 i = 1; i < std::size(noms_roles); i++) if (!strcmp(n, noms_roles[i])) roles[h] = i;
    fclose(f);
}
static std::unique_ptr<Compile> LireEtage(const u8* p, u32 n) {
    auto c = std::make_unique<Compile>();
    Compile& e = *c;
    const u8* fin = p + n;
    memcpy(&e.r, p, sizeof e.r);
    p += sizeof e.r;
    const EtageInfo& i = e.r.i;
    e.prog = (const u32*)p, p += i.nprog * 4;
    e.tampons = (const Tampon*)p, p += i.ntampons * sizeof(Tampon);
    e.images = (const Image_*)p, p += i.nimages * sizeof(Image_);
    e.samplers = (const Sampler_*)p, p += i.nsamplers * sizeof(Sampler_);
    e.attributs = (const Attribut*)p, p += i.nattributs * sizeof(Attribut);
    e.places = (const Emplacement*)p, p += i.ntampons * sizeof(Emplacement);
    e.champs = (const ChampInfo*)p, p += e.r.s.nchamps * sizeof(ChampInfo);
    e.unites = (const Unite*)p, p += i.nunites * sizeof(Unite);
    e.stockage = (const int16_t*)p, p += (i.nstockage + (i.nstockage & 1)) * 2;
    e.a_tot = false, e.objet = nullptr, e.role = ROLE_AUCUN;
    e.tables = 0xCBF29CE484222325ull ^ i.plat;
    for (u32 k = 0; k < i.nprog; k++) e.tables = (e.tables ^ e.prog[k]) * 0x100000001B3ull;
    if (p + i.dksh > fin || !ChargerCode(&e.shader, p, i.dksh, false)) return nullptr;
    u32 po;
    memcpy(&po, p + 16, 4);
    if (i.stade == 1 && !p[po + 25]) e.a_tot = ChargerCode(&e.tot, p, i.dksh, true);
    e.role = RoleDe(i.hash);
    return c;
}
static bool Lire(Permutation& p, u64 code) { // la description et le programme, au premier usage
    if (p.lue) return p.c != nullptr;
    p.lue = true;
    const Entree& t = *p.pack;
    const u32 no = (t.objet + 3) & ~3u;
    gardes.emplace_back(no + t.etage + t.lot);
    std::vector<u8>& d = gardes.back();
    fseek(pack, t.position, SEEK_SET);
    if (fread(d.data(), 1, d.size(), pack) != d.size() || !(p.c = LireEtage(&d[no], t.etage))) { NonGere("étage illisible dans le pack"); return false; }
    if (t.lot) p.c->lot = LireEtage(&d[no + t.etage], t.lot);
    char m[200] = "";
    if (gcn_shader_deserialize(d.data(), t.objet, code, (gcn_shader**)&p.c->objet, m, sizeof m) != GCN_OK) { NonGere("description refusée : %s", m); p.c.reset(); return false; }
    if (p.c->lot) p.c->lot->objet = p.c->objet;     // mêmes tables
    return true;
}
bool TablesDe(const Compile& e, const u32* ud, bool (*lire)(void*, u64, void*, u64), u32* plat) {
    if (!e.objet) return false;
    gcn_shader_build_flatbuf((const gcn_shader*)e.objet, ud, lire, nullptr, plat, e.r.i.plat); // faux : une lecture hors de la mémoire, laissée à zéro
    return true;
}
bool OuvrirPack(const char* chemin) {
    LireRoles(chemin);
    ProfilMaxwell(&profil);
    gcn_set_log_level(5);
    if (gow3_uam_set_ldg) gow3_uam_set_ldg(emulateur);
    u32 t[2];
    if (!(pack = fopen(chemin, "rb")) || fread(t, 4, 2, pack) != 2 || t[0] != PACK_MAGIE) return false;
    entrees.resize(t[1]);
    if (fread(entrees.data(), sizeof(Entree), t[1], pack) != t[1]) return false;
    for (auto& e : entrees) progs[e.hachage << 3 | (e.stade == GCN_HW_VS ? 0 : e.stade == GCN_HW_PS ? 1 : 2)].l.push_back({nullptr, &e, false});
    Dire("[rendu] %u étages compilés d'avance, %zu programmes", t[1], progs.size());
    return true;
}

// ---------------------------------------------------------------- repli
// Ryujinx rend NaN là où FMNMX rend l'autre opérande, et lavapipe a des sous-groupes de 4 : même réécriture que pour le pack de l'émulateur.
static void PourRyujinx(std::string& s) {
    static const char repere[] = "#define GOW3_FMZ 1\n", sur[] = R"(#define GOW3_FMZ 1
bool ennan(float a) { return (floatBitsToUint(a) & 2147483647u) > 2139095040u; }
float tmax(float a, float b) { return ennan(a) ? b : ennan(b) ? a : max(a, b); }
float tmin(float a, float b) { return ennan(a) ? b : ennan(b) ? a : min(a, b); }
float tclamp(float a, float b, float c) { return tmin(tmax(a, b), c); }
int tmax(int a, int b) { return max(a, b); }
uint tmax(uint a, uint b) { return max(a, b); }
int tmin(int a, int b) { return min(a, b); }
uint tmin(uint a, uint b) { return min(a, b); }
int tclamp(int a, int b, int c) { return clamp(a, b, c); }
uint tclamp(uint a, uint b, uint c) { return clamp(a, b, c); }
)";
    static const std::regex bornes("\\b(max|min|clamp)\\("), un("(shared_mem_u32\\[.+?\\]) = uint\\(subgroupAny\\((\\w+)\\)\\);"), tous("(shared_mem_u32\\[.+?\\]) = \\(subgroupBallot\\((.+?)\\)\\.xy\\)\\.x;");
    if (s.find("shared uint shared_mem_u32[8256];") != std::string::npos) { // 256 octets de trop pour lavapipe : les seize derniers éléments sur 2040 les prêtent
        for (u32 k = 32768; k < 33024; k += 4) for (size_t i; (i = s.find(" " + std::to_string(k) + "u")) != std::string::npos || (i = s.find("[" + std::to_string(k) + "u")) != std::string::npos;) s.replace(i + 1, 5, std::to_string(k - 384));
        s.replace(s.find("shared_mem_u32[8256]"), 20, "shared_mem_u32[8192]");
    }
    // valeur du premier fil d'un groupe de 32 : sans elle les boucles d'attente ne finissent pas
    static const std::regex premier("uint _[0-9]+ = subgroupBallotFindLSB\\(subgroupBallot\\((_[0-9]+)\\)\\);\\s*(shared_mem_u32\\[[^;]+?\\]) = subgroupBroadcast\\((_[0-9]+), [^;]*\\);\\s*(shared_mem_u32\\[[^;]+?\\]) = \\(subgroupBallot\\(\\1\\)\\.xy\\)\\.x;");
    if (s.find("] = subgroupBroadcast(") != std::string::npos) s = std::regex_replace(s, premier, "{ $4 = 0u; barrier(); if ($1) { atomicOr($4, 1u << (gl_LocalInvocationIndex & 31u)); } barrier(); uint premier_ = $4; if ((gl_LocalInvocationIndex & 31u) == (premier_ == 0u ? 0u : uint(findLSB(premier_)))) { $2 = $3; } }");
    std::string o;
    for (size_t i = 0; i < s.size();) {
        const size_t f = std::min(s.find('\n', i), s.size() - 1) + 1;
        std::string l = std::regex_replace(s.substr(i, f - i), bornes, "t$1(");
        if (l.find("shared_mem_u32[") != std::string::npos && l.find("subgroup") != std::string::npos) {
            l = std::regex_replace(l, un, "{ $1 = 0u; barrier(); if ($2) { atomicOr($1, 1u); } }");
            l = std::regex_replace(l, tous, "{ $1 = 0u; barrier(); if ($2) { atomicOr($1, 1u << (gl_LocalInvocationIndex & 31u)); } }");
        }
        o += l, i = f;
    }
    if (const size_t p = o.find(repere); p != std::string::npos && o != s) o.replace(p, sizeof repere - 1, sur), s = std::move(o);
}
// Ce qui manque au pack se garde dans le dossier rendu_repli : « empaqueter » en fait un pack, sur le Mac.
static void Garder(const Etage& e) {
    void* o = nullptr;
    size_t t = 0;
    if (gcn_shader_serialize(e.sh, &o, &t) != GCN_OK) return;
    u32 cle = 0;                                    // une description par permutation
    for (size_t i = 0; i < t; i++) cle = (cle ^ ((const u8*)o)[i]) * 16777619u;
    char n[256];
    snprintf(n, sizeof n, "%s/%08x-%08x.gcn", rendu_repli, (u32)e.info.pgm_hash, cle);
    if (FILE* f = access(n, F_OK) ? fopen(n, "wb") : nullptr) {
        const u32 h[2] = {(u32)e.buf.size(), (u32)t};
        fwrite(h, 4, 2, f), fwrite(e.taille_max.data(), 4, h[0], f), fwrite(e.pas.data(), 4, h[0], f), fwrite(o, 1, t, f);
        fclose(f);
    }
    gcn_free(o);
}
struct Commande { u64 cle_prog, code; Etage* e; u64 memo; };
static std::mutex m_repli;
static std::condition_variable c_repli, c_fait;
static std::deque<Commande> a_faire;
struct Rendu_ { Commande c; std::vector<u8> d; };
static std::vector<Rendu_> faits;
static bool fil_repli, arret_repli;
static Thread fil_compile;
static void Compiler(void*) {
    for (;;) {
        Commande c;
        { std::unique_lock l(m_repli); c_repli.wait(l, [] { return !a_faire.empty() || arret_repli; }); if (arret_repli) return; c = a_faire.front(); a_faire.pop_front(); }
        std::vector<u8> d;
        char m[300] = "";
        size_t n = 0;
        if (rendu_repli) Garder(*c.e);
        const bool traduit = VersGlsl(*c.e);
        if (traduit && emulateur) PourRyujinx(c.e->glsl);
        if (traduit) if (void* k = gow3_uam_compile(c.e->info.sw_stage == GCN_SW_VERTEX ? 0 : c.e->info.sw_stage == GCN_SW_FRAGMENT ? 4 : 5, c.e->glsl.c_str(), &n, m, sizeof m)) { d = Serrer(*c.e, k, n); free(k); }
        if (d.empty()) Dire("[rendu] shader %08lx refusé : %s %s", (unsigned long)c.e->info.pgm_hash, c.e->erreur.c_str(), m);
        std::lock_guard l(m_repli);
        faits.push_back({c, std::move(d)});
        c_fait.notify_all();
    }
}
static bool Demander(u64 cle, u64 memo, u64 code, int stade, const gcn_runtime_info& rt, const u32* ud) {
    if (emulateur && RoleDe((u32)(cle >> 3)) == ROLE_TISSU) return false; // Ryujinx ne sait pas l'exécuter
    mes.shaders_absents++;
    NonGere("shader %08lx sans permutation compilée%s", (unsigned long)(cle >> 3), gow3_uam_compile ? ", compilé sur place" : "");
    if (!gow3_uam_compile) return false;
    auto* e = new Etage;
    gcn_compile_desc d{};
    d.hw_stage = stade == 0 ? GCN_HW_VS : stade == 1 ? GCN_HW_PS : GCN_HW_CS, d.sw_stage = stade == 0 ? GCN_SW_VERTEX : stade == 1 ? GCN_SW_FRAGMENT : GCN_SW_COMPUTE;
    d.code_addr = code, d.runtime = &rt, d.profile = &profil, d.read_guest = LireJeu;
    memcpy(d.user_data, ud, 64);
    char m[300] = "";
    if (gcn_compile(&d, &e->sh, m, sizeof m) != GCN_OK) { Dire("[rendu] shader %08lx non traduit : %s", (unsigned long)(cle >> 3), m); delete e; return false; }
    Lister(*e);
    e->taille_max.resize(e->buf.size()), e->pas.resize(e->buf.size());
    std::vector<u32> plat(std::max(16u, e->info.flatbuf_size_dw));
    gcn_shader_build_flatbuf(e->sh, ud, LireJeu, nullptr, plat.data(), plat.size());
    for (u32 i = 0; i < e->buf.size(); i++) {
        u32 v[4];
        gcn_buffer_desc b;
        if (e->buf[i].type != GCN_BUFFER_GUEST || !gcn_shader_fetch_buffer_sharp(e->sh, i, plat.data(), code, v)) continue;
        gcn_decode_buffer(v, &b);
        e->taille_max[i] = b.size_bytes, e->pas[i] = (int)b.stride;
    }
    if (!fil_repli) { fil_repli = R_SUCCEEDED(threadCreate(&fil_compile, Compiler, nullptr, nullptr, 4 << 20, 0x3B, -2)) && R_SUCCEEDED(threadStart(&fil_compile)); }
    std::lock_guard l(m_repli);
    a_faire.push_back({cle, code, e, memo});
    c_repli.notify_one();
    return fil_repli;
}
static void Recevoir() {
    if (!fil_repli) return;
    std::lock_guard l(m_repli);
    for (auto& f : faits) {
        Prog& p = progs[f.c.cle_prog];
        if (f.d.empty()) continue;
        gardes.push_back(std::move(f.d));
        Permutation n{LireEtage(gardes.back().data(), (u32)gardes.back().size()), nullptr, true};
        if (!n.c) continue;
        gcn_shader_release_code(f.c.e->sh, 1);
        n.c->objet = f.c.e->sh;
        p.memo[f.c.memo] = n.c.get();
        p.l.push_back(std::move(n));
        delete f.c.e;
    }
    faits.clear();
}

// ---------------------------------------------------------------- choix
static inline void Hacher(u64& h, u64 v) { h = (h ^ v) * 0xD6E8FEB86659FD93ull, h ^= h >> 32; }
static u64 CleSpec(const Compile& e, const u32* ud, const u32* plat, u64 h) {
    u32 v[8];
    for (u32 i = 0; i < e.r.i.ntampons; i++) if (e.tampons[i].type == 0) { lecture(&e.tampons[i].v, plat, v); Hacher(h, (u64)(v[1] >> 16) << 34 | (u64)(v[0] & 3) << 32 | v[3] | (u64)(!v[0] && !(v[1] & 0xFFFF)) << 63); }
    for (u32 i = 0; i < e.r.i.nimages; i++) { memset(v, 0, sizeof v); lecture(&e.images[i].v, plat, v); Hacher(h, (u64)(v[1] >> 20) << 32 | v[3]); Hacher(h, (u64)v[5] << 1 | !!(v[0] | (v[1] & 0xFF))); }
    for (u32 i = 0; i < e.r.i.nsamplers; i++) { lecture(&e.samplers[i].v, plat, v); Hacher(h, (u64)v[0] << 32 | v[3]); }
    for (u32 i = 0; i < e.r.i.nattributs; i++) {
        const Attribut& a = e.attributs[i];
        u32 w[4] = {};
        LireJeu(nullptr, (ud[a.sgpr] | (u64)ud[a.sgpr + 1] << 32) + a.mot * 4, w, 16);
        Hacher(h, (u64)(w[1] >> 16) << 34 | (u64)(w[0] & 3) << 32 | w[3]);
    }
    return h;
}
Compile* EtagePour(const u32* regs, int stade) {
    Poste poste(P_SHADERS);
    static u32 image;
    if (image != (u32)mes.images) image = (u32)mes.images, Recevoir();
    const gcn_hw_stage hw = stade == 0 ? GCN_HW_VS : stade == 1 ? GCN_HW_PS : GCN_HW_CS;
    u64 code;
    u32 ud[16];
    gcn_stage_from_regs(regs, 0xD000, hw, &code, ud);
    if (!code) return nullptr;
    static struct { u64 cle; Place_* p; } proches[2048];           // les nœuds de la table ne bougent pas
    auto& pr = proches[(code >> 8 ^ code >> 19 ^ stade) & 2047];
    bool neuf = false;
    if (pr.cle != (code << 3 | stade)) { auto [it, n] = par_adresse.emplace(code << 3 | stade, Place_{}); pr = {code << 3 | stade, &it->second}, neuf = n; }
    Place_& a = *pr.p;
    if (neuf || !a.pied || memcmp(a.pied, &a.hachage, 4)) { // le jeu charge un autre programme à la même adresse
        u32 n;
        u64 h;
        a.pied = nullptr, a.trouve[0] = a.trouve[1] = nullptr;
        if (!gcn_find_binary_info(LireJeu, nullptr, code, &n, &h)) { NonGere("programme sans pied de page"); return nullptr; }
        a.hachage = h, a.prog = &progs[h << 3 | stade];
        // la signature OrbShdr suit le code, le hachage est 16 octets après elle : ces 4 octets suffisent ensuite à reconnaître le programme
        for (u32 k = 0; k < 0x10000 && !a.pied; k += 4) if (const u8* q = Cpu(code + k); !q) break; else if (*(const u32*)q == 0x5362724F && Contigu(code + k, 24) && !memcmp(q, "OrbShdr", 7) && !memcmp(q + 16, &h, 4)) a.pied = q + 16;
    }
    Prog& p = *a.prog;
    static struct { u32 contexte, sh[24]; u64 code; gcn_runtime_info rt; u64 empreinte; } gardee[3];
    auto& g = gardee[stade];
    gcn_runtime_info& rt = g.rt;
    const u32 debut = stade == 0 ? 0x2C40 : stade == 1 ? 0x2C00 : 0x2E00, nsh = stade == 2 ? 24 : 12;  // sans les données du programme
    if (g.code != code || (stade != 2 && g.contexte != contexte) || memcmp(g.sh, regs + debut, nsh * 4)) {
    memcpy(g.sh, regs + debut, nsh * 4), g.code = code, g.contexte = contexte;
    memset(&rt, 0, sizeof rt);
    const gcn_sw_stage sw = stade == 0 ? GCN_SW_VERTEX : stade == 1 ? GCN_SW_FRAGMENT : GCN_SW_COMPUTE;
    gcn_runtime_info_from_regs(regs, 0xD000, hw, sw, &profil, &rt);
    rt.vs_sw.tess_emulated_primitive = false;
    if (stade == 1) rt.fs.num_samples = 1;
    g.empreinte = 0x9E3779B97F4A7C15ull;
    const u64* r = (const u64*)&rt;
    const u64 bc = rt.ta_bc_base;
    rt.ta_bc_base = 0;
    for (size_t i = 0; i < sizeof rt / 8; i++) if (r[i]) Hacher(g.empreinte, r[i] + i);
    rt.ta_bc_base = bc;
    }
    Compile* base = nullptr;
    for (auto& q : p.l) if (Lire(q, code)) { base = q.c.get(); break; }
    u64 cle = 0;
    if (base) {
        cle = CleSpec(*base, ud, Aplatir(*base, ud, stade), g.empreinte);
        for (int k = 0; k < 2; k++) if (a.trouve[k] && a.cle[k] == cle) return a.trouve[k];
        const auto rendre = [&](Compile* c) { a.cle[1] = a.cle[0], a.trouve[1] = a.trouve[0], a.cle[0] = cle, a.trouve[0] = c; return c; };
        if (auto m = p.memo.find(cle); m != p.memo.end()) return rendre(m->second);
        for (auto& q : p.l) if (Lire(q, code) && q.c->objet && gcn_shader_is_compatible((gcn_shader*)q.c->objet, ud, &rt, LireJeu, nullptr)) return p.memo[cle] = q.c.get();
    } else if (auto m = p.memo.find(cle); m != p.memo.end()) return m->second;
    p.memo[cle] = nullptr;
    if (!Demander(a.hachage << 3 | stade, cle, code, stade, rt, ud)) return nullptr;
    // Un dessin sauté une seule fois peut manquer pour toujours : une table ou une ombre que le jeu ne calcule qu'au chargement.
    // On attend donc le shader, un temps borné.
    {
        std::unique_lock l(m_repli);
        const u64 t0 = armGetSystemTick();
        const bool la = c_fait.wait_for(l, std::chrono::seconds(emulateur ? 8 : 3), [&] { for (auto& f : faits) if (f.c.memo == cle && f.c.cle_prog == (a.hachage << 3 | stade)) return true; return false; });
        attente_ms += Ms(armGetSystemTick() - t0);
        if (!la) return nullptr;
    }
    Recevoir();
    return p.memo[cle];
}
void FermerShaders() {
    if (fil_repli) { { std::lock_guard l(m_repli); arret_repli = true; } c_repli.notify_all(); threadWaitForExit(&fil_compile), threadClose(&fil_compile), fil_repli = false; }
    if (pack) fclose(pack);
    pack = nullptr;
}
