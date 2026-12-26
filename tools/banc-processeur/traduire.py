#!/usr/bin/env python3
"""Traduit des fonctions de The Last of Us en C avec x64recomp et les passes d'OlympusPort.

Usage : traduire.py <copie d'OlympusPort> <guest_image.bin> <eboot.bin> <dossier des code_NNN.s> <fichier d'adresses> <sortie>
AMELIORER=drapeaux,scalaire,ymm : traduction d'ameliorations.py au lieu de celle d'OlympusPort.
Mêmes étapes que scripts/recompile_all.py puis scripts/pacote.py, sauf quatre étapes propres à God of War III
(game_patches, game_hooks, frame_stages, import_calls). Les appels directs sont suivis jusqu'au bout.

L'image du jeu est liée à l'adresse 0 et ses données contiennent déjà des adresses absolues : chaque accès passe
donc par X64_HOTE(adresse) = base + adresse (banc_memoire.h), là où OlympusPort lit l'adresse telle quelle.
"""
import re, shutil, struct, subprocess, sys
from pathlib import Path

OL, IMAGE, EBOOT, ASM, GRAINES, SORTIE = [Path(a).resolve() for a in sys.argv[1:7]]
sys.path[:0] = [str(OL), str(OL / 'scripts'), str(OL / 'tools/x64recomp')]
import ehframe  # noqa: E402
import scripts.add_missing_functions as amf  # noqa: E402
from scripts.add_cluster_auto import translate, HEADER  # noqa: E402
from recompiler import X64Recompiler  # noqa: E402
import promote_regs  # noqa: E402
sys.path.insert(1, str(Path(__file__).resolve().parent))
import simd_ajouts  # noqa: E402
import os  # noqa: E402
PORTAGE = None
if os.environ.get('PORTAGE'):  # tools/portage : x87 et le reste de libc
    sys.path.insert(1, str(Path(__file__).resolve().parents[1] / 'portage'))
    import instructions as PORTAGE  # noqa: E402
OPTIONS = tuple(x for x in os.environ.get('AMELIORER', '').split(',') if x)
if OPTIONS:
    import ameliorations

image = IMAGE.read_bytes()


def entete_ehframe():
    d = EBOOT.read_bytes()
    b = 32 + 32 * struct.unpack_from('<H', d, 24)[0]
    phoff, = struct.unpack_from('<Q', d, b + 0x20)
    es, n = struct.unpack_from('<HH', d, b + 0x36)
    for i in range(n):
        t, _, _, va = struct.unpack_from('<IIQQ', d, b + phoff + i * es)
        if t == 0x6474e550:
            return va


bornes = dict(ehframe.function_ranges(image, entete_ehframe(), 0, 0))
at = 0x1c00000
while (at := image.find(b'\x01\x1b\x03\x3b', at)) >= 0:
    try:
        bornes.update({s: n for s, n in ehframe.function_ranges(image, at, 0, 0).items() if 0x1c00000 <= s < len(image) and n})
    except Exception:
        pass
    at += 4
ehframe_seul = dict(bornes)
MODULES = [(0, 0x1c00000), (0x1c00000, 0x1dc0000), (0x1dc0000, 0x1ec0000), (0x1ec0000, 0x2050000), (0x2050000, 0x2146000)]
connues = sorted({int(m, 16) for f in ASM.glob('code_*.s') for m in re.findall(r'^\.globl _fn_0x([0-9a-f]+)$', f.read_text(), re.M)})
debuts = sorted(bornes)
import bisect  # noqa: E402
for i, a in enumerate(connues[:-1]):  # sans .eh_frame : jusqu'à la fonction suivante
    k = bisect.bisect_right(debuts, a) - 1
    if a not in bornes and not (k >= 0 and a < debuts[k] + bornes[debuts[k]]):
        bornes[a] = min(connues[i + 1] - a, 0x4000)
amf._RANGES, amf._STARTS = bornes, sorted(bornes)

origine = X64Recompiler.mem_addr_expr


def adresse(self, ins, op_idx=1):
    r = origine(self, ins, op_idx)
    if ins.is_ip_rel_memory_operand and not r.startswith('X64_ADDR') and amf_m(ins) not in ('LEA', 'NOP'):
        return f'X64_ADDR({r}, 0x{ins.ip:x})'
    return r


from iced_x86 import Mnemonic  # noqa: E402
NOMS = {getattr(Mnemonic, k): k for k in dir(Mnemonic) if not k.startswith('_')}
amf_m = lambda ins: NOMS.get(ins.mnemonic)  # noqa: E731
X64Recompiler.mem_addr_expr = adresse
traduire_ins = X64Recompiler.translate_instruction


def traduire_simple(self, ins):
    s = simd_ajouts.SIMPLES.get(amf_m(ins))
    return [s] if s else PORTAGE and PORTAGE.traduire(self, ins) or traduire_ins(self, ins)


X64Recompiler.translate_instruction = traduire_simple

natives = {}
if len(sys.argv) > 7:
    for l in Path(sys.argv[7]).read_text().split('\n'):
        if l.strip() and not l.startswith('#'):
            a, nom = l.split()
            natives[int(a, 16)] = nom

todo = [int(l.split()[0], 16) for l in GRAINES.read_text().split('\n') if l.strip() and not l.startswith('#')]
rec = X64Recompiler(b'', 0)
rec.functions = {}
rec.jump_tables = amf.JUMP_TABLES
faites = {}
debuts_ins = amf.jumptables._instruction_starts  # décodait parfois jusqu'au bout de l'image : 130 Mo par fonction
amf.jumptables._instruction_starts = lambda code, lo, hi: debuts_ins(code, lo, min(hi, lo + max(bornes.values())))
# les cibles de PS4Recomp comprennent des données de .rodata, qui commence après la dernière fonction de .eh_frame
fins = [max(a + n for a, n in ehframe_seul.items() if d <= a < f) for d, f in MODULES]
code = lambda f: any(d < f < e for (d, _), e in zip(MODULES, fins))
fins[0] = 0x1089000  # la PLT de l'exécutable suit son code
utile = lambda f: f not in faites and f not in natives and code(f)  # noqa: E731


def lot(fs):
    r = {}
    for f in fs:
        r[f] = ameliorations.traduire(rec, image, f, OPTIONS) if OPTIONS else translate(rec, image, f)
        amf.JUMP_TABLES.clear()  # certaines tables détectées dépassent la fonction de très loin
        amf.jumptables._STARTS_CACHE.clear()
    return r


import multiprocessing  # noqa: E402
with multiprocessing.get_context('fork').Pool(int(os.environ.get('TACHES', '1'))) as pool:
    while todo := sorted({f for f in todo if utile(f)}):
        for r in pool.imap_unordered(lot, [todo[i:i + 200] for i in range(0, len(todo), 200)]):
            faites.update(r)
        todo = [int(x, 16) for f in todo for x in re.findall(r'x64_dispatch\(ctx, 0x([0-9a-f]+)ULL\)', faites[f])]
        print(len(faites), 'fonctions', flush=True)

print([hex(x) for x in fins])
GAME = OL / 'switch/source/game'
shutil.rmtree(GAME, ignore_errors=True)
GAME.mkdir(parents=True)
fns, taille = sorted(faites), 60
for i in range(0, len(fns), taille):
    lot = fns[i:i + taille]
    (GAME / f'game_{i // taille:03d}.c').write_text(
        HEADER.replace('../include/', '../../include/') + '\n'.join(f'void f_0x{f:x}(X64Ctx *ctx);' for f in lot) +
        '\n\n' + '\n\n'.join(faites[f] for f in lot) + '\n')
for p in sorted(GAME.glob('game_*.c')):
    promote_regs.process(p)
print('vecteurs promus', promote_regs.STATS)
for passe in ['direct_calls', 'abi_calls', 'live_calls', 'shuffles', 'spin_local', 'inline_leaves', 'pshufb_tbl', 'perm_neon', 'ret_rip']:
    r = subprocess.run([sys.executable, str(OL / f'scripts/{passe}.py')], capture_output=True, text=True)
    print(passe, ':', (r.stdout.strip().split('\n') or [''])[-1][:200], r.stderr[-1500:])
    if r.returncode:
        sys.exit(1)

PILE = re.compile(r'\*\(uint64_t\*\)(R_rsp|ctx->rsp)\b')
TEXTE = re.compile(r'\((const )?void ?\*\)(R_rdi|R_rsi|ctx->rdi|ctx->rsi)\b')
DP = re.compile(r'/\*DP([0-9A-F]{2})\*/ (?=.*XV_f32\(a\)).*')
SCAL = re.compile(r'/\*SC(f32|f64)\*/ r\[0\] = (.*);$', re.M)
STOS = re.compile(r'\*\((uint\d+_t)\*\)(R_rdi|ctx->rdi)\b')
SORTIE.mkdir(parents=True, exist_ok=True)
for v in SORTIE.glob('*'):
    v.unlink()
non = {}
for p in sorted(GAME.glob('*')):
    t = p.read_text()
    t = PILE.sub(r'*(uint64_t*)X64_HOTE(\1)', t)
    t = TEXTE.sub(lambda m: f'({m.group(1) or ""}void*)X64_HOTE({m.group(2)})', t)
    t = STOS.sub(r'*(\1*)X64_HOTE(\2)', t)
    t = DP.sub(lambda m: f"r = xv_dp4(a, b, {int(m.group(1), 16) >> 4}, {int(m.group(1), 16) & 15});", t)
    if OPTIONS:
        t = ameliorations.finir(t)
    t = t.replace('/*PV*/ r[0] = a[0] + b[0];', 'r = xv_permilvar(a, b);')
    t = SCAL.sub(lambda m: f'r = xv_bas_{m[1]}({m[2]});', t)
    t = t.replace('#include "../../include/runtime_nx.h"', '#include "simd_ajouts.h"').replace('../../include/x64ctx.h', 'x64ctx.h')
    for m in re.finditer(r'x64_unimpl\(ctx, 0x([0-9a-f]+)ULL, "(\w+)"\)', t):
        non.setdefault(m.group(2), []).append(m.group(1))
    (SORTIE / p.name).write_text(t)
lignes = ['#include "x64ctx.h"'] + [f'void f_0x{f:x}(X64Ctx *);' for f in fns] + [f'void {n}(X64Ctx *);' for n in set(natives.values())]
table = sorted([(f, f'f_0x{f:x}') for f in fns] + list(natives.items()))
lignes += ['const X64DispatchEntry g_x64_dispatch_table[] = {'] + [f'    {{0x{a:x}ULL, {n}}},' for a, n in table] + \
          ['};', 'const size_t g_x64_dispatch_count = sizeof(g_x64_dispatch_table) / sizeof(g_x64_dispatch_table[0]);', '']
(SORTIE / 'table.c').write_text('\n'.join(lignes))
if OPTIONS:
    print('améliorations', ameliorations.STATS)
print(len(fns), 'fonctions ; non traduites :', {k: len(v) for k, v in non.items()})
