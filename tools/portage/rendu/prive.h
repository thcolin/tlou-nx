// Réglages, mesures et banc d'essai de la bibliothèque de rendu, hors de rendu.h.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { P_ATTENTE, P_PAQUETS, P_SHADERS, P_TABLES, P_ETAT, P_LIAISONS, P_SOMMETS, P_TEXTURES, P_CACHE, P_ENVOIS, P_NOMBRE };
typedef struct {
    uint64_t images;
    double cpu_ms, gpu_ms;               // dernière image : travail du fil de rendu, du premier au dernier travail du GPU
    double cache_ms;                     // dont vidage du cache du processeur
    float postes[P_NOMBRE];              // ms du fil de rendu, par poste
    uint32_t tables, tables_evitees, etats_evites, sommets_tardifs, tissus; // tissus : calculs dont les pas ont pu être bornés
    double textures_ms;                  // dont textures converties
    uint32_t dessins, calculs, lots, sommets_remis, sommets_lances, barrieres, trous, envois;
    uint32_t copies_tables;              // valeurs calculées par le GPU et copiées pour lui dans les constantes
    uint32_t textures_neuves, textures_changees, textures_sorties, textures_reduites;
    uint32_t shaders_absents, octets_vides_kio;
    uint32_t mio[6];                     // anneau, textures, surfaces, code, divers, écran
} RenduMesures;
void rendu_mesures(RenduMesures *m);
/* Noms : echelle (en millièmes), tissu, ombres, ao, effets, lisser, agrandir (0 bilinéaire, 1 bicubique, 2 suivi d'arêtes),
 * compression, textures_mio, cache_cpu (1 : par page, 2 : d'un bloc par le noyau à chaque envoi graphique), barrieres (1 : toujours pleines), directs (1 : sommets calculés tout de suite, un par un),
 * egalite (1 : profondeur égale tolérante), zcull, postes (1 : temps par poste, 2 ms de mesure par image),
 * tissu (0 figé, 1 calculé, 2 une image sur deux), tissu_pas (pas de calcul au plus par image, 0 : ceux du jeu). Prend effet à l'image suivante ; faux si le nom est inconnu. */
bool rendu_regler(const char *nom, int valeur);
/* Banc d'essai : mémoire à zéro pour la mémoire du jeu, 900 Mio en tout, par blocs de 2 Mio. */
uint8_t *rendu_test_reserver(uint64_t taille);
/* Banc d'essai : place une plage du jeu à une autre adresse du processeur que `base + adresse`. */
void rendu_test_placer(uint64_t adresse, uint64_t taille, void *memoire);
/* Relève l'image affichée au prochain rendu_presenter : 1280x720 RGBA dans `vers`. */
void rendu_test_relever(uint8_t *vers);
/* Un bandeau RGBA de 1280 de large par-dessus l'image, nul pour l'enlever. */
void rendu_test_bandeau(const uint32_t *pixels, uint32_t hauteur);
/* Mise au point. Après une panne du GPU, la file est recréée et le jeu continue ; en mode travail par travail, le travail fautif est
 * nommé avec tout ce qu'il liait, et ne se lance plus. Nombre de pannes ; plus aucune file ; contrôle de la mémoire partagée sur 2 Mio libres. */
void rendu_test_pas(bool oui);
uint32_t rendu_test_pannes(void);
bool rendu_test_mort(void);
void *rendu_test_fil(void);                      // Thread * du rendu, pour le profileur
bool rendu_test_memoire(uint64_t adresse);
extern const char *rendu_pack, *rendu_repli;     // chemins : shaders compilés d'avance ; dossier où garder ceux qui manquent, sdmc:/switch/tlou/manquants s'il existe
#ifdef __cplusplus
}
#endif
