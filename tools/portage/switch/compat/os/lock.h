// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <pthread.h>
typedef pthread_mutex_t os_unfair_lock;
#define OS_UNFAIR_LOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define os_unfair_lock_lock(l) pthread_mutex_lock(l)
#define os_unfair_lock_unlock(l) pthread_mutex_unlock(l)
