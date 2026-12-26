// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>
#include <time.h>
typedef struct { uint32_t numer, denom; } mach_timebase_info_data_t;
static inline int mach_timebase_info(mach_timebase_info_data_t *t) { t->numer = t->denom = 1; return 0; }
static inline uint64_t mach_absolute_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static inline int mach_wait_until(uint64_t d) {
    const uint64_t h = mach_absolute_time();
    if (d > h) nanosleep(&(struct timespec){(time_t)((d - h) / 1000000000ull), (long)((d - h) % 1000000000ull)}, 0);
    return 0;
}
