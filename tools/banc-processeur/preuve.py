#!/usr/bin/env python3
"""Remet, dans une version faite par appels.py --preuve, les racines et inverses exacts là où la version de référence
les calculait. Le reste doit alors être identique octet pour octet.
Usage : preuve.py <version de référence> <version à prouver>   (modifie la seconde)"""
import re, sys
from pathlib import Path
exactes = set()
for p in Path(sys.argv[1]).glob('game_*.c'):
    for m in re.finditer(r'^void f_(0x[0-9a-f]+)\(X64Ctx \*ctx\) \{\n(.*?)^\}\n', p.read_text(), re.M | re.S):
        if re.search(r'r\.f32\[i\] = 1\.0f / ', m[2]):
            exactes.add(m[1])
n = 0
for p in Path(sys.argv[2]).glob('game_*.c'):
    t = p.read_text()

    def f(m):
        global n
        if m[1] not in exactes:
            return m[0]
        n += 1
        return re.sub(r'\bxv_(rsqrt4|rcp4)(?:_fz)?\(', r'xv_\1_exact(', m[0])
    p.write_text(re.sub(r'^[^\n;]*\b(?:fi?|gi?)_(0x[0-9a-f]+)\([^)]*\) \{\n.*?^\}\n', f, t, flags=re.M | re.S))
print(len(exactes), 'fonctions à calcul exact dans la référence,', n, 'corps repris')
