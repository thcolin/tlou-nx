// Le banc sous Linux ARM64 : vérifie sur le Mac, dans un conteneur, le code que gcc produit avec les options de la Switch.
#define _GNU_SOURCE
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include "rejoue.h"

uint64_t pf_ticks(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
double pf_ns(uint64_t t) { return (double)t; }
uint64_t pf_memoire(const uint64_t *pages, uint32_t n) {
    (void)pages; (void)n;
    void *p = mmap(NULL, 0x20000000000ull, PROT_READ | PROT_WRITE, MAP_ANONYMOUS | MAP_PRIVATE | MAP_NORESERVE, -1, 0);
    return p == MAP_FAILED ? 0 : (uint64_t)p;
}
void pf_froid(uint64_t a, uint64_t n) {
    for (uint64_t p = a & ~63ull; p < a + n; p += 64) __asm__ volatile("dc civac, %0" : : "r"(p));
    __asm__ volatile("dsb ish");
}
void pf_froid_tout(void) {}
void pf_froid_code(uint64_t a, uint64_t n) { pf_froid(a, n); __builtin___clear_cache((char *)a, (char *)(a + n)); }
void pf_note(const char *l) { fprintf(stderr, "%s\n", l); }
int pf_continuer(void) { return 1; }

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    FILE *f = fopen(argv[2], "w");
    rejoue_detail = argc > 3;
    uint64_t a = ~0ull, b = 0;
    for (size_t i = 0; i < g_x64_dispatch_count; i++) {
        const uint64_t p = (uint64_t)g_x64_dispatch_table[i].func;
        if (p < a) a = p;
        if (p > b) b = p;
    }
    fprintf(f, "version,capture,fonction,scene,differences,chaud_ns,froid_donnees_ns,froid_ns,lignes,jeu_ns,poids\n");
    const int r = rejouer(argv[1], f, "gcc-linux", lancer_x64recomp, a, b - a + 4096);
    fclose(f);
    printf("gcc : %d differentes\n", r);
    return r != 0;
}
