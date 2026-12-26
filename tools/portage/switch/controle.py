#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Refuse un ELF dont le code du jeu contient une boucle sans fin fabriquée par le compilateur.

Usage : controle.py <objdump> <elf> <témoin>
Une boucle est en cause quand un tour complet ne lit pas la mémoire, n'appelle rien et n'écrit aucun registre : sa condition
ne peut plus changer. C'est ce que devient une attente du jeu dont la lecture est sortie de la boucle (voir `attentes` dans
appels.py). Celles qui portent une marque de X64_RELIRE sont voulues : la barrière y est, et c'est le jeu lui-même qui
s'arrête, après une assertion. Refuse aussi les instructions que le Cortex-A57 ou Horizon n'acceptent pas."""
import re, subprocess, sys
FN = re.compile(r'^[0-9a-f]+ <(\w+?)(?:\.\w+)*>:$')
INS = re.compile(r'^\s*([0-9a-f]+):\s+(\S+)\s*(.*)$')
SAUT = re.compile(r'^(b(\.\w+)?|cbz|cbnz|tbz|tbnz)$')
SANS_ECRITURE = {'cmp', 'cmn', 'tst', 'fcmp', 'fcmpe', 'ccmp', 'ccmn', 'nop'} | {'cbz', 'cbnz', 'tbz', 'tbnz'}
INTERDITS = re.compile(r'\b(ldapr|casal?|caspa?l?|ldadd\w*|swpa?l?|ldset\w*|ldclr\w*|cntvct_el0)\b')
marques, voulues = set(), set()
s = subprocess.run([sys.argv[1], '-s', '-j', '.portage_relire', sys.argv[2]], capture_output=True, text=True).stdout
octets = ''.join(''.join(l.split()[1:5])[:32] if len(l.split()) > 4 else ''.join(x for x in l.split()[1:] if re.fullmatch(r'[0-9a-f]{8}', x)) for l in s.splitlines() if re.match(r'^ [0-9a-f]+ [0-9a-f]{8}', l))
brut = bytes.fromhex(octets)
marques = {int.from_bytes(brut[i:i + 8], 'little') for i in range(0, len(brut) - 7, 8)} - {0}
fautes, interdits, fn, corps = [], [], None, []


def tour(d, i, place):
    """Les instructions d'un tour de d à i sans quitter [d, i], ou None si aucun chemin neutre n'y mène."""
    pile, vus = [d], set()
    while pile:
        k = pile.pop()
        if k in vus or not d <= k <= i:
            continue
        _, op, arg = corps[k]
        if not (SAUT.match(op) or op in SANS_ECRITURE):
            continue
        vus.add(k)
        m = re.search(r'([0-9a-f]+) <', arg) if SAUT.match(op) else None
        if m and k != i:
            pile.append(place.get(int(m[1], 16), -1))
        if op != 'b':
            pile.append(k + 1)
    return vus if i in vus else None


def finir():
    if not fn or not re.match(r'(g|f|gi|fi)_0x', fn):
        return
    place = {a: i for i, (a, _, _) in enumerate(corps)}
    for i, (a, op, arg) in enumerate(corps):
        if not SAUT.match(op):
            continue
        m = re.search(r'([0-9a-f]+) <', arg)
        d = place.get(int(m[1], 16)) if m else None
        if d is None or d > i or i - d > 60:
            continue
        v = tour(d, i, place)
        if not v:
            continue
        if any(corps[d][0] <= x <= corps[i][0] + 4 for x in marques):
            voulues.add(fn)
        else:
            fautes.append(f'{fn} à 0x{a:x} : {" ; ".join(corps[k][1] + " " + corps[k][2] for k in sorted(v))}')


p = subprocess.Popen([sys.argv[1], '-d', '--no-show-raw-insn', sys.argv[2]], stdout=subprocess.PIPE, text=True)
for l in p.stdout:
    m = FN.match(l)
    if m:
        finir()
        fn, corps = m[1], []
        continue
    m = INS.match(l)
    if m:
        corps.append((int(m[1], 16), m[2], m[3]))
        if INTERDITS.search(l):
            interdits.append(f'{fn} : {l.strip()}')
finir()
for t in fautes[:40]:
    print('boucle sans fin :', t)
for t in interdits[:20]:
    print('instruction refusée :', t)
print(f'{len(marques)} boucles protégées, {len(voulues)} arrêts voulus par le jeu, {len(fautes)} boucles sans fin, {len(interdits)} instructions refusées')
if not marques:
    sys.exit('aucune marque X64_RELIRE : le contrôle ne prouverait rien')
if fautes or interdits:
    sys.exit(1)
open(sys.argv[3], 'w').write('ok\n')
