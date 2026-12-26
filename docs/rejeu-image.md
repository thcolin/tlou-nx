# Étape 3 : une image du jeu rendue par la Switch

Mesuré le 2026-12-26 sur une Switch V1, processeur 1785 MHz, GPU 768 MHz, mémoire 1600 MHz. Scène `uni-start-1`, en 1280x720. Outil : `tools/rejeu-image/`.

## Résultat

L'image s'affiche complète : 1858 dessins, 1867 calculs. Une seule sorte de commande n'est pas gérée, sans effet visible.

| Mesure | Résultat | Limite |
|---|---|---|
| Préparer les commandes, processeur | 7,6 ms | 30 ms |
| Préparer et envoyer au GPU, processeur | 42,4 ms | 30 ms |
| Rendu, GPU | 104,7 ms | 33 ms |
| Textures, surfaces, code et tampons | 445 Mio | compté dans le budget mémoire |

- L'envoi au GPU prend 35 ms, ce qui est anormal : à corriger.
- Le temps processeur est un peu optimiste : le choix des shaders est fait d'avance.
- Le critère GPU de l'étape 3 n'est pas tenu. Il était prévu en 960x540, la mesure est en 1280x720.

## Où passe le temps du GPU

Temps par groupe de passes, avec attente entre les groupes, 111 ms au total.

| Groupes | Contenu | Temps |
|---|---|---|
| 1 à 6 | huit calculs, sans doute tissu et cheveux | 26 ms |
| 8 et 10 | 1486 calculs, sans doute les sommets animés | 13 ms |
| 24 et 72 | deux passes de 469 dessins, la scène | 13 ms |
| 35, 89, 110, 115 et autres | dessins en plein écran, éclairage et effets | 22 ms |
| Le reste | ombres, autres calculs | 37 ms |

## Défaut visible

Par moments, les mèches d'Ellie s'étirent vers la gauche. Le reste de l'image ne change pas. Cause à trouver : le programme rejoue la même image en boucle, et les cheveux sont un calcul qui repart de son résultat précédent.

## Variantes du 2026-12-26, GPU à 460 MHz

La console était en portable sur batterie : `sys-clk` 2 y limite le GPU de la V1 à 460 MHz, même si sa configuration demande 768. Branchée en USB, la limite est 768. Temps en ms par image.

| Variante | Université, GPU | Boston, GPU | Processeur |
|---|---|---|---|
| Premier essai | 157 | 135 | 63 et 52 |
| Shaders corrigés, image intacte | 109 | 96 | 9 et 8 |
| Tous les leviers, 960x540 | 60 | 62 | 9 et 7 |

- À 768 MHz, tous les leviers donneraient environ 40 ms, d'après le rapport mesuré sur la première variante : 105 ms à 768, 157 à 460. À confirmer.
- L'envoi au GPU est corrigé : l'anneau de commandes de deko3d était trop petit.
- Les mèches d'Ellie sont corrigées : les tampons du tissu n'étaient pas marqués `coherent`. L'écart au calcul du Mac tombe à 0,006.
- Dans la variante la plus légère, les sommets animés prennent encore 27 ms sur 62 à Boston, et 15 sur 60 à l'université. C'est le prochain gain à chercher.
- Un tableau que le GPU calcule est relu par le processeur dans la même image, pour 93 étages de shaders à l'université et 166 à Boston. Le portage devra attendre ou recalculer ces valeurs.

## Variantes du 2026-12-26, en portable branché

Même programme, console en portable, branchée en USB. Temps du GPU en ms par image, processeur à 7 à 9 ms.

| Variante | Université | Boston |
|---|---|---|
| Shaders corrigés, image intacte, 768 MHz | 75 | 64 |
| Tous les leviers, 960x540, 768 MHz | 41 | 43 |
| Tous les leviers et surfaces comprimées, 921 MHz | 36 | 37 |

- `sys-clk` accorde aussi 921 MHz avec le chargeur utilisé.
- Objectif : 30 fps en portable branché en USB, en 960x540 avec effets réduits. Limite : 33 ms.
- Les sommets animés prennent 17,5 ms sur 43 à Boston et 9,4 sur 41 à l'université, à 768 MHz. Divisés par deux, on arriverait à 34 et 36 ms.

## Rendu allégé du 2026-12-26 : limite de 33 ms tenue

Console en portable, branchée en USB. Temps du GPU en ms par image, en 960x540 agrandi en 1280x720.

| Variante | Université | Boston |
|---|---|---|
| Tous les leviers, 768 MHz | 41 | 42 |
| Rendu retenu, 768 MHz | 27 | 23 |
| Rendu retenu, avec occlusion ambiante, 768 MHz | 31 | 29 |
| Rendu retenu, avec tissu animé, 768 MHz | 37 | 26 |
| Rendu retenu, sur batterie, 460 MHz | 39 | 33 |

- Rendu retenu : variante 8, tissu figé, sans occlusion ambiante, ombres en demi-taille, effets de fin coupés, lissage et agrandissement qui suit les arêtes.
- Le gain vient surtout des sommets animés que rien ne lit dans l'image : les sauter retire 8 ms à l'université et 12 à Boston.
- Processeur, thread de rendu : 12 ms à l'université, 9 à Boston.
- Total du processeur avec le jeu (`docs/banc-processeur.md`) et 8 ms de son : 55 et 82 ms, pour 100 disponibles sur trois cœurs à 30 fps.
- Mesuré sur deux images fixes. Le rendu en direct ajoutera le suivi des données que le jeu modifie.
