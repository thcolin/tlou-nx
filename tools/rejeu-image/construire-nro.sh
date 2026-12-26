#!/bin/bash
# Compile les deux NRO dans l'image devkitpro/devkita64. Usage : construire-nro.sh <copie d'OlympusPort> <dossier de construction>
set -eu
ici=$(cd "$(dirname "$0")" && pwd); ol=$(cd "$1" && pwd); mkdir -p "$2"; b=$(cd "$2" && pwd)
rsync -a "$ici/switch" "$ici/commun" "$b/"
for d in "" "DEBUG=1"; do
  docker run --rm --cpus 6 -v "$b:/b" -v "$ol:/olympus:ro" -w /b/switch devkitpro/devkita64 make OLYMPUS=/olympus $d
done
ls -la "$b"/switch/*.nro
