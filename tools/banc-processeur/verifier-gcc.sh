#!/bin/bash
# Compile le code traduit avec gcc et les options de la Switch, dans un conteneur Linux ARM64, et rejoue les captures.
# Usage : verifier-gcc.sh <dossier préparé par construire-switch.sh> <captures.bin> <resultats.csv> [detail]
set -eu
ici=$(cd "$(dirname "$0")" && pwd)
b=$1 cap=$(cd "$(dirname "$2")" && pwd)/$(basename "$2") res=$(cd "$(dirname "$3")" && pwd)
docker run --rm --entrypoint sh -v "$b:/b" -v "$ici/linux:/l:ro" -v "$(dirname "$cap"):/c:ro" -v "$res:/r" "${IMAGE_GCC:-eon-nx-harness:latest}" -c '
set -e; mkdir -p /b/linux/jeu; cd /b
opt="-O2 -w -ffunction-sections -march=armv8-a+crc+crypto -mtune=cortex-a57 -fPIE -ffp-contract=off -fno-strict-aliasing -ffixed-x28 -DBANC_REGISTRE -Iinclude -Ijeu"
for f in jeu/*.c rejoue.c soutien.c; do o=linux/${f%.c}.o; [ $o -nt $f ] || echo "gcc $opt -c $f -o $o"; done | tr "\n" "\0" | xargs -0 -r -P 8 -n 1 sh -c "eval \"\$0\""
gcc $opt -c /l/main.c -o linux/main.o
gcc -pie linux/*.o linux/jeu/*.o -lm -o linux/banc
linux/banc /c/'"$(basename "$cap")"' /r/'"$(basename "$3")"' '"${4:-}"
