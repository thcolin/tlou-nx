#!/bin/bash
# lancer-emu.sh <nro> <secondes> : le NRO dans Ryujinx sans écran, réseau coupé, 5 Go au plus
cd ~/Projects/perso/switch/ports/tlou/etape3/emulateur
mkdir -p rac/sdcard/switch/tlou-rejeu
cp "$1" rac/essai.nro
docker rm -f tlou-emu-run >/dev/null 2>&1
docker run --rm --name tlou-emu-run --user 501:20 --network none --memory 6g --cpus 6 -v "$PWD/telecharge/publish:/emu:ro" -v "$PWD/rac:/rac" tlou-emu sh -c "
export XDG_RUNTIME_DIR=/tmp HOME=/tmp/m; mkdir -p /tmp/m; export VK_ICD_FILENAMES=\$(ls /usr/share/vulkan/icd.d/lvp*.json) SDL_AUDIODRIVER=dummy DOTNET_EnableDiagnostics=0
Xvfb :9 -ac -screen 0 1280x720x24 >/dev/null 2>&1 & export DISPLAY=:9; sleep 1
until [ -s /rac/sdcard/switch/tlou-rejeu/image.tlr ]; do sleep 1; ls /rac/sdcard/switch/tlou-rejeu >/dev/null; done
timeout $2 /emu/Ryujinx --no-gui --root-data-dir /rac --graphics-backend Vulkan --vsync-mode Unbounded --memory-manager-mode SoftwarePageTable ${EMU_OPTIONS:-} /rac/essai.nro" > sortie.txt 2>&1
