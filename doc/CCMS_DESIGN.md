# Cache coherency (CCMS): what it was, and why it is not built

CCMS was to let several computers cache the same file and tell each other when a
copy went stale. DragonFly began it and took it out of its build in March 2015.
**Nothing of it runs here or in DragonFly.** One piece is carried, a lock that
only its own test takes (`hammer2_ccms.c`; [CCMS_TRANSITIONS.md](CCMS_TRANSITIONS.md)). A
cluster of this driver works without it, by letting one computer write at a time
([LEASE_PROTOCOL_DESIGN.md](LEASE_PROTOCOL_DESIGN.md)).

This page records what is known of the original and what somebody would have to
prove who completes it.

| question | section |
|---|---|
| What happened to the original code? | [What became of the original](#what-became-of-the-original) |
| Which states and locks did the design have? | [What the original defines](#what-the-original-defines) |
| What is in this tree? | [What the port carries today](#what-the-port-carries-today) |
| Which ways are there to build it, and what speaks against each? | [Alternatives](#alternatives-and-what-each-would-have-to-prove) |
| What is still open? | [What this note does not settle](#what-this-note-does-not-settle) |

The sources are DragonFly at `250a8b4` and Dillon's design document of 2015, read
on 2026-10-10 and 2026-10-11. `script/test-ccms-lock.sh` and
`script/ccms-lockdep.sh` test the carried lock. "P3", "P8" and the like are steps
of the project's plan ([GLOSSARY.md](GLOSSARY.md)).

## What became of the original

The plan's P3 asked for the MESI state machine in `hammer2_ccms.c` to be
ported. There is no state machine to port. DragonFly took the file out of
its build in `94491fa098` ("hammer2 - locking revamp", 2015-03-22), whose
message says the container "will be used again when we get cache coherent
in, but for now it isn't needed", and deleted the coherency half in the
same commit. The half that survives is a recursive shared/exclusive thread
lock with no caller in any of the four trees.

The deleted half is worse than absent. `ccms_rstate_get()`, the function
that was to resolve a local lock against remote grant state, has this body
in the version the commit removed:

    static void
    ccms_rstate_get(ccms_lock_t *lock, ccms_cst_t *cst, ccms_state_t state)
    {
            /* XXX */
            cst->state = state;
    }

It assigns the requested state to the granted state. A caller reading
`cst->state` after it gets back what it asked for. Dillon's own comment on
the function says it "can be used to upgrade or downgrade the state",
which the body does not do.

The front end that calls it is written, and this is the part worth
reproducing. `ccms_lock_get()` acquires the three local locks in a fixed
order, topology then attribute then data, and only then resolves each
against the remote state:

    if (lock->req_t)
            ccms_thread_lock(&cino->topo_cst, lock->req_t);
    if (lock->req_a)
            ccms_thread_lock(&cino->attr_cst, lock->req_a);
    if (lock->req_d)
            ccms_thread_lock(&cino->data_cst[0], lock->req_d);

    if (lock->req_t > cino->topo_cst.state)
            ccms_rstate_get(lock, &cino->topo_cst, lock->req_t);
    else if (cino->topo_cst.state == CCMS_STATE_INVALID)
            ccms_rstate_get(lock, &cino->topo_cst, CCMS_STATE_ALLOWED);
    ...

Its comment states the ordering rule and why: local locks first, then the
remote resolution, because "once the local locks are established the CST
grant state cannot be pulled out from under us". It also states the
deadlock contract, which is the design's most interesting sentence: if
`ccms_rstate_get()` blocks it "will release all local locks and set the
FAILED bit", the remote grants are still acquired, and because the local
locks were lost the caller must loop. `ccms_lock_get()` carries the
`goto again` for it and `ccms_lock_put()` releases the three in reverse.

So the front end is a specification, and the loop, the ordering and the
failure contract are all reproducible. What is missing is the one step it
delegates.

The whole block sits under `#if 0`, and it would not compile if the guard
were removed. `ccms_lock_get()` dereferences `lock->cino` as a
`ccms_inode_t *`, and no such type is defined anywhere in the tree at that
revision: `command grep` over `hammer2.h`, `hammer2_ccms.h` and the three
files that would use it finds the name only in the header's prose and in
these two functions. The `data_cst[0]` it indexes is likewise a member no
structure declares. What the revision does define is a `ccms_cst_t` named
`cst` inside `struct hammer2_chain_core`, and a `ccms_cst_t` named
`topo_cst` inside `struct hammer2_inode`, whose comment says the attribute
CST "is embedded in the chain (`chain.cst`) and aliased w/ `attr_cst`".
The front end was written against a shape the same revision does not have.

So the original protocol is not a specification that can be reproduced
whole. What the source holds is the vocabulary, the state names, the type
flags, the three-way split, and the front end's ordering and failure
contract. The remote grant step behind them was never written, in any
tree, at any revision.

This is the fact the rest of the note rests on, and it changes what P3
can be. "Reproduce the original protocol before weighing a modern
replacement" is a rule this tree keeps, and it is satisfiable here for
everything except the one function the design turns on. That function
cannot be reproduced; it has to be designed, and a design is a decision
the maintainer takes rather than one this document can settle by reading.

## What the original defines

Read from `hammer2_ccms.h` before `94491fa098`. The header is the whole of
the surviving specification.

### States

    CCMS_STATE_INVALID      0   unknown cache state
    CCMS_STATE_ALLOWED      1   allow subsystem (topology only)
    CCMS_STATE_SHARED       2   clean, shared, read-only
    CCMS_STATE_EXCLUSIVE    3   clean, exclusive, read-only

Four states, not four MESI letters. The header calls it "an extended MESI
model" and puts the extensions in the type flags rather than in the state
number, so the mapping is not one to one: there is no state for Modified,
and `ALLOWED` is a topology-only state with no MESI counterpart at all.

### Type flags

    CCMS_TYPE_INHERITED     0x01   state inherited, not granted by the controller
    CCMS_TYPE_MODIFIED      0x02   associated with EXCLUSIVE
    CCMS_TYPE_MASTER        0x04   EXCLUSIVE+MODIFIED, slaves may cache unsynced state
    CCMS_TYPE_SLAVE         0x08   SHARED, mastered elsewhere, not yet synchronized
    CCMS_TYPE_QSALVE        0x10   slaved data also present in a quorum of masters
    CCMS_TYPE_RECURSIVE     0x80

`QSALVE` is spelled that way in the header and in every revision of it.
The misspelling is carried rather than corrected here because it is the
name a reader of the upstream file will search for.

The flags carry what MESI's letters carry in a flat model, and two of them
carry more. `MASTER` says slaves may be holding state this node has not
synchronized, which is a statement about other nodes rather than about
this one's cache line. `QSALVE` says the data is in a quorum of masters,
which is a statement about the cluster's agreement rather than about any
cache. Neither is expressible as a MESI state, and both are load-bearing:
a node that cannot tell `SLAVE` from `QSALVE` cannot tell whether the copy
it holds has been agreed.

### The two lock layers

`ccms_cst` is the persistent cache state, one per object or per topology
range, holding `state`, `type`, a `count` whose sign selects shared
(positive) or exclusive (negative), an `upgrade` count, a `blocked` flag
and the owning thread. The comment requires high-level CST locks to be
obtained top-down, and permits the structural spin to be taken
bottom-up for race-to-root flag updates.

`ccms_lock` is the active front-end request, holding three CST pointers
(`topo_cst`, `attr_cst`, `data_cst`), the requested states `req_t`, `req_a`
and `req_d`, and an inclusive key range `key_beg` to `key_end` that
applies to the data state. So a single front-end operation resolves
against three separate cache states at three granularities: the topology
path to the object, the object's attributes, and a byte range of its data.

That three-way split is the part of the original worth keeping whatever
the agreement procedure turns out to be. It is what lets a read of one
range not conflict with a write of another, and it is the reason the
protocol needs a key range rather than a per-inode state.

### The topology requirement

The header states a precondition that is not a locking detail:

> To operate properly the VFS must maintain a complete directory topology
> leading to any given vnode/inode either open or cached by the system.
> The vnode/namecache subsystem does not have to implement this but the
> VFS (aka HAMMER2) does.

Coherency is granted over subtrees and inherited down them, so a node that
cannot name the path from the cluster root to an object cannot decide
which grant covers it. This port keeps a complete topology: `hammer2_chain`
holds every chain from the volume root down, and the inode and chain
structures carry the parent links the recursion needs. The requirement is
met, and it is met by the core rather than by anything added for
clustering.

## What the port carries today

No part of the coherency layer, and one part of CCMS: the surviving
thread lock, carried into the build at 1.0.6 as `hammer2_ccms.c`, 323
lines, and `hammer2_ccms.h`, 177 lines. This section said the opposite
when the note was first written, and the change is the thing that makes
reading it back necessary: the note was written before the carry, and the
carry is what the P3 row's code half turned out to be.

`command grep` over `src/` for `ccms_cst`, `ccms_lock`, `ccms_domain`,
`CCMS_STATE` and `CCMS_TYPE` now returns lines in exactly those two
files, 46 of them, and no line anywhere else. So the split the note
describes below is unchanged and is now written into the tree: the thread
lock is present, and the coherency half is not.

What that changes about this note is one thing and it is not small.
Alternative A below ("carry the surviving `hammer2_ccms.c` and add the
coherency half") is no longer a proposal, because the carry has happened:
the 311 lines the note counts at `250a8b4` are 323 here with the port
edits the origin table records, and they build and link. What remains of
A is its second half, the agreement procedure, and the argument A makes
against itself stands unchanged: the lock has no caller in this tree
either, `ccms_thread_lock()` is called only from `ccms_thread_lock_upgrade()`
inside the same file, and the port's `mtx` already provides the recursive
exclusive hold, the shared re-lock and the upgrade that
`hammer2_inode_lock_temp_release()` and `_restore()` use. Read A's
provenance argument as applying to that: the lock is in the build because
the carry was the recorded work, not because anything calls it.

The only other mention is a comment in `hammer2.h` recording that the
FreeBSD port deletes the dmsg/iocom/ccms layer and that this port follows
it there, which it still does: what came in is one file of the layer, not
the layer.

What the port does carry, and what a coherency layer would sit on:

- `hammer2_cluster.c`, 480 lines, with `hammer2_cluster_check()` restored
  from DragonFly's. It decides a cluster's validity from the PFS's master
  count, and its quorum logic is upstream's rather than the FreeBSD port's
  reduced version.
- `hammer2_synchro.c`, 1176 lines when this was written and 1450 now, carried. It drives the core over
  `kprintf`, `KKASSERT`, `tsleep`, `wakeup`, `kmalloc` and `kfree` and
  calls no `kdmsg` function, so it runs with no transport. Measured by
  `script/cluster-sync.sh`, which keeps a SLAVE on a second local device
  in step with its MASTER, and `script/cluster-quorum.sh`, which reaches
  the quorum a two-MASTER cluster is decided by.
- The node types. `pfs-create` takes the five types a cluster element can
  be, and `hammer2_cluster_check()` reads them. The state model's six
  roles are the original's; the port's ioctl accepts five, which is the
  set the three BSD ports and DragonFly agree on.

So the port has the topology, the node types, the local quorum decision
and the synchronization thread. It has no cache state, no grant, and no
way to ask another node for one: what 1.0.6 added is the thread lock the
grants would be resolved under, which is a lock and not a grant.

## What "completing CCMS" has to decide

Four decisions, in the order they constrain each other. Each is the
maintainer's, and each names what it blocks.

### 1. What the grant is granted over

The original answers this, and the answer is not one placement but three.
The revision before `94491fa098` puts a `ccms_cst_t` named `topo_cst` in
`struct hammer2_inode`, and a `ccms_cst_t` named `cst` in
`struct hammer2_chain_core`, and its comment on the inode says the
attribute CST "is embedded in the chain (`chain.cst`) and aliased w/
`attr_cst`". So topology state lives on the inode, attribute state on the
chain, and the two are the same storage seen under two names.

The data state is the one the revision does not place. `ccms_lock_get()`
indexes `cino->data_cst[0]`, an array member no structure in that revision
declares, and the `ccms_inode_t` it reaches through is undefined. The
header's key range, `key_beg` to `key_end`, is on the lock rather than on
the CST, which is consistent with one CST per range and settles nothing:
the array's shape is not written down anywhere, and the `[0]` index is the
only use of it in the tree. What would settle it is a revision that
defines `ccms_inode_t`, and there is none.

What that leaves here is a real decision, and it is narrower than it first
looked. The topology and attribute halves have a placement the original
chose, and a port can follow it. The data half has none, and the port's
`hammer2_chain` is the structure that already covers a key range and
already has a parent, so it is where a range state would go. That is the
larger change of the two: it puts a state field on a structure the core
allocates and frees on every block, and the chain is the hottest structure
in the driver. The churn reading in `doc/history/roadmap-met.md` (twenty thousand
files under a hundred directories, four writers, create 12 to 13 s) is
the control that would move if the field cost anything.

### 2. Where the agreement procedure lives

The original answers this too, and this section said otherwise until
2026-10-10, when the answer was found in the design document itself. It
listed three positions as though the choice were open and none of them
the design's. Two of the three are not: the "cluster controller" is
ruled out by the sentence that puts the state on the masters, and the
lease is a replacement considered before the original had been read. The
section is rewritten below, and the version it replaces is described at
the end of it rather than deleted, because a reader who saw the first
version in a changelog or a commit message will look for it here.

The design document is Matthew Dillon's, dated 2015-04-03 (v3), on the
DragonFly users list, and it names the shape in one sentence:

> **Cache sub-protocol** - This is the MESI sub-protocol which runs
> under the Quorum protocol. This protocol is used to maintain cache
> state for sub-trees to ensure that operations remain cache coherent.

So the layer is specified as *layered*, not as a choice: the MESI state
machine asks, and the quorum protocol answers. There is no separate grant
authority to design, and the three "agreement positions" this note
offered were the note's error rather than the design's silence. The same
document's status table says it plainly on its first page:

```
* Clustering core
  - Quorum Protocol    - under development
  - Cache coherency    - not specced yet
```

"Not specced yet" is a statement about *this document's* coverage of the
cache half, next to "under development" for the quorum it names as its
substrate. It is not an invitation to choose a different substrate.

Three further facts come from the same document and each settles
something this note had listed as open:

- **Who holds state.** "The servers hosting the MASTERs are also
  responsible for keeping track of the cache state." So the masters,
  not a controller node. The document uses the word "controller" exactly
  once, for an administrative actor: "The administrative controller may
  preemptively downgrade a leaf with insufficient administrative rights."
- **Preemption exists in the design.** That sentence is the answer to
  the liveness problem this note treated as a separate decision:
  "Depending on administrative rights this protocol may or may not allow
  a leaf node in the cluster to hold a cache element indefinitely." A
  grant that can block the cluster is a grant that may be taken back
  without negotiation, by policy.
- **A leaf's state is already revocable.** The proxy protocol: a leaf
  with insufficient rights "may only be allowed to maintain partial MESI
  cache state or perhaps none at all (since cache state can block other
  machines in the cluster). Instead a leaf with insufficient rights will
  have to make due with a preemptive loss of cache state and any allowed
  modifying operations will have to be forwarded to the proxy."

What is therefore actually open is narrower and different. The quorum
protocol's own body is written in no tree of the original's, and the
MESI layer runs under it. This port's substrate is P8's: a majority of
the masters grants one of them the term it writes in
(`doc/LEASE_PROTOCOL_DESIGN.md`). The administrative-rights
policy is a knob the design explicitly leaves to administration and the
port can defer. What is *not* open is the protocol's shape.

"Runs under the Quorum protocol" is worth reading precisely, because it is
the sentence that closes the question. The document's own `QUORUM
OPERATIONS` section says the quorum is masters voting *amongst themselves*
for commit, with the client excluded from that path on an explicit argument,
while the client "must still validate the quorum (and obtain MESI cache
states)" for reads and ownership is transferred when "cache state ownership
is shifted from one client to another," which the masters serialize through
the same two-phase machinery. A cache grant is therefore not a quorum vote;
it is a state transfer that the commit protocol orders, served by the master
that owns the object. That is also what every comparable system does:
`doc/CCMS_REFERENCE.md` surveys GFS, Lustre, Ceph, NFSv4, SMB2/3, GPFS and
Spanner and finds coherence authority held per object or subtree in all of
them, with the quorum reserved for leadership and commit. HAMMER2's answer
is the field's answer, and a per-grant vote would be a design none of them
uses.

The version of this section that stood from the note's first commit until
2026-10-10 said the original "does not make this decision for us, because
it never made it," and offered three positions: a cluster controller
that arbitrates grants, a per-grant quorum vote, and a lease. The second
turned out to be the design, described less precisely; the first and
third were alternatives invented in the note. The error was writing the
section from the surviving source files, which contain no such sentence,
without reading the design document the roadmap cites for the direction.
The document was one link away, named in the list of
sources in this project's unpublished plan, the handoff (`GLOSSARY.md`), and reading
it took one fetch.

In the masters, by a quorum vote per grant, which is what the state
model's S6 invariant ("exclusive ownership cannot exist simultaneously at
two authoritative nodes") requires. No controller, so no single point,
and every grant costs a round trip to a quorum. The original's `MASTER`
and `SLAVE` flags describe this shape.

By lease, where a node holds exclusive state for a bounded time and the
state expires if it cannot renew. This is the only one of the three that
satisfies the state model's S7 invariant ("lost communication must
eventually invalidate ownership that can block the rest of the cluster")
without a separate mechanism, because expiry is what a lease does. It
also needs a clock whose disagreement between nodes is bounded, which is
a new requirement on the cluster and is not in the original at all.

The roadmap's rule that the original protocol is reproduced before a
modern replacement is weighed applies to this decision and cannot be
satisfied as written, for the reason the first section gives. What can be
reproduced is the vocabulary and the three-way split; what has to be
chosen is the procedure. The honest statement is that this is new design
at a boundary the original left open, not a port.

### 3. What a grant is checked against locally

The surviving thread lock resolves a local lock against `cst->state`, and
the deleted `ccms_rstate_get()` was to set that field. Whatever replaces
it has to answer, for a request, whether the locally held state covers it
and what has to be asked for if it does not. The port has no such check
today, and the four states plus six flags are the vocabulary it would be
written in.

The one property that must hold and is easy to get wrong: a grant that is
inherited (`CCMS_TYPE_INHERITED`) is not a grant this node made, so it
cannot be downgraded by this node's own decision. The header says grants
"can be recursively inherited, minimizing protocol overhead", and the
inheritance is exactly where a node would wrongly believe it owns
something.

### 4. What happens to a grant when its holder goes away

The state model's S7, and the scenario list names it directly as "MESI
holder disconnects". The surviving source has no answer:
`ccms_cst_uninit()` is a `KKASSERT` and an empty `if` whose body is
`/* XXX */`. The *design* does answer it, and this section treated the
source's silence as the design's until the document was read.

Three answers are available. Two of them are in the design document:

- **Preemptive downgrade by policy.** "The administrative controller may
  preemptively downgrade a leaf with insufficient administrative rights
  without giving it a chance to synchronize any modified state back to
  the cluster." This is the answer for a *leaf*, and it is
  unconditional: a leaf cannot block the cluster, because the cluster may
  take its state back.
- **Deletion recorded by the proxy.** "When the link is lost to the
  proxy, the proxy automatically forwards a deletion of the state to the
  other nodes based on what it has recorded." So a leaf reached through a
  proxy does not leave a dangling grant, and the design puts the burden
  on the proxy rather than on the dead node.
- **Quorum agreement, for a MASTER.** The remaining case, a *master*
  that holds exclusive state and becomes unreachable, is the one the
  document does not spell out. It falls under the quorum protocol, which
  the document marks "under development," so its answer is P8's to give
  and not CCMS's.

So this is not a third decision for the maintainer. It is two rules
already written, both about leaves, and one open question that belongs to
the quorum protocol's design rather than to this one.

An earlier version of this section offered "released on an orderly
disconnect and held until an epoch change on an abrupt one" as a
distinct answer. That is the behavior the first bullet above has, so it
was the design described less precisely rather than a separate option.

## Alternatives, and what each would have to prove

The rule the roadmap sets is that a decision changing distributed commit
semantics stops at a design note "with alternatives and what each would
have to prove". This section is that, with a correction to what counts
as an alternative here.

Two of the four below are *not* alternatives the design document leaves
open, and are kept only to record that they were considered and why they
are not. B is the design as written. C is a modern replacement, which
Rule 11 of the project's own handoff forbids weighing before the original
is implemented and validated: "Do not use a modern algorithm merely
because it is fashionable... do not replace HAMMER2's quorum/MESI
mechanisms with Raft without first implementing and validating the
original semantics." So the real alternatives are A and D: carry the
lock and build the half the design names, or do not build it and say so.
B is what "build it" means, and C is deferred by rule rather than
rejected on merit.

### A. Carry the surviving `hammer2_ccms.c` and add the coherency half

What it is: the 311-line thread lock at `250a8b4`, carried here at 1.0.6
as 323 lines with the port edits the origin table records and building
against the kernel of record, and then the agreement procedure written
behind it. The first half is done; what is left of this alternative is
the second, which is the same procedure alternatives B and C write.

What it would have to prove: that the thread lock has a caller. It has
none in any of the four trees, and it has none here either:
`ccms_thread_lock()` is called only by `ccms_thread_lock_upgrade()` in
the same file, so the carried file is a lock nothing acquires. The port
already has a recursive exclusive hold, a shared re-lock and a
shared-to-exclusive upgrade on DragonFly's `mtx`, carried as a primitive
of the shim's own, used by `hammer2_inode_lock_temp_release()` and
`_restore()`, and judged on the churn reading in `doc/history/roadmap-met.md`.
A second recursive lock sitting under a coherency layer that does not
exist yet is a lock with two possible futures and no present use, and the
`mtx` already here covers what it offers. The carry happened because it
was the recorded work and it is upstream's file; whether it stays is the
question this alternative now asks, and the answer on the evidence is
that it should come out with the drop of `hammer2-y` unless a caller
arrives with the procedure.

### B. Put the state on the chain and the procedure in the masters

What it is: a `ccms_cst`-shaped field on `hammer2_chain`, the four states
and six flags as the vocabulary, and grants decided by a quorum of
masters over the transport.

What it would have to prove: that a state field on the chain does not
cost the paths that never cluster. The chain is allocated and freed on
every block, and the churn reading in `doc/history/roadmap-met.md` (twenty thousand
files under a hundred directories, four writers, create 12 to 13 s) is
the control that would move if the field did. It would also have to prove
that a per-grant quorum round trip is affordable on the write path, and
that the `MASTER` flag's claim about unsynchronized state held by slaves
stays true across a synchronization pass, which is what
`hammer2_synchro.c` does and what `cluster-sync.sh` measures.

### C. Lease-based ownership, no controller

Deferred by Rule 11, not rejected on merit, and the distinction matters
for a reader deciding later whether to revisit it.

What it is: exclusive state held for a bounded time, renewed while the
holder is live, expiring otherwise, with the four states kept as the
local vocabulary and the six flags kept as the description of what the
cluster believes.

Why it is not an alternative now: the project's own handoff, Rule 11,
forbids weighing a modern replacement before the original mechanism is
implemented and validated. The design document also already contains the
property a lease is usually adopted for. "Depending on administrative
rights this protocol may or may not allow a leaf node in the cluster to
hold a cache element indefinitely. The administrative controller may
preemptively downgrade a leaf" is a preemptive revocation, decided by
policy rather than by a clock, and it needs no bounded skew between
machines. A lease would trade a policy decision for a timing assumption
the port cannot measure here, which is a worse trade on this evidence.

What it would have to prove if it is ever revisited: that the rates of
two nodes' clocks differ by less than the lease allows. When this was
written the port had no second host to read that on; P8's lease reads it
on two and assumes 500 parts per million
(`doc/LEASE_PROTOCOL_DESIGN.md`, section 8). It would also
have to prove that expiry cannot revoke a grant whose holder is alive and
mid-write, the failure that turns a lease into data loss rather than a
liveness fix. Fencing tokens and lease epochs are the standard pairing
for that failure and are named here so a later reader does not have to
rediscover them.

### D. Do not build it, and say so

What it is: record that CCMS is unavailable, name the reason, and stop.

What it would have to prove: nothing, and that is the point. The state
model's S6 and S7 are properties of a cluster, and this port had no
second host when this was written. It has since: `cluster-wire.sh` runs
two and `cluster-three.sh` three, and P8 built a lease on them that
decides which one master may write. That lease grants one mount the whole
PFS and keeps no cache state, so S6, one exclusive owner of a cached
object, is still held by nothing here. A coherency layer whose invariants are not
exercised is a layer whose invariants are not known to hold, and the
capability table's rule is that the port is never reported as providing a
guarantee it cannot provide.

This alternative is the one that costs nothing and is honest, and it is
the one that should be taken unless the maintainer decides the design is
worth writing ahead of the transport. The two are not exclusive: the
vocabulary, the three-way split and the four decisions above can be
recorded now, as this document records them, and the code can wait for
the instrument that would judge it.

## The compatibility and versioning position

The roadmap's rule is that a change to on-disk meaning is an extension
with a written design, a compatibility and versioning plan, and what an
old reader does with it.

Nothing in this note changes on-disk meaning, and the reason is
structural rather than a promise. CCMS state is cache state: it describes
what a node believes about data that is already on the media, and it is
reconstructed rather than read back. The original says so in the
header's first paragraph, "persistent cache management state", where
persistent means it survives a mount rather than that it is stored in the
format. A node that loses its state asks for it again; a node that never
had it asks for it for the first time.

The format's own cluster vocabulary is already on the media and is already
read here: a cluster is PFS roots sharing a `pfs_clid`, which the mount path
matches on (`hammer2_vfsops.c`, where a volume whose PFS root carries the
same `pfs_clid` joins the mount), and the node type is a `pfs_types[]` entry
on the PFS root, which `hammer2_cluster_check()` reads to count masters for
its quorum. So a coherency layer adds no field to the media, and an old
reader of this port's media sees what it sees now.

The one place that could change is if a grant had to be durable across a
crash, which would put it in the format. The original does not do that
and this note does not propose it. If a later step needs it, that step
stops at a design note of its own under the same rule.

## What this note does not settle

- Where the data state lives. The topology and attribute placements are
  the original's and are recorded above; the data half has no placement in
  any revision, and the chain is where a range state would go. The
  `ccms_lock` in `hammer2_ccms.h` before `94491fa098` gives the lock a key
  range, `key_beg` to `key_end`
  (the DragonFly revision before `94491fa098`, `sys/vfs/hammer2/hammer2_ccms.h:171-172`),
  which is consistent with one CST per range; the carried header keeps `ccms_cst`
  and no lock; neither version
  of the design document mentions a key range on the lock, and neither
  places the structure.
- Whether the layer is built before the quorum protocol. The document
  names the cache layer as running *under* the quorum, and the quorum is
  P8, so the layer is a dependency of P8 and not of the transport alone.
  This is the correction to the previous version of this note, which put
  the transport (P5, P6) in that position and called the choice open.
- Whether the surviving thread lock stays. It is carried and building as
  of 1.0.6, so this is no longer "whether it is carried at all" but
  whether it earns the place it now has. Alternative A argues it does
  not, on the ground that it has no caller here and the `mtx` already
  covers what it offers, and the argument is the same one it made when the
  carry had not happened.
- Whether `ccms_lock_get()`'s ordering and failure contract are carried as
  they stand. They are the part of the original that is written down, so
  the default is to keep them; the `goto again` loop is only meaningful
  once the step it retries exists.
- The administrative-rights policy. Who may hold state indefinitely and
  who loses it preemptively is a knob the design document explicitly
  leaves to administration, so it is a policy decision rather than a
  design one and is not this note's to take.

## Provenance

- **Version 6 of the same document (08-Dec-2018)**, DragonFly's
  `sys/vfs/hammer2/DESIGN` at blob `5570027e`, carried whole with this
  port's notes in `doc/DESIGN.md`. Where it differs from version 3 on a
  point this note relies on, the note says so; on the cache sub-protocol, the
  masters' cache state and the preemptive downgrade the two read the same.
- **Matthew Dillon's HAMMER2 design document, 2015-04-03 (v3)**, on the
  DragonFly users list, read 2026-10-10 by `defuddle parse`:
  https://lists.dragonflybsd.org/pipermail/users/2015-April/448614.html
  This is the source the roadmap cites for the direction past 1.0, and
  it is named in the port's own
  `proposals/hammer2-completion-handoff/SOURCE_REFERENCES.md`. Every
  claim in this note about what the design specifies comes from it: the
  status table ("Quorum Protocol - under development", "Cache coherency
  - not specced yet"), the cache sub-protocol running under the quorum,
  the masters keeping track of cache state, and the administrative
  controller's preemptive downgrade. The first version of this note
  argued from the surviving source files alone, which contain none of
  these sentences, and reached the opposite conclusion about whether the
  protocol's shape was open.
- The pre-`94491fa098` `hammer2_ccms.c` and `hammer2_ccms.h`, read from
  the DragonFly clone at `250a8b4` by `git show 94491fa098^:...`. The
  clone is shallow, so the commit is read from the object store rather
  than from history.
- The `ccms_cst_t` placements, from the same revision's `hammer2.h`:
  `topo_cst` in `struct hammer2_inode` and `cst` in
  `struct hammer2_chain_core`.
- The surviving `hammer2_ccms.c`, 311 lines, and `hammer2_ccms.h`, 194
  lines, at `250a8b4`.
- `94491fa098` ("hammer2 - locking revamp", 2015-03-22), whose message
  states the intent to return the container when cache coherency lands.
- The port's own state: `command grep` over `src/` for the CCMS names,
  and the origin table in `doc/README.status.md`.
- The state model's invariants S6, S7 and the scenario list, from
  `proposals/hammer2-completion-handoff/HAMMER2_CLUSTER_STATE_MODEL.md`.
- The roadmap's rules, in `doc/README.roadmap.md`, and the P3 entry, in
  `doc/history/roadmap-met.md`.

An earlier version of this note said `ccms_lock_get()` and
`ccms_lock_put()` had no definition in any revision, which was wrong:
both are defined in the version `94491fa098` deleted, at lines 98 and 160,
inside the `#if 0` block that also holds `ccms_rstate_get()`. The claim
was written from the header's declarations without reading the body, and
the body is the more useful finding, so it is recorded here rather than
quietly replaced.

The section "What the port carries today" was corrected on 2026-10-10,
in the same change that carried the surviving lock. It said the port
carried nothing of CCMS, and that was true when the note was written and
false the moment 1.0.6 put `hammer2_ccms.c` in `hammer2-y`. The
correction is written into the section rather than appended here because
the section is a statement about the tree, which a reader consults for
the current fact, while this list is the record of the readings.

The claims this note rests on were re-read against the clone at `250a8b4` on
the same date rather than carried forward from the first reading, and each
resolved as recorded:

- `ccms_rstate_get()`'s body at line 508 of
  `94491fa098^:sys/vfs/hammer2/hammer2_ccms.c` is `cst->state = state;`
  under `/* XXX */`, the state model's point that the granted state is the
  requested state;
- that file is 516 lines with the `#if 0` blocks included;
- `topo_cst` is in `struct hammer2_inode` at `hammer2.h` line 462 with the
  aliasing comment above it;
- `data_cst[0]` appears in `ccms_lock_get()` at lines 117, 140, 141 and 165
  and in no declaration in either file, which is the finding the data-state
  decision turns on;
- `94491fa098a9b62dd517fe5e5f0c8bf3315b9d5a` is dated 2015-03-22 and its
  message carries the "used again when we get cache coherent in" sentence
  the finding quotes.
