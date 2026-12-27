/* SPDX-License-Identifier: BSD-3-Clause - stub, see linux/kernel.h */
#ifndef _H2_STUB_SPINLOCK_H_
#define _H2_STUB_SPINLOCK_H_
#include <linux/kernel.h>
#include <linux/lockdep.h>
/*
 * The rwlock_t hammer2_spin is, which the kernel gives through this
 * header: include/linux/rwlock.h at v7.4, rwlock_init() at :20, the calls
 * at :73-79 and :114-115.  Functions here where they are macros there.
 */
typedef struct { long opaque; struct lockdep_map dep_map; } rwlock_t;
void rwlock_init(rwlock_t *lock);
void write_lock(rwlock_t *lock);
void write_lock_nested(rwlock_t *lock, int subclass);
void write_unlock(rwlock_t *lock);
void read_lock(rwlock_t *lock);
void read_unlock(rwlock_t *lock);
/* The lock nobody takes shared: include/linux/spinlock.h at v7.4. */
typedef struct { long opaque; struct lockdep_map dep_map; } spinlock_t;
void spin_lock_init(spinlock_t *lock);
void spin_lock(spinlock_t *lock);
void spin_unlock(spinlock_t *lock);
/* include/linux/rcupdate.h:844 and :875 at v7.4. */
void rcu_read_lock(void);
void rcu_read_unlock(void);
#endif
