#!/bin/bash
# Relie l'app Mac avec des objets en plus et des fichiers code_NNN.s remplacés.
# Usage : construire-app.sh <copie de mac-111> <objet ou .c>...
set -eu
app=$1; shift
cd "$app"
objets=()
for f in "$@"; do
  case $f in
    *.c|*.s) o=sonde_$(basename "${f%.*}").o; clang -O2 -ffp-contract=off -fno-strict-aliasing -mcpu=apple-m1 ${CFLAGS_SONDE:-} -c "$f" -o "$o"; objets+=("$o");;
    *) objets+=("$f");;
  esac
done
[ -e build.ninja.origine ] || cp build.ninja build.ninja.origine
sed -E "s#^(build ps4_app: link_bin )#\\1${objets[*]} #; s# -Wl,-x##" build.ninja.origine > build.ninja
ninja ps4_app 2>&1 | tail -3
cp ps4_app eboot.app/Contents/MacOS/eboot
codesign --force --sign - eboot.app 2>&1 | tail -1
