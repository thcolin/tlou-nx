#include "rejoue.h"
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

int rejoue_detail, rejoue_essai;
uint64_t banc_base;
#define base banc_base
static jmp_buf retour;
static uint64_t echec_adresse;
void banc_echec(int raison, uint64_t a) { echec_adresse = a; longjmp(retour, raison); }

typedef struct { const Capture *c; const uint64_t *adr; const uint8_t *avant, *apres; } Cap;

static int cmp64(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }
static int cmpd(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static void poser(const Cap *k, int tout) {
    for (uint32_t i = 0; i < k->c->pages; i++)
        if (tout || (k->adr[i] & 1)) memcpy((void *)(base + (k->adr[i] & ~1ull)), k->avant + (size_t)i * CAPTURE_PAGE, CAPTURE_PAGE);
}

static void contexte(X64Ctx *ctx, const Capture *c) {
    memset(ctx, 0, sizeof *ctx);
    memcpy(ctx->gpr, c->gpr, sizeof c->gpr);
    for (int i = 0; i < 16; i++) memcpy(ctx->vec[i].u8, c->vec[i], 32);
    ctx->fs_base = c->fs_base;
}

static uint64_t un_tour(const Cap *k, X64Ctx *ctx, Lanceur lance) {
    contexte(ctx, k->c);
    uint64_t t = pf_ticks();
    lance(ctx, k->c->fonction);
    return pf_ticks() - t;
}

// 0 : identique ; sinon le nombre d'octets de mémoire différents, plus 1000000 si rax ou xmm0 diffèrent
static uint32_t verifier(const Cap *k, const X64Ctx *ctx) {
    uint32_t d = 0;
    const uint8_t *ap = k->apres;
    const uint64_t rsp = k->c->gpr[4];
    for (uint32_t i = 0; i < k->c->pages; i++) {
        const uint64_t a = k->adr[i] & ~1ull;
        const uint8_t *ici = (const uint8_t *)(base + a), *voulu = (k->adr[i] & 1) ? ap : k->avant + (size_t)i * CAPTURE_PAGE;
        if (k->adr[i] & 1) ap += CAPTURE_PAGE;
        if (!memcmp(ici, voulu, CAPTURE_PAGE)) continue;
        for (int o = 0; o < CAPTURE_PAGE; o++) {
            if (ici[o] == voulu[o] || (a + o < rsp && a + o + (1 << 20) >= rsp)) continue; // sous rsp : pile morte
            if (rejoue_detail && d < 8) printf("    0x%llx+%d (0x%llx) : %02x au lieu de %02x\n", (unsigned long long)k->c->fonction, (int)(a + o - rsp), (unsigned long long)(a + o), ici[o], voulu[o]);
            d++;
        }
    }
    if (ctx->gpr[4] != k->c->gpr_apres[4]) d += 2000000;
    if (ctx->gpr[0] != k->c->gpr_apres[0] || memcmp(ctx->vec[0].u8, k->c->vec_apres[0], 16)) d += 1000000;
    return d;
}

int rejouer(const char *chemin, FILE *sortie, const char *nom, Lanceur lance, uint64_t code, uint64_t taille_code) {
    FILE *f = fopen(chemin, "rb");
    if (!f) { pf_note("captures introuvables"); return -1; }
    fseek(f, 0, SEEK_END);
    const size_t taille = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *tout = malloc(taille);
    if (!tout) { pf_note("memoire insuffisante pour les captures"); fclose(f); return -1; }
    for (size_t lu = 0; lu < taille;) {
        size_t n = fread(tout + lu, 1, taille - lu > (4u << 20) ? (4u << 20) : taille - lu, f);
        if (!n) { pf_note("lecture des captures interrompue"); fclose(f); free(tout); return -1; }
        lu += n;
    }
    fclose(f);
    int n = 0;
    size_t total = 0;
    Cap *caps = NULL;
    for (int passe = 0; passe < 2; passe++) {
        if (passe) caps = malloc(sizeof *caps * (size_t)(n ? n : 1));
        n = 0;
        for (size_t o = 0; o + sizeof(Capture) <= taille; n++) {
            const Capture *c = (const Capture *)(tout + o);
            if (c->magie != CAPTURE_MAGIE) { pf_note("fichier de captures abime"); return -1; }
            const uint64_t *adr = (const uint64_t *)(c + 1);
            const uint8_t *avant = (const uint8_t *)(adr + c->pages), *apres = avant + (size_t)c->pages * CAPTURE_PAGE;
            if (passe) caps[n] = (Cap){c, adr, avant, apres};
            else total += c->pages;
            o = (size_t)(apres + (size_t)c->ecrites * CAPTURE_PAGE - tout);
        }
    }
    uint64_t *pages = malloc(8 * (total + 1));
    uint32_t np = 0, m = 0;
    for (int i = 0; i < n; i++) for (uint32_t j = 0; j < caps[i].c->pages; j++) pages[np++] = caps[i].adr[j] & ~1ull;
    qsort(pages, np, 8, cmp64);
    for (uint32_t i = 0; i < np; i++) if (!m || pages[m - 1] != pages[i]) pages[m++] = pages[i];
    if (!base) base = pf_memoire(pages, m);
    if (!base) { pf_note("pages impossibles a placer"); return -1; }

    char ligne[256];
    snprintf(ligne, sizeof ligne, "%s : %d captures, %u pages", nom, n, m);
    pf_note(ligne);
    int bons = 0;
    static X64Ctx ctx;
    // Coût du lancement seul, retranché de chaque mesure : l'appel d'une fonction du jeu qui ne contient que « ret ».
    static double v[256];
    double vide = 0;
    if (n) {
        Capture c = *caps[0].c;
        c.fonction = BANC_VIDE;
        const Cap k = {&c, caps[0].adr, caps[0].avant, caps[0].apres};
        poser(&caps[0], 1);
        if (setjmp(retour)) { pf_note("fonction vide absente"); return -1; }
        for (int i = 0; i < 4096; i++) { const double d = pf_ns(un_tour(&k, &ctx, lance)); if (i >= 1024) vide += d / 3072; }
        fprintf(sortie, "# %s : lancement a vide %.1f ns, retranche\n", nom, vide);
    }
    for (int i = 0; i < n && pf_continuer(); i++) {
        const Cap *k = &caps[i];
        poser(k, 1);
        static int r;
        r = setjmp(retour);
        if (r) {
            fprintf(sortie, "%s,%d,0x%llx,%u,echec%d_0x%llx,,,,,,\n", nom, i, (unsigned long long)k->c->fonction, k->c->scene, r, (unsigned long long)echec_adresse);
            continue;
        }
        un_tour(k, &ctx, lance);
        const uint32_t diff = verifier(k, &ctx);
        if (!diff) bons++;
        // chaud : la même capture en boucle ; froid : données et code sortis des caches avant chaque appel
        double med[3] = {0};
        for (int mode = 0; mode < 3 && !rejoue_essai; mode++) {
            int tours = 0;
            const uint64_t debut = pf_ticks();
            while (tours < 256 && (tours < 10 || pf_ns(pf_ticks() - debut) < 10e6)) {
                poser(k, 0);
                if (mode == 2) pf_froid_code(code, taille_code);
                if (mode) for (uint32_t j = 0; j < k->c->pages; j++) pf_froid(base + (k->adr[j] & ~1ull), CAPTURE_PAGE);
                if (mode) pf_froid_tout();
                v[tours++] = pf_ns(un_tour(k, &ctx, lance));
            }
            // Moyenne sans le dixième le plus lent (interruptions) : l'horloge avance par pas de 52 ns sur la Switch,
            // une médiane perdrait les fonctions courtes.
            qsort(v, (size_t)tours, sizeof *v, cmpd);
            const int garde = tours - tours / 10;
            med[mode] = 0;
            for (int j = 0; j < garde; j++) med[mode] += v[j] / garde;
            med[mode] = med[mode] > vide ? med[mode] - vide : 0;
        }
        fprintf(sortie, "%s,%d,0x%llx,%u,%u,%.1f,%.1f,%.1f,%u,%llu,%.3f\n", nom, i, (unsigned long long)k->c->fonction, k->c->scene, diff, med[0], med[1], med[2], k->c->lignes, (unsigned long long)k->c->jeu_ns, k->c->poids);
        if (i % 16 == 15) { snprintf(ligne, sizeof ligne, "%s : %d/%d, %d identiques", nom, i + 1, n, bons); pf_note(ligne); }
    }
    snprintf(ligne, sizeof ligne, "%s : %d identiques sur %d", nom, bons, n);
    pf_note(ligne);
    fflush(sortie);
    free(pages); free(caps); free(tout);
    return n - bons;
}
