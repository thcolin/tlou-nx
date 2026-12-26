// Mémoire du jeu vue par le processeur et par le GPU, et suivi de qui l'a écrite.
#include <functional>
#include <malloc.h>
#include "interne.h"
NvAddressSpace* EspaceGpu(DkDevice d);

Placement placements[NBLOCS];
u32* pages[NBLOCS];
u32 seq_ecriture = 1, seq_fini, seq_barriere;
DkGpuAddr gpu_jeu;
static u32* propres[NBLOCS];                                 // par page : numéro du dernier vidage
u32 vidage = 1, epoque = 1;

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
        if (emulateur) {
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
static DkGpuAddr AdresseBloc(u64 b) { return gpu_jeu + ((emulateur ? placements[b].vers - 1 : b) << BLOC); }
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
    if (emulateur && !placements[b].vers && !ecrit) return 0;
    for (u64 i = b; i <= f; i++) {
        if (placements[i].gpu || (emulateur && !placements[i].vers && !ecrit)) continue;
        if (ecrit && !Cpu(JEU + (i << BLOC))) {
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
void Placer(u64 a, u64 n, u8* cpu) { epoque++; for (u64 i = 0; i < n >> BLOC; i++) placements[NumBloc(a) + i].cpu = cpu + (i << BLOC); if (emulateur) for (u64 i = 0; i < n >> BLOC; i++) placements[NumBloc(a) + i].vers = (u32)((cpu - reserve) >> BLOC) + i + 1, placements[NumBloc(a) + i].gpu = true; }
void Retirer(u64 a, u64 n) {
    epoque++;
    for (u64 b = NumBloc(a), f = NumBloc(a + n - 1); b <= f && f < NBLOCS; b++) {
        Placement& p = placements[b];
        if (p.gpu && !emulateur) nvAddressSpaceUnmap(EspaceGpu(dev), AdresseBloc(b)), nvMapClose(&p.carte);
        p = {};
        free(pages[b]), pages[b] = nullptr;
    }
}
void MarquerGpu(u64 a, u64 n, u32 seq) {
    if (!n) return;
    if (NumBloc(a) >= NBLOCS || NumBloc(a + n - 1) >= NBLOCS) return;
    epoque++;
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
    if (!n || reglages[R_CACHE_CPU].valeur != 1) return;
    if (NumBloc(a) >= NBLOCS || NumBloc(a + n - 1) >= NBLOCS) return;
    a = (a & 0xFFFFFFFFFFull) - JEU;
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
