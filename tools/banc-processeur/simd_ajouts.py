"""Instructions que The Last of Us utilise et que x64recomp ne connaît pas (God of War III s'en passait)."""
from iced_x86 import Mnemonic
import simd
from simd import HANDLERS, block, loop, per_lane


def permilps(op):
    if len(op.ops) == 2:
        imm = op.imm
        body = per_lane(op, lambda l: [f"r.u32[{l*4+i}] = a.u32[{l*4 + ((imm >> (2*i)) & 3)}];" for i in range(4)])
        return block(op, body, op.src(op.ops[1]))
    return block(op, loop(op.lanes('u32'), "r.u32[i] = a.u32[(i & ~3) + (b.u32[i] & 3)];"), op.src(op.ops[1]), op.src(op.ops[2]))


def pblendw(op):
    a, b = op.binary_srcs()
    return block(op, [f"r.u16[{i}] = b.u16[{i}];" for i in range(op.lanes('u16')) if op.imm >> (i & 7) & 1], a, b, seed='a')


def blendpd(op):
    a, b = op.binary_srcs()
    return block(op, [f"r.u64[{i}] = b.u64[{i}];" for i in range(op.lanes('u64')) if op.imm >> i & 1], a, b, seed='a')


def dpps(op):
    a, b = op.binary_srcs()

    def voie(l):
        t = [f"a.f32[{l*4+i}] * b.f32[{l*4+i}]" if op.imm >> (4 + i) & 1 else "0.0f" for i in range(4)]
        return [f"/*DP{op.imm:02X}*/ {{ const float s = ({t[0]} + {t[1]}) + ({t[2]} + {t[3]}); " +
                " ".join(f"r.f32[{l*4+i}] = {'s' if op.imm >> i & 1 else '0.0f'};" for i in range(4)) + " }"]
    return block(op, per_lane(op, voie), a, b)


def ptest(op):
    a, b = op.src(op.ops[0]), op.src(op.ops[1])
    n = op.lanes('u64')
    z = " | ".join(f"(a.u64[{i}] & b.u64[{i}])" for i in range(n))
    c = " | ".join(f"(~a.u64[{i}] & b.u64[{i}])" for i in range(n))
    return ["{", f"    X64Vec a = {a}; X64Vec b = {b};", f"    ctx->zf = (({z}) == 0);", f"    ctx->cf = (({c}) == 0);",
            "    ctx->of = 0;", "    ctx->sf = 0;", "    ctx->pf = 0;", "}"]


def packuswb(op):
    a, b = op.binary_srcs()
    return block(op, per_lane(op, lambda l: [f"r.u8[{l*16+i}] = xv_satu8(a.s16[{l*8+i}]); r.u8[{l*16+8+i}] = xv_satu8(b.s16[{l*8+i}]);" for i in range(8)]), a, b)


def psadbw(op):
    a, b = op.binary_srcs()
    t = lambda o: " + ".join(f"(uint32_t)abs((int)a.u8[{o+i}] - (int)b.u8[{o+i}])" for i in range(8))  # noqa: E731
    return block(op, [f"r.u64[{i}] = {t(i*8)};" for i in range(op.lanes('u64'))], a, b)


def addsubps(op):
    a, b = op.binary_srcs()
    return block(op, [f"r.f32[{i}] = a.f32[{i}] {'+' if i & 1 else '-'} b.f32[{i}];" for i in range(op.lanes('f32'))], a, b)


def cvtph2ps(op):
    n = op.lanes('f32')
    return block(op, loop(n, "r.f32[i] = xv_demi(a.u16[i]);"), op.src(op.ops[1], n * 2))


def _r(fn, *noms):
    for n in noms:
        for p in ('', 'V'):
            if hasattr(Mnemonic, p + n):
                HANDLERS[getattr(Mnemonic, p + n)] = fn


_r(permilps, 'PERMILPS'); _r(pblendw, 'PBLENDW'); _r(blendpd, 'BLENDPD'); _r(dpps, 'DPPS'); _r(ptest, 'PTEST')  # noqa: E702
_r(packuswb, 'PACKUSWB'); _r(psadbw, 'PSADBW'); _r(addsubps, 'ADDSUBPS'); _r(cvtph2ps, 'CVTPH2PS')  # noqa: E702
_r(simd.h_mov_full, 'LDDQU', 'MOVNTPS', 'MOVNTDQ', 'MOVNTDQA')

SIMPLES = {'PAUSE': 'x64_pause(ctx);', 'LFENCE': '__asm__ volatile("dmb ishld" ::: "memory");', 'SFENCE': '__asm__ volatile("dmb ishst" ::: "memory");',
           'RDTSC': '{ const uint64_t tsc = x64_tsc(); ctx->rax = (uint32_t)tsc; ctx->rdx = tsc >> 32; }'}
