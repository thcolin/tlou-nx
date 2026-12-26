// Réglages, mesures et banc d'essai de la bibliothèque de rendu, hors de rendu.h.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint64_t images;
    double cpu_ms, gpu_ms;               // dernière image : travail du fil de rendu, du premier au dernier travail du GPU
    double cache_ms;                     // dont vidage du cache du processeur
    double textures_ms;                  // dont textures converties
    uint32_t dessins, calculs, lots, sommets_remis, sommets_lances, barrieres, trous, envois;
    uint32_t copies_tables;              // valeurs calculées par le GPU et copiées pour lui dans les constantes
    uint32_t textures_neuves, textures_changees, textures_sorties, textures_reduites;
    uint32_t shaders_absents, octets_vides_kio;
    uint32_t mio[6];                     // anneau, textures, surfaces, code, divers, écran
} RenduMesures;
void rendu_mesures(RenduMesures *m);
/* Noms : echelle (en millièmes), tissu, ombres, ao, effets, lisser, agrandir (0 bilinéaire, 1 bicubique, 2 suivi d'arêtes),
 * compression, textures_mio, cache_cpu. Prend effet à l'image suivante ; faux si le nom est inconnu. */
bool rendu_regler(const char *nom, int valeur);
/* Banc d'essai : place une plage du jeu à une autre adresse du processeur que `base + adresse`. */
void rendu_test_placer(uint64_t adresse, uint64_t taille, void *memoire);
/* Relève l'image affichée au prochain rendu_presenter : 1280x720 RGBA dans `vers`. */
void rendu_test_relever(uint8_t *vers);
/* Un bandeau RGBA de 1280 de large par-dessus l'image, nul pour l'enlever. */
void rendu_test_bandeau(const uint32_t *pixels, uint32_t hauteur);
/* Mise au point : un envoi attendu par travail, panne du GPU constatée, contrôle de la mémoire partagée sur 2 Mio libres. */
void rendu_test_pas(bool oui);
bool rendu_test_perdu(void);
bool rendu_test_memoire(uint64_t adresse);
extern const char *rendu_pack, *rendu_repli;     // chemins : shaders compilés d'avance, shaders compilés sur place
#ifdef __cplusplus
}
#endif
