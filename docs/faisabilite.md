# The Last of Us (PS3) sur Switch : étude de faisabilité

Relevé du 2026-12-25. Bases dans `~/Projects/perso/switch/ports/tlou/` : `refs/` (PS3) et `refs-ps4/` (PS4). Aucune mesure faite sur The Last of Us lui-même : les chiffres viennent des dépôts cités.

## Ce que donne ps3recomp sur la Switch

| Jeu PS3 | Résultat sur la console | Source |
|---|---|---|
| God of War III | environ 0,93 s par image en jeu, sans overclock, ombres coupées | `refs/gow3-nx/PORT_STATUS.md`, 2026-12-02 et 2026-11-28 |
| Drakengard 3 | 10 à 15 fps en jeu à 1020 MHz ; 2,1 cœurs sur 3 et jusqu'à 33 ms de GPU en 640x360 | `refs/dod3-recomp/docs/CONSOLES.md` |
| Demon's Souls | vise 30 fps, ralentit dans les scènes lourdes ; essais notés à 18 et 24 fps | `refs/dsouls-nx/README.md`, `des-nx/patches/ps3recomp-switch.patch:1881` |

- Pour 30 fps, God of War III doit gagner un facteur 28. L'overclock de 1020 à 1785 MHz donne au plus 1,75.
- `gow3-nx` est à environ 25 % d'avancement : ce chiffre baissera. Son auteur estimait à environ 10 % ses chances d'atteindre 30 fps sans overclock (`PORT_STATUS.md`, 2026-11-13).

## Les SPU

- `ps3recomp` traduit les SPU en C avec du NEON. Les registres restent en mémoire et un seul verrou couvre toutes les opérations atomiques (`runtime/spu/spu_context.h:184`, `spu_channels.c:549`).
- Les deux ports exécutent les SPU sur les trois cœurs de l'application, avec le PPU et le RSX.
- `cellSpursJq` marque un job terminé sans l'exécuter (`libs/spurs/cellSpursJq.c:131`).
- Aucun dépôt étudié ne fait tourner un jeu Naughty Dog. Le format de ses jobs SPU reste inconnu sans l'exécutable déchiffré.
- La plupart des systèmes du moteur PS3 de Naughty Dog tournent sur SPU ([Gyrling, GDC 2015](https://media.gdcvault.com/gdc2015/presentations/Gyrling_Christian_Parallelizing_The_Naughty.pdf)). Coût total par image non publié.

## La mémoire

La version PS3 tient : 512 Mo d'origine, et 1,5 Go utilisés par `dsouls-nx` (`posix_switch.c:167`). La mémoire ne bloque pas cette voie, le CPU la bloque.

## Le repli PS4 Remastered

- **Favorable** : God of War III Remastered tient 30 fps presque partout avec un overclock, CPU à 1785 MHz (`refs-ps4/OlympusPort/README.md`). Traducteur et rendu deko3d en partie réutilisables, licence GPL.
- **Bloquant** : The Last of Us Remastered réserve 2588 + 2000 + 320 = 4908 Mio au démarrage ([issue 253](https://github.com/ravencaio/tlou-remastered-pc/issues/253)). L'application Switch a 3189 Mo (`OlympusPort/docs/switch/PROGRESSO_2026-10-20.md:234`).
- **Inconnu** : la part de ces 4908 Mio que le jeu écrit vraiment. C'est la mesure qui tranche.
- Dump à utiliser : `CUSA00556`, mise à jour 1.11, français de France.

## Conclusion

Arrêter la voie PS3 : même avec un gros travail sur les SPU, un jeu fluide n'est pas crédible sur trois Cortex-A57. Avant de basculer sur PS4, mesurer sur le Mac la mémoire écrite par le jeu, avec `PS4Recomp`. Nettement sous 2,5 Go, un prototype se défend. Au-dessus, arrêter.

## Décision du 2026-12-25

Voie PS3 arrêtée. La mesure se fait sur le dump `CUSA00552` 1.11, celui des dépôts cités. Outil : `tools/mesure-memoire/`, un patch sur `Liawyer/TLOU-Remastered-Mac` `7ca6c3f`, relevé avec `PS4_MEM_SAMPLE=<secondes>`.
