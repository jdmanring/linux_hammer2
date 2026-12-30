# What a block that cannot be read back does to the chain above it

Four faults, each met on a sound volume whose disk answers an error, or other
bytes, for a block the driver has used before. The first three are in DragonFly
and the three ports, the fourth in the ports alone.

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
