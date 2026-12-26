// SPDX-License-Identifier: GPL-2.0-or-later
/* Rendu vide : exécute les paquets PM4 qui ne dessinent rien (étiquettes, attentes, copies du processeur de
 * commandes, constantes) et signale chaque fin de travail tout de suite. */
#include "rendu.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { PROFONDEUR = 5, FILES = 57, GRAPHIQUE = 56 };
typedef struct { const uint32_t *mots; uint32_t n, pc; } Cadre;
typedef struct { Cadre c[PROFONDEUR]; int p; } Flux;
typedef struct Travail {
    struct Travail *suivant;
    Flux de, ce;                    /* DCB et CCB, ou anneau de calcul */
    uint64_t lecture; uint32_t position;
    void (*atteint)(void *), (*affiche)(void *); void *donnee;
} Travail;
typedef struct { Travail *tete, **queue; uint32_t ce, dc; uint32_t irq; uint64_t attente_ns; } File;

static RenduConfig cfg;
static File files[FILES];
static pthread_mutex_t verrou = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t reveil = PTHREAD_COND_INITIALIZER, vide = PTHREAD_COND_INITIALIZER;
static int en_cours, fini;
static uint8_t constantes[0x10000], gds[0x10000];
static uint64_t paquets_dessin, paquets_calcul, attentes_forcees, images;

static uint64_t ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static void dire(const char *f, unsigned long long a, unsigned long long b, unsigned long long c) {
    char l[256];
    snprintf(l, sizeof l, f, a, b, c);
    if (cfg.journal) cfg.journal(l);
}
/* Pages de 4 Gio d'où viennent les adresses des paquets et des registres de base (couleur, profondeur, shaders). */
static uint64_t vues[256];
static void noter(uint64_t a) { if (a) vues[a >> 32 & 255]++; }
static uint32_t *memoire(uint64_t a) { noter(a); return a ? (uint32_t *)(cfg.base + (a & 0xffffffffffull)) : NULL; }
static uint64_t adresse(uint32_t bas, uint32_t haut) { return (uint64_t)bas | (uint64_t)(haut & 0xffff) << 32; }

static void etiquette(uint64_t a, uint32_t type, uint32_t bas, uint32_t haut) {
    if (type == 1) __atomic_store_n(memoire(a & ~3ull), bas, __ATOMIC_RELEASE);
    else if (type >= 2 && type <= 4)
        __atomic_store_n((uint64_t *)memoire(a & ~7ull), type == 2 ? (uint64_t)bas | (uint64_t)haut << 32 : ns(), __ATOMIC_RELEASE);
}
static int satisfait(const uint32_t *p) {
    if (!(p[0] >> 4 & 1)) return 1;
    const uint32_t v = __atomic_load_n(memoire(adresse(p[1] & ~3u, p[2])), __ATOMIC_ACQUIRE) & p[4], r = p[3];
    switch (p[0] & 7) {
    case 1: return v < r;
    case 2: return v <= r;
    case 3: return v == r;
    case 4: return v != r;
    case 5: return v >= r;
    case 6: return v > r;
    default: return 1;
    }
}
static void copier(const uint32_t *p) {
    const uint32_t vers = p[0] >> 20 & 3, de = p[0] >> 29 & 3, n = p[5] & 0x1fffff;
    if (!n || p[3] == 0x3022c || (p[5] >> 26 & 3)) return;
    if (vers == 1 && (uint64_t)p[3] + n > sizeof gds) return;
    uint8_t *d = vers == 1 ? gds + p[3] : (uint8_t *)memoire(adresse(p[3], p[4]));
    if (!d) return;
    if (de == 2) {
        for (uint32_t i = 0; i + 4 <= n; i += 4) __atomic_store_n((uint32_t *)(d + i), p[1], __ATOMIC_RELEASE);
        return;
    }
    if (de == 1 && (uint64_t)p[1] + n > sizeof gds) return;
    const uint8_t *s = de == 1 ? gds + p[1] : (const uint8_t *)memoire(adresse(p[1], p[2]));
    if (!s) return;
    if (n == 4) __atomic_store_n((uint32_t *)d, *(const uint32_t *)s, __ATOMIC_RELEASE);
    else if (n == 8 && !((uintptr_t)d & 7)) __atomic_store_n((uint64_t *)d, *(const uint64_t *)s, __ATOMIC_RELEASE);
    else memmove(d, s, n);
}
static void entrer(Flux *f, const uint32_t *p, int anneau) {
    const uint32_t *m = memoire(adresse(p[0] & ~3u, p[1]));
    const uint32_t n = p[2] & 0xfffff;
    if (!m || !n) return;
    if ((p[2] >> 20 & 1) && !(anneau && f->p == 0)) f->p--;
    if (f->p + 1 < PROFONDEUR) f->c[++f->p] = (Cadre){m, n, 0};
}

/* 1 : flux terminé ; 0 : arrêté sur une attente. `ce` : moteur des constantes. */
static int avancer(File *q, Flux *f, int graphique, int ce, int force) {
    while (f->p >= 0) {
        Cadre *c = &f->c[f->p];
        if (c->pc >= c->n) { f->p--; continue; }
        const uint32_t t = c->mots[c->pc], op = t >> 8 & 0xff, n = (t >> 16 & 0x3fff) + 1;
        if (t >> 30 != 3 || t == 0xffff1000u) { c->pc += t >> 30 == 0 ? 2 + (t >> 16 & 0x3fff) : 1; continue; }
        if (c->pc + 1 + n > c->n) { f->p--; continue; }
        const uint32_t *p = &c->mots[c->pc + 1];
        uint32_t saut = 0;
        switch (op) {
        case 0x3c: /* WAIT_REG_MEM */
            if (!satisfait(p)) {
                if (!force) return 0;
                if (attentes_forcees++ < 20) dire("[rendu] attente abandonnée : adresse 0x%llx, voulu 0x%llx, lu 0x%llx", adresse(p[1], p[2]), p[3], *memoire(adresse(p[1] & ~3u, p[2])));
                force = 0;
            }
            break;
        case 0x47: /* EVENT_WRITE_EOP */
            etiquette(adresse(p[1], p[2]), p[2] >> 29, p[3], n > 4 ? p[4] : 0);
            if (p[2] >> 24 & 3) cfg.interruption(q->irq);
            break;
        case 0x49: /* RELEASE_MEM */
            etiquette(adresse(p[2], p[3]), p[1] >> 29, p[4], n > 5 ? p[5] : 0);
            if (p[1] >> 24 & 7) cfg.interruption(q->irq);
            break;
        case 0x48: /* EVENT_WRITE_EOS */
            if (p[2] >> 29 == 2) etiquette(adresse(p[1], p[2]), n > 4 ? 2 : 1, p[3], n > 4 ? p[4] : 0);
            break;
        case 0x46: /* EVENT_WRITE : ZPASS_DONE, huit compteurs de pixels marqués valides */
            if ((p[0] >> 8 & 15) == 1 && n >= 3) {
                uint64_t *z = (uint64_t *)memoire(adresse(p[1] & ~7u, p[2]));
                if (z) for (int i = 0; i < 8; i++) __atomic_store_n(&z[2 * i], 1ull << 63 | images, __ATOMIC_RELEASE);
            }
            break;
        case 0x37: { /* WRITE_DATA */
            const uint32_t vers = p[0] >> 8 & 15;
            uint32_t *d = memoire(adresse(p[1] & ~3u, p[2]));
            if ((vers == 1 || vers == 2 || vers == 5) && d && n > 3) {
                if (n == 5 && !((uintptr_t)d & 7) && !(p[0] >> 16 & 1)) __atomic_store_n((uint64_t *)d, (uint64_t)p[3] | (uint64_t)p[4] << 32, __ATOMIC_RELEASE);
                else for (uint32_t i = 3; i < n; i++) __atomic_store_n(p[0] >> 16 & 1 ? d : d + i - 3, p[i], __ATOMIC_RELEASE);
            }
            break;
        }
        case 0x50: copier(p); break;
        case 0x33: case 0x3f: /* INDIRECT_BUFFER_CONST, INDIRECT_BUFFER */
            c->pc += 1 + n;
            if (op == 0x3f || ce) entrer(f, p, !graphique);
            continue;
        case 0x22: { /* COND_EXEC */
            const uint32_t *m = memoire(adresse(p[0] & ~3u, p[1]));
            if (m && !*m) saut = p[n - 1] & 0x3fff;
            break;
        }
        case 0x81: if ((p[0] & 0xffff) + (n - 1) * 4 <= sizeof constantes) memcpy(constantes + (p[0] & 0xffff), p + 1, (n - 1) * 4); break;
        case 0x83: { /* DUMP_CONST_RAM */
            uint32_t *d = memoire(adresse(p[2], p[3]));
            if (d && (p[0] & 0xffff) + (p[1] & 0x7fff) * 4 <= sizeof constantes) memcpy(d, constantes + (p[0] & 0xffff), (p[1] & 0x7fff) * 4);
            break;
        }
        case 0x80: { /* LOAD_CONST_RAM */
            const uint32_t *s = memoire(adresse(p[0], p[1]));
            if (s && (p[3] & 0xffff) + (p[2] & 0x7fff) * 4 <= sizeof constantes) memcpy(constantes + (p[3] & 0xffff), s, (p[2] & 0x7fff) * 4);
            break;
        }
        case 0x84: q->ce++; break;                                           /* INCREMENT_CE_COUNTER */
        case 0x85: q->dc++; break;                                           /* INCREMENT_DE_COUNTER */
        case 0x86: if (!ce && !force && q->ce <= q->dc) return 0; break;     /* WAIT_ON_CE_COUNTER */
        case 0x88: if (ce && !force && q->ce - q->dc >= p[0]) return 0; break; /* WAIT_ON_DE_COUNTER_DIFF */
        case 0x76: /* SET_SH_REG : SPI_SHADER_PGM_LO et HI de chaque étage, COMPUTE_PGM_LO et HI */
            for (uint32_t i = 1; i + 1 < n; i++) {
                const uint32_t r = p[0] + i - 1;
                if (r == 0x8 || r == 0x48 || r == 0x88 || r == 0xc8 || r == 0x108 || r == 0x148 || r == 0x20c) noter((uint64_t)p[i] << 8 | (uint64_t)(p[i + 1] & 0xff) << 40);
            }
            break;
        case 0x69: /* SET_CONTEXT_REG : CB_COLORn_BASE, DB_Z et DB_STENCIL, lecture et écriture, DB_HTILE_DATA_BASE */
            for (uint32_t i = 1; i < n; i++) {
                const uint32_t r = p[0] + i - 1;
                if ((r >= 0x318 && r < 0x390 && (r - 0x318) % 15 == 0) || (r >= 0x12 && r <= 0x15) || r == 0x5) noter((uint64_t)p[i] << 8);
            }
            break;
        case 0x26: noter(adresse(p[0], p[1])); break; /* INDEX_BASE */
        case 0x15: case 0x16: paquets_calcul++; break;
        case 0x24: case 0x25: case 0x27: case 0x2c: case 0x2d: case 0x35: case 0x38: paquets_dessin++; break;
        default: break;
        }
        c->pc += 1 + n + saut;
    }
    return 1;
}

/* L'écran : une image par retour de balayage à 60 Hz, dans l'ordre. */
static struct { void (*affiche)(void *); void *donnee; } ecran[16];
static unsigned ecran_t, ecran_q;
static pthread_mutex_t ecran_verrou = PTHREAD_MUTEX_INITIALIZER;
static void montrer(void (*affiche)(void *), void *donnee) {
    pthread_mutex_lock(&ecran_verrou);
    ecran[ecran_q++ & 15].affiche = affiche;
    ecran[(ecran_q - 1) & 15].donnee = donnee;
    pthread_mutex_unlock(&ecran_verrou);
}
static void *balayage(void *x) {
    (void)x;
    for (uint64_t prochain = ns(); !fini;) {
        prochain += 16666667;
        const uint64_t h = ns();
        if (h < prochain) nanosleep(&(struct timespec){0, (long)(prochain - h)}, NULL);
        else prochain = h;
        void (*affiche)(void *) = NULL;
        void *donnee = NULL;
        pthread_mutex_lock(&ecran_verrou);
        if (ecran_t != ecran_q) { affiche = ecran[ecran_t & 15].affiche; donnee = ecran[ecran_t++ & 15].donnee; }
        pthread_mutex_unlock(&ecran_verrou);
        if (!affiche) continue;
        affiche(donnee);
        if (++images % 600 == 0) for (unsigned i = 0; i < 256; i++) if (vues[i] && images == 1800) dire("[rendu] adresses 0x%llx00000000 : %llu", i, vues[i], 0);
        if (images % 600 == 0) dire("[rendu] %llu images, %llu dessins, %llu calculs ignorés", images, paquets_dessin, paquets_calcul);
    }
    return NULL;
}

static int executer(File *q, Travail *t, int graphique, int force) {
    if (graphique) {
        for (;;) {
            const int ce = avancer(q, &t->ce, 1, 1, force);
            const uint32_t avant = q->dc;
            if (avancer(q, &t->de, 1, 0, force)) { avancer(q, &t->ce, 1, 1, 1); break; }
            if (ce || avant == q->dc) return 0;
        }
    } else if (!avancer(q, &t->de, 0, 0, force)) return 0;
    if (t->lecture) __atomic_store_n(memoire(t->lecture), t->position, __ATOMIC_RELEASE);
    if (t->atteint) t->atteint(t->donnee);
    if (t->affiche) montrer(t->affiche, t->donnee);
    return 1;
}

static void *boucle(void *x) {
    (void)x;
    pthread_mutex_lock(&verrou);
    while (!fini) {
        int reste = 0, fait = 0;
        for (int i = 0; i < FILES; i++) {
            File *q = &files[i];
            Travail *t = q->tete;
            if (!t) continue;
            const uint64_t h = ns();
            const int force = q->attente_ns && h - q->attente_ns > 2000000000ull;
            pthread_mutex_unlock(&verrou);
            const int ok = executer(q, t, i == GRAPHIQUE, force);
            pthread_mutex_lock(&verrou);
            if (ok) {
                q->attente_ns = 0;
                if (!(q->tete = t->suivant)) q->queue = &q->tete;
                free(t);
                en_cours--;
                fait = 1;
            } else {
                if (!q->attente_ns || force) q->attente_ns = h;
                reste = 1;
            }
        }
        if (!en_cours) pthread_cond_broadcast(&vide);
        if (fait) continue;
        if (reste) {
            struct timespec d;
            clock_gettime(CLOCK_REALTIME, &d);
            if ((d.tv_nsec += 200000) >= 1000000000) { d.tv_nsec -= 1000000000; d.tv_sec++; }
            pthread_cond_timedwait(&reveil, &verrou, &d);
        } else pthread_cond_wait(&reveil, &verrou);
    }
    pthread_mutex_unlock(&verrou);
    return NULL;
}

static void ajouter(int file, Travail *t, uint32_t irq) {
    pthread_mutex_lock(&verrou);
    File *q = &files[file];
    q->irq = irq;
    *q->queue = t;
    q->queue = &t->suivant;
    en_cours++;
    pthread_cond_signal(&reveil);
    pthread_mutex_unlock(&verrou);
}
static Travail *neuf(void) {
    Travail *t = calloc(1, sizeof *t);
    if (!t) abort();
    t->de.p = t->ce.p = -1;
    return t;
}
static void remplir(Flux *f, uint64_t a, uint32_t mots) {
    if (a && mots) { f->p = 0; f->c[0] = (Cadre){memoire(a), mots, 0}; }
}

int rendu_init(const RenduConfig *config) {
    pthread_t fil;
    cfg = *config;
    for (int i = 0; i < FILES; i++) files[i].queue = &files[i].tete;
    if (pthread_create(&fil, NULL, boucle, NULL)) return -1;
    pthread_detach(fil);
    if (pthread_create(&fil, NULL, balayage, NULL)) return -1;
    pthread_detach(fil);
    dire("[rendu] rendu vide", 0, 0, 0);
    return 0;
}
void rendu_fin(void) {
    pthread_mutex_lock(&verrou);
    fini = 1;
    pthread_cond_signal(&reveil);
    pthread_mutex_unlock(&verrou);
    dire("[rendu] %llu images, %llu dessins, %llu calculs ignorés", images, paquets_dessin, paquets_calcul);
}
void rendu_memoire_retiree(uint64_t a, uint64_t n) { (void)a; (void)n; }
void rendu_memoire_ecrite(uint64_t a, uint64_t n) { (void)a; (void)n; }
void rendu_graphique(uint32_t nombre, const uint64_t *dcb, const uint32_t *dn, const uint64_t *ccb, const uint32_t *cn) {
    for (uint32_t i = 0; i < nombre; i++) {
        Travail *t = neuf();
        remplir(&t->de, dcb[i], dn[i] / 4);
        if (ccb && cn) remplir(&t->ce, ccb[i], cn[i] / 4);
        ajouter(GRAPHIQUE, t, 0x40);
    }
}
void rendu_calcul(const RenduCalcul *c) {
    Travail *t = neuf();
    remplir(&t->de, c->adresse, c->mots);
    t->lecture = c->lecture;
    t->position = c->position;
    ajouter((int)c->file, t, c->tuyau);
}
void rendu_ecrans(uint32_t premier, uint32_t nombre, const RenduEcran *e) {
    for (uint32_t i = 0; i < nombre; i++) dire("[rendu] tampon d'affichage %llu : 0x%llx, %llu lignes", premier + i, e[i].adresse, e[i].hauteur);
}
void rendu_presenter(uint64_t a, void (*atteint)(void *), void (*affiche)(void *), void *donnee) {
    Travail *t = neuf();
    (void)a;
    t->atteint = atteint; t->affiche = affiche; t->donnee = donnee;
    ajouter(GRAPHIQUE, t, 0x40);
}
void rendu_etiquette_changee(void) { pthread_mutex_lock(&verrou); pthread_cond_signal(&reveil); pthread_mutex_unlock(&verrou); }
void rendu_attendre(void) {
    pthread_mutex_lock(&verrou);
    while (en_cours) pthread_cond_wait(&vide, &verrou);
    pthread_mutex_unlock(&verrou);
}
