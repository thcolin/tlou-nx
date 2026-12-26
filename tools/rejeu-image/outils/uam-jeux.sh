for d in glsl2-uni glsl2-mil glsl540-uni glsl540-mil; do sh /w/uam-tout.sh /w/$d; echo "$d $(wc -l < /w/$d/uam.txt)"; done
export GOW3_UAM_LDG=1
for d in ldg-uni ldg-mil emu2-uni emu2-mil emu540-uni emu540-mil; do sh /w/uam-tout.sh /w/$d; echo "$d $(wc -l < /w/$d/uam.txt)"; done
echo TOUT
