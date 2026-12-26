// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
typedef void *removefile_state_t;
#define REMOVEFILE_RECURSIVE 1
#define removefile_state_alloc() ((removefile_state_t)0)
#define removefile_state_free(s) ((void)(s))
int removefile(const char *, removefile_state_t, int);
