# A PFS nobody has mounted has its next inode number written as zero

`hammer2_flush_core()` writes `chain->pmp->inode_tid` into the `pfs_inum` of
every PFS root it flushes (`hammer2_flush.c:901-904`, read at DragonFly's head
`2adb8d5c8e34`, 2026-12-26, through the forge API). `hammer2_vfs_root()` sets
that counter from the root when the PFS itself is mounted
(`hammer2_vfsops.c:2005-2021`), and nothing sets it before. A mount of another
PFS on the device makes the `hammer2_pfs_t` of each PFS there and starts its
synchronization threads. Where the thread changes a SLAVE's root, the flush
writes 0 over the number the pass copied.

On DragonFly, from the source alone, that is the SLAVE's number and not the
MASTER's, since its pass writes to the slave only. It matters when that SLAVE is
made a MASTER: its first create takes `HAMMER2_INODE_START`, a number an old
file has. On this port the pass takes a snapshot of the master, which changes
the master's root too, and there the fault was met: of 60 creates 60 were
refused `EEXIST`, and 60 old files that were in memory were gone after a
remount.

Here the counter is raised, never lowered, from `pfs_inum + 1` where
`hammer2_pfsalloc()` adds an element, beside the transaction id. Not reproduced
on DragonFly. The three BSD ports have the same flush and the same seeding, and
no synchronization thread to flush an unmounted PFS's root.
