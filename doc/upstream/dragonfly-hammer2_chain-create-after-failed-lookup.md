# A chain is created after a lookup that failed

`hammer2_chain_lookup()` returns NULL for a key that is absent and for a block
it could not read on the way. The second case sets `*errorp` and leaves
`*parentp` at the chain that failed, with `parent->error` set and
`parent->data` NULL. Five callers create the missing chain without testing the
error:

| function | DragonFly `2adb8d5c8e34` | FreeBSD `3df307f7db9d` | NetBSD `64095c3947f2` | OpenBSD `a3747df96660` |
|---|---|---|---|---|
| `hammer2_assign_physical()` | `hammer2_strategy.c:734` | `:419` | `:425` | `:448` |
| `hammer2_freemap_try_alloc()` | `hammer2_freemap.c:304` | `:277` | `:277` | `:277` |
| `hammer2_xop_inode_mkdirent()` | `hammer2_xops.c:1057` | `:919` | `:919` | `:919` |
| `hammer2_xop_inode_create()` | `hammer2_xops.c:1139` | `:992` | `:992` | `:992` |
| `hammer2_xop_inode_create_det()` | `hammer2_xops.c:1208` | `:1050` | `:1050` | `:1050` |

The lines are those of the lookup. `hammer2_chain_create()` opens with
`KKASSERT(parent->error == 0)`, so a kernel with INVARIANTS panics there, and
one without follows `parent->data` into a NULL pointer. The last function
creates a detached inode and does neither: its insertion fails in a later sync,
after the create has been answered 0.

On Linux the first is reached by an `fsync` of an open file whose inode's block
has left memory when the disk stops answering. A user's program is killed
inside the kernel with the chain's lock held. The repair is to go to the
function's error exit when the lookup returned no chain and an error.

DragonFly has a sixth in `hammer2_sync_insert()` (`hammer2_synchro.c`), which
places its parent by a second lookup and does not read the error. A slave's
index block that fails its check code ends the thread's scan of the slave, the
master's remaining keys are taken for missing, and the first is created below
that block. The three ports have no such file.

`h2_bulkfree_sync()` has a relative of it. When its lookup of a live freemap
leaf fails it prints `live_chain->error`, and `live_chain` is NULL there:
DragonFly `hammer2_bulkfree.c:1050`, the three ports `:900`. The value to print
is `error`.
