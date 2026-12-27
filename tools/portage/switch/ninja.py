#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Écrit le build.ninja du NRO. Usage : ninja.py <etape4> <etape1> <refs-ps4>   -> <etape4>/switch/build.ninja"""
import glob, os, re, sys
from pathlib import Path
e4, e1, refs = [Path(a).resolve() for a in sys.argv[1:4]]
ici = Path(__file__).resolve().parents[1]
R = e4 / 'moteur/runtime'
DK = os.environ.get('DEVKITPRO', '/opt/devkitpro')
# modules que le jeu appelle vraiment et qui n'ont pas besoin de macOS ; les autres services restent les réponses vides
# de guest_modules.c, et reseau.c répond « hors ligne »
MODULES = '''libSceAjm libSceAppContent libSceAudioOut libSceCoredump libSceDiscMap libSceFiber libSceGnmDriver libSceIme libSceInvitationDialog
libSceMouse libSceMsgDialog libSceNoopStubs libSceNp libSceNpCommerce libSceNpProfileDialog libSceNpSns libSceNpTrophy libSceNpUtility libScePad
libScePlayGo libScePosix libSceRemoteplay libSceRtc libSceSaveData libSceSaveDataDialog libSceSsl libSceSystemService libSceUserService libSceVideoOut
libkernel'''.split()
SANS = {'ps4_log.c', 'ps4_quit.c', 'ps4_stall_profile.c', 'ps4_gnm_membudget.c'}
A9 = refs / 'TLOU-Remastered-Mac/3rdparty/libatrac9/C/src'
moteur = [p for p in sorted(R.rglob('*.c')) if p.name not in SANS and ('modules' not in p.parts or p.parts[p.parts.index('modules') + 1] in MODULES)]
moteur += sorted(A9.glob('*.c')) + [e4 / 'moteur/guest_modules.c'] + [ici / f'commun/{n}.c' for n in ('hote', 'manette', 'demarrage', 'reseau')]
moteur += [ici / f'commun/{n}.c' for n in os.environ.get('RENDU', 'rendu_vide').split()] + sorted((ici / 'switch').glob('*.c')) + [e1 / 'OlympusPort/switch/source/clocks_nx.c']
jeu = sorted((e4 / 'code').glob('*.c')) + [e4 / 'ponts.c', ici / 'commun/soutien.c']
inc = ' '.join(f'-I{d}' for d in sorted({str(p.parent) for p in R.rglob('*.h')}))
arch = '-march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE -ffunction-sections -D__SWITCH__'
commun = f'-I{ici}/commun -I{ici.parent}/banc-processeur/commun'
o = f'''cc = {DK}/devkitA64/bin/aarch64-none-elf-gcc
arch = {arch}
cmoteur = -O2 -g1 -w -std=gnu17 -D_GNU_SOURCE -DRECOMP_ARM64_ASM=1 -ffp-contract=off -fno-strict-aliasing -isystem {ici}/switch/compat -include portage_compat.h -I{DK}/libnx/include -I{e1}/OlympusPort-banc/switch/include {inc} -I{A9} -I{refs}/TLOU-Remastered-Mac/3rdparty/minimp3 -I{ici} -I{ici}/switch
cjeu = -O2 -w -std=gnu17 -D_GNU_SOURCE -DPORTAGE -DRECOMP_ARM64_ASM=1 -ffp-contract=off -fno-strict-aliasing -ffixed-x28 -fno-omit-frame-pointer -include isnan.h -isystem {ici}/switch/compat {commun} -I{e4}/OlympusPort/switch/include -I{R}/core -I{DK}/libnx/include
rule moteur
  command = $cc -MD -MF $out.d $arch $cmoteur -c $in -o $out
  depfile = $out.d
  deps = gcc
rule jeu
  command = $cc -MD -MF $out.d $arch $cjeu -c $in -o $out
  depfile = $out.d
  deps = gcc
rule asm
  command = $cc $arch -x assembler-with-cpp -c $in -o $out
rule lier
  command = {DK}/devkitA64/bin/aarch64-none-elf-g++ -specs={DK}/libnx/switch.specs $arch -Wl,--gc-sections -Wl,-Map,tlou.map -Wl,--wrap=abort,--wrap=_exit,--wrap=exit,--wrap=__libnx_exception_entry @$out.rsp -L{DK}/libnx/lib {os.environ.get('LIBS', '')} -lnx -lm -o $out
  rspfile = $out.rsp
  rspfile_content = $in
rule controle
  command = python3 {ici}/switch/controle.py {DK}/devkitA64/bin/aarch64-none-elf-objdump $in $out
rule nro
  command = {DK}/tools/bin/nacptool --create "TLOU essai 9" tlou-nx 9 tlou.nacp && {DK}/tools/bin/elf2nro $in $out --icon={DK}/libnx/default_icon.jpg --nacp=tlou.nacp
'''
objets = []
for regle, liste in (('moteur', moteur), ('jeu', jeu)):
    for p in liste:
        x = f'{regle}/{p.stem}.o'
        assert x not in objets, x
        objets.append(x)
        o += f'build {x}: {regle} {p}\n'
o += f'build entree.o: asm {ici}/switch/entree.s\nbuild tlou.elf: lier entree.o {" ".join(objets)}\nbuild controle.ok: controle tlou.elf\nbuild tlou-moteur.nro: nro tlou.elf | controle.ok\ndefault tlou-moteur.nro\n'
(e4 / 'switch/build.ninja').write_text(o)
print(len(moteur), 'sources du moteur,', len(jeu), 'du jeu')
