# jeux de shaders des deux scènes, pour la console puis pour l'émulateur
cd ~/Projects/perso/switch/ports/tlou/etape3
for s in "uni universite" "mil boston"; do set -- $s
outil/convertir shaders $1/flux/frame_* glsl2-$1 $1/$2-shaders.tlr 1:glsl2-$1 2:lot-$1:0 3:glsl540-$1:0.75:glsl2-$1 | grep "^jeu\|résultats"
outil/convertir shaders $1/flux/frame_* glsl2-$1 $1/shaders-emu.tlr 1:emu2-$1 2:lotemu-$1:0 3:emu540-$1:0.75:emu2-$1 | grep "^jeu"
done
