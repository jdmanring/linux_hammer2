# What a block that cannot be read back does to the chain above it

Five faults, each met on a sound volume whose disk answers an error, or other
bytes, for a block the driver has used before. The first three and the
fifth are in DragonFly and the three ports, the fourth in the ports alone.

| place | DragonFly `827e994bb9f2` | FreeBSD `3df307f7db9d` | NetBSD `64095c3947f2` | OpenBSD `a3747df96660` |
|---|---|---|---|---|
| the read in `hammer2_chain_modify()` | `hammer2_chain.c:1796` | `:1539` | `:1558` | `:1539` |
| the retry in `hammer2_chain_lastdrop()` | `hammer2_chain.c:523` | `:475` | `:494` | `:475` |
| the refusal in the flush | `hammer2_flush.c:1203` | `:1012` | `:1011` | `:1011` |
| the skipped check in `hammer2_chain_load_data()` | none | `:900` | `:919` | `:900` |

## 1. A modify whose read fails keeps the new place

`hammer2_chain_modify()` allocates a new block, stores its address in
`chain->bref`, and then reads the device buffer the new block lies in. When that
read fails it releases both buffers and breaks out:

- the chain stays `MODIFIED` at an address where nothing was written, and the
  next `hammer2_chain_load_data()` takes what the disk holds there with no check
  code tested, because `MODIFIED` skips the test. For a freemap leaf that is an
  older copy of the map, and blocks in use are given out again;
- `hammer2_io_brelse(&chain->dio)` follows a NULL pointer when the chain had no
  buffer, which is the usual case for a caller with `HAMMER2_MODIFY_OPTDATA`.

The repair is to test `chain->dio` before the release, and to give the chain back
the `bref`, the size and the flags it had when the function was entered.

## 2. A modify copies a block that failed its check

The function returns early when it had to load the data and the load failed. A
chain whose data is loaded and failed its check code is not covered: `chain->data`
is set beside `HAMMER2_ERROR_CHECK`. The damaged block is then copied to a new
place, `chain->error` is cleared, and the flush computes a check code that fits
the damage. The repair is to return `chain->error` for that chain too, unless the
caller passed `HAMMER2_MODIFY_OPTDATA` and will write the whole block.

## 3. The last drop of a removed chain may not end

`hammer2_chain_lastdrop()` finds a chain with no parent and with children in
memory, sets `DESTROY`, flushes it and tries the drop again. The flush refuses a
child in error, and a child whose parent is in error, before `DESTROY` is handed
down. The child keeps `MODIFIED` or `UPDATE`, stays below its parent, and the
drop flushes the parent again without end. A file with unwritten changes that is
removed while one of its index blocks cannot be read is enough: the `sync` that
follows never returns.

A chain being torn down needs no content. The repair is to let the flush go on
when the parent has `DESTROY`, and there to clear `MODIFIED`, `UPDATE`,
`BLKMAPPED` and `BLKMAPUPD` with their counts and write nothing.

## 4. The ports do not check a block that is read again

DragonFly clears `TESTEDGOOD` for a buffer that came from the disk, by
`B_IOISSUED`. The ports left that part out, so a chain that passed its check once
passes for as long as it is in memory, whatever the disk answers later. With the
second fault, one index block damaged on the disk under a mounted volume lost 38
of 200 files on Linux, and `fsck_hammer2`, which had named the block before,
called the volume sound after.

## 5. A sync commits around an inode it could not flush

`hammer2_vfs_sync_pmp()` ignores what `hammer2_inode_chain_ins()`, `_des()`,
`_sync()` and `_flush()` return for each inode (DragonFly's
`hammer2_vfsops.c:2718` to `:2751` at the head of 2026-12-30), and then has the
volume header written, whose own flush had no error. An inode left out this way
may hold one half of a change. On Linux, 40 files were moved into a directory
and one of that directory's index blocks answered an error: after the `sync` and
a new mount, 14 of them were in neither directory, their removal from the old one
committed and their entries in the new one not. The repair here is to write no
header once a flush has met an unreadable block for a chain that is not being
torn down, so that the volume stays at its last commit.

The same happens without any fault of the disk when the freemap refuses the flush
of one inode (`ENOSPC`): with one allocation refused and the power cut after the
`sync`, 40 of 40 moved files were in neither directory, or in both. There the
repair is to leave the header for the next sync, which has the inode again.

The end of the sync has the same fault. The PFS root's index blocks are flushed
one after another, and `hammer2_flush_core()` puts the root into its parent although
one of them was refused, so the next header, this sync's or another PFS's, names
a root with one half of the change. Seven refusals in a row at the 49th of 51
allocations took 40 of 40 files whose two directories were 6000 inodes apart. The
repair is to leave a PFS root alone when anything below it failed.

`hammer2_ioctl_bulkfree_scan()` means to notice that state ("If we have an ENOSPC
error") and cannot, because `hammer2_vfs_sync_pmp()` returns 0 always. Its scan
reads `volsync`, the last header written. Two scans while the flush is refused
room freed 3079 blocks of a file whose data was written and not yet committed,
and the file read as `EIO` once they had been given to another. The scan is
refused `ENOSPC` here. The live topology is no way out, since an inode that is not
in the tree yet is missing from it.
