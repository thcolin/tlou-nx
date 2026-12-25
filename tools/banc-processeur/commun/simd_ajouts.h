// Aides pour simd_ajouts.py.
#ifndef SIMD_AJOUTS_H
#define SIMD_AJOUTS_H
#include <stdlib.h>
#include "x64ctx.h"
// L'horloge est lue, pour son coût, mais la valeur est fixe : les captures doivent se rejouer à l'identique.
#ifdef __SWITCH__ // Horizon interdit cntvct_el0 aux programmes
#define COMPTEUR "cntpct_el0"
#else
#define COMPTEUR "cntvct_el0"
#endif
static inline uint64_t x64_tsc(void) { uint64_t t; __asm__ volatile("mrs %0, " COMPTEUR : "=r"(t)); return (t & 0) + 0x4000000000ull; }
static inline float xv_demi(uint16_t h) { float r; __asm__("fcvt %s0, %h1" : "=w"(r) : "w"(h)); return r; }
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
