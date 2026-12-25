#!/bin/bash
# Compile le code traduit pour le Mac.
# Usage : construire-mac.sh <etape1> <code traduit> <dossier de construction> capture|banc
#   capture : capture.o, à lier dans l'app (tout le jeu) ; banc : banc-mac, qui rejoue les captures
set -eu
ici=$(cd "$(dirname "$0")" && pwd)
e=$1 trad=$2 b=$3 quoi=$4 app=$1/mac-111
mkdir -p "$b/clang" "$b/$quoi"
python3 "$ici/mac/vers-clang.py" "$trad" "$b/clang"
inc="-I$e/OlympusPort/switch/include -I$ici/commun -I$b/clang"
opt="-O2 -w -mcpu=apple-m1 -ffp-contract=off -fno-strict-aliasing -ffunction-sections"
sup=; [ "$quoi" = banc ] || sup="-O1 -DBANC_CAPTURE"
# Les objets gardent leur date : seul ce qui a changé est recompilé.
faire() { [ "$2" -nt "$1" ] && [ "$2" -nt "$ici/commun/simd_ajouts.h" ] || echo "clang $opt $inc ${3:-} -c $1 -o $2"; }
{
  for f in "$b"/clang/*.c; do faire "$f" "$b/$quoi/$(basename "$f" .c).o" "$sup"; done
  faire "$ici/commun/soutien.c" "$b/$quoi/soutien.o" "${sup:+-DBANC_CAPTURE}"
  if [ "$quoi" = banc ]; then faire "$ici/commun/rejoue.c" "$b/banc/rejoue.o"; else faire "$ici/mac/sonde.c" "$b/capture/sonde.o" "-DBANC_CAPTURE"; fi
} | tr "\n" "\0" | xargs -0 -P "${COEURS:-8}" -n 1 sh -c 'eval "$0"'
for o in "$b/$quoi"/game_*.o; do [ -e "$b/clang/$(basename "$o" .o).c" ] || rm "$o"; done
if [ "$quoi" = capture ]; then ld -r "$b"/capture/*.o -o "$b/capture.o"; ls -la "$b/capture.o"; exit; fi
printf '#include "x64ctx.h"\n#include <stddef.h>\nint main(){printf("-DCTX_VEC=%%d -DCTX_FS=%%d",(int)offsetof(X64Ctx,vec),(int)offsetof(X64Ctx,fs_base));}' > "$b/decal.c"
clang $inc -w "$b/decal.c" -o "$b/decal"
decal=$("$b/decal")
clang $opt $inc $decal -c "$ici/mac/banc_mac.c" -o "$b/banc/banc_mac.o"
clang $decal -c "$ici/mac/entrer.s" -o "$b/banc/entrer.o"
cd "$app"
clang -O2 -Iruntime/core -Iruntime/kernel -Iruntime/kernel/threading -Iruntime/kernel/sync -c "$ici/mac/ctx_ps4.c" -o "$b/banc/ctx_ps4.o"
objets=$(sed -nE 's/^build ps4_app: link_bin main.o ([^|]*)\|.*/\1/p' build.ninja)
mkdir -p "$b/verrous"
for n in $(python3 "$ici/mac/verrous.py" "$app" "$b/verrous"); do
  clang -c "$b/verrous/$n.s" -o "$b/verrous/$n.o"
  objets=${objets/$n.o/$b/verrous/$n.o}
done
options=$(sed -nE 's/^ldflags = //p' build.ninja)
clang "$b"/banc/*.o $objets $options -o "$b/banc-mac"
ls -la "$b/banc-mac"
