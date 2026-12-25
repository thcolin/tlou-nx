#!/bin/bash
# Construit banc-mac pour un fichier de captures, en ne traduisant que les fonctions nécessaires, puis le rejoue.
# Usage : banc.sh <etape1> <captures.bin> <resultats.csv>
set -eu
ici=$(cd "$(dirname "$0")" && pwd); e=$1 cap=$2 res=$3
[ -e "$cap.cibles" ] && cat "$cap.cibles" >> "$e/graines-banc.txt"
[ -e "$e/graines-banc.txt" ] || : > "$e/graines-banc.txt"
python3 -I - "$cap" "$e/graines-banc.txt" "$ici" <<'P'
import sys
sys.path.insert(0, sys.argv[3])
from captures import lire
s = {int(l, 16) for l in open(sys.argv[2]) if l.strip()} | {0x9a00} | {c['fonction'] for c in lire(sys.argv[1])}
open(sys.argv[2], 'w').write('\n'.join(hex(x) for x in sorted(s)) + '\n')
P
for tour in 1 2 3 4 5 6 7 8; do
  "$e/venv/bin/python" "$ici/traduire.py" "$e/OlympusPort-banc" "$e/mac-111/guest_image.bin" "$e/../ps4/jeu/eboot.bin" "$e/mac-111" "$e/graines-banc.txt" "$e/trad-banc" "$ici/natives.txt" | tail -1 | cut -c1-150
  rm -rf "$e/b-banc"
  "$ici/construire-mac.sh" "$e" "$e/trad-banc" "$e/b-banc" banc > "$e/b-banc.log" 2>&1 || { tail "$e/b-banc.log"; exit 1; }
  BANC_ESSAI=1 "$e/b-banc/banc-mac" "$cap" "$res" 2> /dev/null || true
  manque=$(sed -nE 's/.*,echec1_(0x[0-9a-f]+),.*/\1/p' "$res" | sort -u)
  [ -n "$manque" ] || break
  echo "tour $tour : $(echo "$manque" | wc -l) fonctions appelées indirectement à ajouter"
  echo "$manque" >> "$e/graines-banc.txt"
done
"$e/b-banc/banc-mac" "$cap" "$res"
