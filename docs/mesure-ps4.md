# The Last of Us Remastered (PS4) : mesures sur Mac

Relevé du 2026-12-25. Jeu `CUSA00556` 1.11, recompilé pour macOS avec `Liawyer/TLOU-Remastered-Mac` `7ca6c3f` et le patch de `tools/mesure-memoire/`. Mac M5 Pro, rendu 1080p, 60 fps.

## Mémoire

Mémoire directe du jeu que le programme a touchée au moins une fois, sur 4588 Mio réservés. Un lancement neuf par niveau, relevé à 130 s.

| Niveau | Touché, en Mio |
|---|---|
| `hun-financial-plaza-fight-start` | 2308 |
| `mil-city-back-to-city` | 2285 |
| `uni-start-1` | 2261 |
| `tom-path-start` | 2257 |
| Huit autres niveaux | 2033 à 2218 |

- Cinq niveaux enchaînés dans un seul lancement, 18 minutes : 2419 Mio, plus 114 Mio de mémoire flexible. Total 2533 Mio, ou 2596 Mio alloués par blocs de 2 Mio.
- Pages qui contiennent autre chose que des zéros, même session : 1782 + 96 = 1878 Mio.
- Limite : quelques minutes de marche par niveau, peu de combats, partie jamais jouée en entier.

## Budget de la Switch

`OlympusPort` relève environ 2,9 Go pour le jeu et le rendu, dont 1,05 Go pour le rendu (`docs/switch/PROGRESSO_2026-10-20.md:4700`). Reste environ 1,85 Go, soit 1760 Mio. Il manque donc environ 800 Mio.

## Processeur

Relevé par échantillonnage, `sample` à 15 ms, boucles d'attente exclues, sans le moteur de rendu.

| Scène | Temps d'un cœur M5 Pro par image |
|---|---|
| Entrée de l'université | 9 ms |
| Boston, zone de quarantaine, avec passants | 26 ms |

- Rapport estimé entre un cœur M5 Pro et un Cortex-A57 à 1785 MHz : 10 à 15. Scores Geekbench 6 : environ [4250](https://www.cpu-monkey.com/en/cpu-apple_m5_pro_15_cpu_16_gpu) contre [306](https://browser.geekbench.com/android_devices/803). Rapport non mesuré sur la console.
- Sur Switch : 90 à 130 ms par image à l'université, 260 à 390 ms à Boston.
- Disponible à 30 fps : 100 ms sur trois cœurs, 133 ms sur quatre, rendu compris.

## Conclusion

Le seuil fixé dans `docs/faisabilite.md`, nettement sous 2,5 Go, n'est pas tenu. Dans une zone peuplée, le code du jeu seul demande 2 à 4 fois le temps disponible à 30 fps. Recommandation : ne pas lancer de portage.
