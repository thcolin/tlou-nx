#!/bin/bash
# Compile une version du code traduit en un seul objet, qui n'exporte que lancer_<nom> et bornes_<nom>.
# Le même objet sert dans le NRO et dans le conteneur Linux du Mac.
# « @ » dans une option devient le nom du fichier compilé.
# Usage : variante.sh <etape1> <code traduit élagué> <nom> <gcc|clang> [options en plus]
set -eu
ici=$(cd "$(dirname "$0")" && pwd)
e=$1 trad=$2 nom=$3 cc=$4; shift 4
sup="$*" b=$e/var/$nom
DK=${DEVKITPRO:-/opt/devkitpro}; P=$DK/devkitA64/bin/aarch64-none-elf-
mkdir -p "$b"
inc="-I$ici/commun -I$e/OlympusPort-banc/switch/include"
opt="-O2 -w -ffunction-sections -march=armv8-a+crc+crypto -mtune=cortex-a57 -fPIE -ffp-contract=off -fno-strict-aliasing -ffixed-x28 -DBANC_REGISTRE -include isnan.h"
if [ "$cc" = clang ]; then
  python3 "$ici/mac/vers-clang.py" "$trad" "$b/src"; src=$b/src
  cmd="clang --target=aarch64-none-elf -nostdinc -isystem $(clang -print-resource-dir)/include -isystem $DK/devkitA64/aarch64-none-elf/include $opt"
else src=$trad; cmd="${P}gcc -mtp=soft $opt"; fi
printf '#!/bin/sh\no=%s/$(basename "$1" .c).o\n[ "$o" -nt "$1" ] && [ "$o" -nt "%s/recette" ] || exec %s %s -I%s %s -c "$1" -o "$o"\n' "$b" "$b" "$cmd" "$inc" "$src" "${sup//@/\$(basename \"\$1\" .c)}" > "$b/cc.sh.neuf"
cmp -s "$b/cc.sh.neuf" "$b/cc.sh" || { mv "$b/cc.sh.neuf" "$b/cc.sh"; touch "$b/recette"; }
for h in "$ici"/commun/*.h "$e"/OlympusPort-banc/switch/include/x64{ctx,simd}.h; do [ "$h" -nt "$b/recette" ] && touch "$b/recette"; done
ls "$src"/*.c "$ici/commun/soutien.c" | xargs -P 6 -n 1 sh "$b/cc.sh"
case $sup in
  *-flto*) "${P}gcc" $opt $sup -r -flto=6 -flinker-output=nolto-rel "$b"/*.o -o "$b/tout.obj" ;;
  *) "${P}ld" -r "$b"/*.o -o "$b/tout.obj" ;;
esac
"${P}objcopy" --strip-debug -G lancer_x64recomp -G bornes_x64recomp "$b/tout.obj"
"${P}objcopy" --redefine-sym lancer_x64recomp="lancer_$nom" --redefine-sym bornes_x64recomp="bornes_$nom" "$b/tout.obj" "$e/var/$nom.o"
rm "$b/tout.obj"; ls -la "$e/var/$nom.o" | awk '{print $5, $NF}'
