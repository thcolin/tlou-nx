# Demandes de la bibliothèque de rendu à propos de rendu.h

La bibliothèque est dans `tools/portage/rendu/`. Elle suit `rendu.h` tel qu'il est au 26/12 (`blocs`, `placer`). Aucune demande ne bloque la mise au point.

## À trancher

1. **Cœur du fil de rendu.** La bibliothèque crée deux fils : le rendu, et la fin des envois, qui écrit les étiquettes et appelle `interruption`. Ils sont aujourd'hui sur le cœur par défaut. Demande : un champ `coeur` dans `RenduConfig`, ou un numéro de cœur fixé d'avance.
2. **Adresses.** Le GPU voit de `0x1000000000` à `0x11FFFFFFFF`, 8 Gio réservés d'un coup. Un tampon ou une image hors de cette plage est ignoré et noté dans le journal. À confirmer : le moteur ne place rien ailleurs que le GPU ait à lire.
3. **Cache du processeur.** La mémoire du jeu est en cache pour le processeur, le GPU lit la mémoire vive. Avant chaque lecture par le GPU, la bibliothèque vide les pages concernées, une fois par page et par image (`cache_cpu` = 1). Si le jeu réécrit une page que le GPU a déjà lue dans la même image, l'écriture peut lui échapper. Un appel à `rendu_memoire_ecrite` après ces écritures suffit, si on les trouve.

## Tranché le 26/12

1. **Cœur.** Un champ `coeur` dans `RenduConfig`, à 1 par défaut, pour le fil de rendu. Le fil de fin des envois va sur le même cœur, avec une priorité plus haute : il dort presque tout le temps. Les fils de travail du jeu restent sur les cœurs 0 à 2, le son va sur le 3 quand il est ouvert.
2. **Adresses.** La mémoire flexible du jeu commence à `0x1200000000`, sur 320 Mio, et elle est partagée avec le GPU. La plage visible va donc jusqu'à `0x1214000000`. Une adresse ignorée reste notée dans le journal, une fois par plage.
3. **Cache.** Le suivi des pages vidées se remet à zéro à chaque envoi du jeu, pas à chaque image. Le coût se mesure sur la console, et un compteur le donne dans le journal. `rendu_memoire_ecrite` reste pour les services du système.

## À savoir

- Un bloc de 2 Mio est donné au GPU à son premier usage, par `nvMapCreate` et `nvAddressSpaceMapFixed`, et non par un `dkMemBlock`. Pas encore essayé sur une mémoire `AliasCodeData` : le banc d'essai emploie de la mémoire du tas.
- Un bloc que le GPU doit écrire est demandé à `placer`. Un bloc qu'il ne fait que lire et que rien n'a placé se lit comme des zéros.
- Les étiquettes de fin sont écrites par le processeur quand le GPU a terminé l'envoi, puis `interruption` est appelée.
- Les trois arbitrages du 26/12 sont en place : `coeur`, plage jusqu'à `0x1214000000`, pages vidées une fois par envoi du jeu. Le journal donne le coût et le volume vidé, champ `cache`.
- Après une panne du GPU, la bibliothèque recrée sa file et le jeu continue. L'envoi fautif est perdu, ses étiquettes sont écrites quand même.
