Contributing
============

This is a port, not a new filesystem. That shapes what is useful here.
[CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md) says how we treat each other.

## The most useful thing you can do

Look for a mistake in how the port was designed. `doc/README.porting.md` lists
the decisions and the reasons for them. These four carry the most weight, and
nobody outside the project has reviewed them yet:

- the sleeping locks behind `hammer2_spin_*`,
- the chain and inode lock, which is our own and not one of the kernel's,
- the folio that is held for as long as `DIO_GOOD` is set,
- the positive error numbers inside the module.

A report that says "this cannot work, because ..." is welcome without a patch,
above all from somebody who knows HAMMER2 on another system.

## Ground rules

**Follow the BSD ports.** When there is a choice, do what
[freebsd_hammer2](https://github.com/kusumi/freebsd_hammer2),
[netbsd_hammer2](https://github.com/kusumi/netbsd_hammer2) or
[openbsd_hammer2](https://github.com/kusumi/openbsd_hammer2) does, and say
which one you followed. The aim is a fourth port that reads like the other
three, so that fixes travel between them. If a change has to differ
from all three, give the reason in the commit message.

**Do not edit the core only to make it look like Linux code.** Changes from
DragonFly have to be merged into it later, and each edit makes that harder. Put
what has to differ in `hammer2_os.h` or `hammer2_compat.h`. Where the core
itself has to change, mark the line `XXX`, as the BSD ports do, so that the next
merge finds it. `doc/PORT_DIFFERENCES.md` describes the larger edits,
file by file.

**The style is BSD, on purpose.** See `doc/README.kernel-style.md` before
sending a patch that converts `return (x);` to `return x;`. The whole tree
converts at once, at submission, or not at all.

**Every new check comes with the run that showed it failing**, named in the
commit message. A check that nobody has seen fail may not test anything.

**Every change comes with the gate that would have caught it.** There are
eighteen gates. Fourteen need no kernel tree and no virtual machine, though some
want a C compiler, `python3`, `vale`, or `dash` or `busybox`. `test-syntax.sh` and
`test-checkpatch.sh` need the tree of the kernel of record, and
`test-fixtures.sh` and `test-enospc.sh` a virtual machine. A gate that lacks
what it needs says COULD-NOT-RUN. The first table of `doc/README.testing.md` says
what each one checks and needs. A patch that
changes behavior with no way to observe the change is hard to review and
harder to keep.

## What a change has to touch

| you changed | also change | the check that notices |
|---|---|---|
| any file under `src/` | its line count in `doc/README.status.md`, "What is in the tree"; every `file:line` in `doc/` that pointed at a line you moved | `test-inventory.sh`, `test-citations.sh` |
| a file that came from DragonFly | mark the line `/* Linux */`, or `XXX` where it is a compromise; describe a larger edit in `doc/PORT_DIFFERENCES.md` | `test-provenance.sh` for a file kept byte for byte; none for the description |
| the number of `XXX` marks in a file | `doc/README.status.md`, "How many places differ from the original" | `test-inventory.sh` |
| a new `.c` or `.h` file | its row in "What is in the tree", with where it came from; for a `.c`, `hammer2-y` in `src/sys/fs/hammer2/Makefile` and a line in `script/test-syntax.sh` | `test-inventory.sh`, `test-provenance.sh` |
| a new `DEFER(...)` mark, or its text | the table under "What is left out on purpose" in `doc/README.status.md`, with the same text | `test-inventory.sh` |
| a new module parameter, or its default | its row in `doc/PARAMETERS.md`. One that only tests use goes inside `#if defined(HAMMER2_LOCKDEBUG)` and in `doc/PARAMETERS_DEBUG.md`, not there | `test-inventory.sh` for the row, none for the default |
| a new line in the kernel log that a user can meet | `doc/KERNEL_MESSAGES.md` | none |
| a new file under `test/` or a new script | its row in `doc/README.testing.md`, and a script that runs it | `test-inventory.sh` |
| what the driver can do | `README.md`, `doc/WHAT_WORKS.md`, `doc/CAPABILITIES_MATRIX.md`, `doc/README.capabilities.md` | none |

## Before sending

`sh script/pre-push-check.sh` runs all of these but the two that need a virtual
machine, `test-fixtures.sh` and `test-enospc.sh`, and says at its end what
failed and what could not run, or `gates and 11 selftest(s) pass`. One by one:

    $ bash script/test-inventory.sh
    $ bash script/test-citations.sh
    $ bash script/test-history.sh
    $ bash script/test-provenance.sh
    $ bash script/test-absence.sh
    $ bash script/test-shim.sh
    $ bash script/test-ccms-lock.sh
    $ bash script/test-transport.sh
    $ bash script/test-syntax.sh
    $ bash script/test-checkpatch.sh
    $ bash script/test-vectors-contract.sh
    $ bash script/test-posix.sh
    $ bash script/test-doc-prose.sh
    $ bash script/test-tools.sh
    $ bash script/test-fixtures.sh
    $ bash script/test-enospc.sh
    $ bash script/test-report.sh
    $ bash script/test-reverts.sh
    $ bash script/test-syntax.sh --selftest
    $ bash script/test-checkpatch.sh --selftest
    $ bash script/test-provenance.sh --selftest
    $ bash script/test-doc-prose.sh --selftest
    $ bash script/test-report.sh --selftest

Most of them take a second or two and need no network. The first five are what a
change of a document alone can break. They check that the lists claiming to cover
`src/` are complete. They check that every `file:line` citation in `doc/`
resolves to the line it names, that every changelog row's commit hash
resolves with a matching subject, that the version every state document
names is the newest row's, and that a commit taking back recent work says
why.

`test-shim.sh`, `test-ccms-lock.sh`, `test-transport.sh`, `test-syntax.sh` and
`test-checkpatch.sh` need a toolchain. `test-syntax.sh` wants the kernel of
record, pinned as `KERNEL_REF` in that script. With any other kernel it says
COULD-NOT-RUN, because a result from the wrong kernel is not a result about this
code. The oldest kernel the module builds on is the same version, stated by an
`#error` in `hammer2_os.h`, and the two move together. Set `KDIR` to point at
another tree, and `H2_KERNEL_REF` to check another version on purpose.
`test-checkpatch.sh` finds `checkpatch.pl` by the same search, so it needs the
kernel of record present or `CHECKPATCH` pointed at one.

Every gate exits 2 when it could not run. That is not a failure and must not be
recorded as one.

## Sending

Open a pull request against `main` at
<https://github.com/jdmanring/linux_hammer2>. Its template asks which port you
followed and how the change was checked. One change goes into one pull request.
A security problem does not go there: see [SECURITY.md](SECURITY.md).

## Licensing

BSD-3-Clause, matching DragonFly and the BSD ports, and listed in the
kernel's own `LICENSES/preferred/`. By sending a patch you agree to it
being distributed under that license. Add yourself to `CONTRIBUTORS` in
the same patch if you want to be listed.

## Upstream

HAMMER2 is Matthew Dillon's, and the three existing ports are Tomohiro
Kusumi's.

Nothing here is filed upstream by anyone but the author, and fixes to
carried code are staged as patches under `doc/upstream/` rather than
sent.

**A staged patch is not finished until it says where it stands against
upstream.** Every file under `doc/upstream/` has to be named by a
document beside it, and `script/test-inventory.sh` fails if one is not.
That note carries three things: whether the code is still that way at
upstream's current head and how that was checked, what was searched for
and where, and what could not be searched.

The note keeps us from sending a fix that upstream has made already or has
decided against. Kusumi's three repositories take no issues and no pull
requests, so finding nothing there says nothing. DragonFly's bug tracker has to
be searched by hand: write down whether you did.
