// SPDX-License-Identifier: GPL-2.0-or-later
// Passage entre le moteur d'exécution (C ordinaire) et le code traduit (base du jeu dans x28, GuestContext en argument).
#include "x64ctx.h"
#include <stdio.h>
#include <stdlib.h>

volatile int g_x86_recip_fast = 1;
uint64_t banc_marque;

static uint64_t fpcr_de(uint64_t fpcr, uint32_t mxcsr) {
    fpcr &= ~(7ull << 22);
    return fpcr | (uint64_t)(mxcsr >> 14 & 1) << 22 | (uint64_t)(mxcsr >> 13 & 1) << 23 | (uint64_t)(mxcsr >> 15 & 1) << 24;
}
void x64_ldmxcsr(X64Ctx *ctx, uint32_t v) {
    uint64_t a;
    ctx->mxcsr = v;
    __asm__ volatile("mrs %0, fpcr" : "=r"(a));
    __asm__ volatile("msr fpcr, %0" : : "r"(fpcr_de(a, v)));
}

void recomp_enter_guest(GuestContext *ctx, uint64_t fonction) {
    uint64_t avant;
    const uint64_t garde = x64_base;
    __asm__ volatile("mrs %0, fpcr" : "=r"(avant));
    const uint64_t apres = fpcr_de(avant, ctx->mxcsr);
    if (apres != avant) __asm__ volatile("msr fpcr, %0" : : "r"(apres));
    x64_base = (uint64_t)ctx->mem_base;
    for (int i = 0; i < 8; i++) memcpy(&ctx->vec[i], &ctx->xmm[i], 16);
    ((recomp_fn_t)fonction)(ctx);
    for (int i = 0; i < 8; i++) memcpy(&ctx->xmm[i], &ctx->vec[i], 16);
    x64_base = garde;
    __asm__ volatile("msr fpcr, %0" : : "r"(avant));
}

void x64_unimpl(X64Ctx *ctx, uint64_t rva, const char *nom) {
    ctx->rip = rva;
    fprintf(stderr, "[portage] instruction non traduite %s à 0x%llx\n", nom, (unsigned long long)rva);
    recomp_dump_guest_context(ctx);
    fflush(stderr);
    abort();
}

void portage_enregistrer(void) {
    for (size_t i = 0; i < g_x64_dispatch_count; i++)
        recomp_register_fn(g_x64_dispatch_table[i].rva, (recomp_fn_t)g_x64_dispatch_table[i].func);
}

// Le setjmp du jeu demanderait un setjmp de l'hôte dans la fonction traduite qui l'appelle.
void recomp_guest_setjmp(void) { fprintf(stderr, "[portage] setjmp appelé par le jeu\n"); abort(); }
void recomp_guest_do_longjmp(GuestContext *ctx, const GuestJmpRecord *rec, int val) {
    (void)ctx; (void)rec; (void)val;
    abort();
}
