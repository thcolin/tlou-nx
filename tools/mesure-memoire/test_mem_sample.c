/* Vérifie le relevé ajouté par ps4recomp-mem-sample.patch sur des pages écrites connues.
 * cc -DSRC='"<PS4Recomp>/pkg/runtime/kernel/memory/ps4_direct_mem.c"' -I<PS4Recomp>/pkg/runtime/... */
#include SRC
#include <assert.h>

int main(void) {
    uint64_t v[4];
    dm_phys_init();
    assert(g_phys_base);
    const uint64_t mib = 1 << 20;
    mem_sample_range(g_phys_base, 64 * mib, v);
    assert(v[0] == 0 && v[1] == 0 && v[2] == 0 && v[3] == 0);
    memset(g_phys_base + 8 * mib, 1, 3 * mib);
    memset(g_phys_base + 32 * mib, 0, 4 * mib);
    mem_sample_range(g_phys_base, 64 * mib, v);
    printf("touched=%llu nonzero=%llu touched2m=%llu nonzero2m=%llu\n", v[0] / mib, v[1] / mib, v[2] / mib, v[3] / mib);
    assert(v[0] == 7 * mib && v[1] == 3 * mib && v[2] == 8 * mib && v[3] == 4 * mib);
    mem_sample_range(g_phys_base, 64 * mib, v);
    assert(v[0] == 7 * mib);
    puts("ok");
    return 0;
}
