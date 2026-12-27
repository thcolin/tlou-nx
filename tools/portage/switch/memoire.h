// SPDX-License-Identifier: GPL-2.0-or-later
// Mémoire du jeu sur la Switch : un espace de 73 Gio dont chaque bloc de 2 Mio est placé au premier accès.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define PORTAGE_BLOC 0x200000ull
#define PORTAGE_ESPACE 0x1240000000ull
extern volatile uint8_t portage_blocs[PORTAGE_ESPACE / PORTAGE_BLOC];
#ifndef PORTAGE_TAS_HOTE
#define PORTAGE_TAS_HOTE (1300ull << 20) // malloc : 400 Mio pour le moteur, 768 réservés par le rendu, et une marge
#endif
uint8_t *portage_espace(void); // la base, ou NULL, expliqué dans portage_refus ; les appels suivants rendent la même
extern const char *portage_refus;
bool portage_placer(uint64_t adresse, uint64_t taille);
void portage_retirer(uint64_t adresse, uint64_t taille); // la plage se relit comme des zéros
void portage_toucher(const void *p, size_t n);   // avant un appel du noyau : place la plage si elle est au jeu
extern bool portage_emulateur;                    // Ryujinx ne livre pas les fautes au programme : tout se place à l'allocation
void portage_alloue(uint64_t adresse, uint64_t taille);
typedef struct { uint32_t places, maximum, reserve; uint64_t fautes, refus; uint32_t erreur; uint64_t adresse; } PortageMemoire;
extern volatile PortageMemoire portage_memoire;
extern uint8_t *portage_base;

#include <switch/kernel/thread.h>
typedef struct { _Atomic(Thread *) fil; const char *volatile nom; } PortageFil; // les fils créés par portage_fil
extern PortageFil portage_fils[96];
