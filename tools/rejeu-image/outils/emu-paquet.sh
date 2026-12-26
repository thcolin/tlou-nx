# emu-paquet.sh <scène> <nom> [dossier glsl] : même paquet pour Ryujinx, LDG/STG et min/max sûrs pour NaN
s=$1; d=glsl-$s-emu; g=${3:-glsl}
rm -rf $d glsl-uni-emu-src; mkdir -p $d; cp $g/*.vert $g/*.frag $g/*.comp $d/; cp essais/*.frag essais/*.vert $d/ 2>/dev/null
for i in ${SANS-0000.comp 0001.comp 0002.comp}; do echo > $d/$i; done
python3 nanemu.py $d
docker run --rm --cpus 6 -e GOW3_UAM_LDG=1 -v $PWD:/w tlou-uam-build sh /w/uam-tout.sh /w/$d
outil/convertir paquet $s/flux/frame_* $d $s/image-emu.tlr $2 | tail -8
cat $s/image-emu.tlr > emulateur/rac/sdcard/switch/tlou-rejeu/image.tlr; sync; sleep 2
