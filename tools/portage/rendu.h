// SPDX-License-Identifier: GPL-2.0-or-later
/* Interface entre le moteur traduit et la bibliothèque de rendu.
 *
 * Les adresses `uint64_t` sont celles du jeu : l'octet A du jeu se lit à
 * `base + A`. Les fonctions sont appelées par les fils du jeu ; `rendu_graphique`
 * et `rendu_calcul` peuvent l'être en même temps par deux fils.
 */
#ifndef PORTAGE_RENDU_H
#define PORTAGE_RENDU_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t *base;
    /* Switch : la mémoire du jeu est placée par blocs de 2 Mio, au premier accès du
     * processeur. `blocs[adresse >> 21]` est non nul quand le bloc est placé ; un
     * bloc non placé se lit comme des zéros. Le GPU ne provoque pas ce placement :
     * avant qu'il lise ou écrive une plage, appeler `placer`. `base + adresse` est
     * alors une mémoire de type AliasCodeData, alignée sur 2 Mio, que `dkMemBlock`
     * doit accepter comme `storage`. Ailleurs que sur Switch, `blocs` est nul et
     * `placer` ne fait rien. */
    const volatile uint8_t *blocs;
    bool (*placer)(uint64_t adresse, uint64_t taille);
    /* À appeler quand un paquet demande une interruption (EVENT_WRITE_EOP,
     * RELEASE_MEM) : 0x40 pour la file graphique, 0 à 6 pour le tuyau de calcul.
     * L'étiquette doit être écrite avant. N'importe quel fil peut l'appeler. */
    void (*interruption)(uint32_t numero);
    /* Une ligne dans le journal du port, sans fin de ligne. */
    void (*journal)(const char *ligne);
    /* Cœur du fil de rendu sur Switch. Les fils du jeu vont sur les cœurs 0 à 2, le
     * son sur le 3 quand le système l'autorise. */
    int coeur;
} RenduConfig;

/* Zéro si tout va bien. Appelé avant le premier fil du jeu. */
int rendu_init(const RenduConfig *config);
void rendu_fin(void);

/* La plage va être rendue au système, en blocs entiers de 2 Mio : ne rend la main
 * que lorsque le GPU ne l'utilise plus et qu'aucun `dkMemBlock` ne la couvre. */
void rendu_memoire_retiree(uint64_t adresse, uint64_t taille);

/* Le système a écrit dans la plage : lecture de fichier, image vidéo, police. Les
 * écritures du code du jeu, memcpy et memset compris, ne sont pas signalées. */
void rendu_memoire_ecrite(uint64_t adresse, uint64_t taille);

/* Un appel à sceGnmSubmitCommandBuffers : `nombre` paires de tampons DCB et CCB,
 * tailles en octets. `ccb` et `ccb_taille` peuvent être nuls, une taille de CCB
 * aussi. Les paquets PM4 sont ceux du jeu, paquets de changement d'image
 * compris. Le jeu réutilise ses tampons dès que l'étiquette de fin est écrite. */
void rendu_graphique(uint32_t nombre, const uint64_t *dcb, const uint32_t *dcb_taille,
                     const uint64_t *ccb, const uint32_t *ccb_taille);

/* Un appel à sceGnmDingDong : `mots` mots de 32 bits à lire à `adresse`, dans
 * l'anneau de la file `file`. Quand ils sont exécutés, la bibliothèque écrit
 * `position` à l'adresse `lecture` si elle n'est pas nulle. */
typedef struct {
    uint32_t file;     /* de 0 à 55 */
    uint32_t tuyau;    /* de 0 à 6, numéro d'interruption */
    uint64_t adresse;
    uint32_t mots;
    uint64_t lecture;
    uint32_t position;
} RenduCalcul;
void rendu_calcul(const RenduCalcul *travail);

typedef struct {
    uint64_t adresse;
    uint32_t largeur, hauteur;
    uint32_t pas;      /* pixels par ligne */
    uint32_t pavage;   /* 0 : pavé, 1 : linéaire (SceVideoOutTilingMode) */
    uint32_t format;   /* ScePixelFormat du jeu */
} RenduEcran;

/* sceVideoOutRegisterBuffers : `nombre` tampons d'affichage à partir de l'indice
 * `premier`. */
void rendu_ecrans(uint32_t premier, uint32_t nombre, const RenduEcran *ecrans);

/* Présente le tampon d'affichage placé à `adresse`, après tout ce qui a été soumis
 * avant. `atteint` est appelé quand la file graphique arrive à ce point, puis
 * `affiche` quand l'image est à l'écran ; l'un et l'autre une seule fois, dans cet
 * ordre, même si l'image est abandonnée. */
void rendu_presenter(uint64_t adresse, void (*atteint)(void *), void (*affiche)(void *), void *donnee);

/* Le port vient de remettre à zéro une étiquette d'écran : un WAIT_REG_MEM en
 * attente peut repartir sans attendre son prochain contrôle. */
void rendu_etiquette_changee(void);

/* Attend la fin de tout ce qui est soumis. */
void rendu_attendre(void);

#ifdef __cplusplus
}
#endif
#endif
