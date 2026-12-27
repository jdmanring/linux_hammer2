# stat reads no bytes for a file that has some

`hammer2_vop_getattr()` fills `va_bytes` of anything but a directory from
`hammer2_inode_data_count()` (`hammer2_vnops.c:345-353`, read at DragonFly's
head `2adb8d5c8e34`, 2026-12-26, through the forge API), which is the
`data_count` of the inode's blockref. Two files with data read 0 there:

- one of 512 bytes or less, whose bytes are in the inode and count as no
  block, for as long as it stays that size;
- one just written, until a flush of its inode has added the new blocks up.

A program that takes a file of no blocks for one hole then stores it without
its data. GNU tar 1.35 with `--sparse` did so on this port with a file of 512
bytes, whose archived copy was all zeros; a file of 100 bytes came back whole.

Here `->getattr` counts the bytes kept in the inode as whole sectors, which is
what ext4 does with inline data, and adds the bytes written back since the
inode's last flush and the dirty ones in the page cache, bounded by the file's
size. Not reproduced on DragonFly, whose own tar was not tried. The three BSD
ports have the same line.
