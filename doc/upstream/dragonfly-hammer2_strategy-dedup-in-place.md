# The live dedup shares a block with a file that is written in place

`hammer2_assign_physical()` asks `hammer2_dedup_lookup()` for a block of the
same content whatever the file's check setting, and takes the answer as "the
data is on the media". Two things go wrong. The lines are DragonFly's
`hammer2_strategy.c:760` and `:782` at `e8d31c975795`, 2026-12-24; the three
ports have the same.

- `hammer2_chain_modify()` ignores the block offered when it modifies in
  place: a chain with `CHECK_NONE` that no snapshot holds, one already
  `MODIFIED` and not yet recorded, and a full volume in emergency mode. The chain keeps its old
  block, the caller has cleared the data pointer and writes nothing, and the
  file keeps its old bytes. With a check code, the code is that of the new
  bytes, so the block no longer reads.
- A file with `CHECK_NONE` that did take a shared block carries
  `HAMMER2_CHAIN_DEDUPABLE` in memory alone. Once the chain has been dropped
  and read again the flag is gone, the next write goes in place, and the other
  file's block changes under its check code.

And `hammer2_chain_resize()`, called first when the sizes differ, gives the
chain a block nobody writes. When the modify that follows cannot mark the
shared one, the chain keeps that block.

What the port does: a file whose check setting is `CHECK_NONE` neither looks
for a block nor offers one; a found block is taken in one modify, which sets
the size as well; and the data is written when the chain did not take the
block. The setting is read once for a block's write, since
`hammer2_ioctl_inode_set()` changes it under the inode's lock and the write
holds none: a fix that tests the setting at the lookup and names the block from
a second read has the same fault again whenever the two differ.

Read on this port by `script/refused-writes.sh`: before the change a file
without check codes rewritten with another file's bytes read back its old
ones, and rewriting one that shared a block after a remount made the other file
unreadable. Not run on DragonFly.
