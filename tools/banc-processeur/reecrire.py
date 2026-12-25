#!/usr/bin/env python3
"""Remplace, dans le code traduit, des passages réécrits à la main.

Usage : reecrire.py <code traduit> <dossier des réécritures>   (modifie le premier)
Un fichier 0x<fonction>_0x<début>_0x<fin>.c prend la place de tout ce qui va de l'étiquette L_0x<début> à L_0x<fin>
exclue. Il travaille sur les registres R_*, V* de la fonction. Un saut venu d'ailleurs vers l'intérieur est refusé."""
import re, sys
from pathlib import Path
trad = Path(sys.argv[1])
for r in sorted(Path(sys.argv[2]).glob('0x*_0x*_0x*.c')):
    fn, debut, fin = r.stem.split('_')
    n = 0
    for p in trad.glob('game_*.c'):
        t = p.read_text()
        m = re.search(rf'^\w+ [fg]_{fn}\([^)]*\) \{{\n(?!\s*x64_unimpl).*?^\}}\n', t, re.M | re.S)
        if not m or f'\nL_{debut}:' not in m[0]:
            continue
        c = m[0]
        a, b = c.index(f'\nL_{debut}:\n') + 1, c.index(f'\nL_{fin}:\n') + 1
        dedans = set(re.findall(r'^(L_0x[0-9a-f]+):', c[a:b], re.M)) - {f'L_{debut}'}
        ailleurs = set(re.findall(r'goto (L_0x[0-9a-f]+);', c[:a] + c[b:]))
        if dedans & ailleurs:
            sys.exit(f'{r.name} : sauts vers l’intérieur {dedans & ailleurs}')
        c = c[:a] + f'L_{debut}:\n    {{ /* {r.name} */\n' + r.read_text() + '    }\n' + c[b:]
        p.write_text(t[:m.start()] + c + t[m.end():])
        n += 1
    print(r.name, ':', n, 'passage remplacé')
    if n != 1:
        sys.exit(1)
