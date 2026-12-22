# BSD ports: a loaded block's data pointer is stored with no ordering

A note for Kusumi's three trees and not a patch, since each has its own
primitive for the store. `hammer2_chain_load_data()` runs under a chain lock
of any type, a shared one included. It tests the block's check code, sets
`chain->error` when the test fails, and then stores `chain->data`.
`hammer2_chain_lock()` on another processor, holding the same lock shared,
returns at once when `chain->data` is set, and its caller reads
`chain->error` and the data.

The two shared holders are ordered by nothing but the pointer. On a processor
that reorders stores or loads, arm64 for one, the second holder can see the
pointer and the error as it was before the test, and use a block whose check
code failed. For a block made by `hammer2_io_new()` it can see the bytes from
before the zeroing. On amd64 stores and loads keep their order and nothing is
wrong but for a compiler that would swap the two stores. DragonFly has the
same lines and runs on amd64 only.

This port stores the pointer with release and reads it with acquire at the two
tests outside the I/O interlock. The BSD forms would be FreeBSD's
`atomic_store_rel_ptr()` and `atomic_load_acq_ptr()`, NetBSD's
`atomic_store_release()` and `atomic_load_acquire()`, and OpenBSD's
`membar_producer()` and `membar_consumer()`.

## How it was found, and what was not shown

The Linux kernel's data-race detector, KCSAN, reported the pair eleven times in
a run of xfstests generic/013, 068 and 089, both sides in read-ahead workers
reading one inode's chain. That shows the two accesses meet. The wrong order
was not seen: every machine here is x86, and it is argued from the code.

## Where it stands

Read on 2026-12-22 in the local clones, at the heads the forge API names:
FreeBSD `3df307f7db9d`, `hammer2_chain.c:776`, `:823` and `:923`; NetBSD
`64095c3947f2`, `:795`, `:842` and `:942`; OpenBSD `a3747df96660`, `:776`,
`:823` and `:923`. The three trees have issues disabled and take no pull
requests, so nothing can be said of whether it has been raised.
