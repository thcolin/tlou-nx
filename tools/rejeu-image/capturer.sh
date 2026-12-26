#!/bin/bash
# Capture une image complète du jeu sur le Mac, sous le verrou partagé.
# PS4_TLOU_FLUX=10 : dix images de suite, avec les appels du jeu, pour tools/portage/rendu ; PENDANT : manette pendant la capture.
# TITRE=1 : à l'écran titre, sans charger de niveau.
# Usage : capturer.sh <dossier de l'app modifiée par capture-mac.patch> <dossier ps4> <sortie> <valeurs à écrire> <niveau>
set -u
ici=$(cd "$(dirname "$0")" && pwd)
app=$1; ps4=$2; out=$3; export PS4_POKE=$4; niveau=$5
verrou=$ps4/verrou-jeu; pid=
pad() { for c in "$@"; do echo "$c" >> "$out/pad.txt"; done; }
X="p 4000 100"; BAS="p 40 80"; GAUCHE="p 80 80"; CARRE="p 8000 100"
pris=
fin() { [ -n "$pid" ] && kill "$pid" 2>/dev/null && wait "$pid" 2>/dev/null; [ -n "$pris" ] && rm -f "$verrou/qui" && rmdir "$verrou"; }
trap fin EXIT; trap 'exit 1' INT TERM HUP
for _ in $(seq 720); do mkdir "$verrou" 2>/dev/null && pris=1 && break; [ "$_" = 720 ] && exit 1; sleep 5; done
echo "${AGENT:-rendu} $$" > "$verrou/qui"
mkdir -p "$out"; rm -rf "$out/data" "$out/captures" "$out/flux"; cp -R "$ps4/profil" "$out/data"
export PS4_GNM_SYNC_ENCODE=1 PS4_TLOU_FLUX=${PS4_TLOU_FLUX:-1} PS4_GNM_CAPTURE_DIR=$out/flux PS4_GNM_CAPTURE_THUMB=640
vivant() { kill -0 "$pid" 2>/dev/null || { echo "ARRÊT du jeu : $1"; tail -5 "$out/jeu.log" | cut -c1-300; pid=; exit 1; }; }
for essai in 1 2 3 4; do
  "$ici/../mesure-memoire/lancer.sh" "$app" "$ps4/jeu" "$out" & pid=$!
  sleep 55; vivant titre
  grep -q 'present #' "$out/jeu.log" && break
  echo "bloqué au démarrage, essai $essai"; kill "$pid"; wait "$pid" 2>/dev/null; pid=
done
[ -n "$pid" ] || exit 1
# sous 40 images/s le menu perd des appuis
for _ in $(seq 60); do [ "$(grep -oE 'perf: [0-9.]+ fps' "$out/jeu.log" | tail -2 | awk '$2 >= 40' | wc -l)" -eq 2 ] && break; sleep 10; vivant titre; done
if [ -z "${TITRE:-}" ]; then
echo "$niveau" > "$out/niveau.txt"; sleep 1
pad shot "$X" "w 3000" "$X" "w 2500" "$BAS" "w 700" "$BAS" "w 700" "$X" "w 2000" "$X" "w 2000" \
    "$X" "w 2000" "$X" "w 6000" "$CARRE" "w 3000" "$GAUCHE" "w 500" "$X"
for _ in $(seq 10); do sleep 10; vivant chargement; done
fi
[ -z "${MARCHE:-}" ] || { pad "$MARCHE"; sleep 8; }
grep -oE 'perf: [0-9.]+ fps' "$out/jeu.log" | tail -1
pad shot "w 1500" flux ${PENDANT:+"$PENDANT"}
for _ in $(seq 120); do sleep 5; vivant capture; [ "$(grep -c 'passes written' "$out/jeu.log")" -ge "$PS4_TLOU_FLUX" ] && break; done
grep 'gnm-capture' "$out/jeu.log" | tail -5 | cut -c1-300
pad shot; sleep 4
du -sh "$out/flux"
