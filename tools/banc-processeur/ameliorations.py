"""Traduction instruction par instruction plus directe que celle d'OlympusPort, mêmes résultats au bit près.

Trois changements, chacun au niveau d'une fonction :
  drapeaux  une comparaison et le saut, setcc ou cmovcc qui la suit deviennent une comparaison C, au lieu de passer
            par CF, ZF, SF et OF ;
  scalaire  une opération sur un seul flottant ne recopie plus les trois autres voies du registre quand personne ne
            les lit ensuite ;
  ymm       un registre de 256 bits devient deux registres de 128 : promote_regs.py laissait en mémoire tous les
            registres vectoriels d'une fonction qui en touche un seul.
"""
import re
from iced_x86 import ConditionCode as CC, FlowControl, InstructionInfoFactory, Mnemonic, OpAccess, OpKind, Register, RflagsBits
import simd
import simd_ajouts
from simd import HANDLERS, Op, XMM, YMM, block
from scripts.add_cluster_auto import FALLS_THROUGH, FLAG_REF_RE, flag_set, strip_dead_flags
from scripts.add_missing_functions import get_function_instructions, JUMP_TABLES

NOMS = {getattr(Mnemonic, k): k for k in dir(Mnemonic) if not k.startswith('_')}
nom = lambda ins: NOMS.get(ins.mnemonic, '?')  # noqa: E731
base = lambda ins: nom(ins)[1:] if nom(ins).startswith('V') else nom(ins)  # noqa: E731
INFO = InstructionInfoFactory()
ALL_FLAGS = frozenset(('of', 'sf', 'zf', 'af', 'cf', 'pf'))
STATS = dict(fusions=0, conditions=0, scalaires=0, ymm=0, ymm_refus=0)


# ---- graphe de contrôle ----
def suivants(ins_list):
    index = {ins.ip: k for k, ins in enumerate(ins_list)}
    s = []
    for ins in ins_list:
        fc, nxt = ins.flow_control, ins.ip + ins.len
        proche = ins.op_count and ins.op0_kind in (OpKind.NEAR_BRANCH64, OpKind.NEAR_BRANCH32, OpKind.NEAR_BRANCH16)
        if fc in (FlowControl.CALL, FlowControl.INDIRECT_CALL):
            s.append(('appel', [nxt]))
        elif fc == FlowControl.RETURN:
            s.append(('retour', []))
        elif fc == FlowControl.NEXT:
            s.append(('', [nxt]))
        elif fc == FlowControl.CONDITIONAL_BRANCH:
            s.append(('', [nxt, ins.near_branch_target]))
        elif fc == FlowControl.UNCONDITIONAL_BRANCH and proche:
            s.append(('', [ins.near_branch_target]))
        elif fc == FlowControl.INDIRECT_BRANCH and ins.ip in JUMP_TABLES:
            s.append(('', sorted(set(JUMP_TABLES[ins.ip][0])) + [-1]))
        else:
            s.append(('tout', []))
    return index, [(g, [index.get(t, -1) for t in l]) for g, l in s]


def en_arriere(n, suiv, lu, tue, sortie, appel, tout):
    """Analyse arrière de vie : vivant avant = lu | (vivant après & ~tue). Rend vivant après chaque instruction."""
    avant, apres = [0] * n, [0] * n
    change = True
    while change:
        change = False
        for k in range(n - 1, -1, -1):
            genre, l = suiv[k]
            v = sortie if genre == 'retour' else tout if genre == 'tout' else 0
            for t in l:
                v |= avant[t] if t >= 0 else tout
            apres[k] = v
            a = appel(v) if genre == 'appel' else lu(k, v) | (v & ~tue(k))
            if a != avant[k]:
                avant[k] = a
                change = True
    return apres


# ---- drapeaux ----
CMP = {CC.E: '{a} == {b}', CC.NE: '{a} != {b}', CC.B: '{a} < {b}', CC.AE: '{a} >= {b}', CC.BE: '{a} <= {b}', CC.A: '{a} > {b}',
       CC.L: '{sa} < {sb}', CC.GE: '{sa} >= {sb}', CC.LE: '{sa} <= {sb}', CC.G: '{sa} > {sb}',
       CC.S: '({s})({a} - {b}) < 0', CC.NS: '({s})({a} - {b}) >= 0'}
TEST = {CC.E: '{a} == 0', CC.NE: '{a} != 0', CC.B: '0', CC.AE: '1', CC.BE: '{a} == 0', CC.A: '{a} != 0', CC.L: '{sa} < 0', CC.GE: '{sa} >= 0',
        CC.LE: '{sa} <= 0', CC.G: '{sa} > 0', CC.S: '{sa} < 0', CC.NS: '{sa} >= 0'}
# ucomiss : un NaN met ZF, PF et CF à 1
UCOMI = {CC.E: '!({a} < {b} || {a} > {b})', CC.NE: '({a} < {b} || {a} > {b})', CC.B: '!({a} >= {b})', CC.AE: '{a} >= {b}', CC.BE: '!({a} > {b})',
         CC.A: '{a} > {b}', CC.P: '({a} != {a} || {b} != {b})', CC.NP: '({a} == {a} && {b} == {b})'}
# les conditions telles que recompiler.py les écrit, les plus longues d'abord
TEXTES = [('(!ctx->cf && !ctx->zf)', CC.A), ('(ctx->cf || ctx->zf)', CC.BE), ('(ctx->zf || (ctx->sf != ctx->of))', CC.LE),
          ('(!ctx->zf && (ctx->sf == ctx->of))', CC.G), ('(ctx->sf != ctx->of)', CC.L), ('(ctx->sf == ctx->of)', CC.GE)] + \
         [(n + 'ctx->' + f, c) for f, c1, c0 in (('zf', CC.E, CC.NE), ('cf', CC.B, CC.AE), ('sf', CC.S, CC.NS), ('pf', CC.P, CC.NP)) for n, c in (('!', c0), ('', c1))]


def fusions(rec, ins_list, suiv):
    """{indice du consommateur: (texte de condition par cc)}, {indice du producteur: lignes à émettre avant}, déclarations"""
    arrivees = {t for k, (g, l) in enumerate(suiv) for t in l if t != k + 1 or ins_list[k].flow_control not in (FlowControl.NEXT, FlowControl.CONDITIONAL_BRANCH)}
    cons, prod, decl = {}, {}, []
    for k, ins in enumerate(ins_list):
        if ins.condition_code == CC.NONE or not ins.rflags_read:
            continue
        j = k
        while True:
            if j in arrivees or j == 0 or ins_list[j - 1].ip + ins_list[j - 1].len != ins_list[j].ip:
                j = -1
                break
            j -= 1
            if ins_list[j].flow_control not in (FlowControl.NEXT, FlowControl.CONDITIONAL_BRANCH):
                j = -1
                break
            if ins_list[j].rflags_modified:
                break
        if j < 0 or ins_list[j].has_lock_prefix:
            continue
        p, b = ins_list[j], base(ins_list[j])
        a_, b_ = f'fA_{p.ip:x}', f'fB_{p.ip:x}'
        if b in ('CMP', 'SUB'):
            w = rec.operand_width(p, 0)
            table = CMP
            avant = (w, f'{a_} = op1; {b_} = op2;')
            d = [f'uint{w}_t {a_} = 0;', f'uint{w}_t {b_} = 0;']
        elif b in ('TEST', 'AND') and p.op_count == 2:
            w = rec.operand_width(p, 0)
            table = TEST
            avant = (w, f'{a_} = op1 & op2;')
            d = [f'uint{w}_t {a_} = 0;']
        elif b in ('UCOMISS', 'COMISS', 'UCOMISD', 'COMISD'):
            w = 32 if b.endswith('SS') else 64
            table = UCOMI
            avant = None
            d = [f"{'float' if w == 32 else 'double'} {x} = 0;" for x in (a_, b_)]
        else:
            continue
        c = ins.condition_code
        if c not in table:
            continue
        # jne L ; jp L : « différent ou NaN » est exactement != en C
        cible = ins.near_branch_target if ins.flow_control == FlowControl.CONDITIONAL_BRANCH else None
        t = dict(table)
        if table is UCOMI and c == CC.NE and cible and k + 1 < len(ins_list):
            s = ins_list[k + 1]
            if s.condition_code == CC.P and s.flow_control == FlowControl.CONDITIONAL_BRANCH and s.near_branch_target == cible:
                t[CC.NE] = '({a} != {b})'
        f = dict(a=a_, b=b_, sa=f'(int{w}_t){a_}', sb=f'(int{w}_t){b_}', s=f'int{w}_t')
        cons[k] = {'producteur': j} | {cc: '(' + x.format(**f) + ')' for cc, x in t.items()}
        if j not in prod:
            prod[j] = (avant, a_, b_)
            decl += d
    return cons, prod, decl


def appliquer_condition(lignes, conds):
    """Le texte du consommateur avec ses conditions remplacées, ou None s'il lit encore un drapeau."""
    r = []
    for l in lignes:
        for t, cc in TEXTES:
            if t in l:
                if cc not in conds:
                    return None
                l = l.replace(t, conds[cc])
        r.append(l)
    return None if any(FLAG_REF_RE.search(l) for l in r) else r


# ---- voies des registres vectoriels : 8 bits par registre, un par mot de 32 bits ----
TOUT_XMM, TOUT = 0x0F, 0xFF
SCALAIRES = {k + s for k in ('ADD', 'SUB', 'MUL', 'DIV', 'MIN', 'MAX', 'SQRT') for s in ('SS', 'SD')} | \
    {'CVTSS2SD', 'CVTSD2SS', 'CVTSI2SS', 'CVTSI2SD', 'ROUNDSS', 'ROUNDSD', 'CMPSS', 'CMPSD'}


def vreg(ins, i):
    if i >= ins.op_count or ins.op_kind(i) != OpKind.REGISTER:
        return None
    r = ins.op_register(i)
    return XMM.get(r, YMM.get(r))


def voies(ins):
    """(tue, lire(vivant après) -> {registre: voies})"""
    b, n = base(ins), ins.op_count
    vex = nom(ins).startswith('V')
    r = [vreg(ins, i) for i in range(n)]
    ymm = any(ins.op_kind(i) == OpKind.REGISTER and ins.op_register(i) in YMM for i in range(n))
    lus, ecrits = {}, {}
    for u in INFO.info(ins).used_registers():
        reg = u.register
        x = XMM.get(reg, YMM.get(reg))
        if x is None:
            continue
        m = TOUT if reg in YMM else TOUT_XMM
        if u.access in (OpAccess.READ, OpAccess.READ_WRITE, OpAccess.COND_READ, OpAccess.READ_COND_WRITE):
            lus[x] = lus.get(x, 0) | m
        if u.access in (OpAccess.WRITE, OpAccess.READ_WRITE):
            ecrits[x] = TOUT if vex else ecrits.get(x, 0)
    d = r[0] if n else None
    if ymm or not vex:
        return ecrits, lambda v: lus
    bas = 1 if b.endswith(('SS', 'SI2SS')) else 3
    if b in SCALAIRES and n >= 3 and d is not None:
        src = 3 if b in ('CVTSD2SS', 'ROUNDSD', 'CMPSD') or (b.endswith('SD') and b not in ('CVTSS2SD', 'CVTSI2SD')) else 1
        ecrit = 3 if b.endswith('SD') and b != 'CVTSS2SD' or b in ('CVTSS2SD', 'CVTSI2SD') else 1

        def lire(v, a=r[1], c=r[2]):
            o = {}
            if a is not None:
                o[a] = v.get(d, 0) & TOUT_XMM & ~ecrit
                if b[:3] in ('ADD', 'SUB', 'MUL', 'DIV', 'MIN', 'MAX', 'CMP') and b[:4] != 'CVT':
                    o[a] |= src
            if c is not None:
                o[c] = o.get(c, 0) | src
            return o
        return {d: TOUT}, lire
    if b in ('MOVSS', 'MOVSD') and n == 2 and (d is not None or r[1] is not None):
        return ({d: TOUT}, lambda v: {}) if d is not None else ({}, lambda v: {r[1]: bas})
    if b in ('UCOMISS', 'COMISS', 'UCOMISD', 'COMISD') or b in ('CVTTSS2SI', 'CVTSS2SI', 'CVTTSD2SI', 'CVTSD2SI'):
        m = 1 if 'SS' in b[-4:] or 'SS2' in b else 3
        return {}, lambda v: {x: m for x in r if x is not None}
    if b in ('MOVAPS', 'MOVUPS', 'MOVDQA', 'MOVDQU', 'MOVAPD', 'MOVUPD') and d is not None and r[1] is not None:
        return {d: TOUT}, lambda v: {r[1]: v.get(d, 0) & TOUT_XMM}
    if b == 'MOVD' and d is None:
        return {}, lambda v: {r[1]: 1}
    if b in ('PERMILPS', 'PSHUFD') and n == 3 and ins.op_kind(2) == OpKind.IMMEDIATE8 and d is not None and r[1] is not None:
        imm = ins.immediate(2)
        return {d: TOUT}, lambda v: {r[1]: sum({1 << ((imm >> (2 * i)) & 3) for i in range(4) if v.get(d, 0) >> i & 1})}
    if b == 'INSERTPS' and r[2] is not None:
        imm = ins.immediate(3)

        def lire(v, a=r[1], c=r[2]):
            o = {a: v.get(d, 0) & TOUT_XMM & ~(1 << (imm >> 4 & 3)) & ~(imm & 15)}
            o[c] = o.get(c, 0) | 1 << (imm >> 6 & 3)
            return o
        return {d: TOUT}, lire
    return ecrits, lambda v: lus


def vie_voies(ins_list, suiv):
    v = [voies(i) for i in ins_list]
    ouvrir = lambda x: {r: x >> (8 * r) & 0xFF for r in range(16) if x >> (8 * r) & 0xFF}  # noqa: E731
    fermer = lambda d: sum(m << (8 * r) for r, m in d.items())  # noqa: E731
    tue = [fermer(t) for t, _ in v]
    arguments = fermer({r: TOUT_XMM for r in range(8)})
    apres = en_arriere(len(ins_list), suiv, lambda k, x: fermer(v[k][1](ouvrir(x))), lambda k: tue[k],
                       fermer({0: TOUT, 1: TOUT}), lambda x: arguments, (1 << 128) - 1)
    return [ouvrir(x) for x in apres]


R_SCAL = re.compile(r'^(\s*)r\.(f32|f64)\[0\] = (.*);$')


def alleger_scalaire(ins, lignes):
    """Une opération scalaire dont les voies hautes sont mortes : le résultat seul, sans insertion."""
    t = []
    fait = False
    for l in lignes:
        if 'X64Vec r = xv_load(' in l and base(ins) in ('MOVSS', 'MOVSD'):
            m = re.fullmatch(r'(\s*)X64Vec r = xv_load\((.*), ([48])\);', l)
            if not m:
                return None
            ty, ch = ('float', 'f32') if m[3] == '4' else ('double', 'f64')
            t.append(f'{m[1]}X64Vec r; memset(&r, 0, sizeof(r));')
            t.append(f'{m[1]}/*SC{ch}*/ r.{ch}[0] = *(const {ty}*)({m[2]});')
            fait = True
            continue
        l = l.replace('X64Vec r = a;', 'X64Vec r; memset(&r, 0, sizeof(r));')
        m = R_SCAL.match(l)
        if m:
            l = f'{m[1]}/*SC{m[2]}*/ r.{m[2]}[0] = {m[3]};'
            fait = True
        t.append(l)
    return t if fait else None


# ---- ymm en deux moitiés ----
class Refus(Exception):
    pass


class Moitie(Op):
    def __init__(self, rc, ins, haut, imm=None):
        super().__init__(rc, ins)
        self.haut, self.width, self.fixe = haut, 128, False
        if self.mem_size == 32:
            self.mem_size = 16
        if imm is not None:
            self.imm = imm

    def vidx(self, i):
        x = super().vidx(i)
        return None if x is None else x + 16 * self.haut

    def addr(self, i):
        a = super().addr(i)
        if not self.haut or self.fixe:
            return a
        m = re.fullmatch(r'X64_ADDR\((.*), (0x[0-9a-f]+)\)', a)
        if not m:
            raise Refus(a)
        return f'X64_ADDR({m[1]} + 0x10ULL, {m[2]})'


DECALE = {'BLENDPS': 4, 'BLENDPD': 2, 'SHUFPD': 2, 'PERMILPD': 2}
PAR_VOIE = {k + s for k in ('ADD', 'SUB', 'MUL', 'DIV', 'MIN', 'MAX', 'AND', 'OR', 'XOR', 'ANDN', 'SQRT', 'CMP', 'BLENDV', 'BLEND', 'UNPCKL', 'UNPCKH', 'SHUF',
                            'PERMIL', 'ROUND', 'MOVA', 'MOVU', 'ADDSUB', 'HADD', 'HSUB') for s in ('PS', 'PD')} | \
    {'RCPPS', 'RSQRTPS', 'MOVDQU', 'MOVDQA', 'MOVSHDUP', 'MOVSLDUP', 'MOVDDUP', 'DPPS', 'CVTDQ2PS', 'CVTPS2DQ', 'CVTTPS2DQ', 'LDDQU', 'MOVNTPS', 'MOVNTDQ', 'MOVNTPD'}


def copie(d, s):
    return ['{', f'    X64Vec r = ctx->vec[{s}];', f'    ctx->vec[{d}] = r;', '}']


def zero(d):
    return ['{', '    X64Vec r; memset(&r, 0, sizeof(r));', f'    ctx->vec[{d}] = r;', '}']


def traduire_ymm(rec, ins):
    b = base(ins)
    if b == 'ZEROUPPER':
        return ['/* vzeroupper */']
    r = [vreg(ins, i) for i in range(ins.op_count)]
    if b in PAR_VOIE:
        fn = HANDLERS.get(ins.mnemonic)
        if fn is None:
            raise Refus(nom(ins))
        bas = Moitie(rec, ins, 0)
        haut = Moitie(rec, ins, 1, bas.imm >> DECALE[b] if b in DECALE and ins.op_count == (3 if b == 'PERMILPD' else 4) else None)
        # une voie haute ne lit que des voies hautes : l'ordre ne compte pas
        return fn(bas) + fn(haut)
    if b in ('BROADCASTSS', 'BROADCASTF128'):
        o = [Moitie(rec, ins, h) for h in (0, 1)]
        o[1].fixe = True
        if b == 'BROADCASTSS':
            return simd.h_broadcastss(o[0]) + simd.h_broadcastss(o[1])
        return ['{', f'    X64Vec r = {o[0].src(1, 16)};', f'    ctx->vec[{r[0]}] = r;', f'    ctx->vec[{r[0] + 16}] = r;', '}']
    if b == 'INSERTF128':
        cote = ins.immediate(3) & 1
        o = Moitie(rec, ins, 1)
        o.fixe = True
        src = f'ctx->vec[{r[2]}]' if r[2] is not None else o.src(2, 16)
        met = ['{', f'    X64Vec r = {src};', f'    ctx->vec[{r[0] + 16 * cote}] = r;', '}']
        # la moitié qui vient du registre haut passe d'abord : l'autre ne peut plus l'écraser
        return met + copie(r[0], r[1]) if cote else copie(r[0] + 16, r[1] + 16) + met
    if b == 'EXTRACTF128':
        s = r[1] + 16 * (ins.immediate(2) & 1)
        if r[0] is not None:
            return copie(r[0], s) + zero(r[0] + 16)
        o = Moitie(rec, ins, 0)
        return ['{', f'    X64Vec r = ctx->vec[{s}];', f'    xv_store({o.addr(0)}, &r, 16);', '}']
    if b == 'CVTPH2PS':
        o = Moitie(rec, ins, 0)
        o.fixe = True
        s = o.src(1, 16)
        t = []
        for h in (1, 0):
            t += ['{', f'    X64Vec a = {s}; X64Vec r; memset(&r, 0, sizeof(r));'] + \
                 [f'    r.f32[{i}] = xv_demi(a.u16[{i + 4 * h}]);' for i in range(4)] + [f'    ctx->vec[{r[0] + 16 * h}] = r;', '}']
        return t
    if b == 'PERM2F128' and r[2] is not None:
        k = ins.immediate(3)
        s = [r[2 if k >> 4 * h & 2 else 1] + 16 * (k >> 4 * h & 1) for h in (0, 1)]
        if not k & 0x88:
            return ['{', f'    X64Vec a = ctx->vec[{s[0]}]; X64Vec b = ctx->vec[{s[1]}];', f'    ctx->vec[{r[0]}] = a;', f'    ctx->vec[{r[0] + 16}] = b;', '}']
    if b == 'CVTPD2PS' and r[1] is not None:
        return ['{', f'    X64Vec a = ctx->vec[{r[1]}]; X64Vec b = ctx->vec[{r[1] + 16}]; X64Vec r; memset(&r, 0, sizeof(r));',
                '    r.f32[0] = (float)a.f64[0]; r.f32[1] = (float)a.f64[1]; r.f32[2] = (float)b.f64[0]; r.f32[3] = (float)b.f64[1];',
                f'    ctx->vec[{r[0]}] = r;', '}'] + zero(r[0] + 16)
    raise Refus(nom(ins))


# ---- trois formes que promote_regs.py ne savait pas mettre dans un registre : la fonction entière restait en mémoire ----
def movhlps_mem(op):
    if not op.is_mem(op.ops[0]):
        return simd.h_movhlps_mem(op)
    moitie = 1 if 'MOVH' in op.name else 0
    return ['{', f'    X64Vec a = ctx->vec[{op.vidx(op.ops[1])}]; X64Vec r; memset(&r, 0, sizeof(r));', f'    r.u64[0] = a.u64[{moitie}];',
            f'    xv_store({op.addr(op.ops[0])}, &r, 8);', '}']


def permilps_variable(op):
    if len(op.ops) == 2 or op.width != 128:
        return simd_ajouts.permilps(op)
    return block(op, ['/*PV*/ r.u32[0] = a.u32[0] + b.u32[0];'], op.src(op.ops[1]), op.src(op.ops[2]))


def palignr(op):
    a, b = op.binary_srcs()
    s = [('b', i) if i < 16 else ('a', i - 16) if i < 32 else None for i in range(op.imm, op.imm + 16)]
    return block(op, [f'r.u8[{i}] = {x[0]}.u8[{x[1]}];' for i, x in enumerate(s) if x], a, b)


def melange(op, voies):
    """blendps, blendpd, pblendw : partir de la source qui donne le plus de voies, et en insérer le moins possible."""
    a, b = op.binary_srcs()
    n = op.lanes('u32')
    de_b = [i for i in range(n) if voies >> i & 1]
    if len(de_b) * 2 > n:
        a, b, de_b = b, a, [i for i in range(n) if i not in de_b]
    return block(op, [f'r.u32[{i}] = b.u32[{i}];' for i in de_b], a, b, seed='a')


def blendps(op):
    return melange(op, op.imm & (1 << op.lanes('u32')) - 1)


def blendpd(op):
    return melange(op, sum(3 << 2 * i for i in range(op.lanes('u64')) if op.imm >> i & 1))


def pblendw(op):
    paires = [op.imm >> 2 * i & 3 for i in range(4)]
    if op.width != 128 or any(p in (1, 2) for p in paires):
        return simd_ajouts.pblendw(op)
    return melange(op, sum(1 << i for i, p in enumerate(paires) if p))


def insertps(op):
    imm = op.imm
    s, d, zeros = 0 if op.is_mem(op.ops[2]) else (imm >> 6) & 3, (imm >> 4) & 3, imm & 15
    a, b = op.src(op.ops[1]), op.src(op.ops[2], 4)
    c = [] if (a == b and s == d) or zeros >> d & 1 else [f"r.u32[{d}] = b.u32[{s}];"]
    if bin(zeros).count('1') > 1:
        c.append(f"/*ZM{zeros:X}*/ r.u32[0] = 0;")
    else:
        c += [f"r.u32[{i}] = 0;" for i in range(4) if zeros >> i & 1]
    return block(op, c, a, b, seed='a')


def movmskps(op):
    if op.width != 128:
        return simd.h_movmsk(op)
    return ['{', f'    X64Vec a = ctx->vec[{op.vidx(op.ops[1])}];', '    ' + op.rc.set_reg_expr(op.reg(op.ops[0]), 'xv_signes(a.u32[0])'), '}']


for _n, _f in (('BLENDPS', blendps), ('BLENDPD', blendpd), ('PBLENDW', pblendw), ('MOVMSKPS', movmskps), ('INSERTPS', insertps), ('MOVHPS', movhlps_mem), ('MOVLPS', movhlps_mem), ('MOVHPD', movhlps_mem), ('MOVLPD', movhlps_mem),
               ('PERMILPS', permilps_variable), ('PALIGNR', palignr)):
    for _p in ('', 'V'):
        if hasattr(Mnemonic, _p + _n):
            HANDLERS[getattr(Mnemonic, _p + _n)] = _f


def est_ymm(ins):
    return base(ins) in ('ZEROUPPER', 'INSERTF128', 'EXTRACTF128') or \
        any(ins.op_kind(i) == OpKind.REGISTER and ins.op_register(i) in YMM for i in range(ins.op_count))


# ---- retouches sur le C final ----
UNE = re.compile(r'(xv_u32 r = )__builtin_shuffle\((\w+), (\(xv_u32\)\{(\d), \4, \4, \4\})\);')


def finir(t):
    t = re.sub(r'/\*ZM([0-9A-F])\*/ r\[0\] = 0;', lambda m: 'r = r & (xv_u32){' + ', '.join('0' if int(m[1], 16) >> i & 1 else '~0u' for i in range(4)) + '};', t)
    # en flottants, gcc sait fondre la recopie d'une voie dans la multiplication qui suit
    t = UNE.sub(r'\1(xv_u32)__builtin_shuffle((xv_f32)\2, \3);', t)
    # les threads du jeu tournent avec les dénormaux à zéro : le matériel fait déjà ce que xv_daz4 ajoutait
    t = t.replace('xv_rsqrt4(a)', 'xv_rsqrt4_fz(a)').replace('xv_rcp4(a)', 'xv_rcp4_fz(a)')
    t = re.sub(r'xv_fcmp\((XV_f32\()', r'xv_fcmp32(\1', t)
    t = t.replace('xv_signes(XV_u32(a)[0])', 'xv_signes(a)').replace('xv_signes(a[0])', 'xv_signes(a)').replace('xv_signes(a.u32[0])', 'xv_signes(*(xv_u32 *)&a)')
    return re.sub(r'\bxv_ld\((.*), 4\)', r'xv_ld4(\1)', t)


# ---- une fonction ----
def traduire(rec, code, fn, options=('drapeaux', 'scalaire', 'ymm')):
    ins_list = get_function_instructions(code, fn)
    index, suiv = suivants(ins_list)
    n = len(ins_list)
    rec.current_func_ips = set(index)
    rec.current_func_calls = sorted(i.ip for i in ins_list if i.flow_control in (FlowControl.CALL, FlowControl.INDIRECT_CALL))
    a_ymm = 'ymm' in options and any(est_ymm(i) for i in ins_list)
    vie = vie_voies(ins_list, suiv) if 'scalaire' in options or a_ymm else None
    cons, prod, decl = fusions(rec, ins_list, suiv) if 'drapeaux' in options else ({}, {}, [])
    texte = []
    for k, ins in enumerate(ins_list):
        if a_ymm and est_ymm(ins):
            try:
                c = traduire_ymm(rec, ins)
            except Refus as x:
                STATS['ymm_refus'] += 1
                print('ymm non découpé', hex(fn), x)
                return traduire(rec, code, fn, tuple(o for o in options if o != 'ymm'))
            STATS['ymm'] += 1
        else:
            c = rec.translate_instruction(ins)
            c = c if isinstance(c, list) else [c] if c else []
            d = vreg(ins, 0)
            if 'scalaire' in options and d is not None and nom(ins).startswith('V') and (base(ins) in SCALAIRES or base(ins) in ('MOVSS', 'MOVSD')):
                bas = 3 if base(ins).endswith('SD') else 1
                if not vie[k].get(d, 0) & ~bas:
                    a = alleger_scalaire(ins, c)
                    if a:
                        c = a
                        STATS['scalaires'] += 1
            if a_ymm and d is not None and nom(ins).startswith('V') and vie[k].get(d, 0) & 0xF0 and voies(ins)[0].get(d):
                c = c + zero(d + 16)
        texte.append(c)
    prets = {j for j, (avant, _, _) in prod.items() if not avant or any(re.match(rf'\s*uint{avant[0]}_t op2 = ', l) for l in texte[j])}
    for k, conds in list(cons.items()):
        if conds['producteur'] not in prets:
            del cons[k]
            continue
        c = appliquer_condition(texte[k], conds)
        if c is None:
            del cons[k]
        else:
            texte[k] = c
    STATS['conditions'] += len(cons)
    # les drapeaux qui restent lus par la voie ordinaire
    bits = lambda f: sum(1 << i for i, x in enumerate(('of', 'sf', 'zf', 'af', 'cf', 'pf')) if x in f)  # noqa: E731
    noms = lambda b: frozenset(x for i, x in enumerate(('of', 'sf', 'zf', 'af', 'cf', 'pf')) if b >> i & 1)  # noqa: E731
    lus = [0 if k in cons else bits(flag_set(i.rflags_read)) for k, i in enumerate(ins_list)]
    # « repe » avec rcx nul laisse les drapeaux d'avant
    ecrits = [0 if i.has_repe_prefix or i.has_repne_prefix else bits(flag_set(i.rflags_modified)) for i in ins_list]
    vivants = en_arriere(n, suiv, lambda k, v: lus[k], lambda k: ecrits[k], 0, lambda v: 0, 63)
    lignes = [f'void f_0x{fn:x}(X64Ctx *ctx) {{'] + ['    ' + x for x in decl] + [f'L_0x{fn:x}:']
    for k, ins in enumerate(ins_list):
        c = texte[k]
        if k in prets:
            avant, a_, b_ = prod[k]
            STATS['fusions'] += 1
            if avant:  # juste après la lecture des opérandes, pour ne pas lire la mémoire deux fois
                i = next(i for i, l in enumerate(c) if re.match(rf'\s*uint{avant[0]}_t op2 = ', l))
                c = c[:i + 1] + ['    ' + avant[1]] + c[i + 1:]
            else:
                mort = not vivants[k]
                r = []
                for l in c:
                    m = re.fullmatch(r'(\s*)xv_ucomi\(ctx, (.*), (.*)\);', l)
                    if m:
                        r.append(f'{m[1]}{a_} = {m[2]}; {b_} = {m[3]};')
                        if mort:
                            continue
                    r.append(l)
                c = r
        if c:
            dead = noms(ecrits[k]) - noms(vivants[k]) - set(FLAG_REF_RE.findall('\n'.join(c)))
            c = [strip_dead_flags(l, dead) for l in c]
        if ins.ip != fn:
            lignes.append(f'L_0x{ins.ip:x}:')
        lignes.extend('    ' + l for l in c)
        nxt = ins.ip + ins.len
        if ins.flow_control in FALLS_THROUGH and (k + 1 == n or ins_list[k + 1].ip != nxt):
            lignes.append(f'    goto L_0x{nxt:x};' if nxt in rec.current_func_ips else '    return;')
    lignes.append('}\n')
    return '\n'.join(lignes)
