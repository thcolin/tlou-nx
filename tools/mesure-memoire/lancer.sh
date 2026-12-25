#!/bin/bash
# Lance l'app Mac sans prendre le focus ni jouer de son, avec le relevé mémoire.
# Usage : lancer.sh <dossier de l'app> <dossier du jeu> <dossier de sortie>
# Piloter : écrire dans <sortie>/pad.txt (« p <masque> <ms> », « w <ms> », « shot », « close »).
# Choisir le niveau : écrire son nom dans <sortie>/niveau.txt.
set -eu
app=$1 jeu=$2 out=$3
mkdir -p "$out/captures"
: > "$out/pad.txt"
: > "$out/niveau.txt"
export PS4_APP_DIR=$jeu PS4RECOMP_DATA_DIR=$out/data PS4_LANG=fr PS4_NO_DIALOGS=1
export PS4_SAVEDATA_DIALOG=auto PS4_BACKGROUND_WINDOW=1 PS4_AUDIO_NULL=1 PS4_NEO_MODE=0
export PS4_SCREENSHOT_DIR=$out/captures PS4_SCREENSHOT_EVERY=100000000
export PS4_PAD_CTL=$out/pad.txt PS4_MEM_SAMPLE=10 PS4_START_TASK=$out/niveau.txt
exec "$app/eboot.app/Contents/MacOS/eboot" > "$out/jeu.log" 2>&1
