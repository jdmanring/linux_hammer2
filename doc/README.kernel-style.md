# Coding style, and a submission to the kernel

The code is written in the style of the BSD kernels, not of Linux. **This is on
purpose. Please do not send a patch that only changes the style.**

## Why

Much of the code comes from DragonFly BSD and from Tomohiro Kusumi's FreeBSD
port. Fixes travel between these trees, and that works only while the same
function looks the same in each. Converting a part would leave two styles in one
driver. If the driver is ever submitted to the kernel, the whole tree is
converted at once, by a script.

## What differs from Linux

| here | in Linux | when submitted |
|---|---|---|
| `return (x);` | `return x;` | converted |
| prototypes without names of the arguments | with names | converted |
| a `typedef` for locks and structures | `struct ...` | converted |
| the second line of an argument list starts with four spaces | tabs, or aligned | converted |
| a long message split over two lines | one line | converted |
| the license tag below the copyright notice, in files that came with it there | in line 1 | converted |
| error numbers are positive inside the module | negative | **stays, and has to be discussed** |

The last row is not about style. The core returns positive numbers everywhere, as
in DragonFly. The functions that Linux calls turn them into negative ones. To
change this would mean an edit in hundreds of places of the core, which none of
the other ports has made. [README.porting.md](README.porting.md) has the details.

## How it is checked

`script/test-checkpatch.sh` runs the kernel's own `checkpatch.pl` and compares
the findings with a list, `doc/checkpatch-baseline.txt`. It fails on a new kind of
finding and when there are more of a known kind, so the difference to Linux
cannot grow unnoticed.

If your change adds a finding, write Linux style where the line is not part of a
BSD function. Otherwise update the list, and say in a comment there which line it
is. Use the `checkpatch.pl` that the first two lines of the list name, because
another version counts differently.

Two compilers and `sparse` check the code too: `script/test-syntax.sh` fails on
any warning in a file of the driver.

## What `checkpatch.pl` does not say

It does not report `BUG_ON` and `panic` when it reads whole files. The driver has
them in these places:

- `KKASSERT` and the lock assertions become `BUG_ON` only in a build with
  `HAMMER2_INVARIANTS=1`. In a normal build they do nothing.
- The message core of the cluster, `kern_dmsg.c`, has one `panic()` from
  DragonFly, for a message number that is used twice.

An error on the disk does not stop the computer: the driver marks the volume as
failed and makes it read-only. New code for Linux uses `WARN_ONCE` and returns an
error.

## License

The code has the BSD 3-clause license, which the kernel accepts
(`LICENSES/preferred/BSD-3-Clause`). The module says `Dual BSD/GPL`, because
Linux offers many of its functions only to modules with a license that is
compatible with the GPL.

How the list of findings grew is in
[history/style-counts.md](history/style-counts.md).
