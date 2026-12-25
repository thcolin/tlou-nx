// Ce que le code traduit attend autour de lui : appels indirects, points de passage, imports purs.
#include "x64ctx.h"
#include <stdio.h>
#include <stdlib.h>

#ifndef BANC_REGISTRE
uint64_t x64_base;
#endif
volatile int g_x86_recip_fast = 1;
uint32_t g_x64_spin_counter;
void banc_echec(int raison, uint64_t adresse) __attribute__((noreturn)); // 1 fonction absente, 2 instruction, 3 boucle

#ifdef BANC_CAPTURE
void banc_cible(uint64_t a);
void banc_toucher_plage(uint64_t a, uint64_t n);
#else
#define banc_toucher_plage(a, n) ((void)0)
#endif

// Même travail que la voie rapide de x64_dispatch dans OlympusPort : un cache direct devant la table triée.
static struct { uint64_t a; X64Func f; } cache[4096];
__attribute__((constructor)) static void vider_cache(void) { for (int i = 0; i < 4096; i++) cache[i].a = ~0ull; }
void x64_dispatch(X64Ctx *ctx, uint64_t a) {
    const unsigned h = (unsigned)(a ^ (a >> 12)) & 4095;
#ifndef SANS_COMPTEURS // préemption et historique d'OlympusPort, inutiles avec appels.py
    const uint32_t t = ++ctx->preempt_tick;
    ctx->rva_hist[t & 31] = a;
#endif
    if (__builtin_expect(cache[h].a == a, 1)) { cache[h].f(ctx); return; }
    size_t lo = 0, hi = g_x64_dispatch_count;
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        if (g_x64_dispatch_table[m].rva < a) lo = m + 1; else hi = m;
    }
    if (lo == g_x64_dispatch_count || g_x64_dispatch_table[lo].rva != a) banc_echec(1, a);
    X64Func f = g_x64_dispatch_table[lo].func;
#ifndef BANC_CAPTURE
    cache[h].a = a; cache[h].f = f;
#else
    banc_cible(a);
#endif
    f(ctx);
}

void x64_preempt_point(X64Ctx *ctx) { (void)ctx; }
void x64_preempt_leaf(X64Ctx *ctx) { (void)ctx; }
void x64_spin_yield(X64Ctx *ctx) {
    if (++ctx->spin_counter > 20000) banc_echec(3, 0);
}
void x64_unimpl(X64Ctx *ctx, uint64_t rva, const char *m) { (void)ctx; (void)m; banc_echec(2, rva); }

#define RETOUR(v) do { ctx->rax = (v); ctx->rsp += 8; } while (0)
void n_memcpy(X64Ctx *ctx) {
    banc_toucher_plage(ctx->rdi, ctx->rdx); banc_toucher_plage(ctx->rsi, ctx->rdx);
    if (ctx->rdx) memmove((void *)X64_HOTE(ctx->rdi), (const void *)X64_HOTE(ctx->rsi), ctx->rdx);
    RETOUR(ctx->rdi);
}
void n_memset(X64Ctx *ctx) {
    banc_toucher_plage(ctx->rdi, ctx->rdx);
    if (ctx->rdx) memset((void *)X64_HOTE(ctx->rdi), (int)ctx->rsi, ctx->rdx);
    RETOUR(ctx->rdi);
}
void n_zero(X64Ctx *ctx) { RETOUR(0); }
void n_memcmp(X64Ctx *ctx) {
    uint64_t r = 0;
    for (uint64_t i = 0; i < ctx->rdx && !r; i += 8) { // par blocs : la plage peut finir avant n
        const uint64_t n = ctx->rdx - i < 8 ? ctx->rdx - i : 8;
        const uint8_t *a = (const uint8_t *)X64_HOTE(ctx->rdi + i), *b = (const uint8_t *)X64_HOTE(ctx->rsi + i);
        for (uint64_t k = 0; k < n && !r; k++) r = (uint64_t)((int64_t)a[k] - b[k]);
    }
    RETOUR((uint32_t)r);
}
static uint64_t longueur(uint64_t s, uint64_t max) {
    uint64_t n = 0;
    while (n < max && *(const uint8_t *)X64_HOTE(s + n)) n++;
    return n;
}
void n_strlen(X64Ctx *ctx) { RETOUR(longueur(ctx->rdi, 1 << 20)); }
void n_strcmp(X64Ctx *ctx) {
    uint64_t i = 0;
    uint8_t a, b;
    do { a = *(const uint8_t *)X64_HOTE(ctx->rdi + i); b = *(const uint8_t *)X64_HOTE(ctx->rsi + i); i++; } while (a && a == b);
    RETOUR((uint32_t)(a - b));
}
void n_strncpy(X64Ctx *ctx) {
    const uint64_t n = ctx->rdx, l = longueur(ctx->rsi, n);
    for (uint64_t i = 0; i < n; i++) *(uint8_t *)X64_HOTE(ctx->rdi + i) = i < l ? *(const uint8_t *)X64_HOTE(ctx->rsi + i) : 0;
    RETOUR(ctx->rdi);
}

#ifndef BANC_CAPTURE
// Le jeu tourne avec les dénormaux à zéro (FPCR.FZ), comme sur PS4.
extern uint64_t banc_base;
// Étendue du code traduit, pour le vider des caches.
void bornes_x64recomp(uint64_t *a, uint64_t *b) {
    *a = ~0ull; *b = 0;
    for (size_t i = 0; i < g_x64_dispatch_count; i++) {
        const uint64_t p = (uint64_t)g_x64_dispatch_table[i].func;
        if (p < *a) *a = p;
        if (p > *b) *b = p;
    }
    *b += 4096;
}
void lancer_x64recomp(X64Ctx *ctx, uint64_t fonction) {
    uint64_t fpcr;
    const uint64_t garde = x64_base;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    __asm__ volatile("msr fpcr, %0" : : "r"(fpcr | 1u << 24));
    x64_base = banc_base;
    x64_dispatch(ctx, fonction);
    x64_base = garde;
    __asm__ volatile("msr fpcr, %0" : : "r"(fpcr));
}
#endif
