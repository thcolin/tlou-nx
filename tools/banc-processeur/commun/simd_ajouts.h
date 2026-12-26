// Aides pour simd_ajouts.py.
#ifndef SIMD_AJOUTS_H
#define SIMD_AJOUTS_H
#include <stdlib.h>
#include "x64ctx.h"
// L'horloge est lue, pour son coût, mais la valeur est fixe : les captures doivent se rejouer à l'identique.
// cntfrq_el0 : même prix que le compteur, et permis partout (Horizon interdit cntvct_el0, Linux cntpct_el0).
#ifndef PORTAGE
#define COMPTEUR "cntfrq_el0"
static inline uint64_t x64_tsc(void) { uint64_t t; __asm__ volatile("mrs %0, " COMPTEUR : "=r"(t)); return (t & 0) + 0x4000000000ull; }
static inline void x64_pause(X64Ctx *ctx) { (void)ctx; }
#endif
// Boucles du jeu qui ne font que lire (appels.py) : relire à chaque tour, et céder la main quand c'est une attente.
#if defined(PORTAGE) && defined(__ELF__) // l'adresse est gardée pour controle.py : cette boucle relit bien la mémoire
#define X64_RELIRE() __asm__ volatile("1:.pushsection .portage_relire,\"awR\";.quad 1b;.popsection" ::: "memory")
#else
#define X64_RELIRE() __asm__ volatile("" ::: "memory")
#endif
#define X64_FIGE() X64_RELIRE()
#define X64_ATTENDRE(ctx) do { X64_RELIRE(); x64_pause(ctx); } while (0)
static inline float xv_demi(uint16_t h) { float r; __asm__("fcvt %s0, %h1" : "=w"(r) : "w"(h)); return r; }
// 1/sqrt et 1/x exacts : ce qu'OlympusPort calculait dans les fonctions en 256 bits, ailleurs c'est l'estimation de
// l'ARM affinée d'un pas, comme PS4Recomp. Seulement pour preuve.py.
static inline xv_f32 xv_rsqrt4_exact(xv_u32 a) { return (xv_f32)vdivq_f32(vdupq_n_f32(1.0f), vsqrtq_f32((float32x4_t)a)); }
static inline xv_f32 xv_rcp4_exact(xv_u32 a) { return (xv_f32)vdivq_f32(vdupq_n_f32(1.0f), (float32x4_t)a); }
// Un flottant dans la voie basse, les autres voies quelconques : aucune instruction.
#ifdef __clang__
static inline xv_f32 xv_bas_f32(float x) { xv_f32 v; v[0] = x; return v; }
static inline xv_f64 xv_bas_f64(double x) { xv_f64 v; v[0] = x; return v; }
#else
static inline xv_f32 xv_bas_f32(float x) { xv_f32 v; __asm__("" : "=w"(v) : "0"(x)); return v; }
static inline xv_f64 xv_bas_f64(double x) { xv_f64 v; __asm__("" : "=w"(v) : "0"(x)); return v; }
#endif
// rsqrtps et rcpps quand FPCR.FZ est mis : mêmes résultats que xv_rsqrt4 et xv_rcp4 d'OlympusPort
static inline xv_f32 xv_rsqrt4_fz(xv_u32 a) {
    const float32x4_t x = (float32x4_t)a, e = vrsqrteq_f32(x);
    return (xv_f32)vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(e, e), x));
}
static inline xv_f32 xv_rcp4_fz(xv_u32 a) {
    const float32x4_t x = (float32x4_t)a, e = vrecpeq_f32(x);
    return (xv_f32)vmulq_f32(e, vrecpsq_f32(x, e));
}
// xv_fcmp sans passer par le double
static inline int xv_fcmp32(float a, float b, int pred) {
    switch (pred & 0xf) {
    case 0x0: return a == b;
    case 0x1: return a < b;
    case 0x2: return a <= b;
    case 0x3: return __builtin_isunordered(a, b);
    case 0x4: return a != b;
    case 0x5: return !(a < b);
    case 0x6: return !(a <= b);
    case 0x7: return !__builtin_isunordered(a, b);
    case 0x8: return !(a < b) && !(a > b);
    case 0x9: return !(a >= b);
    case 0xa: return !(a > b);
    case 0xb: return 0;
    case 0xc: return a < b || a > b;
    case 0xd: return a >= b;
    case 0xe: return a > b;
    default: return 1;
    }
}
// movmskps
static inline uint32_t xv_signes(xv_u32 a) {
    static const int32_t rang[4] = {0, 1, 2, 3};
    return vaddvq_u32(vshlq_u32(vshrq_n_u32((uint32x4_t)a, 31), vld1q_s32(rang)));
}
// movss : quatre octets, le reste à zéro. gcc passait par un registre nul et une insertion.
static inline xv128 xv_ld4(uint64_t adresse) {
#ifdef __clang__
    return (xv128)vsetq_lane_f32(*(const float *)adresse, vdupq_n_f32(0), 0);
#else
    xv128 v;
    __asm__("ldr %s0, %1" : "=w"(v) : "m"(*(const float *)adresse));
    return v;
#endif
}
// vpermilps avec un registre pour masque
static inline xv_u32 xv_permilvar(xv_u32 a, xv_u32 b) {
    const uint32x4_t i = vandq_u32((uint32x4_t)b, vdupq_n_u32(3));
    const uint8x16_t o = vreinterpretq_u8_u32(vmlaq_u32(vdupq_n_u32(0x03020100), i, vdupq_n_u32(0x04040404)));
    return (xv_u32)vreinterpretq_u32_u8(vqtbl1q_u8((uint8x16_t)a, o));
}
// dpps en trois instructions : produit, puis deux additions par paires, dans l'ordre d'x86
static inline xv_f32 xv_dp4(xv_u32 a, xv_u32 b, int garde, int voies) {
    static const uint32_t M[16][4] = {
#define L(n) {(n) & 1 ? ~0u : 0, (n) & 2 ? ~0u : 0, (n) & 4 ? ~0u : 0, (n) & 8 ? ~0u : 0}
        L(0), L(1), L(2), L(3), L(4), L(5), L(6), L(7), L(8), L(9), L(10), L(11), L(12), L(13), L(14), L(15)
#undef L
    };
    float32x4_t t = vmulq_f32((float32x4_t)a, (float32x4_t)b);
    if (garde != 15) t = (float32x4_t)vandq_u32((uint32x4_t)t, vld1q_u32(M[garde]));
    t = vpaddq_f32(t, t);
    t = vpaddq_f32(t, t);
    if (voies != 15) t = (float32x4_t)vandq_u32((uint32x4_t)t, vld1q_u32(M[voies]));
    return (xv_f32)t;
}
#endif
