#!/bin/bash
# Mesure un ou plusieurs niveaux, un lancement neuf chacun.
# Usage : mesurer.sh <dossier ps4> <niveau>...
# <dossier ps4> contient mac-111/ (l'app), jeu/ (base + mise à jour 1.11) et profil/ (une sauvegarde).
set -u
ici=$(cd "$(dirname "$0")" && pwd)
ps4=$1; shift
pad() { for c in "$@"; do echo "$c" >> "$out/pad.txt"; done; }
X="p 4000 100"; BAS="p 40 80"; GAUCHE="p 80 80"; CARRE="p 8000 100"
cpu() { ps -o cputime= -p "$pid" | awk -F'[:.]' '{print ($1*60+$2)*100+$3}'; }
flips() { grep -oE 'Presenting frame [0-9]+' "$out/jeu.log" | tail -1 | grep -oE '[0-9]+$'; }

for niveau in "$@"; do
  out=$ps4/niveaux/$niveau
  rm -rf "$out"; mkdir -p "$out"; cp -R "$ps4/profil" "$out/data"
  "$ici/lancer.sh" "$ps4/mac-111" "$ps4/jeu" "$out" & pid=$!
  sleep 32
  echo "$niveau" > "$out/niveau.txt"; sleep 1
  # Titre, The Last of Us, Chapitres, le chapitre, le sous-chapitre, difficulté, sans sauvegarde, oui
  pad "$X" "w 3000" "$X" "w 2500" "$BAS" "w 700" "$BAS" "w 700" "shot" "$X" "w 2000" "shot" "$X" "w 2000" \
      "$X" "w 2000" "shot" "$X" "w 6000" "shot" "$CARRE" "w 3000" "shot" "$GAUCHE" "w 500" "$X"
  sleep 75
  # Un tour de caméra et quelques pas, pour charger ce qui entoure le joueur
  pad "shot" "p 0 4000 128 128 255 128" "p 0 4000 128 0 128 128" "p 0 3000 128 0 0 128" "shot"
  sleep 20
  c0=$(cpu); t0=$(date +%s); sleep 10; c1=$(cpu); t1=$(date +%s)
  echo "== $niveau cpu=$(( (c1-c0)/(t1-t0) ))% $(grep -oE 'perf: [0-9.]+ fps' "$out/jeu.log" | tail -1)"
  grep mem-sample "$out/jeu.log" | tail -3
  kill "$pid" 2>/dev/null; wait "$pid" 2>/dev/null
done
