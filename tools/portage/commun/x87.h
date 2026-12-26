// SPDX-License-Identifier: GPL-2.0-or-later
// x87 pour instructions.py : la pile est GuestContext.fpu_stack, en double.
#ifndef PORTAGE_X87_H
#define PORTAGE_X87_H
#include <math.h>
#include "x64ctx.h"
static inline double *x87_st(X64Ctx *ctx, int i) { return &ctx->fpu_stack[(ctx->fpu_top + i) & 7]; }
static inline void x87_empiler(X64Ctx *ctx, double v) { fpu_push(ctx, v); }
static inline void x87_depiler(X64Ctx *ctx) { ctx->fpu_top = (ctx->fpu_top + 1) & 7; }
static inline void x87_echanger(X64Ctx *ctx, int i) { const double v = *x87_st(ctx, 0); *x87_st(ctx, 0) = *x87_st(ctx, i); *x87_st(ctx, i) = v; }
static inline double x87_echelle(double a, double b) { return b != b ? b : ldexp(a, b > 99999 ? 99999 : b < -99999 ? -99999 : (int)trunc(b)); }
#define X87_ACCES(nom, type, conv) \
    static inline double x87_lire_##nom(uint64_t p) { type v; memcpy(&v, (void *)p, sizeof v); return (double)v; } \
    static inline void x87_ecrire_##nom(uint64_t p, double d) { const type v = conv; memcpy((void *)p, &v, sizeof v); }
X87_ACCES(f32, float, (float)d)
X87_ACCES(f64, double, d)
X87_ACCES(i16, int16_t, d >= -32768.0 && d < 32768.0 ? (int16_t)d : INT16_MIN)
X87_ACCES(i32, int32_t, d >= -2147483648.0 && d < 2147483648.0 ? (int32_t)d : INT32_MIN)
X87_ACCES(i64, int64_t, fpu_to_i64(d))
static inline double x87_lire_f80(uint64_t p) { return fpu_f80_to_double((const uint8_t *)p); }
static inline void x87_ecrire_f80(uint64_t p, double d) { fpu_double_to_f80(d, (uint8_t *)p); }
static inline void x87_fnstenv(X64Ctx *ctx, uint64_t p) {
    const uint32_t e[7] = {0xffff0000u | ctx->fpu_cw, 0xffff0000u | (ctx->fpu_sw & ~0x3800u) | (uint32_t)ctx->fpu_top << 11, 0xffffffffu};
    memcpy((void *)p, e, 28);
}
static inline void x87_fldenv(X64Ctx *ctx, uint64_t p) {
    const uint32_t *e = (const uint32_t *)p;
    ctx->fpu_cw = (uint16_t)e[0]; ctx->fpu_sw = (uint16_t)e[1]; ctx->fpu_top = e[1] >> 11 & 7;
}
static inline void x87_fxsave(X64Ctx *ctx, uint64_t p) {
    memset((void *)p, 0, 512);
    *(uint16_t *)p = ctx->fpu_cw; *(uint32_t *)(p + 24) = ctx->mxcsr;
}

typedef struct { uint64_t indice; X64Vec masque; uint8_t cf, zf, sf, of; } X64Chaine;
X64Chaine x64_pcmpistr_16(const void *a, const void *b, int imm);
#define x64_pcmpistr(a, b, imm) x64_pcmpistr_16(&(a), &(b), imm)
#endif
