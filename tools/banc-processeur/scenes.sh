#!/bin/bash
# Relève les piles, les comptes et les captures dans les deux scènes. Usage : scenes.sh <etape1> <app> <sortie> <captures par scène> [uni|mil]
set -u
ici=$(cd "$(dirname "$0")" && pwd); e=$1 app=$2 s=$3 n=$4
mkdir -p "$s"
une() { # nom, niveau, numéro
  "$ici/jeu.sh" "$app" "$2" "$s/$1" 'grep -oE "Presenting frame [0-9]+" $out/jeu.log | tail -1
printf "ech $out/piles.bin 20 2000\ncompte $out/compte.txt 10\nprendre $out/captures.bin '"$3 $n"' 40\ncompte $out/compte2.txt 10\n" > $out/sonde.txt
for i in $(seq 1 120); do grep -q "fini : compte .*compte2" $out/jeu.log && break; kill -0 $pid 2>/dev/null || break; sleep 1; done
grep -E "sonde|FATAL" $out/jeu.log | cut -c1-170; grep -oE "Presenting frame [0-9]+" $out/jeu.log | tail -1'
}
case ${5:-tout} in uni|tout) une uni uni-start-1 0;; esac
case ${5:-tout} in mil|tout) SANS_CAMERA=1 une mil mil-city-back-to-city 1;; esac
