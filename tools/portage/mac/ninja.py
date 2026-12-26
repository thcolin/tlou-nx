#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Écrit le build.ninja de l'app Mac : moteur d'exécution de PS4Recomp, rendu Metal, et code traduit en C.

Usage : ninja.py <mac-111> <moteur> <code traduit pour clang> <ponts.c> <OlympusPort>   -> <moteur>/build.ninja"""
import re, sys
from pathlib import Path
origine, moteur, trad, ponts, ol = [Path(a).resolve() for a in sys.argv[1:6]]
ici = Path(__file__).resolve().parents[1]
t = (origine / 'build.ninja').read_text()
t = re.sub(r'^build code_.*\n', '', t, flags=re.M)
t = re.sub(r'^build (trampoline_arm64|dispatch|guest_modules_synth)\.o.*\n', '', t, flags=re.M)
src = sorted(trad.glob('*.c')) + [ponts, ici / 'commun/soutien.c']
objets = [f'jeu/{p.stem}.o' for p in src]
regle = f'''
cjeu = -target arm64-apple-darwin -mcpu=apple-m1 -O1 -w -ffp-contract=off -fno-strict-aliasing -ffixed-x28 -DPORTAGE -DRECOMP_ARM64_ASM=1 -I{ici}/commun -I{ici.parent}/banc-processeur/commun -I{ol}/switch/include -Iruntime/core
rule compile_jeu
  command = clang -MD -MF $out.d $cjeu -c $in -o $out
  depfile = $out.d
  deps = gcc
  description = JEU $in
'''
regle += ''.join(f'build {o}: compile_jeu {p}\n' for o, p in zip(objets, src))
t = t.replace('\nbuild ps4_app: link_bin', regle + '\nbuild ps4_app: link_bin')
if '--vide' in sys.argv:  # sans Metal ni fenêtre : rendu vide, manette par fichier
    t = re.sub(r'^build \S+\.o: compile_mm? .*\n|^build \S*(?:gnm_capture|gnm_membudget)\.o.*\n|^build main\.o.*\n', '', t, flags=re.M)
    ajouts = {f'hote/{f}.o': ici / f'commun/{f}.c' for f in ('hote', 'manette', 'rendu_vide', 'demarrage')}
    ajouts['hote/savedata_dialog.o'] = moteur / 'runtime/modules/libSceSaveDataDialog/ps4_savedata_dialog.c'
    ajouts['hote/lectures.o'] = ici / 'mac/lectures.c'
    t = t.replace('\ncflags = ', f'\ncflags = -include {ici}/mac/lectures.h ', 1)
    t = t.replace('\nbuild ps4_app: link_bin', ''.join(f'\nbuild {o}: compile_c {p}\n  cflags = $cflags -I{ici}' for o, p in ajouts.items()) + '\n\nbuild ps4_app: link_bin')
    faits = set(re.findall(r'^build (\S+\.o):', t, re.M)) - set(ajouts)
lien = re.search(r'^build ps4_app: link_bin (.*)$', t, re.M)
garde = [o for o in lien[1].split(' ') if not re.fullmatch(r'code_.*|trampoline_arm64\.o|dispatch\.o|guest_modules_synth\.o', o)]
t = t.replace(lien[1], ' '.join(objets + garde)).replace(' -Wl,-x', '')
if '--vide' in sys.argv:
    t = t.replace(' '.join(objets + garde), ' '.join(objets + [o for o in garde if o in faits] + list(ajouts))).replace('build ps4_app:', 'build jeu_vide:').replace('default ps4_app', 'default jeu_vide')
(moteur / ('vide.ninja' if '--vide' in sys.argv else 'build.ninja')).write_text(t)
