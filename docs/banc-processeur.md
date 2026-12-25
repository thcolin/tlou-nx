# Étape 1 : vitesse du code du jeu sur la Switch

Mesuré le 2026-12-25 sur une Switch V1, processeur à 1785 MHz demandés et mesurés, mémoire à 1600 MHz. Outil : `tools/banc-processeur/`.

## Méthode

- 1106 appels réels du jeu, enregistrés sur le Mac avec leurs données, dans deux scènes. Ils couvrent 73 % du travail du jeu à l'université et 80 % à Boston.
- Code traduit par `x64recomp` d'`OlympusPort`, compilé par devkitA64, rejoué sur la console sans image.
- Les 1106 résultats sont identiques à ceux de `x64recomp` sur le Mac. 1087 sont identiques à ce que le jeu a écrit pendant la capture.

## Résultat, en ms de jeu par image, tous cœurs additionnés

| Scène | Estimation | Fourchette | Sans `0xc25cd0` |
|---|---|---|---|
| Université | 50 | 36 à 57 | 46 |
| Boston, avec passants | 112 | 92 à 127 | 86 |

- Fourchette : du cache tout chaud à la part froide doublée. `bilan.py` donne le détail.
- `0xc25cd0` est un calcul en 256 bits que `x64recomp` traduit mal. Un portage la réécrirait.
- Critère de l'étape 1, 55 ms à l'université : tenu, de peu.

## Ce que ça donne en images par seconde

Hypothèse : 30 ms de rendu et 8 ms de son par image, d'après `docs/plan-portage.md` et les relevés d'`OlympusPort`, partage parfait entre trois cœurs.

| Scène | Total par image | Images par seconde au mieux |
|---|---|---|
| Université | 88 ms | 30 |
| Boston, `0xc25cd0` réécrite | 124 ms | 24 |
| Boston, en l'état | 150 ms | 20 |

Le partage réel sera moins bon. Le rendu de The Last of Us n'a pas été mesuré sur la console : c'est l'étape 3.

## Traduction améliorée, mesurée le 2026-12-26

Même console, mêmes captures, mêmes horloges. Variante `neuf_lto`, en ms de jeu par image.

| Scène | Avant | Après |
|---|---|---|
| Université | 49 | 35 |
| Boston, avec passants | 111 | 65 |

- Le gain vient surtout de correctifs dans `x64recomp` : registres de 256 bits, appels par registres, comparaisons et racines.
- `neuf`, `neuf_lto`, `neuf_pgo` et `neuf_cpu` se tiennent à 3 % près : le PGO et le LTO n'apportent presque rien. `neuf_O3` est plus lent.
- Les résultats de la console sont identiques à ceux du Mac sur les 1106 captures. 66 diffèrent de la première version, par des arrondis identiques à ceux de `PS4Recomp` ou des octets sans valeur.
- Avec les 38 ms de rendu et de son supposés plus haut, Boston ferait 103 ms, soit 29 images par seconde au mieux sur trois cœurs.
