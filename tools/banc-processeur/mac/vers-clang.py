#!/usr/bin/env python3
"""Copie le code traduit pour clang : __builtin_shuffle n'existe que dans gcc. Usage : vers-clang.py <entrée> <sortie>"""
import re, sys
from pathlib import Path
e, s = Path(sys.argv[1]), Path(sys.argv[2])
s.mkdir(parents=True, exist_ok=True)
UN = re.compile(r'__builtin_shuffle\(((?:XV_u64\(\w+\))|(?:\(xv_f32\))?\w+), \(xv_u(?:32|64)\)\{([\d, ]+)\}\)')
DEUX = re.compile(r'__builtin_shuffle\(((?:XV_u64\(\w+\))|\w+), ((?:XV_u64\(\w+\))|\w+), \(xv_u(?:32|64)\)\{([\d, ]+)\}\)')
for p in e.iterdir():
    t = DEUX.sub(r'__builtin_shufflevector(\1, \2, \3)', p.read_text())
    t = UN.sub(r'__builtin_shufflevector(\1, \1, \2)', t)
    assert '__builtin_shuffle(' not in t, p
    q = s / p.name
    if not q.exists() or q.read_text() != t:
        q.write_text(t)
