# Étape 4 : le moteur du jeu sur la Switch

Mesuré le 2026-12-26 sur une Switch V1, processeur 1785 MHz, GPU 768 MHz, mémoire 1600 MHz. Code : `tools/portage/`.

## Moteur, sans image

- Le jeu entier, 49 383 fonctions traduites, atteint l'écran titre et le tient 33 minutes : 120 491 images, 59,9 par seconde.
- Mémoire du jeu : 1198 Mio placés au plus, sur 2736 réservés, sans les réductions de `docs/memoire-par-tas.md`.
- 274 Mio de fichiers suffisent pour l'écran titre. Le programme recrée les autres à leur taille, vides.
- Le titre qui lance le programme doit avoir un espace d'adresses de 39 bits. Avec 36 bits, le jeu ne trouve pas de place.
- Défaut connu : le jeu annonce une sauvegarde endommagée au démarrage. Il n'arrive pas à ouvrir `USR-DATA` en écriture.

## Rendu en direct, sans le moteur

Dix images consécutives de l'université, rejouées par les appels du jeu. Temps en ms par image, en 960x540.

| Réglage | GPU | Processeur |
|---|---|---|
| Tissu animé | 69 | 37 |
| Tissu figé | 31 | 38 |

- Limite pour 30 images par seconde : 33 ms chacun. Le GPU tient avec le tissu figé, pas le processeur.
- Tissu : le jeu en calcule un pas par tranche d'environ 11 ms écoulées, 9 au plus, et chaque pas coûte environ 5 ms de GPU. La suite d'images a été capturée au ralenti et en fait 9. À 30 images par seconde, le jeu en ferait 3, soit environ 15 ms.
- Processeur par poste : paquets 10, liaisons 7, cache 6, tables 4, envois 3, shaders 3, sommets 2, état 1.
- Mémoire du rendu : 325 Mio.

## Suite

Réunir les deux, pour afficher le vrai écran titre. Le critère reste 30 minutes sans blocage ni plantage.
