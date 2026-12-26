// Mémoire du jeu vue par le processeur et par le GPU, et suivi de qui l'a écrite.
#include <functional>
#include <malloc.h>
#include "interne.h"
NvAddressSpace* EspaceGpu(DkDevice d);

Placement placements[NBLOCS];
u32* pages[NBLOCS];
u32 seq_ecriture = 1, seq_fini, seq_barriere;
DkGpuAddr gpu_jeu;
static u8* propres[NBLOCS];                                  // par page : numéro d'image du dernier vidage

bool OuvrirMemoire() {
    const Result r = nvAddressSpaceAlloc(EspaceGpu(dev), true, JEU_TAILLE, &gpu_jeu);
    if (R_FAILED(r)) Dire("[rendu] 8 Gio d'adresses refusés par le GPU : 0x%x", r);
    return R_SUCCEEDED(r);
}
// Ryujinx ne sait pas lire un trou : pour lui, les blocs se suivent et finissent par 64 Mio de rebut. La console lit des zéros dans un trou.
static u32 serres;
static NvMap rebuts;
static void Serrer(u64 b, u64 n) {
    static u8* m;
    constexpr u32 R = 32;
    if (!m && (!(m = (u8*)memalign(1 << BLOC, 1 << BLOC)) || (memset(m, 0, 1 << BLOC), R_FAILED(nvMapCreate(&rebuts, m, 1u << BLOC, 0x20000, NvKind_Pitch, true))))) return Dire("[rendu] rebut refusé");
    if (serres) for (u32 i = 0; i < R; i++) nvAddressSpaceUnmap(EspaceGpu(dev), gpu_jeu + ((u64)(serres + i) << BLOC));
    for (u64 i = b; i < b + n; i++) placements[i].vers = ++serres;
    for (u32 i = 0; i < R; i++) nvAddressSpaceMapFixed(EspaceGpu(dev), nvMapGetHandle(&rebuts), true, NvKind_Pitch, gpu_jeu + ((u64)(serres + i) << BLOC));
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
    if (emulateur && !placements[b].vers) return 0;
    for (u64 i = b; i <= f; i++) {
        if (placements[i].gpu || (emulateur && !placements[i].vers)) continue;
        if (ecrit && cfg.placer && !Cpu(JEU + (i << BLOC))) cfg.placer(JEU + (i << BLOC), 1u << BLOC);
        if (!Relier(i) && ecrit) return 0;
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
void Placer(u64 a, u64 n, u8* cpu) { for (u64 i = 0; i < n >> BLOC; i++) placements[NumBloc(a) + i].cpu = cpu + (i << BLOC); if (emulateur) { Serrer(NumBloc(a), n >> BLOC); for (u64 i = 0; i < n >> BLOC; i++) Relier(NumBloc(a) + i); } }
void Retirer(u64 a, u64 n) {
    for (u64 b = NumBloc(a), f = NumBloc(a + n - 1); b <= f && f < NBLOCS; b++) {
        Placement& p = placements[b];
        if (p.gpu) nvAddressSpaceUnmap(EspaceGpu(dev), AdresseBloc(b)), nvMapClose(&p.carte);
        p = {};
        free(pages[b]), pages[b] = nullptr;
    }
}
void MarquerGpu(u64 a, u64 n, u32 seq) {
    if (!n) return;
    if (NumBloc(a) >= NBLOCS || NumBloc(a + n - 1) >= NBLOCS) return;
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
    const u8 image = (u8)(mes.images % 255 + 1);
    u64 debut = 0, fin = 0;                                  // pages 4 Kio à vider, d'un seul tenant
    const u64 t0 = armGetSystemTick();
    const auto vider = [&] { if (fin > debut) { armDCacheFlush(Cpu(JEU + (debut << 12)), (fin - debut) << 12); mes.octets_vides_kio += (fin - debut) * 4; } debut = fin = 0; };
    for (u64 p = a >> 12, f = (a + n - 1) >> 12; p <= f; p++) {
        u8*& t = propres[p >> 9];
        if (!t && !(t = (u8*)calloc(512, 1))) return;
        if (t[p & 511] == image || !Cpu(JEU + (p << 12))) { vider(); continue; }
        t[p & 511] = image;
        if (fin != p || !Contigu(JEU + (debut << 12), (p + 1 - debut) << 12)) vider(), debut = p;
        fin = p + 1;
    }
    vider();
    mes.cache_ms += Ms(armGetSystemTick() - t0);
}
