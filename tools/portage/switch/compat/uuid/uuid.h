// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <switch/kernel/random.h>
typedef unsigned char uuid_t[16];
static inline void uuid_generate(uuid_t u) { randomGet(u, 16); u[6] = (unsigned char)((u[6] & 15) | 64); u[8] = (unsigned char)((u[8] & 63) | 128); }
