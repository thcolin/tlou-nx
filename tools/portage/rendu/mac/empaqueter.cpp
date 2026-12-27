// Une suite d'images capturée (capturer.sh, PS4_TLOU_FLUX=10) -> les shaders qu'elle demande, puis le fichier à rejouer.
// Usage : empaqueter glsl  <flux> <dossier>            un GLSL par étage, à compiler par UAM ; lot/ pour les calculs regroupés
//         empaqueter pack  <flux> <dossier> <sortie>   les étages compilés, lus par la bibliothèque de rendu
//         <flux> peut aussi être un dossier de fichiers .gcn, les étages que le rendu a compilés sur place (rendu_repli)
//         empaqueter suite <flux> <sortie>             les appels du jeu et la mémoire qu'ils lisent, lus par suite/principal.cpp
#include <dirent.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <zlib.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include "../commun/glsl.h"
#include "ps4_gnm_capture.h"

extern "C" { // appelés par ps4_gnm_resources.mm, sans objet ici
int sceKernelIsNeoMode(void) { return 0; }
void ps4_gnm_hitch_note_upload(double) {}
void ps4_hitch_add_ns(int, uint64_t) {}
uint64_t ps4_hitch_now_ns(void) { return 0; }
}
constexpr uint64_t kBase = 0x1000000000ull, kSpan = 0x200000000ull, kPage = 16384;
struct Rec { uint32_t kind, pass, size; uint64_t addr; size_t at; };
static std::vector<uint8_t> flux;
static std::vector<Rec> recs;
static uint8_t* mem;
static std::vector<uint8_t> present_(kSpan / kPage);
static bool A(uint64_t a, uint64_t n) {
    if (a < kBase || a + n > kBase + kSpan) return false;
    for (uint64_t p = (a - kBase) / kPage; p <= (a - kBase + n - 1) / kPage; p++) if (!present_[p]) return false;
    return true;
}
static bool Lire(void*, uint64_t a, void* d, uint64_t n) { if (!n || !A(a, n)) return false; memcpy(d, mem + (a - kBase), n); return true; }

static gcn_profile prof;
static std::vector<Etage*> etages;
static std::map<std::pair<int, uint64_t>, std::vector<Etage*>> cache;
static std::map<std::string, int> avis;
static Etage* Trouver(gcn_hw_stage hw, const std::vector<uint32_t>& regs) {
    const gcn_sw_stage sw = hw == GCN_HW_VS ? GCN_SW_VERTEX : hw == GCN_HW_PS ? GCN_SW_FRAGMENT : GCN_SW_COMPUTE;
    gcn_runtime_info rt;
    memset(&rt, 0, sizeof rt);
    gcn_runtime_info_from_regs(regs.data(), regs.size(), hw, sw, &prof, &rt);
    rt.vs_sw.tess_emulated_primitive = false;
    if (hw == GCN_HW_PS) rt.fs.num_samples = 1;
    uint64_t code;
    uint32_t ud[16];
    gcn_stage_from_regs(regs.data(), regs.size(), hw, &code, ud);
    if (!code) return nullptr;
    auto& l = cache[{hw, code}];
    Etage* e = nullptr;
    for (Etage* x : l) if (gcn_shader_is_compatible(x->sh, ud, &rt, Lire, nullptr)) { e = x; break; }
    if (!e) {
        e = new Etage;
        gcn_compile_desc d{};
        d.hw_stage = hw, d.sw_stage = sw, d.code_addr = code, d.runtime = &rt, d.profile = &prof, d.read_guest = Lire;
        memcpy(d.user_data, ud, 64);
        char msg[512] = "";
        if (gcn_compile(&d, &e->sh, msg, sizeof msg) != GCN_OK) { avis[std::string("étage non traduit : ") + msg]++; return nullptr; }
        Lister(*e);
        e->taille_max.resize(e->buf.size()), e->pas.resize(e->buf.size());
        e->num = (int)etages.size();
        etages.push_back(e);
        l.push_back(e);
    }
    std::vector<uint32_t> plat(std::max(16u, e->info.flatbuf_size_dw));
    gcn_shader_build_flatbuf(e->sh, ud, Lire, nullptr, plat.data(), plat.size());
    for (uint32_t i = 0; i < e->buf.size(); i++) {
        uint32_t v[4];
        gcn_buffer_desc bd;
        if (e->buf[i].type != GCN_BUFFER_GUEST || !gcn_shader_fetch_buffer_sharp(e->sh, i, plat.data(), code, v)) continue;
        gcn_decode_buffer(v, &bd);
        if (!bd.base_address || !bd.size_bytes) continue;
        e->taille_max[i] = std::max(e->taille_max[i], bd.size_bytes);
        e->pas[i] = (int)bd.stride;
    }
    return e;
}
static std::string Nom(const Etage* e) { char n[32]; snprintf(n, sizeof n, "/%04d.%s", e->num, e->info.sw_stage == GCN_SW_VERTEX ? "vert" : e->info.sw_stage == GCN_SW_FRAGMENT ? "frag" : "comp"); return n; }
static void Ecrire(const std::string& f, const std::string& s) {
    std::vector<uint8_t> x;
    if (ps4gnm_capture::ReadFile(f, &x) && x.size() == s.size() && !memcmp(x.data(), s.data(), s.size())) return; // sinon UAM recompile pour rien
    ps4gnm_capture::WriteFile(f, s.data(), s.size());
}

static int Suite(const char* sortie) {
    // chaque appel est précédé de la mémoire que ses passes ont lue : les pages gardées après lui dans la capture
    FILE* f = fopen(sortie, "wb");
    if (!f) return perror(sortie), 1;
    const auto bloc = [&](uint32_t type, uint64_t a, const void* p, size_t n, bool serrer) {
        std::vector<uint8_t> z;
        uLongf m = 0;
        if (serrer) { z.resize(m = compressBound(n)); compress2(z.data(), &m, (const Bytef*)p, n, 6); if (m >= n) m = 0; }
        const uint64_t t[4] = {type, a, n, m ? m : n};
        fwrite(t, 1, sizeof t, f);
        fwrite(m ? z.data() : p, 1, t[3], f);
    };
    std::vector<uint64_t> blocs;
    for (auto& r : recs) if (r.kind == 1) blocs.push_back(r.addr >> 21);
    std::sort(blocs.begin(), blocs.end());
    blocs.erase(std::unique(blocs.begin(), blocs.end()), blocs.end());
    bloc(100, 0, blocs.data(), blocs.size() * 8, false); // blocs de 2 Mio à placer
    size_t pages = 0, appels = 0;
    for (size_t i = 0; i < recs.size();) {
        size_t j = i + 1;
        while (j < recs.size() && recs[j].kind <= 3) j++;
        std::vector<uint64_t> ad;
        std::vector<uint8_t> o;
        for (size_t k = i; k < j; k++) if (recs[k].kind == 1) {
            ad.push_back(recs[k].addr);
            o.insert(o.end(), &flux[recs[k].at], &flux[recs[k].at] + kPage);
            if (ad.size() == 256 || k + 1 == j) { bloc(1, ad.size(), ad.data(), ad.size() * 8, false), bloc(2, 0, o.data(), o.size(), true); pages += ad.size(); ad.clear(), o.clear(); }
        }
        if (!ad.empty()) bloc(1, ad.size(), ad.data(), ad.size() * 8, false), bloc(2, 0, o.data(), o.size(), true), pages += ad.size();
        if (recs[i].kind >= 4) bloc(recs[i].kind, 0, &flux[recs[i].at], recs[i].size, recs[i].kind >= 7), appels++;
        i = j;
    }
    printf("%zu blocs de 2 Mio, %zu pages, %zu appels, %lld Mio\n", blocs.size(), pages, appels, (long long)ftello(f) >> 20);
    return fclose(f);
}

int main(int c, char** a) {
    if (c < 4) return fprintf(stderr, "usage : empaqueter glsl|pack|suite <flux> <dossier> [sortie]\n"), 1;
    std::vector<std::string> images;
    if (DIR* d = opendir(a[2])) { while (dirent* e = readdir(d)) if (!strncmp(e->d_name, "frame_", 6)) images.push_back(std::string(a[2]) + "/" + e->d_name); closedir(d); }
    std::sort(images.begin(), images.end(), [](auto& x, auto& y) { return x.size() != y.size() ? x.size() < y.size() : x < y; });
    std::vector<std::string> gardes;
    if (images.empty()) if (DIR* d = opendir(a[2])) { while (dirent* e = readdir(d)) if (strstr(e->d_name, ".gcn")) gardes.push_back(std::string(a[2]) + "/" + e->d_name); closedir(d); }
    std::sort(gardes.begin(), gardes.end());
    if (gardes.empty()) if (images.empty() || !ps4gnm_capture::ReadFile(images[0] + "/flux.bin", &flux)) return fprintf(stderr, "pas de flux\n"), 1;
    for (size_t i = 0; i + 32 <= flux.size();) { uint32_t h[8]; memcpy(h, &flux[i], 32); if (i + 32 + h[3] > flux.size()) break; recs.push_back({h[1], h[2], h[3], h[4] | (uint64_t)h[5] << 32, i + 32}); i += 32 + h[3]; }
    if (!strcmp(a[1], "suite")) return Suite(a[3]);
    mem = (uint8_t*)mmap(nullptr, kSpan, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    ProfilMaxwell(&prof);
    gcn_set_log_level(5);
    size_t r = 0, npasses = 0;
    for (auto& g : gardes) {
        std::vector<uint8_t> d;
        uint32_t h[2] = {};
        if (ps4gnm_capture::ReadFile(g, &d) && d.size() >= 8) memcpy(h, d.data(), 8);
        const size_t de = 8 + (size_t)h[0] * 8;
        Etage* e = new Etage;
        char m[300] = "fichier tronqué";
        if (h[0] > 256 || d.size() != de + h[1] || gcn_shader_deserialize(&d[de], h[1], kBase, &e->sh, m, sizeof m) != GCN_OK) { fprintf(stderr, "%s : %s\n", g.c_str(), m); return 1; }
        Lister(*e);
        const uint32_t* t = (const uint32_t*)&d[8];
        e->taille_max.assign(t, t + h[0]), e->pas.assign((const int32_t*)t + h[0], (const int32_t*)t + 2 * h[0]);
        e->num = (int)etages.size();
        etages.push_back(e);
    }
    for (auto& dir : images) {
        ps4gnm_capture::FrameRec image;
        std::string err;
        if (!ps4gnm_capture::LoadFrame(dir, &image, &err)) return fprintf(stderr, "%s\n", err.c_str()), 1;
        for (auto& p : image.passes) {
            for (; r < recs.size() && recs[r].kind != 6; r++) {
                if (recs[r].kind != 1) continue;
                if (recs[r].pass > p.index) break;
                memcpy(mem + (recs[r].addr - kBase), &flux[recs[r].at], recs[r].size);
                present_[(recs[r].addr - kBase) / kPage] = 1;
            }
            if (!p.skipped.empty() && p.skipped.find("copy") == std::string::npos) continue;
            std::vector<uint32_t> regs;
            if (!ps4gnm_capture::LoadRegs(dir, p.regs_file, &regs, &err)) return fprintf(stderr, "%s\n", err.c_str()), 1;
            const bool dessin = p.type == "draw";
            Trouver(dessin ? GCN_HW_VS : GCN_HW_CS, regs);
            if (dessin && p.stages.size() > 1) Trouver(GCN_HW_PS, regs);
            npasses++;
        }
        while (r < recs.size() && recs[r].kind != 6) r++;
        r++;
    }
    printf("%zu images, %zu passes, %zu étages\n", images.size(), npasses, etages.size());
    const std::string dossier = a[3], lots = dossier + "/lot";
    mkdir(dossier.c_str(), 0755), mkdir(lots.c_str(), 0755);
    struct Sortie { Entree t; std::vector<uint8_t> o; };
    std::vector<Sortie> sorties;
    size_t sans = 0;
    for (Etage* e : etages) {
        std::vector<uint8_t> d, lot, etage;
        if (e->info.sw_stage == GCN_SW_COMPUTE && VersGlsl(*e, true) && e->groupable) {
            if (*a[1] == 'g') Ecrire(lots + Nom(e), e->glsl);
            else if (ps4gnm_capture::ReadFile(lots + Nom(e) + ".dksh", &d)) lot = Serrer(*e, d.data(), d.size());
        }
        if (!VersGlsl(*e)) { avis["GLSL : " + e->erreur]++; continue; }
        if (*a[1] == 'g') { Ecrire(dossier + Nom(e), e->glsl); continue; }
        if (!ps4gnm_capture::ReadFile(dossier + Nom(e) + ".dksh", &d)) { sans++; continue; }
        etage = Serrer(*e, d.data(), d.size());
        gcn_shader_release_code(e->sh, 1);
        void* objet;
        size_t n;
        gcn_shader_serialize(e->sh, &objet, &n);
        Sortie s{{e->info.pgm_hash, (uint32_t)e->info.hw_stage, (uint32_t)n, (uint32_t)etage.size(), (uint32_t)lot.size(), 0, 0}, {}};
        s.o.assign((uint8_t*)objet, (uint8_t*)objet + n);
        s.o.resize((n + 3) & ~3ull), s.t.objet = (uint32_t)n;
        s.o.insert(s.o.end(), etage.begin(), etage.end());
        s.o.insert(s.o.end(), lot.begin(), lot.end());
        gcn_free(objet);
        sorties.push_back(std::move(s));
    }
    for (auto& [s, n] : avis) printf("  %d x %s\n", n, s.c_str());
    if (*a[1] == 'g') return 0;
    std::stable_sort(sorties.begin(), sorties.end(), [](auto& x, auto& y) { return x.t.hachage != y.t.hachage ? x.t.hachage < y.t.hachage : x.t.stade < y.t.stade; });
    FILE* f = fopen(a[4], "wb");
    if (!f) return perror(a[4]), 1;
    uint32_t t[2] = {PACK_MAGIE, (uint32_t)sorties.size()}, at = 8 + (uint32_t)sorties.size() * sizeof(Entree);
    fwrite(t, 1, 8, f);
    size_t objets = 0, codes = 0, nlots = 0;
    for (auto& s : sorties) s.t.position = at, at += (uint32_t)s.o.size(), fwrite(&s.t, 1, sizeof s.t, f), objets += s.t.objet, codes += s.t.etage + s.t.lot, nlots += s.t.lot > 0;
    for (auto& s : sorties) fwrite(s.o.data(), 1, s.o.size(), f);
    printf("%zu étages (%zu regroupables, %zu sans DKSH) : descriptions %zu Kio, programmes %zu Kio, fichier %ld Kio, identifiant %s\n", sorties.size(), nlots, sans, objets >> 10, codes >> 10, ftell(f) >> 10, gcn_shader_cache_id());
    return fclose(f);
}
