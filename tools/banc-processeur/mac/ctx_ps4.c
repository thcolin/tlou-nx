// Le contexte que les shims de PS4Recomp cherchent dans le TCB. À part : ses types ne se mélangent pas à ceux d'OlympusPort.
#include "recomp_runtime.h"
void *banc_ctx_ps4(uint8_t *base, uint64_t fs) {
    GuestContext *c = calloc(1, sizeof *c);
    c->mem_base = base; c->mem_size = 0x20000000000ull; c->fs_base = fs; c->mxcsr = 0x9fc0; c->process_ctx = c;
    return c;
}
