Documents
=========

Find your question and open the file beside it. A search of this page for a
word of the question is the fastest way.

## Use the module

Making, mounting and repairing volumes.

| question | file |
|---|---|
| How is a volume made, mounted, snapshotted, replicated and checked? | [USER_GUIDE.md](USER_GUIDE.md) |
| What does a line of the kernel log mean, and what is to be done? | [KERNEL_MESSAGES.md](KERNEL_MESSAGES.md) |
| Which settings does the module have, and what does each do? | [PARAMETERS.md](PARAMETERS.md); those that only the tests use: [PARAMETERS_DEBUG.md](PARAMETERS_DEBUG.md) |
| What does a word mean: PFS, chain, freemap, lease, gate? | [GLOSSARY.md](GLOSSARY.md) |
| What works, what works with a caution, and what is missing? | [WHAT_WORKS.md](WHAT_WORKS.md) |
| What can an operator enable today, and what are the limits? | [CAPABILITIES_MATRIX.md](CAPABILITIES_MATRIX.md) |
| What does the port guarantee to something built above it? | [README.capabilities.md](README.capabilities.md) |
| What are the limits today, and which faults did earlier versions have? | [STATUS_SNAPSHOT.md](STATUS_SNAPSHOT.md) |
| What does the port guarantee against corruption, and how does clustering authenticate? | [SECURITY_MODEL.md](SECURITY_MODEL.md) |
| What performance should an operator expect, and how was it measured? | [PERFORMANCE.md](PERFORMANCE.md) |
| How is the module packaged (DKMS, module order, initramfs)? | [PACKAGING_NOTES.md](PACKAGING_NOTES.md) |
| What does a root filesystem need from the driver, and where does each need stand? | [ROOTFS_MILESTONES.md](ROOTFS_MILESTONES.md) |
| How does the driver compare with OpenZFS, Btrfs, bcachefs and the cluster file systems? | [COMPARISON.md](COMPARISON.md) |
| How does an AI assistant help somebody use the module? | [../AGENTS.md](../AGENTS.md) |
| How is a security problem reported? | [../SECURITY.md](../SECURITY.md) |

## Read or change the source

Start with ARCHITECTURE.md.

| question | file |
|---|---|
| How is the DragonFly source carried, where is the shim boundary, and which symbols does a first reading start from? | [ARCHITECTURE.md](ARCHITECTURE.md) |
| In which source file is behavior X, `fsync` for example? | [ARCHITECTURE.md](ARCHITECTURE.md#where-a-first-reading-starts) for an operation, [PARAMETERS.md](PARAMETERS.md#read-and-change-one) for a setting |
| What does the stack look like at a glance, from the VFS to the block layer? | [ARCHITECTURE.md](ARCHITECTURE.md) (the diagram), [IO_MODEL.md](IO_MODEL.md) (DIO detail) |
| What does the DIO layer do on Linux, and which sizes are the format's? | [IO_MODEL.md](IO_MODEL.md) |
| What did this port change in one carried file, and why? | [PORT_DIFFERENCES.md](PORT_DIFFERENCES.md) |
| Why was a port decision taken the way it was? | [README.porting.md](README.porting.md) |
| What does this port drop, disable or defer against DragonFly, and is each one a decision? | [DROPS_AND_DISABLES.md](DROPS_AND_DISABLES.md) |
| What did Dillon design, and where does this port stand against each part of it? | [DESIGN.md](DESIGN.md) |
| Why BSD style in a Linux tree, and what would a mainline submission change? | [README.kernel-style.md](README.kernel-style.md) |
| Where did each file under `src/` come from, and is it a byte-for-byte carry? | [provenance.csv](provenance.csv) |

## Run the tests

Start with REPRODUCIBILITY.md.

| question | file |
|---|---|
| How is a clean machine taken from stock Linux plus QEMU to green gates? | [REPRODUCIBILITY.md](REPRODUCIBILITY.md) |
| How is each gate run, what does it need, what does a fleet script measure? | [README.testing.md](README.testing.md) |
| What does one script or test program do, step by step? | [README.harnesses.md](README.harnesses.md) |
| What is the style gate's baseline count? | [checkpatch-baseline.txt](checkpatch-baseline.txt) |

## The cluster

The three design notes, in the order they build on each other, and the lock
that came with the source.

| question | file |
|---|---|
| How does the synchronization pass copy a master to a slave, and what did each of its changes measure? | [SYNC_DESIGN.md](SYNC_DESIGN.md) |
| How is an element on another host reached, what does the wire carry, and what may a peer ask for? | [CLUSTER_PROTOCOL_DESIGN.md](CLUSTER_PROTOCOL_DESIGN.md) |
| How do masters on several computers share one writer? | [LEASE_PROTOCOL.md](LEASE_PROTOCOL.md), the rules as built |
| Why is the lease made that way, and what was turned down? | [LEASE_PROTOCOL_DESIGN.md](LEASE_PROTOCOL_DESIGN.md) |
| What was the cache coherency protocol, and what would completing it have to prove? | [CCMS_DESIGN.md](CCMS_DESIGN.md) |
| Where does each CCMS claim come from, and what does the original actually say? | [CCMS_REFERENCE.md](CCMS_REFERENCE.md) |
| What are the CCMS thread lock's transitions, with pre- and postconditions? | [CCMS_TRANSITIONS.md](CCMS_TRANSITIONS.md) |

## Follow the project

What exists, what comes next, and how work reaches other trees.

| question | file |
|---|---|
| What does the driver do today, and what read it? | [README.status.md](README.status.md) |
| What are the milestones, and where is the tree against them? | [README.roadmap.md](README.roadmap.md) |
| What does each step after 1.1 contain? | [ROADMAP_STEPS.md](ROADMAP_STEPS.md) |
| What landed, in which commit, verified by what? | [../CHANGELOG.md](../CHANGELOG.md) |
| What does a release promise, and which are tagged? | [RELEASE_POLICY.md](RELEASE_POLICY.md) |
| How is the carried core kept in step with upstream after a release? | [README.maintenance.md](README.maintenance.md) |
| How does work found here go back to DragonFly and the BSD ports? | [UPSTREAM_ENGAGEMENT.md](UPSTREAM_ENGAGEMENT.md) |
| What is staged for upstream, and where does each item stand against their head? | [upstream/README-provenance.md](upstream/README-provenance.md) |
| What does each write-up for DragonFly and the BSD ports say, one file for each fault? | the folder [upstream/](upstream/) |

## Look something up in the past

Kept as it was written. None of these pages says what holds today.

| question | file |
|---|---|
| What was measured, when, with what, and what did it find? | [history/verification-record.md](history/verification-record.md) |
| Can a stranger work from these pages, and who tried? | [reports/documentation-2026-12-31.md](reports/documentation-2026-12-31.md) |
| How were the cluster's parts built, and which run read each? | [history/cluster-build-up.md](history/cluster-build-up.md) |
| How did each test come to be, and what was wrong with it? | [history/testing-notes.md](history/testing-notes.md) |
| Which counts is each script judged by, and what did it read on the way? | [history/harness-notes.md](history/harness-notes.md) |
| How did the count of style findings grow, and why? | [history/style-counts.md](history/style-counts.md) |
| How was each milestone up to 1.0 met, and why was each decision taken? | [history/roadmap-met.md](history/roadmap-met.md) |
| What was measured, tried and argued before each decision on the port? | [history/porting-decisions.md](history/porting-decisions.md) |
| Which notes on the port's decisions are out of date? | [history/porting-notes.md](history/porting-notes.md) |
| What did the status page say about its own numbers? | [history/status-notes.md](history/status-notes.md) |
| Which designs of the cluster protocol were tried and refused, and why? | [history/cluster-note-reviews.md](history/cluster-note-reviews.md) |
| What was not verified and not measured in September 2026? | [history/readiness-audit-2026-09-25.md](history/readiness-audit-2026-09-25.md) |
| What did the lockdep report of the full-volume defect look like? | [enospc-lockdep.txt](enospc-lockdep.txt) |
| What was the history rewrite, and how does an old hash map to a new one? | [history/README.md](history/README.md) |
| What did the port plan, API map, license and portability audits say before the import? | [research/README.md](research/README.md) |

## When two pages disagree

`README.status.md` is the authority on what exists and what has been
verified. Where two documents disagree, the one that a test checks is right,
and the other is a defect to fix.
