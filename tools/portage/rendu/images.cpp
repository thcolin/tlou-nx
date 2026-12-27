// Surfaces dessinées par le jeu, textures converties depuis sa mémoire, descripteurs.
#include <map>
#include "interne.h"
#include "ps4_gnm_resources.h"

// ---------------------------------------------------------------- tas d'images : blocs de 16 Mio, premier trou assez grand
struct Tas { DkMemBlock bloc; u32 taille; std::map<u32, u32> libres; int usage; };
static std::vector<Tas> tas;
static bool Loger(int usage, u32 n, Zone* z) {
    n = (n + 0xFFFF) & ~0xFFFFu; // 64 Kio : l'alignement d'une image comprimée est une grande page
    const u32 align = usage == U_SURFACES ? 0x20000 : 0x10000;
    for (size_t i = 0; i < tas.size(); i++) {
        if (tas[i].usage != usage || !tas[i].bloc) continue;
        for (auto& [at, m] : tas[i].libres) {
            const u32 d = (at + align - 1) & ~(align - 1);
            if (d + n > at + m) continue;
            const u32 fin = at + m, debut = at;
            tas[i].libres.erase(at);
            if (d > debut) tas[i].libres[debut] = d - debut;
            if (fin > d + n) tas[i].libres[d + n] = fin - d - n;
            *z = {(int)i, 0, d, n};
            return true;
        }
    }
    const u32 t = std::max<u32>(n, usage == U_TEXTURES ? 16 << 20 : 4 << 20);
    u8* c;
    DkGpuAddr g;
    DkMemBlock b = Allouer(usage, t, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image | (emulateur ? DkMemBlockFlags_CpuUncached : 0), &c, &g);
    if (!b) return false;
    size_t i = 0;
    while (i < tas.size() && tas[i].bloc) i++;
    if (i == tas.size()) tas.emplace_back();
    tas[i] = {b, t, {{0, t}}, usage};
    return Loger(usage, n, z);
}
static void RendreZone(Zone z) {
    if (z.tas < 0) return;
    auto& l = tas[z.tas].libres;
    auto it = l.emplace(z.at, z.n).first;
    if (auto s = std::next(it); s != l.end() && it->first + it->second == s->first) it->second += s->second, l.erase(s);
    if (it != l.begin()) if (auto p = std::prev(it); p->first + p->second == it->first) p->second += it->second, l.erase(it), it = p;
    if (it->second == tas[z.tas].taille) Rendre(tas[z.tas].usage, tas[z.tas].bloc), tas[z.tas].bloc = nullptr, l.clear();
}

// ---------------------------------------------------------------- formats
static u32 FormatDk(u32 mtl) {
    static const std::unordered_map<u32, u32> t = {
        {10, DkImageFormat_R8_Unorm}, {12, DkImageFormat_R8_Snorm}, {13, DkImageFormat_R8_Uint}, {20, DkImageFormat_R16_Unorm}, {22, DkImageFormat_R16_Snorm}, {23, DkImageFormat_R16_Uint}, {25, DkImageFormat_R16_Float},
        {30, DkImageFormat_RG8_Unorm}, {32, DkImageFormat_RG8_Snorm}, {53, DkImageFormat_R32_Uint}, {54, DkImageFormat_R32_Sint}, {55, DkImageFormat_R32_Float}, {60, DkImageFormat_RG16_Unorm}, {62, DkImageFormat_RG16_Snorm},
        {63, DkImageFormat_RG16_Uint}, {65, DkImageFormat_RG16_Float}, {70, DkImageFormat_RGBA8_Unorm}, {71, DkImageFormat_RGBA8_Unorm_sRGB}, {72, DkImageFormat_RGBA8_Snorm}, {73, DkImageFormat_RGBA8_Uint}, {80, DkImageFormat_BGRA8_Unorm},
        {81, DkImageFormat_BGRA8_Unorm_sRGB}, {90, DkImageFormat_RGB10A2_Unorm}, {91, DkImageFormat_RGB10A2_Uint}, {92, DkImageFormat_RG11B10_Float}, {93, DkImageFormat_E5BGR9_Float}, {103, DkImageFormat_RG32_Uint}, {105, DkImageFormat_RG32_Float},
        {110, DkImageFormat_RGBA16_Unorm}, {112, DkImageFormat_RGBA16_Snorm}, {113, DkImageFormat_RGBA16_Uint}, {115, DkImageFormat_RGBA16_Float}, {123, DkImageFormat_RGBA32_Uint}, {125, DkImageFormat_RGBA32_Float}, {130, DkImageFormat_RGBA_BC1},
        {131, DkImageFormat_RGBA_BC1_sRGB}, {132, DkImageFormat_RGBA_BC2}, {133, DkImageFormat_RGBA_BC2_sRGB}, {134, DkImageFormat_RGBA_BC3}, {135, DkImageFormat_RGBA_BC3_sRGB}, {140, DkImageFormat_R_BC4_Unorm}, {141, DkImageFormat_R_BC4_Snorm},
        {142, DkImageFormat_RG_BC5_Unorm}, {143, DkImageFormat_RG_BC5_Snorm}, {150, DkImageFormat_RGBA_BC6H_SF16_Float}, {151, DkImageFormat_RGBA_BC6H_UF16_Float}, {152, DkImageFormat_RGBA_BC7_Unorm}, {153, DkImageFormat_RGBA_BC7_Unorm_sRGB},
        {250, DkImageFormat_Z16}, {252, DkImageFormat_ZF32}, {260, DkImageFormat_ZF32_X24S8}};
    const auto it = t.find(mtl);
    if (it != t.end()) return it->second;
    NonGere("format Metal %u", mtl);
    return 0;
}
u32 FormatDeMetal(u32 mtl) { return FormatDk(mtl); }

// ---------------------------------------------------------------- descripteurs
constexpr u32 NIMAGES = 8192, NSAMPLERS = 1024;
DkGpuAddr gpu_images, gpu_samplers;
static DkImageDescriptor* di;
static DkSamplerDescriptor* ds;
static std::vector<u32> libres;
struct Cle { u32 t[8]; u32 type; bool operator==(const Cle& c) const { return !memcmp(this, &c, sizeof c); } };
struct HachCle { size_t operator()(const Cle& c) const { u64 h = 0x9E3779B97F4A7C15ull; for (u32 x : c.t) h = (h ^ x) * 0xD6E8FEB86659FD93ull, h ^= h >> 32; return h ^ c.type; } };
struct Lien { u32 desc; Surface* s; Texture* t; u32 generation, image; };
static std::unordered_map<Cle, Lien, HachCle> vues;
static std::unordered_map<u64, u32> samplers;
static u32 nsamplers, generation = 1, vue_nulle;
u32 generation_surfaces;                                    // change dès qu'une surface naît, meurt ou se refait
static u32 Descripteur(const DkImageView& v, bool stockage) {
    if (libres.empty()) { NonGere("plus de descripteur d'image"); return 0; }
    const u32 d = libres.back();
    libres.pop_back();
    dkImageDescriptorInitialize(&di[d], &v, stockage, false);
    return d;
}
static void Lacher(u32 d) { if (d) Differer([d] { libres.push_back(d); }); }

// ---------------------------------------------------------------- surfaces
static std::unordered_map<u64, std::unique_ptr<Surface>> surfaces;
static std::unordered_map<u64, u64> stencils;                  // adresse du stencil -> adresse de la profondeur
static std::unordered_map<u64, u32> vues_surfaces;             // descripteurs de VueSurface
Surface* SurfaceA(u64 a) {
    auto it = surfaces.find(a);
    if (it != surfaces.end()) return it->second.get();
    auto st = stencils.find(a);
    return st != stencils.end() && (it = surfaces.find(st->second)) != surfaces.end() ? it->second.get() : nullptr;
}
static void Oter(std::unique_ptr<Surface>& s) {
    generation_surfaces++;
    const Zone z = s->zone;
    Differer([z] { RendreZone(z); });
    if (auto it = vues_surfaces.find(s->adresse); it != vues_surfaces.end()) Lacher(it->second), vues_surfaces.erase(it);
    s.reset();
}
Surface* SurfacePour(u64 a, u32 l, u32 h, u32 couches, u32 format, bool profondeur, bool stockage) {
    auto& c = surfaces[a];
    if (c && c->l == l && c->h == h && c->format == format && c->couches >= couches && (!stockage || c->stockage)) return c.get();
    if (!format || !l || !h) return nullptr;
    auto n = std::make_unique<Surface>();
    Surface& s = *n;
    s.adresse = a, s.l = l, s.h = h, s.couches = c && c->l == l ? std::max(couches, c->couches) : couches, s.format = format;
    s.profondeur = profondeur, s.stockage = stockage || (c && c->l == l && c->stockage), s.generation = ++generation, generation_surfaces++;
    s.ech = !s.stockage && l == 1280 && h == 720 ? reglages[R_ECHELLE].valeur / 1000.f : profondeur && format == DkImageFormat_Z16 && l >= 2048 && reglages[R_OMBRES].valeur == 0 ? 0.5f : 1.f;
    s.rl = (u32)(l * s.ech), s.rh = (u32)(h * s.ech);
    DkImageLayoutMaker m;
    dkImageLayoutMakerDefaults(&m, dev);
    m.type = s.couches > 1 ? DkImageType_2DArray : DkImageType_2D;
    m.flags = DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine | (s.stockage ? DkImageFlags_UsageLoadStore : 0) | (reglages[R_COMPRESSION].valeur && !s.stockage ? DkImageFlags_HwCompression : 0);
    m.format = (DkImageFormat)format;
    m.dimensions[0] = s.rl, m.dimensions[1] = s.rh, m.dimensions[2] = s.couches > 1 ? s.couches : 0;
    DkImageLayout la;
    dkImageLayoutInitialize(&la, &m);
    Trace("surface %lx %ux%ux%u format %u ech %.2f %s%s %lu Kio", a, s.rl, s.rh, s.couches, format, s.ech, profondeur ? "z " : "", s.stockage ? "rw" : "", dkImageLayoutGetSize(&la) >> 10);
    if (!Loger(U_SURFACES, (u32)dkImageLayoutGetSize(&la), &s.zone)) { NonGere("surface sans mémoire"); return nullptr; }
    dkImageInitialize(&s.image, &la, tas[s.zone.tas].bloc, s.zone.at);
    if (c) {
        if (c->l == l && c->h == h && c->seq) { // une couche ou un usage de plus : le contenu suit
            Barriere(true);
            const u32 k = std::min(c->couches, s.couches);
            for (u32 i = 0; i < k; i++) {
                const DkImageView x = VueCible(c.get(), i), y = VueCible(&s, i);
                const DkImageRect rx{0, 0, 0, c->rl, c->rh, 1}, ry{0, 0, 0, s.rl, s.rh, 1};
                if (c->rl == s.rl && c->rh == s.rh && c->format == s.format) dkCmdBufCopyImage(cmd, &x, &rx, &y, &ry, 0);
                else if (!profondeur) dkCmdBufBlitImage(cmd, &x, &rx, &y, &ry, DkBlitFlag_FilterLinear, 0);
            }
            Barriere(true);
            s.seq = c->seq;
            memcpy(s.meta, c->meta, sizeof s.meta);
        }
        s.stencil = c->stencil;
        Oter(c);
        Oublier();
    }
    c = std::move(n);
    return c.get();
}
DkImageView VueCible(Surface* s, u32 couche) {
    DkImageView v;
    dkImageViewDefaults(&v, &s->image);
    if (s->couches > 1) v.type = DkImageType_2DArray, v.layerOffset = couche, v.layerCount = 1;
    return v;
}
u32 VueSurface(Surface* s) {
    u32& d = vues_surfaces[s->adresse];
    if (!d) { DkImageView v; dkImageViewDefaults(&v, &s->image); d = Descripteur(v, false); }
    return d;
}
void NoterStencil(Surface* s, u64 a) { if (a && s->stencil != a) s->stencil = a, stencils[a] = s->adresse; }
void CopieDeSurface(Surface* de, Surface* vers) {
    Trace("COPIEE surface 0x%lx %ux%u f%u vers 0x%lx %ux%u f%u", de->adresse, de->rl, de->rh, de->format, vers->adresse, vers->rl, vers->rh, vers->format);
    Barriere(true);
    const DkImageView a = VueCible(de, 0), b = VueCible(vers, 0);
    const DkImageRect r{0, 0, 0, de->rl, de->rh, 1};
    if (de->rl == vers->rl && de->rh == vers->rh) dkCmdBufCopyImage(cmd, &a, &r, &b, &r, 0);
    else NonGere("copie de surface d'une autre taille");
    vers->seq = ++seq_ecriture;
    Barriere(true);
}

// ---------------------------------------------------------------- textures
static std::unordered_map<Cle, std::unique_ptr<Texture>, HachCle> textures;
static u64 octets_textures;
static u32 generation_textures = 1;                         // change quand une texture naît ou part
static u32 Empreinte(u64 a, u32 n) { // une ligne de cache tous les 1/32 : voit un remplacement, pas une retouche d'un texel
    u64 h = n;
    const u32 pas = std::max(64u, n / 32) & ~63u;
    for (u32 o = 0; o + 64 <= n; o += pas) {
        const u64* p = (const u64*)Cpu(a + o);
        if (!p) continue;
        for (int i = 0; i < 8; i++) h = (h ^ p[i]) * 0xD6E8FEB86659FD93ull, h ^= h >> 32;
    }
    return (u32)(h ^ h >> 32);
}
static bool Envoyer(Texture& t, const ps4gnm::ImageDesc& im, const ps4gnm::SurfaceDesc& sd, const ps4gnm::SurfaceLayout& sl) {
    Poste poste(P_TEXTURES);
    const u64 t0 = armGetSystemTick();
    const u8* pave = nullptr;
    std::vector<u8> recolle;
    if (Contigu(im.address, sl.total_size)) pave = Cpu(im.address);
    else { recolle.resize(sl.total_size); for (u32 o = 0; o < sl.total_size;) { const u32 k = std::min<u32>(sl.total_size - o, (1u << BLOC) - ((im.address + o) & ((1u << BLOC) - 1))); if (const u8* p = Cpu(im.address + o)) memcpy(&recolle[o], p, k); o += k; } pave = recolle.data(); }
    static std::vector<u8> lin;
    if (lin.size() < sl.total_size) lin.resize(sl.total_size);
    if (!ps4gnm::DetileSurface(sd, sl, pave, sl.total_size, lin.data(), lin.size(), 0, ~0u, true)) { NonGere("pavage de texture"); return false; }
    const bool vol = im.type == ps4gnm::ImageType::Color3D;
    const u32 bw = im.pixel.block_width, bpe = im.pixel.bytes_per_block;
    for (u32 m = t.saut; m < im.num_levels; m++) {
        const u32 w = std::max(1u, im.width >> m), h = std::max(1u, im.height >> m), bx = (w + bw - 1) / bw, by = (h + bw - 1) / bw, nz = vol ? std::max(1u, im.depth >> m) : im.num_layers;
        const ps4gnm::MipLayout& ml = sl.mips[m];
        if (emulateur && vol && im.num_levels == 1 && !(bx * bpe & 63)) { // Ryujinx ne copie pas dans une image 3D : le processeur l'écrit, tranche par tranche
            u8* d = (u8*)dkMemBlockGetCpuAddr(tas[t.zone.tas].bloc) + t.zone.at;
            const u32 lo = bx * bpe, gobs = lo / 64;
            for (u32 z = 0; z < nz; z++) for (u32 y = 0; y < by; y++) for (u32 x = 0; x < lo; x++)
                d[((z * ((by + 7) / 8) + y / 8) * gobs + x / 64) * 512 + ((x & 32) << 3 | (y & 6) << 5 | (x & 16) << 1 | (y & 1) << 4 | (x & 15))] = lin[ml.offset + ((u64)z * ml.height + y) * ml.pitch * bpe + x];
            continue;
        }
        const u32 pas = vol ? nz : 1;                        // un réseau part couche par couche : l'anneau reste petit
        for (u32 z = 0; z < nz; z += pas) {
            const Tranche o = Prendre(bx * by * bpe * pas, 512);
            for (u32 k = 0; k < pas; k++) for (u32 y = 0; y < by; y++) memcpy(o.cpu + (k * by + y) * bx * bpe, &lin[ml.offset + ((u64)(z + k) * ml.height + y) * ml.pitch * bpe], bx * bpe);
            DkImageView v;
            dkImageViewDefaults(&v, &t.image);
            v.mipLevelOffset = m - t.saut, v.mipLevelCount = 1;
            const DkCopyBuf s{o.gpu, 0, 0};
            const DkImageRect r{0, 0, z, w, h, pas};
            if (!Muet(16, mes.textures_neuves)) dkCmdBufCopyBufferToImage(cmd, &s, &v, &r, 0);
        }
    }
    Barriere(true);
    mes.textures_ms += Ms(armGetSystemTick() - t0);
    return true;
}
static Texture* TextureDe(const ps4gnm::ImageDesc& im) {
    Cle c{{(u32)(im.address >> 8), im.raw_dfmt | im.raw_nfmt << 8, im.width, im.height, im.depth, im.num_levels | im.num_layers << 16, (u32)im.tile_mode, im.pitch}, 100};
    auto& t = textures[c];
    const u32 image = (u32)mes.images;
    if (t && (image - t->verifie < 8 || t->derniere == image)) { t->derniere = image; return t.get(); }
    const ps4gnm::SurfaceDesc sd = im.ToSurfaceDesc(false);
    ps4gnm::SurfaceLayout sl;
    if (!ps4gnm::ComputeSurfaceLayout(sd, &sl) || !Cpu(im.address)) { NonGere(Cpu(im.address) ? "disposition de texture" : "texture hors de la mémoire placée"); if (t) return t.get(); (generation_textures++, textures.erase(c)); return nullptr; }
    Poste poste(P_TEXTURES);
    const u32 e = Empreinte(im.address, sl.total_size);
    if (t) {
        t->verifie = t->derniere = image;
        if (t->empreinte != e) t->empreinte = e, mes.textures_changees++, Envoyer(*t, im, sd, sl);
        return t.get();
    }
    const u32 f = FormatDk(im.pixel.mtl_format);
    if (!f) { (generation_textures++, textures.erase(c)); return nullptr; }
    t = std::make_unique<Texture>();
    generation_textures++;
    const bool vol = im.type == ps4gnm::ImageType::Color3D;
    DkImageLayout la;
    const u64 budget = (u64)reglages[R_TEXTURES_MIO].valeur << 20;
    for (u32 k = 0;; k++) {
        DkImageLayoutMaker m;
        dkImageLayoutMakerDefaults(&m, dev);
        m.type = vol ? DkImageType_3D : im.num_layers > 1 ? DkImageType_2DArray : DkImageType_2D;
        m.format = (DkImageFormat)f;
        m.dimensions[0] = std::max(1u, im.width >> k), m.dimensions[1] = std::max(1u, im.height >> k), m.dimensions[2] = vol ? im.depth : im.num_layers > 1 ? im.num_layers : 0;
        m.mipLevels = im.num_levels - k;
        if (emulateur && vol) m.flags = DkImageFlags_CustomTileSize, m.tileSize = DkTileSize_OneGob; // Ryujinx ne sait pas les autres
        dkImageLayoutInitialize(&la, &m);
        t->saut = k;
        // Plus le budget est entamé, plus petite est la texture qui perd ses niveaux fins : 1024 à 60 %, 512 à 80 %, 256 au-delà
        const u64 apres = octets_textures + dkImageLayoutGetSize(&la);
        const u32 cote = std::max(im.width, im.height) >> k, garde = apres < budget * 6 / 10 ? ~0u : apres < budget * 8 / 10 ? 1024 : apres < budget ? 512 : 256;
        if (vol || im.num_levels <= k + 1 || cote < garde) break;
        if (k == 2) break;
    }
    if (t->saut) mes.textures_reduites++;
    if (!Loger(U_TEXTURES, (u32)dkImageLayoutGetSize(&la), &t->zone)) { NonGere("texture sans mémoire"); (generation_textures++, textures.erase(c)); return nullptr; }
    dkImageInitialize(&t->image, &la, tas[t->zone.tas].bloc, t->zone.at);
    t->adresse = im.address, t->octets = sl.total_size, t->empreinte = e, t->verifie = t->derniere = image, t->generation = ++generation, t->niveaux = im.num_levels;
    octets_textures += t->zone.n;
    Trace("texture %lx %ux%u saut %u format %u tas %d +%x %x", im.address, im.width, im.height, t->saut, f, t->zone.tas, t->zone.at, t->zone.n);
    mes.textures_neuves++;
    Envoyer(*t, im, sd, sl);
    return t.get();
}

// ---------------------------------------------------------------- vues
static const DkImageSwizzle voies[8] = {DkImageSwizzle_Zero, DkImageSwizzle_One, DkImageSwizzle_Zero, DkImageSwizzle_Zero, DkImageSwizzle_Red, DkImageSwizzle_Green, DkImageSwizzle_Blue, DkImageSwizzle_Alpha};
static u32 VueDe(const u32 t[8], u32 type, bool ecrite, Surface** sortie, float* ech) {
    Cle c;
    memcpy(c.t, t, 32);
    c.type = type | ecrite << 4;
    const u64 adresse = AdresseImage(t);
    Surface* s = SurfaceA(adresse);
    auto it = vues.find(c);
    if (it != vues.end()) {
        Lien& v = it->second;
        const bool bonne = v.s ? v.s == s && s->generation == v.generation && (!ecrite || s->stockage) : !(s && s->seq) && v.t && mes.images - v.t->verifie < 8;
        if (bonne) { v.image = (u32)mes.images; if (v.t) v.t->derniere = (u32)mes.images; if (sortie) *sortie = v.s; if (ech) *ech = v.s ? v.s->ech : 1; return v.desc; }
    }
    ps4gnm::ImageDesc im;
    if (!ps4gnm::DecodeImage(t, 8, &im) || !im.valid || !im.address) return 0;
    if (ecrite) {
        s = SurfacePour(adresse, im.width, im.height, std::max(1u, im.num_layers), FormatDk(im.pixel.mtl_format), false, true);
        if (!s) return 0;
    } else if (s && s->seq && (s->l != im.width || s->h != im.height)) {
        NonGere("surface %ux%u lue comme %ux%u", s->l, s->h, im.width, im.height);
        s = nullptr;
    } else if (s && !s->seq) s = nullptr;
    Lien n{0, s, nullptr, 0, (u32)mes.images};
    DkImageView v;
    if (s) {
        n.generation = s->generation;
        dkImageViewDefaults(&v, &s->image);
        if (!s->profondeur) v.format = (DkImageFormat)FormatDk(im.pixel.mtl_format);
        else if (s->stencil == adresse) v.dsSource = DkDsSource_Stencil;
        v.type = type == 3 ? DkImageType_2DArray : type == 2 ? DkImageType_Cubemap : DkImageType_2D;
    } else {
        n.t = TextureDe(im);
        if (!n.t) return 0;
        n.generation = n.t->generation;
        dkImageViewDefaults(&v, &n.t->image);
        v.type = type == 1 ? DkImageType_3D : type == 2 ? DkImageType_Cubemap : type == 3 ? DkImageType_2DArray : DkImageType_2D;
        const u32 base = std::max(im.base_level, n.t->saut), fin = std::min(im.base_level + im.NumViewLevels(), n.t->niveaux);
        v.mipLevelOffset = std::min(base, n.t->niveaux - 1) - n.t->saut, v.mipLevelCount = fin > base ? fin - base : 1;
    }
    if (type == 0 || type == 3) v.layerOffset = im.base_array, v.layerCount = type == 3 ? std::max(1u, im.NumViewLayers(true)) : 1;
    if (!ecrite) for (int i = 0; i < 4; i++) v.swizzle[i] = voies[(u32)im.view_swizzle[i] & 7];
    if (it != vues.end()) {
        if (it->second.t && it->second.t == n.t && it->second.generation == n.generation) n.desc = it->second.desc; // texture seulement revérifiée
        else Lacher(it->second.desc);
    }
    if (!n.desc) n.desc = Descripteur(v, ecrite);
    Trace("vue %u %s %lx %ux%ux%u type %d format %d couche %u+%u niveau %u+%u", n.desc, s ? "surface" : "texture", adresse, im.width, im.height, im.depth, (int)v.type, (int)v.format, v.layerOffset, v.layerCount, v.mipLevelOffset, v.mipLevelCount);
    vues[c] = n;
    if (sortie) *sortie = s;
    if (ech) *ech = s ? s->ech : 1;
    return n.desc;
}
struct VueVue { u32 t[8], type, image, generation, desc; float ech; Surface* s; };
DkResHandle VueLue(const u32 t[8], const Unite& u, float* echelle, bool* attendre) {
    static VueVue memo[2048];
    VueVue& m = memo[(t[0] ^ t[0] >> 9 ^ t[3] ^ t[1] >> 20 ^ u.type) & 2047];
    if (m.image != (u32)mes.images + 1 || m.generation != generation_surfaces || m.type != u.type || memcmp(m.t, t, 32)) {
        Surface* s = nullptr;
        float e = 1;
        const u32 d = VueDe(t, u.type, false, &s, &e);
        if (!s && SurfaceA(AdresseImage(t))) { *echelle = e; return d ? d : vue_nulle; } // surface encore jamais dessinée : à revoir
        memcpy(m.t, t, 32);
        m.type = u.type, m.image = (u32)mes.images + 1, m.generation = generation_surfaces, m.desc = d ? d : vue_nulle, m.ech = e, m.s = s;
    }
    if (m.s && m.s->seq > seq_barriere) *attendre = true;
    *echelle = m.ech;
    return m.desc;
}
DkResHandle VueEcrite(const u32 t[8], Surface** s) { const u32 d = VueDe(t, 0, true, s, nullptr); return d ? d : vue_nulle; }

static u32 SamplerNeuf(const u32 s[4], bool compare);
u32 SamplerDe(const u32 s[4], bool compare) {
    static struct { u32 s[4], cle, n; } memo[256];
    auto& m = memo[(s[0] ^ s[0] >> 8 ^ s[1] ^ s[2] >> 20 ^ s[3]) & 255];
    if (m.cle != 1u + compare || memcmp(m.s, s, 16)) memcpy(m.s, s, 16), m.cle = 1u + compare, m.n = SamplerNeuf(s, compare);
    return m.n;
}
static u32 SamplerNeuf(const u32 s[4], bool compare) {
    u64 h = compare;
    for (int i = 0; i < 4; i++) h = (h ^ s[i]) * 0xD6E8FEB86659FD93ull, h ^= h >> 32;
    auto [it, neuf] = samplers.emplace(h, 0);
    if (!neuf) return it->second;
    if (nsamplers == NSAMPLERS) { NonGere("plus de descripteur de sampler"); return 0; }
    ps4gnm::SamplerDesc d;
    ps4gnm::DecodeSampler(s, &d);
    const auto enroule = [](ps4gnm::ClampMode m) {
        switch (m) {
        case ps4gnm::ClampMode::Wrap: return DkWrapMode_Repeat;
        case ps4gnm::ClampMode::Mirror: return DkWrapMode_MirroredRepeat;
        case ps4gnm::ClampMode::MirrorOnceLastTexel: return DkWrapMode_MirrorClampToEdge;
        case ps4gnm::ClampMode::ClampBorder: return DkWrapMode_ClampToBorder;
        default: return DkWrapMode_ClampToEdge;
        }
    };
    DkSampler o;
    dkSamplerDefaults(&o);
    o.wrapMode[0] = enroule(d.clamp_x), o.wrapMode[1] = enroule(d.clamp_y), o.wrapMode[2] = enroule(d.clamp_z);
    o.minFilter = (int)d.min_filter & 1 ? DkFilter_Linear : DkFilter_Nearest, o.magFilter = (int)d.mag_filter & 1 ? DkFilter_Linear : DkFilter_Nearest;
    o.mipFilter = d.mip_filter == ps4gnm::MipFilter::None ? DkMipFilter_None : d.mip_filter == ps4gnm::MipFilter::Linear ? DkMipFilter_Linear : DkMipFilter_Nearest;
    o.lodClampMin = d.min_lod, o.lodClampMax = d.max_lod, o.lodBias = d.lod_bias;
    o.maxAnisotropy = emulateur ? 1.f : std::min(std::max(1.f, d.max_anisotropy), 4.f); // Ryujinx rend NaN avec l'anisotropie
    o.compareEnable = compare, o.compareOp = (DkCompareOp)(d.depth_compare + 1);
    const u32 b = (u32)d.border_color_type;
    for (int i = 0; i < 4; i++) o.borderColor[i].value_f = b == 2 ? 1.f : b == 1 && i == 3 ? 1.f : 0.f;
    dkSamplerDescriptorInitialize(&ds[nsamplers], &o);
    return it->second = nsamplers++;
}

void ImagesEcrites(u64 a, u64 n) {
    struct Plage { u64 a, fin, plus_loin; Texture* t; };       // plus_loin : plus grande fin jusqu'ici
    static std::vector<Plage> l;
    static u32 vu;
    if (vu != generation_textures) {
        vu = generation_textures;
        l.clear();
        for (auto& [c, t] : textures) if (t) l.push_back({t->adresse, t->adresse + t->octets, 0, t.get()});
        std::sort(l.begin(), l.end(), [](auto& x, auto& y) { return x.a < y.a; });
        u64 m = 0;
        for (auto& p : l) p.plus_loin = m = std::max(m, p.fin);
    }
    for (auto it = std::lower_bound(l.begin(), l.end(), a + n, [](auto& p, u64 v) { return p.a < v; }); it != l.begin() && (--it)->plus_loin > a;)
        if (it->fin > a) it->t->verifie = (u32)mes.images - 100, generation_surfaces++;
}
void ImageSuivante() {
    static int avant[4] = {-1};
    const int ici[4] = {reglages[R_ECHELLE].valeur, reglages[R_OMBRES].valeur, reglages[R_COMPRESSION].valeur, 0};
    if (avant[0] >= 0 && memcmp(avant, ici, sizeof ici)) { for (auto& [a, s] : surfaces) if (s) Oter(s); surfaces.clear(); Oublier(); }
    memcpy(avant, ici, sizeof ici);
    const u64 budget = (u64)reglages[R_TEXTURES_MIO].valeur << 20;
    if (octets_textures > budget) { // les plus anciennes sortent, jamais celles des trois dernières images
        std::vector<std::pair<u32, Cle>> l;
        for (auto& [c, t] : textures) if (t && mes.images - t->derniere > 3) l.push_back({t->derniere, c});
        std::sort(l.begin(), l.end(), [](auto& x, auto& y) { return x.first < y.first; });
        for (auto& [i, c] : l) {
            if (octets_textures <= budget) break;
            auto it = textures.find(c);
            for (auto v = vues.begin(); v != vues.end();) if (v->second.t == it->second.get()) Lacher(v->second.desc), v = vues.erase(v); else ++v;
            const Zone z = it->second->zone;
            octets_textures -= z.n;
            Differer([z] { RendreZone(z); });
            textures.erase(it), generation_textures++;
            mes.textures_sorties++;
        }
    }
    if (mes.images % 64 == 0) for (auto v = vues.begin(); v != vues.end();) if (mes.images - v->second.image > 120) Lacher(v->second.desc), v = vues.erase(v); else ++v;
}

void OuvrirImages() {
    u8* c;
    DkGpuAddr g;
    Allouer(U_DIVERS, NIMAGES * sizeof(DkImageDescriptor) + NSAMPLERS * sizeof(DkSamplerDescriptor), DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, &c, &g);
    di = (DkImageDescriptor*)c, ds = (DkSamplerDescriptor*)(c + NIMAGES * sizeof(DkImageDescriptor));
    gpu_images = g, gpu_samplers = g + NIMAGES * sizeof(DkImageDescriptor);
    for (u32 i = NIMAGES - 1; i > 0; i--) libres.push_back(i);
    const u32 lineaire[4] = {2u | 2u << 3 | 2u << 6, 0xFFFu << 12, 1u << 20 | 1u << 22, 0}; // bords tenus, bilinéaire
    SamplerDe(lineaire, false);
    static Zone z;
    static DkImage blanche;
    DkImageLayoutMaker m;
    dkImageLayoutMakerDefaults(&m, dev);
    m.format = DkImageFormat_RGBA8_Unorm, m.dimensions[0] = m.dimensions[1] = 4;
    DkImageLayout la;
    dkImageLayoutInitialize(&la, &m);
    Loger(U_TEXTURES, (u32)dkImageLayoutGetSize(&la), &z);
    dkImageInitialize(&blanche, &la, tas[z.tas].bloc, z.at);
    const Tranche o = Prendre(64, 512);
    memset(o.cpu, 0, 64);
    DkImageView v;
    dkImageViewDefaults(&v, &blanche);
    const DkCopyBuf s{o.gpu, 0, 0};
    const DkImageRect r{0, 0, 0, 4, 4, 1};
    dkCmdBufCopyBufferToImage(cmd, &s, &v, &r, 0);
    Barriere(true);
    vue_nulle = Descripteur(v, false);
}
