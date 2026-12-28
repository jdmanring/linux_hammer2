# A copied inode keeps the block table of another inode of its number

`hammer2_sync_replace()` treats a SLAVE's inode and the source's of the same
number as two states of one file. It copies the inode up to `u.blockset` and
keeps the SLAVE's table (`hammer2_synchro.c:1045`, read at DragonFly's head
`e196244f5ce9`, 2026-12-27, through the forge API). Where the source's inode has
`HAMMER2_OPFLAG_DIRECTDATA`, it copies the whole inode, and the file's bytes
land on the table (`:1053`). The other direction is handled: the table is
cleared when the flag goes away (`:1039`).

Two different files can have one number. A master that is made anew under the
cluster id of a lost one counts from `HAMMER2_INODE_START` again, while the
SLAVE still holds the lost one's files.

A file of blocks over a directory: the recursion inserts the file's block at
key 0 into the directory's table. Where that table is full,
`hammer2_chain_create_indirect()` is asked to split a directory's index blocks
together with a file's block, and builds an indirect block past the 64 bits of
the key space. On this port the SLAVE's thread then stopped on the assertion on
`live_count` in `hammer2_chain_create()`, and the next `sync` did not return.

A small file over an inode with a table: a chain of the old table that is in
memory stays under the inode, flagged `HAMMER2_CHAIN_BLKMAPPED`, with no table
naming it. The next flush that deletes or updates it does not find it in
`hammer2_base_delete()`, which panics. The blocks stay allocated until a
bulkfree. This one was met on this port in a two-host cluster.

Here the inode is deleted and the source's inserted, as for two different keys,
where the SLAVE's has a table and the source's is of another type or has the
flag. Driven on this port alone, by the step `again` of `script/bad-copy.sh`.
Not reproduced on DragonFly. The BSD ports have no `hammer2_synchro.c`.
