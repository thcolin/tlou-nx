# Licences du portage

Ensemble distribuable sous GPL-2.0. Aucun code ni donnée du jeu n'est dans ce dépôt.

| Source | Commit | Licence | Usage |
|---|---|---|---|
| [PS4Recomp](https://github.com/wie-project/PS4Recomp), pris dans [TLOU-Remastered-Mac](https://github.com/Liawyer/TLOU-Remastered-Mac) | `7ca6c3f8f9b3`, sur PS4Recomp `d0f891f49a6e` | GPL-2.0 (fichier `LICENSE` du dépôt), GPL-2.0-or-later pour les fichiers qui le disent en tête | Moteur d'exécution, compilé depuis la copie locale. `runtime.patch` contient nos changements |
| shadPS4 | | GPL-2.0-or-later | Repris par PS4Recomp, crédité dans ses fichiers |
| [OlympusPort](https://github.com/KaueSantosOFC/OlympusPort) | `7060a4e9bc33` | GPL-2.0-or-later | Traducteur `x64recomp`, `x64simd.h`, `clocks_nx.c` ; `switch/entree.s` et le principe de `switch/memoire.c` viennent de `lazy_mem_entry.s` et `lazy_mem.c` |
| libatrac9, © 2018 Alex Barney | copie de TLOU-Remastered-Mac | MIT | Décodage du son |
| minimp3 | copie de TLOU-Remastered-Mac | CC0-1.0 | Décodage du son |
| libnx, newlib | version installée | ISC, BSD | Bibliothèques de devkitPro |

Fichiers de PS4Recomp compilés sans en-tête de licence, couverts par le seul fichier `LICENSE` :

- `core/ps4_sfo.c`
- `core/recomp_runtime.c`
- `core/recomp_x87.c`
- `kernel/memory/ps4_direct_mem.c`
- `kernel/sync/ps4_sync.c`
- `kernel/sync/ps4_sync_objects.c`
- `kernel/syscalls/ps4_syscalls.c`
- `kernel/syscalls/ps4_sysctl.c`
- `kernel/vfs/ps4_datx.c`
- `kernel/vfs/ps4_pak.c`
- `kernel/vfs/ps4_vfs.c`
- `modules/libSceFiber/ps4_fiber.c`
- `modules/libSceMouse/ps4_mouse.c`
- `modules/libSceNoopStubs/ps4_noop_stubs.c`
- `modules/libSceNp/ps4_np.c`
- `modules/libSceNp/ps4_np_extras.c`
- `modules/libSceNpSns/ps4_np_sns.c`
- `modules/libSceNpTrophy/ps4_trophy.c`
- `modules/libScePosix/ps4_posix.c`
- `modules/libSceRemoteplay/ps4_remoteplay.c`
- `modules/libSceRtc/ps4_rtc.c`
- `modules/libSceSaveData/ps4_savedata.c`
- `modules/libSceSystemService/ps4_system_service.c`
- `modules/libSceVideoOut/ps4_present_queue.c`
- `modules/libSceVideoOut/ps4_present_stats.c`
- `modules/libSceVideoOut/ps4_videoout.c`
- `modules/libkernel/ps4_kernel_modules.c`
- `modules/libkernel/ps4_kernel_sys.c`
- `modules/libkernel/ps4_sysmodule.c`

## Rendu : `tools/portage/rendu/` et `tools/rejeu-image/`

Le code est écrit pour ce projet, sauf ce que dit ce tableau. Les bibliothèques sont compilées depuis des copies locales, hors de ce dépôt.

| Source, dépôt et commit | Licence | Usage |
|---|---|---|
| gcn-recompiler, `3rdparty/gcn-recompiler` de [TLOU-Remastered-Mac](https://github.com/Liawyer/TLOU-Remastered-Mac) `7ca6c3f`, lui-même tiré de shadPS4 | GPL-2.0-or-later | Traduction des shaders, liée au rendu. `rejeu-image/commun/srt.h` en reprend l'interpréteur de tables. `gcn-recompiler-maxwell.patch` contient nos changements |
| PS4Recomp, `runtime/modules/libSceGnmDriver` du même dépôt et du même commit | GPL-2.0-or-later | Décodage des descripteurs, des registres et du pavage : `rendu/switch/gnm.sh` l'extrait à la compilation. `capture-mac.patch` contient nos changements |
| [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross), `3rdparty/spirv-cross` du même dépôt et du même commit | Apache-2.0 | SPIR-V vers GLSL, lié au rendu |
| [UAM](https://github.com/devkitPro/uam), `third_party/uam` d'[OlympusPort](https://github.com/KaueSantosOFC/OlympusPort) `7060a4e9bc33`, avec une partie de Mesa | zlib (fincs), MIT pour `mesa-imported/` (Mesa) | Compilation des shaders, sur le Mac et sur la Switch. `olympus-uam.patch` contient nos changements |
| deko3d, `third_party/deko3d` du même dépôt et du même commit | zlib | Pilote graphique ; `rendu/espace.cpp` emploie ses en-têtes internes |
| `switch/source/clocks_nx.c` du même dépôt et du même commit | GPL-2.0-or-later | Horloges, dans les deux bancs d'essai |
| [FSR 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR), AMD | MIT | `shaders/agrandir.frag` suit son principe et sa formule de noyau, le code est réécrit |
| Boost, fmt, magic_enum, sirit, SPIRV-Headers, dans gcn-recompiler | BSL-1.0, MIT, MIT, BSD-3-Clause, MIT | Dépendances de gcn-recompiler |
