// Le banc sur le Mac : rejoue les captures avec le code x64recomp, puis avec le code PS4Recomp de l'app.
// Usage : banc-mac <captures.bin> <resultats.csv> [detail]
#include "rejoue.h"
#include "../commun/capture.h"
#include <libkern/OSCacheControl.h>
#include <mach/mach_time.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <sys/mman.h>

_Static_assert(offsetof(X64Ctx, vec) == CTX_VEC && offsetof(X64Ctx, fs_base) == CTX_FS, "entrer.s");
extern void entrer_ps4recomp(X64Ctx *ctx, void *fonction, uint64_t base);
extern void recomp_init_dispatch_table(void);
extern uint64_t banc_base;
extern uint64_t **g_dispatch_l1[]; // [bits 32-47][bits 16-31][bits 4-15]
extern void *banc_ctx_ps4(uint8_t *base, uint64_t fs);
extern const char g_code_debut[] __asm("section$start$__TEXT$__recomp_guest"), g_code_fin[] __asm("section$end$__TEXT$__recomp_guest");

static mach_timebase_info_data_t tb;
uint64_t pf_ticks(void) { __asm__ volatile("isb"); return mach_absolute_time(); }
double pf_ns(uint64_t t) { return (double)t * tb.numer / tb.denom; }
uint64_t pf_memoire(const uint64_t *pages, uint32_t n) {
    (void)pages; (void)n;
    void *p = mmap(NULL, 0x20000000000ull, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? 0 : (uint64_t)p;
}
// « dc civac » ne vide pas les caches d'un M5 depuis un programme (mesuré : aucun écart) : lire 64 Mio les remplace.
void pf_froid(uint64_t a, uint64_t n) { (void)a; (void)n; }
void pf_froid_tout(void) {
    static uint8_t *t;
    static volatile uint64_t puits;
    const size_t n = 64u << 20;
    if (!t) { t = malloc(n); memset(t, 1, n); }
    uint64_t s = 0;
    for (size_t i = 0; i < n; i += 64) s += t[i];
    puits = s;
}
void pf_froid_code(uint64_t a, uint64_t n) {
    for (uint64_t p = a & ~63ull; p < a + n; p += 64) __asm__ volatile("dc civac, %0" : : "r"(p));
    sys_icache_invalidate((void *)a, n);
}
void pf_note(const char *l) { fprintf(stderr, "%s\n", l); }
int pf_continuer(void) { return 1; }

static void *fonction_ps4(uint64_t a) {
    uint64_t v = (uint64_t)((uint64_t ***)g_dispatch_l1)[a >> 32 & 0xffff][a >> 16 & 0xffff][a >> 4 & 0xfff];
    return v & 1 ? ((void **)(v - 1))[a & 15] : (void *)v;
}
static void lancer_ps4recomp(X64Ctx *ctx, uint64_t f) {
    static uint64_t fs; static void *gc;
    uint64_t *place = (uint64_t *)(banc_base + ctx->fs_base + 0x70);
    if (fs != ctx->fs_base || !gc) { fs = ctx->fs_base; gc = banc_ctx_ps4((uint8_t *)banc_base, fs); }
    const uint64_t garde = *place;
    *place = (uint64_t)gc;
    entrer_ps4recomp(ctx, fonction_ps4(f), banc_base);
    *place = garde;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    mach_timebase_info(&tb);
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    rejoue_detail = argc > 3;
    rejoue_essai = getenv("BANC_ESSAI") != NULL;
    recomp_init_dispatch_table();
    FILE *f = fopen(argv[2], "w");
    fprintf(f, "version,capture,fonction,scene,differences,chaud_ns,froid_donnees_ns,froid_ns,lignes,jeu_ns,poids\n");
    extern const X64DispatchEntry g_x64_dispatch_table[]; extern const size_t g_x64_dispatch_count;
    uint64_t a = ~0ull, b = 0;
    for (size_t i = 0; i < g_x64_dispatch_count; i++) {
        uint64_t p = (uint64_t)g_x64_dispatch_table[i].func;
        if (p < a) a = p;
        if (p > b) b = p;
    }
    int r = rejouer(argv[1], f, "x64recomp", lancer_x64recomp, a, b - a + 4096);
    int s = rejoue_essai ? 0 : rejouer(argv[1], f, "ps4recomp", lancer_ps4recomp, (uint64_t)g_code_debut, (uint64_t)(g_code_fin - g_code_debut));
    fclose(f);
    printf("x64recomp : %d differentes ; ps4recomp : %d differentes\n", r, s);
    return r || s;
}
