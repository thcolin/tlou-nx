// Dans l'app Mac : compte et chronomètre des fonctions du jeu, et capture de vrais appels.
// À l'entrée d'une fonction choisie, la version traduite par x64recomp tourne d'abord sur un miroir de la
// mémoire du jeu, qui se remplit page par page (banc_toucher). La fonction du jeu s'exécute ensuite pour de bon.
#include "x64ctx.h"
#include "capture.h"
#include <mach/mach_time.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#define MAXF 256
#define MAXPAGES 16384
extern const uint64_t sonde_fonctions[]; // produit par crocheter.py
extern const int sonde_nombre;

typedef struct { // rempli par crochets.s
    uint64_t x[31], nzcv;
    uint8_t q[32][16];
} Etat;

static _Atomic uint64_t appels[MAXF], ticks[MAXF];
static _Atomic int capture_prise, actif;
static double proba[MAXF];
static int reste[MAXF], voulu[MAXF];
static double moyenne_ns[MAXF];
static uint32_t scene;
static FILE *sortie;
static mach_timebase_info_data_t base_temps;

// --- le miroir ---
static uint8_t *miroir, *jeu; // l'adresse du jeu a est en miroir + a et en jeu + a
static uint64_t pages[MAXPAGES];
static uint64_t lignes[MAXPAGES];
static uint8_t (*avant)[CAPTURE_PAGE];
static uint32_t npages;
#define HACHE 65536
static int32_t table[HACHE];
static uint64_t derniere;
static uint32_t derniere_i;
static jmp_buf retour;
static uint64_t echec_adresse;
static struct { uint64_t cle; uint32_t n; } raisons[256];

void banc_echec(int raison, uint64_t a) { echec_adresse = a; longjmp(retour, raison); }

static uint32_t page_de(uint64_t p) {
    if (p == derniere) return derniere_i;
    uint32_t h = (uint32_t)((p * 0x9E3779B97F4A7C15ull) >> 48);
    while (table[h] >= 0) {
        if (pages[table[h]] == p) { derniere = p; return derniere_i = (uint32_t)table[h]; }
        h = (h + 1) & (HACHE - 1);
    }
    if (npages == MAXPAGES) banc_echec(4, p << 12);
    if (p < 1 || p >= (0x20000000000ull >> 12)) banc_echec(5, p << 12);
    memcpy(miroir + (p << 12), jeu + (p << 12), CAPTURE_PAGE);
    memcpy(avant[npages], miroir + (p << 12), CAPTURE_PAGE);
    pages[npages] = p; lignes[npages] = 0;
    table[h] = (int32_t)npages;
    derniere = p;
    return derniere_i = npages++;
}
uint64_t banc_toucher(uint64_t a) {
    uint32_t i = page_de(a >> 12);
    lignes[i] |= 1ull << ((a >> 6) & 63);
    if (((a + 31) >> 12) != (a >> 12)) page_de((a + 31) >> 12);
    return (uint64_t)miroir + a;
}
void banc_toucher_plage(uint64_t a, uint64_t n) {
    if (n > (64u << 20)) banc_echec(6, a);
    for (uint64_t b = a & ~63ull; b < a + n; b += 64) lignes[page_de(b >> 12)] |= 1ull << ((b >> 6) & 63);
}

// Cibles des appels indirects : ce qu'il faudra traduire pour rejouer les captures.
static uint64_t cibles[65536];
void banc_cible(uint64_t a) {
    uint32_t h = (uint32_t)((a * 0x9E3779B97F4A7C15ull) >> 48);
    for (int k = 0; k < 64 && cibles[h] != a; k++, h = (h + 1) & 65535) if (!cibles[h]) { cibles[h] = a; return; }
}

typedef struct { Capture c; int idx; uint64_t t0; uint8_t (*apres)[CAPTURE_PAGE]; } EnCours;
static EnCours cours;

static int capturer(int idx, const Etat *e) {
    static const int R[16] = {19, 21, 22, 20, 26, 25, 23, 24, 8, 9, 10, 11, 12, 13, 14, 15};
    static X64Ctx ctx;
    memset(&ctx, 0, sizeof ctx);
    memset(&cours.c, 0, sizeof cours.c);
    jeu = (uint8_t *)e->x[28];
    for (int i = 0; i < 16; i++) ctx.gpr[i] = e->x[R[i]];
    for (int i = 0; i < 16; i++) { memcpy(ctx.vec[i].u8, e->q[i], 16); memcpy(ctx.vec[i].u8 + 16, e->q[16 + i], 16); }
    ctx.fs_base = e->x[27];
    Capture *c = &cours.c;
    c->magie = CAPTURE_MAGIE; c->fonction = sonde_fonctions[idx]; c->scene = scene; c->fs_base = ctx.fs_base;
    memcpy(c->gpr, ctx.gpr, sizeof c->gpr);
    for (int i = 0; i < 16; i++) memcpy(c->vec[i], ctx.vec[i].u8, 32);
    npages = 0; derniere = ~0ull;
    memset(table, 0xff, sizeof table);
    int r = setjmp(retour);
    if (!r) {
        banc_toucher(ctx.rsp);
        x64_dispatch(&ctx, sonde_fonctions[idx]);
    }
    int ok = !r;
    if (!r && ctx.rsp != c->gpr[4] + 8) { ok = 0; r = 7; }
    if (ok) {
        c->pages = npages;
        memcpy(c->gpr_apres, ctx.gpr, sizeof c->gpr_apres);
        memcpy(c->vec_apres[0], ctx.vec[0].u8, 16); memcpy(c->vec_apres[1], ctx.vec[1].u8, 16);
        for (uint32_t i = 0; i < npages; i++) {
            pages[i] <<= 12;
            c->lignes += (uint32_t)__builtin_popcountll(lignes[i]);
            if (memcmp(avant[i], miroir + pages[i], CAPTURE_PAGE)) { memcpy(cours.apres[c->ecrites++], miroir + pages[i], CAPTURE_PAGE); pages[i] |= 1; }
        }
    } else {
        uint64_t cle = sonde_fonctions[idx] << 32 | (uint64_t)r << 28 << 0 | (echec_adresse & 0xfffffff);
        for (int i = 0; i < 256; i++) if (!raisons[i].n || raisons[i].cle == cle) { raisons[i].cle = cle; raisons[i].n++; break; }
        for (uint32_t i = 0; i < npages; i++) pages[i] <<= 12;
    }
    for (uint32_t i = 0; i < npages; i++) memset(miroir + (pages[i] & ~1ull), 0, CAPTURE_PAGE);
    return ok;
}

// Seul l'appel le plus haut compte : une fonction choisie peut en appeler une autre.
// On la reconnaît au RSP d'entrée : une fibre peut quitter ce thread au milieu d'un appel.
static __thread uint64_t rsp_haut;
uint64_t sonde_avant(uint64_t idx, const Etat *e) {
    if (!atomic_load_explicit(&actif, memory_order_relaxed)) return 0;
    const uint64_t rsp = e->x[26];
    if (rsp_haut && rsp < rsp_haut && rsp_haut - rsp < 0x10000) return 2;
    rsp_haut = rsp;
    if (reste[idx] > 0 && proba[idx] > 0 && (double)arc4random() / 4294967296.0 < proba[idx] && !atomic_exchange(&capture_prise, 1)) {
        if (reste[idx] > 0 && capturer((int)idx, e)) {
            cours.idx = (int)idx;
            cours.t0 = mach_absolute_time();
            return 1;
        }
        atomic_store(&capture_prise, 0);
        rsp_haut = 0;
        return 0;
    }
    return mach_absolute_time();
}

void sonde_apres(uint64_t idx, uint64_t t0, const Etat *e) {
    if (!t0) return;
    uint64_t t = mach_absolute_time();
    if (t0 == 2) return;
    if (e->x[26] == rsp_haut + 8) rsp_haut = 0;
    else if (t0 != 1) return; // fini sur un autre thread : ce n'était pas du calcul pur
    if (t0 != 1) {
        atomic_fetch_add_explicit(&appels[idx], 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&ticks[idx], t - t0, memory_order_relaxed);
        return;
    }
    Capture *c = &cours.c;
    c->jeu_ns = (t - cours.t0) * base_temps.numer / base_temps.denom;
    // Seuls les octets que l'appel a modifiés comptent : d'autres threads écrivent dans les mêmes pages.
    int ok = e->x[19] == c->gpr_apres[0] || (uint32_t)e->x[19] == (uint32_t)c->gpr_apres[0];
    const uint64_t rsp = c->gpr[4];
    for (uint32_t i = 0, k = 0; i < c->pages; i++) {
        if (!(pages[i] & 1)) continue;
        const uint64_t a = pages[i] & ~1ull;
        const uint8_t *ap = cours.apres[k++], *av = avant[i], *ici = jeu + a;
        for (int o = 0; o < CAPTURE_PAGE; o++)
            if (ap[o] != av[o] && ici[o] != ap[o] && a + (uint64_t)o >= rsp) ok = 0;
    }
    c->jeu_identique = (uint32_t)ok;
    // Beaucoup de fonctions ont des appels presque vides et quelques-uns très longs. Dix fois trop d'appels sont
    // essayés, et chacun est gardé avec une probabilité proportionnelle à sa durée ; son poids compense.
    const int idx_c = cours.idx;
    double garde = (double)c->jeu_ns / (10 * moyenne_ns[idx_c]);
    garde = garde > 1 ? 1 : garde < 0.02 ? 0.02 : garde;
    c->poids = (float)(1 / garde);
    if (reste[idx_c] <= 0 || (double)arc4random() / 4294967296.0 >= garde) { atomic_store(&capture_prise, 0); return; }
    reste[idx_c]--;
    fwrite(c, sizeof *c, 1, sortie);
    fwrite(pages, 8, c->pages, sortie);
    fwrite(avant, CAPTURE_PAGE, c->pages, sortie);
    fwrite(cours.apres, CAPTURE_PAGE, c->ecrites, sortie);
    atomic_store(&capture_prise, 0);
}

// compte <fichier> <secondes>            appels et durée de chaque fonction
// prendre <fichier> <scène> <n> <secondes>  n appels au hasard, d'après le dernier compte
void sonde_commande(const char *l) {
    static double par_s[MAXF];
    char f[900];
    int n, s, sc;
    mach_timebase_info(&base_temps);
    if (sscanf(l, "compte %899s %d", f, &s) == 2) {
        for (int i = 0; i < sonde_nombre; i++) { reste[i] = 0; appels[i] = ticks[i] = 0; }
        uint64_t t = mach_absolute_time();
        actif = 1; sleep((unsigned)s); actif = 0;
        double d = (double)(mach_absolute_time() - t) * base_temps.numer / base_temps.denom / 1e9;
        FILE *o = fopen(f, "w");
        fprintf(o, "# secondes %.3f\n", d);
        for (int i = 0; i < sonde_nombre; i++) {
            par_s[i] = (double)appels[i] / d;
            fprintf(o, "0x%llx %llu %.0f\n", sonde_fonctions[i], (unsigned long long)appels[i], (double)ticks[i] * base_temps.numer / base_temps.denom);
        }
        fclose(o);
    } else if (sscanf(l, "prendre %899s %d %d %d", f, &sc, &n, &s) == 4) {
        if (!miroir) {
            miroir = mmap(NULL, 0x20000000000ull, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE | MAP_NORESERVE, -1, 0);
            avant = malloc((size_t)MAXPAGES * CAPTURE_PAGE);
            cours.apres = malloc((size_t)MAXPAGES * CAPTURE_PAGE);
            if (miroir == MAP_FAILED) { fprintf(stderr, "[sonde] pas de miroir\n"); return; }
        }
        scene = (uint32_t)sc;
        sortie = fopen(f, "wb");
        // n prises en tout, réparties selon la durée de chaque fonction : 3 au moins, 40 au plus
        double somme = 0;
        for (int i = 0; i < sonde_nombre; i++) somme += (double)ticks[i];
        for (int i = 0; i < sonde_nombre; i++) {
            double v = somme > 0 ? n * (double)ticks[i] / somme : 0;
            voulu[i] = reste[i] = par_s[i] > 0 ? (int)(v < 3 ? 3 : v > 40 ? 40 : v) : 0;
            proba[i] = par_s[i] > 0 ? 10.0 * reste[i] / (par_s[i] * s) : 0;
            voulu[i] = reste[i] = reste[i] * 3 / 2; // le tirage peut en rendre un peu plus que prévu
            moyenne_ns[i] = appels[i] ? (double)ticks[i] * base_temps.numer / base_temps.denom / (double)appels[i] : 1;
        }
        actif = 1; sleep((unsigned)s); actif = 0;
        while (capture_prise) usleep(1000);
        fclose(sortie);
        char g[920];
        snprintf(g, sizeof g, "%s.cibles", f);
        FILE *o = fopen(g, "w");
        for (int i = 0; i < 65536; i++) if (cibles[i]) fprintf(o, "0x%llx\n", (unsigned long long)cibles[i]);
        fclose(o);
        for (int i = 0; i < sonde_nombre; i++) if (reste[i]) fprintf(stderr, "[sonde] 0x%llx : %d prises sur %d\n", sonde_fonctions[i], voulu[i] - reste[i], voulu[i]);
        for (int i = 0; i < 256 && raisons[i].n; i++)
            fprintf(stderr, "[sonde] refus 0x%llx raison %llu adresse 0x%llx : %u\n", raisons[i].cle >> 32, raisons[i].cle >> 28 & 15, raisons[i].cle & 0xfffffff, raisons[i].n);
        memset(raisons, 0, sizeof raisons);
    }
}
