/* SPDX-License-Identifier: BSD-3-Clause */
/*-
 * Copyright (c) 2026 James Manring <james_manring@yahoo.com>
 * Copyright (c) 2022-2023 Tomohiro Kusumi <tkusumi@netbsd.org>
 * Copyright (c) 2011-2022 The DragonFly Project.  All rights reserved.
 *
 * This code is derived from software contributed to The DragonFly Project
 * by Matthew Dillon <dillon@dragonflybsd.org>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 * 3. Neither the name of The DragonFly Project nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific, prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE
 * COPYRIGHT HOLDERS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY OR CONSEQUENTIAL DAMAGES (INCLUDING,
 * BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED
 * AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT
 * OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#ifndef _FS_HAMMER2_OS_H_
#define _FS_HAMMER2_OS_H_

#include <linux/version.h>
#include <linux/errno.h>
#include <linux/kernel.h>
#include <linux/pagemap.h>
#include <linux/backing-dev.h>	/* wb_stat, for the write reserve */
#include <linux/slab.h>
#include <linux/list_lru.h>	/* Linux: hammer2_chain_keepable() */
#include <linux/shrinker.h>
#include <linux/swap.h>	/* folio_mark_accessed() */
#include <linux/rwsem.h>
#include <linux/lockdep.h>
#include <linux/atomic.h>
#include <linux/wait.h>
#include <linux/jiffies.h>	/* Linux: the exclusive waiter's patience */
#include <linux/wait_bit.h>	/* Linux: tsleep and wakeup, on the var pool */
#include <linux/sched.h>
#include <linux/sched/signal.h>
#include <linux/sched/mm.h>	/* memalloc_nofs_save, for the lock scope */
#include <linux/string.h>
#include <linux/blkdev.h>
#include <linux/fadvise.h>	/* Linux: POSIX_FADV_WILLNEED */
#include <linux/fs.h>	/* Linux: kernel_read, kernel_write, the cluster transport */
#include <linux/file.h>	/* Linux: fget, fput, the transport descriptor */
#include <linux/net.h>	/* Linux: sock_from_file, kernel_sock_shutdown */
#include <linux/utsname.h>	/* Linux: the node name hammer2_iocom.c labels its peer with */
#include <linux/delay.h>	/* Linux: before ssleep() is renamed below */
#include <linux/key.h>		/* Linux: key_serial_t, for the link's handshake */
#include <net/handshake.h>	/* Linux: the link's TLS handshake upcall */
#include <net/inet_connection_sock.h>	/* Linux: inet_csk_has_ulp, at the intake */
#include <net/tls.h>		/* Linux: a TLS link's records that are not data */
#include <net/tls_prot.h>

#include "hammer2_compat.h"

/*
 * The floor is the kernel of record, one tree: what this port is built,
 * tested and measured against, pinned as KERNEL_REF in
 * script/test-syntax.sh and moved when a release ships.  There is no
 * conditional compilation on the kernel version anywhere in the tree.
 * The floor was 6.15, the release BLK_MAX_BLOCK_SIZE arrived in, with
 * four guards spanning the releases above it, until the first compile at
 * 6.15 cost a day for a kernel nobody here runs; doc/README.porting.md
 * records the move.
 */
#define LINUX_HAMMER2_FLOOR	KERNEL_VERSION(7, 4, 0)
#if LINUX_VERSION_CODE < LINUX_HAMMER2_FLOOR
#error "HAMMER2 requires Linux 7.4 or newer"
#endif

#define print_backtrace()	dump_stack()

#ifdef HAMMER2_INVARIANTS
#define HFMT	"%s(%s|%d): "
#define HARGS	__func__, current->comm, task_pid_nr(current)
#else
#define HFMT	"%s: "
#define HARGS	__func__
#endif

/*
 * THE MODULE NAME IS CARRIED HERE, NOT BY pr_fmt.  Linux's native answer
 * is a `#define pr_fmt` at the top of every .c file, before the first
 * kernel header, since <linux/printk.h> supplies an empty one when it
 * finds none.  That is unavailable to this port for the files that do
 * most of the logging: they are carried byte-for-byte and adding a line
 * to them is the edit the whole tree exists to avoid.  Measured
 * 2026-08-26 with only hammer2_io.c carrying the define: five carried
 * files hold every other call site and printed to dmesg with no module
 * name at all, which is the one thing a filesystem's log lines must have.
 *
 * So the name goes in the macro, which is this port's own.  It reaches
 * every file including the carried ones, there is one copy of it, and no
 * .c file has to remember anything.
 */
/*
 * Linux: RATE LIMITED, because the carried core reports per-object and a
 * full volume has as many objects as it has inodes.  Measured on a 2 GiB
 * volume filled to ENOSPC: hammer2_chain_create_indirect() and
 * hammer2_inode_chain_ins() report a line each per inode that cannot be
 * inserted, and 120 of them landed inside a 220-line window of one run.
 * Nothing bounds that but the inode count.  The limit is per call site,
 * which is what printk's own ratelimit state gives, so a message printed
 * once at mount is untouched and a flood is suppressed; the suppression
 * itself is reported by the printk layer, so a reader is told what was
 * dropped rather than shown a quiet log.  58 files under fs/ in the
 * kernel of record limit their printks the same way.  It is not exact
 * below the burst: on a call site's first use the state is set up under
 * a trylock, and a second CPU that loses it returns "suppressed"
 * (lib/ratelimit.c, ___ratelimit()), which dropped one of two cluster
 * link refusals made at once on two devices.
 */
#define hprintf(X, ...)	pr_info_ratelimited(KBUILD_MODNAME ": " HFMT X,	\
			    HARGS, ## __VA_ARGS__)
/*
 * Linux: the same line, never limited, for an event a privileged caller
 * bounds, one per call: each cluster link intake's outcome, which is the
 * only place an operator learns why a link did not come up.  A link's
 * end in hammer2_remote.c is the same class, one per link, and prints
 * through pr_warn unlimited for the same reason.
 */
#define hprintf_each(X, ...)	pr_info(KBUILD_MODNAME ": " HFMT X,	\
				    HARGS, ## __VA_ARGS__)
/*
 * hpanic carries the name for a different reason: panic() is not a pr_*
 * macro and takes its format verbatim, so it would not read a pr_fmt even
 * where one exists.  One token of divergence from the three BSD ports.
 */
/*
 * Linux: the three BSD ports call panic() here.  On Linux that takes the
 * machine down for one filesystem's corruption, which no in-tree
 * filesystem does by default: ext4, xfs and btrfs shut the filesystem
 * down and leave the machine up.  Here hpanic prints, marks the device
 * in error and returns, and every call site in the carried core has a
 * way out after it, marked XXX in place: a function that returns an
 * error or a pointer sets the error and returns, a void one returns or
 * breaks out to its end.  Under HAMMER2_INVARIANTS it is BUG() after
 * the message, the KKASSERT shape a developer wants for an invariant
 * on state the code just computed.
 *
 * Once the device is in error hammer2_io_putblk() refuses the dirty
 * mark, so a chain modified after the fault, by this task on its way
 * out or by any other, never reaches the media; ->sync_fs reports EIO;
 * and the write entries refuse with EIO as ip->pmp->rdonly refuses with
 * EROFS.  The mark is module-wide because the macro has no device in
 * scope; every mount on the machine stops writing, where the BSD ports
 * take the machine.  Measured: script/hpanic-contain.sh.
 */
extern int hammer2_device_error;	/* Linux */
#ifdef HAMMER2_INVARIANTS
#define hpanic(X, ...)	do {						\
	pr_emerg(KBUILD_MODNAME ": " HFMT X, HARGS, ## __VA_ARGS__);	\
	WRITE_ONCE(hammer2_device_error, 1);				\
	BUG();								\
} while (0)
#else
#define hpanic(X, ...)	do {						\
	pr_emerg(KBUILD_MODNAME ": " HFMT X, HARGS, ## __VA_ARGS__);	\
	WRITE_ONCE(hammer2_device_error, 1);				\
	WARN_ONCE(1, KBUILD_MODNAME ": device in error, see the message above\n"); \
} while (0)
#endif

#ifdef HAMMER2_INVARIANTS
#define debug_hprintf	hprintf
#else
#define debug_hprintf(X, ...)	do {} while (0)
#endif

/*
 * Linux: EVERY LOCK INITIALIZER HERE IS A MACRO WITH A STATIC KEY, the way
 * the kernel's own init_rwsem() and mutex_init() are.  Lockdep classes a
 * lock by the key its initializer was compiled with, so an inline
 * function initializing every hammer2_lk_t from one line put the mount
 * list lock, each PFS's own locks and the device locks in one class, and
 * an order between two of them read as one lock taken in two orders.
 * Measured: the first report after the chain locks were classed was a
 * false cycle between hammer2_mntlk and a lock of a PFS's.  With a key
 * per call site each core initializer is its own class, named by the
 * string the core already passes.
 */

/* hammer2_lk is lockmgr(9) in DragonFly. Every use in the core is exclusive. */
typedef struct rw_semaphore hammer2_lk_t;

#define hammer2_lk_init(p, s)						\
	do {								\
		static struct lock_class_key __key;			\
		__init_rwsem((p), (s), &__key);				\
	} while (0)

static inline void
hammer2_lk_ex(hammer2_lk_t *p)
{
	down_write(p);
}

/*
 * Linux: the try form, for the takers that must not block on hammer2_mntlk:
 * the module's own threads and work items, which an unmount stops while
 * holding that lock.  Nonzero on success, as down_write_trylock() is.
 */
static inline int
hammer2_lk_tryex(hammer2_lk_t *p)
{
	return (down_write_trylock(p));
}

static inline void
hammer2_lk_unlock(hammer2_lk_t *p)
{
	up_write(p);
}

static inline void
hammer2_lk_destroy(hammer2_lk_t *p __always_unused)
{
}

#ifdef HAMMER2_INVARIANTS
#define hammer2_lk_assert_ex(p)		rwsem_assert_held_write(p)
/* Linux: about the caller, see hammer2_mtx_assert_unlocked() */
#define hammer2_lk_assert_unlocked(p)	lockdep_assert_not_held(p)
#else
#define hammer2_lk_assert_ex(p)		do {} while (0)
#define hammer2_lk_assert_unlocked(p)	do {} while (0)
#endif

/*
 * hammer2_lkc is the condition variable half of DragonFly tsleep/wakeup.
 * FreeBSD uses an int as a sleep address; Linux needs a real wait queue.
 */
typedef wait_queue_head_t hammer2_lkc_t;

static inline void
hammer2_lkc_init(hammer2_lkc_t *c, const char *s __always_unused)
{
	init_waitqueue_head(c);
}

static inline void
hammer2_lkc_destroy(hammer2_lkc_t *c __always_unused)
{
}

static inline void
hammer2_lkc_wakeup(hammer2_lkc_t *c)
{
	wake_up(c);
}

/*
 * Not wait_event(), which does not drop a caller's lock. The tsleep
 * contract is to enqueue first, then unlock, then schedule; enqueuing
 * after the unlock loses a wakeup that lands in between.
 *
 * TASK_IDLE, as tsleep() below: no caller passes PCATCH, each goes round
 * until its condition holds, and an interruptible sleep returns at once to a
 * task with a signal pending, which then spins on the lock its waker needs.
 */
static inline int
hammer2_lkc_sleep(hammer2_lkc_t *c, hammer2_lk_t *p,
    const char *s __always_unused, int timo)
{
	DEFINE_WAIT(wait);
	long remain;

	prepare_to_wait(c, &wait, TASK_IDLE);
	up_write(p);
	remain = schedule_timeout(timo ? timo : MAX_SCHEDULE_TIMEOUT);
	finish_wait(c, &wait);
	down_write(p);

	return ((timo && remain == 0) ? -ETIMEDOUT : 0);
}

/*
 * lockmgr(9) under its DragonFly name, for kern_dmsg.c, which is carried
 * from sys/kern and names its lock as DragonFly does rather than through
 * hammer2_lk.  Every use is exclusive.  lksleep() is tsleep() with the
 * lock dropped across the sleep, on the same var-waitqueue pool wakeup()
 * wakes: enqueue, unlock, schedule, relock, the order hammer2_lkc_sleep()
 * keeps and for the same reason.  The kernel defines no struct lock.
 */
struct lock {
	hammer2_lk_t	lk;
};
#define LK_EXCLUSIVE	0x00000002
#define LK_RELEASE	0x00000006

/* A lockdep class per call site, which the macro form of hammer2_lk_init gives. */
#define lockinit(l, name, timo, flags)	hammer2_lk_init(&(l)->lk, (name))

/* Linux */
static inline void
lockuninit(struct lock *l)
{
	hammer2_lk_destroy(&l->lk);
}

/* Linux */
static inline void
lockmgr(struct lock *l, unsigned int flags)
{
	if (flags == LK_EXCLUSIVE)
		hammer2_lk_ex(&l->lk);
	else if (flags == LK_RELEASE)
		hammer2_lk_unlock(&l->lk);
	else
		WARN_ONCE(1, "hammer2: lockmgr flags %x not carried\n", flags);
}

/* Linux */
static inline int
lksleep(const void *ident, struct lock *l, int flags,
    const char *wmesg __always_unused, int timo)
{
	void *chan = (void *)(uintptr_t)ident;
	struct wait_queue_head *wq = __var_waitqueue(chan);
	struct wait_bit_queue_entry wbq;
	long left = timo ? timo : MAX_SCHEDULE_TIMEOUT;

	WARN_ON_ONCE(flags != 0);
	init_wait_var_entry(&wbq, chan, 0);
	prepare_to_wait_event(wq, &wbq.wq_entry, TASK_IDLE);
	hammer2_lk_unlock(&l->lk);
	left = schedule_timeout(left);
	finish_wait(wq, &wbq.wq_entry);
	hammer2_lk_ex(&l->lk);
	return ((timo && left == 0) ? EWOULDBLOCK : 0);
}

/*
 * The errno fp_read() and fp_write() report.  Linux's names are not
 * DragonFly's and one of them has no userspace meaning at all:
 * ERESTARTSYS is 512, above the range a system call returns, and it is
 * what a blocking socket read produces when a signal interrupts it, which
 * for the cluster transport's read thread is kthread_stop().  Mapping it
 * to EINTR gives the caller a restart it can recognise, which is what the
 * same event is called everywhere the caller can branch on it.
 *
 * Every other errno passes through unchanged.  The argument arrives as
 * kernel_read()'s return, which is negative, and the result is the
 * positive form the core's convention uses.
 */
/* Linux */
static inline int
hammer2_fp_errno(long n)
{
	int e = (int)-n;

	return (e == ERESTARTSYS ? EINTR : e);
}

/*
 * thread_t and curthread, DragonFly's names for a thread and the calling
 * one, over Linux's task_struct.  The cache-coherency machine stores one
 * in a CST to record the exclusive holder and compares it to tell a
 * recursive acquisition from a competing one; nothing in this port
 * dereferences it, so the comparison is the pointer identity that
 * current already gives.
 *
 * The bare name thread_t is what the carried header uses, so that is the
 * name declared; hammer2_thread_t is a different thing, DragonFly's own
 * wrapper for a sync thread, and is not this.
 */
/* Linux */
typedef struct task_struct *thread_t;
#define curthread	current

/*
 * hammer2_mtx is DragonFly's mtx (sys/mutex.h, kern_mutex.c), carried as
 * a primitive of the shim's own rather than mapped onto a rw_semaphore:
 * a lock word in DragonFly's layout, the exclusive bit over a count that
 * is the shared holders or the exclusive holder's depth, an owner, and
 * one wait queue where DragonFly keeps its link lists.  The core asks
 * three things of this lock that a rw_semaphore does not promise, and
 * each was once patched onto the semaphore separately: the exclusive
 * holder may lock again and the count carries the depth (__mtx_lock_ex);
 * a shared holder may lock shared again whatever is queued, one add on
 * the word (mtx_lock_sh_again); and the sole shared holder may become
 * the exclusive holder ahead of any queued exclusive request in one
 * compare and swap, a refusal leaving the hold as it was
 * (_mtx_upgrade_try), which hammer2_chain_unlock() loops on and the
 * parent-then-child order of hammer2_chain_lookup() depends on.
 * Exclusive requests have priority over shared ones, as there: a shared
 * acquire waits while an exclusive request is queued.  FreeBSD's sx and
 * NetBSD's rwlock give their ports the same promises natively.
 * mtx_chain_link_ex() there hands the released lock to the longest queued
 * exclusive request.  Here a running task may take it ahead of a waiter
 * being woken, which concurrent creators need: refusing it from a waiter's
 * first loss on halved eight creators' rate.  A waiter still refused after
 * HAMMER2_MTX_PATIENCE sets hungry, and until it has the lock no other new
 * exclusive request takes it, the wait the kernel's rwsem allows before its
 * handoff (RWSEM_WAIT_TIMEOUT).  Without it a task that lets go and asks at
 * once could keep a queued one out for as long as it ran.
 *
 * A request refused by an exclusive holder that is on a CPU spins, as the
 * kernel's mutex does (mutex_spin_on_owner()): most holds here are shorter
 * than a sleep and a wake.  Past that, waiters of both kinds sleep on the
 * one queue.  The last release of either kind wakes every shared waiter
 * and one exclusive waiter, since a second would only find the lock taken,
 * and it wakes them all while one is hungry, since any other is refused.
 * The queue is touched only when it is active, behind the barrier
 * waitqueue_active() asks for against the waiter's own.  The acquiring
 * compare and swap is an acquire and the releasing store a release, as in
 * the kernel's own locks.
 *
 * Lockdep sees a sleeping lock with the class its initializer's static
 * key gives it, reclassed per chain level in hammer2_vfsops.c; the
 * holder's exclusive re-acquire is one hold and is not reported, a
 * shared re-acquire is reported as a recursive read.
 */
#define HAMMER2_MTX_EXCLUSIVE	0x80000000u	/* DragonFly: MTX_EXCLUSIVE */
#define HAMMER2_MTX_MASK	0x0FFFFFFFu	/* DragonFly: MTX_MASK */
#define HAMMER2_MTX_PATIENCE	DIV_ROUND_UP(HZ, 250)	/* Linux: 4 ms */

struct hammer2_mtx {
	atomic_t lock;			/* DragonFly's mtx_lock */
	atomic_t exwait;		/* queued exclusive requests, MTX_EXWANTED */
	atomic_t hungry;		/* those out of patience */
	struct task_struct *owner;	/* exclusive holder, or NULL */
	wait_queue_head_t wq;
	unsigned int level;		/* lockdep nesting level, see below */
	int recurse;			/* hammer2_mtx_init_recurse() */
#ifdef CONFIG_DEBUG_LOCK_ALLOC
	struct lockdep_map dep_map;
#endif
};

typedef struct hammer2_mtx hammer2_mtx_t;

#ifdef CONFIG_DEBUG_LOCK_ALLOC
#define hammer2_mtx_dep_init(p, s, k)					\
	lockdep_init_map_wait(&(p)->dep_map, (s), (k), 0, LD_WAIT_SLEEP)
#define hammer2_mtx_acquire(p, sub, try)				\
	lock_acquire_exclusive(&(p)->dep_map, (sub), (try), NULL, _RET_IP_)
#define hammer2_mtx_acquire_read(p, try)				\
	lock_acquire_shared(&(p)->dep_map, 0, (try), NULL, _RET_IP_)
#define hammer2_mtx_acquire_read_again(p)				\
	lock_acquire_shared_recursive(&(p)->dep_map, 0, 0, NULL, _RET_IP_)
#define hammer2_mtx_release(p)	lock_release(&(p)->dep_map, _RET_IP_)
#else
#define hammer2_mtx_dep_init(p, s, k)		((void)(p), (void)(s), (void)(k))
#define hammer2_mtx_acquire(p, sub, try)	((void)(p), (void)(sub), (void)(try))
#define hammer2_mtx_acquire_read(p, try)	((void)(p), (void)(try))
#define hammer2_mtx_acquire_read_again(p)	((void)(p))
#define hammer2_mtx_release(p)			((void)(p))
#endif

static inline void
__hammer2_mtx_init(hammer2_mtx_t *p, const char *s, struct lock_class_key *k)
{
	memset(p, 0, sizeof(*p));
	init_waitqueue_head(&p->wq);
	hammer2_mtx_dep_init(p, s, k);
}

#define hammer2_mtx_init(p, s)						\
	do {								\
		static struct lock_class_key __key;			\
		__hammer2_mtx_init((p), (s), &__key);			\
	} while (0)

/*
 * HOW THIS PORT'S LOCKS ARE DESCRIBED TO LOCKDEP.  A chain lock's class is
 * its blockref's type and keybits and its nesting level, set by
 * hammer2_chain_lockdep_class() when the core initializes it under the
 * name "h2ch" and again by hammer2_chain_lockdep_nest() where
 * hammer2_chain_get() first knows the parent.  keybits strictly
 * decreases from parent to child, so that orders every indirect and
 * freemap level, on media this port has written since 1.0.21; an indirect
 * block an earlier hammer2_chain_create_indirect() made at its parent's
 * keybits is one class taken twice under its parent, which lockdep
 * reports, on every descent and not only the seek's, while the read
 * itself is sound.  The type separates volume, freemap, inode, dirent
 * and data from each other.  What neither carries is the depth of an
 * inode chain under another inode chain, a directory above its entry, so
 * each chain also carries a level, the parent's plus one when the parent
 * is an inode, in the VFS's own notation for i_rwsem.  Lockdep's
 * subclasses would hold a level up to eight and a directory tree is
 * deeper than that, so the level is part of the class, one registered
 * key per (type, keybits, level) made as the tree is walked, and every
 * ordinary acquire is at subclass 0.  Four acquisitions sit outside
 * that, three of chain locks and one of a core lock, the last at
 * hammer2_spin_ex_nested() below.  A chain deleted from its parent and
 * held across the acquisition
 * of the parent it is about to be inserted under, the rename XOP's move
 * of a directory entry, has its held acquisition moved to the last
 * subclass by hammer2_chain_lockdep_detached(); nothing else can reach a
 * detached chain, so that order is safe.  hammer2_chain_create_indirect()
 * locks the children it moves under the new block while a flush holds
 * one of their siblings, same class, which lockdep reads as one lock
 * taken twice; the parent is held exclusively there, so no other holder
 * of a sibling can be waiting on this one, and the moved children are
 * locked with HAMMER2_RESOLVE_SIBLING at subclass 1.  The new indirect
 * block's own first lock there, and a chain's first lock in
 * hammer2_chain_create(), record no order at all, through
 * HAMMER2_RESOLVE_FRESH and hammer2_mtx_ex_fresh(): the chain is
 * unreachable until it is inserted, and an inode chain the insert holds
 * detached while the block is made would otherwise read as the reverse
 * of the flush's parent-then-child.  The core spinlock in a chain is
 * taken child before parent, which upstream states as its rule, and its
 * class carries the same level.  An inode lock is classed at its
 * chain's level.  A remote element's proxy chains are a tree of their
 * own, classed apart at their level on the peer by
 * hammer2_chain_lockdep_remote().  Every other lock initializer in this file takes a
 * static key per call site, as init_rwsem() and mutex_init() do, so no
 * two of the core's locks share a class by accident.
 *
 * Every step of that was measured on the installed DragonFly root, 28210
 * paths, under CONFIG_PROVE_LOCKING, and doc/README.status.md records
 * the report each step removed.  With all of them lockdep stays enabled
 * through mount, the full walk, two thousand file reads and unmount;
 * the level in the class was measured on a Nix closure, where the
 * subclass ceiling had turned lockdep off in the second minute.
 */

/*
 * The recursive variant.  DragonFly's mtx lets its exclusive holder lock
 * again, counting the depth (kern_mutex.c, __mtx_lock_ex), and the
 * FreeBSD port keeps that with SX_RECURSE on the two locks the core
 * initializes this way, the chain lock and the inode lock.  A Linux
 * rw_semaphore blocks its own holder, so the wrapper keeps the count:
 * hammer2_mtx_ex() by the owner increments depth and touches nothing
 * else, and hammer2_mtx_unlock() releases the rwsem only at depth zero.
 * Lockdep is told nothing about the inner acquires, which is exact, since
 * they are the one hold.  The path that needs it is hammer2_chain_lookup()
 * returning the inode chain itself, locked again, for a DIRECTDATA inode,
 * which the first buffered write to a small file reached under
 * hammer2_assign_physical() and deadlocked on.  Reads through that branch
 * arrive with LOCKAGAIN and are credited by hammer2_mtx_sh_again()
 * instead; see there.  The shared side does not recurse under an
 * exclusive hold, on DragonFly either.  A lock initialized with
 * hammer2_mtx_init() that recurses is a defect, which sx without
 * SX_RECURSE would panic on; here it warns once and is admitted, since
 * the alternative is the hang above.
 */
/*
 * Linux: the lockdep class and level of a chain lock and the level of an
 * inode lock.  Defined in hammer2_vfsops.c, where the structs are
 * complete, and called by the core where each lock is initialized or
 * first placed under its parent, the marked lines in hammer2_chain.c and
 * hammer2_inode.c.  All of them compile to nothing without CONFIG_LOCKDEP.
 */
#ifdef CONFIG_LOCKDEP
void hammer2_chain_lockdep_class(hammer2_mtx_t *);
void hammer2_chain_lockdep_nest(hammer2_mtx_t *, hammer2_mtx_t *);
void hammer2_chain_lockdep_remote(hammer2_mtx_t *, unsigned int);
void hammer2_inode_lockdep_level(hammer2_mtx_t *, const hammer2_mtx_t *);
void hammer2_inode_lockdep_nest(hammer2_mtx_t *);
void hammer2_inode_lockdep_nest_under(hammer2_mtx_t *, const hammer2_mtx_t *);
void hammer2_chain_lockdep_detached(hammer2_mtx_t *);
#else
static inline void
hammer2_chain_lockdep_class(hammer2_mtx_t *p)
{
}

static inline void
hammer2_chain_lockdep_nest(hammer2_mtx_t *child, hammer2_mtx_t *parent)
{
}

static inline void
hammer2_chain_lockdep_remote(hammer2_mtx_t *p, unsigned int level)
{
}

static inline void
hammer2_inode_lockdep_level(hammer2_mtx_t *p, const hammer2_mtx_t *chain)
{
}

static inline void
hammer2_inode_lockdep_nest(hammer2_mtx_t *p)
{
}

static inline void
hammer2_inode_lockdep_nest_under(hammer2_mtx_t *p,
    const hammer2_mtx_t *parent)
{
}

static inline void
hammer2_chain_lockdep_detached(hammer2_mtx_t *p)
{
}
#endif

static inline void
__hammer2_mtx_init_recurse(hammer2_mtx_t *p, const char *s,
    struct lock_class_key *k)
{
	__hammer2_mtx_init(p, s, k);
	p->recurse = 1;
}

#define hammer2_mtx_init_recurse(p, s)					\
	do {								\
		static struct lock_class_key __key;			\
		__hammer2_mtx_init_recurse((p), (s), &__key);		\
	} while (0)

static inline int
hammer2_mtx_owned(hammer2_mtx_t *p)
{
	return (READ_ONCE(p->owner) == current);
}

/*
 * Linux: a task holding any HAMMER2 lock is in a NOFS scope. Reclaim
 * evicts inodes under the inode lock class, so an allocation that may
 * enter filesystem reclaim while an inode or chain lock is held is an
 * inversion, and a real one: the flush holds the evicted inode's lock
 * and wants the holder's. lockdep reported it three ways on a
 * hundred-thousand-file tree, an XOP allocated under the directory's
 * lock, the VFS allocating an inode under it, and readdir faulting a
 * user page under it, and the last is not an allocation this module
 * makes. GFP_NOFS at the sites cannot reach that one; the scope can.
 * ext4 and xfs need none of this because reclaim takes no lock of
 * theirs that their operations hold.
 *
 * The scope is entered on every acquire and left on every release,
 * counted per task so the release order does not matter, which the
 * memalloc_nofs_save() and restore() pair alone requires. The count
 * and the saved flag live in current->journal_info, which the kernel
 * reserves for the filesystem a task is in and this module uses for
 * nothing else: the depth in the high bits, the flag to restore in the
 * low bit.
 */
extern int hammer2_nofs_scope;	/* Linux: module parameter, the control */

static inline void
hammer2_nofs_enter(void)
{
	unsigned long v = (unsigned long)current->journal_info;

	if (!hammer2_nofs_scope)
		return;
	if (v == 0)
		v = 2 | (memalloc_nofs_save() ? 1 : 0);
	else
		v += 2;
	current->journal_info = (void *)v;
}

static inline void
hammer2_nofs_leave(void)
{
	unsigned long v = (unsigned long)current->journal_info;

	if (!hammer2_nofs_scope)
		return;
	if (WARN_ON_ONCE(v < 2))
		return;
	v -= 2;
	if (v < 2) {
		memalloc_nofs_restore((v & 1) ? PF_MEMALLOC_NOFS : 0);
		v = 0;
	}
	current->journal_info = (void *)v;
}

/* The word as DragonFly's mtx_lockrefs() reads it. */
static inline int
hammer2_mtx_refs(hammer2_mtx_t *p)
{
	return (atomic_read(&p->lock) & HAMMER2_MTX_MASK);
}

static inline int
hammer2_mtx_islocked(hammer2_mtx_t *p)
{
	return (atomic_read(&p->lock) != 0);
}

/*
 * The one queue, woken at the last release of either kind.  The full
 * barrier orders the releasing store before the queue read, against
 * prepare_to_wait()'s own on the waiter's side, which is the pairing
 * waitqueue_active() documents.
 */
static inline void
hammer2_mtx_wake(hammer2_mtx_t *p)
{
	if (!waitqueue_active(&p->wq))	/* paired with prepare_to_wait() */
		return;
	/*
	 * A waiter that turns hungry after this read tries the lock again
	 * behind its own barrier, and finds it free or finds a holder whose
	 * release reads it hungry.
	 */
	if (atomic_read(&p->hungry))
		wake_up_all(&p->wq);
	else
		wake_up(&p->wq);
}

/*
 * 0 -> EXCLUSIVE | 1, the way in for an exclusive request but an upgrade's.
 * It leaves a free lock to a hungry waiter, which the release that freed it
 * has woken.  A sleeper refused here is on the queue before it reads hungry,
 * and hungry falls before the hungry waiter's release, which wakes it.
 */
static inline int
hammer2_mtx_ex_grab(hammer2_mtx_t *p, int hungry)
{
	int c = 0;

	if (!hungry && atomic_read(&p->hungry))
		return (0);
	return (atomic_try_cmpxchg_acquire(&p->lock, &c,
	    HAMMER2_MTX_EXCLUSIVE | 1));
}

/*
 * A shared request adds one to the count while nothing exclusive holds
 * the lock and, unless quick, nothing exclusive is queued for it.  The
 * loop is against other shared requests racing on the word; a request
 * that returns 0 has seen a holder or a queued request, both of which
 * wake the queue when they are done with it.
 */
static inline int
hammer2_mtx_sh_grab(hammer2_mtx_t *p, int quick)
{
	int c = atomic_read(&p->lock);

	for (;;) {
		if (c & HAMMER2_MTX_EXCLUSIVE)
			return (0);
		if (!quick && atomic_read(&p->exwait))
			return (0);
		if (atomic_try_cmpxchg_acquire(&p->lock, &c, c + 1))
			return (1);
	}
}

/*
 * Linux: wait for the lock on the CPU while its exclusive holder is on one.
 * Non-zero with the lock held.  It gives up for a holder that sleeps, for
 * shared holders, whom nothing names, for a lock left to a hungry waiter,
 * and at until, so a spinner turns hungry when a sleeper does.  A holder
 * clears owner before it lets go, and a task_struct outlives a grace period
 * that the disabled preemption holds off, so the one read here is there to
 * look at.  No owner under the bit is a holder about to write it.
 */
static inline int
hammer2_mtx_spin(hammer2_mtx_t *p, int shared, unsigned long until)
{
	struct task_struct *owner;
	int got = 0;

	preempt_disable();
	while (!need_resched() && !time_after(jiffies, until)) {
		if ((atomic_read(&p->lock) & HAMMER2_MTX_EXCLUSIVE) == 0) {
			got = shared ? hammer2_mtx_sh_grab(p, 0) :
			    hammer2_mtx_ex_grab(p, 0);
			if (got || (atomic_read(&p->lock) &
			    HAMMER2_MTX_EXCLUSIVE) == 0)
				break;
			continue;
		}
		owner = READ_ONCE(p->owner);
		if (owner && !owner_on_cpu(owner))
			break;
		cpu_relax();
	}
	preempt_enable();
	return (got);
}

static inline void
__hammer2_mtx_ex_wait(hammer2_mtx_t *p)
{
	unsigned long until = jiffies + HAMMER2_MTX_PATIENCE;
	DEFINE_WAIT(wait);
	int hungry = 0;

	might_sleep();
	atomic_inc(&p->exwait);
	if (hammer2_mtx_spin(p, 0, until)) {
		atomic_dec(&p->exwait);
		return;
	}
	for (;;) {
		prepare_to_wait_exclusive(&p->wq, &wait, TASK_UNINTERRUPTIBLE);
		if (hammer2_mtx_ex_grab(p, hungry))
			break;
		if (!hungry && time_after(jiffies, until)) {
			hungry = 1;
			atomic_inc(&p->hungry);
			continue;	/* it may be free, refused to all but these */
		}
		schedule();
	}
	finish_wait(&p->wq, &wait);
	if (hungry)
		atomic_dec(&p->hungry);
	atomic_dec(&p->exwait);
}

/* Non-zero if the caller already holds the lock and now holds it deeper. */
static inline int
hammer2_mtx_ex_recurse(hammer2_mtx_t *p)
{
	if (!hammer2_mtx_owned(p))
		return (0);
	WARN_ON_ONCE(!p->recurse);
	WARN_ON_ONCE(hammer2_mtx_refs(p) == HAMMER2_MTX_MASK);
	atomic_inc(&p->lock);
	return (1);
}

/*
 * Linux: an exclusive acquisition at a lockdep subclass the caller
 * names, for hammer2_inode_lock4(), which takes up to four inode locks
 * in address order.  Two of them can share a class, a file and the one
 * it replaces, or two directories at one level, which lockdep would read
 * as one lock taken twice; the position in the set is the subclass
 * instead, the way lock_rename() classes the i_rwsems it takes as
 * parent, child and normal.  Positions run the same direction as levels,
 * the first lock taken lowest, so they add no order the levels do not
 * already have.  The sibling acquire in hammer2_chain_lock() is the
 * other caller, at subclass 1.
 */
static inline void
hammer2_mtx_ex_nested(hammer2_mtx_t *p, unsigned int subclass)
{
	if (hammer2_mtx_ex_recurse(p))
		return;
	hammer2_mtx_acquire(p, subclass, 0);
	if (!hammer2_mtx_ex_grab(p, 0))
		__hammer2_mtx_ex_wait(p);
	WRITE_ONCE(p->owner, current);
	hammer2_nofs_enter();
}

static inline void
hammer2_mtx_ex(hammer2_mtx_t *p)
{
	hammer2_mtx_ex_nested(p, 0);
}

/*
 * Linux: an exclusive acquisition of a lock nothing else can reach.
 * hammer2_inode_get() locks a freshly allocated inode, and
 * hammer2_pfsalloc() the root inode of a PFS not yet mounted, while the
 * caller holds the inode's chain lock, which is the reverse of the order
 * every later path uses, inode above chain.  Neither can deadlock, the
 * inode being unreachable, but lockdep records the order all the same and
 * reports the inversion at the next ordinary acquire.  A trylock records
 * no dependency, and on an unreachable lock it cannot fail; if it ever
 * does, the assumption behind this function is false, which is worth a
 * warning before falling back to the blocking acquire.
 */
static inline void
hammer2_mtx_ex_fresh(hammer2_mtx_t *p)
{
	hammer2_mtx_acquire(p, 0, 1);
	if (WARN_ON_ONCE(!hammer2_mtx_ex_grab(p, 0)))
		__hammer2_mtx_ex_wait(p);
	WRITE_ONCE(p->owner, current);
	hammer2_nofs_enter();
}

/*
 * Linux: the same unordered acquire for a lock that others can reach,
 * where waiting is expected and so is not warned about.
 * hammer2_pfsalloc() adds a cluster element to a PFS that already exists,
 * under the joining element's chain, and the PFS's root inode may be held
 * by a mount or by the PFS's sync thread.  Neither can be waiting on that
 * chain while holding the inode: every chain reached through the inode
 * belongs to an element already in the cluster, and the joining one is
 * not in it until this lock is held.
 */
static inline void
hammer2_mtx_ex_unordered(hammer2_mtx_t *p)
{
	hammer2_mtx_acquire(p, 0, 1);
	if (!hammer2_mtx_ex_grab(p, 0))
		__hammer2_mtx_ex_wait(p);
	WRITE_ONCE(p->owner, current);
	hammer2_nofs_enter();
}

static inline void
hammer2_mtx_sh(hammer2_mtx_t *p)
{
	hammer2_mtx_acquire_read(p, 0);
	if (!hammer2_mtx_sh_grab(p, 0)) {
		might_sleep();
		if (!hammer2_mtx_spin(p, 1, jiffies + HAMMER2_MTX_PATIENCE))
			wait_event(p->wq, hammer2_mtx_sh_grab(p, 0));
	}
	hammer2_nofs_enter();
}

/*
 * A shared lock taken again by a task that already holds it shared,
 * which is what HAMMER2_RESOLVE_LOCKAGAIN means: DragonFly's
 * mtx_lock_sh_again(), one add on the word past any queued exclusive
 * request, which a second ordinary shared acquire would wait behind
 * while holding what it waits for.
 */
static inline void
hammer2_mtx_sh_again(hammer2_mtx_t *p)
{
	WARN_ON_ONCE(atomic_read(&p->lock) & HAMMER2_MTX_EXCLUSIVE);
	hammer2_mtx_acquire_read_again(p);
	atomic_inc(&p->lock);
	hammer2_nofs_enter();
}

/*
 * Linux: the release is a read section of RCU to the end of its wake.  The
 * word is let go before the queue is read, and a dio, whose reference is
 * dropped under this lock, can be found unused and freed by then; it is freed
 * after a grace period (hammer2_io_free()).  What else holds one of these
 * locks is freed at its last reference, which its holder drops after this.
 */
static inline void
hammer2_mtx_unlock(hammer2_mtx_t *p)
{
	if (hammer2_mtx_owned(p)) {
		if (hammer2_mtx_refs(p) > 1) {
			atomic_dec(&p->lock);	/* the holder's own re-lock */
			return;
		}
		/*
		 * Nothing else can change the word while the exclusive bit
		 * is set, so the last release is a plain store.
		 */
		WRITE_ONCE(p->owner, NULL);
		hammer2_nofs_leave();
		hammer2_mtx_release(p);
		rcu_read_lock();
		atomic_set_release(&p->lock, 0);
		smp_mb();	/* the store before the queue read */
	} else {
		hammer2_nofs_leave();
		hammer2_mtx_release(p);
		rcu_read_lock();
		if (atomic_dec_return_release(&p->lock) != 0) {
			rcu_read_unlock();
			return;
		}
		smp_mb__after_atomic();	/* the same */
	}
	hammer2_mtx_wake(p);
	rcu_read_unlock();
}

static inline void
hammer2_mtx_destroy(hammer2_mtx_t *p)
{
	WARN_ON_ONCE(atomic_read(&p->lock) != 0);
}

/* Non-zero on failure. */
static inline int
hammer2_mtx_ex_try(hammer2_mtx_t *p)
{
	if (hammer2_mtx_ex_recurse(p))
		return (0);
	if (!hammer2_mtx_ex_grab(p, 0))
		return (1);
	hammer2_mtx_acquire(p, 0, 1);
	WRITE_ONCE(p->owner, current);
	hammer2_nofs_enter();
	return (0);
}

/* DragonFly's _mtx_lock_sh_try() refuses only a held exclusive lock. */
static inline int
hammer2_mtx_sh_try(hammer2_mtx_t *p)
{
	if (!hammer2_mtx_sh_grab(p, 1))
		return (1);
	hammer2_mtx_acquire_read(p, 1);
	hammer2_nofs_enter();
	return (0);
}

/*
 * DragonFly's _mtx_upgrade_try(): the sole shared holder becomes the
 * exclusive holder in one compare and swap, ahead of any queued
 * exclusive request, and a holder that is refused keeps what it held.
 * hammer2_chain_unlock() asks for that in a loop on the 1->0
 * transition, and the loop is only correct on a lock with that promise;
 * an upgrade that let the lock go for a moment was measured to hand a
 * parent to a queued writer that then descended into the child the
 * caller held, a cycle the core never makes.  Lockdep is told the
 * shared hold ended and an exclusive one was acquired as a trylock,
 * which records no dependency, as DragonFly's upgrade adds none.
 *
 * Non-zero on failure, the caller's shared hold untouched either way.
 */
static inline int
hammer2_mtx_upgrade_try(hammer2_mtx_t *p)
{
	int c = 1;

	if (hammer2_mtx_owned(p))
		return (0);
	if (!atomic_try_cmpxchg_acquire(&p->lock, &c,
	    HAMMER2_MTX_EXCLUSIVE | 1))
		return (1);
	WRITE_ONCE(p->owner, current);
	hammer2_mtx_release(p);
	hammer2_mtx_acquire(p, 0, 1);
	return (0);
}

/* Non-zero if the lock was held exclusively. */
static inline int
hammer2_mtx_temp_release(hammer2_mtx_t *p)
{
	int x = hammer2_mtx_owned(p);

	hammer2_mtx_unlock(p);
	return (x);
}

static inline void
hammer2_mtx_temp_restore(hammer2_mtx_t *p, int x)
{
	if (x)
		hammer2_mtx_ex(p);
	else
		hammer2_mtx_sh(p);
}

static inline int
hammer2_mtx_sleep(hammer2_lkc_t *c, hammer2_mtx_t *p,
    const char *s __always_unused, int timo)
{
	DEFINE_WAIT(wait);
	long remain;
	int x;

	prepare_to_wait(c, &wait, TASK_IDLE);
	x = hammer2_mtx_temp_release(p);
	remain = schedule_timeout(timo ? timo : MAX_SCHEDULE_TIMEOUT);
	finish_wait(c, &wait);
	hammer2_mtx_temp_restore(p, x);

	return ((timo && remain == 0) ? -ETIMEDOUT : 0);
}

#define hammer2_mtx_wakeup(c)	hammer2_lkc_wakeup(c)

/*
 * Linux: the unlocked assertion is about the caller, as FreeBSD's
 * sx_assert(SA_UNLOCKED) is, which without WITNESS fails only when
 * curthread is the exclusive holder.  A dio's lock is shared by every
 * chain in its buffer, so "locked by nobody" is false whenever two
 * writers record a dedup in one dio.  The locked assertion is about the
 * caller the same way: SA_LOCKED fails on another thread's exclusive
 * hold, and passes on any shared one, which it cannot tell apart.
 */
#ifdef HAMMER2_INVARIANTS
#define hammer2_mtx_assert_ex(p)	BUG_ON(!hammer2_mtx_owned(p))
#define hammer2_mtx_assert_locked(p)					\
	BUG_ON(!hammer2_mtx_islocked(p) ||				\
	    ((atomic_read(&(p)->lock) & HAMMER2_MTX_EXCLUSIVE) &&	\
	    !hammer2_mtx_owned(p)))
#define hammer2_mtx_assert_unlocked(p)	BUG_ON(hammer2_mtx_owned(p))
#define hammer2_mtx_assert_sh(p)					\
	BUG_ON((atomic_read(&(p)->lock) & ~HAMMER2_MTX_EXCLUSIVE) == 0 ||	\
	    (atomic_read(&(p)->lock) & HAMMER2_MTX_EXCLUSIVE))
#else
#define hammer2_mtx_assert_ex(p)	do {} while (0)
#define hammer2_mtx_assert_sh(p)	do {} while (0)
#define hammer2_mtx_assert_locked(p)	do {} while (0)
#define hammer2_mtx_assert_unlocked(p)	do {} while (0)
#endif

/*
 * hammer2_spin is a spinlock in DragonFly, shared and exclusive, and here a
 * rwlock_t.  The BSD ports take a sleeping lock for it, as this one did
 * until a lookup's dozen of them read as a cost.  No holder sleeps, which
 * the core was written for and a kernel with CONFIG_DEBUG_ATOMIC_SLEEP
 * checks, and none is reached from an I/O completion, so the interrupts
 * stay on.
 */
/*
 * Linux: a chain's core spinlock is taken bottom-up, child before parent,
 * which upstream's hammer2_chain_lastdrop() states as the rule for these
 * locks and the reverse of the chain lock's own order.  Its lockdep class
 * carries the chain's level, set beside the chain lock's in
 * hammer2_vfsops.c, so the order is between classes and no subclass is
 * needed; every other spinlock keeps its call site's class.
 */
struct hammer2_spin_wrapper {
	rwlock_t lock;
};

typedef struct hammer2_spin_wrapper hammer2_spin_t;

/*
 * Linux: a lock that nobody takes shared is a spinlock_t, which costs less
 * than a rwlock_t where many wait for it.  The exclusive calls below take
 * either, so the carried callers read as they did, and a shared call on one
 * of these does not compile.
 */
struct hammer2_xspin_wrapper {
	spinlock_t lock;
};

typedef struct hammer2_xspin_wrapper hammer2_xspin_t;

#define hammer2_xspin_init(p, s)					\
	do {								\
		static struct lock_class_key __key;			\
		spin_lock_init(&(p)->lock);				\
		lockdep_set_class_and_name(&(p)->lock, &__key, (s));	\
	} while (0)

static inline void
hammer2_xspin_ex(hammer2_xspin_t *p)
{
	spin_lock(&p->lock);
}

static inline void
hammer2_xspin_unex(hammer2_xspin_t *p)
{
	spin_unlock(&p->lock);
}

#define hammer2_spin_init(p, s)						\
	do {								\
		static struct lock_class_key __key;			\
		rwlock_init(&(p)->lock);				\
		lockdep_set_class_and_name(&(p)->lock, &__key, (s));	\
	} while (0)

static inline void
hammer2_spin_ex(hammer2_spin_t *p)
{
	write_lock(&p->lock);
}

/*
 * Linux: the one acquisition of a core lock parent before child, in
 * hammer2_chain_repchange(), which moves the reptracks of an emptied
 * indirect block to its parent under both cores.  Every other holder of
 * two cores takes the child's first, so lockdep read the pair as a cycle
 * on 2026-10-18 between a writeback flush's repchange and the sync
 * thread's snapshot flush deleting an emptied block.  The chain there
 * has no children and is held exclusively by the caller, so nothing can
 * stand beneath it and walk up through its core, and the walk that
 * plants a reptrack holds one core at a time; the order is safe and is
 * upstream's.  Told to lockdep as a subclass on the child's core.
 */
static inline void
hammer2_spin_ex_nested(hammer2_spin_t *p, unsigned int subclass)
{
	write_lock_nested(&p->lock, subclass);
}

static inline void
hammer2_spin_sh(hammer2_spin_t *p)
{
	read_lock(&p->lock);
}

static inline void
hammer2_spin_unex(hammer2_spin_t *p)
{
	write_unlock(&p->lock);
}

static inline void
hammer2_spin_unsh(hammer2_spin_t *p)
{
	read_unlock(&p->lock);
}

/*
 * ssleep(): sleep on a channel, releasing a hammer2_spin_t and reacquiring
 * it around the sleep.  The name is DragonFly's and it is used by the
 * cache-coherency machine, which holds a CST's spin lock and must not hold
 * it while blocked on another thread's release of that CST.
 *
 * lksleep() with the spinlock in the lock's place: enqueue on the queue
 * wakeup() wakes, let go, schedule, take it back.  No error to report:
 * DragonFly's ssleep() returns void, and its callers are all `while
 * (condition) ssleep(...)` loops that test the condition again.
 *
 * <linux/delay.h> declares ssleep(unsigned int) for seconds, and the
 * networking headers the cluster link includes pull it in, so the name
 * is moved aside here after that header is in and the carried callers
 * keep DragonFly's spelling.
 */
/* Linux */
#define ssleep	hammer2_ssleep
static inline void
ssleep(const void *chan, hammer2_spin_t *spin,
    int pri __always_unused, const char *wmesg __always_unused, int timo)
{
	void *var = (void *)(uintptr_t)chan;
	struct wait_queue_head *wq = __var_waitqueue(var);
	struct wait_bit_queue_entry wbq;

	init_wait_var_entry(&wbq, var, 0);
	prepare_to_wait_event(wq, &wbq.wq_entry, TASK_IDLE);
	hammer2_spin_unex(spin);
	schedule_timeout(timo ? timo : MAX_SCHEDULE_TIMEOUT);
	finish_wait(wq, &wbq.wq_entry);
	hammer2_spin_ex(spin);
}


static inline void
hammer2_spin_destroy(void *p __always_unused)	/* Linux: either kind */
{
}

/* Linux: after the functions they name, see hammer2_xspin_t */
#define hammer2_spin_ex(p)						\
	_Generic((p), hammer2_xspin_t *: hammer2_xspin_ex,		\
	    default: hammer2_spin_ex)(p)
#define hammer2_spin_unex(p)						\
	_Generic((p), hammer2_xspin_t *: hammer2_xspin_unex,		\
	    default: hammer2_spin_unex)(p)

#ifdef HAMMER2_INVARIANTS
#define hammer2_spin_assert_locked(p)	lockdep_assert_held(&(p)->lock)
#define hammer2_spin_assert_unlocked(p)	lockdep_assert_not_held(&(p)->lock)
#define hammer2_spin_assert_ex(p)	hammer2_spin_assert_locked(p)
#define hammer2_spin_assert_sh(p)	hammer2_spin_assert_locked(p)
#else
#define hammer2_spin_assert_locked(p)	do {} while (0)
#define hammer2_spin_assert_unlocked(p)	do {} while (0)
#define hammer2_spin_assert_ex(p)	do {} while (0)
#define hammer2_spin_assert_sh(p)	do {} while (0)
#endif

/*
 * Linux has no malloc type, so these are tokens with no identity. Kept
 * distinct so a grep for M_HAMMER2_LZ4 still finds the LZ4 allocations.
 */
#define M_HAMMER2	((void *)0)
#define M_HAMMER2_LZ4	((void *)0)
#define M_TEMP		((void *)0)
/*
 * The message zone is the one token that must not be NULL: upstream's
 * hammer2_iocom_uninit() reads its iocom's mmsg as "was the iocom
 * initialized", and a NULL here would make every unmount skip it.
 */
#define M_HAMMER2_MSG	((void *)1)

/* Only these flags are used by the core. */
#define M_WAITOK	0x0001
#define M_NOWAIT	0x0002
#define M_ZERO		0x0100

/*
 * XXX M_WAITOK MUST NOT FAIL, because eighteen carried call sites are
 * written against malloc(9), where it cannot.  Not one of them checks the
 * return, and that is upstream being correct rather than sloppy.  This
 * mapped M_WAITOK to a plain GFP_KERNEL until 2026-08-26, which can
 * return NULL: the whole carried core would then have dereferenced it,
 * guarded only by a KASSERTMSG that the default build compiles out.  The
 * same shape as the KKASSERT that stood in for a device close.
 *
 * __GFP_NOFAIL is the kernel's own name for this contract, and kvmalloc
 * honours it.  Read against Linux v7.2, mm/slub.c: __do_kmalloc_node()
 * takes the flag directly for a sub-page request, and above PAGE_SIZE
 * kmalloc_gfp_adjust() strips it with the comment "nofail semantic is
 * implemented by the vmalloc fallback".  So the one residual is a size
 * above INT_MAX, which __kvmalloc_node_noprof() refuses with a
 * WARN_ON_ONCE and a NULL whatever it is passed; the KASSERTMSG at each
 * caller is left in place for that, and no size in this module is within
 * three orders of magnitude of it.
 *
 * GFP_NOFS and not GFP_KERNEL, since 2026-09-06: every blocking
 * allocation the core makes is made under one of its own locks, and an
 * allocation that may enter filesystem reclaim under an inode lock is
 * the inversion lockdep reported on a hundred-thousand-file tree, the
 * lookup allocating an XOP under the directory's lock against kswapd
 * evicting an inode under fs_reclaim.  ext4 and xfs allocate NOFS in the
 * same positions; vmalloc handles the flag with its own NOFS scope.
 *
 * M_NOWAIT keeps GFP_NOWAIT and may still fail, which is also malloc(9)'s
 * contract and what the carried code expects when it passes it.
 */
static inline gfp_t
hammer2_gfp(int flags)
{
	gfp_t gfp;

	if (flags & M_NOWAIT)
		gfp = GFP_NOWAIT;
	else
		gfp = GFP_NOFS | __GFP_NOFAIL;	/* Linux */

	if (flags & M_ZERO)
		gfp |= __GFP_ZERO;
	return (gfp);
}

#ifdef HAMMER2_MALLOC
extern int malloc_leak_m_hammer2;	/* hammer2_vfsops.c */
extern int malloc_leak_m_hammer2_lz4;
extern int malloc_leak_m_temp;

static inline void
adjust_malloc_leak(int delta, void *type)
{
	int *lp;

	if (type == M_HAMMER2_LZ4)
		lp = &malloc_leak_m_hammer2_lz4;
	else if (type == M_TEMP)
		lp = &malloc_leak_m_temp;
	else
		lp = &malloc_leak_m_hammer2;

	atomic_add_int(lp, delta);
}
#else
static inline void
adjust_malloc_leak(int delta __always_unused, void *type __always_unused)
{
}
#endif

/*
 * kvmalloc and not kmalloc: the core allocates 64KB scratch buffers, which
 * is order 4 and fails under fragmentation where a vmalloc fallback would
 * not. Every such buffer is accessed by pointer and never by page.
 */
static inline void *
hmalloc(size_t size, void *type, int flags)
{
	void *addr;

	addr = kvmalloc(size, hammer2_gfp(flags));
	KASSERTMSG(addr, "size %ld flags %x", (long)size, flags);
	if (addr)
		adjust_malloc_leak(size, type);
	return (addr);
}

static inline void *
hrealloc(void *addr, size_t size, void *type, int flags)
{
	addr = kvrealloc(addr, size, hammer2_gfp(flags));
	KASSERTMSG(addr, "size %ld flags %x", (long)size, flags);
	if (addr)
		adjust_malloc_leak(size, type);
	return (addr);
}

static inline void
hfree(void *addr, void *type, size_t freedsize)
{
	if (!addr)
		return;
	adjust_malloc_leak(-(int)freedsize, type);
	kvfree(addr);
}

/*
 * lwkt_create() and ncpus: DragonFly's thread creation, for the worker
 * groups the sync and bulkfree code drives.  This is the shim the cluster
 * needs and the audit of the kernel of record says what shape is right.
 *
 * The argument list is DragonFly's, from sys/sys/thread.h:
 *     lwkt_create(void (*)(void *), void *, struct thread **, struct
 *         thread *, int, int, const char *, ...);
 * The third is where the thread's identity is stored, and the sixth is
 * the cpu to bind to, -1 for any.
 *
 * kthread_create() is Linux's, and two things about it are load-bearing
 * rather than stylistic.  First, it returns an ERR_PTR and does NOT start
 * the thread; kthread_run() is the wrapper that does, and the caller here
 * wants the same two-step because it stores the task before waking it.
 * Second, a kthread that returns from its function has had its
 * task_struct freed unless someone holds a reference, so the create takes
 * one with get_task_struct() and the teardown is kthread_stop_put(), which
 * is the join.  gfs2 does exactly this pair.  DragonFly's kdmsg_iocom_uninit()
 * instead polls the identity the thread stores NULL over under the iocom
 * lock, and nothing reads the task after that store, so that protocol is
 * carried as it is, with the thread dropping this reference itself in
 * lwkt_exit() below.  The sync thread does clear its own identity, as
 * upstream's does, so hammer2_thr_delete() reads it before asking the
 * thread to stop and joins on what it read.
 *
 * A cpu of -1 is any cpu, which is kthread_create()'s default and right
 * for a sync worker; a specific cpu is kthread_bind() before the wake.  A
 * thread that cannot be created is reported the way every other failure
 * in this file is, by the errno the caller will see, and the identity is
 * left NULL so a later break or wait is a no-op rather than a dereference.
 */

/* Linux */
#define ncpus		num_online_cpus()

/*
 * The arguments passed to a thread, and the trampoline that adapts the
 * two function shapes.  DragonFly's thread bodies are void (*)(void *)
 * ending by return, which its lwkt_exit() turns into a thread exit; the
 * carried bodies keep that shape, so the trampoline supplies the
 * int (*)(void *) kthread_create() requires and reports 0, which is what
 * kthread_stop() hands back and nothing reads.
 *
 * The arguments are freed by the thread itself, at the last moment it can
 * still use them.  DragonFly has no such object: its struct hammer2_thread
 * carries everything and outlives the thread.  This does not, so it is
 * allocated for the thread and freed by the thread, and a create that
 * fails frees it before returning.
 */
struct hammer2_lwkt_args {
	void	(*func)(void *);
	void	*arg;
};

/* Linux */
static int
hammer2_lwkt_trampoline(void *data)
{
	struct hammer2_lwkt_args *a = data;
	void (*func)(void *) = a->func;
	void *arg = a->arg;

	hfree(a, M_HAMMER2, sizeof(*a));
	func(arg);
	return (0);
}

/* Linux */
static inline int __printf(7, 8)
lwkt_create(void (*func)(void *), void *arg, thread_t *tdpp,
    thread_t template __always_unused, int flags __always_unused,
    int cpu, const char *fmt, ...)
{
	struct task_struct *task;
	struct hammer2_lwkt_args *a;
	va_list ap;
	char name[TASK_COMM_LEN];

	va_start(ap, fmt);
	vsnprintf(name, sizeof(name), fmt, ap);
	va_end(ap);

	a = hmalloc(sizeof(*a), M_HAMMER2, M_WAITOK);
	a->func = func;
	a->arg = arg;

	task = kthread_create(hammer2_lwkt_trampoline, a, "%s", name);
	if (IS_ERR(task)) {
		hfree(a, M_HAMMER2, sizeof(*a));
		return ((int)-PTR_ERR(task));
	}
	/*
	 * The reference that makes kthread_stop_put() safe after the thread
	 * has returned on its own; see the comment above.
	 */
	get_task_struct(task);
	if (cpu >= 0)
		kthread_bind(task, cpu);
	*tdpp = task;
	wake_up_process(task);
	return (0);
}

/*
 * lwkt_exit() ends the calling thread.  kern_dmsg.c's two threads call
 * it after storing NULL over their own identity under the iocom lock and
 * waking the poller that waits for exactly that, so nothing holds the
 * identity past this point and the reference lwkt_create() took is
 * dropped here by the thread itself; the trampoline then returns and the
 * kthread exits as every Linux kthread does.  A thread that is instead
 * joined with kthread_stop_put() must not call this.
 */
/* Linux */
static inline void
lwkt_exit(void)
{
	put_task_struct(current);
}
/*
 * XXX Linux: FreeBSD's hstrdup() is strdup(9) with M_WAITOK, which is
 * the same contract as the block above and cannot return NULL, so no
 * caller here or upstream checks one.  This passed a plain GFP_KERNEL
 * until 2026-08-26 and so could: hammer2_pfsalloc() would have stored
 * NULL in pfs_names[], hammer2_init_devvp() would have stored it in
 * e->path against a KKASSERT the default build compiles out, and
 * hammer2_get_tree() would have dereferenced it two lines later.  It
 * goes through hammer2_gfp() now for exactly the reason hmalloc() does,
 * and hstrfree()'s strlen() is safe for the same reason.
 */
static inline char *
hstrdup(const char *str)
{
	char *addr;

	addr = kstrdup(str, hammer2_gfp(M_WAITOK));
	KASSERTMSG(addr, "len %ld", (long)strlen(str));
	if (addr)
		adjust_malloc_leak(strlen(str) + 1, M_TEMP);
	return (addr);
}

static inline void
hstrfree(char *str)
{
	adjust_malloc_leak(-(int)(strlen(str) + 1), M_TEMP);
	kfree(str);
}

/*
 * printf() and tsleep() are kernel facilities on every BSD this port
 * follows, so none of the three shims them and both names reach the
 * carried core unqualified.
 *
 * printf IS NOT pr_info, AND THE DIFFERENCE IS NOT COSMETIC.  A BSD
 * kernel printf appends to whatever line is open, so the core builds one
 * log line out of several calls: hammer2_bulkfree.c prints a range with
 * hprintf and no trailing newline, then finishes the line with printf.
 * Linux's pr_info closes a record per call, so that mapping turns one
 * line into two and drops the second's prefix.  pr_cont is Linux's own
 * name for "continue the open record", which is the semantics the core
 * is written against, and on a record that is already closed it simply
 * starts a new line.  So it is correct at both kinds of call site, where
 * pr_info is correct at only one.
 *
 * DEFER(a message is seen interleaved in a real mount): pr_cont is not
 * SMP-safe against a concurrent printk, which is why the kernel
 * discourages it in new code.  The core's multi-call lines are the
 * reason it is here; the upgrade is to build the line in a buffer and
 * emit it in one call, which is a core edit and waits for a reason.
 *
 * kprintf is DragonFly's name for the same call, and hammer2_synchro.c,
 * which no BSD port carries, is the file that spells it that way.
 */
/* Linux */
#define printf(X, ...)	pr_cont(X, ## __VA_ARGS__)
#define kprintf		printf

/*
 * tsleep() and wakeup() are DragonFly's sleep on an address: any kernel
 * address is a wait channel and wakeup(ident) ends every tsleep(ident).
 * Linux's form of that is the hashed wait-queue pool behind wake_up_var(),
 * whose waiters ask to be woken for one address only, so the mapping is
 * direct and needs no queue in the object slept on.  tsleep() was a plain
 * timed sleep until the sync thread arrived, which was faithful at its
 * three callers, bulkfree's throttle and two short back-offs in the inode
 * and sync code, none of which anything wakes, and is not for a thread
 * that is woken to stop.  Those three were interruptible and are now
 * TASK_IDLE, which for sleeps of two ticks and of under a second changes
 * nothing a caller reads.
 *
 * Without PCATCH a DragonFly sleep is uninterruptible, and no caller here
 * passes PCATCH, so the sleep is TASK_IDLE: uninterruptible, not counted
 * as load and not reported by the hung-task check, which a sync thread
 * frozen for the life of a mount would otherwise trip.  A timeout returns
 * EWOULDBLOCK, which is DragonFly's value for it, and a flag this mapping
 * does not implement is reported rather than ignored.
 *
 * wake_up_var() tests for a sleeper without taking the queue lock, so it
 * needs a full barrier between the store that made a waiter's condition
 * true and the wake.  DragonFly's wakeup() asks nothing of its caller, so
 * the barrier is taken here for every caller.
 *
 * tsleep_interlock() and tsleep(PINTERLOCKED) are DragonFly's atomic
 * sleep: the interlock queues the thread on the channel before the caller
 * tests its condition, so a wakeup between the test and the sleep is not
 * lost.  Carrying the queue entry from one call to the other needs
 * per-thread state Linux does not give a module, so the pair is not
 * shimmed, and each site is a marked edit to tsleep_word() instead.  Every
 * such site has one shape: a cmpset stores val in the word at ident and
 * the thread sleeps while the word still holds it, and every waker
 * changes the word before calling wakeup().  So "the word no longer holds
 * val" is the condition the interlock protects, and testing it after the
 * thread is queued, which is wait_var_event()'s order, closes the same
 * window.  A wakeup that leaves the word unchanged does not end the
 * sleep, and none of the callers sends one.
 */
/* Linux */
static inline int
hammer2_tsleep_var(const void *ident, const uint32_t *word,
    uint32_t val, int timo)
{
	void *chan = (void *)(uintptr_t)ident;
	struct wait_queue_head *wq = __var_waitqueue(chan);
	struct wait_bit_queue_entry wbq;
	long left = timo ? timo : MAX_SCHEDULE_TIMEOUT;

	init_wait_var_entry(&wbq, chan, 0);
	for (;;) {
		prepare_to_wait_event(wq, &wbq.wq_entry, TASK_IDLE);
		if (word != NULL && READ_ONCE(*word) != val)
			break;
		left = schedule_timeout(left);
		if (word == NULL || left == 0)
			break;
	}
	finish_wait(wq, &wbq.wq_entry);
	return ((timo && left == 0) ? EWOULDBLOCK : 0);
}

/* Linux */
static inline int
tsleep(const void *ident, int flags,
    const char *wmesg __always_unused, int timo)
{
	WARN_ON_ONCE(flags != 0);
	return (hammer2_tsleep_var(ident, NULL, 0, timo));
}

/* Linux */
static inline int
tsleep_word(const uint32_t *ident, uint32_t val, int flags,
    const char *wmesg __always_unused, int timo)
{
	WARN_ON_ONCE(flags != 0);
	return (hammer2_tsleep_var(ident, ident, val, timo));
}

/* Linux */
static inline void
wakeup(const void *ident)
{
	/* Pairs with the state store in prepare_to_wait_event(). */
	smp_mb();
	wake_up_var((void *)(uintptr_t)ident);
}

/*
 * pause() is DragonFly's uninterruptible sibling of tsleep, used by the
 * chain and flush code to back off a lost race for one tick.  Nothing
 * wakes the channel, so the timeout is the whole contract and the
 * mapping is exact.  FreeBSD's port passes it straight through to its
 * own pause(); NetBSD's uses kpause().
 */
static inline void
pause(const char *wmesg __always_unused, int timo)
{
	schedule_timeout_uninterruptible(timo);
}

/*
 * The xop allocation zone.  Every BSD port allocates hammer2_xop_t from
 * its kernel's slab allocator rather than from malloc: FreeBSD from a uma
 * zone, NetBSD and OpenBSD from a pool.  Linux's equivalent is a
 * kmem_cache, and the FreeBSD names are kept because the carried core and
 * hammer2.h follow that port -- hammer2_admin.c calls uma_zalloc() by
 * name, and a rename here would be an edit to the core.
 *
 * FreeBSD declares the zone itself in its own hammer2_os.h, so this
 * follows suit.  It is defined by hammer2_vfsops.c, which has not landed;
 * until then nothing calls uma_zcreate() and the pointer is NULL.
 */
/* Linux */
typedef struct kmem_cache *uma_zone_t;

extern uma_zone_t hammer2_zone_inode;	/* hammer2_vfsops.c */
extern uma_zone_t hammer2_zone_xops;	/* hammer2_vfsops.c */
extern uma_zone_t hammer2_zone_chain;	/* hammer2_vfsops.c */
/*
 * FreeBSD declares two more here, hammer2_zone_rbuf and hammer2_zone_wbuf,
 * for the compression bounce buffers in its strategy write path.  That
 * path is a rewrite here and no carried file names them, so they are not
 * declared until something calls them.
 */

static inline uma_zone_t
uma_zcreate(const char *name, size_t size, slab_flags_t flags)
{
	return (kmem_cache_create(name, size, 0, SLAB_HWCACHE_ALIGN | flags,
	    NULL));
}

static inline void
uma_zdestroy(uma_zone_t zone)
{
	kmem_cache_destroy(zone);
}

static inline void *
uma_zalloc(uma_zone_t zone, int flags)
{
	void *addr = kmem_cache_alloc(zone, hammer2_gfp(flags));

	KASSERTMSG(addr, "flags %x", flags);
	return (addr);
}

static inline void
uma_zfree(uma_zone_t zone, void *addr)
{
	kmem_cache_free(zone, addr);
}

/*
 * Flushing the device beneath the volume header.  The core issues two
 * operations in order: write back the device's dirty pages, then tell the
 * drive to empty its own write cache.  The second without the first is a
 * barrier around nothing.
 *
 * DragonFly builds a zero-length buf with BUF_CMD_FLUSH and hands it to
 * vn_strategy().  FreeBSD's port allocates a GEOM bio carrying BIO_FLUSH;
 * NetBSD's and OpenBSD's both collapse it to one VOP_IOCTL(DIOCCACHESYNC).
 * Linux has that single call, so these follow NetBSD and OpenBSD.
 *
 * Both return a positive errno, by the core's convention.
 */
/* Linux */
static inline int
hammer2_dev_writeback(struct file *bdev_file)
{
	return (-sync_blockdev(file_bdev(bdev_file)));
}

/* Linux */
static inline int
hammer2_dev_cache_flush(struct file *bdev_file)
{
	return (-blkdev_issue_flush(file_bdev(bdev_file)));
}

/*
 * DragonFly's fp_read() and fp_write(), from sys/kern/kern_fp.c: a read
 * or write on a struct file the caller holds, at the file's own position,
 * from kernel space.
 *
 * They exist here for the cluster transport.  DragonFly's kdmsg does its
 * message I/O with exactly these, on a descriptor its userland service
 * daemon opened and passed in through the mount path, so the kernel never
 * opens a socket of its own.
 *
 * THE ALL ARGUMENT IS NOT DECORATION.  kdmsg calls fp_read() with all=1,
 * which means read the WHOLE request before returning, and upstream
 * implements it as a loop that re-issues until the residual is zero, then
 * ESPIPE if the request still is not satisfied.  A descriptor carrying a
 * message stream returns partial reads as a matter of course, so a single
 * read here would hand the caller a half-filled header and it would fail
 * its magic check or misparse.  fp_read() below loops for that reason and
 * is not a thin wrapper over kernel_read().
 *
 * The res argument is a SIGNED count, set to 0 before any work, as
 * upstream sets it; a caller that reads a negative as a large size_t is
 * the same defect as not checking at all.
 *
 * The position is the file's own, handled as ksys_read() handles it and
 * only for a file that has one: the FMODE_STREAM test is file_ppos()'s,
 * which returns NULL for a stream, so the socket the transport uses takes
 * the NULL path and no position is read or written.  Passing NULL to
 * kernel_read() unconditionally would start every read at offset zero,
 * which a positional file would see as an all=1 loop re-reading its head
 * over the bytes already filled.
 *
 * Both follow upstream's error policy: an error after some bytes moved is
 * forgotten for the cases it names, and the count is what actually moved.
 * fp_write() issues once, as upstream does, and a partial write is
 * reported through res rather than looped, which is upstream's behaviour
 * and the caller's to handle.
 *
 * It asks for no SIGPIPE.  A kernel thread takes no signal, but kernel TLS
 * keeps the flags of a record it could not send and tries that record once
 * more when the socket is closed, in whichever task drops the last
 * reference: an unmount that had done its work was ended by the signal.
 *
 * Only UIO_SYSSPACE is reachable: the transport moves kernel buffers, so
 * the selector is asserted rather than accepted.
 *
 * On a link that runs over kTLS a record that is not data reaches the
 * reader too, and kernel_read() passes no control buffer, so kTLS leaves
 * the record queued and returns -EIO (net/tls/tls_sw.c,
 * tls_record_content_type()).  That one errno on a socket with kTLS's
 * receive context is read again by hammer2_fp_tlsrec() below, which is
 * how sunrpc reads it (net/sunrpc/xprtsock.c, xs_sock_recvmsg()); every
 * other read, and every read of a plaintext link, is the one above.
 */
/*
 * Linux: the record kTLS left queued, read with a control buffer for its
 * type, in pieces until MSG_EOR marks its end and without blocking, since
 * it is queued already.  Returns 0 when it was dropped and the read goes
 * on, -1 for a clean end, else the errno the link ends with
 * (doc/CLUSTER_PROTOCOL_DESIGN.md, the reader on a TLS link).  RFC 8446
 * section 6.2 makes every alert but close_notify and user_canceled an
 * error, and an alert is two bytes (section 6).  A NewSessionTicket is
 * dropped, the one post-handshake message a TLS 1.3 server sends that
 * needs nothing back; it is dropped in either role, since nothing here
 * tells the reader its role, and only when the record holds that one
 * message whole, its four-byte header's length (section 4) and nothing
 * after it, so no message rides behind a ticket unread.  The header is
 * gathered across reads and a read of nothing ends the link, both
 * defensive: kTLS serves a queued record's first 64 bytes in one read
 * (net/tls/tls_sw.c, process_rx_list()).  Any other handshake message,
 * any other record type and a malformed record end the link with a
 * line, where section 5 also asks for an unexpected_message alert, which
 * is not sent: tls_alert_send() is not exported at the kernel of record.
 * DEFER(a peer that sends KeyUpdate in practice): KeyUpdate ends the
 * link, since nothing here rekeys and every read after it returns
 * -EKEYEXPIRED.
 * DEFER(a peer that coalesces or splits handshake messages): a record
 * holding two, or part of one, ends the link; GnuTLS, which tlshd links,
 * sends each in a record of its own.  The handshake upcall is tested
 * with IS_ENABLED() as the intake tests it, so the module links on a
 * kernel without it, where no socket reaching here carries kTLS from
 * this module.  The lines a peer
 * can repeat are limited.
 */
#define HAMMER2_TLS_NEWSESSIONTICKET	4	/* RFC 8446 section 4, HandshakeType */

static inline int
hammer2_fp_tlsrec(struct file *fp)
{
	struct socket *so = sock_from_file(fp);
	union {
		struct cmsghdr cmsg;
		u8 buf[CMSG_SPACE(sizeof(u8))];
	} u;
	struct msghdr msg;
	struct kvec kv;
	u8 rec[64], hdr[4] = { 0, 0, 0, 0 }, type = 0;
	int n, got = 0;

	if (!IS_ENABLED(CONFIG_NET_HANDSHAKE) || so == NULL ||
	    !tls_sw_has_ctx_rx(so->sk))
		return (EIO);
	do {
		memset(&u, 0, sizeof(u));
		memset(&msg, 0, sizeof(msg));
		msg.msg_control = &u;
		msg.msg_controllen = sizeof(u);
		kv.iov_base = rec;
		kv.iov_len = sizeof(rec);
		iov_iter_kvec(&msg.msg_iter, ITER_DEST, &kv, 1, sizeof(rec));
		n = sock_recvmsg(so, &msg, MSG_DONTWAIT);
		if (n <= 0) {
			pr_warn("hammer2: TLS peer's record unreadable (%d after %d bytes), ending the link\n",
			    n, got);
			return (EPROTO);
		}
		if (got == 0)
			type = tls_get_record_type(so->sk, &u.cmsg);
		if (got < (int)sizeof(hdr))
			memcpy(hdr + got, rec, min_t(int, n, sizeof(hdr) - got));
		got += n;
	} while ((msg.msg_flags & MSG_EOR) == 0);

	if (type == TLS_RECORD_TYPE_ALERT && got == 2) {
		if (hdr[1] == TLS_ALERT_DESC_CLOSE_NOTIFY ||
		    hdr[1] == TLS_ALERT_DESC_USER_CANCELED) {
			pr_info("hammer2: TLS peer ended the link (alert %u)\n",
			    hdr[1]);
			return (-1);
		}
		pr_warn("hammer2: TLS peer sent alert %u/%u, ending the link\n",
		    hdr[0], hdr[1]);
		return (ECONNRESET);
	}
	if (type == TLS_RECORD_TYPE_HANDSHAKE && hdr[0] == TLS_HANDSHAKE_KEYUPDATE) {
		pr_warn("hammer2: TLS peer sent KeyUpdate, which nothing here answers, ending the link\n");
		return (EKEYEXPIRED);
	}
	if (type == TLS_RECORD_TYPE_HANDSHAKE &&
	    hdr[0] == HAMMER2_TLS_NEWSESSIONTICKET && got >= (int)sizeof(hdr) &&
	    got == (int)sizeof(hdr) + (hdr[1] << 16 | hdr[2] << 8 | hdr[3])) {
		pr_info_ratelimited("hammer2: TLS peer sent handshake message %u, dropped\n",
		    hdr[0]);
		return (0);
	}
	pr_warn("hammer2: TLS peer sent a record of type %u (first byte %u, %d bytes), ending the link\n",
	    type, hdr[0], got);
	return (EPROTO);
}

/* Linux */
static inline int
fp_read(struct file *fp, void *buf, size_t nbytes, long *res, int all,
    int space)
{
	size_t done = 0;
	long n;
	int error = 0;

	KKASSERT(space == UIO_SYSSPACE);
	KKASSERT(fp != NULL);
	if (res)
		*res = 0;
	if (nbytes > (size_t)LONG_MAX)
		return (EINVAL);

	/*
	 * One read when all is false.  When it is true, re-issue until the
	 * request is satisfied or something other than progress stops it.
	 */
	for (;;) {
		/*
		 * The file's own position, taken and written back the way
		 * ksys_read() does it, INCLUDING its test: file_ppos()
		 * returns NULL for a stream, and a socket is opened with
		 * FMODE_STREAM, so the transport's descriptor takes the NULL
		 * path and touches no position at all.  A positional file
		 * instead gets its f_pos advanced across the loop, which
		 * passing NULL unconditionally would not do: every read
		 * would start at offset zero and an all=1 loop over a short
		 * read would re-read the file's head onto buf + done.
		 */
		loff_t pos = fp->f_pos;
		loff_t *ppos = (fp->f_mode & FMODE_STREAM) ? NULL : &pos;

		n = kernel_read(fp, (char *)buf + done, nbytes - done, ppos);
		if (n >= 0 && ppos)
			fp->f_pos = pos;
		if (n == -EIO) {
			int e = hammer2_fp_tlsrec(fp);

			if (e == 0)
				continue;	/* dropped, read on */
			if (e > 0)
				error = e;
			break;			/* -1: a clean end of stream */
		}
		if (n < 0) {
			error = hammer2_fp_errno(n);
			break;
		}
		if (n == 0)
			break;			/* end of stream */
		done += (size_t)n;
		if (!all || done >= nbytes)
			break;
	}

	/*
	 * The order of these two blocks is upstream's and it matters.
	 * ESPIPE is decided FIRST and only when no error occurred, so a
	 * short request that already carries an error is reported with
	 * that error and not with ESPIPE.
	 */
	if (all && error == 0 && done < nbytes)
		error = ESPIPE;

	/*
	 * Then the error a partial transfer left behind is forgotten, and
	 * only for the cases that apply here: an interrupted call, and a
	 * would-block ONLY when all was not asked for.  The first version
	 * of this cleared any error once some bytes had moved, which would
	 * have discarded a real I/O failure and hidden a dead link behind a
	 * short count.  A would-block under all is deliberately NOT
	 * forgiven, because all on a non-blocking descriptor is the
	 * caller's bug and upstream reports it.
	 *
	 * Upstream's ERESTART arm is absent and the reason is the one this
	 * comment used to get backwards.  It claimed __kernel_read() never
	 * returns an ERESTART*, and that is false at the kernel of record:
	 * sock_intr_errno() returns -ERESTARTSYS when the timeout is
	 * MAX_SCHEDULE_TIMEOUT, which is the DEFAULT sk_rcvtimeo a socket
	 * is initialized with, and the unix and tcp receive paths return
	 * it on interruption, as does a pipe.  So a blocking socket read
	 * cut short by a signal returns -ERESTARTSYS, which is 512.
	 *
	 * The arm is still absent, for a different reason: retrying is
	 * what upstream does and it would spin forever here, because the
	 * only signal a kthread receives is kthread_stop() through
	 * TIF_NOTIFY_SIGNAL and that flag is sticky for a kthread, the
	 * only clearers being the return-to-user path a kthread never
	 * takes and io_uring.  So the break is right and the VALUE was
	 * wrong: hammer2_fp_errno() maps it to EINTR, which is the name
	 * the caller's error tables carry, instead of handing back 512,
	 * which is not in the userspace errno space at all.
	 *
	 * EWOULDBLOCK is EAGAIN's other name, the same value, which is why
	 * the two arms below cannot both fire.
	 */
	if (error && done != 0 && done != nbytes) {
		if (error == EINTR)
			error = 0;
		if (error == EWOULDBLOCK && all == 0)
			error = 0;
	}
	if (res)
		*res = (long)done;
	return (error);
}

#if defined(HAMMER2_LOCKDEBUG)
extern unsigned int hammer2_send_hold_ms;	/* Linux */
void hammer2_debug_hold(unsigned int ms, const char *what);	/* Linux */
#endif

/*
 * Linux: a message's header and its data in one write, and so in one TLS
 * record and one segment where they fit; aux is NULL for a header alone.
 */
static inline int
fp_write(struct file *fp, const void *buf, size_t hbytes, const void *aux,
    size_t abytes, long *res, int space)
{
	struct kvec iov[2] = {
		{ .iov_base = (void *)buf, .iov_len = hbytes },
		{ .iov_base = (void *)aux, .iov_len = abytes },
	};
	size_t nbytes = hbytes + abytes;
	struct iov_iter iter;
	long n;
	int error = 0;

	KKASSERT(space == UIO_SYSSPACE);
	KKASSERT(fp != NULL);
	if (res)
		*res = 0;
	if (nbytes > (size_t)LONG_MAX)
		return (EINVAL);

#if defined(HAMMER2_LOCKDEBUG)
	hammer2_debug_hold(READ_ONCE(hammer2_send_hold_ms), "cluster send");
#endif
	iov_iter_kvec(&iter, ITER_SOURCE, iov, abytes ? 2 : 1, nbytes);
	n = vfs_iter_write(fp, &iter, NULL, RWF_NOSIGNAL);
	if (n < 0) {
		error = (int)-n;	/* the core's errnos are positive */
		n = 0;
	}
	if (res)
		*res = n;
	return (error);
}

/*
 * holdfp(), fp_shutdown() and fdrop() are the rest of what kern_dmsg.c
 * asks of its descriptor, and the first is where the port's transport
 * decision is enforced: the descriptor must be a connected stream
 * socket, because a pipe cannot be shut down and the read thread blocked
 * in it could not be unstuck, and a listening or unconnected stream
 * socket has the right type and no peer.  Three tests, each with its own
 * message, since a refusal that names the wrong test sent one run of the
 * fleet script chasing the socketpair's state.  doc/README.porting.md's cluster
 * transport section has the kernel citations.  A refused descriptor is a
 * user error reported by name, not a kernel fault; the carried callers
 * turn the NULL into EINVAL.  fp_shutdown() is kernel_sock_shutdown(), the
 * call that sets RCV_SHUTDOWN and wakes the reader; fdrop() is fput().
 */
/* Linux */
static inline struct file *
holdfp(thread_t td __always_unused, int fd, int flags __always_unused)
{
	struct file *fp;
	struct socket *sock;
	struct sockaddr_storage peer;

	fp = fget(fd);
	if (fp == NULL)
		return (NULL);
	sock = sock_from_file(fp);
	if (sock == NULL) {
		hprintf_each("cluster descriptor %d is not a socket, refused\n", fd);
	} else if (sock->type != SOCK_STREAM) {
		hprintf_each("cluster descriptor %d is not a stream socket, "
		    "refused\n", fd);
	} else if (kernel_getpeername(sock, (struct sockaddr *)&peer) < 0) {
		/*
		 * Connected means it has a peer, and the socket is asked.
		 * socket.state is not the reading: AF_UNIX never moves it
		 * off SS_UNCONNECTED for a stream socket, paired or not, and
		 * a check on it refused every socketpair the first fleet
		 * run handed in.  A listening socket has no peer either.
		 */
		hprintf_each("cluster descriptor %d is not connected, refused\n",
		    fd);
	} else {
		return (fp);
	}
	fput(fp);
	return (NULL);
}

/* Linux */
static inline void
fp_shutdown(struct file *fp, int how)
{
	struct socket *sock = sock_from_file(fp);

	if (sock)
		kernel_sock_shutdown(sock, how);
}

#define fdrop(fp)	fput(fp)

/*
 * A file mapping whose folios are by preference one logical block or
 * several, and never more than radix says.  A HAMMER2 logical block is
 * HAMMER2_PBUFSIZE, and both halves of the strategy XOP work on one: the
 * read half decompresses a block into the folio it has, so a
 * page-sized folio decompresses the same block once per page, and a
 * folio smaller than the block is filled around at writeback, a copy
 * and possibly a read the block folio does not need.  A folio of several
 * blocks is read and written one XOP a block (hammer2_folio_big()); what
 * it saves is the page cache's own work, which goes by the folio: a 512
 * MiB file's removal spent four fifths of its time giving back 8192
 * folios of a block.  The minimum order is a page,
 * not the block's: with the block as the minimum the page cache has no
 * smaller folio to fall back to, and a write whose 64 KiB grab failed on
 * a fragmented free list got ENOMEM with gigabytes free.  The order
 * asked for is the block's, in hammer2_write_begin() and by readahead as
 * it grows, and __filemap_get_folio() steps down from it only when the
 * larger allocation fails.  The DIO layer keeps the block as both ends
 * of the device mapping's range, since a device block is read and
 * written whole.
 */
static inline void
hammer2_mapping_set_block_folios(struct address_space *mapping,
    unsigned int radix)
{
	mapping_set_folio_order_range(mapping, 0, radix - PAGE_SHIFT);
}

/*
 * Linux: no folio of more than a block from here on, for as long as the
 * inode is in memory.  True where the mapping allowed them.  The kernel's
 * setter is for an inode nobody has yet; the flags word also takes the
 * writeback errors, so it is changed whole here.
 */
static inline bool
hammer2_mapping_lower_folios(struct address_space *mapping,
    unsigned int radix)
{
	unsigned long old = READ_ONCE(mapping->flags), new;

	do {
		new = (old & ~AS_FOLIO_ORDER_MAX_MASK) |
		    ((unsigned long)(radix - PAGE_SHIFT) << AS_FOLIO_ORDER_MAX);
		if ((old & AS_FOLIO_ORDER_MAX_MASK) <=
		    (new & AS_FOLIO_ORDER_MAX_MASK))
			return (false);
	} while (!try_cmpxchg(&mapping->flags, &old, new));
	return (true);
}

/*
 * The errno the VFS sees.  The core's hammer2_error_to_errno() is
 * upstream's and maps a check code mismatch, and any error it has no
 * name for, to EDOM, which DragonFly's system calls do return.  Linux's
 * do not: a block that failed its checksum is EIO to every filesystem in
 * the tree, and EDOM out of read(2) or stat(2) presents as a libm
 * failure.  Every entry point the VFS calls returns through here, so the
 * core keeps its mapping and the boundary owns what Linux sees, negated
 * as the VFS expects.
 */
/* Linux */
static inline int
hammer2_vfs_errno(int error)
{
	return (error == EDOM ? -EIO : -error);
}

/*
 * Linux: THE HELD CHAIN LOCKS OF THE CALLING TASK, NAMED.
 *
 * A lock-order defect in the chain code is reported by lockdep against
 * two classes, and the class does not say which chain or which call left
 * one held.  Answering that meant a scratch build each time: a field on
 * the chain, a walk of the task's held locks, a container_of back from
 * the lockdep_map, and a printer.  Five of those were written and thrown
 * away chasing one defect, and the fourth of them recorded the address
 * at every acquire, which names the last lock rather than the live one
 * and reads as evidence while carrying none.
 *
 * So it lives here, behind HAMMER2_LOCKDEBUG, which the Makefile carries
 * beside HAMMER2_INVARIANTS.  Unset, every call is compiled away and the
 * driver is byte-identical.  It reads CONFIG_LOCKDEP's own held-lock
 * records rather than a count of its own, so it cannot disagree with the
 * report it is being used to explain, and it prints nothing when nothing
 * is held: a quiet run is the absence of a finding, not a passing one.
 *
 * Call it at a point where the caller believes no chain is held.  The
 * depth and lockcnt tell a leaked acquire from a recursion the chain
 * code has miscounted, which need different fixes and read alike from
 * outside.
 */
#if defined(HAMMER2_LOCKDEBUG) && defined(CONFIG_LOCKDEP)
#define hammer2_dbg_held_chains(where)	__hammer2_dbg_held_chains(where)
int __hammer2_dbg_held_chains(const char *);
#else
#define hammer2_dbg_held_chains(where)	((void)(where), 0)
#endif

/*
 * Linux: the addresses of the last few PFSes hammer2_pfsfree() released.
 * Unmounting a filled volume faults in the flush reading chain->pmp->mp
 * on a PFS the same teardown pass has already freed, and the pointer is
 * not NULL, so the guard there cannot tell. This says which chain is
 * carrying the dead pointer, which the fault itself does not: it reports
 * the address and the instruction and nothing about the chain.
 *
 * A ring of addresses, not a liveness check: a freed pointer cannot be
 * asked anything, so what is kept is what was freed.
 */
#if defined(HAMMER2_LOCKDEBUG)
#define hammer2_dbg_pmp_dead(pmp)	__hammer2_dbg_pmp_dead(pmp)
#define hammer2_dbg_pmp_died(pmp)	__hammer2_dbg_pmp_died(pmp)
#define hammer2_dbg_pmp_born(pmp)	__hammer2_dbg_pmp_born(pmp)
int __hammer2_dbg_pmp_dead(const void *);
void __hammer2_dbg_pmp_died(const void *);
void __hammer2_dbg_pmp_born(const void *);
#else
#define hammer2_dbg_pmp_dead(pmp)	((void)(pmp), 0)
#define hammer2_dbg_pmp_died(pmp)	((void)(pmp))
#define hammer2_dbg_pmp_born(pmp)	((void)(pmp))
#endif

/*
 * Linux: the remote element's negative controls, script/cluster-wire.sh's
 * (src/sys/fs/hammer2/Makefile).  Each is 0 in every build but the scratch
 * one that names it, where it switches off one refusal; the term sits on a
 * line the refusal's test already has, so a carried file's line numbers,
 * which the documents cite, do not move.  Never install such a build.
 */
#ifdef HAMMER2_NOROGATE		/* the read-only mount and remount */
#define HAMMER2_CTL_NOROGATE		1
#else
#define HAMMER2_CTL_NOROGATE		0
#endif
#ifdef HAMMER2_NOPASSREFUSE	/* the pass on a device opened read-only */
#define HAMMER2_CTL_NOPASSREFUSE	1
#else
#define HAMMER2_CTL_NOPASSREFUSE	0
#endif
#ifdef HAMMER2_NOSNAPROUTE	/* a snapshot of a remote master, sent to it */
#define HAMMER2_CTL_NOSNAPROUTE		1
#else
#define HAMMER2_CTL_NOSNAPROUTE		0
#endif
#ifdef HAMMER2_NOCONNFIX	/* the dmsg callback installed before the reader */
#define HAMMER2_CTL_NOCONNFIX		1
#else
#define HAMMER2_CTL_NOCONNFIX		0
#endif
/* a second between the reader's start and the callback's usual install */
#ifdef HAMMER2_CONNWAIT
#define hammer2_ctl_connwait()		do {				\
	pr_info("hammer2: reconnect held a second\n");			\
	schedule_timeout_uninterruptible(HZ);				\
} while (0)
#else
#define hammer2_ctl_connwait()		((void)0)
#endif
/*
 * 20 ms before the writer dequeues a client's HM2 DELETE, msglk released,
 * so a frame the peer sent after its own DELETE is read while the state is
 * in the tree and not yet interlocked: kdmsg_state_msgtx() sets
 * KDMSG_STATE_INTERLOCK at the dequeue, and a reader finding it waits for
 * the send's cleanup, which removes the state.  hammer2_rcall_reply()'s
 * closed-call test, reached on demand.  Nonzero when it held, and the
 * writer then reads its queue again; each message is held once.
 */
#ifdef HAMMER2_CLOSEWAIT
#define HAMMER2_CTL_CLOSEHELD		0x80000000U	/* kdmsg_msg flags */
#define hammer2_ctl_closewait(iocom, msg)	({			\
	uint32_t c_ = (msg)->any.head.cmd;				\
	int h_ = 0;							\
	if ((c_ & DMSGF_PROTOS) == DMSG_PROTO_HM2 &&			\
	    (c_ & (DMSGF_DELETE | DMSGF_REPLY)) == DMSGF_DELETE &&	\
	    ((msg)->flags & HAMMER2_CTL_CLOSEHELD) == 0) {		\
		(msg)->flags |= HAMMER2_CTL_CLOSEHELD;			\
		pr_info_once("hammer2: client close held\n");		\
		lockmgr(&(iocom)->msglk, LK_RELEASE);			\
		schedule_timeout_uninterruptible(msecs_to_jiffies(20));	\
		lockmgr(&(iocom)->msglk, LK_EXCLUSIVE);			\
		h_ = 1;							\
	}								\
	h_;								\
})
#else
#define hammer2_ctl_closewait(iocom, msg)	((void)(iocom), (void)(msg), 0)
#endif
#ifdef HAMMER2_NOSNAPSCOPE	/* SNAPDEL limited to the link's own */
#define HAMMER2_CTL_NOSNAPSCOPE		1
#else
#define HAMMER2_CTL_NOSNAPSCOPE		0
#endif
#ifdef HAMMER2_NOSRCGATE	/* a pass's source snapshot never mounted */
#define HAMMER2_CTL_NOSRCGATE		1
#else
#define HAMMER2_CTL_NOSRCGATE		0
#endif

#endif /* !_FS_HAMMER2_OS_H_ */
