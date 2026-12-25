#include "rejoue.h"
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

int rejoue_detail, rejoue_essai, rejoue_court;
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
    for (int i = 0; i < 16; i++) { memcpy(ctx->vec[i].u8, c->vec[i], 32); memcpy(ctx->vec[16 + i].u8, c->vec[i] + 16, 16); }
    ctx->fs_base = c->fs_base;
}

static uint64_t un_tour(const Cap *k, X64Ctx *ctx, Lanceur lance) {
    contexte(ctx, k->c);
    uint64_t t = pf_ticks();
    lance(ctx, k->c->fonction);
    return pf_ticks() - t;
}

// Pile morte : sous rsp, ce que des appels passés ont laissé. Le jeu en recopie parfois des octets (trous d'une
// structure). Un octet qui change quand on remplit cette zone autrement ne porte donc aucune information.
uint64_t banc_marque; // appels.py --preuve
static uint8_t *indefini; // un drapeau par octet des pages touchées, dans l'ordre des pages
static void remplir_pile(const Cap *k, uint8_t motif) {
    const uint64_t rsp = k->c->gpr[4];
    for (uint32_t i = 0; i < k->c->pages; i++) {
        const uint64_t a = k->adr[i] & ~1ull;
        for (int o = 0; o < CAPTURE_PAGE; o++) if (a + o < rsp && a + o + (1 << 20) >= rsp) *(uint8_t *)(base + a + o) = motif;
    }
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
            if (ici[o] == voulu[o] || (indefini && indefini[(size_t)i * CAPTURE_PAGE + o]) || (a + o < rsp && a + o + (1 << 20) >= rsp)) continue; // sous rsp : pile morte
            if (rejoue_detail && d < 8) printf("    0x%llx+%d (0x%llx) : %02x au lieu de %02x\n", (unsigned long long)k->c->fonction, (int)(a + o - rsp), (unsigned long long)(a + o), ici[o], voulu[o]);
            d++;
        }
    }
    if (ctx->gpr[4] != k->c->gpr_apres[4]) d += 2000000;
    if (rejoue_detail && ctx->gpr[0] != k->c->gpr_apres[0]) printf("    0x%llx rax %llx au lieu de %llx\n", (unsigned long long)k->c->fonction, (unsigned long long)ctx->gpr[0], (unsigned long long)k->c->gpr_apres[0]);
    if (rejoue_detail && memcmp(ctx->vec[0].u8, k->c->vec_apres[0], 16)) printf("    0x%llx xmm0 %08x %08x au lieu de %08x %08x\n", (unsigned long long)k->c->fonction, ctx->vec[0].u32[0], ctx->vec[0].u32[1], ((const uint32_t *)k->c->vec_apres[0])[0], ((const uint32_t *)k->c->vec_apres[0])[1]);
    if (ctx->gpr[0] != k->c->gpr_apres[0] || memcmp(ctx->vec[0].u8, k->c->vec_apres[0], 16)) d += 1000000;
    return d;
}

static int n;
static Cap *caps;
static uint32_t npages_total;

// Résultat complet d'un appel, pour comparer la console et le Mac au bit près.
static uint64_t empreinte(const Cap *k, const X64Ctx *ctx) {
    uint64_t h = 1469598103934665603ull;
    const uint64_t rsp = k->c->gpr[4];
    for (uint32_t i = 0; i < k->c->pages; i++) {
        const uint64_t a = k->adr[i] & ~1ull;
        for (int o = 0; o < CAPTURE_PAGE; o += 8)
            if (!(a + o < rsp && a + o + (1 << 20) >= rsp)) h = (h ^ *(const uint64_t *)(base + a + o)) * 1099511628211ull;
    }
    h = (h ^ ctx->gpr[0]) * 1099511628211ull;
    return (h ^ ctx->vec[0].u32[0]) * 1099511628211ull;
}

int charger(const char *chemin) {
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
    size_t total = 0;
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

    npages_total = m;
    free(pages);
    return 0;
}

int rejouer(FILE *sortie, const char *nom, Lanceur lance, uint64_t code, uint64_t taille_code) {
    char ligne[256];
    snprintf(ligne, sizeof ligne, "%s : %d captures, %u pages", nom, n, npages_total);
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
            fprintf(sortie, "%s,%d,0x%llx,%u,echec%d_0x%llx,,,,,,,\n", nom, i, (unsigned long long)k->c->fonction, k->c->scene, r, (unsigned long long)echec_adresse);
            continue;
        }
        un_tour(k, &ctx, lance);
        uint32_t diff = verifier(k, &ctx);
        if (diff) {
            const size_t t = (size_t)k->c->pages * CAPTURE_PAGE;
            uint8_t *v1 = malloc(t);
            indefini = calloc(t, 1);
            for (int essai = 0; essai < 2; essai++) {
                poser(k, 1);
                remplir_pile(k, essai ? 0x5a : 0xa5);
                banc_marque = essai ? 0x5a5a5a5a5a5a5a5aull : 0xa5a5a5a5a5a5a5a5ull;
                un_tour(k, &ctx, lance);
                for (uint32_t j = 0; j < k->c->pages; j++) {
                    const uint8_t *ici = (const uint8_t *)(base + (k->adr[j] & ~1ull));
                    if (!essai) memcpy(v1 + (size_t)j * CAPTURE_PAGE, ici, CAPTURE_PAGE);
                    else for (int o = 0; o < CAPTURE_PAGE; o++) indefini[(size_t)j * CAPTURE_PAGE + o] = ici[o] != v1[(size_t)j * CAPTURE_PAGE + o];
                }
            }
            poser(k, 1);
            un_tour(k, &ctx, lance);
            if (rejoue_detail) printf("  sans les octets indefinis :\n");
            diff = verifier(k, &ctx);
            free(v1); free(indefini); indefini = NULL;
        }
        if (!diff) bons++;
        const uint64_t trace = empreinte(k, &ctx);
        // chaud : la même capture en boucle ; froid : données et code sortis des caches avant chaque appel
        double med[3] = {0};
        for (int mode = 0; mode < 3 && !rejoue_essai; mode++) {
            if (mode == 1 && rejoue_court) continue;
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
        fprintf(sortie, "%s,%d,0x%llx,%u,%u,%.1f,%.1f,%.1f,%u,%llu,%.3f,%016llx\n", nom, i, (unsigned long long)k->c->fonction, k->c->scene, diff, med[0], med[1], med[2], k->c->lignes, (unsigned long long)k->c->jeu_ns, k->c->poids, (unsigned long long)trace);
        if (i % 128 == 127) { snprintf(ligne, sizeof ligne, "%s : %d/%d, %d identiques", nom, i + 1, n, bons); pf_note(ligne); }
    }
    snprintf(ligne, sizeof ligne, "%s : %d identiques sur %d", nom, bons, n);
    pf_note(ligne);
    fflush(sortie);
    return n - bons;
}

void apprendre(Lanceur lance) {
    static X64Ctx ctx;
    for (int i = 0; i < n; i += 2) {
        poser(&caps[i], 1);
        if (setjmp(retour)) continue;
        for (int t = 0; t < 5; t++) { poser(&caps[i], 0); un_tour(&caps[i], &ctx, lance); }
    }
}
