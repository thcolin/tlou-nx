#!/bin/bash
# PGO sans la console : le code compté tourne dans le conteneur Linux du Mac, sur les captures de numéro pair.
# Usage : pgo.sh <etape1> <captures.bin> <code traduit élagué> <nom> [options en plus]   -> variante <nom>
set -eu
ici=$(cd "$(dirname "$0")" && pwd)
e=$1 cap=$2 trad=$3 nom=$4; shift 4
"$ici/variante.sh" "$e" "$trad" "${nom}_gen" gcc -fprofile-generate -fprofile-info-section=gcov_infos -fprofile-update=single -fno-profile-values "$@"
p=$e/var/$nom.profil; rm -rf "$p"; mkdir -p "$p" "$e/var/linux"
A=${DEVKITPRO:-/opt/devkitpro}/devkitA64/bin/aarch64-none-elf-
L=$(${A}gcc -print-file-name=libgcov.a)
(cd "$e/var/linux" && "${A}ar" x "$L" _gcov_info_to_gcda.o)
echo "V(${nom}_gen)" > "$e/var/linux/variantes.h"
docker run --rm --entrypoint sh -v "$e:/e" -v "$ici:/o:ro" "${IMAGE_GCC:-eon-nx-harness:latest}" -c "
set -e; cd /e/var/linux
gcc -O2 -w -fPIE -DBANC_PROFIL -I. -I/o/commun -I/e/OlympusPort-banc/switch/include /o/linux/main.c /o/linux/profil.c /o/commun/rejoue.c _gcov_info_to_gcda.o /e/var/${nom}_gen.o -pie -lm -o profil
./profil /e/${cap#"$e"/} /e/var/$nom.profil"
ls "$p" | wc -l
"$ici/variante.sh" "$e" "$trad" "$nom" gcc "-fprofile-use=$p/@.gcda" -fprofile-partial-training -fprofile-correction -fno-profile-values "$@"
