#!/bin/bash
# Prépare le dossier de construction du NRO. Avec « make » en dernier argument, compile aussi.
# Usage : construire-switch.sh <etape1> <code traduit> <dossier de construction> [make]
set -eu
ici=$(cd "$(dirname "$0")" && pwd)
e=$1 trad=$2 b=$3
mkdir -p "$b/include" "$b/jeu"
rsync -a --delete "$trad/" "$b/jeu/"
rsync -a "$ici/switch/Makefile" "$ici/switch/main.c" "$ici/commun/rejoue.c" "$ici/commun/soutien.c" "$e/OlympusPort/switch/source/clocks_nx.c" "$b/"
rsync -a "$ici"/commun/*.h "$e"/OlympusPort/switch/include/{x64ctx,x64simd,gow3_settings}.h "$b/include/"
sed -i.bak 's#"../include/gow3_settings.h"#"gow3_settings.h"#' "$b/clocks_nx.c"; rm "$b/clocks_nx.c.bak"
[ "${4:-}" = make ] || { echo "prêt : DEVKITPRO=/opt/devkitpro make -C $b -j10"; exit 0; }
export DEVKITPRO=${DEVKITPRO:-/opt/devkitpro}
PATH=$DEVKITPRO/tools/bin:$DEVKITPRO/devkitA64/bin:$PATH make -C "$b" -j"$(getconf _NPROCESSORS_ONLN)" tlou-banc.nro
ls -la "$b/tlou-banc.nro"
