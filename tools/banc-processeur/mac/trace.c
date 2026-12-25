// Pour divergence.sh : rejoue une capture et écrit chaque accès mémoire du code traduit (adresse x86 de l'instruction, adresse lue ou écrite).
#include "rejoue.h"
#include <stdlib.h>
#include <sys/mman.h>
static FILE *f;
static uint64_t bas, haut;
uint64_t banc_tracer(uint64_t a, uint32_t rva) {
    if (f && !(a >= bas && a < haut)) { const uint32_t e[4] = {rva, (uint32_t)(a >> 32), (uint32_t)a, 0}; fwrite(e, 4, 4, f); }
    return a + x64_base;
}
uint64_t pf_ticks(void) { return 0; }
double pf_ns(uint64_t t) { return (double)t + 1; }
uint64_t pf_memoire(const uint64_t *p, uint32_t n) { (void)p; (void)n; return (uint64_t)mmap(NULL, 0x20000000000ull, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_NORESERVE, -1, 0); }
void pf_froid(uint64_t a, uint64_t n) { (void)a; (void)n; }
void pf_froid_tout(void) {}
void pf_froid_code(uint64_t a, uint64_t n) { (void)a; (void)n; }
void pf_note(const char *l) { fprintf(stderr, "%s\n", l); }
int pf_continuer(void) { return 1; }
static void lancer(X64Ctx *ctx, uint64_t fn) { if (fn != BANC_VIDE) f = fopen(getenv("SORTIE"), "wb"); lancer_x64recomp(ctx, fn); if (f) fclose(f); f = NULL; }
int main(int argc, char **argv) {
    (void)argc;
    rejoue_essai = 1; rejoue_detail = 1;
    if (charger(argv[1])) return 1;
    return rejouer(stdout, "trace", lancer, 0, 0) != 0;
}
