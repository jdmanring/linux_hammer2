# BSD ports: a volume root has filled takes no removal

A question for Kusumi's three trees and not a patch, since the line it is
about was kept on purpose. `hammer2_remove()` and `hammer2_rmdir()` ask
`hammer2_vfs_enospace()` first and answer `ENOSPC` on its refusal, under a
comment in each that reads "DragonFly has this disabled, see 568c02c60c".

## What follows from it

For root the test refuses at half of the reserve, which is also where root's
own writes stop. A volume that root has filled is therefore at the threshold,
and every `rm` and `rmdir` on it is refused, root's included. The space cannot
be made from inside the filesystem: `bulkfree` frees what removals and
overwrites have let go of, and there may be nothing of either. DragonFly's
commit gives the opposite case as its reason, that removals let the user make
room.

A user who fills a volume meets it later. A user's writes stop at the whole
reserve, so a user's removals are refused there and root's are still taken.

## What was run

On this port, which had carried the test from FreeBSD's, a volume filled by
root refused every removal. It now takes them down to a quarter of the
reserve, where they stop because the flush that commits one needs room as
well. `script/test-enospc.sh` removes half the files of a volume it has
filled, and the verification record has the runs ("A full volume can be
emptied again, and a pass leaves the reserve alone"). In emergency mode the
port refuses none, which is read from its code and was not run.

It was not run on a BSD. There it is read from code.

## Where it stands

Still so on 2026-12-22, read through the forge API: FreeBSD `3df307f7db9d` at
`hammer2_vnops.c:1700` and `:1774`, NetBSD `64095c3947f2` at `:1782` and
`:1869`, OpenBSD `a3747df96660` at `:1749` and `:1839`. DragonFly's head
`6389efeed219` has both under `#if 0`, at `sys/vfs/hammer2/hammer2_vnops.c`
`:1874` and `:1959`. The files are kept in the port's working notes outside
this repository (`linux_hammer2-data/p8-notes/room/upstream/`). The three
trees have issues disabled and take no pull requests, so nothing can be said
of whether it has been raised.
