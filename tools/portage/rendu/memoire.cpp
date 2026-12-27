// Mémoire du jeu vue par le processeur et par le GPU, et suivi de qui l'a écrite.
#include <functional>
#include <malloc.h>
#include "interne.h"
NvAddressSpace* EspaceGpu(DkDevice d);

// L'émulateur a deux emplois : le banc d'essai, sans moteur, où la mémoire est une seule réserve, et le moteur, qui place la sienne.
static bool Banc() { return emulateur && !cfg.base; }
Placement placements[NBLOCS];
u32* pages[NBLOCS];
u32 seq_ecriture = 1, seq_fini, seq_barriere;
DkGpuAddr gpu_jeu;
static u32* propres[NBLOCS];                                 // par page : numéro du dernier vidage
u32 vidage = 1, epoque = 1, tout_propre;
u32 zones[NZONES];
u8 zones_remises[NZONES];
void Toucher(u64 a, u64 n) {
    epoque++;
    const u64 d = ((a & 0xFFFFFFFFFFull) - JEU) >> 16, f = ((a & 0xFFFFFFFFFFull) - JEU + n - 1) >> 16;
    if (n && f < NZONES) for (u64 z = d; z <= f; z++) zones[z] = epoque;
}

bool OuvrirMemoire() {
    const Result r = nvAddressSpaceAlloc(EspaceGpu(dev), true, JEU_TAILLE, &gpu_jeu);
    if (R_FAILED(r)) Dire("[rendu] 8,3 Gio d'adresses refusés par le GPU : 0x%x", r);
    return R_SUCCEEDED(r);
}
// Banc d'essai : la mémoire du jeu vient d'une seule réserve. Ryujinx recopie un grand tampon comme s'il était d'un seul tenant en
// mémoire, et ne sait pas lire un trou : pour lui, le GPU voit la réserve entière, dans l'ordre. La console n'en a pas besoin.
constexpr u32 RESERVE = 450;                                 // blocs de 2 Mio
static u8* reserve;
static u32 pris;
u8* rendu_test_reserver(uint64_t n) {
    if (!reserve) {
        static NvMap carte;
        if (!(reserve = (u8*)memalign(1 << BLOC, (u64)RESERVE << BLOC))) return nullptr;
        if (Banc()) {
            Result r = nvMapCreate(&carte, reserve, RESERVE << BLOC, 0x20000, NvKind_Pitch, true);
            if (R_SUCCEEDED(r)) r = nvAddressSpaceMapFixed(EspaceGpu(dev), nvMapGetHandle(&carte), true, NvKind_Pitch, gpu_jeu);
            if (R_FAILED(r)) Dire("[rendu] réserve refusée par le GPU : 0x%x", r);
        }
    }
    const u32 k = (u32)((n + (1u << BLOC) - 1) >> BLOC);
    if (pris + k > RESERVE) return nullptr;
    u8* m = reserve + ((u64)pris << BLOC);
    pris += k;
    memset(m, 0, (u64)k << BLOC);
    armDCacheFlush(m, (u64)k << BLOC);
    return m;
}
static DkGpuAddr AdresseBloc(u64 b) { return gpu_jeu + ((Banc() ? placements[b].vers - 1 : b) << BLOC); }
static bool Relier(u64 b) { // un bloc placé par le processeur, vu par le GPU
    Placement& p = placements[b];
    u8* c = Cpu(JEU + (b << BLOC));
    if (!c) return false;
    Result r = nvMapCreate(&p.carte, c, 1u << BLOC, 0x20000, NvKind_Pitch, true);
    if (R_SUCCEEDED(r)) r = nvAddressSpaceMapFixed(EspaceGpu(dev), nvMapGetHandle(&p.carte), true, NvKind_Pitch, AdresseBloc(b));
    if (R_FAILED(r)) { NonGere("bloc refusé par le GPU : 0x%x", r); return false; }
    return p.gpu = true;
}
DkGpuAddr Gpu(u64 a, u32 n, bool ecrit) {
    const u64 b = NumBloc(a), f = NumBloc(a + std::max(n, 1u) - 1);
    if (b >= NBLOCS || f >= NBLOCS) return 0;
    if (Banc() && !placements[b].vers && !ecrit) return 0;
    for (u64 i = b; i <= f; i++) {
        if (placements[i].gpu || (Banc() && !placements[i].vers && !ecrit)) continue;
        if ((ecrit || (emulateur && !Banc())) && !Cpu(JEU + (i << BLOC))) { // Ryujinx ne sait pas lire un trou
            if (cfg.placer) cfg.placer(JEU + (i << BLOC), 1u << BLOC);
            else if (!cfg.base) if (u8* m = rendu_test_reserver(1 << BLOC)) Placer(JEU + (i << BLOC), 1u << BLOC, m); // banc d'essai
        }
        if (!placements[i].gpu && !Relier(i) && ecrit) return 0;
    }
    return AdresseBloc(b) + (a & ((1u << BLOC) - 1));
}
bool Contigu(u64 a, u64 n) {
    const u64 b = NumBloc(a), f = NumBloc(a + (n ? n : 1) - 1);
    const u8* c = b < NBLOCS && f < NBLOCS ? Cpu(JEU + (b << BLOC)) : nullptr;
    if (!c) return false;
    for (u64 i = b + 1; i <= f; i++) if (Cpu(JEU + (i << BLOC)) != c + ((i - b) << BLOC)) return false;
    return true;
}
constexpr u32 PAGES = 32768, PAR_BLOC = 1u << (BLOC - 18), RANGS = 2047;
static VueJeu vue_jeu;
static u32* table_jeu;
static u16 rang_de[NBLOCS];                                   // place du bloc dans la vue, 0 : absent ; le rang 0 n'est jamais relié et se lit à zéro
static bool rang_pris[RANGS + 1];
const VueJeu& VueDuJeu() {
    VueJeu& v = vue_jeu;
    static u32 vu;
    if (!v.table) {
        Allouer(U_DIVERS, PAGES * 4, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, (u8**)&table_jeu, &v.table);
        if (Banc()) v.vue = gpu_jeu, v.taille = RESERVE << BLOC;
        else if (R_FAILED(nvAddressSpaceAlloc(EspaceGpu(dev), true, 4ull << 30, &v.vue))) NonGere("4 Gio d'adresses refusés pour les pointeurs du jeu");
        if (emulateur && !Banc() && Gpu(JEU + JEU_TAILLE - (8ull << BLOC), 1)) // un bloc à zéro au rang 0 : Ryujinx tombe sur une adresse non reliée
            nvAddressSpaceMapFixed(EspaceGpu(dev), nvMapGetHandle(&placements[NBLOCS - 8].carte), true, NvKind_Pitch, v.vue);
        for (u32 i = 0; i < PAGES; i++) table_jeu[i] = Banc() ? (RESERVE - 1) << BLOC : 0;
    }
    if (!table_jeu || vu == vidage) return v;                               // le jeu ne place pas de bloc au milieu d'un envoi
    vu = vidage;
    if (cfg.blocs && v.figee) { // rien de neuf si aucun bloc ne s'est placé depuis
        static u64 avant;
        u64 h = 0;
        const u64* q = (const u64*)(uintptr_t)(cfg.blocs + (JEU >> BLOC));
        for (u32 i = 0; i < NBLOCS / 8; i++) h = (h ^ q[i]) * 0x100000001B3ull, h ^= h >> 32;
        if (h == avant) return v;
        avant = h;
    }
    for (u32 b = 0; b < PAGES / PAR_BLOC; b++) {
        if (rang_de[b] || !Cpu(JEU + ((u64)b << BLOC)) || !Gpu(JEU + ((u64)b << BLOC), 1)) continue;
        if (emulateur && !Banc() && v.figee) { // Ryujinx perd un tampon quand il s'agrandit sous une vue morcelée : elle ne bouge plus
            Dire("[rendu] bloc 0x%x placé après la vue des pointeurs", (u32)((JEU >> BLOC) + b));
            rang_de[b] = 0xFFFF;
            continue;
        }
        u32 o;
        u32 r = 1;
        if (Banc()) o = (placements[b].vers - 1) << BLOC;
        else {
            while (r <= RANGS && rang_pris[r]) r++;
            if (r > RANGS || !v.vue || R_FAILED(nvAddressSpaceMapFixed(EspaceGpu(dev), nvMapGetHandle(&placements[b].carte), true, NvKind_Pitch, v.vue + ((u64)r << BLOC)))) { NonGere("bloc absent de la vue des pointeurs"); continue; }
            rang_pris[r] = true, o = r << BLOC, v.taille = std::max(v.taille, (r + 1) << BLOC);
        }
        for (u32 k = 0; k < PAR_BLOC; k++) table_jeu[b * PAR_BLOC + k] = o + (k << 18);
        rang_de[b] = (u16)r;
    }
    v.figee = v.taille;
    return v;
}
void Placer(u64 a, u64 n, u8* cpu) { Toucher(a, n); for (u64 i = 0; i < n >> BLOC; i++) placements[NumBloc(a) + i].cpu = cpu + (i << BLOC); if (Banc()) for (u64 i = 0; i < n >> BLOC; i++) placements[NumBloc(a) + i].vers = (u32)((cpu - reserve) >> BLOC) + i + 1, placements[NumBloc(a) + i].gpu = true; }
void Retirer(u64 a, u64 n) {
    Toucher(a, n);
    for (u64 b = NumBloc(a), f = NumBloc(a + n - 1); b <= f && f < NBLOCS; b++) {
        Placement& p = placements[b];
        if (rang_de[b]) {
            for (u32 k = 0; k < PAR_BLOC; k++) table_jeu[b * PAR_BLOC + k] = 0;
            if (!Banc()) nvAddressSpaceUnmap(EspaceGpu(dev), vue_jeu.vue + ((u64)rang_de[b] << BLOC)), rang_pris[rang_de[b]] = false;
            rang_de[b] = 0;
        }
        if (p.gpu && !Banc()) nvAddressSpaceUnmap(EspaceGpu(dev), AdresseBloc(b)), nvMapClose(&p.carte);
        p = {};
        free(pages[b]), pages[b] = nullptr;
    }
}
void MarquerGpu(u64 a, u64 n, u32 seq) {
    if (!n) return;
    if (NumBloc(a) >= NBLOCS || NumBloc(a + n - 1) >= NBLOCS) return;
    Toucher(a, n);
    a = (a & 0xFFFFFFFFFFull) - JEU;
    for (u64 p = a >> 12; p <= (a + n - 1) >> 12; p++) {
        u32*& t = pages[p >> 9];
        if (!t && !(t = (u32*)calloc(512, 4))) return;
        t[p & 511] = seq;
    }
}
u32 EcritPar(u64 a, u64 n) {
    if (!n) return 0;
    if (NumBloc(a) >= NBLOCS || NumBloc(a + n - 1) >= NBLOCS) return 0;
    a = (a & 0xFFFFFFFFFFull) - JEU;
    u32 m = 0;
    for (u64 p = a >> 12, f = (a + n - 1) >> 12; p <= f; p++) {
        const u32* t = pages[p >> 9];
        if (!t) { p |= 511; continue; }
        m = std::max(m, t[p & 511]);
    }
    return m;
}
void Propre(u64 a, u64 n) {
    if (!n || !reglages[R_CACHE_CPU].valeur || tout_propre == vidage) return;
    if (NumBloc(a) >= NBLOCS || NumBloc(a + n - 1) >= NBLOCS) return;
    a = (a & 0xFFFFFFFFFFull) - JEU;
    { // presque toujours, tout est déjà vidé
        u64 p = a >> 12;
        const u64 f = (a + n - 1) >> 12;
        while (p <= f && propres[p >> 9] && propres[p >> 9][p & 511] == vidage) p++;
        if (p > f) return;
    }
    Poste poste(P_CACHE);
    u64 debut = 0, fin = 0;                                  // pages 4 Kio à vider, d'un seul tenant
    const u64 t0 = armGetSystemTick();
    const auto vider = [&] { if (fin > debut) { armDCacheFlush(Cpu(JEU + (debut << 12)), (fin - debut) << 12); mes.octets_vides_kio += (fin - debut) * 4; } debut = fin = 0; };
    for (u64 p = a >> 12, f = (a + n - 1) >> 12; p <= f; p++) {
        u32*& t = propres[p >> 9];
        if (!t && !(t = (u32*)calloc(512, 4))) return;
        if (t[p & 511] == vidage || !Cpu(JEU + (p << 12))) { vider(); continue; }
        t[p & 511] = vidage;
        if (fin != p || !Contigu(JEU + (debut << 12), (p + 1 - debut) << 12)) vider(), debut = p;
        fin = p + 1;
    }
    vider();
    mes.cache_ms += Ms(armGetSystemTick() - t0);
}
