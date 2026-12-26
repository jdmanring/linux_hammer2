# The synchronization thread asserts a parent an inode can have lost

`hammer2_sync_slaves()` ends a directory by stamping the directory's own inode
on the slave. It takes the inode's chain and the chain's parent with
`hammer2_inode_chain_and_parent()` and asserts the parent (`hammer2_synchro.c:692`,
read at DragonFly's head `2adb8d5c8e34`, 2026-12-26, through the forge API). The
scan before it holds no inode lock, so a frontend can remove the inode and a
sync can write the removal while the scan runs. The inode's cluster then still
names its chain, and the chain has no parent.

On this port, where the assertion had been made an early return, the state was
met by a removal of 20,000 files beside a SLAVE, and `script/bad-copy.sh` makes
it on purpose. A return that keeps the chain locked is as wrong as the
assertion: the flush at the end of the pass waits for the lock its own thread
holds. Here the chain is unlocked and dropped, the inode is not stamped and the
pass counts as failed, so the next one looks again.

Not reproduced on DragonFly, whose thread takes its locks through the same
functions; read from its source alone. No patch is staged, since what a failed
stamp should tell the pass is DragonFly's to choose. The three BSD ports have no
synchronization thread.
