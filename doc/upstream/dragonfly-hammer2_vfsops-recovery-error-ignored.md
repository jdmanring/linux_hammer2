# A failed freemap recovery is mounted read-write and then forgotten

A read-write mount of a volume whose `freemap_tid` is behind its `mirror_tid`
runs `hammer2_recovery()`, which marks each block of the newer transactions as
allocated. Its result is dropped by the caller:

    if (!hmp->ronly) {
            error = hammer2_recovery(hmp);
            if (error == 0)
                    error |= hammer2_fixup_pfses(hmp);
            /* XXX do something with error */
    }

Three things follow when a block of the tree or of the freemap does not read.

- The volume is mounted read-write with live blocks still marked free.
- The next flush writes a header with `freemap_tid` caught up, so the following
  mount finds nothing to recover and the unmarked blocks stay free for good.
- `hammer2_freemap_adjust()` returns nothing, so even a caller that read the
  recovery's status would not learn of a freemap leaf that failed. A lookup
  that fails with no chain is read as a missing leaf, and a new one is created
  over the range.

On this port the fixture is a volume whose header has `freemap_tid` set to 0
and one byte of an indirect block, or of the freemap leaf, changed
(`script/recovery-refuse.sh`). Before the change both mount read-write and the
first has its header rewritten.

What the port does: the adjust returns its error, the scan keeps every error
and that of the flush at each PFS root, the device is put in error so that no
header follows, and the mount is refused with a message that names the
read-only mount.

A second point, reproduced on DragonFly 6.4: the adjust begins with
`KKASSERT(radix != 0)`, and the scan hands it the blockref of a directory entry
whose name fits in the blockref, which has no block and a radix of 0. The
`X86_64_GENERIC` kernel stopped there, at the mount of a volume whose freemap
was two transactions behind with new files made in between. This port's
`HAMMER2_INVARIANTS` build did too.
