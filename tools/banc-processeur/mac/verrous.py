#!/usr/bin/env python3
"""Verrous sans effet dans la version PS4Recomp du banc, comme n_zero côté x64recomp (natives.txt).
Usage : verrous.py <copie de mac-111> <dossier de sortie>   écrit les code_NNN.s modifiés et affiche leurs noms"""
import re, sys
from pathlib import Path
reste = {'1087520', '1088350', '1086430', '1088360'}
for p in sorted(Path(sys.argv[1]).glob('code_*.s')):
    t = p.read_text()
    ici = [a for a in reste if f'\n_fn_0x{a}:\n' in t]
    for a in ici:
        t, n = re.subn(rf'(\n_fn_0x{a}:\n).*?_recomp_call_shim\n', r'\1    mov x19, #0\n    add x26, x26, #8\n    ret\n', t, count=1, flags=re.S)
        assert n == 1, a
        reste.discard(a)
    if ici:
        (Path(sys.argv[2]) / p.name).write_text(t)
        print(p.stem)
assert not reste, reste
