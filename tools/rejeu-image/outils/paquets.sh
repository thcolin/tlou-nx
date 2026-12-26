# jeux de shaders des deux scènes, pour la console puis pour l'émulateur
cd ~/Projects/perso/switch/ports/tlou/etape3
for s in "uni universite" "mil boston"; do set -- $s
outil/convertir shaders $1/flux/frame_* glsl2-$1 $1/$2-shaders.tlr 1:glsl2-$1 2:ldg-$1 3:glsl540-$1:0.75:glsl2-$1 | tail -${1:+60} | grep "jeu \|trop tôt\|résultats\|tables fausses"
outil/convertir shaders $1/flux/frame_* glsl2-$1 $1/shaders-emu.tlr 1:emu2-$1 3:emu540-$1:0.75:emu2-$1 | grep "sans code"
done
