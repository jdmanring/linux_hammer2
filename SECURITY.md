# Reporting a security problem

Use GitHub's private form: open the
[Security tab](https://github.com/jdmanring/linux_hammer2/security) of this
repository and choose "Report a vulnerability". Only you and the maintainer see
what you write there. You need a GitHub account. Do not open a public issue or a
pull request for it. Say:

- which version you have: the output of `git log -1 --format=%h` and `uname -r`,
- what somebody can do with the problem, and what they need for it,
- the smallest steps, or the smallest image, that show it.

One person maintains this project, so no answer time is promised.

Only the newest version is fixed. [doc/RELEASE_POLICY.md](doc/RELEASE_POLICY.md)
says what a version promises.

Faults that are known and not repaired yet stand in
[doc/STATUS_SNAPSHOT.md](doc/STATUS_SNAPSHOT.md#limits-on-one-machine), in the
open.

## What is a security problem here

- **A damaged or hostile image** that crashes the kernel, or that writes or
  shows memory of the kernel, when it is mounted or read.
- **A user without root** who reads, changes or deletes what the file's owner
  and mode forbid, or who stops the machine.
- **A computer on the cluster link** that gets more than
  [doc/SECURITY_MODEL.md](doc/SECURITY_MODEL.md) says it gets. Two limits
  there are known: a link without TLS does not check who is on the other side,
  and a computer with a cluster's key is trusted by the whole cluster.
- **Wrong data returned without an error**, though check codes are on.

Mounting needs root, so do not mount an image from somebody you do not trust
on a machine that matters, with this or any other file system in the kernel.

## What goes to somebody else

- A problem in the tools `newfs_hammer2`, `hammer2` or `fsck_hammer2` belongs
  to [hammer2-utils](https://github.com/kusumi/hammer2-utils).
- A problem that DragonFly BSD has too belongs to DragonFly as well. Report it
  here all the same: the maintainer passes it on.
