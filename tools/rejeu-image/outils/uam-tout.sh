#!/bin/sh
# dans le conteneur : compile tous les GLSL d'un dossier en DKSH, 6 à la fois
cd "$1"
ls | grep -E '\.(vert|frag|comp)$' | xargs -P 6 -I{} sh -c 'f={}; s=${f##*.}; [ -s "$f.dksh" ] && [ "$f.dksh" -nt "$f" ] && exit 0; timeout 600 /w/olympus/out/uam_host/uam -s $s -o "$f.dksh" "$f" > "$f.err" 2>&1 || echo "$f : $(grep -v "^Shader failed" "$f.err" | head -1)"' | sort > uam.txt
