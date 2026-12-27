# The last drop of a chain flushes it under a lock it has not counted

`hammer2_chain_drop()` takes the lock of a chain whose last reference it is
giving up with `hammer2_mtx_ex_try()`, and `hammer2_chain_lastdrop()` runs
under that with `chain->lockcnt` at 0. Every other lock of a chain is counted,
and the count is what keeps `chain->data`. For a chain that has no parent and
still has children the function calls `hammer2_flush()`
(`hammer2_chain.c:519`, DragonFly at `67ef6765af9f`, 2026-12-27, read through
the forge API).

`hammer2_flush_core()` lets go of the chain and takes it again to get its
locks in order: `ref_hold` (count 1), `unlock` (0, the data goes),
`lock` (1, the data is read), `drop_unhold` (0, the data goes). The mutex is
still held and `chain->data` is NULL. A chain that is MODIFIED then has its
check code computed from it.

A parentless chain is MODIFIED at its last drop only if nothing flushed it
after it was deleted, and the inode sync flushes a removed inode's chain under
a counted lock. No path that skips that is known in DragonFly, so this is a
weak spot and not a reproduced crash. In this port a change that left out the
flush of an inode the same sync had removed met it twice, as a NULL pointer
read in `hammer2_flush_core()` under `hammer2_chain_drop()`.

The repair counts the lock for the length of the flush:

    atomic_add_int(&chain->lockcnt, 1);
    hammer2_flush(chain, HAMMER2_FLUSH_TOP | HAMMER2_FLUSH_ALL);
    hammer2_chain_unlock(chain);
    return (chain);	/* retry drop */

The three BSD ports have the same lines.
