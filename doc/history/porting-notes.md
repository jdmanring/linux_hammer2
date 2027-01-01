# Notes from the porting page, to 2026-12-31

Parts of `doc/README.porting.md` that no longer hold or that told how something
was found out. Kept as they were written. See
[README.porting.md](../README.porting.md) for the decisions of today.

## Reading the kernel, not guessing at it

The kernel tree of record on this machine is a headers package: the
`include/` hierarchy is complete and the `fs/` and `block/` directory
skeletons are there, but no `.c` file is. Both trees present were checked
on 2026-08-26 and neither ships one.

That is a fact about the tree and not about the question. Every one of
those files is published at the tag `KERNEL_REF` names, so a question
about what a kernel function actually does is answerable in one fetch,
and the answer is the kernel of record's rather than a nearby version's.
Three questions were settled that way the same day: whether HAMMER2 can
mount through `get_tree_bdev()` (`fs/super.c`, `fs/btrfs/super.c`),
whether `M_WAITOK` can be made not to fail (`mm/slub.c`), and whether
`bdev_file_open_by_path()` reflects `BLK_OPEN_WRITE` into `f_mode`
(`block/bdev.c`, `fs/file_table.c`). The last had been a `DEFER` on the
grounds that the file could not be read.

So: a question about kernel behavior is not a `DEFER` candidate merely
because the source is not on disk. Compiling proves a field exists and
never what sets it, and reading a BSD port proves what BSD does. Cite the
file and the tag in the comment, as those sites do, since a reading from
an unnamed version is worth about as much as a guess.

## The gate needed a Kbuild define before a file could include <linux/module.h>

`arch/x86/include/asm/ftrace.h` refuses to compile under
`CONFIG_FUNCTION_TRACER` unless `CC_USING_FENTRY` is defined, and that
header is reached the moment a file includes `<linux/module.h>`. Kbuild
defines it beside `-mfentry` (the kernel `Makefile`, `CC_FLAGS_USING`,
read at the kernel of record). `script/test-syntax.sh` now passes the
define and not the flag: `-mfentry` is codegen and the gate is
`-fsyntax-only`, and gcc rejects `-mfentry` outright without `-pg`, which
would have taken the second compiler out of the gate to buy nothing.

## An upstream defect was carried rather than fixed, its end

The code is carried unchanged anyway, because the rule that keeps the four
trees readable side by side does not have an exception for defects, and
because the refusals in `hammer2_get_tree()` and `hammer2_reconfigure()`
mean nothing calls it. The fix is staged in `doc/upstream/` as two patches,
one against DragonFly and one against the three ports, which is where
work waiting to be filed upstream goes. They are not applied here.
