#!/bin/bash
# Prépare l'app de capture. Usage : tout.sh <etape1>   (environ 15 min, 4 Go de mémoire)
# <etape1> contient des copies d'OlympusPort, de TLOU-Remastered-Mac et de mac-111, et un venv avec iced-x86.
#
# Ordre complet :
#   1. construire-app.sh <app> mac/echantillon.c <sonde_commande vide>.c ; jeu.sh ... « ech » ; piles.py ; couvrir.py -> crochets.txt
#   2. tout.sh <etape1>
#   3. scenes.sh <etape1> <etape1>/app-capture <prise> 500 ; piles.py --json <prise>/uni/piles.json, puis mil
#   4. banc.sh <etape1> <captures.bin> <mac.csv>          rejeu sur le Mac, x64recomp et PS4Recomp
#   5. elaguer.py ; variante.sh ou pgo.sh, une fois par variante ; essayer.sh pour les vérifier sur le Mac
#   6. construire-switch.sh <etape1> <dossier> <variante>...
#   7. comparer.py <prise> <mac.csv> <console.csv> --memes <essayer.csv>
# Version rapide du code traduit : AMELIORER=drapeaux,scalaire,ymm traduire.py, puis appels.py, puis reecrire.py.
# Pour prouver qu'elle ne change rien : appels.py --preuve, preuve.py, essayer.sh.
set -eu
ici=$(cd "$(dirname "$0")" && pwd); e=$1
[ -e "$e/graines.txt" ] || python3 - "$e/mac-111" > "$e/graines.txt" <<'P'
# Toutes les fonctions du jeu, et celles de libc que le jeu appelle par sa table d'imports.
import re, struct, sys
from pathlib import Path
s = {int(x, 16) for f in Path(sys.argv[1]).glob('code_*.s') for x in re.findall(r'^\.globl _fn_0x([0-9a-f]+)$', f.read_text(), re.M)}
s = {x for x in s if x < 0x1085de0} | {0x2091f10, 0x2090020}
d = (Path(sys.argv[1]) / 'guest_image.bin').read_bytes()
for x in range(0x1085de0, 0x1089000, 16):
    if d[x:x + 2] == b'\xff\x25':
        t, = struct.unpack_from('<Q', d, x + 6 + struct.unpack_from('<i', d, x + 2)[0])
        if 0x1c00000 <= t < 0x2146000:
            s.add(t)
print('\n'.join(hex(x) for x in sorted(s)))
P
"$e/venv/bin/python" "$ici/traduire.py" "$e/OlympusPort" "$e/mac-111/guest_image.bin" "$e/../ps4/jeu/eboot.bin" "$e/mac-111" "$e/graines.txt" "$e/trad-tout" "$ici/natives.txt" | tail -1 | cut -c1-400
"$ici/construire-mac.sh" "$e" "$e/trad-tout" "$e/b-tout" capture
[ -d "$e/app-capture" ] || cp -Rc "$e/mac-111" "$e/app-capture"
python3 "$ici/mac/crocheter.py" "$e/app-capture" "$e/crochets.txt" "$e/app-capture/crochets.s"
"$ici/construire-app.sh" "$e/app-capture" "$e/b-tout/capture.o" "$e/app-capture/crochets.s" "$ici/mac/echantillon.c"
