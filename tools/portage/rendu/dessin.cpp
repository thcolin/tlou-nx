// Dessins et calculs du jeu : état, liaisons, sommets animés à la demande, effacements rapides, fin d'image.
#include <map>
#include <math.h>
#include <mutex>
#include <tuple>
#include "interne.h"
#include "ps4_gnm_resources.h"
#include "../../rejeu-image/commun/srt.h"
#include "shaders.h"
extern std::mutex m_queue;
void NoterStencil(Surface* s, u64 a);
u32 FormatDeMetal(u32 mtl);

static float F(u32 v) { float f; memcpy(&f, &v, 4); return f; }
static u32 U(float v) { u32 f; memcpy(&f, &v, 4); return f; }
struct Retouche { u64 a; u32 mot, n, seq; };                      // valeur que le GPU n'a pas encore écrite quand le processeur la lit
struct Aplat { alignas(16) u32 p[16384]; std::vector<Retouche> r; size_t base; u64 tables; u32 ud[16], epoque; }; // base : retouches des tables, avant celles des constantes
static Aplat aplats[3];                                            // sommets, pixels, calcul
static Aplat* ap = aplats;
DkGpuAddr gpu_gds;
static u8* cpu_gds;

// ---------------------------------------------------------------- sommets remis à plus tard
struct Travail_ { Compile* e; u32 t[96]; u64 gpu[12], lu[12]; u64 os_a[2]; u32 os_n[2]; u8 os_de[2], nos; u32 envoi; u64 sortie; u32 octets, elements, image; bool lance; };
static std::map<u64, std::unique_ptr<Travail_>> remis;            // par adresse de sortie ; les plages ne se recouvrent pas
static struct { u64 sortie; Travail_* t; } remis_proches[4096];   // raccourci vers la table, par adresse de sortie
static auto& Proche(u64 sortie) { return remis_proches[(sortie >> 4 ^ sortie >> 16) & 4095]; }
static void Exiger(u64 a, u64 n) {
    a &= 0xFFFFFFFFFFull;
    if (remis.empty() || !n) return;
    bool ici = false;
    for (u64 z = (a - JEU) >> 16, f = std::min<u64>((a - JEU + n - 1) >> 16, NZONES - 1); z <= f && !ici; z++) ici = zones_remises[z];
    if (!ici) return;
    auto it = remis.upper_bound(a + n - 1);
    while (it != remis.begin()) {
        --it;
        Travail_& t = *it->second;
        if (t.sortie + t.octets <= a) break;
        if (t.lance) continue;
        if (t.image == ~0u) { NonGere("sommets lus après leur abandon"); continue; }
        t.lance = true, t.envoi = numero_envoi;
        if (t.image != (u32)mes.images) mes.sommets_tardifs++;         // lu à une image suivante : ses entrées ont pu changer
        for (u32 k = 0; k < 12; k++) if (t.gpu[k] && t.lu[k]) Propre(t.lu[k], t.t[12 + t.e->tampons[k].unite]);
        MarquerGpu(t.sortie, t.octets, LancerDansTrou(&t));
        mes.sommets_lances++;
    }
}
void ImageDeDessinsSuivante() {
    if (mes.images & 3) return;
    const u32 image = (u32)mes.images;
    for (auto& [a, t] : remis) if (t->image != ~0u && image - t->image > 4) t->image = ~0u;
}

// D'où vient une page de 4 Kio du jeu. Les tables relisent toujours les mêmes : la réponse sert tant que rien n'a bougé.
struct PageVue { u64 page; const u8* cpu; u32 seq, epoque; bool remise, vieille; }; // vieille : le GPU n'avait pas fini de l'écrire
static PageVue& Page(u64 a) {
    static PageVue vues[1024];
    const u64 p = a >> 12, z = (a - JEU) >> 16;
    PageVue& v = vues[p & 1023];
    if (v.page == p && z < NZONES && zones[z] <= v.epoque && (!v.vieille || v.seq > seq_fini)) return v;
    v = {p, Cpu(p << 12), EcritPar(p << 12, 4096), epoque, false, false};
    v.vieille = v.seq > seq_fini;
    if (v.cpu && v.seq && !v.vieille) armDCacheFlush((void*)v.cpu, 4096); // écrite par le GPU : la copie du processeur est vieille
    if (z < NZONES && zones_remises[z]) { auto it = remis.upper_bound((p << 12) + 4095); if (it != remis.begin()) { --it; v.remise = it->second->sortie + it->second->octets > p << 12; } }
    return v;
}
static const u32* Lire(u64 a, u32 n) {
    a &= 0xFFFFFFFFFFull;
    if ((a & 4095) + n <= 4096) { const PageVue& v = Page(a); return v.cpu ? (const u32*)(v.cpu + (a & 4095)) : nullptr; }
    for (u64 p = a & ~4095ull; p < a + n; p += 4096) Page(p);
    if (Contigu(a, n)) return (const u32*)Cpu(a);
    static u32 b[2][1024];
    static int k;
    u8* o = (u8*)b[k ^= 1];
    if (n > 4096) return nullptr;
    for (u32 i = 0; i < n; i += 4) { const u8* p = Cpu(a + i); if (!p) return nullptr; memcpy(o + i, p, 4); }
    return (const u32*)o;
}
static void Noter(u32 mot, u64 a, u32 n) {
    a &= 0xFFFFFFFFFFull;
    u32 s = 0;
    for (u64 p = a & ~4095ull; p < a + n * 4; p += 4096) {
        if (Page(p).remise) Exiger(a, n * 4);
        s = std::max(s, Page(p).seq);
    }
    if (s > seq_fini) ap->r.push_back({a, mot, n, s});
}
static bool LireFini(void*, u64 a, void* d, u64 n) { // attend le GPU s'il doit encore écrire ce qui est lu
    a &= 0xFFFFFFFFFFull;
    for (u64 p = a & ~4095ull; p < a + n; p += 4096) {
        if (Page(p).remise) Exiger(a, n);
        if (Page(p).seq > seq_fini) AttendreFin();
        const u8* c = Page(p).cpu;
        if (!c) return false;
        const u64 de = std::max(a, p), fin = std::min(a + n, p + 4096);
        memcpy((u8*)d + (de - a), c + (de - p), fin - de);
    }
    return true;
}
const u32* Aplatir(const Compile& e, const u32* ud, int stade) {
    ap = &aplats[stade];
    if (ap->tables == e.tables && ap->epoque == epoque && !memcmp(ap->ud, ud, 64)) { ap->r.resize(ap->base); mes.tables_evitees++; return ap->p; }
    Poste poste(P_TABLES);
    mes.tables++;
    for (int essai = 0;; essai++) {
        ap->r.clear();
        memcpy(ap->p, ud, 64);
        if (e.r.i.plat > 16) memset(ap->p + 16, 0, (e.r.i.plat - 16) * 4);
        if (e.r.i.nprog && !srt_executer(e.prog, e.r.i.nprog, ud, ap->p, Lire, Noter)) { // une opération que la version réduite ne connaît pas
            NonGere("tables lues par gcn-recompiler, shader %08x", e.r.i.hash);
            ap->r.clear();
            if (!TablesDe(e, ud, LireFini, ap->p)) NonGere("tables illisibles, shader %08x", e.r.i.hash);
        }
        ap->tables = e.tables, ap->epoque = epoque, ap->base = ap->r.size();
        memcpy(ap->ud, ud, 64);
        if (ap->r.empty() || essai) return ap->p;
        // un descripteur calculé par le GPU : le processeur en a besoin, il attend
        bool descripteur = false;
        const auto voir = [&](const Lecture& l) { for (auto& r : ap->r) for (int i = 0; i < l.n; i++) { const u32 m = l.sorte ? l.ou[i] : l.ou[0] + i; descripteur |= (l.sorte == 0 || l.masque >> i & 1) && m >= r.mot && m < r.mot + r.n; } };
        for (u32 i = 0; i < e.r.i.ntampons; i++) if (!e.tampons[i].type) voir(e.tampons[i].v);
        for (u32 i = 0; i < e.r.i.nimages; i++) voir(e.images[i].v);
        for (u32 i = 0; i < e.r.i.nsamplers; i++) voir(e.samplers[i].v);
        if (!descripteur) return ap->p;
        NonGere("descripteur calculé par le GPU : attente");
        AttendreFin();
    }
}

struct Adresse { u64 a; u32 n, pas; };
static Adresse Adresser(const Tampon& q, u64 code, bool surface = false) { // surface : l'adresse d'une cible du GPU, que le processeur n'a jamais fait placer
    u32 v[4];
    if (!lecture(&q.v, ap->p, v)) return {};
    u64 ad = v[0] | (u64)(v[1] & 0xFF) << 32;
    u32 nr = v[2], pas = v[1] >> 16 & 0x3FFF;
    if (q.v.post == 1) pas |= q.masque_dw1 >> 16 & 0x3FFF;
    else if (q.v.post == 2) ad += code, pas |= q.masque_dw1 >> 16 & 0x3FFF;
    else if (q.v.post == 3) pas = 0, nr <<= q.decalage_dw2;
    u64 n = pas ? (u64)pas * nr : nr;
    if (!ad || !n || (!Cpu(ad) && !surface && !q.ecrit)) return {};       // une lecture hors de la mémoire placée rend zéro
    if (n > 64 << 20) n = 64 << 20;
    return {ad, (u32)n, pas};
}
static void Constantes(const Emplacement& p, const Adresse& a) {
    const u32 k = std::min<u32>(p.mots, a.n / 4);
    if (k) Noter(p.debut, a.a, k);
    const u32* s = k ? Lire(a.a, k * 4) : nullptr;
    if (s) memcpy(ap->p + p.debut, s, k * 4);
    memset(ap->p + p.debut + (s ? k : 0), 0, (p.mots - (s ? k : 0)) * 4);
}

// ---------------------------------------------------------------- liaisons
struct Flux { DkGpuAddr a; u32 pas, n; };
static Flux flux[16];
static Tranche rebut;
static std::vector<Surface*> liees;                                // cibles du dessin en cours
static bool cibles_neuves, attendre;
static float ech_cible = 1;
static DkGpuAddr base_table;                                       // plus basse adresse placée, pour la table des pointeurs du jeu
struct Ecrit { u64 a; u32 n; };
static std::vector<Ecrit> ecrits;
static std::vector<Surface*> images_ecrites;

static void LuParGpu(u64 a, u32 n) { // trois passes relisent les mêmes tampons
    static struct { u64 a; u32 n, epoque, vidage, seq; } memo[2048];
    auto& m = memo[(a >> 4 ^ a >> 15 ^ n >> 2) & 2047];
    if (m.a != a || m.n != n || m.vidage != vidage || DerniereTouche(a, n) > m.epoque) {
        Exiger(a, n);
        Propre(a, n);
        m = {a, n, epoque, vidage, EcritPar(a, n)};
    }
    if (m.seq > seq_barriere) attendre = true;
}
// Le jeu fait un pas de tissu par 11 ms écoulées, 9 au plus, et chacun coûte 5 ms de GPU. Paramètres du shader, en mots :
// 64 à 67, durée de l'image ; 68 à 75, durée d'un pas ; 160, nombre de pas.
static void BornerPas(u32* m) {
    const u32 n = std::min(m[160], (u32)reglages[R_TISSU_PAS].valeur);
    if (!n || n == m[160] || m[160] > 64) return;
    const float duree = std::min(F(m[64]), 1 / 30.f);
    for (u32 k = 64; k < 68; k++) m[k] = U(duree);
    for (u32 k = 68; k < 76; k++) m[k] = U(duree / n);
    m[160] = n;
}
static bool Lier(const Compile& e, const u32* regs, const u32* ud, u64 code, DkStage st) {
    Poste poste(P_LIAISONS);
    Aplatir(e, ud, st == DkStage_Vertex ? 0 : st == DkStage_Fragment ? 1 : 2);
    const EtageInfo& ei = e.r.i;
    struct { float o[4]; u32 dec[12]; u32 taille[56]; float point; u32 objet, vide[2]; } pousse;
    alignas(16) u32 bases[BASES_MOTS] = {};
    const u32 vte = regs[0xA206];
    pousse.o[0] = vte & 2 ? F(regs[0xA110]) : 0, pousse.o[1] = vte & 8 ? F(regs[0xA112]) : 0, pousse.o[2] = vte & 1 ? F(regs[0xA10F]) : 1, pousse.o[3] = vte & 4 ? F(regs[0xA111]) : 1;
    pousse.point = 1, pousse.objet = 0;
    memset(pousse.dec, 0, sizeof pousse.dec);
    DkBufExtents sb[16], ub[16];
    u32 ns = 0, nu = 4;
    static Adresse ad[56];
    static DkGpuAddr ga[56];
    DkGpuAddr base = ~0ull, haut = 0;
    bool fenetre = false;
    for (u32 i = 0; i < ei.ntampons; i++) {
        const Tampon& q = e.tampons[i];
        ad[i] = {}, ga[i] = 0;
        if (q.type) continue;
        Adresse& a = ad[i] = Adresser(q, code);
        const u8 sorte = e.places[i].sorte;
        if (sorte == PLACE_PLAT) {
            Constantes(e.places[i], a);
            if (e.role == ROLE_TISSU && a.n == 688 && e.places[i].mots >= 161) BornerPas(ap->p + e.places[i].debut), mes.tissus++;
            continue;
        }
        if (!a.n) { Trace("VIDE tampon %u sorte %u unite %u de %08x", i, sorte, q.unite, ei.hash); continue; }
        if (!(ga[i] = Gpu(a.a, a.n, q.ecrit))) { NonGere("tampon hors de la mémoire du jeu, vers 0x%lx", a.a & ~0x1FFFFFull); a.n = 0; continue; }
        if (q.ecrit) { Exiger(a.a, a.n); ecrits.push_back({a.a, a.n}); if (EcritPar(a.a, a.n) > seq_barriere) attendre = true; Propre(a.a, a.n); }
        else LuParGpu(a.a, a.n);
        Lie("%s tampon %u : 0x%lx, %u octets, pas %u, place %u%s", st == DkStage_Fragment ? "ps" : st == DkStage_Vertex ? "vs" : "cs", i, a.a, a.n, a.pas, sorte, q.ecrit ? ", écrit" : "");
        if (sorte == PLACE_SSBO && i >= 15) base = std::min<DkGpuAddr>(base, ga[i] & ~15ull), haut = std::max(haut, ga[i] + a.n), fenetre = true;
    }
    if (fenetre && haut - base > 1ull << 32) NonGere("tampons à plus de 4 Gio l'un de l'autre");
    const u32 np = (e.r.s.plat_mots * 4 + 255) & ~255u;
    const Tranche t = Prendre(1024 + np);                          // 0 pousse, 512 plans de coupe, 768 bases, 1024 données aplaties
    for (auto& x : ub) x = {rebut.gpu, 256};
    for (u32 i = 0; i < ei.ntampons; i++) {
        const Tampon& q = e.tampons[i];
        const u8 sorte = q.type ? (u8)PLACE_SSBO : e.places[i].sorte;
        DkBufExtents x{q.ecrit ? rebut.gpu + 0x10000 : rebut.gpu, 256};
        if (q.type == 0) {
            const Adresse& a = ad[i];
            pousse.taille[q.unite] = std::max(a.n, 4u);
            if (sorte == PLACE_UBO) {
                if (a.n) ub[e.places[i].fente] = {ga[i] & ~255ull, std::min(65536u, (a.n + (u32)(ga[i] & 255) + 255) & ~255u)}, bases[i] = (ga[i] & 255) >> 2;
                if (a.n > 65536 - 256) NonGere("constantes de plus de 64 Kio, shader %08x", ei.hash);
                nu = std::max(nu, e.places[i].fente + 1u);
            } else if (sorte == PLACE_FLUX) flux[e.places[i].fente] = a.n ? Flux{ga[i], a.pas, a.n} : Flux{rebut.gpu, 0, 256};
            else if (sorte == PLACE_SSBO && a.n) {
                if (i < 15) x = {ga[i] & ~15ull, (a.n + (u32)(ga[i] & 15) + 15) & ~15u}, bases[i] = (ga[i] & 15) >> 2;
                else bases[i] = (u32)((ga[i] - base) >> 2);
            }
        } else if (q.type == 2) {
            x = {VueDuJeu().table, 0x20000};
            for (u32 j = 0; j + 1 < std::max(16u, (u32)ei.plat); j++) { // ce que les pointeurs des tables peuvent viser : le shader ajoute son propre décalage
                const u64 a = ap->p[j] | (u64)(ap->p[j + 1] & 0xFF) << 32;
                if (NumBloc(a) < NBLOCS && !(a & 3) && Cpu(a)) Trace("POINTEUR %08x mot %u : 0x%lx, écriture GPU %u", ei.hash, j, a, EcritPar(a, 4096)), LuParGpu(a, std::min<u32>(8192, (1u << BLOC) - (u32)(a & ((1u << BLOC) - 1))));
            }
        }
        else if (q.type == 3) x = {VueDuJeu().vue, VueDuJeu().taille};    // la mémoire elle-même
        else if (q.type == 4) x = {gpu_gds, 0x10000}, pousse.taille[q.unite] = 0x10000;
        else if (q.type == 5) NonGere("mémoire partagée dans un tampon");
        if (i < 15) sb[ns++] = x;
    }
    if (fenetre) { while (ns < 16) sb[ns++] = {rebut.gpu, 256}; sb[15] = {base, (u32)std::min<u64>(haut - base + 15 & ~15ull, 0xFFFFFFF0u)}; }
    for (u32 i = 0; i < 7; i++) bases[BASES_ECHELLES + 1 + i] = U(1.f);
    bases[BASES_ECHELLES] = U(1 / ech_cible);
    DkResHandle h[32];
    for (u32 i = 0; i < ei.nunites; i++) {
        const Unite& q = e.unites[i];
        u32 ti[8] = {}, sa[4] = {};
        float k = 1;
        bool att = false;
        lecture(&e.images[q.image].v, ap->p, ti);
        const u32 v = (u32)VueLue(ti, q, &k, &att);
        if (v == 1) Trace("VIDE unité %u type %u image %d de %08x T# %08x %08x %08x %08x", i, q.type, q.image, ei.hash, ti[0], ti[1], ti[2], ti[3]);
        Lie("unité %u : type %u, descripteur %u, T# %08x %08x %08x %08x %08x %08x", i, q.type, v, ti[0], ti[1], ti[2], ti[3], ti[4], ti[5]);
        if (att) { // une cible du dessin en cours se relit sans attendre, sauf si elle vient d'être liée
            const u64 a = AdresseImage(ti);
            Surface* s = SurfaceA(a);
            if (cibles_neuves || std::find(liees.begin(), liees.end(), s) == liees.end()) attendre = true;
        }
        u32 s = 0;
        if (q.sampler >= 0) lecture(&e.samplers[q.sampler].v, ap->p, sa), s = SamplerDe(sa, q.compare);
        h[i] = dkMakeTextureHandle(v, s);
        for (u32 j = 0; j < e.r.nechelles; j++) if (e.r.echelles[j] == i) bases[BASES_ECHELLES + 1 + j] = U(k);
    }
    DkResHandle hi[16];
    for (u32 i = 0; i < ei.nstockage; i++) {
        u32 ti[8] = {};
        Surface* s = nullptr;
        lecture(&e.images[e.stockage[i]].v, ap->p, ti);
        hi[i] = dkMakeImageHandle((u32)VueEcrite(ti, &s));
        Lie("image écrite %u : T# %08x %08x %08x %08x", i, ti[0], ti[1], ti[2], ti[3]);
        if (s) { if (s->seq > seq_barriere) attendre = true; images_ecrites.push_back(s); }
    }
    memcpy(t.cpu, &pousse, sizeof pousse);
    if (ei.plans) memcpy(t.cpu + 512, &regs[0xA16F], 96);
    if (e.r.s.drapeaux & 1) memcpy(t.cpu + 768, bases, sizeof bases);
    memcpy(t.cpu + 1024, ap->p, e.r.s.plat_mots * 4);
    for (auto& r : ap->r) {
        if (const DkGpuAddr g = Gpu(r.a, r.n * 4)) CopierDansTrou(g, t.gpu + 1024 + r.mot * 4, r.n * 4, r.seq), mes.copies_tables++;
    }
    ap->r.clear();
    ub[0] = {t.gpu, 512}, ub[1] = {t.gpu + 1024, np}, ub[2] = {t.gpu + 512, 256}, ub[3] = {t.gpu + 768, 256};
    if (pas_a_pas) {
        for (u32 i = 0; i < nu; i++) Lie("bloc de constantes %u : 0x%lx, %u", i, (u64)ub[i].addr, ub[i].size);
        for (u32 i = 0; i < ns; i++) Lie("bloc de données %u : 0x%lx, %u", i, (u64)sb[i].addr, sb[i].size);
        std::string l = "données aplaties :";
        for (u32 i = 0; i < std::min(e.r.s.plat_mots, 96u); i++) { char b[12]; snprintf(b, sizeof b, " %08x", ap->p[i]); l += b; if (i % 16 == 15) { Lie("%s", l.c_str()); l = "   "; } }
        if (l.size() > 3) Lie("%s", l.c_str());
    }
    dkCmdBufBindUniformBuffers(cmd, st, 0, ub, nu);
    if (ns) dkCmdBufBindStorageBuffers(cmd, st, 0, sb, ns);
    if (ei.nunites) dkCmdBufBindTextures(cmd, st, 0, h, ei.nunites);
    if (ei.nstockage) dkCmdBufBindImages(cmd, st, 0, hi, ei.nstockage);
    return true;
}

// ---------------------------------------------------------------- effacements rapides
struct Meta { u64 n; u32 seq; };
static std::map<u64, Meta> metas;                                   // dernière écriture, par adresse de début
static std::vector<u64> metas_lus;                                  // CMASK et HTILE des cibles déjà vues, triés
static u32 compte_metas, compte_utiles;                             // utiles : qui touchent l'un d'eux
void EcritureMeta(u64 a, u64 n) {
    if (metas.size() > 4096) metas.clear();
    metas[a] = {n, ++compte_metas};
    const auto it = std::lower_bound(metas_lus.begin(), metas_lus.end(), a);
    if (it != metas_lus.end() && *it < a + n) compte_utiles++;
}
static u32 MetaDe(u64 a) {
    if (const auto l = std::lower_bound(metas_lus.begin(), metas_lus.end(), a); l == metas_lus.end() || *l != a) metas_lus.insert(l, a);
    u32 s = 0;
    auto it = metas.upper_bound(a);
    for (int i = 0; i < 8 && it != metas.begin(); i++) { --it; if (a < it->first + it->second.n) s = std::max(s, it->second.seq); }
    return s;
}
static float Demi(u32 h) { const u32 e = h >> 10 & 31, m = h & 1023; const float v = !e ? ldexpf(m, -24) : e == 31 ? 65504.f : ldexpf(m | 1024, (int)e - 25); return h >> 15 & 1 ? -v : v; }

// ---------------------------------------------------------------- état
static struct { DkVtxAttribState at[16]; DkVtxBufferState bs[16]; DkBufExtents bx[16]; u32 na, nb; } sommets_lies;
static struct { u32 cle_cible[12], melange[16], prof[8], raster[8], vue[20]; const Compile *vs, *ps; bool tot; } lie;
void Oublier() { memset(&lie, 0xFF, sizeof lie), sommets_lies.na = sommets_lies.nb = ~0u; }
static void LierSommets(const DkVtxAttribState* at, u32 na, const DkVtxBufferState* bs, const DkBufExtents* bx, u32 nb) {
    auto& l = sommets_lies;
    if (l.na != na || memcmp(l.at, at, na * sizeof *at)) memcpy(l.at, at, na * sizeof *at), l.na = na, dkCmdBufBindVtxAttribState(cmd, at, na);
    const bool n = l.nb != nb;
    if (n || memcmp(l.bs, bs, nb * sizeof *bs)) memcpy(l.bs, bs, nb * sizeof *bs), dkCmdBufBindVtxBufferState(cmd, bs, nb);
    if (n || memcmp(l.bx, bx, nb * sizeof *bx)) memcpy(l.bx, bx, nb * sizeof *bx), dkCmdBufBindVtxBuffers(cmd, 0, bx, nb);
    l.nb = nb;
}
template <int N> static bool Change(u32 (&a)[N], const u32 (&b)[N]) { if (!memcmp(a, b, sizeof b)) return false; memcpy(a, b, sizeof b); return true; }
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
static std::vector<u64> mortes;                                     // surfaces d'un effet coupé
static std::unordered_map<u64, u64> alias_ecran;                    // tampon d'écran -> adresse de la surface composée, quand la fin d'image est la nôtre
static u64 sortie_flou;                                             // surface que le flou de profondeur écrit : coupé, la conversion des couleurs y dessine

static bool Etat(const u32* R, const Compile* ps, const u32 cbd[8], u32 dbd, bool* peut_tot) {
    static struct { u32 contexte, metas, role, generation; bool tot, bon; } vu;
    extern u32 generation_surfaces;
    const u32 role = ps ? ps->role : 0;
    if (vu.bon && vu.contexte == contexte && vu.metas == compte_utiles && vu.role == role && vu.generation == generation_surfaces && lie.cle_cible[0] != ~0u && lie.vue[0] != ~0u && lie.melange[0] != ~0u) {
        cibles_neuves = false, *peut_tot = vu.tot;
        mes.etats_evites++;
        return true;
    }
    vu.bon = false;
    Poste poste(P_ETAT);
    const u32 mode = R[0xA202] >> 4 & 7, dc = R[0xA200], masque = mode ? R[0xA08E] & R[0xA08F] : 0;
    if (mode > 1) return false;                                      // élimination d'effacement rapide, résolution : sans objet ici
    Surface *sc[8] = {}, *sz = nullptr;
    ps4gnm::ColorTarget ct[8];
    ps4gnm::DepthTarget dt;
    u32 nc = 0, couche = 0;
    for (u32 i = 0; i < 8; i++) {
        if (!(masque >> 4 * i & 15) || !R[0xA318 + 15 * i] || !(R[0xA31C + 15 * i] >> 2 & 31)) continue;
        ps4gnm::DecodeColorTarget(R, i, &ct[i]);
        const ps4gnm::PixelFormatInfo pf = ps4gnm::GetPixelFormat(ct[i].dfmt, ct[i].nfmt);
        const u32 l = cbd[i] ? cbd[i] & 0xFFFF : ct[i].pitch, h = cbd[i] ? cbd[i] >> 16 : ct[i].height;
        sc[i] = SurfacePour(ct[i].address, l, h, ct[i].base_slice + 1, FormatDeMetal(pf.mtl_format), false, false);
        if (!sc[i]) return false;
        if (std::find(mortes.begin(), mortes.end(), ct[i].address) != mortes.end()) return false;
        couche = ct[i].base_slice;
        if (ps && ps->role == ROLE_TON && sortie_flou && !reglages[R_EFFETS].valeur) sc[i] = SurfacePour(sortie_flou, l, h, 1, sc[i]->format, false, false);
        if (!sc[i]) return false;
        nc = i + 1;
    }
    const bool test_z = (dc >> 1 & 1) && (R[0xA010] & 3), stt = (dc & 1) && (R[0xA011] & 1);
    if (test_z || stt) {
        ps4gnm::DecodeDepthTarget(R, &dt);
        const u32 l = dbd ? dbd & 0xFFFF : nc && sc[nc - 1] ? sc[nc - 1]->l : dt.pitch, h = dbd ? dbd >> 16 : nc && sc[nc - 1] ? sc[nc - 1]->h : dt.height;
        couche = dt.base_slice;
        sz = SurfacePour(dt.z_read_address ? dt.z_read_address : dt.stencil_read_address, l, h, dt.base_slice + 1, FormatDeMetal(dt.mtl_format), true, false);
        if (!sz) return false;
        if (dt.stencil_read_address && dt.z_read_address) NoterStencil(sz, dt.stencil_read_address);
    }
    if (!nc && !sz) return false;
    const Surface* ref = nullptr;
    for (u32 i = 0; i < nc; i++) if (sc[i]) { ref = sc[i]; break; }
    if (!ref) ref = sz;
    for (u32 i = 0; i < nc; i++) if (!sc[i] || sc[i]->rl != ref->rl) { if (sc[i]) NonGere("cibles de tailles différentes"); else NonGere("trou dans les cibles de couleur"); return false; }
    ech_cible = ref->ech;
    if (pas_a_pas) {
        for (u32 i = 0; i < nc; i++) Lie("cible %u : 0x%lx %ux%u format %u couche %u", i, sc[i]->adresse, sc[i]->rl, sc[i]->rh, sc[i]->format, ct[i].base_slice);
        if (sz) Lie("profondeur : 0x%lx %ux%u format %u couche %u", sz->adresse, sz->rl, sz->rh, sz->format, dt.base_slice);
        Lie("état : profondeur %08x, mélange %08x, découpe %08x, faces %08x, primitive %u", dc, R[0xA1E0], R[0xA204], R[0xA205], R[0xC242]);
    }
    u32 kc[12] = {nc, couche, sz ? sz->generation : 0};
    for (u32 i = 0; i < nc; i++) kc[3 + i] = sc[i]->generation;
    cibles_neuves = Change(lie.cle_cible, kc);
    if (cibles_neuves) {
        liees.clear();
        DkImageView v[9];
        const DkImageView* pv[8];
        for (u32 i = 0; i < nc; i++) v[i] = VueCible(sc[i], ct[i].base_slice), pv[i] = &v[i], liees.push_back(sc[i]);
        if (sz) v[8] = VueCible(sz, dt.base_slice), liees.push_back(sz);
        dkCmdBufBindRenderTargets(cmd, pv, nc, sz ? &v[8] : nullptr);
        lie.vue[0] = ~0u;
    }
    // effacements : ceux que le jeu fait en remplissant CMASK ou HTILE, et ceux du bloc de profondeur
    const auto tout = [&] { const DkScissor t{0, 0, ref->rl, ref->rh}; dkCmdBufSetScissors(cmd, 0, &t, 1); lie.vue[0] = ~0u; DkColorWriteState w; dkColorWriteStateDefaults(&w); dkCmdBufBindColorWriteState(cmd, &w); lie.melange[0] = ~0u; };
    for (u32 i = 0; i < nc; i++) {
        if (!ct[i].fast_clear || !ct[i].cmask_address) continue;
        const u32 m = MetaDe(ct[i].cmask_address), k = std::min(ct[i].base_slice, 7u);
        if (m <= sc[i]->meta[k]) continue;
        sc[i]->meta[k] = m;
        float f[4];
        const u32 a = ct[i].clear_word0, b = ct[i].clear_word1;
        if (sc[i]->format == DkImageFormat_RGBA16_Float) f[0] = Demi(a & 0xFFFF), f[1] = Demi(a >> 16), f[2] = Demi(b & 0xFFFF), f[3] = Demi(b >> 16);
        else { for (int j = 0; j < 4; j++) f[j] = (a >> 8 * j & 255) / 255.f; if (a && sc[i]->format != DkImageFormat_RGBA8_Unorm) NonGere("couleur d'effacement, format %u", sc[i]->format); }
        tout();
        dkCmdBufClearColor(cmd, i, DkColorMask_RGBA, f);
    }
    if (sz) {
        const u32 k = std::min(dt.base_slice, 7u), m = dt.htile_enable ? MetaDe(dt.htile_address + dt.base_slice * ps4gnm::DepthHtileSliceBytes(dt, false)) : 0;
        const bool rapide = m > sz->meta[k], ez = rapide || (dt.depth_clear_enable && (dc >> 1 & 3) == 3), es = dt.stencil_clear_enable;
        if (rapide) sz->meta[k] = m;
        if (ez || es) Trace("EFFACE z 0x%lx couche %u : rapide %d (meta %u) z %d valeur %f stencil %d, contrôle %08x", sz->adresse, k, rapide, m, ez, dt.depth_clear, es, R[0xA000]);
        if (ez || es) { tout(); dkCmdBufClearDepthStencil(cmd, ez, dt.depth_clear, es ? 0xFF : 0, dt.stencil_clear); }
    }
    u32 km[16] = {masque, nc, R[0xA105], R[0xA106], R[0xA107], R[0xA108]};
    for (u32 i = 0; i < 8; i++) km[6 + i] = i < nc ? R[0xA1E0 + i] : 0;
    if (Change(lie.melange, km)) {
        DkColorState cs;
        dkColorStateDefaults(&cs);
        DkBlendState bs[8];
        for (u32 i = 0; i < 8; i++) {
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
        dkCmdBufBindBlendStates(cmd, 0, bs, 8);
        dkCmdBufSetBlendConst(cmd, F(R[0xA105]), F(R[0xA106]), F(R[0xA107]), F(R[0xA108]));
    }
    const bool ecrit = test_z && (dc >> 2 & 1) && !(R[0xA000] & 1);
    *peut_tot = !ecrit && !stt;
    const u32 kp[8] = {dc, R[0xA000] & 3, R[0xA10B], R[0xA10C], R[0xA10D], (u32)test_z | stt << 1, (u32)reglages[R_EGALITE].valeur, 0};
    if (Change(lie.prof, kp)) {
        DkDepthStencilState ds;
        dkDepthStencilStateDefaults(&ds);
        ds.depthTestEnable = test_z, ds.depthWriteEnable = ecrit, ds.depthCompareOp = !test_z ? DkCompareOp_Always : reglages[R_EGALITE].valeur && (dc >> 4 & 7) == 2 ? DkCompareOp_Lequal : (DkCompareOp)(1 + (dc >> 4 & 7)), ds.stencilTestEnable = stt;
        if (stt) {
            const u32 s = R[0xA10B], a = R[0xA10C], b = dc >> 7 & 1 ? R[0xA10D] : a, d2 = dc >> 7 & 1 ? s >> 12 : s, fb = dc >> 7 & 1 ? dc >> 20 & 7 : dc >> 8 & 7;
            ds.stencilFrontFailOp = OpStencil(s & 15), ds.stencilFrontPassOp = OpStencil(s >> 4 & 15), ds.stencilFrontDepthFailOp = OpStencil(s >> 8 & 15), ds.stencilFrontCompareOp = (DkCompareOp)(1 + (dc >> 8 & 7));
            ds.stencilBackFailOp = OpStencil(d2 & 15), ds.stencilBackPassOp = OpStencil(d2 >> 4 & 15), ds.stencilBackDepthFailOp = OpStencil(d2 >> 8 & 15), ds.stencilBackCompareOp = (DkCompareOp)(1 + fb);
            const auto ref4 = [&](u32 ops, u32 r) { return (ops & 15) == 4 || (ops >> 4 & 15) == 4 || (ops >> 8 & 15) == 4 ? r >> 24 : r & 255; };
            const u8 ecr = R[0xA000] & 2 ? 0 : 255;
            dkCmdBufSetStencil(cmd, DkFace_Front, (a >> 16) & ecr, ref4(s, a), a >> 8);
            dkCmdBufSetStencil(cmd, DkFace_Back, (b >> 16) & ecr, ref4(d2, b), b >> 8);
        }
        dkCmdBufBindDepthStencilState(cmd, &ds);
    }
    const u32 clip = R[0xA204], pc = R[0xA205], vte = R[0xA206];
    const bool hors = clip >> 16 & 1;
    const float xs = vte & 1 ? F(R[0xA10F]) : 1, xo = vte & 2 ? F(R[0xA110]) : 0, ys = vte & 4 ? F(R[0xA111]) : 1, yo = vte & 8 ? F(R[0xA112]) : 0, zs = vte & 16 ? F(R[0xA113]) : 1, zo = vte & 32 ? F(R[0xA114]) : 0;
    const bool renverse = hors || ys > 0, biais = pc >> 11 & 3;
    const u32 kr[8] = {clip, pc, renverse, biais ? R[0xA2E0] : 0, biais ? R[0xA2E1] : 0, biais ? R[0xA2DF] : 0, 0, 0};
    if (Change(lie.raster, kr)) {
        DkRasterizerState rs;
        dkRasterizerStateDefaults(&rs);
        rs.cullMode = (DkFace)(pc & 3), rs.frontFace = (pc >> 2 & 1) != renverse ? DkFrontFace_CW : DkFrontFace_CCW, rs.depthClampEnable = clip >> 26 & 1, rs.depthBiasEnableMask = biais ? 7 : 0;
        dkCmdBufBindRasterizerState(cmd, &rs);
        if (biais) dkCmdBufSetDepthBias(cmd, F(R[0xA2E1]), F(R[0xA2DF]), F(R[0xA2E0]) / 16);
        if (!(clip >> 19 & 1)) NonGere("espace de découpe -w..w");
    }
    const u32 kv[20] = {R[0xA10F], R[0xA110], R[0xA111], R[0xA112], R[0xA113], R[0xA114], R[0xA00C], R[0xA00D], R[0xA080], R[0xA081], R[0xA082], R[0xA090], R[0xA091], R[0xA094], R[0xA095], (u32)hors | ref->rl << 1 | ref->rh << 16, ref->generation};
    if (Change(lie.vue, kv)) {
        DkViewport vp{0, 0, 16384, 16384, zo, zo + zs};
        if (!hors) vp = {xo - fabsf(xs), yo - fabsf(ys), 2 * fabsf(xs), 2 * fabsf(ys), zo, zo + zs};
        vp.x *= ref->ech, vp.y *= ref->ech, vp.width *= ref->ech, vp.height *= ref->ech;
        const DkViewportSwizzle sw{DkSwizzle_PositiveX, renverse ? DkSwizzle_NegativeY : DkSwizzle_PositiveY, DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
        dkCmdBufSetViewports(cmd, 0, &vp, 1);
        dkCmdBufSetViewportSwizzles(cmd, 0, &sw, 1);
        int x0 = 0, y0 = 0, x1 = ref->l, y1 = ref->h;
        const auto couper = [&](u32 tl, u32 br) { const int a = tl & 0x7FFF, b = tl >> 16 & 0x7FFF, c = br & 0x7FFF, d = br >> 16 & 0x7FFF; if (c || d) x0 = std::max(x0, a), y0 = std::max(y0, b), x1 = std::min(x1, c), y1 = std::min(y1, d); };
        couper(R[0xA00C], R[0xA00D]), couper(R[0xA081], R[0xA082]), couper(R[0xA090], R[0xA091]);
        if (R[0xA292] >> 1 & 1) couper(R[0xA094], R[0xA095]);
        x0 = (int)(x0 * ref->ech), y0 = (int)(y0 * ref->ech), x1 = (int)ceilf(x1 * ref->ech), y1 = (int)ceilf(y1 * ref->ech);
        const DkScissor s{(u32)x0, (u32)y0, (u32)std::max(0, x1 - x0), (u32)std::max(0, y1 - y0)};
        dkCmdBufSetScissors(cmd, 0, &s, 1);
    }
    vu = {contexte, compte_utiles, role, generation_surfaces, *peut_tot, true};
    return true;
}
static void Ecrites(const u32* R) { // les cibles liées portent un numéro d'écriture plus récent que la dernière barrière
    const bool z = (R[0xA200] >> 2 & 1) && !(R[0xA000] & 1);
    for (Surface* s : liees) if (s->seq <= seq_barriere && (!s->profondeur || z || (R[0xA200] & 1) || !s->seq)) s->seq = ++seq_ecriture;
}

static bool Attributs(const Compile& e, const u32* ud) {
    DkVtxAttribState at[16];
    DkVtxBufferState bs[16];
    DkBufExtents bx[16];
    u32 n = 0;
    for (u32 i = 0; i < e.r.i.nattributs; i++) {
        const Attribut& a = e.attributs[i];
        while (n < a.lieu && n < 16) { memset(&at[n], 0, sizeof at[n]); at[n].isFixed = 1, at[n].size = DkVtxAttribSize_4x32, at[n].type = DkVtxAttribType_Float; bs[n] = {0, 0}, bx[n] = {rebut.gpu, 256}; n++; }
        const u32* v = Lire((ud[a.sgpr] | (u64)ud[a.sgpr + 1] << 32) + a.mot * 4, 16);
        if (!v || n >= 16) { NonGere("attribut de sommet illisible"); return false; }
        const u32 df = v[3] >> 15 & 15, nf = v[3] >> 12 & 7, pas = v[1] >> 16 & 0x3FFF;
        static const u8 tailles[16] = {0, 0x1d, 0x1b, 0x18, 0x12, 0x0f, 0x31, 0, 0, 0x30, 0x0a, 0x04, 0x03, 0x02, 0x01, 0}, types[8] = {2, 1, 5, 6, 4, 3, 1, 7};
        if (!tailles[df]) { NonGere("format de sommet %u", df); return false; }
        const u64 ad = v[0] | (u64)(v[1] & 0xFF) << 32;
        const u32 nr = pas ? pas * v[2] : v[2];
        memset(&at[n], 0, sizeof at[n]);
        at[n].bufferId = n, at[n].offset = a.decalage, at[n].size = (DkVtxAttribSize)tailles[df], at[n].type = (DkVtxAttribType)types[nf];
        bs[n] = {pas, a.diviseur};
        const DkGpuAddr g = Gpu(ad, nr);
        if (g) LuParGpu(ad, nr); else NonGere("sommets hors de la mémoire placée");
        bx[n] = g ? DkBufExtents{g, nr} : DkBufExtents{rebut.gpu, 256};
        Lie("sommets %u : 0x%lx, %u octets, pas %u, format %u/%u, décalage %u", n, ad, nr, pas, df, nf, a.decalage);
        n++;
    }
    LierSommets(at, n, bs, bx, n);
    return true;
}
static void Champs(const Compile& e) {
    static const u8 tailles[5] = {0, DkVtxAttribSize_1x32, DkVtxAttribSize_2x32, DkVtxAttribSize_3x32, DkVtxAttribSize_4x32};
    DkVtxAttribState at[16];
    DkVtxBufferState bs[16];
    DkBufExtents bx[16];
    u32 nb = 0;
    memset(at, 0, sizeof at), memset(bs, 0, sizeof bs);
    for (u32 i = 0; i < e.r.s.nchamps; i++) {
        const ChampInfo& c = e.champs[i];
        at[i].bufferId = c.fente, at[i].offset = c.decalage, at[i].size = (DkVtxAttribSize)tailles[c.composantes], at[i].type = c.entier ? DkVtxAttribType_Uint : DkVtxAttribType_Float;
        nb = std::max(nb, c.fente + 1u);
    }
    for (u32 i = 0; i < nb; i++) bs[i] = {flux[i].pas, 0}, bx[i] = {flux[i].a, flux[i].n};
    for (u32 i = 0; i < nb; i++) Lie("flux de sommets %u : 0x%lx côté GPU, %u octets, pas %u", i, (u64)flux[i].a, flux[i].n, flux[i].pas);
    LierSommets(at, e.r.s.nchamps, bs, bx, nb);
}

static void Vider(Surface* s, float v, float alpha) {
    if (!s) return;
    Barriere();
    const DkImageView iv = VueCible(s, 0);
    const DkImageView* pv = &iv;
    dkCmdBufBindRenderTargets(cmd, &pv, 1, nullptr);
    const DkScissor t{0, 0, s->rl, s->rh};
    dkCmdBufSetScissors(cmd, 0, &t, 1);
    DkColorWriteState w;
    dkColorWriteStateDefaults(&w);
    dkCmdBufBindColorWriteState(cmd, &w);
    const float f[4] = {v, v, v, alpha};
    dkCmdBufClearColor(cmd, 0, DkColorMask_RGBA, f);
    s->seq = ++seq_ecriture;
    Oublier();
    Trace("vide %lx", s->adresse);
}

void Dessiner(const u32* R, u32 op, const u32* w, u64 base_index, u32 type_index, u32 instances, u32 cbd[8], u32 dbd) {
    const Compile* ps = R[0x2C08] | R[0x2C09] ? EtagePour(R, 1) : nullptr;
    if ((R[0x2C08] | R[0x2C09]) && !ps) return;
    if (ps) switch (ps->role) {
    case ROLE_CAPSULES_DESSIN: if (!reglages[R_AO].valeur) return; break;
    case ROLE_CAPSULES_FLOU: if (!reglages[R_AO].valeur) { ps4gnm::ColorTarget c; ps4gnm::DecodeColorTarget(R, 0, &c); Vider(SurfacePour(c.address, cbd[0] ? cbd[0] & 0xFFFF : c.pitch, cbd[0] ? cbd[0] >> 16 : c.height, 1, FormatDeMetal(ps4gnm::GetPixelFormat(c.dfmt, c.nfmt).mtl_format), false, false), 1, 1); return; } break;
    case ROLE_BLOOM: if (!reglages[R_EFFETS].valeur) { ps4gnm::ColorTarget c; ps4gnm::DecodeColorTarget(R, 0, &c); Vider(SurfacePour(c.address, cbd[0] ? cbd[0] & 0xFFFF : c.pitch, cbd[0] ? cbd[0] >> 16 : c.height, 1, FormatDeMetal(ps4gnm::GetPixelFormat(c.dfmt, c.nfmt).mtl_format), false, false), 0, 0); return; } break;
    case ROLE_VITESSE: if (!reglages[R_EFFETS].valeur) { for (u32 i = 0; i < 2; i++) if (R[0xA08E] >> 4 * i & 15) mortes.push_back((u64)R[0xA318 + 15 * i] << 8); return; } break;
    default: break;
    }
    const Compile* vs = EtagePour(R, 0);
    Trace("dessin %u vs %08x ps %08x", mes.dessins, vs ? vs->r.i.hash : 0, ps ? ps->r.i.hash : 0);
    if (!vs) return;
    if (Fautif(false, vs->r.i.hash, ps ? ps->r.i.hash : 0)) return;
    etat_lie.clear();
    bool peut_tot;
    if (!Etat(R, ps, cbd, dbd, &peut_tot)) return;
    const u32 prim = R[0xC242];
    if (prim != 19 && prim != 4 && prim != 6) { NonGere("primitive %u", prim); return; }
    attendre = false;
    ecrits.clear(), images_ecrites.clear();
    const u64 cv = ((u64)R[0x2C48] | (u64)(R[0x2C49] & 0xFF) << 32) << 8, cp = ((u64)R[0x2C08] | (u64)(R[0x2C09] & 0xFF) << 32) << 8;
    Lier(*vs, R, &R[0x2C4C], cv, DkStage_Vertex);
    if (vs->r.s.nchamps) Champs(*vs);
    if (vs->r.i.nattributs && !Attributs(*vs, &R[0x2C4C])) return;
    if (ps) Lier(*ps, R, &R[0x2C0C], cp, DkStage_Fragment);
    const bool tot = ps && ps->a_tot && peut_tot;
    if (lie.vs != vs || lie.ps != ps || lie.tot != tot) {
        const DkShader* s[2] = {&vs->shader, ps ? (tot ? &ps->tot : &ps->shader) : nullptr};
        dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, s, ps ? 2 : 1);
        lie.vs = vs, lie.ps = ps, lie.tot = tot;
        if (!vs->r.i.nattributs && !vs->r.s.nchamps) dkCmdBufBindVtxAttribState(cmd, nullptr, 0), sommets_lies.na = ~0u;
    }
#ifdef TRACE
    static u64* compte;
    static std::vector<std::tuple<u32, u32, u64>> noms_comptes;
    static DkGpuAddr gpu_compte;
    const bool compter = muet & 128 && mes.images == (u64)(borne_a ? borne_a : 1) && mes.dessins < 4000;
    if (compter && !compte) Allouer(U_DIVERS, 0x20000, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, (u8**)&compte, &gpu_compte);
    if (compter && borne_b < 1 << 30) { // dans une seule zone : borne_b = x << 16 | y, 24 pixels de côté
        const DkScissor z{(u32)borne_b >> 16, (u32)borne_b & 0xFFFF, 24, 24};
        dkCmdBufSetScissors(cmd, 0, &z, 1);
        lie.vue[0] = ~0u;
    }
    if (compter) dkCmdBufReportCounter(cmd, DkCounter_SamplesPassed, gpu_compte + mes.dessins * 32);
#endif
    const DkPrimitive p = prim == 19 ? DkPrimitive_Quads : prim == 6 ? DkPrimitive_TriangleStrip : DkPrimitive_Triangles;
    if (op == 0x2D) { if (attendre) Barriere(); if (!Muet(8, mes.dessins)) NoterTravail(false, mes.dessins, vs->r.i.hash, ps ? ps->r.i.hash : 0), dkCmdBufDraw(cmd, p, w[0], instances, 0, 0); }
    else if (op == 0x24 || op == 0x25) {                                 // w : adresse des arguments, taille du tampon d'indices
        const u64 args = w[0] | (u64)w[1] << 32;
        const u32 t = type_index & 1 ? 4 : 2;
        const DkGpuAddr ga = Gpu(args, 20), gi = op == 0x25 ? Gpu(base_index, w[2] * t) : 1;
        if (!ga || !gi) { NonGere("dessin indirect hors de la mémoire placée"); return; }
        LuParGpu(args, 20);
        if (op == 0x25) LuParGpu(base_index, w[2] * t), dkCmdBufBindIdxBuffer(cmd, t == 4 ? DkIdxFormat_Uint32 : DkIdxFormat_Uint16, gi);
        Lie("dessin indirect : arguments 0x%lx, indices 0x%lx, %u au plus", args, base_index, w[2]);
        Barriere(true);                                              // les arguments sont lus par la file, pas par un shader
        if (!Muet(8, mes.dessins)) {
            NoterTravail(false, mes.dessins, vs->r.i.hash, ps ? ps->r.i.hash : 0);
            if (op == 0x25) dkCmdBufDrawIndexedIndirect(cmd, p, ga); else dkCmdBufDrawIndirect(cmd, p, ga);
        }
    } else {
        const u32 t = type_index & 1 ? 4 : 2, n = op == 0x35 ? w[2] : w[3];
        const u64 a = base_index + (op == 0x35 ? (u64)w[1] * t : 0);
        const DkGpuAddr g = Gpu(a, n * t);
        if (!g) { NonGere("index hors de la mémoire placée"); return; }
        LuParGpu(a, n * t);
        Lie("indices : 0x%lx, %u de %u octets, base %d, %u instances", a, n, t, (int)R[0xA102], instances);
        if (attendre) Barriere();
        dkCmdBufBindIdxBuffer(cmd, t == 4 ? DkIdxFormat_Uint32 : DkIdxFormat_Uint16, g);
        if (!Muet(8, mes.dessins)) NoterTravail(false, mes.dessins, vs->r.i.hash, ps ? ps->r.i.hash : 0), dkCmdBufDrawIndexed(cmd, p, n, instances, 0, R[0xA102], 0);
    }
#ifdef TRACE
    if (compter) {
        dkCmdBufReportCounter(cmd, DkCounter_SamplesPassed, gpu_compte + mes.dessins * 32 + 16);
        noms_comptes.push_back({vs->r.i.hash, ps ? ps->r.i.hash : 0, op == 0x2D ? 0 : base_index + (op == 0x35 ? (u64)w[1] * 2 : 0)});
    }
    static u32 suivant;
    if (compte && mes.images == (u64)(borne_a ? borne_a : 1) + 2) while (suivant < noms_comptes.size()) { auto& [a, b, c] = noms_comptes[suivant]; Trace("PIXELS dessin %u vs %08x ps %08x : %lu, indices 0x%lx", suivant, a, b, compte[suivant * 4 + 2] - compte[suivant * 4], c); suivant++; }
#endif
    Ecrites(R);
    for (auto& e : ecrits) MarquerGpu(e.a, e.n, ++seq_ecriture);
    for (Surface* s : images_ecrites) s->seq = ++seq_ecriture;
    mes.dessins++;
}

// ---------------------------------------------------------------- calculs
static bool Remettre(const Compile& c, const u32* sh, u64 code, u32 x) {
    const Compile& e = *c.lot;
    Poste poste(P_SOMMETS);
    static Travail_ neuf;
    Travail_* t = &neuf;
    Aplatir(e, sh + 0x40, 2);
    if (!ap->r.empty()) return false;                             // une constante vient du GPU : calcul ordinaire
    memset(t->t, 0, sizeof t->t);
    memset(t->gpu, 0, sizeof t->gpu), memset(t->lu, 0, sizeof t->lu);
    t->e = c.lot.get(), t->nos = 0, t->elements = 0, t->image = (u32)mes.images, t->lance = false, t->sortie = 0, t->octets = 0;
    for (u32 i = 0; i < e.r.i.ntampons; i++) {
        const Tampon& q = e.tampons[i];
        if (q.type) continue;
        const Adresse a = Adresser(q, code);
        if (!i) t->elements = a.pas ? a.n / a.pas : 0;
        t->t[12 + q.unite] = std::max(a.n, 4u);
        const u8 sorte = e.places[i].sorte;
        if (a.n && !q.ecrit && EcritPar(a.a, a.n) > seq_fini) return false; // une entrée vient du GPU
        if (sorte == PLACE_PLAT) { Constantes(e.places[i], a); continue; }
        if (sorte == PLACE_ALIGNE) {                                  // recopié au lancement : quatre sur cinq ne se lancent jamais
            if (t->nos == 2 || !Contigu(a.a, a.n)) return false;
            t->os_de[t->nos] = i, t->os_a[t->nos] = a.a, t->os_n[t->nos++] = a.n;
            continue;
        }
        if (!a.n || (a.a & 15) || !(t->gpu[i] = Gpu(a.a, a.n, q.ecrit))) return false;
        if (q.ecrit) { if (t->octets) return false; t->sortie = a.a & 0xFFFFFFFFFFull, t->octets = a.n; }
        else t->lu[i] = a.a;
    }
    if (!t->octets) return false;
    t->elements = std::min(t->elements, x * 1024);
    memcpy(t->t + 24, ap->p, e.r.s.plat_mots * 4);
    mes.sommets_remis++;
    // ce que ce calcul recouvre n'a plus à être fait ; d'une image à l'autre il revient souvent à la même place
    auto& pr = Proche(t->sortie);
    if (pr.sortie != t->sortie) { auto it = remis.find(t->sortie); pr = {t->sortie, it == remis.end() ? nullptr : it->second.get()}; }
    if (Travail_* v = pr.t; v && (!v->lance || v->envoi != numero_envoi) && v->octets == t->octets) { *v = *t; return true; }
    for (auto it = remis.upper_bound(t->sortie + t->octets - 1); it != remis.begin();) { --it; if (it->second->sortie + it->second->octets <= t->sortie) break; if (it->second->lance) Differer([p = std::shared_ptr<Travail_>(std::move(it->second))] {}); if (auto& p = Proche(it->first); p.sortie == it->first) p = {}; it = remis.erase(it); }
    auto& place = remis[t->sortie];
    place = std::make_unique<Travail_>(*t);
    pr = {t->sortie, place.get()};
    Toucher(t->sortie, t->octets);
    for (u64 z = (t->sortie - JEU) >> 16; z <= (t->sortie - JEU + t->octets - 1) >> 16; z++) zones_remises[z] = 1;
    return true;
}
void ExecuterLot(const std::vector<Travail_*>& l) {
    static u32 t[170 * 96], g[16384];
    std::vector<Travail_*> r(l);
    std::stable_sort(r.begin(), r.end(), [](auto* a, auto* b) { return a->e < b->e; });
    for (size_t i = 0; i < r.size();) {
        const Compile& e = *r[i]->e;
        if (Fautif(true, e.r.i.hash, 0)) { i++; continue; }
        dernier_lot = e.r.i.hash;
        size_t f = i;
        u32 groupes = 0;
        DkGpuAddr base = ~0ull, haut = 0;
        for (; f < r.size() && r[f]->e == &e && f - i < 170; f++) {
            const u32 k = (r[f]->elements + 31) / 32;
            DkGpuAddr b = base, h = haut;
            for (u32 j = 0; j < 12; j++) if (r[f]->gpu[j]) b = std::min(b, r[f]->gpu[j]), h = std::max(h, r[f]->gpu[j] + r[f]->t[12 + e.tampons[j].unite]);
            if (f > i && (groupes + k > 16384 || h - b > 1ull << 32)) break;
            base = b, haut = h;
            for (u32 j = 0; j < k && groupes < 16384; j++) g[groupes++] = (u32)(f - i) << 16 | j;
        }
        for (size_t j = i; j < f; j++) {
            Travail_& q = *r[j];
            for (u32 k = 0; k < 12; k++) if (q.gpu[k]) q.t[k] = (u32)((q.gpu[k] - base) >> 2);
            for (u32 k = 0; k < q.nos; k++) { const Tranche o = Prendre(q.os_n[k] + 16); for (u64 p = q.os_a[k] & ~4095ull; p < q.os_a[k] + q.os_n[k]; p += 4096) Page(p); memcpy(o.cpu, Cpu(q.os_a[k]), q.os_n[k]); q.t[q.os_de[k]] = o.at / 4; }
            memcpy(t + (j - i) * 96, q.t, 96 * 4);
            Lie("sommets remis : shader %08x, sortie 0x%lx, %u octets, %u éléments", e.r.i.hash, q.sortie, q.octets, q.elements);
            for (u32 k = 0; k < 12; k++) if (q.t[k] || q.t[12 + k]) Lie("   tampon %u : début %u, taille %u%s", k, q.t[k], q.t[12 + k], q.gpu[k] ? "" : ", recopié ou absent");
        }
        if (groupes) {
            const u32 nt = ((u32)(f - i) * 384 + 255) & ~255u, ng = (groupes * 4 + 255) & ~255u;
            const Tranche o = Prendre(nt + ng);
            memcpy(o.cpu, t, (f - i) * 384), memcpy(o.cpu + nt, g, groupes * 4);
            const DkShader* s = &e.shader;
            dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &s, 1);
            const DkBufExtents ub[3] = {{o.gpu, 256}, {o.gpu, nt}, {o.gpu + nt, ng}}, sb[2] = {{gpu_anneau, taille_anneau}, {base, (u32)std::min<u64>((haut - base + 15) & ~15ull, 0xFFFFFFF0u)}};
            dkCmdBufBindUniformBuffers(cmd, DkStage_Compute, 0, ub, 3);
            dkCmdBufBindStorageBuffers(cmd, DkStage_Compute, 14, sb, 2);
            if (!Muet(4, mes.lots)) NoterTravail(true, mes.lots, e.r.i.hash, 1), dkCmdBufDispatchCompute(cmd, groupes, 1, 1);
            mes.lots++;
        }
        i = f;
    }
}

void Calculer(const u32* R, const u32* sh, u32 x, u32 y, u32 z) {
    Compile* e = EtagePour(sh - 0x2E00, 2);                              // seuls les registres de calcul servent
    Trace("calcul %u cs %08x", mes.calculs, e ? e->r.i.hash : 0);
    if (!e) return;
    if (Fautif(true, e->r.i.hash, 0)) return;
    etat_lie.clear();
    const u64 code = ((u64)sh[0x0C] | (u64)(sh[0x0D] & 0xFF) << 32) << 8;
    const auto image = [&](int k, bool ecrite) -> Surface* { // surface d'une image du shader, sans rien lier
        Aplatir(*e, sh + 0x40, 2);
        u32 t[8] = {};
        const int16_t n = ecrite ? e->stockage[k] : e->unites[k].image;
        lecture(&e->images[n].v, ap->p, t);
        if (!ecrite) return SurfaceA(AdresseImage(t));
        Surface* s = nullptr;
        VueEcrite(t, &s);
        return s;
    };
    const bool effets = reglages[R_EFFETS].valeur, ao = reglages[R_AO].valeur;
    switch (e->role) {
    case ROLE_TISSU: if (!reglages[R_TISSU].valeur || (reglages[R_TISSU].valeur == 2 && mes.images & 1)) return; break;
    case ROLE_AO: if (!ao) { for (u32 i = 0; i < e->r.i.nstockage; i++) Vider(image(i, true), 1, 1); return; } break;
    case ROLE_AO_FLOU: if (!ao) return; break;
    case ROLE_CAPSULES: if (!ao) return; break;
    case ROLE_PREPARE: if (!effets) return; break;
    case ROLE_FLOU: if (!effets) { u32 t[8] = {}; Aplatir(*e, sh + 0x40, 2); lecture(&e->images[e->stockage[0]].v, ap->p, t); sortie_flou = AdresseImage(t); return; } break;
    case ROLE_BLOOM: if (!effets) return; break;
    case ROLE_MOUVEMENT: if (!effets) { for (u32 i = 0; i < e->r.i.nstockage; i++) Vider(image(i, true), 0, 1); return; } break;
    case ROLE_ECRAN: if (reglages[R_AGRANDIR].valeur >= 0) { Surface *s = image(0, false); Aplatir(*e, sh + 0x40, 2); u32 t[8] = {}; lecture(&e->images[e->stockage[0]].v, ap->p, t); if (s && s->seq) { alias_ecran[AdresseImage(t)] = s->adresse; return; } } break;
    case ROLE_COPIE: {
        Aplatir(*e, sh + 0x40, 2);
        Adresse de{}, vers{};
        for (u32 i = 0; i < e->r.i.ntampons; i++) if (!e->tampons[i].type) (e->tampons[i].ecrit ? vers : de) = Adresser(e->tampons[i], code, true);
        static u64 derniere;                                         // adresse : la surface peut être refaite entre-temps
        Trace("COPIE 0x%lx vers 0x%lx, %u octets, surface %p stencil %d seq %u", de.a, vers.a, de.n, de.a ? SurfaceA(de.a) : nullptr, de.a && SurfaceA(de.a) && SurfaceA(de.a)->stencil == de.a, de.a && SurfaceA(de.a) ? SurfaceA(de.a)->seq : 0);
        if (Surface* s = de.a ? SurfaceA(de.a) : nullptr) {
            if (s->stencil == de.a) { if (Surface* d = derniere ? SurfaceA(derniere) : nullptr) NoterStencil(d, vers.a); return; } // la copie de la profondeur a pris le stencil avec elle
            Surface* d = SurfacePour(vers.a, s->l, s->h, 1, s->format, s->profondeur, false);
            if (d && s->seq) { CopieDeSurface(s, d), derniere = d->adresse; for (u32& m : d->meta) m = compte_metas; } // un effacement d'avant la copie est périmé
            return;
        }
        break;
    }
    default: break;
    }
    // Un lot écrit par une fenêtre sur toute la mémoire du jeu : Ryujinx la recopierait entière par-dessus ce que le processeur vient d'écrire.
    if (e->lot && y == 1 && z == 1 && !reglages[R_DIRECTS].valeur && (!emulateur || Muet(1, 0)) && Remettre(*e, sh, code, x)) return;
    attendre = false;
    ecrits.clear(), images_ecrites.clear();
    liees.clear();
    const float avant = ech_cible;
    ech_cible = 1;
    Lier(*e, R, sh + 0x40, code, DkStage_Compute);
    ech_cible = avant;
    lie.cle_cible[0] = ~0u;                                             // liees ne correspond plus aux cibles
    if (attendre) Barriere();
    const DkShader* s = &e->shader;
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, &s, 1);
    if (!Muet(2, mes.calculs)) NoterTravail(true, mes.calculs, e->r.i.hash, 0), dkCmdBufDispatchCompute(cmd, x, y, z);
    calculs_envoi++;
    Trace("lance %u : %ux%ux%u", mes.calculs, x, y, z);
    ++seq_ecriture;
    for (auto& w : ecrits) { MarquerGpu(w.a, w.n, seq_ecriture); if (!e->r.i.nstockage && e->role != ROLE_COPIE) EcritureMeta(w.a, w.n); } // un CMASK ou un HTILE recopié n'est pas un effacement
    for (Surface* i : images_ecrites) i->seq = seq_ecriture;
    mes.calculs++;
}

// ---------------------------------------------------------------- fin d'image
static DkShader nus[5];                                                  // plein.vert, lisser, catmull, agrandir, copier
extern double attente_ms;
extern DkSwapchain chaine;
extern DkImage ecrans[3];
static u8* a_relever;
static const u32* bandeau;
static u32 haut_bandeau;
void rendu_test_relever(u8* v) { a_relever = v; }
static std::mutex m_bandeau;                                          // le moteur le change pendant que le rendu le copie
void rendu_test_bandeau(const u32* p, u32 h) { std::lock_guard l(m_bandeau); bandeau = p, haut_bandeau = p ? h : 0; }
static void DessinerPlein(const DkImageView& vers, u32 l, u32 h, Surface* s, const DkShader* ps, bool bgr) {
    const DkImageView* pv = &vers;
    dkCmdBufBindRenderTargets(cmd, &pv, 1, nullptr);
    const DkViewport vp{0, 0, (float)l, (float)h, 0, 1};
    const DkViewportSwizzle sw{DkSwizzle_PositiveX, DkSwizzle_PositiveY, DkSwizzle_PositiveZ, DkSwizzle_PositiveW};
    const DkScissor sc{0, 0, l, h};
    dkCmdBufSetViewports(cmd, 0, &vp, 1), dkCmdBufSetViewportSwizzles(cmd, 0, &sw, 1), dkCmdBufSetScissors(cmd, 0, &sc, 1);
    DkRasterizerState rs;
    dkRasterizerStateDefaults(&rs);
    rs.cullMode = DkFace_None;
    DkColorState cs;
    dkColorStateDefaults(&cs);
    DkColorWriteState cw;
    dkColorWriteStateDefaults(&cw);
    DkDepthStencilState ds;
    dkDepthStencilStateDefaults(&ds);
    ds.depthTestEnable = ds.depthWriteEnable = false;
    dkCmdBufBindRasterizerState(cmd, &rs), dkCmdBufBindColorState(cmd, &cs), dkCmdBufBindColorWriteState(cmd, &cw), dkCmdBufBindDepthStencilState(cmd, &ds);
    dkCmdBufBindVtxAttribState(cmd, nullptr, 0);
    const DkShader* sh[2] = {&nus[0], ps};
    dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, sh, 2);
    const Tranche t = Prendre(256);
    const float r[8] = {1.f / s->rl, 1.f / s->rh, (float)s->rl, (float)s->rh, bgr ? 1.f : 0.f};
    memcpy(t.cpu, r, sizeof r);
    const DkBufExtents ub{t.gpu, 256};
    dkCmdBufBindUniformBuffers(cmd, DkStage_Fragment, 0, &ub, 1);
    const DkResHandle h1 = dkMakeTextureHandle(VueSurface(s), 0);
    dkCmdBufBindTextures(cmd, DkStage_Fragment, 0, &h1, 1);
    dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
    Oublier();
}
void Presenter(u64 adresse) {
    if (file_perdue) Soumettre();                               // répare la file avant de demander un écran
    if (pas_a_pas) AttendreFin();
    if (file_perdue) return Soumettre();                        // plus de file : l'image est abandonnée, ses rappels se font quand même
    const u64 debut = armGetSystemTick();
    m_queue.lock();
    const int k = dkQueueAcquireImage(file_gpu, chaine);
    m_queue.unlock();
    attente_ms += Ms(armGetSystemTick() - debut);              // l'écran, pas du travail
    if (k < 0) return;
    DkImageView v;
    dkImageViewDefaults(&v, &ecrans[k]);
    Surface* s = nullptr;
    bool compose = false;
    if (auto it = alias_ecran.find(adresse); it != alias_ecran.end()) s = SurfaceA(it->second), compose = true;
    if (!s || !s->seq) s = SurfaceA(adresse), compose = false;
    if (s && s->seq) {
        if (compose && reglages[R_LISSER].valeur) {
            Surface* i = SurfacePour(1, s->rl, s->rh, 1, DkImageFormat_RGBA8_Unorm, false, false);
            if (i) { Barriere(); DessinerPlein(VueCible(i, 0), i->rl, i->rh, s, &nus[1], false); i->seq = ++seq_ecriture; s = i; }
        }
        Barriere();
        const int a = reglages[R_AGRANDIR].valeur;
        DessinerPlein(v, 1280, 720, s, &nus[!compose || a <= 0 ? 4 : a == 1 ? 2 : 3], !compose); // tampon d'écran de la PS4 : bleu en premier
    } else {
        NonGere("image présentée sans surface : 0x%lx", adresse);
        const DkImageView* pv = &v;
        dkCmdBufBindRenderTargets(cmd, &pv, 1, nullptr);
        const DkScissor t{0, 0, 1280, 720};
        dkCmdBufSetScissors(cmd, 0, &t, 1);
        const float f[4] = {0.2f, 0, 0.2f, 1};
        dkCmdBufClearColor(cmd, 0, 15, f);
        Oublier();
    }
    const auto poser = [&] {
        std::lock_guard l(m_bandeau);
        if (!bandeau) return;
        const Tranche o = Prendre(1280 * haut_bandeau * 4, 512);
        memcpy(o.cpu, bandeau, 1280 * haut_bandeau * 4);
        const DkImageRect r{0, 0, 0, 1280, haut_bandeau, 1};
        const DkCopyBuf d{o.gpu, 0, 0};
        Barriere(true);
        dkCmdBufCopyBufferToImage(cmd, &d, &v, &r, 0);
    };
    if (haut_bandeau == 720) poser();                          // un écran entier se relève avec son texte, une image sans son bandeau
    if (a_relever) {
        static DkMemBlock b;
        static u8* c;
        static DkGpuAddr g;
        if (!b) b = Allouer(U_ECRAN, 1280 * 720 * 4, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, &c, &g);
        Barriere(true);
        const DkImageRect r{0, 0, 0, 1280, 720, 1};
        const DkCopyBuf d{g, 0, 0};
        dkCmdBufCopyImageToBuffer(cmd, &v, &r, &d, 0);
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_L2Cache);
        Relever([vers = a_relever] { memcpy(vers, c, 1280 * 720 * 4); });
        a_relever = nullptr;
    }
    if (haut_bandeau != 720) poser();
    Soumettre();
    m_queue.lock();
    if (!dkQueueIsInErrorState(file_gpu)) dkQueuePresentImage(file_gpu, chaine, k);
    m_queue.unlock();
    mortes.clear();
}

void OuvrirDessins() {
    u8* c;
    DkGpuAddr g;
    Allouer(U_DIVERS, 0x30000, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, &c, &g);
    memset(c, 0, 0x30000);
    rebut = {c, g, 0};                                                  // 128 Kio de zéros et de rebut, puis le GDS
    gpu_gds = g + 0x20000, cpu_gds = c + 0x20000;
    const u8* const d[5] = {plein_vert_dksh, lisser_frag_dksh, catmull_frag_dksh, agrandir_frag_dksh, copier_frag_dksh};
    const size_t n[5] = {plein_vert_dksh_size, lisser_frag_dksh_size, catmull_frag_dksh_size, agrandir_frag_dksh_size, copier_frag_dksh_size};
    for (int i = 0; i < 5; i++) if (!ChargerCode(&nus[i], d[i], (u32)n[i], false)) Dire("[rendu] shader de fin d'image %d refusé", i);
    Oublier();
}
