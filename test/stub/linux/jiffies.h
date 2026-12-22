/* SPDX-License-Identifier: BSD-3-Clause - stub, see linux/kernel.h */
#ifndef _H2_STUB_JIFFIES_H_
#define _H2_STUB_JIFFIES_H_
extern unsigned long jiffies;
#define HZ 1000
#define time_after(a, b) ((long)((b) - (a)) < 0)
#endif
