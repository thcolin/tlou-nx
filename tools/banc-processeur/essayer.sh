#!/bin/bash
# Rejoue les captures avec les variantes données, dans un conteneur Linux ARM64 du Mac : même code que sur la Switch.
# Usage : essayer.sh <etape1> <captures.bin> <resultats.csv> [detail|essai] -- <nom>...
set -eu
ici=$(cd "$(dirname "$0")" && pwd)
e=$1 cap=$2 res=$3 mode=; shift 3
[ "$1" = -- ] || { mode=$1; shift; }; shift
b=$e/var/linux; mkdir -p "$b"
for n in "$@"; do echo "V($n)"; done > "$b/variantes.h"
objets=$(for n in "$@"; do printf '/e/var/%s.o ' "$n"; done)
docker run --rm --entrypoint sh -v "$e:/e" -v "$ici:/o:ro" "${IMAGE_GCC:-eon-nx-harness:latest}" -c "
set -e; cd /e/var/linux
gcc -O2 -w -fPIE -I. -I/o/commun -I/e/OlympusPort-banc/switch/include /o/linux/main.c /o/commun/rejoue.c $objets -pie -lm -lgcc -Wl,--allow-multiple-definition -o banc
./banc /e/${cap#"$e"/} /e/${res#"$e"/} $mode"
