# Portage de la version PS4 : plan par étapes

Écrit le 2026-12-25. Base : `KaueSantosOFC/OlympusPort` `7060a4e`, God of War III Remastered sur Switch, licence GPL-2.0-or-later. Contrainte : le jeu tourne directement sur la Switch, sans streaming ni lecture à distance.

## Ce qu'on peut attendre

| Scène | Estimation à 1785 MHz |
|---|---|
| Université, extérieur calme | 30 fps possibles |
| Boston, zone avec passants | 14 à 23 fps |

Estimation tirée des temps relevés sur la console par `OlympusPort` (`docs/switch/PROGRESSO_2026-12-02_A272.md:19`). Elle suppose un partage parfait entre trois cœurs. God of War III y prend 42,5 ms de jeu et 24 ms de rendu par image en combat.

## Où trouver la mémoire

- Il manque environ 800 Mio, voir `docs/mesure-ps4.md`.
- Blocs de 2 Mio touchés mais vides : 2474 - 1938 = 536 Mio à rendre à la console.
- La table des tas du moteur est dans l'exécutable, adresse `0x14A58C0`. Les tas à réduire en premier sont les anneaux `RENDER_TO_GPU`, `RESOURCES_TO_GPU` et `GAME_TO_GPU`, puis `TEXTURE`.
- En dernier recours, une Switch passée à 8 Go donne 6964 Mo aux applications.

## Ce qu'il faut écrire

- `sceFiber`, absent d'`OlympusPort`. Du code existe dans `PS4Recomp` et les ports Android.
- Les compute shaders qui écrivent dans des buffers. `OlympusPort` les ignore (`switch/gpulib/shim/gow3_render_dk.cpp:8622`), et les personnages de The Last of Us en dépendent.
- La conversion F16C, et les modules Sony propres au jeu.

## Étapes

| Étape | Travail | Arrêt si |
|---|---|---|
| 1 | Chronométrer sur la Switch une dizaine de fonctions lourdes du jeu, traduites, sans image | université au-dessus de 55 ms de jeu par image |
| 2 | Sur le Mac, mesurer chaque tas, réduire ceux du plan, jouer une heure avec des combats | plus de 1900 Mio non vides |
| 3 | Rejouer sur la Switch une image capturée, en 540p | rendu au-dessus de 30 ms, ou GPU au-dessus de 33 ms |
| 4 | Démarrer le moteur jusqu'à l'écran titre | blocage ou plantage en 30 minutes |
| 5 | Un niveau jouable, l'université, puis Boston | moins de 25 fps, puis moins de 20 fps |

Les étapes 1 et 2 ne demandent aucun portage. Elles tranchent les deux risques les plus graves.
