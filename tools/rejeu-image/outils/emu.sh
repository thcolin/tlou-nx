# emu.sh <scène> <nom> <secondes>
cd ~/Projects/perso/switch/ports/tlou/etape3
bash emu-paquet.sh $1 $2 $4 > t/emu.txt 2>&1
: > emulateur/rac/sdcard/switch/tlou-rejeu/journal.txt
rm -f emulateur/rac/sdcard/switch/tlou-rejeu/etapes/*
emulateur/lancer-emu.sh ../nro/switch/rejeu-debug.nro $3 &
while sleep 3; do
  [ "$(ls emulateur/rac/sdcard/switch/tlou-rejeu/etapes | grep -c raw)" -ge 44 ] && grep -q FINI emulateur/rac/sdcard/switch/tlou-rejeu/journal.txt && sleep 3 && break
  docker ps --format '{{.Names}}' | grep -q tlou-emu-run || { sleep 5; docker ps --format '{{.Names}}' | grep -q tlou-emu-run || break; }
  grep -q "sortie" emulateur/rac/sdcard/switch/tlou-rejeu/journal.txt && echo SORTIE && break
done
docker kill tlou-emu-run; echo fini
