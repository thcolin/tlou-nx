// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
// Pose titre.paquet (paquet.py) dans jeu/ : 1 posé ou déjà fait, 0 pas de paquet, -1 échec, expliqué dans `raison`.
// `libre` : place libre sur la carte, contrôlée avant de créer quoi que ce soit. `dire` montre l'avancement.
int paquet_poser(const char *dossier, uint64_t libre, void (*dire)(const char *fichier, uint64_t fait, uint64_t total), char *raison, size_t n);
void paquet_controler(int fd, uint64_t debut, size_t taille); // signale une lecture hors des morceaux posés
void paquet_ouvert(int fd, const char *chemin);
void portage_manque(const char *fichier, bool absent); // principal.c : arrête le jeu avec un message, sauf pendant le démarrage
