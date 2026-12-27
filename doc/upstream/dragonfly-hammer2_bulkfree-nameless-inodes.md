# A file removed while open keeps its blocks for good after a crash

`hammer2_inode_unlink_finisher()` keeps a removed file's inode on the media
with a link count of 0 while a vnode holds it ("retain the inode on the media
for now", `hammer2_inode.c`, read at DragonFly's head `2adb8d5c8e34`,
2026-12-26, through the forge API). The last close takes it off. A crash before
that leaves an inode no directory entry names. Nothing in the format lists it,
no mount looks for it, and bulkfree finds its blocks referenced, so they stay
allocated.

Read on this port with 20 files of 1 MiB removed while open, one sync and a
power cut: 20 inodes with no name and 20,864 KiB in use after a mount and two
bulkfrees. The same is left by a crash between an ordinary remove's transaction
and the last release of its inode.

Here the bulkfree scan, which reads every inode, notes the numbers of those
with a link count of 0. After the scan each number is looked up again in the
PFSs mounted from the device. One that is in memory is left alone: it is open,
or on its way out. One that is not, and still reads a link count of 0, is
marked as the last close would mark it, and the next sync deletes it. The
format does not change. Not reproduced on DragonFly. The three BSD ports carry
the same function.
