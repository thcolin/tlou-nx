#!/usr/bin/env python3
"""Détourne des fonctions du jeu vers la sonde. Usage : crocheter.py <copie de mac-111> <fichier d'adresses> <crochets.s>"""
import re, sys
from pathlib import Path
app, sortie = Path(sys.argv[1]), Path(sys.argv[3])
fns = [int(l.split()[0], 16) for l in Path(sys.argv[2]).read_text().split('\n') if l.strip() and not l.startswith('#')]
reste = set(fns)
for p in sorted(app.glob('code_*.s')):
    o = p.with_suffix('.s.origine')
    t = o.read_text() if o.exists() else p.read_text()
    ici = [f for f in reste if f'\n_fn_0x{f:x}:\n' in t]
    if not ici and not o.exists():
        continue
    if not o.exists():
        o.write_text(t)
    for f in ici:
        t = t.replace(f'.globl _fn_0x{f:x}\n_fn_0x{f:x}:\n', f'.globl _vraie_0x{f:x}\n_vraie_0x{f:x}:\n')
        reste.discard(f)
    if p.read_text() != t:
        p.write_text(t)
assert not reste, reste
s = ['''// Produit par crocheter.py
.section __TEXT,__recomp_guest,regular,pure_instructions
.p2align 2
.macro GARDER
    sub sp, sp, #768
    stp x0, x1, [sp, #0]
    stp x2, x3, [sp, #16]
    stp x4, x5, [sp, #32]
    stp x6, x7, [sp, #48]
    stp x8, x9, [sp, #64]
    stp x10, x11, [sp, #80]
    stp x12, x13, [sp, #96]
    stp x14, x15, [sp, #112]
    stp x16, x17, [sp, #128]
    stp x18, x19, [sp, #144]
    stp x20, x21, [sp, #160]
    stp x22, x23, [sp, #176]
    stp x24, x25, [sp, #192]
    stp x26, x27, [sp, #208]
    stp x28, x29, [sp, #224]
    mrs x17, nzcv
    stp x30, x17, [sp, #240]''']
s += [f'    stp q{i}, q{i+1}, [sp, #{256 + 16 * i}]' for i in range(0, 32, 2)]
s += ['.endm', '.macro RENDRE'] + [f'    ldp q{i}, q{i+1}, [sp, #{256 + 16 * i}]' for i in range(0, 32, 2)]
s += ['''    ldp x30, x17, [sp, #240]
    msr nzcv, x17
    ldp x8, x9, [sp, #64]
    ldp x10, x11, [sp, #80]
    ldp x12, x13, [sp, #96]
    ldp x14, x15, [sp, #112]
    add sp, sp, #768
.endm
_sonde_entree:
    GARDER
    mov x0, x17_IDX
    mov x1, sp
    bl _sonde_avant
    mov x6, x0
    RENDRE
    ret
_sonde_sortie:
    GARDER
    mov x0, x17_IDX
    ldr x1, [sp, #768]
    mov x2, sp
    bl _sonde_apres
    RENDRE
    ret
'''.replace('x17_IDX', 'x5')]
# x5 : numéro de la fonction ; il est sauvé avant que mrs n'écrase x17
for i, f in enumerate(fns):
    s.append(f'''.globl _fn_0x{f:x}
_fn_0x{f:x}:
    stp x30, x26, [sp, #-16]!
    mov x5, #{i}
    bl _sonde_entree
    stp x6, x26, [sp, #-16]!
    bl _vraie_0x{f:x}
    mov x5, #{i}
    bl _sonde_sortie
    add sp, sp, #16
    ldr x30, [sp], #16
    ret
''')
s += ['.globl _sonde_code_fin', '_sonde_code_fin:', '    nop', '.section __TEXT,__const', '.p2align 3', '.globl _sonde_fonctions', '_sonde_fonctions:'] + [f'    .quad 0x{f:x}' for f in fns]
s += ['.globl _sonde_nombre', '_sonde_nombre:', f'    .long {len(fns)}', '']
sortie.write_text('\n'.join(s))
