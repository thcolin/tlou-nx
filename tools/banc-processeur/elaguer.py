#!/usr/bin/env python3
"""Vide les fonctions que les captures n'exécutent jamais, pour compiler les variantes trois fois plus vite.
Usage : elaguer.py <code traduit> <sortie> <liste de f_0x...>"""
import re, sys
from pathlib import Path
e, s = Path(sys.argv[1]), Path(sys.argv[2])
garde = set(Path(sys.argv[3]).read_text().split())
s.mkdir(parents=True, exist_ok=True)
DEF = re.compile(r'^void f_(0x[0-9a-f]+)\(X64Ctx \*ctx\) \{\n.*?^\}\n', re.M | re.S)
# forme d'appels.py : g_0x..., qui fait le travail
NEUVE = re.compile(r'^((\w+) g_(0x[0-9a-f]+)\([^)]*\)) \{\n.*?^\}\n', re.M | re.S)
VIDE = {'X64Paire': 'return (X64Paire){0, 0};', 'xv128': 'return (xv128){0};', 'uint64_t': 'return 0;', 'void': ''}
restent = set()
for p in sorted(e.iterdir()):
    t = p.read_text()
    if p.name.startswith('game_') and p.suffix == '.c':
        t = DEF.sub(lambda m: m[0] if 'f_' + m[1] in garde else
                    f'__attribute__((noinline)) void f_{m[1]}(X64Ctx *ctx) {{ x64_unimpl(ctx, {m[1]}ULL, ""); }}\n', t)
        t = NEUVE.sub(lambda m: m[0] if 'f_' + m[3] in garde else
                      f'__attribute__((noinline)) {m[1]} {{ x64_unimpl(ctx, {m[3]}ULL, ""); {VIDE[m[2]]} }}\n', t)
    restent.add(p.name)
    q = s / p.name
    if not q.exists() or q.read_text() != t:
        q.write_text(t)
for q in s.iterdir():
    if q.name not in restent:
        q.unlink()
