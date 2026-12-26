// SPDX-License-Identifier: GPL-2.0-or-later
// D'après x64ctx.h d'OlympusPort, https://github.com/KaueSantosOFC/OlympusPort
// Remplace le x64ctx.h d'OlympusPort : le code traduit et le moteur d'exécution de PS4Recomp partagent GuestContext.
#ifndef X64CTX_H
#define X64CTX_H
#include <stddef.h>
#include <stdint.h>
#include "recomp_context.h"

typedef GuestContext X64Ctx;

typedef void (*X64Func)(X64Ctx *);
typedef struct { uint64_t rva; X64Func func; } X64DispatchEntry;
extern const X64DispatchEntry g_x64_dispatch_table[];
extern const size_t g_x64_dispatch_count;

register uint64_t x64_base __asm__("x28");
#define X64_HOTE(a) ((uint64_t)(a) + x64_base)
#define X64_ADDR(a, rva) X64_HOTE(a)

// ordre.py : lectures « acquire » et écritures « release », comme x86. Un accès à cheval sur 16 octets, que ldar et stlr
// refusent, passe par une barrière.
#define X64_ORDRE(T) \
    static inline T x64_lire_##T(uint64_t a) { \
        if (__builtin_expect((a & (sizeof(T) - 1)) == 0, 1)) return __atomic_load_n((T *)a, __ATOMIC_ACQUIRE); \
        const T v = *(T *)a; __asm__ volatile("dmb ishld" ::: "memory"); return v; } \
    static inline void x64_ecrire_##T(uint64_t a, T v) { \
        if (__builtin_expect((a & (sizeof(T) - 1)) == 0, 1)) __atomic_store_n((T *)a, v, __ATOMIC_RELEASE); \
        else { __asm__ volatile("dmb ish" ::: "memory"); *(T *)a = v; } }
X64_ORDRE(uint8_t) X64_ORDRE(uint16_t) X64_ORDRE(uint32_t) X64_ORDRE(uint64_t)

void recomp_dispatch_external(GuestContext *ctx, uint64_t cible);
static inline void x64_dispatch(X64Ctx *ctx, uint64_t a) {
    const recomp_fn_t f = recomp_dispatch_find(a);
    if (__builtin_expect(f != NULL, 1)) f(ctx);
    else recomp_dispatch_external(ctx, a);
}
void x64_unimpl(X64Ctx *ctx, uint64_t rva, const char *nom) __attribute__((noreturn, cold));
#define X64_CALL_DIRECT(ctx, rva, fn) fn(ctx)
#define X64_LEAF_TICK(ctx) ((void)0)
#define X64_SPIN_POINT(ctx) ((void)0)
#define x64_spin_yield(ctx) ((void)0)

static inline uint8_t x64_compute_pf(uint8_t v) { return !__builtin_parity(v); }
bool recomp_spin_pause_impl(GuestContext *ctx);
void recomp_spin_pause_sleep(void);
static inline void x64_pause(X64Ctx *ctx) {
    __asm__ volatile("isb" ::: "memory");
    if (__builtin_expect(recomp_spin_pause_impl(ctx), 0)) recomp_spin_pause_sleep();
}
void x64_ldmxcsr(X64Ctx *ctx, uint32_t v);
static inline uint64_t x64_tsc(void) { return recomp_rdtsc(); }

static inline int x64_cas128(uint64_t *p, uint64_t cmp_lo, uint64_t cmp_hi, uint64_t new_lo, uint64_t new_hi,
                             uint64_t *out_lo, uint64_t *out_hi) {
    uint64_t lo, hi;
    uint32_t echec;
    do {
        __asm__ volatile("ldaxp %0, %1, [%2]" : "=&r"(lo), "=&r"(hi) : "r"(p) : "memory");
        const int egal = lo == cmp_lo && hi == cmp_hi;
        __asm__ volatile("stlxp %w0, %2, %3, [%1]" : "=&r"(echec)
                         : "r"(p), "r"(egal ? new_lo : lo), "r"(egal ? new_hi : hi) : "memory");
    } while (echec);
    *out_lo = lo; *out_hi = hi;
    return lo == cmp_lo && hi == cmp_hi;
}

#define X64_MAX_IMPORTS 1
#include "x64simd.h"
#include "x87.h"
#endif
