#!/bin/bash
# Enchaîne des niveaux dans un seul lancement : la mémoire touchée ne redescend jamais,
# le dernier relevé donne donc le besoin d'une longue session.
# Usage : enchainer.sh <dossier ps4> <dossier de sortie> <niveau>...
set -u
ici=$(cd "$(dirname "$0")" && pwd)
ps4=$1; out=$2; shift 2
pad() { for c in "$@"; do echo "$c" >> "$out/pad.txt"; done; }
X="p 4000 100"; BAS="p 40 80"; GAUCHE="p 80 80"; CARRE="p 8000 100"
rm -rf "$out/data" "$out/captures"; mkdir -p "$out"; cp -R "$ps4/profil" "$out/data"
"$ici/lancer.sh" "$out/mac-111" "$ps4/jeu" "$out" & pid=$!
trap 'kill $pid 2>/dev/null' EXIT
sleep 50
for niveau in "$@"; do
  echo "$niveau" > "$out/niveau.txt"; sleep 1
  pad "$X" "w 3000" "$X" "w 2500" "$BAS" "w 700" "$BAS" "w 700" "$X" "w 2000" "$X" "w 2000" \
      "$X" "w 2000" "$X" "w 6000" "$CARRE" "w 3000" "$GAUCHE" "w 500" "$X"
  sleep 75
  pad "shot"
  for i in 1 2 3 4; do
    pad "p 0 5000 128 0 128 128" "p 0 1500 128 128 255 128" "p 0 5000 128 0 128 128" "p 0 2000 128 0 0 128" \
        "p 0 5000 128 0 128 128" "p 0 1500 128 128 255 128"
  done
  sleep 85
  pad "shot"; sleep 8
  kill -0 "$pid" 2>/dev/null || { echo "le jeu s'est arrêté dans $niveau"; exit 1; }
  echo "== $niveau"; grep mem-sample "$out/jeu.log" | tail -4
  # Croix relance la partie si le personnage est mort pendant la marche
  pad "$X" "w 9000" "p 8 100" "w 2000"
  for i in 1 2 3 4 5 6 7; do pad "$BAS" "w 400"; done
  pad "shot" "$X" "w 2000" "$GAUCHE" "w 500" "$X"
  sleep 50
done
