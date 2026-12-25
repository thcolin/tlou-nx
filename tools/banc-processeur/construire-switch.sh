#!/bin/bash
# Fait le NRO avec les variantes données, dans l'ordre où la console les mesurera.
# Usage : construire-switch.sh <etape1> <dossier de construction> <variante>...   (objets faits par variante.sh)
set -eu
ici=$(cd "$(dirname "$0")" && pwd)
e=$1 b=$2; shift 2
rm -rf "$b/var"; mkdir -p "$b/include" "$b/var"
rsync -a "$ici/switch/Makefile" "$ici/switch/main.c" "$ici/commun/rejoue.c" "$e/OlympusPort/switch/source/clocks_nx.c" "$b/"
rsync -a "$ici"/commun/*.h "$e"/OlympusPort-banc/switch/include/{x64ctx,x64simd,gow3_settings}.h "$b/include/"
sed -i.bak 's#"../include/gow3_settings.h"#"gow3_settings.h"#' "$b/clocks_nx.c"; rm "$b/clocks_nx.c.bak"
for n in "$@"; do cp "$e/var/$n.o" "$b/var/"; echo "V($n)"; done > "$b/variantes.h"
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
PATH=$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$PATH make -C "$b" -j6 tlou-banc.nro
ls -la "$b/tlou-banc.nro"
