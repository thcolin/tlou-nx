// PGO : écrit les compteurs d'une variante compilée avec -fprofile-generate -fprofile-info-section=gcov_infos.
// Le gcc de devkitA64 est plus récent que celui du conteneur ; son libgcov n'est appelé que pour mettre en forme.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
struct gcov_info;
extern void __gcov_info_to_gcda(const struct gcov_info *, void (*)(const char *, void *), void (*)(const void *, unsigned, void *), void *(*)(unsigned, void *), void *);
extern const struct gcov_info *const gcov_debut[] __asm__("__start_gcov_infos"), *const gcov_fin[] __asm__("__stop_gcov_infos");
static FILE *f;
static void nom(const char *n, void *d) {
    char c[512];
    const char *b = strrchr(n, '/');
    snprintf(c, sizeof c, "%s/%s", (const char *)d, b ? b + 1 : n);
    f = fopen(c, "wb");
    if (!f) { perror(c); exit(1); }
}
static void ecrire(const void *p, unsigned n, void *d) { (void)d; fwrite(p, 1, n, f); }
static void *allouer(unsigned n, void *d) { (void)d; return malloc(n); }
void ecrire_profil(const char *dossier) {
    for (const struct gcov_info *const *i = gcov_debut; i < gcov_fin; i++) {
        __gcov_info_to_gcda(*i, nom, ecrire, allouer, (void *)dossier);
        fclose(f);
    }
}

// Citées par les compteurs, jamais appelées : une seule exécution, rien à fusionner.
void __gcov_merge_add(void *c, unsigned n) { (void)c; (void)n; }
void __gcov_merge_ior(void *c, unsigned n) { (void)c; (void)n; }
void __gcov_merge_time_profile(void *c, unsigned n) { (void)c; (void)n; }
void __gcov_merge_topn(void *c, unsigned n) { (void)c; (void)n; }
