# A refused backend change is reported as made

On a volume without room, `hammer2_chain_modify()` answers
`HAMMER2_ERROR_ENOSPC` to whatever asked for it. Eight places between a system
call and the media drop that status, and three more leave a half-made change
behind it. The lines are DragonFly's at `e8d31c975795`, 2026-12-24, and the three
ports carry the same.

| where | what is dropped | what follows |
|---|---|---|
| `hammer2_xop_inode_chain_sync()`, `hammer2_xops.c:1585` | the deletion of a block past the new size | the new size is written and the block stays; a later extend reads the old bytes back |
| `hammer2_xop_inode_destroy()`, `hammer2_xops.c:1386` | the deletion of an unlinked inode | the inode and its blocks stay for good |
| `hammer2_xop_nrename()`, `hammer2_xops.c:773` | the deletion of the name being replaced, its error overwritten by the next `hammer2_chain_next()` | `rename()` answers 0 and the directory holds the name twice |
| `zero_write()`, `hammer2_strategy.c:1299` | the deletion of a block overwritten with zeros | the file keeps its old bytes and the write is reported good |
| `hammer2_inode_chain_sync()`, `_chain_ins()`, `_chain_des()`, `hammer2_inode.c`, "XXX return error somehow?" | the flag that says the work is owed, cleared before the attempt and not put back | no later sync tries again: a new file is lost at the unmount |
| `hammer2_xop_inode_flush()`, `hammer2_flush.c:1331` | the flush of the inode's own chains | `fsync()` answers 0 |
| `hammer2_flush_core()`, where the parent's modify fails | the way back down: `UPDATE` is set on the child again, `ONFLUSH` on nothing above it | no later flush reaches the child |
| `hammer2_chain_indirect_maintenance()`, "(ignore deletion error)" | the deletion of an emptied indirect block, after `UPDATE` was cleared | the parent names the block as it was before it was emptied |

| half-made | what is left | what follows |
|---|---|---|
| `hammer2_xop_nrename()`, `hammer2_xops.c:636` | the entry is deleted from its directory before its new name has a block and a slot | the file has no name and cannot be reached |
| `hammer2_chain_create()`, the modify of a chain it has just inserted | the chain stays in the parent without a block | in memory alone, since nothing marked it for the flush; read from the code, and no run has shown a reader meeting it |
| the link call, `hammer2_vnops.c:1588` | the link count, raised whatever the backend answered; in the three ports also the two directories' counts at a refused rename (FreeBSD's `hammer2_vnops.c:2210`) | a link count that no name accounts for |

A retry needs two more things. `hammer2_xop_inode_create_ins()` answers
`EEXIST` for an inode an earlier try inserted before its flush failed. And an
inode queued again while it still carries `SYNCQ_PASS2` restarts the sync that
queued it, without end, so it is queued after the flag is cleared.

This port reads them with an allocator told to refuse
(`script/refused-writes.sh`, `fail_alloc_after`). Not run on DragonFly.
