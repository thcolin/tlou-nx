# Étape 2 : mémoire que le jeu peut rendre

Mesuré le 2026-12-25 sur le Mac, version PS4 `CUSA00556` 1.11. Outils : `tools/mesure-memoire/essai.sh`, `tas.py` et `patchs-111.xml`.

## Résultat

Session de 47 minutes : dix minutes de combat à Pittsburgh, cinq autres niveaux, puis le prologue avec sa cinématique. Mémoire flexible comprise.

| Pic, en Mio | Sans réduction | Avec réductions |
|---|---|---|
| Touché | 2615 | 2098 |
| Non vide, par page de 16 Kio | 2041 | 1702 |
| Non vide, par bloc de 2 Mio | 2252 | 1920 |

- Critère de l'étape 2, 1900 Mio non vides : tenu par page, dépassé de 20 Mio par bloc de 2 Mio.
- En rendant les blocs vides toutes les 10 s : 1742 Mio occupés en médiane, 2080 au pic, pendant un chargement.
- Budget estimé sur la Switch : environ 1760 Mio, voir `docs/mesure-ps4.md`.

## Réductions retenues

| Tas | Avant, en Mio | Après, en Mio |
|---|---|---|
| `GAME_TO_GPU`, `RENDER_TO_GPU` et tas d'image | 888 | 580 |
| `TEXTURE` | 1004 | 750 |
| `RESOURCES_TO_GPU` et `TAGGED_GPU_HEAP` | 256 | 100 |
| `LOADING_HEAP` | 523 | 325 |
| `LEVEL_BUFFER` | 256 | 128 |
| `RENDER_TARGET` 133, rendu en 1280x720 | 659 | 500 |
| `SCREENSHOT_ALLOC` | 127 | 1 |

- Les caches de fichiers descendent à 4 Mio chacun, et les six tampons de commandes par image de 24 à 2,75 Mio.
- Aucun défaut visible sur les captures. `TEXTURE` à 560 enlèverait environ 90 Mio de plus, avec des textures plus floues.
- Le rendu en 960x540 donne une scène noire : à corriger avant de s'en servir.

## Ce qui reste incertain

- Les surfaces de rendu sont hors de ce relevé, le Mac les garde ailleurs. C'est le principal risque mémoire, à mesurer à l'étape 3.
- Une seule cinématique et une partie des niveaux ont été jouées. La cinématique du prologue ajoute 268 Mio à elle seule.
- Sur le Mac, le jeu s'est bloqué plusieurs fois au lancement, même sans réduction. Cause inconnue.
