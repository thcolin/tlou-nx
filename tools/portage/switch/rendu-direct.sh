#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Lie le moteur à la bibliothèque de rendu : tlou-rendu.nro, dans l'image devkitpro/devkita64.
# Usage : rendu-direct.sh <etape4> <olympus> <TLOU-Remastered-Mac> <rendu-lib>   (après ninja, qui compile le moteur)
set -eu
ici=$(cd "$(dirname "$0")" && pwd); e=$1; o=$e/rendu-direct; mkdir -p "$o"
CIBLES=${DEBUG:-0} "$ici/../rendu/switch/construire.sh" "$2" "$3" "$4" "$o"
(cd "$e/switch"
 cc=$(sed -n 's/^cc = //p' build.ninja); arch=$(sed -n 's/^arch = //p' build.ninja); c=$(sed -n 's/^cmoteur = //p' build.ninja)
 $cc $arch $c -DRENDU_DIRECT -c "$ici/principal.c" -o "$o/principal.o"
 grep '^build tlou.elf' build.ninja | sed 's/.*: lier //' | tr ' ' '\n' | grep -vE 'moteur/(principal|rendu_vide|clocks_nx)\.o' | sed 's#^#/e/switch/#' > "$o/objets.rsp")
d=obj; l=; [ "${DEBUG:-0}" = 1 ] && d=obj-debug l=d
docker run --rm -v "$e:/e" -v "$4:/t:ro" -v "$ici/../rendu/switch:/s:ro" -w /e/rendu-direct devkitpro/devkita64 sh -c "
export PATH=\$DEVKITPRO/tools/bin:\$DEVKITPRO/devkitA64/bin:\$PATH
aarch64-none-elf-objcopy --weaken-symbol sceKernelIsNeoMode $d/espace.o
aarch64-none-elf-g++ -specs=\$DEVKITPRO/libnx/switch.specs -g -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -Wl,--gc-sections -Wl,-Map,tlou-rendu.map \
 -Wl,--wrap=abort,--wrap=_exit,--wrap=exit,--wrap=__libnx_exception_entry @objets.rsp principal.o \$(find $d -name '*.o' ! -path '*/suite/*') /t/gnm.o \$(ls /t/gow3_uam.o) /t/librendu-tiers.a \
 -L\$DEVKITPRO/portlibs/switch/lib -L\$DEVKITPRO/libnx/lib -ldeko3d$l -lz -lnx -lm -o tlou-rendu.elf && perl /s/sans-gcs.pl tlou-rendu.elf &&
nacptool --create 'TLOU essai 9' tlou-nx 9 tlou.nacp && elf2nro tlou-rendu.elf tlou-rendu.nro --icon=\$DEVKITPRO/libnx/default_icon.jpg --nacp=tlou.nacp"
python3 "$ici/controle.py" "${DEVKITPRO:-/opt/devkitpro}/devkitA64/bin/aarch64-none-elf-objdump" "$o/tlou-rendu.elf" "$o/controle.ok"
