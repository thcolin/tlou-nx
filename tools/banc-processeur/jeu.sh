#!/bin/bash
# Lance le jeu dans un niveau, exécute une commande quand le niveau tourne, puis arrête le jeu.
# Usage : jeu.sh <dossier de l'app> <niveau> <dossier de sortie> <commande avec $pid et $out>
# Le verrou ps4/verrou-jeu garantit un seul jeu à la fois sur ce Mac.
set -u
ici=$(cd "$(dirname "$0")" && pwd)
ps4=${PS4_DIR:-$HOME/Projects/perso/switch/ports/tlou/ps4}
app=$1 niveau=$2 out=$3 commande=$4
pid=
fin() {
  if [ -n "$pid" ]; then
    kill "$pid" 2>/dev/null
    for _ in 1 2 3 4 5 6 7 8 9 10; do kill -0 "$pid" 2>/dev/null || break; sleep 0.5; done
    kill -9 "$pid" 2>/dev/null; wait "$pid" 2>/dev/null
  fi
  rmdir "$ps4/verrou-jeu"
}
for _ in $(seq 1 ${ATTENTE:-3600}); do mkdir "$ps4/verrou-jeu" 2>/dev/null && pris=1 && break; sleep 1; done
[ "${pris:-0}" = 1 ] || { echo "verrou toujours pris"; exit 1; }
trap fin EXIT; trap 'exit 130' INT TERM
pad() { for c in "$@"; do echo "$c" >> "$out/pad.txt"; done; }
images() { grep -oE 'Presenting frame [0-9]+' "$out/jeu.log" | tail -1 | grep -oE '[0-9]+$' || echo 0; }
X="p 4000 100"; BAS="p 40 80"; GAUCHE="p 80 80"; CARRE="p 8000 100"
# Il arrive que le jeu se bloque au démarrage, sans une image : on le relance.
for essai in 1 2 3; do
  [ -e "$out" ] && mv "$out" "$out.$(date +%H%M%S)"
  mkdir -p "$out"; cp -Rc "$ps4/profil" "$out/data"
  export BANC_SONDE=$out/sonde.txt
  "$ici/../mesure-memoire/lancer.sh" "$app" "$ps4/jeu" "$out" & pid=$!
  sleep 50
  [ "$(images)" -gt 1000 ] && break
  echo "essai $essai : pas d'image au démarrage"
  kill "$pid"; sleep 3; kill -9 "$pid" 2>/dev/null; wait "$pid" 2>/dev/null; pid=
done
[ -n "$pid" ] || exit 1
echo "$niveau" > "$out/niveau.txt"; sleep 1
pad "$X" "w 3000" "$X" "w 2500" "$BAS" "w 700" "$BAS" "w 700" "$X" "w 2000" "$X" "w 2000" \
    "$X" "w 2000" "$X" "w 6000" "shot" "$CARRE" "w 3000" "$GAUCHE" "w 500" "$X"
sleep 75
# SANS_CAMERA=1 garde la vue de départ
[ -n "${SANS_CAMERA:-}" ] || pad "p 0 4000 128 128 255 128" "p 0 4000 128 0 128 128" "p 0 3000 128 0 0 128"
pad "shot"
sleep 15
kill -0 "$pid" 2>/dev/null || { echo "le jeu s'est arrêté"; tail -20 "$out/jeu.log"; exit 1; }
echo "$niveau en cours, pid $pid, $(grep -oE 'perf: [0-9.]+ fps' "$out/jeu.log" | tail -1)"
export pid out; bash -c "$commande"
pad "shot"; sleep 2
grep -oE 'perf: [0-9.]+ fps' "$out/jeu.log" | tail -2
