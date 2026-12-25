// Le banc sous Linux ARM64 : vérifie sur le Mac, dans un conteneur, le code que gcc produit avec les options de la Switch.
#define _GNU_SOURCE
#include <stdlib.h>
#include <string.h>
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

// variantes.h : une ligne V(nom) par objet fait par variante.sh
#define V(nom) void lancer_##nom(X64Ctx *, uint64_t); void bornes_##nom(uint64_t *, uint64_t *);
#include "variantes.h"
#undef V
static const struct { const char *nom; Lanceur lance; void (*bornes)(uint64_t *, uint64_t *); } variantes[] = {
#define V(nom) {#nom, lancer_##nom, bornes_##nom},
#include "variantes.h"
};

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    FILE *f = fopen(argv[2], "w");
    rejoue_detail = argc > 3 && !strcmp(argv[3], "detail");
    rejoue_essai = argc > 3 && !strcmp(argv[3], "essai");
    rejoue_court = 1;
    if (f) fprintf(f, "version,capture,fonction,scene,differences,chaud_ns,froid_donnees_ns,froid_ns,lignes,jeu_ns,poids,empreinte\n");
    if (charger(argv[1])) return 1;
    int faux = 0;
#ifdef BANC_PROFIL
    void ecrire_profil(const char *dossier);
    apprendre(variantes[0].lance);
    ecrire_profil(argv[2]);
    return 0;
#endif
    for (size_t i = 0; i < sizeof variantes / sizeof *variantes; i++) {
        uint64_t a, b;
        variantes[i].bornes(&a, &b);
        const int r = rejouer(f, variantes[i].nom, variantes[i].lance, a, b - a);
        printf("%s : %d differentes\n", variantes[i].nom, r);
        faux += r != 0;
    }
    fclose(f);
    return faux;
}
