// SPDX-License-Identifier: GPL-2.0-or-later
#include "paquet.h"
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#undef read
#undef write
#undef fread
typedef struct { char *nom; uint64_t taille; uint32_t n; uint64_t (*m)[2]; } Fichier;
static Fichier *fichiers;
static uint32_t nombre;
static _Atomic(Fichier *) ouverts[1024];

static void dossiers(char *p) { for (char *s = strchr(p, '/'); (s = strchr(s + 1, '/'));) { *s = 0; mkdir(p, 0777); *s = '/'; } }
int paquet_poser(const char *dossier, uint64_t libre, void (*dire)(const char *, uint64_t, uint64_t), char *raison, size_t taille_raison) {
    char p[512], t[8];
    uint64_t total = 0, fait = 0, besoin = 64ull << 20;
    snprintf(raison, taille_raison, "titre.paquet est abîmé : le renvoyer");
    snprintf(p, sizeof p, "%stitre.paquet", dossier);
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    if (fread(t, 1, 8, f) != 8 || memcmp(t, "TLOUPAQ1", 8) || fread(&nombre, 4, 1, f) != 1 || nombre > 4096 || !(fichiers = calloc(nombre, sizeof *fichiers))) goto casse;
    for (uint32_t i = 0; i < nombre; i++) {
        Fichier *x = &fichiers[i];
        uint32_t l;
        if (fread(&l, 4, 1, f) != 1 || l > 400 || !(x->nom = calloc(1, l + 1)) || fread(x->nom, 1, l, f) != l || strstr(x->nom, "..") || fread(&x->taille, 8, 1, f) != 1 ||
            fread(&x->n, 4, 1, f) != 1 || x->n > 1 << 20 || !(x->m = malloc(x->n * 16ull + 1)) || fread(x->m, 16, x->n, f) != x->n) goto casse;
        for (uint32_t k = 0; k < x->n; k++) {
            if (x->m[k][0] > x->taille || x->m[k][1] > x->taille - x->m[k][0]) goto casse;
            total += x->m[k][1];
        }
    }
    snprintf(p, sizeof p, "%sjeu/paquet-pose.txt", dossier);
    struct stat s;
    if (stat(p, &s)) {
        const size_t grain = 1 << 20;
        for (uint32_t i = 0; i < nombre; i++) {
            snprintf(p, sizeof p, "%sjeu/%s", dossier, fichiers[i].nom);
            const uint64_t la = stat(p, &s) ? 0 : (uint64_t)s.st_size;
            if (la < fichiers[i].taille) besoin += fichiers[i].taille - la;
        }
        if (libre < besoin) {
            snprintf(raison, taille_raison, "place insuffisante sur la carte : il faut %llu Mio libres, il y en a %llu", (unsigned long long)(besoin >> 20), (unsigned long long)(libre >> 20));
            goto casse;
        }
        char *b = malloc(grain);
        for (uint32_t i = 0; b && i < nombre; i++) {
            Fichier *x = &fichiers[i];
            snprintf(p, sizeof p, "%sjeu/%s", dossier, x->nom);
            dossiers(p);
            if (!stat(p, &s) && (uint64_t)s.st_size == x->taille && x->taille > grain) { // déjà copié en entier : ne pas l'abîmer
                for (uint32_t k = 0; k < x->n; k++) { fseeko(f, (off_t)x->m[k][1], SEEK_CUR); fait += x->m[k][1]; }
                printf("[paquet] %s déjà là\n", x->nom);
                continue;
            }
            dire(x->nom, fait, total);
            FILE *o = fopen(p, "wb");
            if (!o || ftruncate(fileno(o), (off_t)x->taille)) { snprintf(raison, taille_raison, "création refusée : %.200s", p); goto casse; }
            for (uint32_t k = 0; k < x->n; k++) {
                fseeko(o, (off_t)x->m[k][0], SEEK_SET);
                for (uint64_t r = x->m[k][1]; r;) {
                    const size_t n = r < grain ? (size_t)r : grain;
                    if (fread(b, 1, n, f) != n || fwrite(b, 1, n, o) != n) { snprintf(raison, taille_raison, "écriture coupée : %.200s", p); goto casse; }
                    r -= n; fait += n;
                    dire(x->nom, fait, total);
                }
            }
            if (fclose(o)) goto casse;
        }
        free(b);
        snprintf(p, sizeof p, "%sjeu/paquet-pose.txt", dossier);
        FILE *o = fopen(p, "w");
        if (o) fclose(o);
    }
    fclose(f);
    return 1;
casse:
    fclose(f);
    nombre = 0;
    return -1;
}

void paquet_ouvert(int fd, const char *chemin) {
    if (fd < 0 || fd >= 1024) return;
    Fichier *t = NULL;
    const char *c = strstr(chemin, "/jeu/");
    for (uint32_t i = 0; c && i < nombre && !t; i++) if (!strcmp(fichiers[i].nom, c + 5)) t = &fichiers[i];
    ouverts[fd] = t;
}
void paquet_controler(int fd, uint64_t a, size_t n) {
    static _Atomic int dits;
    const Fichier *x = fd >= 0 && fd < 1024 ? ouverts[fd] : NULL;
    if (!x || !n) return;
    for (uint32_t k = 0; k < x->n; k++) if (a >= x->m[k][0] && a + n <= x->m[k][0] + x->m[k][1]) return;
    if (dits++ < 40) printf("[paquet] lecture hors du paquet : %s, 0x%llx + 0x%zx\n", x->nom, (unsigned long long)a, n);
}
