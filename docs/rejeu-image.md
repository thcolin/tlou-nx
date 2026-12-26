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
