# tous les jeux de shaders des deux scènes : GLSL, DKSH, paquets
cd ~/Projects/perso/switch/ports/tlou/etape3
synchro() { mkdir -p $2; for f in $1/*.vert $1/*.frag $1/*.comp; do cmp -s $f $2/${f##*/} || cp $f $2/; done; }
for s in uni mil; do
  outil/convertir glsl $s/flux/frame_* glsl2-$s | grep "étage "; outil/convertir glsl $s/flux/frame_* glsl540-$s 0.75 | grep "étage "
  synchro glsl2-$s ldg-$s
  for d in emu2-$s:glsl2-$s emu540-$s:glsl540-$s; do
    t=${d%%:*}; rm -rf neuf; mkdir neuf; cp ${d##*:}/*.vert ${d##*:}/*.frag ${d##*:}/*.comp neuf/; [ $s = uni ] && for i in 0000 0001; do echo > neuf/$i.comp; done; echo > neuf/0002.comp
    python3 nanemu.py neuf; synchro neuf $t
  done
done; rm -rf neuf
docker run --rm --name uam2 --cpus 6 -v $PWD:/w tlou-uam-build sh /w/uam-jeux.sh
bash paquets.sh | grep -v "trop tôt"
