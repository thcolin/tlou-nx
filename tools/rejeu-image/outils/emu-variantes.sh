# emu3.sh <masque hexadécimal> <secondes> : NRO des variantes dans l'émulateur, sur les deux scènes
# un dossier neuf à chaque fois : Docker garde sinon l'ancienne liste de fichiers
cd ~/Projects/perso/switch/ports/tlou/etape3; E=$PWD/emulateur
rm -rf $E/envoi-*; D=$E/envoi-$(date +%s); mkdir -p $D; ln -sfn $D $E/sd; echo $1 > $D/emulateur.txt; : > $D/bruts.txt
cp -c ${PAQUET:-uni/image-emu.tlr} $D/universite.tlr; cp -c ${SHADERS:-uni/shaders-emu.tlr} $D/universite-shaders.tlr
[ -n "$UNI" ] || { cp -c mil/image-emu.tlr $D/image.tlr; cp -c mil/shaders-emu.tlr $D/boston-shaders.tlr; }
[ -z "$MIL" ] || rm -f $D/universite.tlr
cp nro/switch/${NRO:-rejeu-debug}.nro $D/essai.nro
docker rm -f tlou-emu-run >/dev/null 2>&1
docker run --rm --name tlou-emu-run --user 501:20 --network none --memory 6g --cpus 6 --ulimit stack=268435456 -v "$E/telecharge/publish:/emu:ro" -v "$E/rac:/rac" -v "$D:/rac/sdcard/switch/tlou-rejeu" tlou-emu sh -c "
export XDG_RUNTIME_DIR=/tmp HOME=/tmp/m; mkdir -p /tmp/m; export VK_ICD_FILENAMES=\$(ls /usr/share/vulkan/icd.d/lvp*.json) SDL_AUDIODRIVER=dummy DOTNET_EnableDiagnostics=0
Xvfb :9 -ac -screen 0 1280x720x24 >/dev/null 2>&1 & export DISPLAY=:9; sleep 1
timeout $2 /emu/Ryujinx --no-gui --root-data-dir /rac --graphics-backend Vulkan --vsync-mode Unbounded --memory-manager-mode SoftwarePageTable /rac/sdcard/switch/tlou-rejeu/essai.nro" > $E/sortie.txt 2>&1 &
sleep 8
while sleep 2; do grep -q "sortie\|PLANTAGE" $D/journal.txt 2>/dev/null && break; docker ps --format '{{.Names}}' | grep -q tlou-emu-run || break; done
docker kill tlou-emu-run; echo fini
