// Rejoue en boucle une image du jeu capturée sur le Mac : paquets PM4, tables de ressources et état lus comme le
// ferait le portage, shaders compilés d'avance. Tout ce qui se passe est dans sdmc:/switch/tlou-rejeu/journal.txt.
#include <switch.h>
#include <deko3d.h>
#include <malloc.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>
#include <algorithm>
#include <vector>
#include "../commun/format.h"
#include "../commun/srt.h"
extern "C" {
#include "gow3_settings.h"
FILE* g_gow3_log_file;
Gow3Settings g_settings;
void gow3_log_flush(void) { if (g_gow3_log_file) fflush(g_gow3_log_file); }
void nx_clock_tick(char* ligne, size_t taille);
unsigned nx_clock_get_mhz(int m);
u32 __nx_applet_exit_mode = 0;
}
#define DOSSIER "sdmc:/switch/tlou-rejeu/"

// ---------------------------------------------------------------- journal
static u64 t_debut;
static double Ms(u64 t) { return t * 1000.0 / armGetSystemTickFreq(); }
static void Dire(const char* f, ...) {
    char b[600];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    if (g_gow3_log_file) { fprintf(g_gow3_log_file, "[%8.2f] %s\n", Ms(armGetSystemTick() - t_debut) / 1000, b); gow3_log_flush(); }
}
static char ou_en_est[96] = "démarrage";
static u32 passe_courante;
extern "C" {
alignas(16) u8 __nx_exception_stack[0x4000];
u64 __nx_exception_stack_size = sizeof __nx_exception_stack;
extern char __start__;
void __libnx_exception_handler(ThreadExceptionDump* c) {
    Dire("PLANTAGE %s : erreur 0x%x, pc +0x%lx, lr +0x%lx, adresse 0x%lx, passe %u", ou_en_est, c->error_desc, c->pc.x - (u64)&__start__, c->lr.x - (u64)&__start__, c->far.x, passe_courante);
    if (g_gow3_log_file) fclose(g_gow3_log_file);
    svcExitProcess();
}
}

struct Compte { char quoi[96]; u32 n, passe; };
static std::vector<Compte> non_gere;
static void NonGere(const char* f, ...) {
    char b[96];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    for (auto& c : non_gere) if (!strcmp(c.quoi, b)) { c.n++; return; }
    if (non_gere.size() > 200) return;
    Compte c{};
    strcpy(c.quoi, b);
    c.n = 1;
    c.passe = passe_courante;
    non_gere.push_back(c);
}

// ---------------------------------------------------------------- deko3d
static DkDevice dev;
static DkQueue file_gpu;
static DkCmdBuf cmd, cmd_aux;
static bool file_perdue;
static u32 plus_grand_brouillon; // octets par groupe de 32 invocations
static void DeboguerDk(void*, const char* ctx, DkResult r, const char* msg) {
    static int n;
    if (n++ < 60) Dire("deko3d : %s, résultat %d, %s (%s, passe %u)", ctx, (int)r, msg ? msg : "", ou_en_est, passe_courante);
    if (r != DkResult_Success) file_perdue = true;
}
struct Zone { DkMemBlock bloc; u8* cpu; DkGpuAddr gpu; u32 taille; };
static u64 octets_gpu[8]; // par usage
static const char* const usages[8] = {"mémoire du jeu", "copie pour remise à zéro", "textures converties", "surfaces de rendu", "shaders", "commandes et tampons par image", "descripteurs et divers", "écran et relevés"};
static Zone Allouer(int usage, u64 n, u32 drapeaux) {
    Zone z{};
    n = (n + 0xFFF) & ~0xFFFull;
    DkMemBlockMaker m;
    dkMemBlockMakerDefaults(&m, dev, (u32)n);
    m.flags = drapeaux;
    z.bloc = dkMemBlockCreate(&m);
    if (!z.bloc) { Dire("ALLOCATION REFUSÉE : %s, %lu Kio", usages[usage], n >> 10); return z; }
    if (drapeaux & DkMemBlockFlags_CpuAccessMask) z.cpu = (u8*)dkMemBlockGetCpuAddr(z.bloc);
    z.gpu = dkMemBlockGetGpuAddr(z.bloc);
    z.taille = (u32)n;
    octets_gpu[usage] += n;
    return z;
}
static DkQueueMaker fabrique_file;
static bool OuvrirFile() {
    dkQueueMakerDefaults(&fabrique_file, dev);
    fabrique_file.commandMemorySize = 1 << 18;
    fabrique_file.flushThreshold = 1 << 15;
    fabrique_file.perWarpScratchMemorySize = 0x10000;
    file_gpu = dkQueueCreate(&fabrique_file);
    file_perdue = false;
    return file_gpu != nullptr;
}

// ---------------------------------------------------------------- données de l'image
struct Unite { int16_t image, sampler, type, entier; };
struct Etage {
    EtageInfo i;
    const u32* prog;
    const Tampon* tampons;
    const Image_* images;
    const Sampler_* samplers;
    const Attribut* attributs;
    const Unite* unites;
    const int16_t* stockage;
    DkShader shader, tot;   // tot : tests de profondeur avant le shader
    bool pret, a_tot;
};
struct Cible { CibleInfo i; DkImage image; u32 depart; bool profondeur; };
struct Texture { TexInfo i; DkImage image; };
static Entete tete;
static u32 table[TLR_NBLOCS];
static std::vector<Etage> etages;
static std::vector<Cible> cibles;
static std::vector<Texture> textures;
static std::vector<Passe> passes;
static std::vector<Vue> vues;
static std::vector<SamplerInfo> samplers;
static std::vector<Plage> restaure;
static std::vector<u32> pm4, regs_depart;
static std::vector<std::vector<u8>> gardes; // blocs que les étages pointent
static Zone z_jeu, z_copie, z_code, z_desc, z_table, z_depart, z_cmd, z_anneau, z_reperes, z_lecture, z_ecran, z_gds;
static u32 nb_textures_ko;

static inline const u32* Lire(u64 a, u32 n) {
    const u64 d = a - TLR_BASE;
    if (d >> 33) return nullptr;
    const u32 b = (u32)(d >> TLR_DECALAGE), r = (u32)d & ((1u << TLR_DECALAGE) - 1), o = table[b];
    if (!o || (r + n > (1u << TLR_DECALAGE) && (b + 1 >= TLR_NBLOCS || table[b + 1] != o + (1u << TLR_DECALAGE)))) return nullptr;
    return (const u32*)(z_jeu.cpu + o + r);
}
static inline u32 Place(u64 a) { const u32* p = Lire(a, 4); return p ? (u32)((const u8*)p - z_jeu.cpu) : 0; }

// Recherche d'une vue par son T#, d'un sampler par son S#, d'une surface par son adresse
static u16 hach_vues[4096], hach_samplers[256], hach_cibles[512];
static inline u32 Melange(const u32* t, int n, u32 h) { for (int i = 0; i < n; i++) h = (h ^ t[i]) * 0x9E3779B1u, h ^= h >> 15; return h; }
static int ChercherVue(const u32* t, u32 type, u32 stockage) {
    for (u32 h = Melange(t, 8, type | stockage << 4);; h++) {
        const u16 i = hach_vues[h & 4095];
        if (!i) return -1;
        const Vue& v = vues[i - 1];
        if (v.type == type && v.stockage == stockage && !memcmp(v.t, t, 32)) return i - 1;
    }
}
static int ChercherSampler(const u32* s, u32 compare) {
    for (u32 h = Melange(s, 4, compare);; h++) {
        const u16 i = hach_samplers[h & 255];
        if (!i) return -1;
        if (samplers[i - 1].compare == compare && !memcmp(samplers[i - 1].s, s, 16)) return i - 1;
    }
}
static int ChercherCible(u64 a) {
    const u32 k = (u32)(a >> 8);
    for (u32 h = Melange(&k, 1, 7);; h++) {
        const u16 i = hach_cibles[h & 511];
        if (!i) return -1;
        if (cibles[i - 1].i.adresse == a) return i - 1;
    }
}

static bool EstProfondeur(u32 f) { return f == DkImageFormat_Z16 || f == DkImageFormat_ZF32 || f == DkImageFormat_ZF32_X24S8; }
static u32 OctetsTexel(u32 f) {
    switch (f) {
    case DkImageFormat_R8_Unorm: case DkImageFormat_R8_Uint: case DkImageFormat_R8_Snorm: return 1;
    case DkImageFormat_RG8_Unorm: case DkImageFormat_RG8_Snorm: case DkImageFormat_R16_Unorm: case DkImageFormat_R16_Float: case DkImageFormat_R16_Uint: case DkImageFormat_Z16: return 2;
    case DkImageFormat_RGBA16_Float: case DkImageFormat_RGBA16_Unorm: case DkImageFormat_RG32_Float: case DkImageFormat_ZF32_X24S8: return 8;
    case DkImageFormat_RGBA32_Float: return 16;
    default: return 4;
    }
}
static const DkImageSwizzle voies[8] = {DkImageSwizzle_Zero, DkImageSwizzle_One, DkImageSwizzle_Zero, DkImageSwizzle_Zero, DkImageSwizzle_Red, DkImageSwizzle_Green, DkImageSwizzle_Blue, DkImageSwizzle_Alpha};

// ---------------------------------------------------------------- envois simples
static void Envoyer(DkCmdBuf c, bool attendre) {
    dkQueueSubmitCommands(file_gpu, dkCmdBufFinishList(c));
    if (attendre) dkQueueWaitIdle(file_gpu); else dkQueueFlush(file_gpu);
}

// ---------------------------------------------------------------- chargement
static bool bruts, emulateur, sans_depart; // fichier sans-depart.txt : les surfaces ne partent pas de l'image précédente, pour voir ce qui est vraiment dessiné
struct Reserve { Zone z; u32 pris; };
static std::vector<Reserve> reserves_textures;
static bool Loger(std::vector<Reserve>& l, int usage, u64 n, u32 align, DkMemBlock* m, u32* o) {
    for (auto& r : l) {
        const u32 at = (r.pris + align - 1) & ~(align - 1);
        if (at + n <= r.z.taille) { *m = r.z.bloc; *o = at; r.pris = at + (u32)n; return true; }
    }
    Zone z = Allouer(usage, std::max<u64>(n, 16 << 20), DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (!z.bloc) return false;
    l.push_back({z, 0});
    return Loger(l, usage, n, align, m, o);
}

static Zone z_envoi;
static void EnvoyerImage(DkImage* im, const u8* d, u64 n, const std::vector<DkImageRect>& r, const std::vector<u64>& o, const std::vector<u8>& niveau, DkImageType) {
    if (n > z_envoi.taille) { Dire("image trop grande pour l'envoi : %lu", n); return; }
    memcpy(z_envoi.cpu, d, n);
    dkCmdBufClear(cmd_aux);
    dkCmdBufAddMemory(cmd_aux, z_desc.bloc, z_desc.taille - 0x40000, 0x40000);
    for (size_t i = 0; i < r.size(); i++) {
        DkImageView v;
        dkImageViewDefaults(&v, im);
        v.mipLevelOffset = niveau[i];
        v.mipLevelCount = 1;
        const DkCopyBuf s{z_envoi.gpu + o[i], 0, 0};
        dkCmdBufCopyBufferToImage(cmd_aux, &s, &v, &r[i], 0);
    }
    dkCmdBufBarrier(cmd_aux, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    Envoyer(cmd_aux, true);
}

static void PreparerTexture(u32 id, const u8* d, u64 n) {
    Texture& t = textures[id];
    memcpy(&t.i, d, sizeof t.i);
    d += sizeof t.i, n -= sizeof t.i;
    const DkImageType ty = t.i.type == 1 ? DkImageType_3D : t.i.type == 3 ? DkImageType_2DArray : DkImageType_2D;
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.type = ty;
    lm.format = (DkImageFormat)t.i.format;
    lm.dimensions[0] = t.i.largeur;
    lm.dimensions[1] = t.i.hauteur;
    lm.dimensions[2] = ty == DkImageType_3D ? t.i.profondeur : ty == DkImageType_2DArray ? t.i.couches : 0;
    lm.mipLevels = t.i.niveaux;
    if (emulateur && ty == DkImageType_3D) lm.flags = DkImageFlags_CustomTileSize, lm.tileSize = DkTileSize_OneGob;
    DkImageLayout l;
    dkImageLayoutInitialize(&l, &lm);
    if (emulateur && ty == DkImageType_3D && t.i.niveaux == 1 && !(t.i.largeur * t.i.bloc & 63)) { // écrite par le processeur, tranche par tranche
        const Zone z = Allouer(2, dkImageLayoutGetSize(&l), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
        const u32 lo = t.i.largeur * t.i.bloc, gobs = lo / 64;
        for (u32 k = 0; k < t.i.profondeur; k++) for (u32 y = 0; y < t.i.hauteur; y++) for (u32 x = 0; x < lo; x++) {
            const u32 g = k * gobs * ((t.i.hauteur + 7) / 8) + y / 8 * gobs + x / 64;
            z.cpu[g * 512 + ((x & 32) << 3 | (y & 6) << 5 | (x & 16) << 1 | (y & 1) << 4 | (x & 15))] = d[(k * t.i.hauteur + y) * lo + x];
        }
        dkImageInitialize(&t.image, &l, z.bloc, 0);
        return;
    }
    DkMemBlock m;
    u32 o;
    if (!Loger(reserves_textures, 2, dkImageLayoutGetSize(&l), dkImageLayoutGetAlignment(&l), &m, &o)) { nb_textures_ko++; return; }
    dkImageInitialize(&t.image, &l, m, o);
    std::vector<DkImageRect> r;
    std::vector<u64> of;
    std::vector<u8> nv;
    u64 at = 0;
    const bool bc = t.i.format >= DkImageFormat_RGB_BC1 && t.i.format <= DkImageFormat_RGBA_BC6H_UF16_Float;
    for (u32 k = 0; k < t.i.niveaux; k++) {
        const u32 w = std::max(1u, t.i.largeur >> k), h = std::max(1u, t.i.hauteur >> k), p = ty == DkImageType_3D ? std::max(1u, t.i.profondeur >> k) : ty == DkImageType_2DArray ? t.i.couches : 1;
        const u32 q = bc ? 4 : 1;
        r.push_back({0, 0, 0, w, h, p});
        of.push_back(at);
        nv.push_back(k);
        at += (u64)((w + q - 1) / q) * ((h + q - 1) / q) * p * t.i.bloc;
    }
    if (at != n) Dire("texture %u : %lu octets attendus, %lu lus", id, at, n);
    EnvoyerImage(&t.image, d, n, r, of, nv, ty);
}

static std::vector<Zone> zones_cibles;
static u32 depart_pris;
static void PreparerCible(u32 id, const u8* d, u64 n) {
    Cible& c = cibles[id];
    memcpy(&c.i, d, sizeof c.i);
    c.profondeur = EstProfondeur(c.i.format);
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.type = c.i.couches > 1 ? DkImageType_2DArray : DkImageType_2D;
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine | (c.i.stockage ? DkImageFlags_UsageLoadStore : 0);
    lm.format = (DkImageFormat)c.i.format;
    lm.dimensions[0] = c.i.largeur;
    lm.dimensions[1] = c.i.hauteur;
    lm.dimensions[2] = c.i.couches > 1 ? c.i.couches : 0;
    DkImageLayout l;
    dkImageLayoutInitialize(&l, &lm);
    Zone z = Allouer(3, dkImageLayoutGetSize(&l), DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (!z.bloc) return;
    zones_cibles.push_back(z);
    dkImageInitialize(&c.image, &l, z.bloc, 0);
    c.depart = ~0u;
    // aucune profondeur ne passe d'une image à l'autre dans ces scènes : effacée ou copiée avant d'être lue
    if (!c.i.taille || c.profondeur || sans_depart) return;
    const u8* s = d + sizeof c.i;
    depart_pris = (depart_pris + 255) & ~255u;
    if (depart_pris + c.i.taille > z_depart.taille) { Dire("surface %u : plus de place pour son contenu de départ", id); return; }
    c.depart = depart_pris;
    memcpy(z_depart.cpu + depart_pris, s, c.i.taille);
    depart_pris += c.i.taille;
}

static u32 code_pris;
static bool ChargerShader(DkShader* s, const u8* dksh, u32 n, bool tot) {
    const u32 at = (code_pris + 255) & ~255u;
    if (at + n + DK_SHADER_CODE_UNUSABLE_SIZE > z_code.taille) return false;
    memcpy(z_code.cpu + at, dksh, n);
    u32 po;
    memcpy(&po, dksh + 16, 4);
    if (tot) z_code.cpu[at + po + 25] = 1; // DkshProgramHeader::frag.early_fragment_tests
    u32 b;
    memcpy(&b, dksh + po + 20, 4);
    plus_grand_brouillon = std::max(plus_grand_brouillon, b);
    code_pris = at + n;
    DkShaderMaker m;
    dkShaderMakerDefaults(&m, z_code.bloc, at);
    dkShaderInitialize(s, &m);
    return dkShaderIsValid(s);
}

static void PreparerEtage(u32 id, std::vector<u8>&& d) {
    gardes.push_back(std::move(d));
    const u8* p = gardes.back().data();
    Etage& e = etages[id];
    memcpy(&e.i, p, sizeof e.i);
    p += sizeof e.i;
    e.prog = (const u32*)p; p += e.i.nprog * 4;
    e.tampons = (const Tampon*)p; p += e.i.ntampons * sizeof(Tampon);
    e.images = (const Image_*)p; p += e.i.nimages * sizeof(Image_);
    e.samplers = (const Sampler_*)p; p += e.i.nsamplers * sizeof(Sampler_);
    e.attributs = (const Attribut*)p; p += e.i.nattributs * sizeof(Attribut);
    e.unites = (const Unite*)p; p += e.i.nunites * sizeof(Unite);
    e.stockage = (const int16_t*)p; p += (e.i.nstockage + (e.i.nstockage & 1)) * 2;
    if (!e.i.dksh) return;
    e.pret = ChargerShader(&e.shader, p, e.i.dksh, false);
    u32 po;
    memcpy(&po, p + 16, 4);
    if (e.pret && e.i.stade == 1 && !p[po + 25]) e.a_tot = ChargerShader(&e.tot, p, e.i.dksh, true);
}

static DkImageView VueImage(const Vue& v) {
    DkImageView o;
    dkImageViewDefaults(&o, v.cible ? &cibles[v.index].image : &textures[v.index].image);
    o.type = v.type == 1 ? DkImageType_3D : v.type == 2 ? DkImageType_Cubemap : v.type == 3 ? DkImageType_2DArray : DkImageType_2D;
    o.format = (DkImageFormat)v.format;
    if (!v.stockage) for (int i = 0; i < 4; i++) o.swizzle[i] = voies[v.swizzle[i] & 7];
    o.dsSource = v.mode ? DkDsSource_Stencil : DkDsSource_Depth;
    if (v.type == 0 || v.type == 3) { o.layerOffset = v.couche; o.layerCount = v.type == 3 ? std::max<u16>(1, v.ncouches) : 1; }
    if (!v.cible) { o.mipLevelOffset = v.niveau; o.mipLevelCount = v.stockage ? 1 : v.nniveaux; }
    return o;
}

static u8* tampon_fichier;
static bool LireBloc(FILE* f, Bloc* b, std::vector<u8>* d, u8* vers) {
    if (fread(b, sizeof *b, 1, f) != 1) return false;
    u8* o = vers;
    if (!o) { d->resize(b->brut); o = d->data(); }
    if (b->brut == b->fichier) return fread(o, 1, b->brut, f) == b->brut;
    std::vector<u8> z(b->fichier);
    if (fread(z.data(), 1, z.size(), f) != z.size()) return false;
    uLongf n = b->brut;
    return uncompress(o, &n, z.data(), z.size()) == Z_OK && n == b->brut;
}

static void Progression(float f);
static bool Charger(const char* chemin) {
    FILE* f = fopen(chemin, "rb");
    if (!f) { Dire("fichier absent : %s", chemin); return false; }
    tampon_fichier = (u8*)malloc(1 << 20);
    setvbuf(f, (char*)tampon_fichier, _IOFBF, 1 << 20);
    Bloc b;
    fseek(f, 0, SEEK_END);
    const long taille = ftell(f);
    fseek(f, 0, SEEK_SET);
    while (true) {
        const long ici = ftell(f);
        if (fread(&b, sizeof b, 1, f) != 1) break;
        fseek(f, ici, SEEK_SET);
        u8* vers = nullptr;
        if (b.type == B_MEMOIRE) vers = z_jeu.cpu + ((u64)b.id << 22);
        if (vers && (u64)b.id * (4 << 20) + b.brut > z_jeu.taille) { Dire("bloc de mémoire hors limites"); fclose(f); return false; }
        std::vector<u8> neuf;
        if (!LireBloc(f, &b, &neuf, vers)) { Dire("bloc illisible, type %u numéro %u", b.type, b.id); fclose(f); return false; }
        const auto copier = [&](auto& v) { v.resize(neuf.size() / sizeof(v[0])); memcpy(v.data(), neuf.data(), v.size() * sizeof(v[0])); };
        switch (b.type) {
        case B_ENTETE: {
            memcpy(&tete, neuf.data(), sizeof tete);
            if (tete.magie != TLR_MAGIE || tete.version != 1) { Dire("fichier d'une autre version"); fclose(f); return false; }
            Dire("scène %s : %u passes, %u étages, %u textures, %u surfaces, %u vues", tete.scene, tete.npasses, tete.netages, tete.ntextures, tete.ncibles, tete.nvues);
            etages.resize(tete.netages); cibles.resize(tete.ncibles); textures.resize(tete.ntextures);
            gardes.reserve(tete.netages);
            z_jeu = Allouer(0, tete.memoire + (1 << 20), DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached);
            z_code = Allouer(4, 8 << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
            z_depart = Allouer(1, 160 << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
            z_envoi = Allouer(7, 48 << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
            if (!z_jeu.bloc || !z_code.bloc || !z_depart.bloc || !z_envoi.bloc) { fclose(f); return false; }
            break;
        }
        case B_TABLE: memcpy(table, neuf.data(), std::min(sizeof table, neuf.size())); break;
        case B_RESTAURE: copier(restaure); break;
        case B_REGISTRES: copier(regs_depart); break;
        case B_PM4: copier(pm4); break;
        case B_PASSES: copier(passes); break;
        case B_SAMPLERS: copier(samplers); break;
        case B_VUES: copier(vues); break;
        case B_ETAGE: snprintf(ou_en_est, sizeof ou_en_est, "étage %u", b.id); PreparerEtage(b.id, std::move(neuf)); break;
        case B_CIBLE: snprintf(ou_en_est, sizeof ou_en_est, "surface %u", b.id); PreparerCible(b.id, neuf.data(), neuf.size()); break;
        case B_TEXTURE: snprintf(ou_en_est, sizeof ou_en_est, "texture %u", b.id); PreparerTexture(b.id, neuf.data(), neuf.size()); break;
        default: break;
        }
        static u32 vus;
        if (++vus % 40 == 0 && taille) Progression((float)ftell(f) / taille);
        if (file_perdue) { Dire("la file du GPU est en erreur au chargement (%s)", ou_en_est); fclose(f); return false; }
    }
    fclose(f);
    free(tampon_fichier);
    return !passes.empty();
}

static void Descripteurs() {
    DkImageDescriptor* di = (DkImageDescriptor*)z_desc.cpu;
    // vue 0 : texture blanche de remplacement
    static DkImage blanche;
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = lm.dimensions[1] = 4;
    DkImageLayout l;
    dkImageLayoutInitialize(&l, &lm);
    DkMemBlock m;
    u32 o;
    Loger(reserves_textures, 2, dkImageLayoutGetSize(&l), dkImageLayoutGetAlignment(&l), &m, &o);
    dkImageInitialize(&blanche, &l, m, o);
    u8 gris[64];
    memset(gris, 0x80, 64);
    EnvoyerImage(&blanche, gris, 64, {{0, 0, 0, 4, 4, 1}}, {0}, {0}, DkImageType_2D);
    DkImageView vb;
    dkImageViewDefaults(&vb, &blanche);
    dkImageDescriptorInitialize(&di[0], &vb, false, false);
    for (size_t i = 0; i < vues.size(); i++) {
        const Vue& v = vues[i];
        const DkImageView iv = VueImage(v);
        dkImageDescriptorInitialize(&di[i + 1], &iv, v.stockage, false);
        u32 h = Melange(v.t, 8, v.type | v.stockage << 4);
        while (hach_vues[h & 4095]) h++;
        hach_vues[h & 4095] = i + 1;
    }
    DkSamplerDescriptor* ds = (DkSamplerDescriptor*)(z_desc.cpu + 0x40000);
    DkSampler s;
    dkSamplerDefaults(&s);
    s.minFilter = s.magFilter = DkFilter_Linear;
    dkSamplerDescriptorInitialize(&ds[0], &s);
    for (size_t i = 0; i < samplers.size(); i++) {
        const SamplerInfo& a = samplers[i];
        dkSamplerDefaults(&s);
        s.minFilter = (DkFilter)a.min; s.magFilter = (DkFilter)a.mag; s.mipFilter = (DkMipFilter)a.mip;
        s.wrapMode[0] = (DkWrapMode)a.u; s.wrapMode[1] = (DkWrapMode)a.v; s.wrapMode[2] = (DkWrapMode)a.w;
        s.lodClampMin = a.lod_min; s.lodClampMax = a.lod_max; s.lodBias = a.biais;
        s.maxAnisotropy = emulateur ? 1.f : std::max(1.f, a.aniso);
        s.compareEnable = a.compare; s.compareOp = (DkCompareOp)a.fonction;
        for (int k = 0; k < 4; k++) s.borderColor[k].value_f = a.bord == 2 || (a.bord == 1 && k == 3) ? 1.f : 0.f;
        dkSamplerDescriptorInitialize(&ds[i + 1], &s);
        u32 h = Melange(a.s, 4, a.compare);
        while (hach_samplers[h & 255]) h++;
        hach_samplers[h & 255] = i + 1;
    }
    for (size_t i = 0; i < cibles.size(); i++) {
        const u32 k = (u32)(cibles[i].i.adresse >> 8);
        u32 h = Melange(&k, 1, 7);
        while (hach_cibles[h & 511]) h++;
        hach_cibles[h & 511] = i + 1;
    }
}

// ---------------------------------------------------------------- lecture des paquets et enregistrement
static u32 R[0x10000], C[16][0x100];
static float F(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static u32 anneau_pris;
static bool sans_biais = true; // égalité de profondeur stricte ; Y : inférieur ou égal avec un biais, qui dessine aussi les trous des feuillages
static u64 t_plat, t_liaisons, t_etat;   // détail, mesuré à part
static bool detail;
static u32 n_dessins, n_calculs, n_barrieres, n_etats, n_mots_plats, verifs_ko;

struct Tranche { u8* cpu; DkGpuAddr gpu; };
static inline Tranche Prendre(u32 n) {
    n = (n + 255) & ~255u;
    if (anneau_pris + n > z_anneau.taille) { NonGere("tampon par image plein"); anneau_pris = 0; }
    Tranche t{z_anneau.cpu + anneau_pris, z_anneau.gpu + anneau_pris};
    anneau_pris += n;
    return t;
}

struct Repere { u64 compteur, temps; };
static void Horodater(DkCmdBuf c, u32 i) { dkCmdBufReportCounter(c, DkCounter_Timestamp, z_reperes.gpu + i * sizeof(Repere)); }

static bool verifier; // compare les données aplaties à celles de la capture, une fois

static void Lier(const Etage& e, const u32* ud, DkStage st, u32* empreinte) {
    alignas(16) u32 plat[2048];
    const u64 a = detail ? armGetSystemTick() : 0;
    memcpy(plat, ud, 64);
    if (e.i.nprog) srt_executer(e.prog, e.i.nprog, ud, plat, Lire);
    n_mots_plats += e.i.plat;
    if (verifier) {
        u64 h = 0xcbf29ce484222325ull;
        for (u32 i = 0; i < e.i.plat * 4; i++) h = (h ^ ((const u8*)plat)[i]) * 0x100000001b3ull;
        *empreinte = *empreinte * 31 + (u32)h;
    }
    const u64 b = detail ? armGetSystemTick() : 0;
    // un seul bloc : constantes de l'étage, données aplaties, décalages, plans de coupe
    struct { float o[4]; u32 dec[12]; u32 taille[56]; float point; u32 objet, vide[2]; } pousse;
    alignas(16) u32 bases[56];
    const u32 np = (e.i.plat * 4 + 255) & ~255u;
    const Tranche t = Prendre(512 + np + (e.i.decales ? 256 : 0) + (e.i.plans ? 256 : 0));
    const u32 vte = R[0xA206];
    pousse.o[0] = vte & 2 ? F(R[0xA110]) : 0; pousse.o[1] = vte & 8 ? F(R[0xA112]) : 0;
    pousse.o[2] = vte & 1 ? F(R[0xA10F]) : 1; pousse.o[3] = vte & 4 ? F(R[0xA111]) : 1;
    pousse.point = 1; pousse.objet = 0;
    memset(pousse.dec, 0, sizeof pousse.dec);
    DkBufExtents sb[16];
    u32 ns = 0;
    for (u32 i = 0; i < e.i.ntampons; i++) {
        const Tampon& q = e.tampons[i];
        u32 v[4];
        DkBufExtents x{z_jeu.gpu, 256};
        bases[i] = 0;
        if (q.type == 0) {
            pousse.taille[q.unite] = 0;
            if (lecture(&q.v, plat, v)) {
                u64 ad = v[0] | (u64)(v[1] & 0xFF) << 32;
                u32 pas = v[1] >> 16 & 0x3FFF, nr = v[2];
                if (q.v.post == 1) pas |= q.masque_dw1 >> 16 & 0x3FFF;
                else if (q.v.post == 2) ad += (u64)e.i.code << 8, pas |= q.masque_dw1 >> 16 & 0x3FFF;
                else if (q.v.post == 3) pas = 0, nr <<= q.decalage_dw2;
                u32 n = pas ? pas * nr : nr;
                if (n >= 0x80000000u) n = 64 << 20;
                const u32 pl = n && ad ? Place(ad) : 0;
                if (pl) {
                    pousse.taille[q.unite] = n;
                    if (i < 15) { bases[i] = (pl & 15) >> 2; x.addr = z_jeu.gpu + (pl & ~15u); x.size = (n + (pl & 15) + 15) & ~15u; }
                    else bases[i] = pl >> 2;
                    if (bases[i] && !(e.i.decales >> std::min(i, 31u) & 1) && i < 15) NonGere("base de tampon non alignée sans décalage prévu");
                } else if (ad && n) NonGere("tampon hors de la mémoire capturée");
            }
        } else if (q.type == 2) x = {z_table.gpu, sizeof table};
        else if (q.type == 3) x = {z_jeu.gpu, z_jeu.taille};
        else if (q.type == 4) x = {z_gds.gpu, 0x10000}, pousse.taille[q.unite] = 0x10000;
        else if (q.type == 5) NonGere("mémoire partagée dans un tampon");
        if (i < 16) sb[ns++] = x;
    }
    if (e.i.decales >> 31) { while (ns < 16) sb[ns++] = {z_jeu.gpu, 256}; sb[15] = {z_jeu.gpu, z_jeu.taille}; }
    memcpy(t.cpu, &pousse, sizeof pousse);
    memcpy(t.cpu + 512, plat, e.i.plat * 4);
    DkBufExtents ub[4] = {{t.gpu, 512}, {t.gpu + 512, np}, {t.gpu, 256}, {t.gpu, 256}};
    u32 nu = 2, at = 512 + np;
    if (e.i.decales) { memcpy(t.cpu + at, bases, sizeof bases); ub[3] = {t.gpu + at, 256}; at += 256; nu = 4; }
    if (e.i.plans) { memcpy(t.cpu + at, &R[0xA16F], 96); ub[2] = {t.gpu + at, 256}; nu = std::max(nu, 3u); }
    dkCmdBufBindUniformBuffers(cmd, st, 0, ub, nu);
    if (ns) dkCmdBufBindStorageBuffers(cmd, st, 0, sb, ns);
    DkResHandle h[32];
    for (u32 i = 0; i < e.i.nunites; i++) {
        const Unite& q = e.unites[i];
        u32 ti[8] = {}, sa[4] = {};
        int iv = -1, is = -1;
        if (lecture(&e.images[q.image].v, plat, ti)) {
            iv = ChercherVue(ti, q.type, 0);
            if (iv < 0 && (ti[0] || ti[1])) NonGere("T# inconnu, étage %08x image %d", e.i.hash, q.image);
        }
        if (q.sampler >= 0) {
            const Sampler_& sm = e.samplers[q.sampler];
            lecture(&sm.v, plat, sa);
            // le sampler de comparaison se reconnaît à l'essai : une seule des deux entrées existe pour un étage
            is = ChercherSampler(sa, 0);
            if (is < 0) is = ChercherSampler(sa, 1);
            else if (const int c2 = ChercherSampler(sa, 1); c2 >= 0 && iv >= 0 && EstProfondeur(vues[iv].format)) is = c2;
            if (is < 0) NonGere("S# inconnu, étage %08x", e.i.hash);
        }
        h[i] = dkMakeTextureHandle(iv + 1, is + 1);
    }
    if (e.i.nunites) dkCmdBufBindTextures(cmd, st, 0, h, e.i.nunites);
    for (u32 i = 0; i < e.i.nstockage; i++) {
        u32 ti[8] = {};
        lecture(&e.images[e.stockage[i]].v, plat, ti);
        const int iv = ChercherVue(ti, 0, 1);
        if (iv < 0) NonGere("image de stockage inconnue, étage %08x", e.i.hash);
        h[i] = dkMakeImageHandle(iv + 1);
    }
    if (e.i.nstockage) dkCmdBufBindImages(cmd, st, 0, h, e.i.nstockage);
    if (detail) { const u64 c = armGetSystemTick(); t_plat += b - a; t_liaisons += c - b; }
}

static DkBlendFactor Facteur(u32 f) {
    static const u8 t[21] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 0, 0, 33, 34, 16, 17, 18, 19, 35, 36};
    if (f < 21 && t[f]) return (DkBlendFactor)t[f];
    NonGere("facteur de mélange %u", f);
    return DkBlendFactor_One;
}
static DkBlendOp Operation(u32 f) { static const DkBlendOp t[5] = {DkBlendOp_Add, DkBlendOp_Sub, DkBlendOp_Min, DkBlendOp_Max, DkBlendOp_RevSub}; return t[f < 5 ? f : 0]; }
static DkStencilOp OpStencil(u32 f) {
    static const DkStencilOp t[10] = {DkStencilOp_Keep, DkStencilOp_Zero, DkStencilOp_Replace, DkStencilOp_Replace, DkStencilOp_Replace, DkStencilOp_Incr, DkStencilOp_Decr, DkStencilOp_Invert, DkStencilOp_IncrWrap, DkStencilOp_DecrWrap};
    if (f < 10) return t[f];
    NonGere("opération de stencil %u", f);
    return DkStencilOp_Keep;
}

// Ce qui est lié ; ~0 : à refaire
static struct { u32 cle_cible[8], melange[8], prof[8], raster[6], vue[16]; int vs, ps; bool tot; } lie;
static void Oublier() { memset(&lie, 0xFF, sizeof lie); }
template <int N> static bool Change(u32 (&a)[N], const u32 (&b)[N]) { if (!memcmp(a, b, sizeof b)) return false; memcpy(a, b, sizeof b); n_etats++; return true; }

static bool Etat(const Passe& p, bool* egal, bool* peut_tot) {
    const u32 mode = R[0xA202] >> 4 & 7, dc = R[0xA200], zi = R[0xA010];
    const u32 masque = mode ? R[0xA08E] : 0;
    int ic[2] = {-1, -1}, iz = -1;
    u32 nc = 0;
    for (u32 i = 0; i < 8; i++) {
        if (!(masque >> 4 * i & 15) || !R[0xA318 + 15 * i] || !(R[0xA31C + 15 * i] >> 2 & 31)) continue;
        if (i > 1) { NonGere("cible de couleur %u", i); continue; }
        ic[i] = ChercherCible((u64)R[0xA318 + 15 * i] << 8);
        if (ic[i] < 0) { NonGere("cible de couleur inconnue 0x%x00", R[0xA318 + 15 * i]); return false; }
        nc = i + 1;
    }
    const bool dt = (dc >> 1 & 1) && (zi & 3), stt = (dc & 1) && (R[0xA011] & 1);
    if (dt || stt) {
        iz = ChercherCible((u64)R[0xA012] << 8);
        if (iz < 0) { NonGere("cible de profondeur inconnue 0x%x00", R[0xA012]); return false; }
    }
    if (nc == 2 && ic[0] < 0) { NonGere("trou dans les cibles de couleur"); return false; }
    const u32 couche = R[0xA002] & 0x7FF;
    if (!nc && iz < 0) { NonGere("dessin sans aucune cible"); return false; }
    const Cible& ref = cibles[nc ? ic[0] : iz];
    const u32 kc[8] = {(u32)ic[0], (u32)ic[1], (u32)iz, couche, 0, 0, 0, 0};
    const bool nouvelle = Change(lie.cle_cible, kc);
    if (nouvelle) {
        DkImageView v[3];
        const DkImageView* pv[2] = {&v[0], &v[1]};
        for (u32 i = 0; i < nc; i++) dkImageViewDefaults(&v[i], &cibles[ic[i]].image);
        if (iz >= 0) {
            dkImageViewDefaults(&v[2], &cibles[iz].image);
            if (cibles[iz].i.couches > 1) v[2].layerOffset = couche, v[2].layerCount = 1;
        }
        dkCmdBufBindRenderTargets(cmd, pv, nc, iz >= 0 ? &v[2] : nullptr);
    }
    if (p.drapeaux & (F_EFFACE_COUL | F_EFFACE_PROF | F_EFFACE_STENCIL)) {
        const DkScissor tout{0, 0, ref.i.largeur, ref.i.hauteur};
        dkCmdBufSetScissors(cmd, 0, &tout, 1);
        lie.vue[0] = ~0u;
        DkColorWriteState cw;
        dkColorWriteStateDefaults(&cw);
        dkCmdBufBindColorWriteState(cmd, &cw);
        lie.melange[0] = ~0u;
        if (p.drapeaux & F_EFFACE_COUL) dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, p.couleur);
        if (p.drapeaux & (F_EFFACE_PROF | F_EFFACE_STENCIL)) dkCmdBufClearDepthStencil(cmd, p.drapeaux & F_EFFACE_PROF, p.profondeur, p.drapeaux & F_EFFACE_STENCIL ? 0xFF : 0, R[0xA00A] & 0xFF);
    }
    const u32 km[8] = {masque, R[0xA1E0], R[0xA1E1], R[0xA105], R[0xA106], R[0xA107], R[0xA108], nc | R[0xA08F] << 8};
    if (Change(lie.melange, km)) {
        DkColorState cs;
        dkColorStateDefaults(&cs);
        DkBlendState bs[2];
        for (u32 i = 0; i < 2; i++) {
            const u32 b = R[0xA1E0 + i];
            dkBlendStateDefaults(&bs[i]);
            if (i >= nc || !(b >> 30 & 1)) continue;
            dkColorStateSetBlendEnable(&cs, i, true);
            const bool sep = b >> 29 & 1;
            const u32 as = sep ? b >> 16 & 31 : b & 31, ad = sep ? b >> 24 & 31 : b >> 8 & 31, af = sep ? b >> 21 & 7 : b >> 5 & 7;
            dkBlendStateSetFactors(&bs[i], Facteur(b & 31), Facteur(b >> 8 & 31), Facteur(as), Facteur(ad));
            dkBlendStateSetOps(&bs[i], Operation(b >> 5 & 7), Operation(af));
        }
        const DkColorWriteState cw{masque};
        dkCmdBufBindColorState(cmd, &cs);
        dkCmdBufBindColorWriteState(cmd, &cw);
        dkCmdBufBindBlendStates(cmd, 0, bs, 2);
        dkCmdBufSetBlendConst(cmd, F(R[0xA105]), F(R[0xA106]), F(R[0xA107]), F(R[0xA108]));
    }
    // profondeur : une égalité sans écriture suit une passe de profondeur faite par un autre vertex shader
    const bool ecrit = dt && (dc >> 2 & 1) && !(R[0xA000] & 1);
    *egal = dt && (dc >> 4 & 7) == 2 && !ecrit && !sans_biais;
    *peut_tot = !ecrit && !stt;
    const u32 kp[8] = {dc, R[0xA000] & 3, R[0xA10B], R[0xA10C], R[0xA10D], (u32)dt | stt << 1 | *egal << 2, 0, 0};
    if (Change(lie.prof, kp)) {
        DkDepthStencilState ds;
        dkDepthStencilStateDefaults(&ds);
        ds.depthTestEnable = dt;
        ds.depthWriteEnable = ecrit;
        ds.depthCompareOp = dt ? (DkCompareOp)(1 + (*egal ? 3 : dc >> 4 & 7)) : DkCompareOp_Always;
        ds.stencilTestEnable = stt;
        if (stt) {
            const u32 sc = R[0xA10B], a = R[0xA10C], b = dc >> 7 & 1 ? R[0xA10D] : a;
            const u32 d2 = dc >> 7 & 1 ? sc >> 12 : sc, fb = dc >> 7 & 1 ? dc >> 20 & 7 : dc >> 8 & 7;
            ds.stencilFrontFailOp = OpStencil(sc & 15); ds.stencilFrontPassOp = OpStencil(sc >> 4 & 15); ds.stencilFrontDepthFailOp = OpStencil(sc >> 8 & 15);
            ds.stencilFrontCompareOp = (DkCompareOp)(1 + (dc >> 8 & 7));
            ds.stencilBackFailOp = OpStencil(d2 & 15); ds.stencilBackPassOp = OpStencil(d2 >> 4 & 15); ds.stencilBackDepthFailOp = OpStencil(d2 >> 8 & 15);
            ds.stencilBackCompareOp = (DkCompareOp)(1 + fb);
            const auto ref4 = [&](u32 ops, u32 r) { return (ops & 15) == 4 || (ops >> 4 & 15) == 4 || (ops >> 8 & 15) == 4 ? r >> 24 : r & 255; };
            const u8 ecr = R[0xA000] & 2 ? 0 : 255;
            dkCmdBufSetStencil(cmd, DkFace_Front, (a >> 16) & ecr, ref4(sc, a), a >> 8);
            dkCmdBufSetStencil(cmd, DkFace_Back, (b >> 16) & ecr, ref4(d2, b), b >> 8);
        }
        dkCmdBufBindDepthStencilState(cmd, &ds);
    }
    const u32 clip = R[0xA204], pc = R[0xA205], vte = R[0xA206];
    const bool hors = clip >> 16 & 1;
    const float xs = vte & 1 ? F(R[0xA10F]) : 1, xo = vte & 2 ? F(R[0xA110]) : 0, ys = vte & 4 ? F(R[0xA111]) : 1, yo = vte & 8 ? F(R[0xA112]) : 0;
    const float zs = vte & 16 ? F(R[0xA113]) : 1, zo = vte & 32 ? F(R[0xA114]) : 0;
    const bool renverse = hors || ys > 0;
    const u32 kr[6] = {clip, pc, renverse, *egal, R[0xC242], 0};
    if (Change(lie.raster, kr)) {
        DkRasterizerState rs;
        dkRasterizerStateDefaults(&rs);
        rs.cullMode = (DkFace)(pc & 3);
        const bool horaire = (pc >> 2 & 1) != renverse;
        rs.frontFace = horaire ? DkFrontFace_CW : DkFrontFace_CCW;
        rs.depthClampEnable = clip >> 26 & 1;
        rs.depthBiasEnableMask = *egal ? 7 : 0;
        dkCmdBufBindRasterizerState(cmd, &rs);
        if (*egal) dkCmdBufSetDepthBias(cmd, -16.f, 0.f, -0.004f);
        if (!(clip >> 19 & 1)) NonGere("espace de découpe -w..w");
        if (pc >> 11 & 7) NonGere("décalage de polygone");
    }
    const u32 kv[16] = {R[0xA10F], R[0xA110], R[0xA111], R[0xA112], R[0xA113], R[0xA114], R[0xA00C], R[0xA00D], R[0xA080], R[0xA081], R[0xA082], R[0xA090], R[0xA091], R[0xA094], R[0xA095], (u32)hors | ref.i.largeur << 1 | ref.i.hauteur << 16};
    if (Change(lie.vue, kv)) {
        DkViewport vp{0, 0, 16384, 16384, zo, zo + zs};
        if (!hors) vp = {xo - fabsf(xs), yo - fabsf(ys), 2 * fabsf(xs), 2 * fabsf(ys), zo, zo + zs};
        const DkViewportSwizzle sw{DkSwizzle_PositiveX, renverse ? DkSwizzle_NegativeY : DkSwizzle_PositiveY, DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
        dkCmdBufSetViewports(cmd, 0, &vp, 1);
        dkCmdBufSetViewportSwizzles(cmd, 0, &sw, 1);
        int x0 = 0, y0 = 0, x1 = ref.i.largeur, y1 = ref.i.hauteur;
        const auto couper = [&](u32 tl, u32 br) {
            const int a = tl & 0x7FFF, b = tl >> 16 & 0x7FFF, c = br & 0x7FFF, d = br >> 16 & 0x7FFF;
            if (!c && !d) return;
            x0 = std::max(x0, a); y0 = std::max(y0, b); x1 = std::min(x1, c); y1 = std::min(y1, d);
        };
        couper(R[0xA00C], R[0xA00D]); couper(R[0xA081], R[0xA082]); couper(R[0xA090], R[0xA091]);
        if (R[0xA292] >> 1 & 1) couper(R[0xA094], R[0xA095]);
        if (R[0xA080] && !(R[0xA081] >> 31)) NonGere("décalage de fenêtre");
        const DkScissor s{(u32)x0, (u32)y0, (u32)std::max(0, x1 - x0), (u32)std::max(0, y1 - y0)};
        dkCmdBufSetScissors(cmd, 0, &s, 1);
    }
    return true;
}

static bool Attributs(const Etage& e, const u32* ud) {
    DkVtxAttribState at[16];
    DkVtxBufferState bs[16];
    DkBufExtents bx[16];
    u32 n = 0;
    for (u32 i = 0; i < e.i.nattributs; i++) {
        const Attribut& a = e.attributs[i];
        while (n < a.lieu && n < 16) { memset(&at[n], 0, sizeof at[n]); at[n].isFixed = 1; at[n].size = DkVtxAttribSize_4x32; at[n].type = DkVtxAttribType_Float; bs[n] = {0, 0}; bx[n] = {z_jeu.gpu, 256}; n++; }
        const u32* v = Lire((ud[a.sgpr] | (u64)ud[a.sgpr + 1] << 32) + a.mot * 4, 16);
        if (!v || n >= 16) { NonGere("attribut de sommet illisible"); return false; }
        const u32 df = v[3] >> 15 & 15, nf = v[3] >> 12 & 7, pas = v[1] >> 16 & 0x3FFF;
        static const u8 tailles[16] = {0, 0x1d, 0x1b, 0x18, 0x12, 0x0f, 0x31, 0, 0, 0x30, 0x0a, 0x04, 0x03, 0x02, 0x01, 0};
        static const u8 types[8] = {2, 1, 5, 6, 4, 3, 1, 7};
        if (!tailles[df]) { NonGere("format de sommet %u", df); return false; }
        memset(&at[n], 0, sizeof at[n]);
        at[n].bufferId = n;
        at[n].offset = a.decalage;
        at[n].size = (DkVtxAttribSize)tailles[df];
        at[n].type = (DkVtxAttribType)types[nf];
        bs[n] = {pas, a.diviseur};
        const u32 nr = pas ? pas * v[2] : v[2];
        bx[n] = {z_jeu.gpu + Place(v[0] | (u64)(v[1] & 0xFF) << 32), nr};
        n++;
    }
    dkCmdBufBindVtxAttribState(cmd, at, n);
    dkCmdBufBindVtxBufferState(cmd, bs, n);
    dkCmdBufBindVtxBuffers(cmd, 0, bx, n);
    return true;
}

static void Barriere() {
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    n_barrieres++;
}

static u64 base_index;
static u32 type_index, instances = 1;
static void Dessiner(const Passe& p, u32 op, const u32* w) {
    const Etage& vs = etages[p.vs];
    const Etage* ps = p.ps >= 0 ? &etages[p.ps] : nullptr;
    const u64 a = detail ? armGetSystemTick() : 0;
    bool egal, peut_tot;
    if (!Etat(p, &egal, &peut_tot)) return;
    const bool tot = ps && ps->a_tot && peut_tot;
    if (lie.vs != p.vs || lie.ps != p.ps || lie.tot != tot) {
        const DkShader* s[2] = {&vs.shader, ps ? (tot ? &ps->tot : &ps->shader) : nullptr};
        dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, s, ps ? 2 : 1);
        lie.vs = p.vs; lie.ps = p.ps; lie.tot = tot;
        if (!vs.i.nattributs) dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
    }
    if (detail) t_etat += armGetSystemTick() - a;
    u32 h = 0;
    Lier(vs, &R[0x2C4C], DkStage_Vertex, &h);
    if (ps) Lier(*ps, &R[0x2C0C], DkStage_Fragment, &h);
    if (verifier && h != p.mots_verif) verifs_ko++;
    if (vs.i.nattributs && !Attributs(vs, &R[0x2C4C])) return;
    const DkPrimitive prim = R[0xC242] == 19 ? DkPrimitive_Quads : R[0xC242] == 4 ? DkPrimitive_Triangles : R[0xC242] == 6 ? DkPrimitive_TriangleStrip : DkPrimitive_Triangles;
    if (R[0xC242] != 19 && R[0xC242] != 4 && R[0xC242] != 6) NonGere("primitive %u", R[0xC242]);
    if (op == 0x35) {
        const u32 t = type_index & 1 ? 4 : 2, pl = Place(base_index + (u64)w[2] * t);
        if (!pl) { NonGere("index hors de la mémoire capturée"); return; }
        dkCmdBufBindIdxBuffer(cmd, t == 4 ? DkIdxFormat_Uint32 : DkIdxFormat_Uint16, z_jeu.gpu + pl);
        dkCmdBufDrawIndexed(cmd, prim, w[3], instances, 0, R[0xA102], 0);
    } else if (op == 0x2D) dkCmdBufDraw(cmd, prim, w[1], instances, 0, 0);
    else { NonGere("paquet de dessin 0x%02x", op); return; }
    n_dessins++;
}

static void Calculer(const Passe& p, const u32* cs, const u32* w) {
    const Etage& e = etages[p.vs];
    if (lie.vs != -2 - p.vs) {
        const DkShader* s = &e.shader;
        dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &s, 1);
        // les étages graphiques restent liés à part
    }
    u32 h = 0;
    Lier(e, cs + 0x40, DkStage_Compute, &h);
    if (verifier && h != p.mots_verif) verifs_ko++;
    dkCmdBufDispatchCompute(cmd, w[1], w[2], w[3]);
    n_calculs++;
}

static bool mauvais[512];      // groupes qui ont mis le GPU en erreur
static void CommencerCommandes() {
    dkCmdBufClear(cmd);
    dkCmdBufAddMemory(cmd, z_cmd.bloc, 0, z_cmd.taille);
    dkCmdBufBindImageDescriptorSet(cmd, z_desc.gpu, 0x2000);
    dkCmdBufBindSamplerDescriptorSet(cmd, z_desc.gpu + 0x40000, 0x400);
}
static void EtatInitial() {
    DkMultisampleState ms;
    dkMultisampleStateDefaults(&ms);
    dkCmdBufBindMultisampleState(cmd, &ms);
    dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image | DkInvalidateFlags_Shader | DkInvalidateFlags_L2Cache);
    Oublier();
}

// apres_groupe(numéro) est appelé quand un groupe vient d'être enregistré
template <class A>
static void Enregistrer(A&& apres_groupe) {
    memcpy(R, regs_depart.data(), sizeof R);
    memcpy(C, regs_depart.data() + 0x10000, sizeof C);
    anneau_pris = 0;
    n_dessins = n_calculs = n_barrieres = n_etats = n_mots_plats = 0;
    int suivante = -1;
    u32 groupe = ~0u;
    const u32 *w = pm4.data(), *fin = w + pm4.size();
    while (w < fin) {
        if (*w >> 28 == 15) { suivante = *w & 0xFFFFFF; w++; continue; }
        const u32 anneau = *w >> 24, n = *w & 0xFFFFFF;
        const u32* q = ++w;
        w += n;
        const u32 op = q[0] >> 8 & 255;
        u32 base = 0;
        switch (op) {
        case 0x68: base = 0x2000; break;
        case 0x69: base = 0xA000; break;
        case 0x76: base = 0x2C00; break;
        case 0x79: base = 0xC000; break;
        case 0x26: base_index = (q[1] & ~1u) | (u64)(q[2] & 0xFFFF) << 32; continue;
        case 0x2A: type_index = q[1] & 3; continue;
        case 0x2F: instances = q[1]; continue;
        case 0x15: case 0x16: case 0x24: case 0x25: case 0x27: case 0x2C: case 0x2D: case 0x35: case 0x38: {
            if (suivante < 0 || (u32)suivante >= passes.size()) continue;
            const Passe& p = passes[suivante];
            passe_courante = suivante;
            suivante = -1;
            if (p.type == P_RIEN) continue;
            if (p.groupe != groupe) { if (groupe != ~0u) apres_groupe(groupe); groupe = p.groupe; }
            if (mauvais[groupe & 511]) continue;
            if (p.drapeaux & F_BARRIERE) Barriere();
            if (p.type == P_COPIE) {
                DkImageView a, b;
                dkImageViewDefaults(&a, &cibles[p.source].image);
                dkImageViewDefaults(&b, &cibles[p.dest].image);
                const DkImageRect r{0, 0, 0, cibles[p.source].i.largeur, cibles[p.source].i.hauteur, 1};
                dkCmdBufCopyImage(cmd, &a, &r, &b, &r, 0);
                continue;
            }
            if (!etages[p.vs].pret || (p.ps >= 0 && !etages[p.ps].pret)) { NonGere("étage sans programme"); continue; }
            if (p.type == P_DESSIN) Dessiner(p, op, q);
            else if (op == 0x15) Calculer(p, anneau ? C[anneau & 15] : &R[0x2E00], q);
            else NonGere("calcul indirect");
            continue;
        }
        default: continue;
        }
        base += q[1] & 0xFFFF;
        if (anneau && base >= 0x2E00 && base < 0x2F00) { if (base + n - 2 <= 0x2F00) memcpy(&C[anneau & 15][base - 0x2E00], q + 2, (n - 2) * 4); }
        else if (base + n - 2 <= 0x10000) { u32* d = &R[base]; for (u32 i = 0; i < n - 2; i++) d[i] = q[i + 2]; }
    }
    if (groupe != ~0u) apres_groupe(groupe);
}

// ---------------------------------------------------------------- remise à zéro entre deux images
static void RemettreAZero() {
    dkCmdBufClear(cmd_aux);
    dkCmdBufAddMemory(cmd_aux, z_desc.bloc, z_desc.taille - 0x40000, 0x40000);
    u32 at = 0;
    for (auto& r : restaure) { dkCmdBufCopyBuffer(cmd_aux, z_copie.gpu + at, z_jeu.gpu + r.offset, r.taille); at += r.taille; }
    for (auto& c : cibles) {
        if (c.depart == ~0u) continue;
        DkImageView v;
        dkImageViewDefaults(&v, &c.image);
        const DkCopyBuf s{z_depart.gpu + c.depart, 0, 0};
        const DkImageRect r{0, 0, 0, c.i.largeur, c.i.hauteur, c.i.couches};
        dkCmdBufCopyBufferToImage(cmd_aux, &s, &v, &r, 0);
    }
    dkCmdBufBarrier(cmd_aux, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    Envoyer(cmd_aux, true);
}

// ---------------------------------------------------------------- images sur la carte SD
constexpr u32 BGR10A2 = 0xF000; // tampon d'écran de la PS4, absent de deko3d
static float Demi(u32 h) { const u32 e = h >> 10 & 31, m = h & 1023; const float v = !e ? ldexpf(m, -24) : e == 31 ? 65504.f : ldexpf(m | 1024, (int)e - 25); return h >> 15 & 1 ? -v : v; }
static float PetitFlottant(u32 v, int bits) { const u32 e = v >> bits & 31, m = v & ((1u << bits) - 1); return !e ? ldexpf(m, -14 - bits) : ldexpf(m | 1u << bits, (int)e - 15 - bits); }
static u8 Ton(float v) { v = v > 0 ? v / (1 + v) : 0; return (u8)(v * 255 + 0.5f); }
static void Pixel(u32 f, const u8* p, u8* o) { // comme ToViewRgb8 de la capture du Mac, pour comparer
    u32 v = 0;
    memcpy(&v, p, std::min(4u, OctetsTexel(f)));
    u16 h[4];
    float r[2];
    o[0] = o[1] = o[2] = 0;
    switch (f) {
    case DkImageFormat_RGBA8_Unorm: case DkImageFormat_RGBA8_Unorm_sRGB: o[0] = p[0], o[1] = p[1], o[2] = p[2]; break;
    case DkImageFormat_RGB10A2_Unorm: o[0] = v >> 2, o[1] = v >> 12, o[2] = v >> 22; break;
    case BGR10A2: o[2] = v >> 2, o[1] = v >> 12, o[0] = v >> 22; break;
    case DkImageFormat_RGBA16_Float: memcpy(h, p, 8); for (int i = 0; i < 3; i++) o[i] = Ton(Demi(h[i])); break;
    case DkImageFormat_RG16_Float: memcpy(h, p, 4); o[0] = Ton(Demi(h[0])), o[1] = Ton(Demi(h[1])); break;
    case DkImageFormat_R16_Float: o[0] = Ton(Demi(v)); break;
    case DkImageFormat_RG11B10_Float: o[0] = Ton(PetitFlottant(v & 2047, 6)), o[1] = Ton(PetitFlottant(v >> 11 & 2047, 6)), o[2] = Ton(PetitFlottant(v >> 22, 5)); break;
    case DkImageFormat_R32_Float: case DkImageFormat_RGBA32_Float: o[0] = Ton(F(v)); break;
    case DkImageFormat_RG8_Unorm: o[0] = p[0], o[1] = p[1]; break;
    case DkImageFormat_R16_Unorm: o[0] = v >> 8; break;
    case DkImageFormat_R8_Unorm: o[0] = p[0]; break;
    case DkImageFormat_Z16: o[0] = o[1] = o[2] = v >> 8; break;
    case DkImageFormat_ZF32: case DkImageFormat_ZF32_X24S8: memcpy(r, p, 4); o[0] = o[1] = o[2] = (u8)(std::min(1.f, std::max(0.f, 1 - sqrtf(std::max(0.f, 1 - r[0])))) * 255); break;
    default: o[0] = v; break;
    }
}
static void EcrireBmp(const char* nom, const u8* d, u32 f, u32 w, u32 h, u32 reduit) {
    const u32 lw = w / reduit, lh = h / reduit, l = (lw * 3 + 3) & ~3u, bt = OctetsTexel(f);
    if (!lw || !lh) return;
    std::vector<u8> o(54 + l * lh);
    const u32 t[13] = {(u32)o.size(), 0, 54, 40, lw, lh, 1 | 24 << 16, 0, l * lh, 2835, 2835, 0, 0};
    o[0] = 'B', o[1] = 'M';
    memcpy(&o[2], t, 52);
    std::vector<u8> ligne(w * bt); // la mémoire du relevé n'est pas en cache
    for (u32 y = 0; y < lh; y++) {
        memcpy(ligne.data(), d + (u64)y * reduit * w * bt, w * bt);
        for (u32 x = 0; x < lw; x++) { u8 c[3]; Pixel(f, &ligne[x * reduit * bt], c); u8* q = &o[54 + (lh - 1 - y) * l + x * 3]; q[0] = c[2], q[1] = c[1], q[2] = c[0]; }
    }
    if (FILE* g = fopen(nom, "wb")) { fwrite(o.data(), 1, o.size(), g); fclose(g); }
}
static bool ReleverCible(int i, u32 couche) {
    Cible& c = cibles[i];
    if ((u64)c.i.largeur * c.i.hauteur * OctetsTexel(c.i.format) > z_lecture.taille) return false;
    dkCmdBufClear(cmd_aux);
    dkCmdBufAddMemory(cmd_aux, z_desc.bloc, z_desc.taille - 0x40000, 0x40000);
    dkCmdBufBarrier(cmd_aux, DkBarrier_Full, 0);
    DkImageView v;
    dkImageViewDefaults(&v, &c.image);
    if (c.i.couches > 1) v.type = DkImageType_2DArray, v.layerOffset = couche, v.layerCount = 1;
    const DkImageRect r{0, 0, 0, c.i.largeur, c.i.hauteur, 1};
    const DkCopyBuf d{z_lecture.gpu, 0, 0};
    dkCmdBufCopyImageToBuffer(cmd_aux, &v, &r, &d, 0);
    dkCmdBufBarrier(cmd_aux, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    Envoyer(cmd_aux, true);
    return !file_perdue;
}

// ---------------------------------------------------------------- écran
static DkImage ecrans[3];
static DkSwapchain chaine;
static bool OuvrirEcran() {
    DkImageLayoutMaker lm;
    dkImageLayoutMakerDefaults(&lm, dev);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_Usage2DEngine | DkImageFlags_HwCompression;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = 1280;
    lm.dimensions[1] = 720;
    DkImageLayout l;
    dkImageLayoutInitialize(&l, &lm);
    const u32 n = (dkImageLayoutGetSize(&l) + dkImageLayoutGetAlignment(&l) - 1) & ~(dkImageLayoutGetAlignment(&l) - 1);
    z_ecran = Allouer(7, n * 3, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (!z_ecran.bloc) return false;
    const DkImage* p[3];
    for (int i = 0; i < 3; i++) dkImageInitialize(&ecrans[i], &l, z_ecran.bloc, i * n), p[i] = &ecrans[i];
    DkSwapchainMaker m;
    dkSwapchainMakerDefaults(&m, dev, nwindowGetDefault(), p, 3);
    chaine = dkSwapchainCreate(&m);
    return chaine != nullptr;
}
static void Progression(float f) { // barre blanche sur fond gris pendant le chargement
    const int s = dkQueueAcquireImage(file_gpu, chaine);
    dkCmdBufClear(cmd_aux);
    dkCmdBufAddMemory(cmd_aux, z_desc.bloc, z_desc.taille - 0x40000, 0x40000);
    DkImageView v;
    dkImageViewDefaults(&v, &ecrans[s]);
    const DkImageView* p = &v;
    dkCmdBufBindRenderTargets(cmd_aux, &p, 1, nullptr);
    const float fond[4] = {0.1f, 0.1f, 0.1f, 1}, plein[4] = {0.8f, 0.8f, 0.8f, 1};
    const DkScissor tout{0, 0, 1280, 720}, barre{140, 350, std::max(1u, (u32)(1000 * std::min(1.f, f))), 20};
    dkCmdBufSetScissors(cmd_aux, 0, &tout, 1);
    dkCmdBufClearColor(cmd_aux, 0, 15, fond);
    dkCmdBufSetScissors(cmd_aux, 0, &barre, 1);
    dkCmdBufClearColor(cmd_aux, 0, 15, plein);
    Envoyer(cmd_aux, true);
    dkQueuePresentImage(file_gpu, chaine, s);
}
static void Montrer(int cible) {
    const int s = dkQueueAcquireImage(file_gpu, chaine);
    dkCmdBufClear(cmd_aux);
    dkCmdBufAddMemory(cmd_aux, z_desc.bloc, z_desc.taille - 0x40000, 0x40000);
    DkImageView a, b;
    dkImageViewDefaults(&b, &ecrans[s]);
    Cible& c = cibles[cible];
    dkImageViewDefaults(&a, &c.image);
    if ((u32)cible == tete.cible_finale) b.format = DkImageFormat_BGRA8_Unorm; // tampon d'écran de la PS4, A2R10G10B10 : rouge et bleu échangés
    if (c.profondeur) { const float n[4] = {0.2f, 0, 0.2f, 1}; const DkImageView* q = &b; dkCmdBufBindRenderTargets(cmd_aux, &q, 1, nullptr); dkCmdBufClearColor(cmd_aux, 0, 15, n); }
    else {
        dkCmdBufBarrier(cmd_aux, DkBarrier_Full, DkInvalidateFlags_Image);
        const DkImageRect r{0, 0, 0, c.i.largeur, c.i.hauteur, 1}, e{0, 0, 0, 1280, 720, 1};
        dkCmdBufBlitImage(cmd_aux, &a, &r, &b, &e, DkBlitFlag_FilterLinear, 0);
    }
    Envoyer(cmd_aux, true); // cmd_aux ressert tout de suite
    dkQueuePresentImage(file_gpu, chaine, s);
}

static u64 LireTemps(u32 i) { Repere r; memcpy(&r, z_reperes.cpu + i * sizeof r, sizeof r); return r.temps * 625 / 384; }
static PadState pad;
static bool Continuer() {
    if (!appletMainLoop()) return false;
    padUpdate(&pad);
    if (padGetButtonsDown(&pad) & HidNpadButton_Plus) return false;
    static u64 dernier;
    if (armGetSystemTick() - dernier > 3 * armGetSystemTickFreq()) dernier = armGetSystemTick(), nx_clock_tick(nullptr, 0);
    return true;
}
static double Mediane(std::vector<double> v) { if (v.empty()) return 0; std::sort(v.begin(), v.end()); return v[v.size() / 2]; }
static double Centile(std::vector<double> v, double c) { if (v.empty()) return 0; std::sort(v.begin(), v.end()); return v[std::min(v.size() - 1, (size_t)(v.size() * c))]; }

static void Description(u32 g, char* o, size_t n) {
    u32 k = 0, premiere = 0;
    const Passe* p = nullptr;
    for (size_t i = 0; i < passes.size(); i++) if (passes[i].type != P_RIEN && passes[i].groupe == g) { if (!p) p = &passes[i], premiere = i; k++; }
    snprintf(o, n, "groupe %3u, passes %4u et suivantes : %4u %s", g, premiere, k, !p ? "?" : p->type == P_DESSIN ? "dessins" : p->type == P_COPIE ? "copie de surface" : "calculs");
}

static void Memoire(const char* quand) {
    u64 total = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    const struct mallinfo m = mallinfo();
    Dire("mémoire %s : %lu Mio donnés au programme, %lu Mio de tas utilisés", quand, total >> 20, (u64)m.uordblks >> 20);
}

static void Rejouer() {
    // 1. groupe par groupe : une erreur du GPU désigne son groupe, qui est ensuite sauté
    mkdir(DOSSIER "etapes", 0777);
    int essais = 0;
    verifier = true;
encore:
    RemettreAZero();
    CommencerCommandes();
    EtatInitial();
    snprintf(ou_en_est, sizeof ou_en_est, "premier passage");
    verifs_ko = 0;
    bool repartir = false;
    Enregistrer([&](u32 g) {
        if (repartir) return;
        if (!mauvais[g & 511]) {
            Barriere();
            Envoyer(cmd, true);
            if (file_perdue) {
                char d[128];
                Description(g, d, sizeof d);
                Dire("LE GPU S'ARRÊTE sur %s ; groupe sauté", d);
                mauvais[g & 511] = true;
                repartir = true;
                return;
            }
            // le contenu de la première cible, en petit, après chaque groupe
            const u32 *kc = lie.cle_cible;
            const Passe* p = nullptr;
            u32 num = 0;
            for (size_t i = 0; i < passes.size(); i++) if (passes[i].type != P_RIEN && passes[i].groupe == g) p = &passes[i], num = i;
            int c = -1;
            if (p && p->type == P_DESSIN) c = kc[0] != ~0u ? (int)kc[0] : (int)kc[2];
            else if (p && p->type == P_COPIE) c = p->dest;
            else if (p) { const Etage& e = etages[p->vs]; if (e.i.nstockage) c = -2; }
            if (c >= 0 && (u32)c < cibles.size() && ReleverCible(c, kc[3] & 7)) {
                char nom[128];
                snprintf(nom, sizeof nom, DOSSIER "etapes/p%05u_g%03u_c%02d.bmp", num, g, c);
                EcrireBmp(nom, z_lecture.cpu, cibles[c].i.format, cibles[c].i.largeur, cibles[c].i.hauteur, cibles[c].i.largeur >= 640 ? cibles[c].i.largeur / 640 * 2 : 1);
            }
        }
        CommencerCommandes();
        EtatInitial();
    });
    if (repartir) {
        dkQueueDestroy(file_gpu);
        if (++essais > 24 || !OuvrirFile()) { Dire("abandon : trop de groupes mettent le GPU en erreur"); return; }
        goto encore;
    }
    verifier = false;
    Dire("premier passage fini : %u dessins, %u calculs, %u barrières, %u changements d'état, %u mots de tables lus, %u passes aux tables différentes de la capture", n_dessins, n_calculs, n_barrieres, n_etats, n_mots_plats, verifs_ko);
    for (auto& c : non_gere) Dire("  non géré : %6u x %s (première fois passe %u)", c.n, c.quoi, c.passe);
    if (ReleverCible(tete.cible_finale, 0)) EcrireBmp(DOSSIER "image.bmp", z_lecture.cpu, BGR10A2, 1280, 720, 1), Dire("image écrite : image.bmp");
    for (size_t i = 0; i < cibles.size(); i++) if (ReleverCible(i, 0)) {
        char nom[128];
        snprintf(nom, sizeof nom, DOSSIER "etapes/fin_c%02zu.bmp", i);
        EcrireBmp(nom, z_lecture.cpu, cibles[i].i.format, cibles[i].i.largeur, cibles[i].i.hauteur, cibles[i].i.largeur >= 640 ? 2 : 1);
        if (bruts) { // bruts.txt : les octets de chaque surface, pour chercher une différence sur le Mac
            snprintf(nom, sizeof nom, DOSSIER "etapes/fin_c%02zu.raw", i);
            if (FILE* g = fopen(nom, "wb")) fwrite(z_lecture.cpu, OctetsTexel(cibles[i].i.format), cibles[i].i.largeur * cibles[i].i.hauteur, g), fclose(g);
        }
    }
    Memoire("après le premier passage");
    for (int i = 0; i < 8; i++) Dire("  %-34s %8.1f Mio", usages[i], octets_gpu[i] / 1048576.0);
    Dire("  à compter pour le portage, sans la mémoire du jeu : %.1f Mio (textures, surfaces, code et tampons réellement remplis)", (octets_gpu[2] + octets_gpu[3] + code_pris + 2 * anneau_pris) / 1048576.0);
    Dire("  dans ces blocs : code %.2f Mio, tampons par image %.2f Mio", code_pris / 1048576.0, anneau_pris / 1048576.0);

    // 2. mesures : image entière, puis repères par groupe, puis détail processeur
    const u32 ngroupes = tete.npasses ? passes.back().groupe + 1 : 0;
    std::vector<double> cpu, gpu, cpu2;
    std::vector<std::vector<double>> parg(512);
    double d_plat = 0, d_liaisons = 0, d_etat = 0, d_total = 0;
    bool fini = false;
    int montre = tete.cible_finale;
    for (u32 it = 0;; it++) {
        if (!Continuer()) break;
        const u64 bas = padGetButtonsDown(&pad);
        if (bas & HidNpadButton_R) montre = (montre + 1) % cibles.size();
        if (bas & HidNpadButton_L) montre = (montre + cibles.size() - 1) % cibles.size();
        if (bas & HidNpadButton_Y) sans_biais = !sans_biais, Dire("égalité de profondeur %s", sans_biais ? "stricte" : "avec biais");
        const u32 e = emulateur ? 20 : 1; // l'émulateur met plusieurs secondes par image
        const int phase = it < 20 / e ? 0 : it < 140 / e ? 1 : it < 180 / e ? 2 : it < 200 / e ? 3 : 4;
        snprintf(ou_en_est, sizeof ou_en_est, "mesure %u", it);
        RemettreAZero();
        detail = phase == 3;
        t_plat = t_liaisons = t_etat = 0;
        CommencerCommandes();
        const u64 a = armGetSystemTick();
        EtatInitial();
        Horodater(cmd, 0);
        Enregistrer([&](u32 g) { if (phase == 2) { dkCmdBufBarrier(cmd, DkBarrier_Full, 0); Horodater(cmd, 1 + g); } });
        dkCmdBufBarrier(cmd, DkBarrier_Full, 0);
        Horodater(cmd, 1023);
        const DkCmdList liste = dkCmdBufFinishList(cmd);
        const u64 b = armGetSystemTick();
        dkQueueSubmitCommands(file_gpu, liste);
        dkQueueFlush(file_gpu);
        const u64 b2 = armGetSystemTick();
        dkQueueWaitIdle(file_gpu);
        if (file_perdue) { Dire("la file du GPU est en erreur pendant les mesures, image %u", it); break; }
        if (phase == 1) { cpu.push_back(Ms(b2 - a)); cpu2.push_back(Ms(b - a)); gpu.push_back((LireTemps(1023) - LireTemps(0)) / 1e6); }
        if (phase == 2) { u64 t = LireTemps(0); u32 g0 = ~0u; for (auto& p : passes) if (p.type != P_RIEN && p.groupe != g0) { g0 = p.groupe; const u64 u = LireTemps(1 + g0); parg[g0 & 511].push_back((u - t) / 1e6); t = u; } }
        if (phase == 3) { const double n = 20 / e; d_plat += Ms(t_plat) / n; d_liaisons += Ms(t_liaisons) / n; d_etat += Ms(t_etat) / n; d_total += Ms(b - a) / n; }
        if (phase == 4 && !fini) {
            fini = true;
            Dire("RÉSULTAT processeur, thread de rendu : %.2f ms par image (médiane de %zu), 95e centile %.2f, dont enregistrement %.2f ; limite 30 ms", Mediane(cpu), cpu.size(), Centile(cpu, 0.95), Mediane(cpu2));
            Dire("RÉSULTAT GPU : %.2f ms par image (médiane), 95e centile %.2f ; limite 33 ms", Mediane(gpu), Centile(gpu, 0.95));
            Dire("horloges : processeur %u MHz, GPU %u MHz, mémoire %u MHz", nx_clock_get_mhz(0), nx_clock_get_mhz(1), nx_clock_get_mhz(2));
            Dire("détail processeur, chronomètres compris : %.2f ms, dont tables de ressources %.2f, liaisons %.2f, état %.2f, reste (PM4, dessins) %.2f", d_total, d_plat, d_liaisons, d_etat, d_total - d_plat - d_liaisons - d_etat);
            double somme = 0;
            for (u32 g = 0; g < 512 && g < ngroupes + 1; g++) {
                if (parg[g].empty()) continue;
                char d[128];
                Description(g, d, sizeof d);
                const double m = Mediane(parg[g]);
                somme += m;
                Dire("  GPU %7.3f ms  %s", m, d);
            }
            Dire("somme des groupes : %.2f ms", somme);
            Dire("commandes non gérées ou anormales : %zu sortes", non_gere.size());
            for (auto& c : non_gere) Dire("  %6u x %s (première fois passe %u)", c.n, c.quoi, c.passe);
            Dire("FINI. L et R changent la surface affichée, Y le test d'égalité de profondeur, + quitte.");
        }
        Montrer(montre);
        if (bas & (HidNpadButton_L | HidNpadButton_R)) Dire("surface affichée : %d, %ux%u, format %u", montre, cibles[montre].i.largeur, cibles[montre].i.hauteur, cibles[montre].i.format);
    }
    dkQueueWaitIdle(file_gpu);
}

int main(int argc, char** argv) {
    t_debut = armGetSystemTick();
    mkdir("sdmc:/switch", 0777);
    mkdir(DOSSIER, 0777);
    g_gow3_log_file = fopen(DOSSIER "journal.txt", "w");
    memset(&g_settings, 0, sizeof g_settings);
    g_settings.cpu_mhz = 1785; g_settings.gpu_mhz = 768; g_settings.mem_mhz = 1600; g_settings.clock_mode = GOW3_CLOCK_PROJECT;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    appletSetAutoSleepDisabled(true);
    Memoire("au départ");
    nx_clock_tick(nullptr, 0);
    DkDeviceMaker dm;
    dkDeviceMakerDefaults(&dm);
    dm.cbDebug = DeboguerDk;
    dev = dkDeviceCreate(&dm);
    DkCmdBufMaker cm;
    dkCmdBufMakerDefaults(&cm, dev);
    cmd = dkCmdBufCreate(&cm);
    cmd_aux = dkCmdBufCreate(&cm);
    z_desc = Allouer(6, 0x40000 + 0x8000 + 0x40000, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (FILE* f = fopen(DOSSIER "emulateur.txt", "r")) fclose(f), emulateur = true, Dire("réglages pour Ryujinx"); // le filtrage anisotrope y rend NaN, les copies vers une texture 3D n'y écrivent que la première tranche
    if (FILE* f = fopen(DOSSIER "bruts.txt", "r")) fclose(f), bruts = true;
    if (FILE* f = fopen(DOSSIER "sans-depart.txt", "r")) fclose(f), sans_depart = true, Dire("sans contenu de départ");
    bool ok = dev && cmd && cmd_aux && z_desc.bloc && OuvrirFile() && OuvrirEcran();
    if (!ok) Dire("deko3d ne démarre pas");
    const u64 a = armGetSystemTick();
    if (ok) ok = Charger(argc > 1 && strstr(argv[1], ".tlr") ? argv[1] : DOSSIER "image.tlr");
    if (ok) {
        Dire("chargé en %.1f s ; %u textures sans mémoire ; brouillon demandé par les shaders %u octets", Ms(armGetSystemTick() - a) / 1000, nb_textures_ko, plus_grand_brouillon);
        u32 n = 0;
        for (auto& r : restaure) n += r.taille;
        z_copie = Allouer(1, n + 256, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        z_table = Allouer(6, sizeof table, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        z_gds = Allouer(6, 0x10000, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        z_cmd = Allouer(5, 24 << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        z_anneau = Allouer(5, 24 << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        z_reperes = Allouer(7, 1024 * sizeof(Repere), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached);
        z_lecture = Allouer(7, 24 << 20, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        ok = z_copie.bloc && z_table.bloc && z_gds.bloc && z_cmd.bloc && z_anneau.bloc && z_reperes.bloc && z_lecture.bloc;
    }
    if (ok) {
        memcpy(z_table.cpu, table, sizeof table);
        memset(z_gds.cpu, 0, 0x10000);
        u32 at = 0;
        for (auto& r : restaure) memcpy(z_copie.cpu + at, z_jeu.cpu + r.offset, r.taille), at += r.taille;
        dkMemBlockFlushCpuCache(z_jeu.bloc, 0, z_jeu.taille);
        Descripteurs();
        Rejouer();
    }
    Dire("sortie");
    if (!ok) svcSleepThread(3000000000ull);
    if (file_gpu) dkQueueWaitIdle(file_gpu);
    if (chaine) dkSwapchainDestroy(chaine);
    if (g_gow3_log_file) fclose(g_gow3_log_file);
    g_gow3_log_file = nullptr;
    return 0;
}
