// Rejoue des captures et chronomètre. Commun au Mac et à la Switch ; la plateforme fournit les fonctions pf_*.
#ifndef REJOUE_H
#define REJOUE_H
#include <stdint.h>
#include <stdio.h>
#include "x64ctx.h"
#include "capture.h"

#define BANC_VIDE 0x9a00 // une fonction du jeu réduite à « ret »
typedef void (*Lanceur)(X64Ctx *ctx, uint64_t fonction); // une version du code du jeu

uint64_t pf_ticks(void);
double pf_ns(uint64_t ticks);
// Prépare des pages accessibles à base + adresse pour toutes les adresses données (triées, sans doublon). 0 : échec.
uint64_t pf_memoire(const uint64_t *pages, uint32_t n);
void pf_froid(uint64_t adresse, uint64_t taille);       // données hors de tous les caches
void pf_froid_tout(void);                               // là où pf_froid est sans effet
void pf_froid_code(uint64_t adresse, uint64_t taille);  // instructions hors de tous les caches
void pf_note(const char *ligne);                        // avancement, à l'écran
int pf_continuer(void);

int charger(const char *captures);
int rejouer(FILE *sortie, const char *nom, Lanceur lance, uint64_t code, uint64_t taille_code);
void lancer_x64recomp(X64Ctx *ctx, uint64_t fonction);
void bornes_x64recomp(uint64_t *a, uint64_t *b);
extern int rejoue_detail; // 1 : écrit les différences
extern int rejoue_court;  // 1 : sans la mesure « données froides »
void apprendre(Lanceur lance);   // PGO : exécute les captures de numéro pair
extern int rejoue_essai;  // 1 : un seul tour par capture, sans chronomètre
#endif
