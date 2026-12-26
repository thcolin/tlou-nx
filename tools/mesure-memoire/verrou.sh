# Le verrou partagé ps4/verrou-jeu : un seul jeu à la fois sur ce Mac. À inclure par « . verrou.sh ».
# Son fichier `qui` dit quel script le tient et sous quel PID.
prendre_verrou() { # <dossier ps4> [secondes d'attente]
  local pid_tenu dit= n=0
  verrou_jeu=$(cd "$1" && pwd)/verrou-jeu # absolu : le script peut changer de dossier ensuite
  until mkdir "$verrou_jeu" 2>/dev/null; do
    if [ -z "$dit" ]; then
      pid_tenu=$(sed -n 's/.*PID \([0-9]*\).*/\1/p' "$verrou_jeu/qui" 2>/dev/null)
      echo "verrou pris : $(cat "$verrou_jeu/qui" 2>/dev/null || echo inconnu)" >&2
      [ -z "$pid_tenu" ] || kill -0 "$pid_tenu" 2>/dev/null || echo "le processus $pid_tenu n'existe plus : verrou abandonné, à retirer à la main" >&2
      dit=1
    fi
    n=$((n + 1)); [ "$n" -lt "${2:-3600}" ] || { echo "verrou toujours pris" >&2; return 1; }
    sleep 1
  done
  echo "$0, PID $$, $(date '+%d/%m %H:%M:%S')" > "$verrou_jeu/qui"
}
rendre_verrou() {
  grep -q "PID $$," "$verrou_jeu/qui" 2>/dev/null || return 0
  rm -f "$verrou_jeu/qui"; rmdir "$verrou_jeu"
}
