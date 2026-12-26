// Capture du Mac -> image à rejouer sur la Switch.
// Usage : convertir glsl <frame_dir> <dossier glsl>            écrit un GLSL par étage, à compiler avec UAM
// Avec l'échelle 0, seuls sont écrits les calculs regroupés.
//         convertir paquet <frame_dir> <dossier glsl> <sortie.tlr> <nom de scène>
//         convertir shaders <frame_dir> <dossier glsl> <sortie.tlr> <jeu>:<dossier>[:<échelle>[:<dossier de base>]]...
// Un jeu de shaders s'ajoute à un paquet déjà sur la carte ; avec un dossier de base, seuls les étages différents sont écrits.
#include <deko3d.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include <array>
#include <functional>
#include "api/gcn_shader_internal.h"
#include "capture.h"
#include "glsl.h"
#include "ps4_gnm_resources.h"
#include "../commun/format.h"
#include "../commun/srt.h"
using namespace ps4gnm;
extern "C" { // appelés par ps4_gnm_resources.mm, sans objet ici
int sceKernelIsNeoMode(void) { return 0; }
void ps4_gnm_hitch_note_upload(double) {}
void ps4_hitch_add_ns(int, uint64_t) {}
uint64_t ps4_hitch_now_ns(void) { return 0; }
}

static Capture k;
static gcn_profile prof;
static std::vector<Etage*> etages;
static std::map<std::pair<int, uint64_t>, std::vector<Etage*>> cache;
static std::map<std::string, int> avis; // ce qui n'est pas géré, compté
static void Avis(const std::string& s) { avis[s]++; }

static Etage* Trouver(gcn_hw_stage hw, const std::vector<uint32_t>& regs, uint64_t* code, uint32_t ud[16]) {
    const gcn_sw_stage sw = hw == GCN_HW_VS ? GCN_SW_VERTEX : hw == GCN_HW_PS ? GCN_SW_FRAGMENT : GCN_SW_COMPUTE;
    gcn_runtime_info rt;
    gcn_runtime_info_from_regs(regs.data(), regs.size(), hw, sw, &prof, &rt);
    rt.vs_sw.tess_emulated_primitive = false;
    if (hw == GCN_HW_PS) rt.fs.num_samples = 1;
    gcn_stage_from_regs(regs.data(), regs.size(), hw, code, ud);
    auto& l = cache[{hw, *code}];
    for (Etage* x : l) if (gcn_shader_is_compatible(x->sh, ud, &rt, Capture::Read, &k)) return x;
    Etage* e = new Etage;
    gcn_compile_desc d{};
    d.hw_stage = hw; d.sw_stage = sw; d.code_addr = *code; d.runtime = &rt; d.profile = &prof;
    memcpy(d.user_data, ud, 64);
    d.read_guest = Capture::Read; d.read_ctx = &k;
    char msg[512] = "";
    if (gcn_compile(&d, &e->sh, msg, sizeof msg) != GCN_OK) { Avis(std::string("étage non traduit : ") + msg); return nullptr; }
    gcn_shader_get_info(e->sh, &e->info);
    for (uint32_t i = 0; i < e->info.num_buffers; i++) e->buf.emplace_back(), gcn_shader_get_buffer(e->sh, i, &e->buf.back());
    for (uint32_t i = 0; i < e->info.num_images; i++) e->img.emplace_back(), gcn_shader_get_image(e->sh, i, &e->img.back());
    for (uint32_t i = 0; i < e->info.num_samplers; i++) e->smp.emplace_back(), gcn_shader_get_sampler(e->sh, i, &e->smp.back());
    for (uint32_t i = 0; i < e->info.num_vertex_attribs; i++) e->att.emplace_back(), gcn_shader_get_vertex_attrib(e->sh, i, &e->att.back());
    if (!VersGlsl(*e)) Avis("GLSL : " + e->erreur);
    e->num = (int)etages.size();
    etages.push_back(e);
    l.push_back(e);
    return e;
}

using Plage64 = std::pair<uint64_t, uint64_t>;
static std::vector<uint8_t> utile(kSpan / kPage16);   // pages dont la console a besoin
static void Utile(uint64_t a, uint64_t n) {
    if (!n || a < kBase || a >= kBase + kSpan) return;
    n = std::min(n, kBase + kSpan - a);
    for (uint64_t p = (a - kBase) / kPage16; p <= (a - kBase + n - 1) / kPage16; p++) utile[p] = 1;
}
static uint32_t passe_lue;
static std::vector<std::tuple<uint32_t, uint64_t, uint64_t>> tables_lues;
static void Observe(void*, uint64_t a, uint64_t n) { Utile(a, n); tables_lues.push_back({passe_lue, a, n}); }

static uint32_t FormatDk(uint32_t mtl) {
    switch (mtl) {
    case 10: return DkImageFormat_R8_Unorm; case 12: return DkImageFormat_R8_Snorm; case 13: return DkImageFormat_R8_Uint;
    case 20: return DkImageFormat_R16_Unorm; case 23: return DkImageFormat_R16_Uint; case 25: return DkImageFormat_R16_Float;
    case 30: return DkImageFormat_RG8_Unorm; case 32: return DkImageFormat_RG8_Snorm;
    case 53: return DkImageFormat_R32_Uint; case 54: return DkImageFormat_R32_Sint; case 55: return DkImageFormat_R32_Float;
    case 60: return DkImageFormat_RG16_Unorm; case 62: return DkImageFormat_RG16_Snorm; case 65: return DkImageFormat_RG16_Float;
    case 70: return DkImageFormat_RGBA8_Unorm; case 71: return DkImageFormat_RGBA8_Unorm_sRGB; case 72: return DkImageFormat_RGBA8_Snorm;
    case 73: return DkImageFormat_RGBA8_Uint; case 80: return DkImageFormat_BGRA8_Unorm; case 81: return DkImageFormat_BGRA8_Unorm_sRGB;
    case 90: return DkImageFormat_RGB10A2_Unorm; case 92: return DkImageFormat_RG11B10_Float; case 93: return DkImageFormat_E5BGR9_Float;
    case 103: return DkImageFormat_RG32_Uint; case 105: return DkImageFormat_RG32_Float;
    case 110: return DkImageFormat_RGBA16_Unorm; case 112: return DkImageFormat_RGBA16_Snorm; case 113: return DkImageFormat_RGBA16_Uint;
    case 115: return DkImageFormat_RGBA16_Float; case 123: return DkImageFormat_RGBA32_Uint; case 125: return DkImageFormat_RGBA32_Float;
    case 130: return DkImageFormat_RGBA_BC1; case 131: return DkImageFormat_RGBA_BC1_sRGB; case 132: return DkImageFormat_RGBA_BC2;
    case 133: return DkImageFormat_RGBA_BC2_sRGB; case 134: return DkImageFormat_RGBA_BC3; case 135: return DkImageFormat_RGBA_BC3_sRGB;
    case 140: return DkImageFormat_R_BC4_Unorm; case 141: return DkImageFormat_R_BC4_Snorm; case 142: return DkImageFormat_RG_BC5_Unorm;
    case 143: return DkImageFormat_RG_BC5_Snorm; case 150: return DkImageFormat_RGBA_BC6H_SF16_Float; case 151: return DkImageFormat_RGBA_BC6H_UF16_Float;
    case 152: return DkImageFormat_RGBA_BC7_Unorm; case 153: return DkImageFormat_RGBA_BC7_Unorm_sRGB;
    case 250: return DkImageFormat_Z16; case 252: return DkImageFormat_ZF32; case 260: return DkImageFormat_ZF32_X24S8;
    default: Avis("format Metal " + std::to_string(mtl)); return 0;
    }
}

struct Cible { CibleInfo i; std::vector<uint8_t> avant; uint32_t mtl; };
static std::vector<Cible> cibles;
static std::map<uint64_t, int> cible_a;
static std::map<uint64_t, int> stencil_a;     // adresse du plan de stencil -> cible
struct Texture { TexInfo i; std::vector<uint8_t> octets; uint64_t adresse; };
static std::vector<Texture> textures;
static std::map<std::vector<uint32_t>, int> texture_de;
static std::vector<Vue> vues;
static std::map<std::vector<uint32_t>, int> vue_de;
static std::vector<SamplerInfo> samplers;
static std::map<std::vector<uint32_t>, int> sampler_de;

static int TextureDe(const ImageDesc& im) {
    const std::vector<uint32_t> cle(im.raw, im.raw + 8);
    const std::vector<uint32_t> c2{(uint32_t)(im.address >> 8), im.raw_dfmt, im.raw_nfmt, im.width, im.height, im.depth, im.num_levels, im.num_layers, (uint32_t)im.tile_mode, im.pitch};
    auto it = texture_de.find(c2);
    if (it != texture_de.end()) return it->second;
    const SurfaceDesc sd = im.ToSurfaceDesc(false);
    SurfaceLayout sl;
    if (!ComputeSurfaceLayout(sd, &sl)) { Avis("disposition de texture"); return texture_de[c2] = -1; }
    if (!k.Has(im.address, 1)) { Avis("texture absente de la capture"); return texture_de[c2] = -1; }
    std::vector<uint8_t> lin(sl.total_size);
    DetileSurface(sd, sl, k.mem + (im.address - kBase), sl.total_size, lin.data(), lin.size());
    Texture t;
    const uint32_t bw = im.pixel.block_width, bpe = im.pixel.bytes_per_block;
    const bool vol = im.type == ImageType::Color3D;
    t.adresse = im.address;
    t.i = {FormatDk(im.pixel.mtl_format), vol ? 1u : im.num_layers > 1 ? 3u : 0u, im.width, im.height, vol ? im.depth : 1, im.num_layers, im.num_levels, bpe};
    if (!t.i.format) return texture_de[c2] = -1;
    for (uint32_t m = 0; m < im.num_levels; m++) {
        const uint32_t w = std::max(1u, im.width >> m), h = std::max(1u, im.height >> m);
        const uint32_t bx = (w + bw - 1) / bw, by = (h + bw - 1) / bw, nz = vol ? std::max(1u, im.depth >> m) : im.num_layers;
        const MipLayout& ml = sl.mips[m];
        for (uint32_t z = 0; z < nz; z++)
            for (uint32_t y = 0; y < by; y++) {
                const uint8_t* s = &lin[ml.offset + ((uint64_t)z * ml.height + y) * ml.pitch * bpe];
                t.octets.insert(t.octets.end(), s, s + bx * bpe);
            }
    }
    textures.push_back(std::move(t));
    return texture_de[c2] = (int)textures.size() - 1;
}

static int VueDe(const uint32_t brut[8], const uint32_t t[8], uint8_t type, bool stockage, bool entier, bool r128) {
    std::vector<uint32_t> cle(brut, brut + 8);
    cle.push_back(type | stockage << 8);
    ImageDesc im;
    const bool ok = DecodeImage(t, r128 ? 4 : 8, &im) && im.valid && im.address;
    auto it = vue_de.find(cle);
    if (it != vue_de.end()) return it->second;
    Vue v{};
    memcpy(v.t, brut, 32);
    v.type = type;
    v.stockage = stockage;
    if (!ok) { Avis("T# nul"); return vue_de[cle] = -1; }
    auto c = cible_a.find(im.address);
    auto s = stencil_a.find(im.address);
    v.niveau = (uint16_t)im.base_level;
    v.nniveaux = (uint16_t)im.NumViewLevels();
    v.couche = (uint16_t)im.base_array;
    v.ncouches = (uint16_t)im.NumViewLayers(type == 3);
    for (int i = 0; i < 4; i++) v.swizzle[i] = (uint8_t)im.view_swizzle[i];
    if (c != cible_a.end()) {
        v.cible = 1;
        v.index = c->second;
        const Cible& x = cibles[c->second];
        const bool prof = x.mtl >= 250;
        v.format = prof ? x.i.format : FormatDk(im.pixel.mtl_format);
        if (im.width != x.i.largeur || im.height != x.i.hauteur) Avis("vue d'une autre taille que sa cible");
        v.nniveaux = 1;
        if (stockage) cibles[c->second].i.stockage = 1;
    } else if (s != stencil_a.end()) {
        v.cible = 1; v.mode = 1; v.index = s->second; v.format = cibles[s->second].i.format; v.nniveaux = 1;
    } else {
        if (stockage) Avis("image de stockage sans cible");
        const int n = TextureDe(im);
        if (n < 0) return vue_de[cle] = -1;
        v.index = n;
        v.format = textures[n].i.format;
    }
    vues.push_back(v);
    return vue_de[cle] = (int)vues.size() - 1;
}

static void SamplerDe(const uint32_t s[4], bool compare) {
    std::vector<uint32_t> cle(s, s + 4);
    cle.push_back(compare);
    if (sampler_de.count(cle)) return;
    sampler_de[cle] = (int)samplers.size();
    SamplerDesc d;
    DecodeSampler(s, &d);
    SamplerInfo o{};
    memcpy(o.s, s, 16);
    o.compare = compare;
    const auto enroule = [](ClampMode m) -> uint8_t {
        switch (m) {
        case ClampMode::Wrap: return DkWrapMode_Repeat;
        case ClampMode::Mirror: return DkWrapMode_MirroredRepeat;
        case ClampMode::ClampLastTexel: return DkWrapMode_ClampToEdge;
        case ClampMode::MirrorOnceLastTexel: return DkWrapMode_MirrorClampToEdge;
        case ClampMode::ClampBorder: return DkWrapMode_ClampToBorder;
        default: return DkWrapMode_ClampToEdge;
        }
    };
    o.u = enroule(d.clamp_x); o.v = enroule(d.clamp_y); o.w = enroule(d.clamp_z);
    o.min = ((int)d.min_filter & 1) ? DkFilter_Linear : DkFilter_Nearest;
    o.mag = ((int)d.mag_filter & 1) ? DkFilter_Linear : DkFilter_Nearest;
    o.mip = d.mip_filter == MipFilter::None ? DkMipFilter_None : d.mip_filter == MipFilter::Linear ? DkMipFilter_Linear : DkMipFilter_Nearest;
    o.bord = (uint8_t)d.border_color_type;
    o.fonction = (uint8_t)(d.depth_compare + 1); // DkCompareOp : Never 1 ... Always 8, même ordre que GCN
    o.lod_min = d.min_lod; o.lod_max = d.max_lod; o.biais = d.lod_bias; o.aniso = d.max_anisotropy;
    if (d.force_unnormalized) Avis("sampler à coordonnées non normalisées");
    samplers.push_back(o);
}

static uint64_t Empreinte(const void* p, size_t n) { return ps4gnm_capture::Fnv64(p, n); }
static const uint32_t* LireSrt(uint64_t a, uint32_t n) { return k.Has(a, n) ? (const uint32_t*)(k.mem + (a - kBase)) : nullptr; }
static_assert(sizeof(Lecture) == sizeof(gcn_sharp_fetch));

static void Vider(FILE* f, uint32_t type, uint32_t id, const void* p, size_t n, bool serrer) {
    std::vector<uint8_t> z;
    uLongf m = 0;
    if (serrer && n > 256) {
        z.resize(m = compressBound(n));
        compress2(z.data(), &m, (const Bytef*)p, n, 6);
        if (m >= n) m = 0;
    }
    Bloc b{type, id, n, m ? m : n};
    fwrite(&b, sizeof b, 1, f);
    fwrite(m ? z.data() : p, 1, b.fichier, f);
}


static float Demi(uint32_t h) {
    const uint32_t s = h >> 15 & 1, e = h >> 10 & 31, m = h & 1023;
    const float v = !e ? ldexpf((float)m, -24) : e == 31 ? 65504.f : ldexpf((float)(m | 1024), (int)e - 25);
    return s ? -v : v;
}

template <class T> static void Mettre(std::vector<uint8_t>& o, const T* p, size_t n) { o.insert(o.end(), (const uint8_t*)p, (const uint8_t*)(p + n)); }

static float echelle = 1;
static bool grouper;
static void Etages(const std::string& dossier, std::vector<std::vector<uint8_t>>& be, size_t& code, size_t& sans) {
    for (Etage* e : etages) {
        char nom[64];
        snprintf(nom, sizeof nom, "/%04d.%s.dksh", e->num, e->info.sw_stage == GCN_SW_VERTEX ? "vert" : e->info.sw_stage == GCN_SW_FRAGMENT ? "frag" : "comp");
        std::vector<uint8_t> dksh, o;
        if (!ps4gnm_capture::ReadFile(dossier + nom, &dksh)) sans++;
        VersGlsl(*e, echelle, grouper);
        if (grouper && !e->groupable) dksh.clear();
        const auto prog = srt_serrer(e->sh->info.srt_info.program);
        EtageInfo i{};
        i.stade = e->info.sw_stage == GCN_SW_VERTEX ? 0 : e->info.sw_stage == GCN_SW_FRAGMENT ? 1 : 2;
        i.hash = (uint32_t)e->info.pgm_hash;
        i.nprog = (uint32_t)prog.size();
        i.plat = std::max(16u, e->info.flatbuf_size_dw);
        i.ntampons = e->buf.size(); i.nimages = e->img.size(); i.nsamplers = e->smp.size(); i.nattributs = e->att.size();
        i.nunites = e->unites.size(); i.nstockage = e->stockage.size();
        i.plans = e->plans | 2; i.memoire_jeu = e->info.uses_guest_memory;
        i.decales = e->decales;
        i.partage = e->info.shared_memory_size;
        i.dksh = dksh.size();
        i.code = (uint32_t)(e->info.code_addr >> 8);
        Mettre(o, &i, 1);
        const EtageSuite suite{e->plat_mots, (uint32_t)e->champs.size(), e->bases, 0};
        Mettre(o, &suite, 1);
        Mettre(o, prog.data(), prog.size());
        for (auto& b : e->buf) {
            Tampon t{};
            memcpy(&t.v, &b.sharp, sizeof t.v);
            t.v.post = b.post_op;
            t.type = b.type; t.masque_dw1 = b.post_op_dw1_mask; t.decalage_dw2 = b.post_op_dw2_shift; t.ecrit = b.is_written; t.unite = b.buffer_slot;
            if (b.post_op > GCN_POSTOP_CLEAR_STRIDE_SHIFT_DW2) Avis("post-traitement de V#");
            Mettre(o, &t, 1);
        }
        for (auto& b : e->img) { Image_ t{}; memcpy(&t.v, &b.sharp, sizeof t.v); Mettre(o, &t, 1); }
        for (auto& b : e->smp) {
            Sampler_ t{};
            memcpy(&t.v, &b.sharp, sizeof t.v);
            t.v.post = b.post_op; t.post_dw3 = b.post_op_tsharp_dw3_off;
            if (b.post_op) Avis("post-traitement de S# : " + std::to_string(b.post_op));
            Mettre(o, &t, 1);
        }
        for (auto& b : e->att) {
            Attribut t{};
            t.lieu = b.location; t.sgpr = b.sgpr_base; t.mot = b.dword_offset; t.nb = b.num_elements; t.decalage = b.inst_offset; t.diviseur = b.divisor;
            Mettre(o, &t, 1);
        }
        static_assert(sizeof(Place) == sizeof(Emplacement) && sizeof(Champ) == sizeof(ChampInfo));
        e->places.resize(e->buf.size());
        Mettre(o, e->places.data(), e->places.size());
        Mettre(o, e->champs.data(), e->champs.size());
        std::vector<int16_t> u;
        for (size_t j = 0; j < e->unites.size(); j++) { const int16_t q[4] = {e->unites[j].image, e->unites[j].sampler, e->types[j], e->entiers[j]}; u.insert(u.end(), q, q + 4); }
        u.insert(u.end(), e->stockage.begin(), e->stockage.end());
        if (u.size() & 1) u.push_back(0);
        Mettre(o, u.data(), u.size());
        Mettre(o, dksh.data(), dksh.size());
        code += dksh.size();
        be.push_back(o);
    }
}

static int EcrirePaquet(const char* sortie, const char* scene, const std::string& dossier, std::vector<Passe>& passes,
                        std::vector<std::vector<uint32_t>>& regs_de, std::vector<Plage64>& ecrits) {
    size_t code = 0, sans = 0;
    std::vector<std::vector<uint8_t>> be;
    Etages(dossier, be, code, sans);
    // Passes sans programme : le jeu les a calculées, leur résultat capturé remplace le calcul
    std::set<uint32_t> prises;
    for (size_t i = 0; i < passes.size(); i++) {
        Passe& p = passes[i];
        const auto vide = [&](int n) { return n >= 0 && !*(uint32_t*)&be[n][offsetof(EtageInfo, dksh)]; };
        if ((p.type == P_DESSIN || p.type == P_CALCUL) && (vide(p.vs) || vide(p.ps))) p.type = P_RIEN, prises.insert(i), Avis("passe remplacée par son résultat capturé");
        if (p.drapeaux & F_EFFACE_COUL) {
            RenderState rs;
            DecodeRenderState(regs_de[i].data(), &rs);
            const uint32_t w0 = rs.color[0].clear_word0, w1 = rs.color[0].clear_word1;
            p.couleur[0] = Demi(w0 & 0xFFFF); p.couleur[1] = Demi(w0 >> 16); p.couleur[2] = Demi(w1 & 0xFFFF); p.couleur[3] = Demi(w1 >> 16);
            printf("  passe %zu : effacement couleur %g %g %g %g (format Metal %u)\n", i, p.couleur[0], p.couleur[1], p.couleur[2], p.couleur[3], rs.color[0].mtl_format);
        }
    }
    // Mémoire du jeu au début de l'image
    std::set<uint64_t> gpu;
    std::vector<uint8_t> vu(kSpan / kPage16);
    for (auto& r : k.recs) if (r.kind == 2) gpu.insert(r.addr);
    memset(k.mem, 0, 0);
    for (auto& r : k.recs) {
        const uint64_t p = (r.addr - kBase) / kPage16;
        if (r.kind == 1 && !vu[p]) memcpy(k.mem + (r.addr - kBase), &k.flux[r.at], r.size), vu[p] = 1;
    }
    for (auto& r : k.recs) if (r.kind == 2 && prises.count(r.pass)) memcpy(k.mem + (r.addr - kBase), &k.flux[r.at], r.size);
    std::vector<uint32_t> table(TLR_NBLOCS, 0);
    const uint32_t bloc = 1u << TLR_DECALAGE;
    std::vector<uint8_t> memoire(bloc);
    for (uint32_t b = 0; b < TLR_NBLOCS; b++) {
        bool u = false;
        for (uint32_t p = 0; p < bloc / kPage16; p++) u |= utile[b * (bloc / kPage16) + p];
        if (!u) continue;
        table[b] = (uint32_t)memoire.size();
        const size_t at = memoire.size();
        memoire.resize(at + bloc);
        for (uint32_t p = 0; p < bloc / kPage16; p++) {
            const uint64_t q = b * (bloc / kPage16) + p;
            if (utile[q]) memcpy(&memoire[at + p * kPage16], k.mem + q * kPage16, kPage16);
        }
    }
    const auto place = [&](uint64_t a) { return table[(a - kBase) >> TLR_DECALAGE] + (uint32_t)(a & (bloc - 1)); };
    std::sort(ecrits.begin(), ecrits.end());
    std::vector<Plage> restaure;
    for (auto& [x, n] : ecrits) {
        const uint32_t o = place(x) & ~255u, f = (place(x) + (uint32_t)n + 255) & ~255u;
        if (!restaure.empty() && o <= restaure.back().offset + restaure.back().taille) restaure.back().taille = std::max(restaure.back().taille, f - restaure.back().offset);
        else restaure.push_back({o, f - o});
    }
    uint64_t restaures = 0;
    for (auto& r : restaure) restaures += r.taille;
    // Paquets PM4, avec un repère 0xF0 | passe devant chaque dessin ou calcul
    std::vector<uint32_t> pm4;
    std::map<uint32_t, size_t> dernier;
    const auto travail = [](uint32_t op) { return op == 0x15 || op == 0x16 || op == 0x24 || op == 0x25 || op == 0x27 || op == 0x2C || op == 0x2D || op == 0x35 || op == 0x38; };
    const auto tete = [&](const Rec& r) { uint32_t h; memcpy(&h, &k.flux[r.at], 4); return h; };
    for (size_t i = 0; i < k.recs.size(); i++) if (k.recs[i].kind == 3 && travail(tete(k.recs[i]) >> 8 & 255)) dernier[k.recs[i].pass] = i;
    std::vector<uint32_t> reg(0x10000), cs[256], depart_reg;
    size_t gfx = 0, faux = 0, reperes = 0;
    while (gfx < passes.size() && k.frame.passes[gfx].queue != "gfx") gfx++;
    reg = depart_reg = regs_de[gfx];
    std::vector<uint32_t> depart_cs(256 * 0x100);
    std::set<uint32_t> cs_vus;
    for (auto& [p, i] : dernier) if (p < passes.size() && cs_vus.insert(k.recs[i].extra).second) memcpy(&depart_cs[(size_t)k.recs[i].extra * 0x100], &regs_de[p][0x2E00], 0x400);
    for (int f = 0; f < 256; f++) cs[f].assign(&depart_cs[f * 0x100], &depart_cs[f * 0x100] + 0x100);
    std::map<uint32_t, int> diffs;
    for (size_t i = 0; i < k.recs.size(); i++) {
        const Rec& r = k.recs[i];
        if (r.kind != 3) continue;
        const uint32_t* w = (const uint32_t*)&k.flux[r.at];
        const uint32_t n = r.size / 4, op = w[0] >> 8 & 255, file = r.extra;
        const auto d = dernier.find(r.pass);
        if (d != dernier.end() && d->second == i && r.pass < passes.size()) {
            pm4.push_back(0xF0000000u | r.pass);
            reperes++;
            const auto& v = regs_de[r.pass];
            const bool dessin = k.frame.passes[r.pass].type == "draw";
            bool ok = true;
            for (uint32_t q = 0x2E00; q < 0x2F00; q++) if (!dessin && (file ? cs[file][q - 0x2E00] : reg[q]) != v[q]) ok = false, diffs[q]++;
            if (dessin) for (uint32_t q = 0; q < 0xD000; q++) if ((q < 0x2E00 || q >= 0x2F00) && reg[q] != v[q]) ok = false, diffs[q]++;
            faux += !ok;
        }
        if (op == 0x12) Avis("CLEAR_STATE dans l'image");
        const uint32_t base = op == 0x68 ? 0x2000 : op == 0x69 ? 0xA000 : op == 0x76 ? 0x2C00 : op == 0x79 ? 0xC000 : 0;
        if (base) for (uint32_t j = 2; j < n; j++) {
            const uint32_t q = base + (w[1] & 0xFFFF) + j - 2;
            if (file && q >= 0x2E00 && q < 0x2F00) cs[file][q - 0x2E00] = w[j];
            else if (q < 0x10000) reg[q] = w[j];
        }
        pm4.push_back(file << 24 | n);
        pm4.insert(pm4.end(), w, w + n);
    }
    printf("PM4 : %zu mots, %zu repères, %zu passes dont les registres diffèrent de la capture\n", pm4.size(), reperes, faux);
    for (auto& [q, n] : diffs) if (diffs.size() < 40) printf("   registre 0x%x : %d\n", q, n);

    uint64_t texo = 0, cibo = 0;
    for (auto& t : textures) texo += t.octets.size();
    for (auto& t : cibles) cibo += t.avant.size();
    Entete h{TLR_MAGIE, 1, (uint32_t)passes.size(), (uint32_t)etages.size(), (uint32_t)textures.size(), (uint32_t)cibles.size(), (uint32_t)vues.size(), (uint32_t)samplers.size(),
             (uint32_t)memoire.size(), (uint32_t)pm4.size(), 1280, 720, 0, 0, {}};
    snprintf(h.scene, sizeof h.scene, "%s", scene);
    for (size_t i = 0; i < cibles.size(); i++) if (cibles[i].mtl == 90 && cibles[i].i.largeur == 1280) h.cible_finale = i;
    FILE* f = fopen(sortie, "wb");
    if (!f) return perror(sortie), 1;
    Vider(f, B_ENTETE, 0, &h, sizeof h, false);
    Vider(f, B_TABLE, 0, table.data(), table.size() * 4, true);
    Vider(f, B_RESTAURE, 0, restaure.data(), restaure.size() * sizeof(Plage), false);
    std::vector<uint32_t> regs0(depart_reg);
    regs0.insert(regs0.end(), depart_cs.begin(), depart_cs.begin() + 16 * 0x100);
    Vider(f, B_REGISTRES, 0, regs0.data(), regs0.size() * 4, true);
    Vider(f, B_PM4, 0, pm4.data(), pm4.size() * 4, true);
    Vider(f, B_PASSES, 0, passes.data(), passes.size() * sizeof(Passe), true);
    Vider(f, B_SAMPLERS, 0, samplers.data(), samplers.size() * sizeof(SamplerInfo), false);
    Vider(f, B_VUES, 0, vues.data(), vues.size() * sizeof(Vue), true);
    for (size_t i = 0; i < be.size(); i++) Vider(f, B_ETAGE, i, be[i].data(), be[i].size(), true);
    for (size_t i = 0; i < cibles.size(); i++) {
        std::vector<uint8_t> o;
        cibles[i].i.taille = cibles[i].avant.size();
        Mettre(o, &cibles[i].i, 1);
        Mettre(o, cibles[i].avant.data(), cibles[i].avant.size());
        Vider(f, B_CIBLE, i, o.data(), o.size(), true);
    }
    for (size_t i = 0; i < textures.size(); i++) {
        std::vector<uint8_t> o;
        Mettre(o, &textures[i].i, 1);
        Mettre(o, textures[i].octets.data(), textures[i].octets.size());
        Vider(f, B_TEXTURE, i, o.data(), o.size(), true);
    }
    // par tranches de 4 Mio, pour ne pas doubler la mémoire au chargement
    for (size_t o = 0, i = 0; o < memoire.size(); o += 4 << 20, i++) Vider(f, B_MEMOIRE, i, &memoire[o], std::min<size_t>(4 << 20, memoire.size() - o), true);
    printf("mémoire du jeu %zu Mio, textures %llu Mio, surfaces de départ %llu Mio, code %zu Kio (%zu étages sans code), à restaurer %llu Kio en %zu plages\nfichier : %lld Mio\n",
           memoire.size() >> 20, (unsigned long long)texo >> 20, (unsigned long long)cibo >> 20, code >> 10, sans, (unsigned long long)restaures >> 10, restaure.size(), (long long)ftello(f) >> 20);
    for (auto& [s, n] : avis) printf("  %d x %s\n", n, s.c_str());
    fclose(f);
    return 0;
}

int main(int c, char** a) {
    if (c < 4 || !k.Open(a[2])) return fprintf(stderr, "usage : convertir glsl|paquet <frame_dir> <glsl> [sortie scène]\n"), 1;
    const bool paquet = strcmp(a[1], "glsl") != 0;
    const std::string dossier = a[3];
    mkdir(dossier.c_str(), 0755);
    ProfilMaxwell(&prof);
    gcn_set_log_level(5);

    for (auto& p : k.frame.passes)
        for (auto& t : p.textures) {
            const auto& i = t.id;
            if (!i.address) continue;
            auto it = cible_a.find(i.address);
            if (it != cible_a.end()) {
                if (cibles[it->second].mtl != i.mtl_format || cibles[it->second].i.largeur != i.mtl_width) Avis("deux surfaces à la même adresse");
                continue;
            }
            Cible x{};
            x.mtl = i.mtl_format;
            x.i = {i.address, FormatDk(i.mtl_format), i.mtl_width, i.mtl_height, i.mtl_array, i.mtl_depth, 0, !t.pre_file.empty(), 0};
            if (!t.pre_file.empty()) ps4gnm_capture::ReadFile(k.dir + "/" + t.pre_file, &x.avant);
            else Avis("surface sans contenu de départ");
            cible_a[i.address] = (int)cibles.size();
            cibles.push_back(std::move(x));
        }

    FILE* journal_passes = paquet ? nullptr : fopen((dossier + "/surfaces.txt").c_str(), "w");
    std::vector<Passe> passes(k.frame.passes.size());
    std::vector<std::vector<uint32_t>> regs_de(k.frame.passes.size());
    std::vector<Plage64> ecrits;        // tampons écrits par le GPU, à restaurer
    std::vector<std::tuple<Etage*, uint32_t, Plage64>> lus;
    struct Plat { Etage* e; std::vector<uint32_t> ud, plat; };
    std::map<std::pair<uint32_t, int>, Plat> plats;
    std::set<uint32_t> par_gpu;
    std::map<Etage*, std::set<int>> cibles_de;
    std::map<Etage*, std::vector<std::set<int>>> images_de;
    std::map<uint64_t, std::pair<Attendu, std::vector<uint8_t>>> attendus;
    struct Acces { std::vector<Plage64> lit, ecrit; bool calcul, surface; };
    std::map<uint32_t, Acces> acces;
    std::vector<Plage64> sales;         // écrits depuis la dernière barrière
    std::set<int> cibles_sales, textures_ecrites;
    std::string groupe_avant;
    uint32_t groupe = 0, nbar = 0;
    size_t passes_dedans = 0, flats = 0, faux = 0;
    std::map<uint32_t, uint64_t> ops;
    for (auto& p : k.frame.passes) {
        k.Advance(p.index);
        passe_lue = p.index;
        Passe& o = passes[p.index];
        o.vs = o.ps = o.source = o.dest = -1;
        o.type = P_RIEN;
        auto& regs = regs_de[p.index];
        std::string err;
        if (!ps4gnm_capture::LoadRegs(k.dir, p.regs_file, &regs, &err)) return fprintf(stderr, "%s\n", err.c_str()), 1;
        std::vector<Plage64> lit, ecrit;
        std::set<int> clit, cecrit;
        std::string cle = p.type;
        RenderState rs;
        const bool dessin = p.type == "draw";
        if (p.skipped.find("surface copy") != std::string::npos || p.skipped.find("stencil copy") != std::string::npos) o.type = P_COPIE;
        else if (!p.skipped.empty()) { Avis("passe non rejouée : " + p.skipped); continue; }
        else o.type = dessin ? P_DESSIN : P_CALCUL;
        if (dessin) {
            DecodeRenderState(regs.data(), &rs);
            for (int i = 0; i < 8; i++) {
                const ColorTarget& ct = rs.color[i];
                if (!ct.enabled) continue;
                auto it = cible_a.find(ct.address);
                if (it == cible_a.end()) { Avis("cible de couleur inconnue"); continue; }
                cecrit.insert(it->second);
                cle += "|" + std::to_string(it->second);
                for (size_t m = 0; m < p.meta_cleared.size(); m++)
                    if (p.meta_cleared[m] == ct.cmask_address && ct.fast_clear) {
                        o.drapeaux |= F_EFFACE_COUL; o.efface_coul |= 1 << i;
                        if (i) Avis("effacement d'une cible autre que la première");
                        
                    }
            }
            if ((rs.ds.depth_test || rs.ds.stencil_test) && rs.depth.bound) {
                auto it = cible_a.find(rs.depth.z_read_address);
                if (it == cible_a.end()) Avis("cible de profondeur inconnue");
                else {
                    const DepthTarget& db = rs.depth;
                    if (db.stencil_read_address) stencil_a[db.stencil_read_address] = it->second;
                    cle += "|d" + std::to_string(it->second) + "." + std::to_string(db.base_slice);
                    const uint32_t dc = regs[0xA200];
                    bool meta = false;
                    for (uint64_t m : p.meta_cleared) meta |= m == db.htile_address && db.htile_enable;
                    if (meta || (db.depth_clear_enable && (dc >> 1 & 3) == 3)) o.drapeaux |= F_EFFACE_PROF, o.profondeur = db.depth_clear;
                    if (db.stencil_clear_enable) o.drapeaux |= F_EFFACE_STENCIL;
                    if (rs.ds.depth_write || rs.ds.stencil_test || o.drapeaux) cecrit.insert(it->second);
                    else clit.insert(it->second);
                }
            }
            if (rs.raster.prim != PrimitiveType::TriangleList && rs.raster.prim != PrimitiveType::QuadList) Avis("primitive " + std::to_string((int)rs.raster.prim));
            if (p.indexed) Utile(p.index_base + p.index_offset * (p.index_type == 1 ? 4 : 2), (uint64_t)p.count * (p.index_type == 1 ? 4 : 2));
            if (p.indirect_addr) Avis("dessin indirect");
        }
        for (int e2 = 0; e2 < (dessin ? 2 : 1); e2++) {
            const gcn_hw_stage hw = !dessin ? GCN_HW_CS : e2 ? GCN_HW_PS : GCN_HW_VS;
            uint64_t code;
            uint32_t ud[16];
            gcn_stage_from_regs(regs.data(), regs.size(), hw, &code, ud);
            if (!code || (e2 && p.stages.size() < 2)) continue;
            Etage* e = Trouver(hw, regs, &code, ud);
            if (!e) { o.type = P_RIEN; continue; }
            (e2 ? o.ps : o.vs) = (int16_t)e->num;
            if (e2) for (int x : cecrit) cibles_de[e].insert(x);
            images_de[e].resize(e->img.size());
            std::vector<uint32_t> plat(std::max(16u, e->info.flatbuf_size_dw)), plat2(plat.size());
            gcn_shader_build_flatbuf_tracked(e->sh, ud, Capture::Read, &k, plat.data(), plat.size(), Observe, nullptr);
            const auto& prog = e->sh->info.srt_info.program;
            for (size_t i = 0; i < prog.size();) { const int n = srt_taille(&prog[i]); if (n < 0) { ops[prog[i] | 0x80000000u]++; break; } ops[prog[i]]++; i += n; }
            memcpy(plat2.data(), ud, 64);
            const auto serre = srt_serrer(prog);
            srt_executer(serre.data(), (uint32_t)serre.size(), ud, plat2.data(), LireSrt);
            flats++;
            plats[{p.index, e2}] = {e, std::vector<uint32_t>(ud, ud + 16), plat2};
            if (memcmp(plat.data(), plat2.data(), plat.size() * 4)) faux++;
            o.mots_verif = o.mots_verif * 31 + (uint32_t)Empreinte(plat.data(), plat.size() * 4);
            for (uint32_t i = 0; i < e->buf.size(); i++) {
                const auto& b = e->buf[i];
                if (b.type == GCN_BUFFER_BDA_PAGETABLE)
                    for (size_t j = 0; j + 1 < plat.size(); j++) { // pointeurs que le shader déréférence lui-même
                        const uint64_t q = plat[j] | (uint64_t)(plat[j + 1] & 0xFF) << 32;
                        if (q >= kBase && k.Has(q, 4)) Utile(q, 4096);
                    }
                if (b.type != GCN_BUFFER_GUEST) {
                    if (b.type == GCN_BUFFER_GDS || b.type == GCN_BUFFER_SHARED_MEMORY) Avis("tampon de type " + std::to_string(b.type));
                    continue;
                }
                uint32_t v[4];
                if (!gcn_shader_fetch_buffer_sharp(e->sh, i, plat.data(), code, v)) continue;
                gcn_buffer_desc bd;
                gcn_decode_buffer(v, &bd);
                if (!bd.base_address || !bd.size_bytes) continue;
                if (bd.swizzle_enable) Avis("tampon entrelacé");
                if (bd.base_address & 15) e->decales |= 1u << i;
                if (bd.base_address & 255) e->decales256 |= 1u << std::min(i, 31u);
                if (e->taille_max.size() < e->buf.size()) e->taille_max.resize(e->buf.size()), e->pas.resize(e->buf.size());
                e->taille_max[i] = std::max(e->taille_max[i], bd.size_bytes);
                e->pas[i] = e->pas[i] && e->pas[i] != (int)bd.stride ? -1 : (int)bd.stride;
                if (bd.base_address & 3) Avis("tampon non aligné sur 4");
                const uint64_t n = std::min<uint64_t>(bd.size_bytes, 64 << 20);
                Utile(bd.base_address, n);
                (b.is_written ? ecrit : lit).push_back({bd.base_address, n});
                if (b.is_written) ecrits.push_back({bd.base_address, n});
                else lus.push_back({e, i, {bd.base_address, n}});
                if (b.is_written && !dessin && e->buf.size() >= 30) { // tissu : son résultat sur le Mac, pour juger celui de la console
                    std::vector<uint8_t> d(k.mem + (bd.base_address - kBase), k.mem + (bd.base_address - kBase) + n);
                    for (auto& r : k.recs) if (r.kind == 2 && r.pass == p.index) {
                        const uint64_t x = std::max(r.addr, bd.base_address), y = std::min(r.addr + r.size, bd.base_address + n);
                        if (x < y) memcpy(&d[x - bd.base_address], &k.flux[r.at + (x - r.addr)], y - x);
                    }
                    attendus[bd.base_address] = {Attendu{bd.base_address, (uint32_t)n, p.index, i, 0}, d};
                }
            }
            for (uint32_t i = 0; i < e->att.size(); i++) {
                uint32_t v[4];
                if (!gcn_shader_fetch_vertex_attrib_sharp(e->sh, i, ud, Capture::Read, &k, v)) continue;
                gcn_buffer_desc bd;
                gcn_decode_buffer(v, &bd);
                Utile(bd.base_address, bd.size_bytes);
                Utile((ud[e->att[i].sgpr_base] | (uint64_t)ud[e->att[i].sgpr_base + 1] << 32) + e->att[i].dword_offset * 4, 16);
                lit.push_back({bd.base_address, bd.size_bytes});
            }
            const auto image = [&](int i, uint8_t type, bool entier, bool stockage) {
                const auto& ib = e->img[i];
                uint32_t t[8] = {}, brut[8] = {};
                if (!gcn_shader_fetch_image_sharp(e->sh, i, plat.data(), t)) return;
                lecture((const Lecture*)&ib.sharp, plat.data(), brut);
                const int n = VueDe(brut, t, type, stockage, entier, ib.is_r128);
                if (n >= 0) images_de[e][i].insert(vues[n].cible ? (int)vues[n].index : -1);
                if (n < 0 || !vues[n].cible) return;
                (stockage ? cecrit : clit).insert((int)vues[n].index);
            };
            for (size_t u = 0; u < e->unites.size(); u++) {
                image(e->unites[u].image, e->types[u], e->entiers[u], false);
                if (e->unites[u].sampler >= 0) {
                    uint32_t s[4] = {};
                    gcn_shader_fetch_sampler_sharp(e->sh, e->unites[u].sampler, plat.data(), s);
                    SamplerDe(s, e->smp[e->unites[u].sampler].is_depth);
                }
            }
            for (int16_t i : e->stockage) image(i, 0, false, true);
        }
        if (o.type == P_COPIE) {
            // la copie lit T#/V# par ses données utilisateur ; les surfaces sont reconnues par leur adresse
            uint32_t ud[16]; uint64_t code;
            gcn_stage_from_regs(regs.data(), regs.size(), GCN_HW_CS, &code, ud);
            Etage* e = etages[o.vs];
            std::vector<uint32_t> plat(std::max(16u, e->info.flatbuf_size_dw));
            gcn_shader_build_flatbuf(e->sh, ud, Capture::Read, &k, plat.data(), plat.size());
            for (uint32_t i = 0; i < e->buf.size(); i++) {
                uint32_t v[4]; gcn_buffer_desc bd;
                if (e->buf[i].type != GCN_BUFFER_GUEST || !gcn_shader_fetch_buffer_sharp(e->sh, i, plat.data(), code, v)) continue;
                gcn_decode_buffer(v, &bd);
                auto it = cible_a.find(bd.base_address);
                printf("  copie %u : tampon %u 0x%llx + 0x%x %s -> %s\n", p.index, i, (unsigned long long)bd.base_address, bd.size_bytes, e->buf[i].is_written ? "écrit" : "lu",
                       it == cible_a.end() ? "pas une surface" : std::to_string(it->second).c_str());
                if (it != cible_a.end()) (e->buf[i].is_written ? o.dest : o.source) = (int16_t)it->second;
                static int derniere = -1; // la copie du stencil suit celle de la profondeur, vers la même surface
                if (it != cible_a.end() && e->buf[i].is_written) derniere = it->second;
                else if (e->buf[i].is_written && derniere >= 0) stencil_a[bd.base_address] = derniere;
            }
            ecrit.clear(); lit.clear();
            if (o.source < 0 || o.dest < 0) { o.type = P_RIEN; continue; }
            clit.insert(o.source); cecrit.insert(o.dest);
        }
        if (o.type == P_CALCUL) cle += " " + std::to_string(etages[o.vs]->info.pgm_hash); // un groupe par programme : une erreur du GPU le désigne
        bool bar = false;
        for (auto& s : sales) { for (auto& r : lit) bar |= r.first < s.first + s.second && s.first < r.first + r.second; for (auto& r : ecrit) bar |= r.first < s.first + s.second && s.first < r.first + r.second; }
        for (int x : clit) bar |= cibles_sales.count(x) && !cecrit.count(x);
        if (!dessin) for (int x : cecrit) bar |= cibles_sales.count(x) > 0;
        if (bar) { o.drapeaux |= F_BARRIERE; sales.clear(); cibles_sales.clear(); nbar++; }
        sales.insert(sales.end(), ecrit.begin(), ecrit.end());
        cibles_sales.insert(cecrit.begin(), cecrit.end());
        if (cle != groupe_avant || (!dessin && bar) || (!dessin && !cecrit.empty())) { groupe++; o.groupe_debut = 1; }
        groupe_avant = cle;
        o.groupe = groupe;
        passes_dedans++;
        acces[p.index] = {lit, ecrit, o.type == P_CALCUL, !cecrit.empty()};
        if (journal_passes) {
            fprintf(journal_passes, "%u %d %d g%u %s%s lit", p.index, o.vs, o.ps, groupe, dessin ? "dessin" : o.type == P_COPIE ? "copie" : "calcul", o.drapeaux & F_BARRIERE ? " B" : "");
            for (int x : clit) fprintf(journal_passes, " c%02d", x);
            fprintf(journal_passes, " ecrit");
            for (int x : cecrit) fprintf(journal_passes, " c%02d", x);
            fprintf(journal_passes, " n%u dim %u %u %u\n", p.count, p.dim[0], p.dim[1], p.dim[2]);
        }
    }
    {   // ce que chaque étage a vu, pour l'écriture de ses shaders
        std::sort(ecrits.begin(), ecrits.end());
        std::vector<Plage64> unis;
        for (auto& [a, n] : ecrits) if (!unis.empty() && a <= unis.back().first + unis.back().second) unis.back().second = std::max(unis.back().second, a + n - unis.back().first); else unis.push_back({a, n});
        for (auto& [e, i, q] : lus) {
            auto it = std::upper_bound(unis.begin(), unis.end(), Plage64{q.first + q.second - 1, ~0ull});
            e->par_gpu.resize(e->buf.size());
            if (it != unis.begin() && std::prev(it)->first + std::prev(it)->second > q.first) e->par_gpu[i] = 1;
        }
        for (auto& [q, a, n] : tables_lues) {
            auto it = std::upper_bound(unis.begin(), unis.end(), Plage64{a + n - 1, ~0ull});
            if (it != unis.begin() && std::prev(it)->first + std::prev(it)->second > a && par_gpu.insert(q).second && par_gpu.size() < 6) printf("  table lue dans un tampon écrit par le GPU : passe %u, 0x%llx + %llu\n", q, (unsigned long long)a, (unsigned long long)n);
        }
        printf("  %zu passes ont leurs tables dans un tampon écrit par le GPU\n", par_gpu.size());
        // Calculs dont rien ne lit le résultat dans l'image, ni un dessin, ni un calcul utile, ni une table
        for (auto& [q, a, n] : tables_lues) if (acces.count(q)) acces[q].lit.push_back({a, n});
        std::vector<Plage64> faits;
        for (auto& [q, x] : acces) {
            for (auto& r : x.lit) for (auto& w : faits) if (x.calcul && r.first < w.first + w.second && w.first < r.first + r.second) passes[q].drapeaux |= F_LIT_GPU;
            faits.insert(faits.end(), x.ecrit.begin(), x.ecrit.end());
        }
        std::map<uint64_t, uint64_t> besoin; // réunion des plages lues plus loin
        size_t inutiles = 0;
        std::map<int, std::array<size_t, 2>> par_etage;
        for (auto it = acces.rbegin(); it != acces.rend(); ++it) {
            const Acces& x = it->second;
            const auto lue = [&](const Plage64& w) { auto b = besoin.lower_bound(w.first + w.second); return b != besoin.begin() && std::prev(b)->second > w.first; };
            bool utile_ = !x.calcul || x.surface || x.ecrit.empty();
            for (auto& w : x.ecrit) utile_ |= lue(w);
            par_etage[passes[it->first].vs][!utile_ && x.calcul]++;
            if (!utile_) { passes[it->first].drapeaux |= F_INUTILE; inutiles++; continue; }
            for (auto& [a, n] : x.lit) {
                if (!n) continue;
                uint64_t d = a, f = a + n;
                auto b = besoin.upper_bound(f);
                while (b != besoin.begin() && std::prev(b)->second >= d) { --b; d = std::min(d, b->first), f = std::max(f, b->second); b = besoin.erase(b); }
                besoin[d] = f;
            }
        }
        printf("  %zu calculs sans lecteur dans l'image :", inutiles);
        for (auto& [e, n] : par_etage) if (n[1]) printf(" étage %d %zu sur %zu,", e, n[1], n[0] + n[1]);
        printf("\n");
        const auto reductible = [&](int c) { return c >= 0 && cibles[c].i.largeur == 1280 && cibles[c].i.hauteur == 720 && !cibles[c].i.stockage && cibles[c].mtl != 90 && cibles[c].mtl != 92; };
        for (size_t c = 0; c < cibles.size(); c++) if (reductible(c)) printf("  surface réductible %zu\n", c);
        for (auto& [e, l] : cibles_de) for (int c : l) (reductible(c) ? e->cible_reduite : e->cible_pleine) = true;
        for (auto& [e, l] : images_de) {
            e->img_plein.resize(e->img.size()), e->img_reduit.resize(e->img.size());
            for (size_t i = 0; i < l.size(); i++) for (int c : l[i]) (reductible(c) ? e->img_reduit : e->img_plein)[i] = 1;
        }
    }
    if (journal_passes) {
        for (size_t i = 0; i < cibles.size(); i++) fprintf(journal_passes, "# c%02zu 0x%llx %ux%ux%u dk%u mtl%u stockage%u\n", i, (unsigned long long)cibles[i].i.adresse, cibles[i].i.largeur, cibles[i].i.hauteur, cibles[i].i.couches, cibles[i].i.format, cibles[i].mtl, cibles[i].i.stockage);
        fclose(journal_passes);
    }
    printf("%zu passes, %zu étages, %u groupes, %u barrières, %zu textures, %zu surfaces, %zu vues, %zu samplers\n", passes_dedans, etages.size(), groupe, nbar, textures.size(), cibles.size(), vues.size(), samplers.size());
    printf("données aplaties : %zu, différentes de gcn-recompiler : %zu\nopérations SRT :", flats, faux);
    for (auto& [op, n] : ops) printf(" %s%u:%llu", op >> 31 ? "INCONNUE" : "", op & 0xFFFF, (unsigned long long)n);
    printf("\n");
    for (auto& [s, n] : avis) printf("  %d x %s\n", n, s.c_str());

    if (!paquet) {
        // tissu.txt : de quoi refaire le calcul sur le Mac, voir tissu.py
        if (FILE* f = fopen((dossier + "/tissu.txt").c_str(), "w")) {
            Capture k2;
            if (!k2.Open(a[2])) return 1;
            for (auto& [c, q] : plats) {
                Etage* e = q.e;
                if (e->buf.size() < 30 || e->info.sw_stage != GCN_SW_COMPUTE) continue;
                k2.Advance(c.first);
                VersGlsl(*e);
                std::vector<uint32_t> pl(q.plat);
                pl.resize(e->plat_mots);
                fprintf(f, "%u %d %zu", c.first, e->num, e->buf.size());
                std::string l;
                for (uint32_t i = 0; i < e->buf.size(); i++) {
                    uint32_t v[4]; gcn_buffer_desc bd{};
                    if (e->buf[i].type == GCN_BUFFER_GUEST && gcn_shader_fetch_buffer_sharp(e->sh, i, q.plat.data(), e->info.code_addr, v)) gcn_decode_buffer(v, &bd);
                    const Place& w = e->places[i];
                    if (w.sorte == PLACE_PLAT && bd.base_address) memcpy(&pl[w.debut], k2.mem + (bd.base_address - kBase), std::min<uint64_t>(w.mots * 4, bd.size_bytes));
                    l += " " + std::to_string(bd.base_address) + " " + std::to_string(bd.size_bytes) + " " + std::to_string(e->buf[i].buffer_slot) + " " + std::to_string(w.sorte) + " " + std::to_string(w.fente) + " " + std::to_string(e->buf[i].is_written);
                }
                fprintf(f, "%s %zu", l.c_str(), pl.size());
                for (uint32_t x : pl) fprintf(f, " %u", x);
                fprintf(f, "\n");
            }
            fclose(f);
        }
        // passes.txt : quelle passe utilise quel étage
        if (FILE* f = fopen((dossier + "/passes.txt").c_str(), "w")) {
            for (size_t i = 0; i < passes.size(); i++) if (passes[i].type != P_RIEN) fprintf(f, "%zu %d %d groupe %u\n", i, passes[i].vs, passes[i].ps, passes[i].groupe);
            fclose(f);
        }
        for (Etage* e : etages) {
            grouper = c > 4 && !atof(a[4]);
            VersGlsl(*e, c > 4 && !grouper ? atof(a[4]) : 1, grouper);
            if (grouper && !e->groupable) continue;
            if (!e->erreur.empty()) printf("étage %d : %s\n", e->num, e->erreur.c_str());
            char nom[64];
            snprintf(nom, sizeof nom, "/%04d.%s", e->num, e->info.sw_stage == GCN_SW_VERTEX ? "vert" : e->info.sw_stage == GCN_SW_FRAGMENT ? "frag" : "comp");
            std::vector<uint8_t> avant;
            if (ps4gnm_capture::ReadFile(dossier + nom, &avant) && avant.size() == e->glsl.size() && !memcmp(avant.data(), e->glsl.data(), avant.size())) continue;
            ps4gnm_capture::WriteFile(dossier + nom, e->glsl.data(), e->glsl.size());
        }
        return 0;
    }
    if (!strcmp(a[1], "shaders")) {
        FILE* f = fopen(a[4], "wb");
        if (!f) return perror(a[4]), 1;
        for (int j = 5; j < c; j++) {
            char d[256] = "", base[256] = "";
            uint32_t jeu = 0;
            echelle = 1;
            sscanf(a[j], "%u:%255[^:]:%f:%255s", &jeu, d, &echelle, base);
            grouper = !echelle;
            if (grouper) echelle = 1;
            std::vector<std::vector<uint8_t>> be;
            size_t code = 0, sans = 0, ecrits_ = 0;
            Etages(d, be, code, sans);
            for (size_t i = 0; i < be.size(); i++) {
                const Etage* e = etages[i];
                if (grouper && !e->groupable) continue;
                char nom[64];
                snprintf(nom, sizeof nom, "/%04d.%s", e->num, e->info.sw_stage == GCN_SW_VERTEX ? "vert" : e->info.sw_stage == GCN_SW_FRAGMENT ? "frag" : "comp");
                std::vector<uint8_t> x, y;
                if (*base && ps4gnm_capture::ReadFile(std::string(d) + nom, &x) && ps4gnm_capture::ReadFile(std::string(base) + nom, &y) && x == y) continue;
                Vider(f, B_JEU, jeu << 16 | i, be[i].data(), be[i].size(), true);
                ecrits_++;
            }
            printf("jeu %u, %s : %zu étages écrits, code %zu Kio, %zu étages sans code\n", jeu, d, ecrits_, code >> 10, sans);
        }
        size_t n = 0;
        for (auto& [x, q] : attendus) {
            std::vector<uint8_t> o;
            Mettre(o, &q.first, 1);
            Mettre(o, q.second.data(), q.second.size());
            Vider(f, B_ATTENDU, n++, o.data(), o.size(), true);
        }
        // les mêmes tables, lues avant tout calcul de l'image : ce que donnerait un processeur en avance sur le GPU
        std::vector<uint8_t> vu(kSpan / kPage16), pp;
        for (auto& r : k.recs) if (const uint64_t q = (r.addr - kBase) / kPage16; r.kind == 1 && !vu[q]) memcpy(k.mem + (r.addr - kBase), &k.flux[r.at], r.size), vu[q] = 1;
        size_t differents = 0;
        for (auto& [c, q] : plats) {
            if (!par_gpu.count(c.first)) continue;
            std::vector<uint32_t> tot(q.plat.size());
            memcpy(tot.data(), q.ud.data(), 64);
            const auto serre = srt_serrer(q.e->sh->info.srt_info.program);
            srt_executer(serre.data(), (uint32_t)serre.size(), q.ud.data(), tot.data(), LireSrt);
            uint32_t d = 0;
            for (size_t i = 0; i < tot.size(); i++) if (tot[i] != q.plat[i] && ++d && differents < 40) printf("  passe %u étage %d mot %zu : %08x trop tôt, %08x juste (%g, %g)\n", c.first, q.e->num, i, tot[i], q.plat[i], *(float*)&tot[i], *(float*)&q.plat[i]);
            differents += d > 0;
            const PlatPret h{c.first, (uint32_t)c.second, (uint32_t)q.plat.size(), d};
            Mettre(pp, &h, 1);
            Mettre(pp, q.plat.data(), q.plat.size());
        }
        printf("%zu étages de passes lisent des tables fausses quand le processeur est en avance\n", differents);
        Vider(f, B_PASSES, 0, passes.data(), passes.size() * sizeof(Passe), true); // remplace celles du paquet, qui ne disent pas les calculs sans lecteur
        Vider(f, B_PLATS, 0, pp.data(), pp.size(), true);
        printf("%zu résultats du tissu sur le Mac ; fichier %ld Kio\n", n, ftell(f) >> 10);
        return fclose(f);
    }
    return EcrirePaquet(a[4], a[5], dossier, passes, regs_de, ecrits);
}
