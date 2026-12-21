# Releases

## Versions and tags

A version names a milestone on the roadmap, not a calendar release:
the first two numbers say how far along `doc/README.roadmap.md`'s ladder
the driver is, and the third is the point release inside it
(`CHANGELOG.md`, the header). Every row of `CHANGELOG.md` pins the
commit that delivered it, and `script/test-history.sh` checks that each
pin resolves. A row's last cell names the gate or run that verified it,
which no gate reads: the five rows from 0.7.47 to 0.9.0 have no such
cell and name their runs inside the delivered cell or, for 0.9.0, under
0.7.49 and 0.7.50.

The scheme is not Semantic Versioning. A second number that moves says
a milestone's exit criteria were met, not that an interface broke, and
a third that moves says one more verified deliverable landed. What a
release may change is the next section, and it holds whatever the
numbers do.

A tag marks a milestone's closure, the commit its version row pins.
`v1.0.0` is the first; `v1.1.0` is due when P8 closes. `v1.0.4` is the
one point release that was tagged, and it stays as published, since a
tag someone has fetched is not taken back. `git tag -l 'v*'` lists
them. Every other point release is a changelog row, not a tag: to
evaluate a known state, check out the commit the newest row pins rather
than the branch head, which can be ahead of every row.

## What a 1.x release promises

Every release whose first number is 1 keeps these. The exceptions
each item names are the only ones, and a row that takes one says so in
its own text and names what moved.

- **The media.** A volume this driver writes stays readable by DragonFly
  and by every port that reads HAMMER2 today, and passes DragonFly's
  `fsck_hammer2`. A new on-disk meaning is an extension, named as one
  with what an old reader does with it before any code is written (the
  roadmap's completion-plan rules), and the row that adds it names it.
- **The ioctls.** A command keeps its number and its argument's layout,
  both of which are upstream's (`hammer2_ioctl.h`; RECLUSTER's argument
  keeps upstream's 256 bytes by a static assertion). A release may add
  a command, as the seven cluster commands were added after 1.0.0, and
  may add a refusal of an input or state the command could never act on
  safely, as 1.0.134 made the writing commands answer `EIO` on a device
  in error. Such a refusal is named in its row. The seven cluster
  commands are held to this as well: the cluster item below covers the
  mount options, the lease's parameters and the wire, not these.
- **Mount options and parameters.** `emerg` and the carried tunables
  in the table under "Module parameters" in `doc/PACKAGING_NOTES.md`,
  `cluster_meta_read` through `debug`, keep their names and meanings.
  The port's own parameters that page points to (the synchronization
  pass's, the I/O layer's and the read-only counters) keep their names;
  what one does may change, in a row that says so. A default may
  change, in a row that says so. The parameters built only with
  `HAMMER2_LOCKDEBUG` or `HAMMER2_INVARIANTS` are test instruments and
  carry no promise.
- **The cluster.** The `cluster_` mount options, the lease's parameters
  and the cluster's messages on the wire are a development surface
  until 1.1.0: both ends of a link run the same release, and a release
  before 1.1.0 may change any of them. From 1.1.0 they join the list
  above.
- **Behavior.** A fix may change what an operation does when the old
  behavior was wrong, durability first: 1.0.102 made `fsync` commit the
  PFS it names where it had left the blocks unreachable until the next
  sync. The row says what an application sees differently.
- **The kernel.** The floor is the kernel of record, enforced by an
  `#error` in `hammer2_os.h`. It moves only when the kernel of record
  moves, in a row that says so, and while development continues the tree
  never carries code for two kernels at once. Once it is complete, shims
  for the last few longterm kernels are the one exception, and the only
  backward compatibility the module carries. A kernel the floor leaves keeps the last row that
  built on it, and that row takes no fixes (below): 7.3's is 1.0.168,
  since 1.0.169 moved the floor to 7.4.

## Which releases get fixes

One line of development, `main`, and the newest row on it. A defect is
fixed there and ships in the next point release; nothing is backported
to an older row or tag. A distribution that needs a fix on an older
state takes the commit that fixed it, which its row names.

## Upstream

Patches and reports for DragonFly BSD and for Tomohiro Kusumi's ports
and userland are drafted in `doc/upstream/`, each with a record of where
it stands at upstream's head and what was searched (`test-inventory.sh`
fails on one without it). They are filed by the maintainer;
`doc/UPSTREAM_ENGAGEMENT.md` has the rules.
