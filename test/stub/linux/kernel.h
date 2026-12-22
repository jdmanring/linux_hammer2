/* SPDX-License-Identifier: BSD-3-Clause
 *
 * STUBS. These are NOT the Linux kernel headers and must never be
 * mistaken for them.
 *
 * What the gate that uses them proves: that hammer2_linux.h is
 * syntactically valid C, that its braces and macros balance, that every
 * identifier it defines is spelled consistently, and that no function
 * body references a name the header never introduces.
 *
 * What it CANNOT prove, and this is the larger half: that any kernel
 * function is called with the right argument types, that a primitive
 * behaves as assumed, or that the header compiles against the real
 * headers at all. A stub agreeing with the shim proves the two agree with
 * each other. Only a build against a real kernel answers the rest, and
 * script/test-syntax.sh is the gate that does it.
 *
 * Every prototype here was transcribed from the kernel's own headers so a disagreement is at least likely to show up; a stub written to
 * match the shim rather than the kernel would turn this gate into a
 * mirror. Where a signature was not checked, the comment says so.
 */

#ifndef _H2_STUB_KERNEL_H_
#define _H2_STUB_KERNEL_H_

#include <stddef.h>
#include <stdint.h>

typedef unsigned int gfp_t;
typedef uint8_t u8;	/* include/asm-generic/int-ll64.h:17 */
/* include/linux/minmax.h:105, without its type check */
#define min(x, y)	((x) < (y) ? (x) : (y))
#define DIV_ROUND_UP(n, d)	(((n) + (d) - 1) / (d))
#define min_t(t, x, y)	((t)(x) < (t)(y) ? (t)(x) : (t)(y))	/* include/linux/minmax.h:161 */

#define GFP_KERNEL	((gfp_t)0x01)
#define GFP_NOFS	((gfp_t)0x02)
#define GFP_NOWAIT	((gfp_t)0x02)
#define __GFP_ZERO	((gfp_t)0x04)
#define __GFP_NOFAIL	((gfp_t)0x08)

#define EINTR		4
#define ETIMEDOUT	110

#define __always_unused	__attribute__((unused))
#define __printf(a, b)	__attribute__((format(printf, a, b)))

#define likely(x)	(x)
#define unlikely(x)	(x)

#define READ_ONCE(x)		(*(volatile typeof(x) *)&(x))
#define WRITE_ONCE(x, v)	(*(volatile typeof(x) *)&(x) = (v))
#define barrier()		__asm__ __volatile__("" ::: "memory")

#define BUG()		__builtin_trap()
#define BUG_ON(cond)	do { if (cond) BUG(); } while (0)
/* Statement expressions, so a bare WARN_ON_ONCE(x); as a statement does
 * not warn for an unused value, the way the kernel's own does not. */
#define WARN_ON(cond)	({ int __w = !!(cond); __w; })
#define WARN_ON_ONCE(cond)	({ int __w = !!(cond); __w; })
#define WARN_ONCE(cond, ...)	({ int __w = !!(cond); __w; })
#define BUILD_BUG_ON_MSG(cond, msg)	_Static_assert(!(cond), msg)

/* kbuild passes -DKBUILD_MODNAME on every real build and there is no
 * kbuild here, so hpanic's module-name prefix would not expand without
 * this. Not transcribed from a kernel header: it is what kbuild supplies
 * on the command line. */
#ifndef KBUILD_MODNAME
#define KBUILD_MODNAME	"hammer2"
#endif

int pr_emerg(const char *fmt, ...);
int pr_info(const char *fmt, ...);
int pr_info_ratelimited(const char *fmt, ...);
int pr_warn(const char *fmt, ...);	/* include/linux/printk.h:563 */
/*
 * include/linux/kconfig.h:73 reads an option as built in or a module.
 * The stub reads every option as present, so the code an IS_ENABLED()
 * test guards is the code this gate checks.
 */
#define IS_ENABLED(option)	1
int pr_cont(const char *fmt, ...);
void panic(const char *fmt, ...) __attribute__((noreturn));
void cpu_relax(void);
void dump_stack(void);

/*
 * Transcribed from include/vdso/limits.h at v7.3, which is where the
 * kernel defines it and where <linux/kernel.h> reaches it.  fp_read() and
 * fp_write() compare against it the way upstream's do, so the stub needs
 * it or the shim compiles only in the module build.
 */
#define LONG_MAX	((long)(~0UL >> 1))

/*
 * The varargs type and the name buffer lwkt_create() needs to turn
 * DragonFly's printf-style thread name into what kthread_create() takes.
 * va_list comes from the compiler's own stdarg.h on both sides, and
 * TASK_COMM_LEN is transcribed from include/linux/sched.h at the kernel
 * of record where it is 16.
 */
#include <stdarg.h>
#include <stdbool.h>
#define TASK_COMM_LEN	16
int vsnprintf(char *buf, size_t size, const char *fmt, va_list args);

/*
 * The thread calls lwkt_create() makes.  kthread_create() returns an
 * ERR_PTR and does NOT start the thread; kthread_bind() pins it to a cpu
 * before it runs; get_task_struct() takes the reference that makes
 * kthread_stop_put() a safe join after the thread returns on its own;
 * wake_up_process() is what starts it.  All four from
 * include/linux/kthread.h and include/linux/sched/task.h at the kernel of
 * record.
 */
struct task_struct;
struct task_struct *kthread_create(int (*threadfn)(void *data), void *data,
    const char *namefmt, ...);
void kthread_bind(struct task_struct *k, unsigned int cpu);
struct task_struct *get_task_struct(struct task_struct *t);
void put_task_struct(struct task_struct *t);	/* include/linux/sched/task.h:129 */
extern struct task_struct *current;
int wake_up_process(struct task_struct *p);
int kthread_should_stop(void);
void kthread_stop_put(struct task_struct *k);
#define IS_ERR_VALUE(x) ((unsigned long)(void *)(x) >= (unsigned long)-4095)
#define IS_ERR(ptr) IS_ERR_VALUE((unsigned long)(ptr))
#define PTR_ERR(ptr) ((long)(ptr))

/*
 * ncpus is this, from include/linux/cpumask.h at the kernel of record.
 * lwkt_create() binds a worker to repidx % ncpus when it is given one.
 */
unsigned int num_online_cpus(void);

#endif
