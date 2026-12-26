#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Dernière passe sur le code traduit. Usage : finir.py <appels.py> <natives.txt> <sortie>

Les appels à un service deviennent directs, et chaque fichier n'est réécrit que s'il change."""
import re, sys
from pathlib import Path
entree, natives, sortie = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
noms = dict(l.split() for l in natives.read_text().splitlines() if l)
decl = ''.join(f'void {n}(X64Ctx *);\n' for n in noms.values())
sortie.mkdir(parents=True, exist_ok=True)
n = 0


def direct(m):
    global n
    s = noms.get('0x' + m[1])
    n += bool(s)
    return f'{s}(ctx)' if s else m[0]


vus = set()
for p in sorted(entree.iterdir()):
    t = re.sub(r'x64_dispatch\(ctx, 0x([0-9a-f]+)ULL\)', direct, p.read_text())
    if p.name == 'game_funcs.h':
        t += decl
    q = sortie / p.name
    vus.add(p.name)
    if not q.exists() or q.read_text() != t:
        q.write_text(t)
for q in sortie.iterdir():
    if q.name not in vus:
        q.unlink()
print(n, 'appels directs à un service')
