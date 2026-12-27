# Two moves of directories, the second committed without the first

A sync that restarts takes only the dependency groups marked PASS2. That is
safe while operations that depend on each other share an inode, since a shared
inode merges their groups. Two moves of directories can depend on each other
and share none:

    mv X/W/Z q/Z        group {W, q, Z}
    mv X     q/Z/Y/X    group {X's parent, Y, X}

The second is valid only after the first. When both are made while a sync is in
its first stage, with W, q and Z already flushed by it and X's parent, X or Y
still on the SYNCQ, `hammer2_inode_setdepend_locked()` marks the second group
PASS2 and leaves the first alone. The restart then commits the second move
without the first. On the media X is inside Y, Y inside Z, Z inside W and W
inside X, and no path from the root reaches any of them. The next sync commits
the first move and repairs it, so the damage lasts if the machine stops
between the two.

| | DragonFly `2adb8d5c8e34` | FreeBSD `3df307f7db9d` | NetBSD `64095c3947f2` | OpenBSD `a3747df96660` |
|---|---|---|---|---|
| the restart passes over other groups | `hammer2_vfsops.c:2547` | `:1714` | `:1820` | `:1675` |
| the rename's `hammer2_inode_lock4()` | `hammer2_vnops.c:2087` | `:2137` | `:2098` | `:2141` |

The repair is to mark the moved directory's group at the rename, after
`hammer2_inode_lock4()` returns:

    if (ip->meta.type == HAMMER2_OBJTYPE_DIRECTORY && fdip != tdip) {
            hammer2_spin_ex(&ip->pmp->list_spin);
            if (ip->flags & HAMMER2_INODE_SIDEQ)
                    ip->depend->pass2 = 1;
            hammer2_spin_unex(&ip->pmp->list_spin);
    }

A plain file's move needs none of this, since nothing is reached through it.
