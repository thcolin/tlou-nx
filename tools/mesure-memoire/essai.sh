#!/bin/bash
# Un lancement du jeu, plusieurs niveaux enchaînés, sous le verrou partagé.
# Usage : essai.sh <dossier de l'app> <dossier ps4> <dossier de sortie> <valeurs à écrire, ou -> <niveau[:tours]>...
# Un tour dure environ 60 s. PS4_MEM_RECLAIM=1 rend à macOS les blocs de 2 Mio vides.
set -u
ici=$(cd "$(dirname "$0")" && pwd)
app=$1; ps4=$2; out=$3; poke=$4; shift 4
. "$ici/verrou.sh"; pid=
pad() { for c in "$@"; do echo "$c" >> "$out/pad.txt"; done; }
X="p 4000 100"; BAS="p 40 80"; GAUCHE="p 80 80"; CARRE="p 8000 100"
# Sous 40 images/s, un appui tombe entre deux images et le menu se perd : attendre avant d'y toucher.
# macOS ralentit le jeu quand une autre application joue ou diffuse en plein écran.
vitesse() {
  local dit=
  until [ "$(grep -oE 'perf: [0-9.]+ fps' "$out/jeu.log" | tail -2 | awk '$2 >= 40' | wc -l)" -eq 2 ]; do
    [ -n "$dit" ] || echo "jeu ralenti, attente ($1)"; dit=1; sleep 10; vivant "$1"
  done
}
fin() { [ -n "$pid" ] && kill "$pid" 2>/dev/null && wait "$pid" 2>/dev/null; rendre_verrou; }
trap fin EXIT
trap 'exit 1' INT TERM HUP
prendre_verrou "$ps4" "${ATTENTE_VERROU:-86400}" || exit 1
mkdir -p "$out"; rm -rf "$out/data" "$out/captures"; cp -R "$ps4/profil" "$out/data"
[ "$poke" = - ] || export PS4_POKE=$poke
vivant() { kill -0 "$pid" 2>/dev/null || { echo "ARRÊT du jeu : $1"; tail -5 "$out/jeu.log" | cut -c1-300; pid=; exit 1; }; }
# Le jeu reste parfois bloqué au démarrage, sans une image, quelles que soient les valeurs : on relance
for essai in 1 2 3 4; do
  "$ici/lancer.sh" "$app" "$ps4/jeu" "$out" & pid=$!
  sleep "${ATTENTE:-50}"; vivant titre
  grep -q 'Presenting frame' "$out/jeu.log" && break
  echo "bloqué au démarrage, essai $essai"
  kill "$pid"; wait "$pid" 2>/dev/null; pid=
done
[ -n "$pid" ] || exit 1
[ $# -gt 0 ] || { pad shot; sleep 3; grep TOTAL "$out/jeu.log" | tail -1; grep -c ASSERTION "$out/jeu.log"; }
for arg in "$@"; do
  niveau=${arg%%:*}; tours=1; [ "$niveau" = "$arg" ] || tours=${arg##*:}
  vitesse titre
  echo "$niveau" > "$out/niveau.txt"; sleep 1
  # Titre, The Last of Us, Chapitres, le chapitre, le sous-chapitre, difficulté, sans sauvegarde, oui
  # « nouvelle-partie » lance le prologue, qui commence par une cinématique. 
  # Chaque niveau crée une sauvegarde : au-delà de sept, les dix emplacements sont pleins et le menu change
  if [ "$niveau" = nouvelle-partie ]; then
    pad "$X" "w 3000" "$X" "w 2500" "$BAS" "w 700" "$X" "w 2500" "shot" "$X" "w 6000" "shot" "$CARRE" "w 3000" "shot" "$GAUCHE" "w 500" "$X"
  else
    pad "$X" "w 3000" "$X" "w 2500" "$BAS" "w 700" "$BAS" "w 700" "$X" "w 2000" "$X" "w 2000" \
        "$X" "w 2000" "$X" "w 6000" "$CARRE" "w 3000" "$GAUCHE" "w 500" "$X"
  fi
  for _ in 1 2 3 4 5 6 7; do sleep 10; vivant "$niveau, chargement"; done
  echo "== $niveau"; pad "shot"
  for ((t = 1; t <= tours; t++)); do
    # marche, caméra, tir (L2 + R2), coup (Carré), course (L1)
    pad "p 0 5000 128 0 128 128" "p 0 1500 128 128 255 128" "p 400 3000 128 0 128 128" "p 100 600" "p 300 1500" "$X" "p 100 300" \
        "$CARRE" "w 300" "$CARRE" "p 0 5000 0 0 128 128" "p 0 2000 128 0 0 128" "$X" "p 300 2000 128 128 140 128" \
        "p 400 5000 128 0 128 128" "p 0 1500 128 128 255 128" "p 0 4000 255 0 128 128" "$X" "p 100 500" "p 300 1500" "shot"
    # Croix relance la partie si le personnage est mort, et passe une cinématique avec Bas
    pad "w 3000" "$X" "w 1500"
    for _ in 1 2 3 4 5 6; do sleep 10; vivant "$niveau, tour $t"; done
    grep -E 'TOTAL|flexible|\[reclaim\]' "$out/jeu.log" | tail -3
    # Au titre, le tas de chargement tient 25 à 40 pages de 1 Mio ; dans un niveau, 150 et plus
    grep -oE 'loading=[0-9]+' "$out/jeu.log" | tail -1
    grep -c 'ASSERTION' "$out/jeu.log"
    grep -oE 'perf: [0-9.]+ fps' "$out/jeu.log" | tail -1
  done
  vitesse "$niveau, avant la pause"
  # Croix relance la partie si le personnage est mort. Menu pause, puis retour au titre
  pad "$X" "w 9000" "$X" "w 9000" "p 8 100" "w 2000"
  for _ in 1 2 3 4 5 6 7; do pad "$BAS" "w 400"; done
  pad "shot" "$X" "w 2000" "$GAUCHE" "w 500" "$X"
  sleep 55; vivant "$niveau, retour au titre"
done
