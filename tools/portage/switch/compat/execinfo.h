// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
static inline int backtrace(void **p, int n) { (void)p; (void)n; return 0; }
static inline void backtrace_symbols_fd(void *const *p, int n, int f) { (void)p; (void)n; (void)f; }
