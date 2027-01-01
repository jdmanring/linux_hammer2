KDIR ?= /lib/modules/$(shell uname -r)/build
# A kernel built with clang, which the tailored 7.3.0-rc1-saxum is, with
# thin LTO on top, refuses a module compiled by gcc: kbuild hands the
# module the kernel's own flags and gcc rejects four of them.  Read the
# answer from the tree's config rather than asking the caller to know it.
H2_LLVM := $(if $(filter y,$(shell sed -n 's/^CONFIG_CC_IS_CLANG=//p' $(KDIR)/.config 2>/dev/null)),LLVM=1,)

obj-m += hammer2.o

# The kernel facilities the module links against, which a kernel is not
# obliged to carry: the LZ4 and ZLIB codecs in both directions, since
# HAMMER2 compresses on write and decompresses on read, and xxhash for
# the per-blockref digest.  Checked here, in the kbuild pass where the
# config is visible, so a kernel that lacks one names it at once rather
# than as an undefined symbol at modpost, which is how a 6.15 defconfig
# reported the missing compressor.  CONFIG_MODULES is the sentinel for
# a loaded config: the clean pass reads this file with none.
ifneq ($(CONFIG_MODULES),)	# the build pass; the clean pass loads no config
$(foreach c,LZ4_COMPRESS LZ4_DECOMPRESS ZLIB_DEFLATE ZLIB_INFLATE XXHASH,\
	$(if $(filter y m,$(CONFIG_$(c))),,\
	$(error hammer2 needs CONFIG_$(c), which this kernel does not set)))
endif

# One object per line, not a continuation: script/test-inventory.sh reads
# this file a line at a time, so a wrapped list hides every object after
# the first from the check that each .c is compiled into the module.
hammer2-y += hammer2_io.o
hammer2-y += kern_dmsg.o
hammer2-y += hammer2_iocom.o
hammer2-y += hammer2_remote.o
hammer2-y += hammer2_msgops.o
hammer2-y += hammer2_admin.o
hammer2-y += hammer2_freemap.o
hammer2-y += hammer2_xops.o
hammer2-y += hammer2_bulkfree.o
hammer2-y += hammer2_chain.o
hammer2-y += hammer2_flush.o
hammer2-y += hammer2_cluster.o
hammer2-y += hammer2_subr.o
hammer2-y += hammer2_ondisk.o
hammer2-y += hammer2_savelog.o
hammer2-y += hammer2_inode.o
hammer2-y += hammer2_vfsops.o
hammer2-y += hammer2_strategy.o
hammer2-y += hammer2_vnops.o
hammer2-y += hammer2_ioctl.o
hammer2-y += hammer2_export.o
hammer2-y += hammer2_synchro.o
hammer2-y += hammer2_ccms.o

# ../.. is src/sys, which holds the vendored <sys/tree.h> and <sys/queue.h>.
ccflags-y += -I$(src)/../..

# Carried files only, never hammer2_io.c or hammer2_strategy.c, which are ours. This is the same
# split script/test-syntax.sh makes and for the same reason: a warning about
# DragonFly's own text is not a defect this port may fix in place.
#
# -Wno-implicit-fallthrough: kbuild compiles with -Wimplicit-fallthrough=5,
# which accepts only the `fallthrough` attribute. Upstream marks its switch
# fallthroughs with a /* fall through */ comment, which level 5 does not read.
# Five sites in hammer2_chain.c.
# -Wno-unused-function: kbuild passes -Wunused. hammer2_inode_lock_temp_release()
# and _restore() have no caller here and are not expected to gain one: their
# only caller in either upstream is hammer2_igetv(), which this port rewrote
# on iget5_locked(), where the dance they perform has nothing to race against.
# The reasoning is at that rewrite in hammer2_inode.c. They stay because
# deleting two functions from a carried file is a core edit.
#
# DEFER(the tree is prepared for submission): both become edits to the carried
# text rather than suppressions, in the single conversion that also settles
# BSD style. Converting either one early splits the core into two dialects,
# which is the outcome doc/README.kernel-style.md exists to prevent.
CARRIED_CFLAGS := -Wno-implicit-fallthrough -Wno-unused-function
$(foreach o,$(filter-out hammer2_io.o hammer2_strategy.o,$(hammer2-y)),\
	$(eval CFLAGS_$(o) += $(CARRIED_CFLAGS)))

ifdef HAMMER2_INVARIANTS
ccflags-y += -DHAMMER2_INVARIANTS
endif
ifdef HAMMER2_MALLOC
ccflags-y += -DHAMMER2_MALLOC
endif
ifdef HAMMER2_ATIME
ccflags-y += -DHAMMER2_ATIME
endif
# hammer2_dbg_held_chains(), which names the chain locks the calling task
# holds.  Needs CONFIG_LOCKDEP in the kernel it is built against; without
# it the calls compile away and print nothing.
# The in-kernel exercise of the CCMS lock, two kernel threads taking it
# so lockdep can see its class: nothing else in the module calls it.
# A test build only; script/ccms-lockdep.sh builds and loads it.
ifdef HAMMER2_CCMS_LOCKTEST
ccflags-y += -DHAMMER2_CCMS_LOCKTEST
endif
ifdef HAMMER2_LOCKDEBUG
ccflags-y += -DHAMMER2_LOCKDEBUG
endif
# The negative control for the mount-time folio-size check: a module built
# with this must refuse every mount, naming the numbers.  Never install it.
ifdef HAMMER2_FOLIO_CONTROL
ccflags-y += -DHAMMER2_FOLIO_CONTROL
endif
# The negative control for the CRC check on a DMSG_SPAN_PROTO_2 connection:
# a module built with this verifies no CRC, so the bad frame must pass.
# Never install it; script/cluster-dmsg.sh builds it under H2_CRC_CONTROL=1.
ifdef HAMMER2_NOCRC
ccflags-y += -DHAMMER2_NOCRC
endif
# The HM2 server sends past its window, the negative control of the same
# harness; never install it either.
ifdef HAMMER2_NOWINDOW
ccflags-y += -DHAMMER2_NOWINDOW
endif
# The remote element's negative controls, script/cluster-wire.sh's: the
# client takes feeds past its window and says so once, takes a feed with
# another call's tag or out of its place and a close short of its count,
# and no keepalive is armed, so a silent peer is seen only at a request's
# bound; and a connection's device is freed at once, under a frontend
# that has read its slot.  Never install any of them.
ifdef HAMMER2_NOCLIENTWINDOW
ccflags-y += -DHAMMER2_NOCLIENTWINDOW
endif
ifdef HAMMER2_NOCLIENTSEQ
ccflags-y += -DHAMMER2_NOCLIENTSEQ
endif
ifdef HAMMER2_NOKEEPALIVE
ccflags-y += -DHAMMER2_NOKEEPALIVE
endif
ifdef HAMMER2_NOSLOTGRACE
ccflags-y += -DHAMMER2_NOSLOTGRACE
endif
# And five refusals, each switched off by its HAMMER2_CTL_ term in
# hammer2_os.h: the read-only mount and remount of a PFS with a remote
# element, the pass on a device opened read-only, the routing of a remote
# master's snapshot to that master, SNAPDEL's limit to the link's own
# snapshots, and any mount of a pass's source snapshot.  Never install
# any of them.
ifdef HAMMER2_NOROGATE
ccflags-y += -DHAMMER2_NOROGATE
endif
ifdef HAMMER2_NOPASSREFUSE
ccflags-y += -DHAMMER2_NOPASSREFUSE
endif
ifdef HAMMER2_NOSNAPROUTE
ccflags-y += -DHAMMER2_NOSNAPROUTE
endif
ifdef HAMMER2_NOSNAPSCOPE
ccflags-y += -DHAMMER2_NOSNAPSCOPE
endif
ifdef HAMMER2_NOSRCGATE
ccflags-y += -DHAMMER2_NOSRCGATE
endif
# The dmsg callback's install before the reader starts: HAMMER2_CONNWAIT
# holds the reconnect a second after the reader's start, so a peer's
# LNK_CONN already queued is read first, and HAMMER2_NOCONNFIX installs
# the callback where upstream does, after that.  Never install either.
ifdef HAMMER2_CONNWAIT
ccflags-y += -DHAMMER2_CONNWAIT
endif
ifdef HAMMER2_NOCONNFIX
ccflags-y += -DHAMMER2_NOCONNFIX
endif
# HAMMER2_CLOSEWAIT holds the writer 20 ms before it dequeues a client's HM2
# DELETE, so a frame trailing the peer's close finds its state still in the
# tree and not yet interlocked.
# Never install it.
ifdef HAMMER2_CLOSEWAIT
ccflags-y += -DHAMMER2_CLOSEWAIT
endif

.PHONY: all clean

all:
	$(MAKE) -C $(KDIR) M=$(CURDIR) $(H2_LLVM) modules
clean:
	$(MAKE) -C $(KDIR) M=$(CURDIR) clean
