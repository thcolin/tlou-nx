// void entrer_ps4recomp(X64Ctx *ctx, void *fonction, uint64_t base)
// Registres du jeu dans la version PS4Recomp : voir le contrat en tête de trampoline_arm64.s.
.text
.p2align 2
.globl _entrer_ps4recomp
_entrer_ps4recomp:
    stp x29, x30, [sp, #-192]!
    mov x29, sp
    stp x19, x20, [sp, #16]
    stp x21, x22, [sp, #32]
    stp x23, x24, [sp, #48]
    stp x25, x26, [sp, #64]
    stp x27, x28, [sp, #80]
    stp d8, d9, [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    mrs x9, fpcr
    stp x0, x9, [sp, #160]
    orr x9, x9, #0x1000000
    msr fpcr, x9
    mov x16, x1
    mov x28, x2
    ldr x27, [x0, #CTX_FS]
    add x1, x0, #CTX_VEC
    ldp q0, q16, [x1], #32
    ldp q1, q17, [x1], #32
    ldp q2, q18, [x1], #32
    ldp q3, q19, [x1], #32
    ldp q4, q20, [x1], #32
    ldp q5, q21, [x1], #32
    ldp q6, q22, [x1], #32
    ldp q7, q23, [x1], #32
    ldp q8, q24, [x1], #32
    ldp q9, q25, [x1], #32
    ldp q10, q26, [x1], #32
    ldp q11, q27, [x1], #32
    ldp q12, q28, [x1], #32
    ldp q13, q29, [x1], #32
    ldp q14, q30, [x1], #32
    ldp q15, q31, [x1], #32
    ldp x19, x21, [x0, #0]
    ldp x22, x20, [x0, #16]
    ldp x26, x25, [x0, #32]
    ldp x23, x24, [x0, #48]
    ldp x8, x9, [x0, #64]
    ldp x10, x11, [x0, #80]
    ldp x12, x13, [x0, #96]
    ldp x14, x15, [x0, #112]
    blr x16
    ldr x0, [x29, #160]
    stp x19, x21, [x0, #0]
    stp x22, x20, [x0, #16]
    stp x26, x25, [x0, #32]
    add x1, x0, #CTX_VEC
    str q0, [x1]
    str q1, [x1, #32]
    ldr x9, [x29, #168]
    msr fpcr, x9
    mov sp, x29
    ldp x19, x20, [sp, #16]
    ldp x21, x22, [sp, #32]
    ldp x23, x24, [sp, #48]
    ldp x25, x26, [sp, #64]
    ldp x27, x28, [sp, #80]
    ldp d8, d9, [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    ldp x29, x30, [sp], #192
    ret
