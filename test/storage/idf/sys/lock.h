// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// The tests have only one thread.
typedef int _lock_t;
#define _lock_close(lock) ((void)0)
#define _lock_acquire(lock) ((void)0)
#define _lock_release(lock) ((void)0)
