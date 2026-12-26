#!/bin/bash
# Construit tlou-suite.nro. Usage : construire.sh <olympus> <mac-src> <rendu-lib> <sortie>
set -e
T=$(cd "$(dirname "$0")/../../.." && pwd); mkdir -p "$4"
for d in ${CIBLES:-0 1}; do
docker run --rm --cpus 4 -v "$T:/r:ro" -v "$1:/olympus:ro" -v "$2/3rdparty/gcn-recompiler:/gcn:ro" -v "$2/3rdparty/spirv-cross:/spirv-cross:ro" -v "$3:/t:ro" -v "$4:/b" -w /b devkitpro/devkita64 make -j4 -f /r/portage/rendu/switch/Makefile $([ $d = 1 ] && echo DEBUG=1 ${MESURE:+MESURE=1})
done
