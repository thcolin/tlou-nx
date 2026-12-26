# SPDX-License-Identifier: GPL-2.0-or-later
"""Instructions que seul le portage rencontre : x87 (printf de libc), chaînes SSE4.2, drapeaux empilés.

La pile x87 est celle de GuestContext, en double comme dans PS4Recomp ; commun/x87.h fait le calcul."""
from iced_x86 import Mnemonic, OpKind, Register
import simd
from simd import HANDLERS, block, loop
from simd_ajouts import _r

M = {getattr(Mnemonic, k): k for k in dir(Mnemonic) if not k.startswith('_')}
ST = {getattr(Register, f'ST{i}'): i for i in range(8)}


def taille(ins):
    from iced_x86 import MemorySize
    n = {getattr(MemorySize, k): k for k in dir(MemorySize) if not k.startswith('_')}[ins.memory_size]
    return {'FLOAT32': 'f32', 'FLOAT64': 'f64', 'FLOAT80': 'f80', 'INT16': 'i16', 'INT32': 'i32', 'INT64': 'i64'}.get(n, n)


ARITH = {'FADD': 'a + b', 'FMUL': 'a * b', 'FSUB': 'a - b', 'FSUBR': 'b - a', 'FDIV': 'a / b', 'FDIVR': 'b / a'}
COND = {'FCMOVB': 'ctx->cf', 'FCMOVE': 'ctx->zf', 'FCMOVBE': '(ctx->cf | ctx->zf)', 'FCMOVU': 'ctx->pf', 'FCMOVNB': '!ctx->cf',
        'FCMOVNE': '!ctx->zf', 'FCMOVNBE': '!(ctx->cf | ctx->zf)', 'FCMOVNU': '!ctx->pf'}


def traduire(rec, ins):
    """Lignes de C, ou None si l'instruction n'est pas d'ici."""
    m = M[ins.mnemonic]
    mem = next((i for i in range(ins.op_count) if ins.op_kind(i) == OpKind.MEMORY), None)
    ad = f'(uint64_t)({rec.mem_addr_expr(ins, mem)})' if mem is not None else None
    st = [ST.get(ins.op_register(i)) if ins.op_kind(i) == OpKind.REGISTER else None for i in range(ins.op_count)]
    if m in ('WAIT', 'FNCLEX', 'FNOP'):
        return ['/* ' + m + ' */']
    if m == 'FLD':
        return [f'x87_empiler(ctx, x87_lire_{taille(ins)}({ad}));' if ad else f'x87_empiler(ctx, *x87_st(ctx, {st[-1]}));']
    if m == 'FILD':
        return [f'x87_empiler(ctx, x87_lire_{taille(ins)}({ad}));']
    if m in ('FLDZ', 'FLD1', 'FLDPI', 'FLDLN2', 'FLDLG2', 'FLDL2E', 'FLDL2T'):
        v = {'FLDZ': '0.0', 'FLD1': '1.0', 'FLDPI': 'M_PI', 'FLDLN2': 'M_LN2', 'FLDLG2': '0.30102999566398119521', 'FLDL2E': 'M_LOG2E',
             'FLDL2T': '3.32192809488736234787'}[m]
        return [f'x87_empiler(ctx, {v});']
    if m in ('FST', 'FSTP'):
        l = [f'x87_ecrire_{taille(ins)}({ad}, *x87_st(ctx, 0));' if ad else f'*x87_st(ctx, {st[0]}) = *x87_st(ctx, 0);']
        return l + (['x87_depiler(ctx);'] if m == 'FSTP' else [])
    if m in ('FIST', 'FISTP', 'FISTTP'):
        v = 'trunc(*x87_st(ctx, 0))' if m == 'FISTTP' else 'fpu_round_cw(ctx->fpu_cw, *x87_st(ctx, 0))'
        return [f'x87_ecrire_{taille(ins)}({ad}, {v});'] + (['x87_depiler(ctx);'] if m != 'FIST' else [])
    if m == 'FXCH':
        return [f'x87_echanger(ctx, {[x for x in st if x][0] if any(st) else 1});']
    if m in ('FUCOMI', 'FUCOMIP', 'FCOMI', 'FCOMIP'):
        i = st[-1]
        l = ['{', f'    const double a = *x87_st(ctx, 0), b = *x87_st(ctx, {i});', '    ctx->pf = a != a || b != b;',
             '    ctx->zf = !(a < b) && !(a > b);', '    ctx->cf = !(a >= b);', '    ctx->of = 0;', '    ctx->sf = 0;', '    ctx->af = 0;', '}']
        return l + (['x87_depiler(ctx);'] if m.endswith('P') else [])
    if m in COND:
        return [f'if ({COND[m]}) *x87_st(ctx, 0) = *x87_st(ctx, {st[-1]});']
    if m in ('FCHS', 'FABS', 'FSQRT', 'FRNDINT', 'FSCALE'):
        e = {'FCHS': '-a', 'FABS': 'fabs(a)', 'FSQRT': 'sqrt(a)', 'FRNDINT': 'fpu_round_cw(ctx->fpu_cw, a)',
             'FSCALE': 'x87_echelle(a, *x87_st(ctx, 1))'}[m]
        return [f'{{ const double a = *x87_st(ctx, 0); *x87_st(ctx, 0) = {e}; }}']
    p = m[:-1] if m.endswith('P') and m[:-1] in ARITH else m
    if p in ARITH:
        if ad:
            d, b = 0, f'x87_lire_{taille(ins)}({ad})'
        else:
            d, s = (st[0], st[1]) if ins.op_count == 2 else (st[0], 0)
            b = f'*x87_st(ctx, {s})'
        l = [f'{{ const double a = *x87_st(ctx, {d}), b = {b}; *x87_st(ctx, {d}) = {ARITH[p]}; }}']
        return l + (['x87_depiler(ctx);'] if p != m else [])
    if m in ('FNSTCW', 'FSTCW'):
        return [f'*(uint16_t*)({ad}) = ctx->fpu_cw;']
    if m == 'FLDCW':
        return [f'ctx->fpu_cw = *(uint16_t*)({ad});']
    if m in ('FNSTENV', 'FLDENV', 'FXSAVE'):
        return [f'x87_{m.lower()}(ctx, {ad});']
    if m == 'PUSHFQ':
        return ['{ const uint64_t v = 0x202 | ctx->cf | ctx->pf << 2 | ctx->af << 4 | ctx->zf << 6 | ctx->sf << 7 | ctx->of << 11;'
                ' ctx->rsp -= 8; *(uint64_t*)(X64_HOTE(ctx->rsp)) = v; }']
    if m in ('LDMXCSR', 'VLDMXCSR'):
        return [f'x64_ldmxcsr(ctx, *(uint32_t*)({ad}));']
    if m in ('STMXCSR', 'VSTMXCSR'):
        return [f'*(uint32_t*)({ad}) = ctx->mxcsr;']
    if m == 'FNSTSW':
        v = '((ctx->fpu_sw & ~0x3800u) | (uint32_t)ctx->fpu_top << 11)'
        return [f'*(uint16_t*)({ad}) = (uint16_t){v};' if ad else f'ctx->rax = (ctx->rax & ~0xffffull) | {v};']
    if m in ('FPREM', 'FPREM1'):
        f = 'fmod' if m == 'FPREM' else 'remainder'
        return [f'*x87_st(ctx, 0) = {f}(*x87_st(ctx, 0), *x87_st(ctx, 1)); ctx->fpu_sw &= ~0x400;']
    if m == 'FXTRACT':
        return ['{ const double a = *x87_st(ctx, 0), e = logb(a); *x87_st(ctx, 0) = e; x87_empiler(ctx, a == 0 || a - a != 0 ? a : scalbn(a, -(int)e)); }']
    if m == 'LAHF':
        return ['ctx->rax = (ctx->rax & ~0xff00ull) | (uint64_t)(2 | ctx->cf | ctx->pf << 2 | ctx->af << 4 | ctx->zf << 6 | ctx->sf << 7) << 8;']
    if m == 'SAHF':
        return ['{', '    const uint32_t v = (uint32_t)(ctx->rax >> 8);', '    ctx->cf = v & 1;', '    ctx->pf = v >> 2 & 1;', '    ctx->af = v >> 4 & 1;',
                '    ctx->zf = v >> 6 & 1;', '    ctx->sf = v >> 7 & 1;', '}']
    if m[:4] in ('LODS', 'STOS') and (m == 'STOSW' or not (ins.has_rep_prefix or ins.has_repne_prefix)):  # DF toujours nul, comme le veut l'ABI
        n = {'B': 1, 'W': 2, 'D': 4, 'Q': 8}[m[4]]
        r = getattr(Register, {1: 'AL', 2: 'AX', 4: 'EAX', 8: 'RAX'}[n])
        if m[0] == 'L':
            return ['{', f'    const uint{8 * n}_t v = *(uint{8 * n}_t*)(X64_HOTE(ctx->rsi));', '    ' + rec.set_reg_expr(r, 'v', 8 * n), f'    ctx->rsi += {n};', '}']
        l = [f'*(uint{8 * n}_t*)(X64_HOTE(ctx->rdi)) = {rec.get_reg_expr(r)};', f'ctx->rdi += {n};']
        return ['while (ctx->rcx) {', *l, 'ctx->rcx -= 1;', '}'] if ins.has_rep_prefix else l
    if m in ('CMPSB', 'CMPSQ') and ins.has_repe_prefix:
        n, ty = (1, 'uint8_t') if m == 'CMPSB' else (8, 'uint64_t')
        s = 8 * n - 1
        return ['while (ctx->rcx) {', f'    const {ty} a = *({ty}*)(X64_HOTE(ctx->rsi)), b = *({ty}*)(X64_HOTE(ctx->rdi)), d = a - b;',
                f'    ctx->rsi += {n};', f'    ctx->rdi += {n};', '    ctx->rcx -= 1;', '    ctx->zf = a == b;', '    ctx->cf = a < b;',
                f'    ctx->sf = d >> {s};', f'    ctx->of = ((a ^ b) & (a ^ d)) >> {s} & 1;', '    ctx->pf = x64_compute_pf((uint8_t)d);',
                '    if (a != b) break;', '}']
    if m in ('SHLD', 'SHRD') and ad is None and rec.get_reg_expr(ins.op_register(0)) and ins.op_kind(2) == OpKind.REGISTER:
        from iced_x86 import RegisterInfo
        w = 8 * RegisterInfo(ins.op_register(0)).size
        if w in (32, 64):
            d, s = (f'(uint{w}_t)({rec.get_reg_expr(ins.op_register(i), w)})' for i in (0, 1))
            a, b = ('<<', '>>') if m == 'SHLD' else ('>>', '<<')
            return ['{', f'    const uint{w}_t d = {d}, s = {s}; const uint32_t c = (uint32_t)(ctx->rcx) & {w - 1};',
                    '    if (c) { ' + rec.set_reg_expr(ins.op_register(0), f'(uint{w}_t)(d {a} c | s {b} ({w} - c))', w) + ' }', '}']
    return None


def pcmpistr(op):
    a, b = op.src(op.ops[0]), op.src(op.ops[1])
    sens = 'STRM' if op.name.endswith('STRM') else 'STRI'
    l = ['{', f'    X64Vec a = {a}; X64Vec b = {b};', f'    const X64Chaine c = x64_pcmpistr(a, b, {op.imm});', '    ctx->cf = c.cf;', '    ctx->zf = c.zf;',
         '    ctx->sf = c.sf;', '    ctx->of = c.of;', '    ctx->af = 0;', '    ctx->pf = 0;']
    return l + (['    ctx->rcx = c.indice;', '}'] if sens == 'STRI' else ['    ctx->vec[0] = c.masque;', '}'])


def pmaxuw(op):
    a, b = op.binary_srcs()
    return block(op, loop(op.lanes('u16'), 'r.u16[i] = a.u16[i] > b.u16[i] ? a.u16[i] : b.u16[i];'), a, b)


def perm2f128(op):
    a, b = op.src(op.ops[1]), op.src(op.ops[2])
    v = lambda k: '0' if k & 8 else None  # noqa: E731
    l = []
    for h in (0, 1):
        k = op.imm >> 4 * h & 15
        for i in (0, 1):
            l.append(f"r.u64[{2 * h + i}] = {v(k) or ('b' if k & 2 else 'a') + f'.u64[{2 * (k & 1) + i}]'};")
    return block(op, l, a, b)


def packusdw(op):
    a, b = op.binary_srcs()
    s = '{0}.s32[i] < 0 ? 0 : {0}.s32[i] > 65535 ? 65535 : (uint16_t){0}.s32[i]'
    return block(op, loop(4, f"r.u16[i] = {s.format('a')}; r.u16[i + 4] = {s.format('b')};"), a, b)


_r(packusdw, 'PACKUSDW')
_r(pcmpistr, 'PCMPISTRI', 'PCMPISTRM')
_r(pmaxuw, 'PMAXUW')
_r(perm2f128, 'PERM2F128')
