// SPDX-License-Identifier: BSD-3-Clause
/*
 * The HM2 XOP API server: the kernel's side of a PROTO_2 peer's read
 * requests, doc/CLUSTER_PROTOCOL_DESIGN.md, the wire format and the server
 * side.  This file is the port's.  The carried hammer2_iocom.c hands it
 * every frame in the HM2 space and nothing else; no BSD tree has a remote
 * element, so there is no sibling to read beside it.
 *
 * The reader thread never runs chain code.  hammer2_remote_rcvmsg() runs on
 * it: a request, the command with CREATE, is copied, its name detached from
 * the frame, and queued to the device's ordered workqueue, which runs one
 * request at a time per connection as the design's service thread does; a
 * continuation, the command with no flag on the same transaction, widens
 * the request's window by one FIFO; the peer's DELETE, real or simulated at
 * the connection's end, cancels it.  hammer2_remote_serve() runs on the
 * workqueue: it finds the PFS the request names among the mounted ones
 * with an element on this device, resolves the inode by number without an
 * XOP and without the inode dependency, runs the descriptor's own storage
 * function on a handle whose only element is this device's, sends one
 * reply frame per fed chain under the window, and closes the transaction
 * with the element's final error.
 *
 * kern_dmsg frees a transaction's state once both directions are closed,
 * and the server's direction stays open until the request is answered, so
 * the request record holds the state by that open side and never by a
 * reference, which kern_dmsg does not export.  The record is reachable
 * from the state through the field kern_dmsg leaves to devices, and is
 * unhooked under the server's lock before the closing frame is queued,
 * since the writer thread may free the state the moment both sides are
 * closed.  The PFS a request runs on is held by hammer2_mntlk for the
 * request's duration, the lock every mount, unmount and pfs-delete takes.
 */
#include <linux/hash.h>
#include <linux/ratelimit.h>
#include <linux/refcount.h>
#include <linux/sched.h>
#include <linux/wait.h>
#include <linux/workqueue.h>
#include <linux/xarray.h>

#include "hammer2.h"
#include "hammer2_xxhash.h"	/* Linux: XXH64 names a block version */

#define HAMMER2_REMOTE_CGENS	4	/* Linux: lever 2's candidates kept, a cluster */
#define HAMMER2_REMOTE_NGENS	40	/* and a link, whose key binds ten at most */

/*
 * Linux: the most a grant moves a member's term (doc/LEASE_PROTOCOL_DESIGN.md,
 * section 3, the term a candidate asks for).  The term is 32 bits, so one
 * grant of the largest value would leave nothing above it to grant.
 */
#define HAMMER2_LEASE_TERM_STEP	65536U

/*
 * Linux: one lease cluster this device replicates over a link, renewed on
 * its own.  leasework alone adds and frees one, and the link's end with that
 * item disabled; the fields are under rm->lock, but for that item's look at
 * the miss count.
 */
struct hammer2_remote_lease {
	struct list_head	entry;		/* rm->leases */
	hammer2_volconf_t	rec;		/* the replica's, sent on each ping */
	int			ok;		/* rec may be sent and its pong read */
	int			seen;		/* leasework's: its PFS stands */
	int			granted;	/* the replica's granting link's key */
	unsigned long		period;		/* L/4 from the last pong, 0 none */
	unsigned long		r;		/* the last renewal's anchor, 0 none */
	struct uuid		fsid;		/* the peer's element, as its span names it */
	uint32_t		token;		/* the last pong's, for the next ping, 0 none */
	uint32_t		tokterm;	/* and its term */
	int			miss;		/* pongs since one that served our term */
};

/* Linux: one lease cluster's HINT not sent yet, the newest record's. */
struct hammer2_remote_hint {
	struct list_head	entry;		/* rm->hints, rm->lock */
	hammer2_volconf_t	rec;
};

struct hammer2_remote {
	struct workqueue_struct	*wq;		/* ordered: one request at a time */
	spinlock_t		lock;		/* reqq, req->window, req->cancelled, cdev */
	struct list_head	reqq;		/* queued or running */
	int			state;		/* HAMMER2_REMOTE_* */
	hammer2_dev_t		*hmp;		/* the device this connection is on */
	hammer2_peer_t		*peer;		/* the connection */
	hammer2_dev_t		*cdev;		/* the connection device, the client side */
	int			parked;		/* the items below are disabled */
	struct delayed_work	regwork;	/* registration and detach */
	struct delayed_work	pingwork;	/* the keepalive */
	unsigned long		ping_sent;	/* jiffies of the ping awaiting its answer, 0 none */
	/*
	 * Linux: the lease renewal (doc/LEASE_PROTOCOL_DESIGN.md, section
	 * 8), sent by its own item and never gated on the last answer, one
	 * ping for each cluster this device replicates over the link.
	 */
	struct delayed_work	leasework;
	struct list_head	leases;		/* rm->lock */
	int			lease_serial;	/* rm->lock: the key this link proved */
	struct work_struct	hintwork;	/* a holder's HINT, waited on by no fsync */
	struct list_head	hints;		/* rm->lock */
	struct list_head	snaps;		/* snapshots taken for this link, rm->lock */
	/*
	 * Linux: lever 2, the candidates this link sent, newest first, so
	 * a threshold is honored only as one of them (doc/SYNC_DESIGN.md,
	 * item 6): the slave's guard is not trusted for the master's side.
	 */
	struct hammer2_remote_gen {
		struct uuid	src_clid;	/* the source PFS's cluster id */
		uint64_t	src_attach;	/* its element's attachment */
		hammer2_tid_t	gen;
	}			gens[HAMMER2_REMOTE_NGENS];	/* rm->lock */
};

/*
 * A snapshot the server took for the peer, by name on this device, deleted
 * at the peer's SNAPDEL or, if the link ends first, at the link's end.
 */
struct hammer2_remote_snap {
	struct list_head	entry;
	struct uuid		clid;		/* the snapshot's own, served by it */
	char			name[HAMMER2_INODE_MAXNAME];
	struct uuid		src_clid;	/* Linux: its source's, lever 2 */
	uint64_t		src_attach;	/* Linux: its source's attachment */
	hammer2_tid_t		gen;		/* Linux: the candidate sent, 0 none */
	hammer2_tid_t		tid;		/* Linux: the closing frame's, a VERIFIED's cut */
	uint64_t		ticket;		/* Linux: the source's fsync tickets its sync took */
	hammer2_blockset_t	blockset;	/* Linux: its root's, the tree a VERIFIED holds */
	hammer2_inode_meta_t	meta;		/* Linux: its root's own fields, which no blockset names */
	int			cl;		/* Linux: the element it was taken of */
	hammer2_off_t		hfree;		/* Linux: F1, that element's device's free after the sync */
	uint32_t		data_term;	/* Linux: its source's record's */
	int			used;		/* Linux: the peer has asked for it by its id */
};

/*
 * The suffixes of the synchronization pass's snapshots: a local pass's
 * source and the client's proxy of a remote one (hammer2_synchro.c), and
 * the snapshot a server takes for a peer, which the server names.
 */
#define HAMMER2_REMOTE_SNAP_SUFFIX	".h2sync-src"
#define HAMMER2_REMOTE_PEER_SUFFIX	".h2sync-peer"

#define HAMMER2_REMOTE_OPEN	0	/* requests admitted */
#define HAMMER2_REMOTE_QUIESCED	1	/* refused until the next announcement */
#define HAMMER2_REMOTE_CLOSED	2	/* refused for good, the device is going */
#define HAMMER2_REMOTE_AWAITING	3	/* refused until the new connection's announcement */

struct hammer2_remote_req {
	struct work_struct	work;
	struct list_head	entry;
	hammer2_dev_t		*hmp;
	struct hammer2_remote	*rm;		/* the connection it came on */
	kdmsg_state_t		*state;		/* held by our open reply direction */
	dmsg_hm2_xop_t		req;		/* the request frame, header included */
	kdmsg_data_t		aux;		/* the name, detached from the frame */
	wait_queue_head_t	waitq;		/* window, cancel and stop */
	int			idx;		/* descriptor index */
	int			window;		/* feeds the peer has allowed so far */
	int			cancelled;	/* the peer's DELETE arrived */
	uint32_t		nsent;		/* feeds sent, each frame's seq */
	uint64_t		nbytes;		/* data sent in those feeds */
	unsigned long		deadline;	/* the whole request's bound */
	hammer2_tid_t		prune_tid;	/* Linux: a scanall's, long form */
	hammer2_tid_t		have_tid;	/* Linux: a scanall's, its aux */
	hammer2_blockref_t	*pack;		/* Linux: feeds with no data, not sent yet */
	int			npack;
	uint32_t		lease;		/* Linux: a lease command's answer */
	uint32_t		hterm;		/* Linux: a snapshot's, its source's held term */
	int			btime;		/* Linux: and its root has the source's */
	uint64_t		hcut;		/* Linux: and the cut it was elected at */
};

/*
 * The lookup flags a scanall request carries.  NODIRECT: whether a
 * direct-data inode answers as itself.  The slave's pass asks for it;
 * without it a direct-data file's scan fed the file's own inode, the pass
 * inserted it beneath itself, and the flush recursed to its limit.
 * NODATA: the seek and the extent map ask for chains' positions alone,
 * and the server then scans without LOOKUP_ALWAYS and sends each chain
 * with no data, its bytes 0, which the requester accepts for a data
 * chain of that request alone (hammer2_remote_proxy()).  Without it the
 * server resolved and shipped every block a seek passed.  A peer that
 * predates the flag masks it out, so an older server ships data a newer
 * requester takes as before, and an older requester never sends it.  The
 * lock modes stay the server's.
 */
#define HAMMER2_REMOTE_LOOKUPF	(HAMMER2_LOOKUP_NODIRECT | HAMMER2_LOOKUP_NODATA)

/*
 * The read set of the command table: the descriptor at each index the
 * server runs, NULL where the command modifies and is refused; the two
 * indices past the descriptors are the snapshot commands, served here with
 * no storage function.
 */
static hammer2_xop_desc_t *const hammer2_remote_descs[DMSG_HM2_CMD_COUNT] = {
	[0] = &hammer2_ipcluster_desc,
	[1] = &hammer2_readdir_desc,
	[2] = &hammer2_nresolve_desc,
	[5] = &hammer2_scanlhc_desc,
	[6] = &hammer2_scanall_desc,
	[7] = &hammer2_lookup_desc,
	[18] = &hammer2_strategy_read_desc,
	[20] = &hammer2_bmap_desc,
};

_Static_assert(sizeof(hammer2_blockref_t) ==
    sizeof(((dmsg_hm2_feed_t *)0)->bref), "a feed carries one blockref");
_Static_assert(sizeof(dmsg_hm2_feed_t) == 256, "a feed frame's size");
_Static_assert(sizeof(dmsg_hm2_xop_t) == 128, "a request frame's size");
_Static_assert(sizeof(dmsg_hm2_xopp_t) == 192, "a pruned scan's request size");
_Static_assert(sizeof(hammer2_volconf_t) ==
    sizeof(((dmsg_hm2_feed_t *)0)->bref), "a lease reply carries one record");

static const char *
hammer2_remote_cmd_name(int idx)
{
	if (idx == DMSG_HM2_SNAPSHOT_IDX)
		return ("snapshot");
	if (idx == DMSG_HM2_SNAPDEL_IDX)
		return ("snapdel");
	if (idx == DMSG_HM2_LEASEREC_IDX)
		return ("leaserec");
	if (idx == DMSG_HM2_LEASETERM_IDX)
		return ("leaseterm");
	if (idx == DMSG_HM2_VERIFIED_IDX)
		return ("verified");
	if (idx == DMSG_HM2_HINT_IDX)
		return ("hint");
	return (hammer2_remote_descs[idx]->id);
}

static void hammer2_remote_serve(struct work_struct *);
static void hammer2_remote_reconcile(struct work_struct *);
static void hammer2_remote_keepalive(struct work_struct *);
static void hammer2_lease_renew_work(struct work_struct *);
static void hammer2_lease_hint_work(struct work_struct *);
static void hammer2_lease_record(hammer2_pfs_t *, hammer2_volconf_t *);
static void hammer2_lease_hints_drop(struct hammer2_remote *);
static uint32_t hammer2_lease_serving(hammer2_pfs_t *, uint64_t *);
static int hammer2_remote_span_typed(hammer2_peer_t *, const struct uuid *,
    uint8_t, char *, size_t, struct uuid *);
static int hammer2_remote_span_master(hammer2_peer_t *, const struct uuid *,
    char *, size_t, struct uuid *);
static void hammer2_remote_detach(hammer2_pfs_t *, int, const char *);
static void hammer2_remote_conn_end(struct hammer2_remote *);
static void hammer2_remote_snaps_drop(struct hammer2_remote *);
static int hammer2_remote_admitted(hammer2_dev_t *, const struct uuid *, int);
static const char *hammer2_remote_lease(struct hammer2_remote_req *,
    hammer2_pfs_t *);
static int hammer2_lease_local(hammer2_pfs_t *, uint8_t);
static void hammer2_lease_hinted(hammer2_pfs_t *, const char *);
static unsigned long hammer2_lease_wait(unsigned int);

/*
 * Linux: the lease's clock, in jiffies' unit so the bounds compare as
 * jiffies do.  The kernel's jiffies stop while the system is suspended and
 * the other members' do not: a holder that slept past its bound would wake
 * with the rest of its lease before it and serve beside the holder elected
 * meanwhile.  The boot clock counts the sleep.  Work is still queued on the
 * timer wheel and runs late after one, which only an announcement may do.
 * A virtual machine its host paused has no clock that says so.
 */
static unsigned long
hammer2_lease_now(void)
{
	return (nsecs_to_jiffies(ktime_get_coarse_boottime_ns()));
}

/*
 * Linux: the device's setup is a promise for any term (section 8), made
 * before the device has a link.
 */
void
hammer2_lease_setup(hammer2_dev_t *hmp)
{
	struct hammer2_promises *p = &hmp->promise;
	uint32_t term = 0;
	int i;

	hammer2_voldata_lock(hmp);
	for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i)
		if (hmp->voldata.copyinfo[i].copyid &&
		    hmp->voldata.copyinfo[i].lease_term > term)
			term = hmp->voldata.copyinfo[i].lease_term;
	hammer2_voldata_unlock(hmp);
	spin_lock(&p->lock);
	p->opened = hammer2_lease_now() | 1;
	p->opened_w = hammer2_lease_wait(READ_ONCE(hammer2_remote_timeout_ms));
	p->opened_term = term;
	spin_unlock(&p->lock);
	if (hammer2_debug & 0x0100)
		kprintf("lease: promise from the device's setup, term %u, W %u ms\n",
		    term, jiffies_to_msecs(p->opened_w));
}

void
hammer2_remote_init(hammer2_peer_t *peer)
{
	struct hammer2_remote *rm;

	rm = kzalloc_obj(*rm);
	if (rm) {
		rm->wq = alloc_ordered_workqueue("hammer2-srv", 0);
		if (rm->wq == NULL) {
			kfree(rm);
			rm = NULL;
		}
	}
	if (rm) {
		spin_lock_init(&rm->lock);
		INIT_LIST_HEAD(&rm->reqq);
		rm->hmp = peer->hmp;
		rm->peer = peer;
		INIT_DELAYED_WORK(&rm->regwork, hammer2_remote_reconcile);
		INIT_DELAYED_WORK(&rm->pingwork, hammer2_remote_keepalive);
		INIT_DELAYED_WORK(&rm->leasework, hammer2_lease_renew_work);
		INIT_WORK(&rm->hintwork, hammer2_lease_hint_work);
		INIT_LIST_HEAD(&rm->snaps);
		INIT_LIST_HEAD(&rm->leases);
		INIT_LIST_HEAD(&rm->hints);
	} else {
		hprintf("no HM2 server for this device: out of memory\n");
	}
	peer->remote = rm;
}

/*
 * Close the queue to the connection being replaced or torn down and fail
 * every request on it: once the state leaves OPEN under the lock no
 * CREATE is admitted, a queued request closes as it runs, a running one
 * at its next wait, and the flush returns when the queue is empty.  The
 * reader thread is still alive here and may deliver frames, which is why
 * admission closes under the same lock the reader queues under, and why
 * the queue itself is freed only by hammer2_remote_uninit(), after the
 * message threads are gone.  A reconnect's close is QUIESCED, which the
 * descriptor swap turns to AWAITING once the old reader is reaped
 * (hammer2_remote_swap()) and the new connection's peer then lifts by
 * announcing PROTO_2, on the reader that admits
 * (hammer2_remote_resume()); a teardown's close is CLOSED and
 * nothing lifts it, so an announcement read during the teardown admits
 * nothing.  The caller holds hammer2_mntlk.
 */
void
hammer2_remote_quiesce(hammer2_peer_t *peer, int final)
{
	struct hammer2_remote *rm = peer->remote;
	struct hammer2_remote_req *req;

	if (rm == NULL)
		return;
	spin_lock(&rm->lock);
	rm->state = final ? HAMMER2_REMOTE_CLOSED : HAMMER2_REMOTE_QUIESCED;
	list_for_each_entry(req, &rm->reqq, entry)
		wake_up(&req->waitq);
	spin_unlock(&rm->lock);
	flush_workqueue(rm->wq);
	hammer2_remote_conn_end(rm);	/* the client side */
}

/*
 * The descriptor swap, with msglk held: the old connection's reader is
 * gone, so a reconnect's QUIESCED becomes AWAITING, which only the new
 * connection's announcement lifts.  A teardown's CLOSED is left alone.
 */
void
hammer2_remote_swap(hammer2_peer_t *peer)
{
	struct hammer2_remote *rm = peer->remote;

	if (rm == NULL)
		return;
	spin_lock(&rm->lock);
	if (rm->state == HAMMER2_REMOTE_QUIESCED)
		rm->state = HAMMER2_REMOTE_AWAITING;
	spin_unlock(&rm->lock);
}

/*
 * The peer announced PROTO_2, on the reader thread: requests are admitted
 * and the keepalive starts, its first ping half a bound from now.  Only
 * AWAITING is lifted, so an announcement the old connection's peer sends
 * between the quiesce and the swap admits nothing.
 */
void
hammer2_remote_resume(hammer2_peer_t *peer)
{
	struct hammer2_remote *rm = peer->remote;

	if (rm == NULL)
		return;
	spin_lock(&rm->lock);
	if (rm->state == HAMMER2_REMOTE_AWAITING)
		rm->state = HAMMER2_REMOTE_OPEN;
	rm->ping_sent = 0;
	spin_unlock(&rm->lock);
#ifndef HAMMER2_NOKEEPALIVE
	mod_delayed_work(system_dfl_wq, &rm->pingwork,
	    msecs_to_jiffies(hammer2_remote_timeout_ms / 2));
#endif
	mod_delayed_work(system_dfl_wq, &rm->leasework,
	    msecs_to_jiffies(hammer2_remote_timeout_ms / 4));
}

/*
 * The keepalive (doc/CLUSTER_PROTOCOL_DESIGN.md, the client side).
 * kern_dmsg has none, so a partition that drops frames and keeps the socket
 * would be seen only when a request reached its bound, and on a link with
 * no request in flight never.  A PROTO_2 link carries this second work item
 * for it alone, which neither the registration item nor a server busy in a
 * request holds up.  Every half of the bound it sends LNK_PING as a
 * CREATE|DELETE transaction, since the carried kernel answers no one-way
 * PING (C15) and a transaction left open would leak a state per ping; the
 * peer's refusal of it, LNK_ERROR with DMSG_ERR_NOSUPP, is the answer, and
 * so is the DELETE the link's own end simulates, after which the item sees
 * KILLRX and stops.  A ping unanswered for the bound ends the link by the
 * reader's own path, KILLRX and the descriptor shut down as a reconnect
 * does it, never by the teardown, which disables this item and would wait
 * on itself; the link's end then reaches the element as its span deleted.
 * HAMMER2_NOKEEPALIVE builds the negative control, which never arms the
 * item: under it a silent peer is seen at the next request's bound and
 * never before.
 */
static int
hammer2_remote_pong(kdmsg_state_t *state, kdmsg_msg_t *msg)
{
	struct hammer2_remote *rm = state->any.any;

	if (msg->any.head.cmd & DMSGF_DELETE) {
		spin_lock(&rm->lock);
		rm->ping_sent = 0;
		spin_unlock(&rm->lock);
	}
	return (0);
}

/*
 * End a link by its reader's own path, as a reconnect does.  The first half
 * hands back the link's file, referenced, for the second to shut down once
 * the caller holds no lock a read of a file takes: the socket's own lock is
 * held over a fault of its sender's memory (kdmsg_iocom_shutdown()).  The
 * second half touches the file alone, since the link may be gone by then.
 */
static struct file *
hammer2_remote_hangup_file(kdmsg_iocom_t *iocom)
{
	struct file *fp;

	lockmgr(&iocom->msglk, LK_EXCLUSIVE);
	atomic_set_int(&iocom->msg_ctl, KDMSG_CLUSTERCTL_KILLRX);
	fp = iocom->msg_fp;
	if (fp)
		get_file(fp);
	lockmgr(&iocom->msglk, LK_RELEASE);
	return (fp);
}

static void
hammer2_remote_hangup_end(struct file *fp)
{
	if (fp) {
		fp_shutdown(fp, SHUT_RDWR);
		fdrop(fp);
	}
}

static void
hammer2_remote_hangup(kdmsg_iocom_t *iocom)
{
	hammer2_remote_hangup_end(hammer2_remote_hangup_file(iocom));
}

static void
hammer2_remote_keepalive(struct work_struct *work)
{
	struct hammer2_remote *rm = container_of(to_delayed_work(work),
	    struct hammer2_remote, pingwork);
	kdmsg_iocom_t *iocom = &rm->peer->iocom;
	kdmsg_msg_t *msg;
	unsigned long sent, bound = msecs_to_jiffies(hammer2_remote_timeout_ms);

	if ((iocom->flags & KDMSG_IOCOMF_PROTO2) == 0 ||
	    (iocom->msg_ctl & KDMSG_CLUSTERCTL_KILLRX))
		return;
	spin_lock(&rm->lock);
	sent = rm->ping_sent;
	if (sent == 0)
		rm->ping_sent = jiffies | 1;	/* never the 0 that means none */
	spin_unlock(&rm->lock);
	if (sent == 0) {
		msg = kdmsg_msg_alloc_open(iocom,
		    DMSG_LNK_PING | DMSGF_CREATE | DMSGF_DELETE,
		    hammer2_remote_pong, rm);
		if (msg == NULL)
			return;		/* the link ended since the test */
		kdmsg_msg_write(msg);
	} else if (time_after_eq(jiffies, sent + bound)) {
		pr_warn("hammer2: HM2 peer silent for %u ms, ending the link\n",
		    jiffies_to_msecs(jiffies - sent));
		hammer2_remote_hangup(iocom);
		return;
	}
	mod_delayed_work(system_dfl_wq, &rm->pingwork, max(bound / 2, 1UL));
}

/*
 * After kdmsg_iocom_uninit(): no reader can deliver a frame, so nothing
 * reads peer->remote once it is freed.
 */
void
hammer2_remote_uninit(hammer2_peer_t *peer)
{
	struct hammer2_remote *rm = peer->remote;

	if (rm == NULL)
		return;
	WARN_ON(rm->state != HAMMER2_REMOTE_CLOSED);
	destroy_workqueue(rm->wq);
	WARN_ON(!list_empty(&rm->reqq));
	hammer2_lease_hints_drop(rm);	/* one queued since the link ended */
	kfree(rm);
	peer->remote = NULL;
}

/*
 * On the reader thread, and on the writer thread for the DELETEs the
 * teardown simulates.  Nothing here ends the connection: a frame the
 * server cannot place is answered DMSG_ERR_NOSUPP as upstream answers an
 * unknown command, a one-off is ignored as upstream ignores one.
 */
int
hammer2_remote_rcvmsg(kdmsg_msg_t *msg)
{
	hammer2_peer_t *peer = msg->state->iocom->handle;
	struct hammer2_remote *rm = peer->remote;
	struct hammer2_remote_req *req;
	kdmsg_state_t *state = msg->state;
	uint32_t cmd = msg->any.head.cmd;
	int idx = (int)((cmd & DMSGF_CMDS) >> 8) - DMSG_HM2_XOP_BASE;

	if ((cmd & (DMSGF_CREATE | DMSGF_REPLY)) == DMSGF_CREATE) {
		const char *why = NULL;

		if (rm == NULL)
			why = "no server";
		else if (idx < 0 || idx >= DMSG_HM2_CMD_COUNT)
			why = "not a command";
		else if (idx < DMSG_HM2_XOP_COUNT &&
		    hammer2_remote_descs[idx] == NULL)
			why = "a modifying command";
		else if (cmd & DMSGF_DELETE)
			why = "one-shot, no continuation possible";
		else if (msg->hdr_size != sizeof(dmsg_hm2_xop_t) &&
		    (idx != 6 || msg->hdr_size != sizeof(dmsg_hm2_xopp_t)))
			why = "wrong size";	/* the long form: scanall's alone */
		if (why == NULL) {
			req = kzalloc_obj(*req);
			if (req == NULL)
				why = "out of memory";
		}
		if (why) {
			pr_warn_ratelimited("hammer2: HM2 request %08x refused: %s\n",
			    cmd, why);
			kdmsg_msg_reply(msg, DMSG_ERR_NOSUPP);
			return (0);
		}
		req->hmp = peer->hmp;
		req->rm = rm;
		req->state = state;
		req->idx = idx;
		req->window = HAMMER2_XOPFIFO;
		memcpy(&req->req, &msg->any.hm2_xop, sizeof(req->req));
		if (msg->hdr_size == sizeof(dmsg_hm2_xopp_t))	/* Linux */
			req->prune_tid = msg->any.hm2_xopp.prune_tid;
		kdmsg_detach_aux_data(msg, &req->aux);
		init_waitqueue_head(&req->waitq);
		INIT_WORK(&req->work, hammer2_remote_serve);
		/*
		 * Admission and the queue under one lock, so a quiesce that
		 * closed the state before this point sees the request in its
		 * flush and one that closes it after refuses the next request.
		 */
		spin_lock(&rm->lock);
		if (rm->state != HAMMER2_REMOTE_OPEN) {
			spin_unlock(&rm->lock);
			kdmsg_free_aux_data(&req->aux);
			kfree(req);
			pr_warn_ratelimited("hammer2: HM2 request %08x refused: connection closing\n",
			    cmd);
			kdmsg_msg_reply(msg, DMSG_ERR_LOSTLINK);
			return (0);
		}
		state->any.any = req;
		list_add_tail(&req->entry, &rm->reqq);
		queue_work(rm->wq, &req->work);
		spin_unlock(&rm->lock);
		return (0);
	}
	if ((cmd & DMSGF_REPLY) || rm == NULL || state == &state->iocom->state0)
		return (0);
	spin_lock(&rm->lock);
	req = state->any.any;
	if (req) {
		if (cmd & DMSGF_DELETE)
			req->cancelled = 1;
		else
			req->window += HAMMER2_XOPFIFO;
		wake_up(&req->waitq);
	}
	spin_unlock(&rm->lock);
	return (0);
}

/*
 * A server-side inode handle: what hammer2_inode_get() builds, less the
 * inode hash, so a frontend inode of the same number is neither found nor
 * disturbed, and never locked.  Its cluster holds this device's chain in
 * this device's slot and nothing else, so the storage function's clindex is
 * the server's own index for its element, which is what the nresolve
 * hardlink arm's hammer2_chain_inode_find() reads.  The cluster is set in
 * place, since hammer2_inode_repoint() is the inode file's own; the drop
 * releases it through that function as it does for every inode.
 */
static hammer2_inode_t *
hammer2_remote_handle(hammer2_pfs_t *pmp, hammer2_chain_t *chain, int clindex)
{
	hammer2_inode_t *ip;

	ip = uma_zalloc(hammer2_zone_inode, M_WAITOK | M_ZERO);
	this_cpu_add(hammer2_count_inode_allocated, 1);
	hammer2_spin_init(&ip->cluster_spin, "h2ip_cl");
	ip->cluster.pmp = pmp;
	ip->meta = chain->data->ipdata.meta;
	ip->pmp = pmp;
	ip->refs = 1;
	hammer2_lkc_init(&ip->syncq_cv, "h2ip_sq");
	hammer2_mtx_init_recurse(&ip->lock, "h2ip");
	hammer2_inode_lockdep_nest(&ip->lock);
	hammer2_mtx_init(&ip->truncate_lock, "h2ip_tr");
	hammer2_xop_order_init(ip);
	TAILQ_INIT(&ip->depend_static.sideq);

	hammer2_chain_ref(chain);
	ip->cluster.array[clindex].chain = chain;
	ip->cluster.nchains = clindex + 1;
	ip->cluster.focus = chain;
	ip->cluster.focus_index = clindex;
	return (ip);
}

/*
 * Linux: the check code of a block this host has changed and not flushed.
 * The flush sets it, and a load here goes without the test meanwhile
 * (hammer2_chain_load_data()), which the peer cannot know: the old code
 * beside the new bytes read there as a bad block, EIO for a stat(2) of a
 * directory the holder was writing in.  A data block's was set with its
 * write, and a name inside the blockref has none.
 */
static void
hammer2_remote_setcheck(hammer2_blockref_t *bref, void *data, unsigned int bytes)
{
	hammer2_chain_t *tmp;

	tmp = kzalloc_obj(*tmp, GFP_NOFS | __GFP_NOFAIL);
	tmp->bref = *bref;
	tmp->bytes = bytes;
	hammer2_chain_setcheck(tmp, data);
	bref->check = tmp->bref.check;
	kfree(tmp);
}

/*
 * Linux: what a reader that said what it has is fed by blockref alone goes
 * many to a frame, each a feed in its place.  The reader that sends have_tid
 * takes them.
 */
#define HAMMER2_REMOTE_NPACK	256

static void
hammer2_remote_feed_pack(struct hammer2_remote_req *req)
{
	kdmsg_msg_t *msg;
	uint32_t cmd = DMSG_HM2_FEED | DMSGF_REPLY;

	if (req->npack == 0)
		return;
	if ((req->state->txcmd & DMSGF_CREATE) == 0)
		cmd |= DMSGF_CREATE;
	msg = kdmsg_msg_alloc(req->state, cmd, NULL, NULL);
	msg->any.hm2_feed.bytes = req->npack * sizeof(*req->pack);
	msg->any.hm2_feed.flags = DMSG_HM2_FEEDF_PACK;
	msg->any.hm2_feed.seq = req->nsent++;
	memcpy(msg->any.hm2_feed.tag, req->req.tag, sizeof(req->req.tag));
	msg->aux_data = (char *)req->pack;
	msg->aux_size = req->npack * sizeof(*req->pack);
	msg->flags |= KDMSG_FLAG_AUXALLOC;
	req->pack = NULL;
	req->npack = 0;
	kdmsg_msg_write(msg);
}

/*
 * One reply frame: the fed chain's blockref, bytes and error, its data as
 * aux.  The chain is held, so its data is resident; it is locked shared
 * for the copy so a writer on this host cannot change the block under it.
 * A data chain of a scanall that asked NODATA goes with bytes 0 and no
 * data, unresolved, since the scan did not load it; its blockref carries
 * the size.  The first frame of the reply direction carries CREATE, as
 * kern_dmsg's own result does.
 */
static void
hammer2_remote_feed(struct hammer2_remote_req *req, hammer2_chain_t *chain,
    int error)
{
	kdmsg_msg_t *msg;
	uint32_t cmd = DMSG_HM2_FEED | DMSGF_REPLY;
	size_t abytes;
	/*
	 * Linux: lever 2.  An indirect block in a scanall's feed is a
	 * range record, which a scan returns only under a threshold and never
	 * resolved: it goes as a NODATA data chain does, its blockref alone,
	 * since reading it would undo the skip.
	 */
	int nodata = req->idx == 6 &&
	    (chain->bref.type == HAMMER2_BREF_TYPE_INDIRECT ||
	    ((req->req.lookup_flags & HAMMER2_LOOKUP_NODATA) &&
	    chain->bref.type == HAMMER2_BREF_TYPE_DATA));

	if (error == 0 && chain->error == 0 &&
	    hammer2_scan_have(&chain->bref, req->have_tid)) {
		if (req->npack == 0)
			req->pack = hmalloc(HAMMER2_REMOTE_NPACK *
			    sizeof(*req->pack), req->hmp->mmsg, M_WAITOK);
		req->pack[req->npack++] = chain->bref;	/* a snapshot's: it stands */
		if (req->npack == HAMMER2_REMOTE_NPACK)
			hammer2_remote_feed_pack(req);
		return;
	}
	hammer2_remote_feed_pack(req);	/* the keys go in order */

	if ((req->state->txcmd & DMSGF_CREATE) == 0)
		cmd |= DMSGF_CREATE;
	msg = kdmsg_msg_alloc(req->state, cmd, NULL, NULL);
	hammer2_chain_lock(chain, (nodata ? HAMMER2_RESOLVE_NEVER :
	    HAMMER2_RESOLVE_ALWAYS) | HAMMER2_RESOLVE_SHARED);
	memcpy(msg->any.hm2_feed.bref, &chain->bref, sizeof(chain->bref));
	msg->any.hm2_feed.bytes = nodata ? 0 : chain->bytes;
	msg->any.hm2_feed.error = error ? error : chain->error;
	msg->any.hm2_feed.seq = req->nsent++;
	memcpy(msg->any.hm2_feed.tag, req->req.tag, sizeof(req->req.tag));
	if (!nodata && chain->bytes && chain->data && chain->error == 0) {
		abytes = DMSG_DOALIGN(chain->bytes);
		msg->aux_data = hmalloc(abytes, req->hmp->mmsg, M_WAITOK);
		memcpy(msg->aux_data, chain->data, chain->bytes);
		memset((char *)msg->aux_data + chain->bytes, 0,
		    abytes - chain->bytes);
		msg->aux_size = chain->bytes;
		msg->flags |= KDMSG_FLAG_AUXALLOC;
		req->nbytes += chain->bytes;
		if ((chain->flags & HAMMER2_CHAIN_MODIFIED) &&
		    chain->bref.type != HAMMER2_BREF_TYPE_DATA)
			hammer2_remote_setcheck((void *)msg->any.hm2_feed.bref,
			    msg->aux_data, chain->bytes);
	}
	hammer2_chain_unlock(chain);
	kdmsg_msg_write(msg);
}

/*
 * The transaction's DELETE, a feed frame with no chain.  With
 * DMSG_HM2_FEEDF_EOF its error is the element's final one, what
 * hammer2_xop_feed() would have been given with a NULL chain, or the
 * server's own error ending the scan, which the peer feeds the same way;
 * without it the element fed only chains, as ipcluster and lookup do, and
 * the peer feeds no end.  A refusal is kern_dmsg's own LNK_ERROR reply
 * instead, so the peer tells the two apart by the closing frame's command.
 */
static void
hammer2_remote_close(struct hammer2_remote_req *req, uint32_t error, int eof,
    hammer2_key_t rkey, hammer2_tid_t tid, hammer2_tid_t gen)
{
	kdmsg_msg_t *msg;
	uint32_t cmd = DMSG_HM2_FEED | DMSGF_REPLY | DMSGF_DELETE;

	if ((req->state->txcmd & DMSGF_CREATE) == 0)
		cmd |= DMSGF_CREATE;
	msg = kdmsg_msg_alloc(req->state, cmd, NULL, NULL);
	msg->any.hm2_feed.error = error;
	msg->any.hm2_feed.rkey = rkey;
	msg->any.hm2_feed.tid = tid;
	msg->any.hm2_feed.seq = req->nsent;	/* the count the peer checks */
	memcpy(msg->any.hm2_feed.tag, req->req.tag, sizeof(req->req.tag));
	if (eof)
		msg->any.hm2_feed.flags = DMSG_HM2_FEEDF_EOF;
	if (gen != 0) {		/* a generation is a flush's tid, never 0 */
		msg->any.hm2_feed.gen = gen;
		msg->any.hm2_feed.flags |= DMSG_HM2_FEEDF_GEN;
	}
	if (req->btime)
		msg->any.hm2_feed.flags |= DMSG_HM2_FEEDF_BTIME;
	msg->any.hm2_feed.lease = req->lease;	/* Linux: 0 but for a lease command */
	msg->any.hm2_feed.hterm = req->hterm;	/* Linux: 0 but for a snapshot */
	msg->any.hm2_feed.hcut = req->hcut;
	kdmsg_msg_write(msg);
}

/*
 * Linux: a lease command's one reply frame, a record in the blockref's
 * place with no bytes, counted as a feed so the closing frame's count
 * covers it (doc/LEASE_PROTOCOL_DESIGN.md, section 12).
 */
static void
hammer2_remote_feed_row(struct hammer2_remote_req *req,
    const hammer2_volconf_t *row)
{
	kdmsg_msg_t *msg;
	uint32_t cmd = DMSG_HM2_FEED | DMSGF_REPLY;

	if ((req->state->txcmd & DMSGF_CREATE) == 0)
		cmd |= DMSGF_CREATE;
	msg = kdmsg_msg_alloc(req->state, cmd, NULL, NULL);
	memcpy(msg->any.hm2_feed.bref, row, sizeof(*row));
	msg->any.hm2_feed.seq = req->nsent++;
	memcpy(msg->any.hm2_feed.tag, req->req.tag, sizeof(req->req.tag));
	kdmsg_msg_write(msg);
}

/*
 * The window: HAMMER2_XOPFIFO feeds per continuation.  The wait runs to
 * the request's own deadline, not a bound per window, since the request
 * holds hammer2_mntlk throughout and a peer continuing just inside a
 * per-window bound would hold it for as many windows as the scan has.  It
 * ends early on the peer's DELETE and on the connection's end.
 * HAMMER2_NOWINDOW builds the negative control, which must send past it.
 */
static int
hammer2_remote_window(struct hammer2_remote_req *req, int fed)
{
#ifndef HAMMER2_NOWINDOW
	struct hammer2_remote *rm = req->rm;
	long left = (long)(req->deadline - jiffies);

	if (left > 0)
		wait_event_timeout(req->waitq,
		    READ_ONCE(req->cancelled) ||
		    READ_ONCE(rm->state) != HAMMER2_REMOTE_OPEN ||
		    READ_ONCE(req->window) > fed, left);
	if (READ_ONCE(req->cancelled) || READ_ONCE(rm->state) != HAMMER2_REMOTE_OPEN)
		return (HAMMER2_ERROR_ABORTED);
	if (READ_ONCE(req->window) <= fed)
		return (HAMMER2_ERROR_ETIMEDOUT);
#endif
	return (0);
}

static int
hammer2_remote_suffixed(const char *name, const char *suffix)
{
	size_t len, slen = strlen(suffix);

	if (name == NULL)
		return (0);
	len = strlen(name);
	/* the peer's snapshot carries its connection's number after it */
	if (len && name[len - 1] >= '1' && name[len - 1] < '0' + HAMMER2_MAXPEERS)
		return (len - 1 > slen && len < HAMMER2_INODE_MAXNAME &&
		    strncmp(name + len - 1 - slen, suffix, slen) == 0);
	return (len > slen && len < HAMMER2_INODE_MAXNAME &&
	    strcmp(name + len - slen, suffix) == 0);
}

/*
 * The snapshot a server keeps for the peer of its connection idx, a name of
 * its own per connection, since taking one deletes the stale one of its
 * name.  The first connection's carries no number, and the others' is last,
 * where no label can end in it.
 */
static int
hammer2_remote_peer_name(char *name, size_t len, const char *label, int idx)
{
	if (idx == 0)
		return (snprintf(name, len, "%s%s", label,
		    HAMMER2_REMOTE_PEER_SUFFIX));
	return (snprintf(name, len, "%s%s%d", label,
	    HAMMER2_REMOTE_PEER_SUFFIX, idx));
}

/*
 * Whether a name is one the synchronization pass's snapshots take, which
 * no PFS of this port's making may carry otherwise: the mount gate, the
 * pfs-create and snapshot ioctls refuse it (stage 5.5, rule 5).
 */
int
hammer2_remote_reserved_name(const char *name)
{
	return (hammer2_remote_suffixed(name, HAMMER2_REMOTE_SNAP_SUFFIX) ||
	    hammer2_remote_suffixed(name, HAMMER2_REMOTE_PEER_SUFFIX));
}

/*
 * Linux: a crash leaves a snapshot under the number its connection had, and
 * the peer's next link may be another, whose own stale delete does not name
 * it.  Any number of this label but idx that no link records is deleted.
 * A link that has ended still records what it took until its connection is
 * used again, which a peer that moved to another never does, so such a
 * link's record is dropped here once none of its requests is left to read a
 * snapshot.  Under hammer2_mntlk, by which every link's record is written.
 */
static void
hammer2_remote_snaps_stale(hammer2_dev_t *hmp, const char *label, int idx)
{
	struct hammer2_remote_snap *snap;
	struct hammer2_remote *rm;
	char name[HAMMER2_INODE_MAXNAME];
	int i, held, ended, error;

	for (i = 0; i < HAMMER2_MAXPEERS; ++i) {
		rm = hmp->peers[i].remote;
		if (i == idx || rm == NULL)
			continue;
		spin_lock(&rm->lock);
		ended = (READ_ONCE(hmp->peers[i].iocom.flags) &
		    KDMSG_IOCOMF_EXITNOACC) && list_empty(&rm->reqq);
		spin_unlock(&rm->lock);
		if (ended)
			hammer2_remote_snaps_drop(rm);
		hammer2_remote_peer_name(name, sizeof(name), label, i);
		held = 0;
		spin_lock(&rm->lock);
		list_for_each_entry(snap, &rm->snaps, entry)
			if (strcmp(snap->name, name) == 0)
				held = 1;
		spin_unlock(&rm->lock);
		if (held)
			continue;
		error = hammer2_pfs_delete_byname(hmp, name,
		    HAMMER2_PFSDEL_LOCKED | HAMMER2_PFSDEL_SNAPONLY);
		if (error != ENOENT)
			kprintf("syncsnap: %s, which no link holds, deleted for a peer, error %d\n",
			    name, error);
	}
}

/*
 * The snapshot commands, under hammer2_mntlk with the PFS found and
 * admitted by hammer2_remote_pfs().  The name the peer sends is not read
 * (stage 5.5, rule 5).  SNAPSHOT is served only from a MASTER element; the
 * server names the snapshot <label>.h2sync-peer itself, deletes a stale
 * snapshot of that name, keeping a PFS of the name that is not one, drops
 * the link's entry of the name, so a link holds one per source, takes the
 * snapshot by the body the local pass uses, records the name and the
 * snapshot's cluster id against the link, and feeds its root's chain with
 * the transaction id on the closing frame.  SNAPDEL finds the link's entry
 * by the cluster id the request names and deletes by the name the entry
 * records.  Returns the final error, with *chainp the chain to feed, held
 * and unlocked, *tidp the id and *genp the candidate the closing frame
 * carries, 0 for none.
 */
static uint32_t
hammer2_remote_snapshot(struct hammer2_remote_req *req, hammer2_pfs_t *pmp,
    int clindex, hammer2_chain_t **chainp, hammer2_tid_t *tidp,
    hammer2_tid_t *genp)
{
	struct hammer2_snapgen sg = { 0 };	/* Linux: lever 2, item 6 */
	hammer2_dev_t *hmp = req->hmp;
	struct hammer2_remote *rm = req->rm;
	struct hammer2_remote_snap *snap, *n;
	hammer2_pfs_t *spmp = NULL;
	const char *label = pmp->pfs_names[clindex];
	char name[HAMMER2_INODE_MAXNAME];
	hammer2_volconf_t rec;
	struct uuid clid;
	int error, taken = 0, i, kept;

	*chainp = NULL;
	*tidp = 0;
	*genp = 0;

	if (req->idx == DMSG_HM2_SNAPDEL_IDX) {
		/*
		 * Only a snapshot this link took is deleted: a cluster id it
		 * never took, a mounted PFS's or another link's, is left as it
		 * is and the peer is told nothing was there.  The PFS found is
		 * the one freed here; the caller reads nothing of it after.
		 * HAMMER2_NOSNAPSCOPE, a control build, deletes the PFS the
		 * request resolved, by its own name.
		 */
		spin_lock(&rm->lock);
		list_for_each_entry(snap, &rm->snaps, entry) {
			if (bcmp(&snap->clid, &req->req.pfs_clid,
			    sizeof(snap->clid)) == 0) {
				strscpy(name, snap->name, sizeof(name));
				taken = 1;
				break;
			}
		}
		spin_unlock(&rm->lock);
		if (!taken) {
			if (!HAMMER2_CTL_NOSNAPSCOPE || label == NULL) {
				if (hammer2_debug & 0x8000)
					kprintf("syncsnap: peer named %s, not this link's\n",
					    label ? label : "(none)");
				return (0);
			}
			strscpy(name, label, sizeof(name));
		}
		error = hammer2_pfs_delete_byname(hmp, name,
		    HAMMER2_PFSDEL_LOCKED);
		if (error && error != ENOENT) {
			kprintf("syncsnap: peer's delete of %s error %d\n", name,
			    error);
			return (HAMMER2_ERROR_EIO);	/* still the link's */
		}
		spin_lock(&rm->lock);
		list_for_each_entry_safe(snap, n, &rm->snaps, entry) {
			if (strcmp(snap->name, name) == 0) {
				list_del(&snap->entry);
				kfree(snap);
			}
		}
		spin_unlock(&rm->lock);
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: peer deleted %s error %d\n", name, error);
		return (0);
	}

	if (pmp->pfs_types[clindex] != HAMMER2_PFSTYPE_MASTER || pmp->mp == NULL ||
	    label == NULL) {
		hprintf("cluster link refused a snapshot of %s, which is not a mounted MASTER element\n",
		    label ? label : "(none)");
		return (HAMMER2_ERROR_EOPNOTSUPP);
	}
	if (strlen(label) >= DMSG_LABEL_SIZE) {
		hprintf("cluster link refused a snapshot of a PFS whose label is %zu bytes, past a span's\n",
		    strlen(label));
		return (HAMMER2_ERROR_EINVAL);
	}
	hammer2_remote_peer_name(name, sizeof(name), label,
	    (int)(rm->peer - hmp->peers));
	hammer2_lease_record(pmp, &rec);

	/*
	 * Linux: the sync below runs for as long as this host has dirty data
	 * to write, and a peer that gave up on it leaves a snapshot it never
	 * heard of.  Its next request takes that one: taking another would
	 * sync what was written since, which under a steady writer lasts as
	 * long, and no request would ever be answered in time.  Nothing the
	 * peer holds is newer, this being the last one taken for it, unless
	 * the element's data term has moved.
	 */
	spin_lock(&rm->lock);
	list_for_each_entry(snap, &rm->snaps, entry) {
		if (snap->used || strcmp(snap->name, name) != 0 ||
		    snap->data_term != rec.lease_data_term ||
		    snap->src_attach != pmp->pfs_attach[clindex] ||
		    bcmp(&snap->src_clid, &pmp->pfs_clid,
		    sizeof(snap->src_clid)) != 0)
			continue;
		clid = snap->clid;
		*tidp = snap->tid;
		*genp = snap->gen;
		taken = 1;
		break;
	}
	spin_unlock(&rm->lock);
	if (taken) {
		TAILQ_FOREACH(spmp, &hammer2_pfslist, mntentry)
			if (spmp->iroot != NULL && bcmp(&spmp->pfs_clid, &clid,
			    sizeof(clid)) == 0)
				break;
		if (spmp != NULL) {
			if (hammer2_debug & 0x0100)
				kprintf("syncsnap: snapshot %s, late for its request, answers the next\n",
				    name);
			req->hterm = hammer2_lease_serving(pmp, &req->hcut);
			req->btime = 1;
			goto feed;
		}
		*tidp = 0;
		*genp = 0;
	}

	error = hammer2_pfs_delete_byname(hmp, name,
	    HAMMER2_PFSDEL_LOCKED | HAMMER2_PFSDEL_SNAPONLY);
	if (error && error != ENOENT)
		return (error == EEXIST ? HAMMER2_ERROR_EEXIST :
		    HAMMER2_ERROR_EIO);
	if (error == 0 && (hammer2_debug & 0x8000))
		kprintf("syncsnap: stale %s deleted for a peer\n", name);
	hammer2_remote_snaps_stale(hmp, label, (int)(rm->peer - hmp->peers));
	spin_lock(&rm->lock);
	list_for_each_entry_safe(snap, n, &rm->snaps, entry) {
		if (strcmp(snap->name, name) == 0) {
			list_del(&snap->entry);
			kfree(snap);
		}
	}
	spin_unlock(&rm->lock);

	snap = kzalloc_obj(*snap);
	if (snap == NULL)
		return (HAMMER2_ERROR_ENOSPC);
	strscpy(snap->name, name, sizeof(snap->name));
#if defined(HAMMER2_LOCKDEBUG)
	/*
	 * Linux: item 10's queue and count hooks for a peer's snapshot, so
	 * a run can make the master's own legs refuse the candidate it
	 * would otherwise send.
	 */
	sg.hook = hammer2_veto_hook_take(HAMMER2_VETO_HOOK_QUEUE,
	    HAMMER2_VETO_HOOK_COUNT, clindex);
#endif
	/*
	 * Linux: the source's fsync tickets, read before the snapshot's PFS
	 * sync, which commits every one at or below the count, so a VERIFIED
	 * of this snapshot credits them all (doc/LEASE_PROTOCOL_DESIGN.md,
	 * section 6, the ticket rule).  One taken after the read is
	 * committed and not credited: late, never wrong.
	 */
	snap->ticket = atomic64_read(&pmp->fsync_ticket);
	error = hammer2_pfs_snapshot(pmp, clindex, name,
	    HAMMER2_PFSSNAP_PMPSYNC | HAMMER2_PFSSNAP_MNTLOCKED,
	    tidp, &spmp, &sg);
	if (error || spmp == NULL || spmp->iroot == NULL) {
		kfree(snap);
		kprintf("syncsnap: snapshot %s for a peer error %d\n", name,
		    error);
		return (HAMMER2_ERROR_EIO);
	}
	/*
	 * Linux: the term this member holds as the snapshot stands, all under
	 * the one hold of hammer2_mntlk, and the cut it was elected at: a
	 * replica among three or more records its level in no other term
	 * (doc/LEASE_PROTOCOL_DESIGN.md, section 7).
	 */
	req->hterm = hammer2_lease_serving(pmp, &req->hcut);
	req->btime = 1;
	snap->data_term = rec.lease_data_term;
	snap->clid = spmp->pfs_clid;	/* before the root is fed */
	snap->tid = *tidp;		/* Linux: the cut a VERIFIED names */
	snap->cl = clindex;
	/* Linux: F1, the free space the replica's figure is compared with */
	snap->hfree = hammer2_dev_free(hmp);
	hammer2_spin_sh(&spmp->blockset_spin);
	snap->blockset = spmp->pfs_iroot_blocksets[0];
	hammer2_spin_unsh(&spmp->blockset_spin);
	snap->meta = spmp->iroot->meta;	/* Linux: as the slave's pass reads it */
	/*
	 * Linux: lever 2, item 6.  The master's capture and every leg
	 * ran on its own device; a refused candidate is never sent, so the
	 * slave adopts only what this side would have.  What is sent is kept,
	 * with the source and its attachment read under hammer2_mntlk as the
	 * local join writes them, for the threshold check in the scan.
	 */
	snap->src_clid = pmp->pfs_clid;
	snap->src_attach = pmp->pfs_attach[clindex];
	snap->gen = sg.veto == 0 ? sg.gen : 0;
	*genp = snap->gen;
	spin_lock(&rm->lock);
	list_add_tail(&snap->entry, &rm->snaps);
	if (snap->gen != 0) {
		/* the oldest goes: this cluster's own, once it has its share */
		for (i = kept = 0; i < HAMMER2_REMOTE_NGENS - 1; ++i)
			if (rm->gens[i].gen && bcmp(&rm->gens[i].src_clid,
			    &snap->src_clid, sizeof(snap->src_clid)) == 0 &&
			    ++kept == HAMMER2_REMOTE_CGENS)
				break;
		memmove(&rm->gens[1], &rm->gens[0], sizeof(rm->gens[0]) * i);
		rm->gens[0].src_clid = snap->src_clid;
		rm->gens[0].src_attach = snap->src_attach;
		rm->gens[0].gen = snap->gen;
	}
	spin_unlock(&rm->lock);
feed:
	*chainp = hammer2_inode_chain(spmp->iroot, 0, HAMMER2_RESOLVE_ALWAYS);
	if (*chainp == NULL)
		return (HAMMER2_ERROR_EIO);
	hammer2_chain_unlock(*chainp);
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: snapshot %s for a peer tid %016llx\n", name,
		    (long long)*tidp);
	return (0);
}

/*
 * Linux: lever 2 (doc/SYNC_DESIGN.md, item 6).  The threshold a scanall
 * asks for, honored only as a candidate this link sent for the source of
 * the snapshot scanned, under the attachment that source had for this
 * snapshot too, and not past this snapshot's own candidate; anything else
 * scans whole, said once a request.  The slave's guard is its own; this
 * one holds the master's side whatever the slave kept.
 */
static hammer2_tid_t
hammer2_remote_prune_tid(struct hammer2_remote_req *req, hammer2_pfs_t *spmp)
{
	struct hammer2_remote *rm = req->rm;
	struct hammer2_remote_snap *snap;
	hammer2_tid_t t = req->prune_tid, ok = 0;
	const char *why = "no snapshot this link took";
	int i;

	if (t == 0)
		return (0);
	spin_lock(&rm->lock);
	list_for_each_entry(snap, &rm->snaps, entry) {
		if (bcmp(&snap->clid, &spmp->pfs_clid, sizeof(snap->clid)))
			continue;
		why = "this snapshot sent no candidate";
		if (snap->gen == 0)
			break;
		why = "past this snapshot's candidate";
		if (t > snap->gen)
			break;
		why = "not a candidate this link sent for this source";
		for (i = 0; i < HAMMER2_REMOTE_NGENS; ++i) {
			if (rm->gens[i].gen == t &&
			    rm->gens[i].src_attach == snap->src_attach &&
			    bcmp(&rm->gens[i].src_clid, &snap->src_clid,
			    sizeof(snap->src_clid)) == 0) {
				ok = t;
				break;
			}
		}
		break;
	}
	spin_unlock(&rm->lock);
	if (ok == 0 && (hammer2_debug & 0x8000))
		kprintf("syncsnap: peer threshold %016llx refused: %s\n",
		    (unsigned long long)t, why);
	return (ok);
}

/*
 * The snapshots a link leaves, deleted at its end under hammer2_mntlk,
 * which the teardown's caller holds and a reconnect takes; the peer's pass
 * deletes its own, so what is here is what a lost link left.
 */
static void
hammer2_remote_snaps_drop(struct hammer2_remote *rm)
{
	struct hammer2_remote_snap *snap, *n;
	LIST_HEAD(left);
	int error;

	spin_lock(&rm->lock);
	list_splice_init(&rm->snaps, &left);
	memset(rm->gens, 0, sizeof(rm->gens));	/* Linux: the link's alone */
	spin_unlock(&rm->lock);
	list_for_each_entry_safe(snap, n, &left, entry) {
#if defined(HAMMER2_LOCKDEBUG)
		if (READ_ONCE(hammer2_snaps_leave)) {	/* as a crash does */
			kprintf("HAMMER2: snapshot %s left by the link kept\n",
			    snap->name);
			list_del(&snap->entry);
			kfree(snap);
			continue;
		}
#endif
		error = hammer2_pfs_delete_byname(rm->hmp, snap->name,
		    HAMMER2_PFSDEL_LOCKED);
		kprintf("HAMMER2: snapshot %s left by the link deleted, error %d\n",
		    snap->name, error);
		list_del(&snap->entry);
		kfree(snap);
	}
}

/*
 * Whether this link took the snapshot of a cluster id, by the id its entry
 * recorded at the insert, under rm->lock.  A request by the id says the peer
 * has the snapshot.
 */
static int
hammer2_remote_snap_taken(struct hammer2_remote *rm, const struct uuid *clid)
{
	struct hammer2_remote_snap *snap;
	int taken = 0;

	spin_lock(&rm->lock);
	list_for_each_entry(snap, &rm->snaps, entry) {
		if (bcmp(&snap->clid, clid, sizeof(*clid)) == 0) {
			snap->used = 1;
			taken = 1;
			break;
		}
	}
	spin_unlock(&rm->lock);

	return (taken);
}

/*
 * The PFS a request names: a mounted one whose cluster id matches with an
 * element on this device, found on hammer2_pfslist under hammer2_mntlk,
 * which the request then holds until it is answered, since hammer2_pfs
 * carries no reference count and that lock is what every mount, unmount
 * and pfs-delete takes.  It is taken by try-lock to the bound, because the
 * unmount holds it while it waits for this queue to drain, so a blocking
 * take here would wait on the unmount waiting on it; a closed state ends the
 * wait.  A bulkfree scan holds it across its sync of the PFSes, and a request
 * that sync outlasts fails at the bound.  Returns with the lock held when a PFS
 * is found and released otherwise, with *errorp saying why: 0 when this device
 * has no such PFS mounted, a refusal, and ABORTED or ETIMEDOUT when the lock
 * was not had, which says nothing of what the device holds.  A refusal's
 * reason is *whyp.
 */
static hammer2_pfs_t *
hammer2_remote_pfs(struct hammer2_remote_req *req, int *clindexp,
    uint32_t *errorp, const char **whyp)
{
	hammer2_dev_t *hmp = req->hmp;
	struct hammer2_remote *rm = req->rm;
	hammer2_pfs_t *pmp;
	int i, left;

	*errorp = 0;
	*whyp = "no mounted PFS of that cluster on this device";
	while (!hammer2_lk_tryex(&hammer2_mntlk)) {
		if (READ_ONCE(req->cancelled) || READ_ONCE(rm->state) != HAMMER2_REMOTE_OPEN) {
			*errorp = HAMMER2_ERROR_ABORTED;
			return (NULL);
		}
		if (time_after(jiffies, req->deadline)) {
			*errorp = HAMMER2_ERROR_ETIMEDOUT;
			return (NULL);
		}
		usleep_range(200, 400);
	}
	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (pmp->iroot == NULL)
			continue;
		if (bcmp(&pmp->pfs_clid, &req->req.pfs_clid,
		    sizeof(pmp->pfs_clid)) != 0)
			continue;
		if (hammer2_vol_opts(hmp) & HAMMER2_VOL_OPT_SMALLBLOCKS) {
			*whyp = "its volume has small blocks";
			break;
		}
		for (i = 0; i < pmp->iroot->cluster.nchains; ++i)
			if (pmp->pfs_hmps[i] == hmp)
				break;
		if (i == pmp->iroot->cluster.nchains)
			continue;
		/*
		 * Stage 5.5, rules 3 and 4.  A snapshot this link took is
		 * served by the cluster id its entry recorded, mounted or not;
		 * a snapshot's id is its own and no row names it.  Otherwise
		 * only a mounted PFS whose cluster id the link proved and an
		 * enabled copyinfo[] row of this device names.  The name
		 * admits nothing.
		 */
		if (!hammer2_remote_snap_taken(rm, &pmp->pfs_clid)) {
			if (pmp->mp == NULL)
				break;
			if (!hammer2_link_binds(rm->peer, &pmp->pfs_clid)) {
				*whyp = "the link did not prove that cluster";
				break;
			}
			if (!hammer2_remote_admitted(hmp, &pmp->pfs_clid, -1)) {
				*whyp = "no enabled copyinfo row for that cluster";
				break;
			}
			/* its own term would answer a replica as the holder's */
			hammer2_voldata_lock(hmp);
			left = hammer2_lease_left_locked(hmp, &pmp->pfs_clid);
			hammer2_voldata_unlock(hmp);
			if (left) {
				*whyp = "this member has left that cluster";
				break;
			}
		}
		*clindexp = i;
		return (pmp);	/* hammer2_mntlk held */
	}
	hammer2_lk_unlock(&hammer2_mntlk);
	return (NULL);
}

static void
hammer2_remote_serve(struct work_struct *work)
{
	struct hammer2_remote_req *req =
	    container_of(work, struct hammer2_remote_req, work);
	struct hammer2_remote *rm = req->rm;
	hammer2_xop_desc_t *desc = hammer2_remote_descs[req->idx];
	kdmsg_state_t *state = req->state;
	hammer2_pfs_t *pmp = NULL;
	hammer2_inode_t *ip = NULL;
	hammer2_xop_t *xop = NULL;
	hammer2_chain_t *parent = NULL, *chain = NULL;
	hammer2_xop_fifo_t *fifo;
	hammer2_tid_t tid = 0, gen = 0;
	hammer2_key_t rkey;
	hammer2_dev_t *wg[HAMMER2_MAXCLUSTER];	/* Linux */
	unsigned long t0 = jiffies;
	uint32_t error = 0;
	const char *why = NULL;
	int clindex = 0, fed = 0, nerror, refused = 0, eof = 1;

	/*
	 * One bound for the whole request, from here to its closing frame,
	 * since everything from the PFS's lookup on holds hammer2_mntlk.
	 */
	req->deadline = t0 + msecs_to_jiffies(hammer2_remote_timeout_ms);
	if (READ_ONCE(req->cancelled) || READ_ONCE(rm->state) != HAMMER2_REMOTE_OPEN) {
		error = HAMMER2_ERROR_ABORTED;
		goto out;
	}
	pmp = hammer2_remote_pfs(req, &clindex, &error, &why);
	if (pmp == NULL && error) {
		pr_warn_ratelimited("hammer2: HM2 %s not served: %s\n",
		    hammer2_remote_cmd_name(req->idx),
		    error == HAMMER2_ERROR_ETIMEDOUT ?
		    "the mount lock stayed held to the bound" :
		    "the request or the connection ended");
		goto out;
	}
	if (pmp == NULL && req->idx == DMSG_HM2_SNAPDEL_IDX &&
	    hammer2_remote_snap_taken(rm, &req->req.pfs_clid))
		goto out;	/* Linux: gone at its VERIFIED, hammer2_lease_credit() */
	if (pmp == NULL) {
		pr_warn_ratelimited("hammer2: HM2 %s refused: %s\n",
		    hammer2_remote_cmd_name(req->idx), why);
		refused = 1;
		goto out;
	}
	if (desc == NULL && req->idx >= DMSG_HM2_LEASEREC_IDX) {
		/* Linux: the lease commands, one record, then the answer */
		why = hammer2_remote_lease(req, pmp);
		if (why) {
			pr_warn_ratelimited("hammer2: HM2 %s refused: %s\n",
			    hammer2_remote_cmd_name(req->idx), why);
			refused = 1;
		}
		fed = req->nsent;
		goto out;
	}
	if (desc == NULL) {
		/*
		 * the snapshot commands: one chain or none, then the end.
		 * Linux: both write the device, which a freeze of any PFS
		 * mounted on it refuses (hammer2_pfs_wbegin()).
		 */
		if (hammer2_pfs_wbegin(pmp, wg)) {
			pr_info_ratelimited("hammer2: HM2 %s refused: a device of the PFS is frozen\n",
			    hammer2_remote_cmd_name(req->idx));
			error = HAMMER2_ERROR_EAGAIN;
			goto out;
		}
		error = hammer2_remote_snapshot(req, pmp, clindex, &chain, &tid,
		    &gen);
		if (chain) {
			hammer2_remote_feed(req, chain, 0);
			hammer2_chain_drop(chain);
			chain = NULL;
			fed = 1;
		}
		hammer2_pfs_wend(wg);
		goto out;
	}

	/*
	 * The inode, by number, as the nresolve hardlink arm finds one: the
	 * frontend's inode if it is in memory, the inode tree under the PFS
	 * root otherwise.  No inode is locked and no dependency taken.
	 */
	error = hammer2_chain_inode_find(pmp, NULL, req->req.inum, clindex,
	    HAMMER2_LOOKUP_SHARED, &parent, &chain);
	if (chain == NULL) {
		if (error == 0)
			error = HAMMER2_ERROR_ENOENT;
		goto out;
	}
	if (chain->bref.type != HAMMER2_BREF_TYPE_INODE || chain->data == NULL) {
		error = HAMMER2_ERROR_EINVAL;
		goto out;
	}
	ip = hammer2_remote_handle(pmp, chain, clindex);
	hammer2_chain_unlock(chain);
	hammer2_chain_drop(chain);
	chain = NULL;
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
		parent = NULL;
	}

	/*
	 * The XOP, with the strategy flag so that hammer2_xop_retire() asks
	 * for no dependency the server never took.  The lock modes a scan
	 * runs under are the server's, not the peer's: shared, resolving
	 * data, as the slave's own source scans run.
	 */
	xop = hammer2_xop_alloc(ip, HAMMER2_XOP_STRATEGY);
	/*
	 * run_mask and chk_mask as hammer2_xop_start_except() sets them for
	 * one element, ahead of every way out: the retires below free nothing
	 * without the first, and chk_mask is the set of FIFOs they drain, so
	 * without it every chain an early end leaves keeps its reference.
	 */
	xop->head.desc = desc;
	atomic_set_32(&xop->head.chk_mask, 1U << clindex);
	atomic_set_32(&xop->head.run_mask, 1U << clindex);
	switch (req->idx) {
	case 1:
		xop->xop_readdir.lkey = req->req.key_beg;
		xop->xop_readdir.rkey = req->req.key_end;
		/* a count of 0 or less would never stop the scan */
		xop->xop_readdir.nmax = clamp_t(int, req->req.nmax, 1,
		    HAMMER2_READDIR_NMAX);
		break;
	case 2:
		if (req->aux.aux_data == NULL || req->aux.aux_size == 0 ||
		    req->aux.aux_size >= HAMMER2_INODE_MAXNAME) {
			error = HAMMER2_ERROR_EINVAL;
			goto out;
		}
		hammer2_xop_setname(&xop->head, req->aux.aux_data,
		    req->aux.aux_size);
		break;
	case 5:
		xop->xop_scanlhc.lhc = req->req.key_beg;
		break;
	case 6:
		xop->xop_scanall.key_beg = req->req.key_beg;
		xop->xop_scanall.key_end = req->req.key_end;
		xop->xop_scanall.resolve_flags = HAMMER2_RESOLVE_ALWAYS |
		    HAMMER2_RESOLVE_SHARED;
		xop->xop_scanall.lookup_flags = HAMMER2_LOOKUP_SHARED |
		    (req->req.lookup_flags & HAMMER2_REMOTE_LOOKUPF);
		if ((req->req.lookup_flags & HAMMER2_LOOKUP_NODATA) == 0)
			xop->xop_scanall.lookup_flags |= HAMMER2_LOOKUP_ALWAYS;
		xop->xop_scanall.prune_tid = hammer2_remote_prune_tid(req, pmp);
		/* a peer before this field sends no aux, and is sent every block */
		if (req->aux.aux_data &&
		    req->aux.aux_size == sizeof(req->have_tid))
			memcpy(&req->have_tid, req->aux.aux_data,
			    sizeof(req->have_tid));
		xop->xop_scanall.have_tid = req->have_tid;
		xop->xop_scanall.limit = clamp_t(int, req->req.nmax, 0,
		    HAMMER2_SCAN_LIMIT);
		break;
	case 7:
		xop->xop_lookup.lhc = req->req.key_beg;
		break;
	case 18:
		xop->xop_strategy.lbase = req->req.key_beg;
		break;
	case 20:
		xop->xop_bmap.lbn = req->req.key_beg;
		break;
	default:
		break;
	}
	desc->storage_func(xop, NULL, clindex);

	/*
	 * The element's FIFO, in feed order: a chain is one reply frame, a
	 * NULL chain is the end of the scan and its error is the final one.
	 * A chain left in the FIFO by an early end is dropped by the retire.
	 */
	fifo = &xop->head.collect[clindex];
	eof = 0;
	while (fifo->ri != fifo->wi) {
		chain = fifo->array[fifo->ri & fifo_mask(&xop->head)];
		nerror = fifo->errors[fifo->ri & fifo_mask(&xop->head)];
		++fifo->ri;
		if (chain == NULL) {
			error = nerror;
			eof = 1;
			break;
		}
		/* Linux: a pack held back has its place, and a chain behind it */
		if (req->nsent + !!req->npack >= READ_ONCE(req->window)) {
			error = hammer2_remote_window(req,
			    req->nsent + !!req->npack);
			if (error) {
				hammer2_chain_drop_unhold(chain);
				eof = 1;
				break;
			}
		}
		hammer2_remote_feed(req, chain, nerror);
		hammer2_chain_drop_unhold(chain);
		++fed;
		error = nerror;
	}
	hammer2_remote_feed_pack(req);	/* Linux */
	chain = NULL;
out:
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	/*
	 * Linux: the XOP and the inode go before the lock does, since the
	 * snapshot's PFS they name can be freed by whoever takes it next.
	 */
	rkey = (xop && req->idx == 1) ? xop->xop_readdir.rkey :
	    (xop && req->idx == 6) ? xop->xop_scanall.key_end : HAMMER2_KEY_MAX;
	if (xop) {
		hammer2_xop_retire(&xop->head, 1U << clindex);
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	}
	if (ip)
		hammer2_inode_drop(ip);
	if (pmp)
		hammer2_lk_unlock(&hammer2_mntlk);
	if (hammer2_debug & 0x0100)
		kprintf("H2 SERVE %s inum=%016llx fed=%d bytes=%llu error=%08x%s%s%s ms=%u\n",
		    hammer2_remote_cmd_name(req->idx),
		    (unsigned long long)req->req.inum, fed,
		    (unsigned long long)req->nbytes, error,
		    eof ? " eof" : "", refused ? " refused" : "",
		    req->idx == 6 && (req->req.lookup_flags &
		    HAMMER2_LOOKUP_NODATA) ? " nodata" : "",
		    jiffies_to_msecs(jiffies - t0));

	/*
	 * Unhook before the closing frame: once both directions are closed
	 * the writer thread frees the state, so nothing reads it after the
	 * frame is queued.
	 */
	spin_lock(&rm->lock);
	state->any.any = NULL;
	list_del(&req->entry);
	spin_unlock(&rm->lock);
	if (refused)
		kdmsg_state_reply(state, DMSG_ERR_NOSUPP);
	else
		hammer2_remote_close(req, eof ? error : 0, eof, rkey, tid, gen);
	kdmsg_free_aux_data(&req->aux);
	kfree(req);
}


/*
 * The client side: the remote element (doc/CLUSTER_PROTOCOL_DESIGN.md, the
 * remote element and the client side).
 *
 * A PROTO_2 connection owns a connection device, a hammer2_dev_t with no
 * block device whose chains are proxies for the peer's.  A reply's chain
 * is allocated on it with the peer's blockref and a synthetic data_off, a
 * handle in block units, and the handle table records what the peer needs
 * to find the chain again.  The block is stashed on the handle by the feed
 * and taken by the first load; a later load refetches it from the peer
 * through hammer2_io_getblk_conn().  So the carried chain code runs
 * unchanged on a proxy, and the device is freed after its last chain,
 * which the ccache and the inode clusters hold past the XOP and past the
 * connection.
 *
 * A master's span, admitted by a copyinfo[] row with its cluster id,
 * registers its root as an element of the PFS of that cluster id that
 * this host holds a local element of, unless it is mounted read-write, by
 * the steps hammer2_pfsalloc() takes for a later local mount less the
 * mount count and the sync thread; the span's DELETE, the connection's end
 * and the departure of the PFS's local device detach it.  The XOP element loop
 * runs a slot on a connection device through hammer2_remote_xop(), which
 * sends the XOP as one HM2 request and feeds a proxy per reply frame.
 */
struct hammer2_rconn {
	hammer2_dev_t		*cdev;		/* the device this is */
	struct mutex		mtx;		/* dead, lpeer, every call */
	hammer2_peer_t		*lpeer;		/* the connection carrying the link */
	int			dead;		/* the link has ended */
	uint64_t		ntag;		/* the last call's tag */
	int			unclosed;	/* calls ended here and not by the peer */
	refcount_t		refs;		/* the link's, each chain's, each user's */
	wait_queue_head_t	waitq;		/* every call on the link */
	spinlock_t		hlock;		/* handle stashes */
	/*
	 * The inode blocks fed last from a pass's source snapshot, which
	 * does not change.  A chain drops its data with its last lock, and
	 * a pass locks the inodes it compares many times: each was a round
	 * trip.
	 */
	struct hammer2_rhandle	*kept[64];
	unsigned int		kept_next;
	struct xarray		byid;		/* handle number -> handle */
	struct xarray		byver;		/* a hash of a block version -> handle */
	struct work_struct	free_work;
	/*
	 * Where a frame's block goes, counted at each hand-over so the
	 * device's free can print the balance: copied from the frame, freed
	 * with its frame, stashed on a handle, a stash replaced by a newer
	 * feed or not needed, one taken by a load, a fetched block dropped
	 * for a dio filled meanwhile, a block freed with its dio, a stash
	 * freed here.
	 */
	atomic_t		nb_copied, nb_framed, nb_stashed, nb_replaced,
				nb_taken, nb_dropped, nb_diofreed, nb_devfreed;
};

/*
 * What the peer needs to find a proxy's chain again: an inode by number
 * through ipcluster, anything else by key beneath its inode through
 * lookup.  A handle stands for one block version, the peer's data_off, which
 * the peer's media does not reuse while the block is live, and its contents,
 * since a block no flush has written yet changes in place there, under one
 * identity: a block deduplicated under two keys has two handles.  Two reads
 * of two versions so load a block each and neither tests the other's.
 *
 * ponytail: the table grows with the block versions this connection has
 * seen and is freed with the device; prune handles whose dio has left the
 * hash when a long-lived connection's memory is measured.
 */
struct hammer2_rhandle {
	uint32_t		id;		/* the byid index */
	uint8_t			type;
	uint8_t			cmd;		/* descriptor index, 0 or 7 */
	struct uuid		clid;
	uint64_t		inum;
	hammer2_key_t		key;
	uint64_t		off;		/* the version: the peer's data_off, */
	uint64_t		check;		/* and a hash of its check code or data */
	char			*stash;		/* the fed block, until loaded */
	int			stash_bytes;
	unsigned int		feeds;		/* proxies about to load it, hlock */
	struct hammer2_rhandle	*next;		/* the next of one hash, hlock */
	uint8_t			methods;	/* the fed bref's, which decodes it */
	bool			kept;		/* in hammer2_rconn.kept, hlock */
};

/*
 * One reply frame, copied off the reader thread.
 */
struct hammer2_rframe {
	struct list_head	entry;
	hammer2_blockref_t	bref;
	uint32_t		bytes;
	uint32_t		error;
	char			*data;		/* kvmalloc(bytes) or NULL */
	int			npack;		/* Linux: it is so many blockrefs */
};

static void hammer2_rframe_free_on(struct hammer2_rconn *, struct hammer2_rframe *);

/* Linux: the feeds of a scan on their way or waiting to be taken, 4 MiB at most */
#define HAMMER2_REMOTE_WINDOW	(4 * HAMMER2_XOPFIFO)

/* Linux: what a scan asked ahead may feed, never more than its first window */
#define HAMMER2_AHEAD_LIMIT	(HAMMER2_XOPFIFO * HAMMER2_SCAN_COST)

/*
 * One request in flight, with two references: the caller's and the
 * transaction's, which the reply callback drops at the peer's DELETE, real
 * or simulated at the link's end.  Every field is under the connection's
 * mutex, which the callback takes on the reader thread, and nothing is
 * sent on the state once either side has closed it or the link is dead,
 * so the state is never touched after kern_dmsg may have freed it.
 */
struct hammer2_rcall {
	hammer2_dev_t		*cdev;		/* referenced */
	kdmsg_state_t		*state;
	int			idx;
	int			refs;
	uint64_t		tag;		/* sent with the request, echoed */
	struct list_head	frames;		/* received, not yet taken */
	int			nrecv;		/* feeds received */
	int			allowed;	/* feeds the window allows */
	int			ntaken;		/* feeds the caller has taken */
	int			window;		/* feeds to keep allowed and not taken */
	int			txclosed;	/* our DELETE is sent */
	int			done;		/* the peer's DELETE arrived */
	int			eof;		/* the element fed its end */
	hammer2_key_t		rkey;		/* a readdir's, from the end; 0 none */
	hammer2_tid_t		tid;		/* a snapshot's, from the end */
	hammer2_tid_t		gen;		/* its candidate, 0 none (Linux) */
	uint32_t		error;		/* HAMMER2_ERROR_* of the end */
	uint32_t		lease;		/* a lease command's answer (Linux) */
	uint32_t		hterm;		/* a snapshot's source's held term (Linux) */
	int			btime;		/* its root has the source's (Linux) */
	int			packs;		/* it may be sent packed feeds (Linux) */
	hammer2_tid_t		prune_tid;	/* of a scan asked ahead (Linux) */
	hammer2_tid_t		have_tid;	/* and its other threshold (Linux) */
	uint64_t		hcut;		/* and the cut it was elected at (Linux) */
};

/* A connection block freed by the DIO layer, for the balance above. */
void
hammer2_remote_block_freed(hammer2_dev_t *cdev, int dropped)
{
	atomic_inc(dropped ? &cdev->rconn->nb_dropped : &cdev->rconn->nb_diofreed);
}

void
hammer2_remote_dev_ref(hammer2_dev_t *cdev)
{
	refcount_inc(&cdev->rconn->refs);
}

/*
 * The free takes the hash lock, a sleeping lock, and a chain can reach its
 * free under other locks, so it runs on the module's queue, which the
 * module's exit drains.  Nothing reaches the device by then: no chain, no
 * call, no link.
 */
static void
hammer2_remote_dev_free(struct work_struct *work)
{
	struct hammer2_rconn *rc = container_of(work, struct hammer2_rconn,
	    free_work);
	hammer2_dev_t *cdev = rc->cdev;
	struct hammer2_rhandle *h;
	unsigned long id;

	/* Linux: see hammer2_cdevfree_hold_ms */
	HAMMER2_DEBUG_HOLD(hammer2_cdevfree_hold_ms, "connection device free");
	hammer2_io_hash_cleanup_all(cdev);
	hammer2_io_hash_destroy(cdev);
	xa_for_each(&rc->byid, id, h) {
		if (h->stash)
			atomic_inc(&rc->nb_devfreed);
		kvfree(h->stash);
		kfree(h);
	}
	xa_destroy(&rc->byid);
	xa_destroy(&rc->byver);
	WARN_ON(rc->unclosed);
	mutex_destroy(&rc->mtx);
	if (hammer2_debug & 0x0100)
		kprintf("H2 CDEV freed: blocks copied %d framed %d stashed %d replaced %d taken %d dropped %d diofreed %d devfreed %d\n",
		    atomic_read(&rc->nb_copied), atomic_read(&rc->nb_framed),
		    atomic_read(&rc->nb_stashed), atomic_read(&rc->nb_replaced),
		    atomic_read(&rc->nb_taken), atomic_read(&rc->nb_dropped),
		    atomic_read(&rc->nb_diofreed), atomic_read(&rc->nb_devfreed));
	kfree(rc);
	/*
	 * A reader of a pfs_hmps[] slot may still hold the device.
	 * HAMMER2_NOSLOTGRACE builds the negative control, which frees it
	 * under that reader.
	 */
#ifdef HAMMER2_NOSLOTGRACE
	kvfree(cdev);
#else
	kvfree_rcu_mightsleep(cdev);
#endif
}

void
hammer2_remote_dev_drop(hammer2_dev_t *cdev)
{
	if (refcount_dec_and_test(&cdev->rconn->refs))
		queue_work(hammer2_ra_wq, &cdev->rconn->free_work);
}

static hammer2_dev_t *
hammer2_remote_dev_alloc(hammer2_peer_t *lpeer)
{
	hammer2_dev_t *cdev;
	struct hammer2_rconn *rc;

	cdev = kvzalloc_obj(*cdev);
	rc = kzalloc_obj(*rc);
	if (cdev == NULL || rc == NULL) {
		kvfree(cdev);
		kfree(rc);
		return (NULL);
	}
	rc->cdev = cdev;
	rc->lpeer = lpeer;
	mutex_init(&rc->mtx);
	refcount_set(&rc->refs, 1);	/* the link's */
	init_waitqueue_head(&rc->waitq);
	spin_lock_init(&rc->hlock);
	xa_init_flags(&rc->byid, XA_FLAGS_ALLOC1);
	xa_init(&rc->byver);
	INIT_WORK(&rc->free_work, hammer2_remote_dev_free);
	TAILQ_INIT(&cdev->devvp_list);	/* hammer2_register_sb() walks it */
	hammer2_io_hash_init(cdev);
	cdev->rdonly = 1;
	cdev->rconn = rc;
	if (hammer2_debug & 0x0100)
		kprintf("H2 CDEV allocated\n");

	return (cdev);
}

/*
 * The link has ended: no request is sent on it again, and every request in
 * flight fails now with the closed-connection code rather than at its
 * bound.  Its transactions still close (hammer2_rcall_close_locked()).
 */
static void
hammer2_remote_dev_kill(hammer2_dev_t *cdev)
{
	struct hammer2_rconn *rc = cdev->rconn;

	mutex_lock(&rc->mtx);
	rc->dead = 1;
	rc->lpeer = NULL;
	mutex_unlock(&rc->mtx);
	wake_up_all(&rc->waitq);
}

static void
hammer2_rcall_put(struct hammer2_rcall *call)
{
	struct hammer2_rframe *f, *n;
	hammer2_dev_t *cdev = call->cdev;
	int last;

	mutex_lock(&cdev->rconn->mtx);
	last = (--call->refs == 0);
	mutex_unlock(&cdev->rconn->mtx);
	if (!last)
		return;
	list_for_each_entry_safe(f, n, &call->frames, entry)
		hammer2_rframe_free_on(cdev->rconn, f);
	kfree(call);
	hammer2_remote_dev_drop(cdev);
}

/*
 * Our side's DELETE, an HM2 frame so the server's queue sees it and
 * cancels a request still running.  Under the connection's mutex.  It goes
 * out on a dead link too: kern_dmsg frees a state only once both
 * directions are closed, and its writer, exiting, waits for every state
 * (kern_dmsg.c, kdmsg_iocom_thread_wr()) and drains a write to a dying
 * one locally, so a DELETE withheld there wedges the redial and the
 * unmount behind it.
 */
static void
hammer2_rcall_close_locked(struct hammer2_rcall *call)
{
	kdmsg_msg_t *msg;

	if (call->txclosed)
		return;
	call->txclosed = 1;
	msg = kdmsg_msg_alloc(call->state,
	    DMSG_HM2_XOP(call->idx) | DMSGF_DELETE, NULL, NULL);
	kdmsg_msg_write(msg);
}

/*
 * A fed chain's error: one of the media errors a chain carries, which the
 * collect reads as a local chain's, or EIO.  Any other bit is a control
 * code the core acts on (EAGAIN restarts the sync pass with no sleep,
 * ESRCH and EDEADLK are quorum verdicts) and no chain carries one.
 */
#define HAMMER2_REMOTE_CHAIN_ERRORS	(HAMMER2_ERROR_EIO | \
	HAMMER2_ERROR_CHECK | HAMMER2_ERROR_BADBREF)

static uint32_t
hammer2_remote_error(uint32_t error)
{
	return ((error & ~HAMMER2_REMOTE_CHAIN_ERRORS) ? HAMMER2_ERROR_EIO : error);
}

/*
 * The element's end, the error fed with its NULL chain, which the quorum
 * check reads as this master's vote (hammer2_cluster.c): a clean end, 0,
 * or ENOENT, no such key, are what a master says of the key and count.
 * Every other end is the absence of an answer, whatever made it (a
 * refusal, a server that could not take its mount lock, a frame this side
 * could not take, the peer's own media error, the bound, the link's loss),
 * and reads as unreachable, which the check counts as no vote.  A peer
 * that lies about a key is admission's to keep out
 * (doc/CLUSTER_PROTOCOL_DESIGN.md, the security model); one that fails to
 * answer must never be read as having answered, and an allowlist keeps a
 * new way of failing on the unreachable side without anyone listing it.
 */
static uint32_t
hammer2_remote_end(uint32_t error)
{
	if (error == 0 || error == HAMMER2_ERROR_ENOENT ||
	    error == HAMMER2_ERROR_ETIMEDOUT)
		return (error);
	return (HAMMER2_ERROR_ENOTCONN);
}

/* the frame's own buffer, kvmalloc()'s, is the feed's from here on */
static void
hammer2_rframe_take(struct hammer2_rframe *f, kdmsg_msg_t *msg)
{
	kdmsg_data_t aux;

	kdmsg_detach_aux_data(msg, &aux);
	if (aux.aux_data)
		adjust_malloc_leak(-(int)DMSG_DOALIGN(aux.aux_size),
		    aux.iocom->mmsg);
	f->data = aux.aux_data;
}

/*
 * The reply callback, on the reader thread, and on the writer thread for
 * the DELETEs the link's end simulates.  A frame is copied and queued; the
 * window, the frame's shape and its place in the reply are checked here,
 * where they can be read, and a peer breaking any ends the link by the
 * reader's own shutdown.
 *
 * The state outlives the call: it stays in kern_dmsg's tree until the
 * client's own DELETE goes out, and kern_dmsg passes a frame after the
 * peer's DELETE to this callback as it passed the ones before.  So the
 * close clears the call from the state before the transaction's reference
 * goes, and a frame finding none ends the link rather than reading a call
 * its consumer may have freed.  The link's simulated end reaches only a state
 * whose peer has not closed, and a frame arrives on the reader thread
 * that ran the close, so the test needs no lock.
 */
static int
hammer2_rcall_reply(kdmsg_state_t *state, kdmsg_msg_t *msg)
{
	struct hammer2_rcall *call = state->any.any;
	struct hammer2_rconn *rc;
	struct hammer2_rframe *f = NULL;
	uint32_t cmd = msg->any.head.cmd;
	const char *bad = NULL;
	int feed, lost = 0;

	if (call == NULL) {
		pr_warn("hammer2: HM2 peer sent a frame after its reply closed, ending the link\n");
		atomic_set_int(&state->iocom->msg_ctl, KDMSG_CLUSTERCTL_KILLRX);
		return (0);
	}
	rc = call->cdev->rconn;
	feed = (cmd & DMSGF_BASECMDMASK) == (DMSG_HM2_FEED & DMSGF_BASECMDMASK);
	if (feed && (cmd & DMSGF_DELETE) && msg->any.hm2_feed.bytes) {
		bad = "sent a closing feed with a chain";
	} else if (feed && (cmd & DMSGF_DELETE) == 0) {
		/* a chain, its bytes in the aux data or in its blockref */
		f = kzalloc_obj(*f);
		if (f) {
			memcpy(&f->bref, msg->any.hm2_feed.bref, sizeof(f->bref));
			f->bytes = msg->any.hm2_feed.bytes;
			f->error = hammer2_remote_error(msg->any.hm2_feed.error);
		}
		if (f && (msg->any.hm2_feed.flags & DMSG_HM2_FEEDF_PACK)) {
			f->npack = f->bytes / sizeof(f->bref);
			if (!call->packs || f->error || f->npack == 0 ||
			    f->bytes % sizeof(f->bref))
				bad = "sent packed feeds not asked for";
		}
		if (f && f->error == 0 && f->bytes) {
			if (f->bytes > HAMMER2_PBUFSIZE || msg->aux_data == NULL ||
			    msg->aux_size < f->bytes)
				bad = "sent a feed with no data for its bytes";
			else if (msg->aux_size > DMSG_DOALIGN(f->bytes))
				bad = "sent a feed with more data than its bytes";
			else
				hammer2_rframe_take(f, msg);
			if (f->data)
				atomic_inc(&rc->nb_copied);
		}
	}

	/*
	 * A frame not taken, refused or out of memory, ends the link, so no
	 * later frame is fed past the key it held: a scan's later keys would
	 * otherwise read that one as absent before the call's end is seen.
	 */
	mutex_lock(&rc->mtx);
#ifndef HAMMER2_NOCLIENTSEQ
	/*
	 * A feed of another call, or out of its place, would be taken as this
	 * call's next: a reused msgid's late frame reads as the new call's
	 * first key, a lost feed as a key the master lacks, and a repeated one
	 * stops the scan short.  The tag before the index, so a late frame is
	 * named as what it is.
	 */
	if (feed && bad == NULL) {
		if (memcmp(msg->any.hm2_feed.tag, &call->tag, sizeof(call->tag)))
			bad = "sent another call's feed";
		else if (msg->any.hm2_feed.seq != (uint32_t)call->nrecv)
			bad = (cmd & DMSGF_DELETE) ? "closed a reply short" :
			    "sent a feed out of sequence";
	}
#endif
	if (f) {
		++call->nrecv;
#ifndef HAMMER2_NOCLIENTWINDOW
		if (call->nrecv > call->allowed && bad == NULL)
			bad = "sent a feed past the window";
#else
		/* the control's reading: the frames it exists to refuse came */
		if (call->nrecv > call->allowed)
			pr_warn_once("hammer2: HM2 feed past the window taken\n");
#endif
		if ((f->error == 0 && f->bytes && f->data == NULL) || bad) {
			lost = 1;
			hammer2_rframe_free_on(rc, f);
		} else if (call->txclosed) {
			hammer2_rframe_free_on(rc, f);	/* nobody will take it */
		} else {
			list_add_tail(&f->entry, &call->frames);
		}
	} else if (bad || (feed && (cmd & DMSGF_DELETE) == 0)) {
		lost = 1;
	}
	if (lost)
		call->error = HAMMER2_ERROR_EIO;
	if (cmd & DMSGF_DELETE) {
		if (feed) {
			if (msg->any.hm2_feed.flags & DMSG_HM2_FEEDF_EOF)
				call->eof = 1;
			call->rkey = msg->any.hm2_feed.rkey;
			call->tid = msg->any.hm2_feed.tid;
			if (msg->any.hm2_feed.flags & DMSG_HM2_FEEDF_GEN)
				call->gen = msg->any.hm2_feed.gen;
			call->lease = msg->any.hm2_feed.lease;
			call->hterm = msg->any.hm2_feed.hterm;
			call->btime = (msg->any.hm2_feed.flags &
			    DMSG_HM2_FEEDF_BTIME) != 0;
			call->hcut = msg->any.hm2_feed.hcut;
			/* the peer's own, for hammer2_remote_end() to judge */
			if (call->error == 0)
				call->error = msg->any.hm2_feed.error;
		} else if (call->error == 0) {
			/* kern_dmsg's LNK_ERROR: a refusal or the link's loss */
			call->error = HAMMER2_ERROR_ENOTCONN;
		}
		call->done = 1;
		if (call->idx == DMSG_HM2_SNAPDEL_IDX &&
		    (hammer2_debug & 0x8000))
			kprintf("syncsnap: remote delete answered, error %08x\n",
			    call->error);
		if (call->txclosed)
			--rc->unclosed;
		state->any.any = NULL;
		/* our side closes here, where the state is known to be live */
		hammer2_rcall_close_locked(call);
	}
	mutex_unlock(&rc->mtx);
	__wake_up(&rc->waitq, TASK_NORMAL, 0, call);

	if (lost) {
		if (bad)
			pr_warn("hammer2: HM2 peer %s, ending the link\n",
			    bad);
		else
			pr_warn("hammer2: HM2 no memory for a feed, ending the link\n");
		atomic_set_int(&state->iocom->msg_ctl, KDMSG_CLUSTERCTL_KILLRX);
	}
	if (cmd & DMSGF_DELETE)
		hammer2_rcall_put(call);	/* the transaction's reference */
	return (0);
}

/*
 * Linux: whether no request can be sent on the link, which is the call's
 * test under rc->mtx and F1's freshness test without it.  A link whose
 * reader has exited is dead before the quiesce marks it: the writer,
 * draining toward its exit, fails a new state only at its next half-second
 * tick (kern_dmsg.c), and the remote state stays open until a reconnect or
 * the device's teardown.  rc->lpeer is the entry of the device carrying the
 * link, which outlives the connection.
 */
static int
hammer2_rconn_dead(struct hammer2_rconn *rc)
{
	hammer2_peer_t *lpeer = READ_ONCE(rc->lpeer);

	return (READ_ONCE(rc->dead) || lpeer == NULL ||
	    (READ_ONCE(lpeer->iocom.flags) & KDMSG_IOCOMF_PROTO2) == 0 ||
	    (READ_ONCE(lpeer->iocom.flags) & KDMSG_IOCOMF_EXITNOACC));
}

/*
 * Send one request: the XOP at descriptor index idx, under the inode inum
 * of the PFS whose cluster id is clid.  Returns the call, or NULL with
 * *errorp set when the link is gone.
 */
static struct hammer2_rcall *
hammer2_rcall_start(hammer2_dev_t *cdev, int idx, const struct uuid *clid,
    uint64_t inum, hammer2_key_t key_beg, hammer2_key_t key_end,
    uint32_t lookup_flags, int nmax, const char *name, size_t name_len,
    hammer2_tid_t prune_tid, int *errorp)
{
	struct hammer2_rconn *rc = cdev->rconn;
	struct hammer2_rcall *call;
	kdmsg_msg_t *msg;
	int i;

	call = kzalloc_obj(*call);
	if (call == NULL) {
		*errorp = HAMMER2_ERROR_EIO;
		return (NULL);
	}
	hammer2_remote_dev_ref(cdev);
	call->cdev = cdev;
	call->idx = idx;
	call->refs = 2;		/* the caller's and the transaction's */
	call->allowed = HAMMER2_XOPFIFO;
	call->window = idx == 6 && nmax != HAMMER2_AHEAD_LIMIT ?
	    HAMMER2_REMOTE_WINDOW : HAMMER2_XOPFIFO;
	call->packs = idx == 6 && name_len;	/* Linux: it says what it has */
	INIT_LIST_HEAD(&call->frames);

	/*
	 * A link whose reader has exited is refused here and not at the
	 * writer's next tick, so a pass sending one request per deferred
	 * directory does not wait half a second on each.  The reader can exit
	 * after the test, and the writer behind it, so the state is made only
	 * where the writer will still end it.
	 */
	mutex_lock(&rc->mtx);
	msg = NULL;
	if (!hammer2_rconn_dead(rc)) {
#if defined(HAMMER2_LOCKDEBUG)
		hammer2_debug_hold(xchg(&hammer2_rcall_open_hold_ms, 0),
		    "remote call");
#endif
		/* Linux: lever 2, the long form only with a threshold */
		msg = kdmsg_msg_alloc_open(&rc->lpeer->iocom,
		    (prune_tid ? DMSG_HM2_XOPP(idx) : DMSG_HM2_XOP(idx)) |
		    DMSGF_CREATE, hammer2_rcall_reply, call);
	}
	if (msg == NULL) {
		mutex_unlock(&rc->mtx);
		kfree(call);
		hammer2_remote_dev_drop(cdev);
		*errorp = HAMMER2_ERROR_ENOTCONN;
		return (NULL);
	}
	call->state = msg->state;
	call->tag = ++rc->ntag;
	memcpy(msg->any.hm2_xop.tag, &call->tag, sizeof(call->tag));
	msg->any.hm2_xop.pfs_clid = *clid;
	msg->any.hm2_xop.inum = inum;
	msg->any.hm2_xop.key_beg = key_beg;
	msg->any.hm2_xop.key_end = key_end;
	msg->any.hm2_xop.lookup_flags = lookup_flags;
	msg->any.hm2_xop.nmax = nmax;
	if (prune_tid)
		msg->any.hm2_xopp.prune_tid = prune_tid;
	if (name && name_len) {
		msg->aux_data = hmalloc(DMSG_DOALIGN(name_len), rc->lpeer->hmp->mmsg,
		    M_WAITOK | M_ZERO);
		memcpy(msg->aux_data, name, name_len);
		msg->aux_size = name_len;
		msg->flags |= KDMSG_FLAG_AUXALLOC;
	}
	mutex_unlock(&rc->mtx);
	/*
	 * Not under the mutex: on a link that is ending, the write of a CREATE
	 * runs the reply callback on this thread, which takes it.  The state
	 * keeps the link's writer and its iocom from here to the callback.
	 */
#if defined(HAMMER2_LOCKDEBUG)
	hammer2_debug_hold(xchg(&hammer2_rcall_write_hold_ms, 0),
	    "remote call's write");
#endif
	kdmsg_msg_write(msg);

	/*
	 * A scan's window is opened to its width at once.  At the 16 a request
	 * carries by itself the peer stopped for a round trip every 16 feeds.
	 * Only here can the peer have closed already, and then no more is asked.
	 */
	for (i = HAMMER2_XOPFIFO; i < call->window; i += HAMMER2_XOPFIFO) {
		mutex_lock(&rc->mtx);
		if (!call->done && !call->txclosed && !rc->dead) {
			call->allowed += HAMMER2_XOPFIFO;
			msg = kdmsg_msg_alloc(call->state,
			    DMSG_HM2_XOP(call->idx), NULL, NULL);
			kdmsg_msg_write(msg);
		}
		mutex_unlock(&rc->mtx);
	}

	return (call);
}

/* A reply wakes who waits for its call; the link's end wakes everyone. */
struct hammer2_rwait {
	struct wait_queue_entry	entry;
	struct hammer2_rcall	*call;
};

static int
hammer2_rcall_wake(struct wait_queue_entry *entry, unsigned int mode, int sync,
    void *call)
{
	if (call && call != container_of(entry, struct hammer2_rwait,
	    entry)->call)
		return (0);
	return (autoremove_wake_function(entry, mode, sync, call));
}

/*
 * The next frame of the reply, waiting to the call's deadline.  Returns 0
 * with a frame, or the end: HAMMER2_ERROR_EOF when the transaction closed
 * with the element's end consumed (call->eof and call->error say which),
 * HAMMER2_ERROR_ETIMEDOUT at the bound, HAMMER2_ERROR_ENOTCONN when the
 * link ended.  A continuation goes back every HAMMER2_XOPFIFO frames, once
 * that many of the window's are taken, so that the peer need not stop.  A
 * reply that has filled its window is a long one, a directory's listing,
 * and the window doubles, to a scan's at most.
 * Until the peer's DELETE the bound is tested before a queued frame is
 * taken, so a peer that keeps the next frame queued is timed out like one
 * that sends nothing.  After it every frame of the reply is here and the
 * peer has nothing left to send, so a complete reply is consumed to its
 * end whatever the consumer's own time.
 */
static int
hammer2_rcall_next(struct hammer2_rcall *call, unsigned long deadline,
    struct hammer2_rframe **fp)
{
	struct hammer2_rconn *rc = call->cdev->rconn;
	struct hammer2_rframe *f;
	struct hammer2_rwait w;
	kdmsg_msg_t *msg = NULL;
	long left;

	*fp = NULL;
	for (;;) {
		mutex_lock(&rc->mtx);
		if (!call->done && time_after(jiffies, deadline)) {
			mutex_unlock(&rc->mtx);
			return (HAMMER2_ERROR_ETIMEDOUT);
		}
		f = list_first_entry_or_null(&call->frames,
		    struct hammer2_rframe, entry);
		if (f) {
			list_del(&f->entry);
			++call->ntaken;
			/*
			 * Written under the mutex, as every frame on the state
			 * is: the reply callback takes it to see the peer's
			 * DELETE and send ours, and a continuation behind that
			 * would go out on a closed state.
			 */
			if (!call->done && !call->txclosed && !rc->dead &&
			    call->allowed - call->ntaken <=
			    call->window - HAMMER2_XOPFIFO) {
				if (call->window < HAMMER2_REMOTE_WINDOW)
					call->window *= 2;
				do {
					call->allowed += HAMMER2_XOPFIFO;
					msg = kdmsg_msg_alloc(call->state,
					    DMSG_HM2_XOP(call->idx), NULL,
					    NULL);
					kdmsg_msg_write(msg);
				} while (call->allowed - call->ntaken <=
				    call->window - HAMMER2_XOPFIFO);
			}
			mutex_unlock(&rc->mtx);
			*fp = f;
			return (0);
		}
		if (call->done) {
			mutex_unlock(&rc->mtx);
			return (HAMMER2_ERROR_EOF);
		}
		if (rc->dead) {
			mutex_unlock(&rc->mtx);
			return (HAMMER2_ERROR_ENOTCONN);
		}
		mutex_unlock(&rc->mtx);
		left = (long)(deadline - jiffies);
		if (left <= 0)
			return (HAMMER2_ERROR_ETIMEDOUT);
		w.call = call;
		init_wait_func(&w.entry, hammer2_rcall_wake);
		prepare_to_wait(&rc->waitq, &w.entry, TASK_UNINTERRUPTIBLE);
		if (!READ_ONCE(call->done) && !READ_ONCE(rc->dead) &&
		    list_empty_careful(&call->frames))
			schedule_timeout(left);
		finish_wait(&rc->waitq, &w.entry);
	}
}

/*
 * The caller's end.  A call the peer has not closed is ordinary, since a
 * frontend that goes away ends its call at once.  It keeps its state, and
 * nothing it was sent, until the peer's DELETE.  A peer that answers its
 * pings and withholds those would have this side keep every one, so past
 * hammer2_remote_unclosed_max of them the link is ended, which closes them
 * all.
 */
static void
hammer2_rcall_end(struct hammer2_rcall *call)
{
	struct hammer2_rconn *rc = call->cdev->rconn;
	struct hammer2_rframe *f, *n;
	struct file *fp = NULL;

	mutex_lock(&rc->mtx);
	if (!call->done) {
		hammer2_rcall_close_locked(call);
		list_for_each_entry_safe(f, n, &call->frames, entry)
			hammer2_rframe_free_on(rc, f);
		INIT_LIST_HEAD(&call->frames);
		if (++rc->unclosed > READ_ONCE(hammer2_remote_unclosed_max) &&
		    !hammer2_rconn_dead(rc) &&
		    (rc->lpeer->iocom.msg_ctl & KDMSG_CLUSTERCTL_KILLRX) == 0) {
			pr_warn("hammer2: HM2 peer left %d ended requests open, ending the link\n",
			    rc->unclosed);
			fp = hammer2_remote_hangup_file(&rc->lpeer->iocom);
		}
	}
	mutex_unlock(&rc->mtx);
	hammer2_remote_hangup_end(fp);
	hammer2_rcall_put(call);
}

static void
hammer2_rframe_free(struct hammer2_rframe *f)
{
	kvfree(f->data);
	kfree(f);
}

/* The frame's block freed with it, counted against the connection. */
static void
hammer2_rframe_free_on(struct hammer2_rconn *rc, struct hammer2_rframe *f)
{
	if (f->data)
		atomic_inc(&rc->nb_framed);
	hammer2_rframe_free(f);
}

static int
hammer2_rhandle_same(const struct hammer2_rhandle *a,
    const struct hammer2_rhandle *b)
{
	return (a->off == b->off && a->check == b->check &&
	    a->type == b->type && a->cmd == b->cmd && a->inum == b->inum &&
	    a->key == b->key && a->methods == b->methods &&
	    bcmp(&a->clid, &b->clid, sizeof(a->clid)) == 0);
}

/* The handle of a block version under one identity, or NULL. */
static struct hammer2_rhandle *
hammer2_rhandle_find(struct hammer2_rconn *rc, unsigned long ver,
    const struct hammer2_rhandle *want)
{
	struct hammer2_rhandle *h;

	spin_lock(&rc->hlock);
	for (h = xa_load(&rc->byver, ver); h; h = h->next)
		if (hammer2_rhandle_same(h, want))
			break;
	spin_unlock(&rc->hlock);
	return (h);
}

/* What tells a block's versions apart beside its offset. */
static uint64_t
hammer2_rhandle_check(const hammer2_blockref_t *bref, const char *data,
    uint32_t bytes)
{
	/* a block with no check code is told apart by its data */
	if (HAMMER2_DEC_CHECK(bref->methods) == HAMMER2_CHECK_NONE ||
	    HAMMER2_DEC_CHECK(bref->methods) == HAMMER2_CHECK_DISABLED)
		return (XXH64(data, bytes, XXH_HAMMER2_SEED));
	return (XXH64(&bref->check, sizeof(bref->check), XXH_HAMMER2_SEED));
}

/*
 * The handle for a fed block: the one this block version already has, or
 * a new one, with the frame's data stashed on it for the first load.  Linux:
 * a frame sent without its data leaves the load to ask for it.
 * Returns the handle number, or 0.
 */
static uint32_t
hammer2_rhandle_get(hammer2_dev_t *cdev, struct hammer2_rframe *f,
    const struct uuid *clid, uint64_t parent_inum, bool keep)
{
	struct hammer2_rconn *rc = cdev->rconn;
	struct hammer2_rhandle *h, *nh, *xh, want = { 0 };
	unsigned long ver;
	uint32_t id;
	char *old, *out = NULL;

	want.type = f->bref.type;
	want.methods = f->bref.methods;
	want.off = f->bref.data_off;
	want.check = hammer2_rhandle_check(&f->bref, f->data, f->bytes);
	ver = hash_64(want.off ^ want.check, 20);
	want.clid = *clid;
	want.key = f->bref.key;
	if (f->bref.type == HAMMER2_BREF_TYPE_INODE) {
		want.cmd = 0;	/* ipcluster, by its own number */
		want.inum = f->data ?	/* Linux: an inode's key is its number */
		    ((hammer2_inode_data_t *)f->data)->meta.inum : f->bref.key;
	} else {
		want.cmd = 7;	/* lookup, by key beneath its inode */
		want.inum = parent_inum;
	}

	/*
	 * One block can be live under several identities, a deduplicated
	 * block under two files' keys, and a refetch asks by identity, so a
	 * feed takes the handle of its own identity.  The handles of one
	 * hash hang from the first, the one byver holds, under hlock.
	 */
	h = hammer2_rhandle_find(rc, ver, &want);
	if (h == NULL) {
		nh = kzalloc_obj(*nh);
		if (nh == NULL)
			return (0);
		*nh = want;
		if (xa_alloc(&rc->byid, &id, nh, XA_LIMIT(1, 0x7FFFFFFF),
		    GFP_KERNEL)) {
			kfree(nh);
			return (0);
		}
		nh->id = id;
		xh = xa_cmpxchg(&rc->byver, ver, NULL, nh, GFP_KERNEL);
		if (xa_is_err(xh)) {
			xa_erase(&rc->byid, id);
			kfree(nh);
			return (0);
		}
		if (xh == NULL) {
			h = nh;			/* the hash's first */
		} else {
			spin_lock(&rc->hlock);
			for (h = xh; h; h = h->next)
				if (hammer2_rhandle_same(h, &want))
					break;		/* raced */
			if (h == NULL) {
				nh->next = xh->next;
				xh->next = nh;
				h = nh;
				nh = NULL;
			}
			spin_unlock(&rc->hlock);
			if (nh) {
				xa_erase(&rc->byid, id);
				kfree(nh);
			}
		}
	}
	if (f->data == NULL)
		return (h->id);
	spin_lock(&rc->hlock);
	old = h->stash;		/* the same bytes, for a load not made yet */
	h->stash = f->data;
	h->stash_bytes = f->bytes;
	++h->feeds;		/* until hammer2_rhandle_loaded() */
	if (keep && !h->kept) {
		xh = rc->kept[rc->kept_next];
		rc->kept[rc->kept_next] = h;
		rc->kept_next = (rc->kept_next + 1) % ARRAY_SIZE(rc->kept);
		h->kept = true;
		if (xh) {
			xh->kept = false;
			if (xh->feeds == 0)
				swap(out, xh->stash);
		}
	}
	spin_unlock(&rc->hlock);
	kvfree(out);
	f->data = NULL;
	atomic_inc(&rc->nb_stashed);
	if (old) {
		atomic_inc(&rc->nb_replaced);
		kvfree(old);
	}

	return (h->id);
}

#if defined(HAMMER2_LOCKDEBUG)
/* Linux: ms between a block's arrival and its load, so two versions meet. */
static unsigned int hammer2_rload_hold_ms;
module_param_named(rload_hold_ms, hammer2_rload_hold_ms, uint, 0644);
#endif

/* A fed proxy has loaded its block, and the last one frees what is left. */
static void
hammer2_rhandle_loaded(struct hammer2_rconn *rc, uint32_t id)
{
	struct hammer2_rhandle *h = xa_load(&rc->byid, id);
	char *old = NULL;

	spin_lock(&rc->hlock);
	if (--h->feeds == 0 && !h->kept)
		swap(old, h->stash);
	spin_unlock(&rc->hlock);
	if (old) {
		atomic_inc(&rc->nb_replaced);
		kvfree(old);
	}
}

/*
 * The descriptor's index in the command table, for the descriptors a
 * remote element answers: the read set, and inode_flush and
 * inode_chain_sync, which ask nothing of the peer, since the peer flushes
 * and syncs its own element; unanswered, a chain sync on a PFS whose
 * master is remote lost its quorum and the PFS sync recorded ENOTCONN.
 * Each keeps its own command, so stage 3 can send one without the other.
 */
#define HAMMER2_REMOTE_IDX_CHAIN_SYNC	14
#define HAMMER2_REMOTE_IDX_FLUSH	17

static int
hammer2_remote_desc_idx(hammer2_xop_desc_t *desc)
{
	int i;

	for (i = 0; i < DMSG_HM2_XOP_COUNT; ++i)
		if (hammer2_remote_descs[i] == desc)
			return (i);
	if (desc == &hammer2_inode_flush_desc ||
	    desc == &hammer2_inode_flush_ordered_desc)
		return (HAMMER2_REMOTE_IDX_FLUSH);
	if (desc == &hammer2_inode_chain_sync_desc)
		return (HAMMER2_REMOTE_IDX_CHAIN_SYNC);
	return (-1);
}

/*
 * What the carried consumers trust the media for, checked on every block
 * a peer sends, fed or fetched again: a check method testcheck knows,
 * whose default arm hpanics every device; a compression the decode knows;
 * keybits a shift can take and a key aligned to them, since the slave's
 * pass copies both into its own media; a dirent's name where the media
 * keeps it, in the blockref up to its 64 bytes and in a block past them,
 * since readdir picks one by the length and a copy's check overwrites the
 * other; and an inode's name no longer than its array.  The block's own
 * check is not tested again after its first load, so the content is.
 */
static int
hammer2_remote_feed_ok(const hammer2_blockref_t *bref, uint32_t error,
    uint32_t bytes, const char *data)
{
	hammer2_key_t mask;

	switch (HAMMER2_DEC_CHECK(bref->methods)) {
	case HAMMER2_CHECK_NONE:
	case HAMMER2_CHECK_DISABLED:
	case HAMMER2_CHECK_ISCSI32:
	case HAMMER2_CHECK_XXHASH64:
	case HAMMER2_CHECK_SHA192:
		break;
	default:
		return (0);
	}
	if (HAMMER2_DEC_COMP(bref->methods) > HAMMER2_COMP_ZLIB)
		return (0);
	if (bref->keybits > 63)
		return (0);
	mask = ((hammer2_key_t)1 << bref->keybits) - 1;
	if (bref->key & mask)
		return (0);
	if (error)
		return (1);
	if (bref->type == HAMMER2_BREF_TYPE_DIRENT &&
	    ((bref->embed.dirent.namlen <= sizeof(bref->check.buf)) !=
	    (bytes == 0) || (bytes && bref->embed.dirent.namlen > bytes)))
		return (0);
	if (bref->type == HAMMER2_BREF_TYPE_INODE && bytes &&
	    (bytes < sizeof(hammer2_inode_data_t) || data == NULL ||
	    ((const hammer2_inode_data_t *)data)->meta.name_len >
	    HAMMER2_INODE_MAXNAME))
		return (0);
	return (1);
}

/*
 * Whether a fed chain is one the request can be answered with: a type its
 * storage function feeds and a key in what it asked for.  ipcluster feeds
 * the inode itself, checked by its number, since the slave's pass copies
 * it over the inode it asked about; a readdir or scanlhc feeds directory
 * entries and inodes, a readdir from its start (its end is the local
 * element's and the peer's stopping key comes back with its end) and a
 * scanlhc in its hash range, at or past its start; an nresolve the inode
 * its entry names, since the storage function resolves the entry and its
 * caller reads the result as an inode, or an errored entry; a scanall its
 * key range, and what the scanned inode holds: entries and inodes under a
 * directory, data under a file, and the inode itself only when NODIRECT
 * was not asked, since the slave's pass inserts what it is fed beneath the
 * inode it scanned.  The type is read from this side's inode, which never
 * changes it; whether a file's data is embedded is not, since this side's
 * copy is not refreshed when the master's file grows, so the slave's
 * insert refuses a block beneath a direct-data inode itself; a lookup the
 * inode of the number it asked for, which both its callers read as an inode; a
 * read or bmap the data block covering its offset, or the file's own
 * inode, which the core's lookup returns for every key of a direct-data
 * file.  A
 * direct-data file has one block, at its base, and the read completion
 * refuses an inode anywhere else, so a read takes the inode at offset 0
 * only.  An errored inode carries no number and is taken as the file's.
 * bmap names a block number, the others a key.
 */
static int
hammer2_remote_in_range(int idx, const struct hammer2_rframe *f,
    hammer2_key_t key_beg, hammer2_key_t key_end, const hammer2_inode_t *ip1,
    uint32_t lookup_flags, hammer2_tid_t prune_tid)
{
	uint64_t inum = ip1->meta.inum;
	const hammer2_blockref_t *bref = &f->bref;
	hammer2_key_t last;
	int isinode = bref->type == HAMMER2_BREF_TYPE_INODE;
	int entry = bref->type == HAMMER2_BREF_TYPE_DIRENT || isinode;
	const hammer2_inode_data_t *ipdata = isinode && f->data &&
	    f->bytes >= sizeof(hammer2_inode_data_t) ?
	    (const hammer2_inode_data_t *)f->data : NULL;
	int own = isinode && (f->error ||
	    (ipdata && ipdata->meta.inum == inum));

	if (bref->keybits > 63)		/* the proxy refuses it, after this */
		return (0);
	last = bref->key | (((hammer2_key_t)1 << bref->keybits) - 1);
	switch (idx) {
	case 0:			/* ipcluster */
		return (own);
	case 1:			/* readdir */
		return (entry && bref->key >= key_beg);
	case 2:			/* nresolve */
		return (isinode || (f->error && entry));
	case 5:			/* scanlhc */
		return (entry && bref->key >= key_beg &&
		    bref->key <= key_beg + HAMMER2_DIRHASH_LOMASK);
	case 6:			/* scanall */
		if (bref->key > key_end || last < key_beg)
			return (0);
		/*
		 * Linux: lever 2.  A range record only under a threshold
		 * this request carried, below it, and unresolved; a peer that
		 * feeds one otherwise would have the slave skip keys it never
		 * compared.
		 */
		if (bref->type == HAMMER2_BREF_TYPE_INDIRECT)
			return (prune_tid != 0 && f->error == 0 &&
			    f->bytes == 0 && bref->mirror_tid < prune_tid);
		if (own && f->error == 0)	/* an errored chain is never a focus */
			return ((lookup_flags & HAMMER2_LOOKUP_NODIRECT) == 0);
		if (ip1->meta.type == HAMMER2_OBJTYPE_DIRECTORY)
			return (entry);
		return (bref->type == HAMMER2_BREF_TYPE_DATA);
	case 7:			/* lookup */
		return (isinode && bref->key <= key_beg && last >= key_beg &&
		    (f->error || (ipdata && ipdata->meta.inum == key_beg)));
	case 20:		/* bmap */
		key_beg *= hammer2_get_logical();
		fallthrough;
	case 18:		/* strategy_read */
		if (bref->type == HAMMER2_BREF_TYPE_INODE)
			return (own && (idx == 20 || key_beg == 0));
		return (bref->type == HAMMER2_BREF_TYPE_DATA &&
		    bref->key <= key_beg && last >= key_beg);
	default:
		return (1);
	}
}

/*
 * A proxy for one fed chain: the peer's blockref with its data_off
 * replaced by the handle, locked as a storage function's chain is when it
 * is fed, its data loaded from the stash.  Only leaves are fed, since
 * chain_lookup and chain_next return leaves.  level is the lockdep level
 * the chain has on the peer, see hammer2_chain_lockdep_remote().  NULL for
 * a frame this protocol never sends.
 */
static hammer2_chain_t *
hammer2_remote_proxy(hammer2_dev_t *cdev, hammer2_pfs_t *pmp,
    struct hammer2_rframe *f, const struct uuid *clid, uint64_t parent_inum,
    unsigned int level, int nodata, hammer2_tid_t have_tid, bool frozen)
{
	hammer2_blockref_t bref = f->bref;
	hammer2_chain_t *chain;
	int radix = (int)(bref.data_off & HAMMER2_OFF_MASK_RADIX);
	bool fed = f->data != NULL;	/* Linux */
	uint32_t id = 0;

	switch (bref.type) {
	case HAMMER2_BREF_TYPE_INODE:
	case HAMMER2_BREF_TYPE_DATA:
	case HAMMER2_BREF_TYPE_DIRENT:
	case HAMMER2_BREF_TYPE_INDIRECT:	/* Linux: a range, in_range's */
		break;
	default:
		return (NULL);
	}

	if (!hammer2_remote_feed_ok(&bref, f->error, f->bytes, f->data))
		return (NULL);
	if (f->bytes) {
		if (radix < HAMMER2_RADIX_MIN || radix > HAMMER2_PBUFRADIX ||
		    (1U << radix) != f->bytes)
			return (NULL);
		if (bref.type == HAMMER2_BREF_TYPE_INODE &&
		    f->bytes < sizeof(hammer2_inode_data_t))
			return (NULL);
		if (f->error == 0) {
			id = hammer2_rhandle_get(cdev, f, clid, parent_inum,
			    frozen && bref.type == HAMMER2_BREF_TYPE_INODE);
			if (id == 0)
				return (NULL);
#if defined(HAMMER2_LOCKDEBUG)
			if (READ_ONCE(hammer2_rload_hold_ms))
				msleep(READ_ONCE(hammer2_rload_hold_ms));
#endif
			bref.data_off = ((hammer2_off_t)id << HAMMER2_PBUFRADIX) |
			    radix;
		} else {
			bref.data_off = radix;	/* no block to load */
		}
	} else if (nodata && f->error == 0 &&
	    bref.type == HAMMER2_BREF_TYPE_DATA) {
		/* a position alone, asked for: its size, no block to load */
		if (radix < HAMMER2_RADIX_MIN || radix > HAMMER2_PBUFRADIX)
			return (NULL);
		bref.data_off = radix;
	} else if (f->error == 0 && hammer2_scan_have(&bref, have_tid)) {
		/* Linux: a block this side should hold, loaded if it does not */
		if (radix < HAMMER2_RADIX_MIN || radix > HAMMER2_PBUFRADIX)
			return (NULL);
		id = hammer2_rhandle_get(cdev, f, clid, parent_inum, false);
		if (id == 0)
			return (NULL);
		bref.data_off = ((hammer2_off_t)id << HAMMER2_PBUFRADIX) | radix;
	} else if (f->error == 0 && bref.type == HAMMER2_BREF_TYPE_INDIRECT) {
		/*
		 * Linux: lever 2, a range record, which the merge reads
		 * for its key range alone: its size, no block to load.
		 */
		if (radix < HAMMER2_RADIX_MIN || radix > HAMMER2_PBUFRADIX)
			return (NULL);
		bref.data_off = radix;
	} else {
		/* only a dirent's name fits in its blockref */
		if (f->error == 0 && bref.type != HAMMER2_BREF_TYPE_DIRENT)
			return (NULL);
		bref.data_off = 0;	/* embedded in the blockref */
	}
	chain = hammer2_chain_alloc(cdev, pmp, &bref);
	if (chain)
		hammer2_chain_lockdep_remote(&chain->lock, level);
	if (chain && id && fed)
		hammer2_chain_lock(chain, HAMMER2_RESOLVE_ALWAYS |
		    HAMMER2_RESOLVE_SHARED);
	else if (chain)
		hammer2_chain_lock(chain, HAMMER2_RESOLVE_NEVER |
		    HAMMER2_RESOLVE_SHARED);
	if (id && fed)
		hammer2_rhandle_loaded(cdev->rconn, id);
	if (chain && f->error)
		chain->error = f->error;

	return (chain);
}

/*
 * The remote storage function, run by the XOP element loop for every slot
 * in place of the descriptor's own.  Returns 0 for a local element, which
 * the loop then runs; 1 when the element was answered here.
 *
 * The slot is remote when its device is a connection device, read under
 * the root inode's cluster spin, which the registration and the detach
 * write it under, with the device referenced before the spin is dropped.
 * The request names the inode by number and the PFS by cluster id, so the
 * inode's own chain at the slot is not read and an inode whose proxy came
 * from an earlier connection is served by the current one.  A proxy at a
 * slot that is no longer remote is fed as the closed connection.  The
 * wait is bounded for the whole reply, and every way it ends feeds an end
 * the quorum reads: the peer's answer through hammer2_remote_end, or
 * unreachable.  The flush feeds a clean end no peer gave (DEFER), and a
 * one-chain descriptor's close after its chain feeds no end.
 */
int
hammer2_remote_xop(hammer2_xop_head_t *xop, int clindex)
{
	hammer2_xop_t *x = (hammer2_xop_t *)xop;
	hammer2_inode_t *ip1 = xop->ip1;
	hammer2_pfs_t *pmp = ip1->pmp;
	hammer2_inode_t *iroot = pmp ? pmp->iroot : NULL;
	hammer2_dev_t *cdev = NULL;
	hammer2_chain_t *chain;
	struct hammer2_rcall *call = NULL;
	struct hammer2_rframe *f, *frame, one;	/* Linux: one of a pack */
	hammer2_key_t key_beg = 0, key_end = 0;
	hammer2_tid_t prune_tid = 0;	/* Linux: lever 2 */
	hammer2_tid_t have_tid = 0;	/* Linux: hammer2_scan_have() */
	uint32_t lookup_flags = 0;
	unsigned long deadline, t0 = jiffies;
	const char *name = NULL;
	size_t name_len = 0;
	int proxy, idx, nmax = 0, fed = 0, cap, error, onechain;
	int npack;		/* Linux */
	unsigned int level;
	hammer2_key_t maxkey = 0;

	/*
	 * Most volumes have no remote element and no proxy of one, and the
	 * root inode's lock below is the whole volume's.  One registered from
	 * here on is not among the elements this XOP runs.
	 */
	if (pmp && !READ_ONCE(pmp->remote_ever))
		return (0);

	hammer2_spin_sh(&ip1->cluster_spin);
	chain = ip1->cluster.array[clindex].chain;
	proxy = chain != NULL && hammer2_dev_is_conn(chain->hmp);
	hammer2_spin_unsh(&ip1->cluster_spin);
	if (iroot) {
		hammer2_spin_sh(&iroot->cluster_spin);
		if (hammer2_dev_is_conn(pmp->pfs_hmps[clindex])) {
			cdev = pmp->pfs_hmps[clindex];
			hammer2_remote_dev_ref(cdev);
		}
		hammer2_spin_unsh(&iroot->cluster_spin);
	}
	if (cdev == NULL) {
		if (!proxy)
			return (0);
		hammer2_xop_feed(xop, NULL, clindex, HAMMER2_ERROR_ENOTCONN);
		return (1);
	}

	idx = hammer2_remote_desc_idx(xop->desc);
	switch (idx) {
	case 0:			/* ipcluster */
		/*
		 * A pass's source snapshot (the one remote PFS held by
		 * pass_hold) does not change, so the inode the peer fed is
		 * its answer.  Asked again it cost a pass two round trips for
		 * each inode it compared, twelve for a one-file fsync of a
		 * lease holder.  A dead link is asked and fails the pass.
		 */
		if (!proxy || READ_ONCE(pmp->pass_hold) == 0 ||
		    hammer2_rconn_dead(cdev->rconn))
			break;
		chain = hammer2_inode_chain(ip1, clindex,
		    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
		if (chain == NULL)
			break;
		fed = chain->hmp == cdev && chain->error == 0 && chain->data;
		if (fed)
			hammer2_xop_feed(xop, chain, clindex, 0);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		if (fed)
			goto done;
		break;
	case 1:			/* readdir */
		key_beg = x->xop_readdir.lkey;
		key_end = x->xop_readdir.rkey;
		nmax = x->xop_readdir.nmax;
		break;
	case 2:			/* nresolve */
		name = xop->name1;
		name_len = xop->name1_len;
		break;
	case 5:			/* scanlhc */
		key_beg = x->xop_scanlhc.lhc;
		break;
	case 6:			/* scanall */
		key_beg = x->xop_scanall.key_beg;
		key_end = x->xop_scanall.key_end;
		lookup_flags = x->xop_scanall.lookup_flags &
		    HAMMER2_REMOTE_LOOKUPF;
		prune_tid = x->xop_scanall.prune_tid;	/* Linux */
		nmax = x->xop_scanall.limit;		/* Linux */
		have_tid = x->xop_scanall.have_tid;	/* Linux */
		/* Linux: a small file's data is in its inode, which is here */
		if ((ip1->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA) &&
		    (lookup_flags & HAMMER2_LOOKUP_NODIRECT) && proxy &&
		    READ_ONCE(pmp->pass_hold) &&
		    !hammer2_rconn_dead(cdev->rconn)) {
			hammer2_xop_feed(xop, NULL, clindex, 0);
			goto done;
		}
		if (have_tid) {
			name = (const char *)&have_tid;
			name_len = sizeof(have_tid);
		}
		if (x->xop_scanall.ahead &&
		    x->xop_scanall.ahead->cdev == cdev) {
			call = x->xop_scanall.ahead;
			x->xop_scanall.ahead = NULL;
			prune_tid = call->prune_tid;
			have_tid = call->have_tid;
		}
		break;
	case 7:			/* lookup */
		key_beg = x->xop_lookup.lhc;
		break;
	case 18:		/* strategy_read */
		key_beg = x->xop_strategy.lbase;
		break;
	case 20:		/* bmap, whose offset stays the local element's */
		key_beg = x->xop_bmap.lbn;
		break;
	case HAMMER2_REMOTE_IDX_CHAIN_SYNC:	/* a write at stage 3 as well */
	case HAMMER2_REMOTE_IDX_FLUSH:
		/* DEFER(stage 3: a flush over the wire): a vote no peer gave */
		hammer2_xop_feed(xop, NULL, clindex, 0);
		goto done;
	default:
		/* a request this element cannot make leaves it without a vote */
		hammer2_xop_feed(xop, NULL, clindex,
		    hammer2_remote_end(HAMMER2_ERROR_EOPNOTSUPP));
		goto done;
	}

	/*
	 * The chains a descriptor's storage function feeds at most: one for
	 * those that answer one chain, nmax for a readdir, a scan's whole
	 * range otherwise.  The window bounds the frames in flight and not
	 * their total, so a peer past this is refused here.
	 */
	switch (idx) {
	case 1:
		cap = nmax;
		break;
	case 5:
	case 6:
		cap = INT_MAX;
		break;
	default:
		cap = 1;
		break;
	}
	onechain = idx != 1 && idx != 5 && idx != 6;

	deadline = jiffies + msecs_to_jiffies(hammer2_remote_timeout_ms);
	if (call == NULL)
		call = hammer2_rcall_start(cdev, idx, &pmp->pfs_clid,
		    ip1->meta.inum, key_beg, key_end, lookup_flags, nmax, name,
		    name_len, prune_tid, &error);
	if (call == NULL) {
		hammer2_xop_feed(xop, NULL, clindex, hammer2_remote_end(error));
		goto done;
	}
	while ((error = hammer2_rcall_next(call, deadline, &frame)) == 0) {
		npack = 0;
next_feed:	/* Linux: a packed frame is many feeds without data */
		if (frame->npack) {
			one = (struct hammer2_rframe){ .bref =
			    ((hammer2_blockref_t *)frame->data)[npack++] };
			f = &one;
		} else {
			f = frame;
		}
		/*
		 * ipcluster feeds the inode's own chain and the rest its
		 * children, except an inode, which lives under the PFS root
		 * whatever directory names it.
		 */
		if (idx == 0)
			level = ip1->lock.level;
		else if (f->bref.type == HAMMER2_BREF_TYPE_INODE)
			level = iroot->lock.level + 1;
		else
			level = ip1->lock.level + 1;
		/*
		 * A scan feeds leaves in ascending key order, so a key at or
		 * below the last one fed is a repeat no honest peer sends.
		 * It also bounds a scanlhc by its hash range.
		 */
		chain = NULL;
		if (fed < cap && (fed == 0 || f->bref.key > maxkey) &&
		    hammer2_remote_in_range(idx, f, key_beg,
		    key_end, ip1, lookup_flags, prune_tid))
			chain = hammer2_remote_proxy(cdev, pmp, f,
			    &pmp->pfs_clid, ip1->meta.inum, level,
			    idx == 6 && (lookup_flags & HAMMER2_LOOKUP_NODATA),
			    have_tid, READ_ONCE(pmp->pass_hold) > 0);
		if (chain == NULL) {
			pr_warn_ratelimited("hammer2: HM2 %s feed of type %d not a proxy\n",
			    xop->desc->id, f->bref.type);
			hammer2_rframe_free_on(cdev->rconn, frame);
			error = HAMMER2_ERROR_EIO;
			break;
		}
		/*
		 * Linux: past a range record, past its whole range, so a
		 * key the peer feeds inside a range it skipped is refused.
		 */
		maxkey = f->bref.type == HAMMER2_BREF_TYPE_INDIRECT ?
		    (f->bref.key | (((hammer2_key_t)1 << f->bref.keybits) - 1)) :
		    f->bref.key;
		/*
		 * Linux: counted on the slave's host as received, the
		 * master's lookup having counted it on its own (item 8), so
		 * the pass's ranges line reads what it was fed either way.
		 */
		if (f->bref.type == HAMMER2_BREF_TYPE_INDIRECT)
			atomic_add_int(&hammer2_prune_ranges, 1);
		error = hammer2_xop_feed(xop, chain, clindex, f->error);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		++fed;
		if (error == 0 && npack < frame->npack)
			goto next_feed;
		hammer2_rframe_free_on(cdev->rconn, frame);
		if (error)	/* the frontend has gone; the call is cancelled */
			break;
	}
	if (error == HAMMER2_ERROR_EOF) {
		error = call->error;
		/*
		 * The peer's readdir stopped after nmax entries at its rkey,
		 * which the frontend must not pass, as it does not pass the
		 * local element's: an entry beyond it is one this element has
		 * not fed, and the next XOP starts there.  It is taken only
		 * from a clean end after a full batch and only past every key
		 * the peer fed, so the next XOP always starts beyond this one's
		 * start: a peer's key at or below what it fed would otherwise
		 * restart the frontend's loop at the same key for good.
		 */
		if (idx == 1 && call->eof && error == 0 && fed > 0 &&
		    fed >= x->xop_readdir.nmax && call->rkey > maxkey &&
		    call->rkey < x->xop_readdir.rkey)
			x->xop_readdir.rkey = call->rkey;
		/*
		 * A scan that stopped at the limit it was given closes with
		 * the last key it covered, which cannot lie below one it fed.
		 * The key ends this piece, and the slave destroys what it holds
		 * below it and was not fed, so a scan that contradicts itself
		 * is no answer.  A peer that knows no limit closes with
		 * HAMMER2_KEY_MAX, having fed the whole range.
		 */
		if (idx == 6 && nmax && call->eof && error == 0 &&
		    call->rkey < key_end) {
			if (fed > 0 && call->rkey >= maxkey)
				x->xop_scanall.key_end = call->rkey;
			else
				error = HAMMER2_ERROR_EIO;
		}
		/*
		 * A clean close with no end fed is an answer only from a
		 * one-chain descriptor, after that chain: a readdir or a
		 * scan always feeds its end.  Any other is a reply with no
		 * answer: having fed chains, the element's empty FIFO would
		 * read as the end the peer never sent (hammer2_xop_collect()),
		 * and having fed none, as an element still running.
		 */
		if (!call->eof && error == 0 && !(onechain && fed == 1))
			error = HAMMER2_ERROR_ENOTCONN;
		if (call->eof || error)
			hammer2_xop_feed(xop, NULL, clindex,
			    hammer2_remote_end(error));
	} else {
		hammer2_xop_feed(xop, NULL, clindex, hammer2_remote_end(error));
	}
	hammer2_rcall_end(call);
	if (hammer2_debug & 0x0100)
		kprintf("H2 REMOTE %s inum=%016llx fed=%d error=%08x end=%08x ms=%u\n",
		    xop->desc->id, (unsigned long long)ip1->meta.inum, fed,
		    error, hammer2_remote_end(error),
		    jiffies_to_msecs(jiffies - t0));
done:
	hammer2_remote_dev_drop(cdev);
	return (1);
}

/*
 * Linux: the scan that the pass will make of a file, asked for ahead, so that
 * the small files of a pass do not each wait a round trip.  The peer answers
 * in order and waits for room under its mount lock, so nothing is asked ahead
 * that its first window cannot hold: a file of a few blocks, and a directory
 * never, whose size does not say.  The call goes to the scan as
 * hammer2_xop_scanall.ahead, or to hammer2_remote_ahead_end().
 */
struct hammer2_rcall *
hammer2_remote_ahead(hammer2_inode_t *ip, hammer2_tid_t prune_tid,
    hammer2_tid_t have_tid)
{
	hammer2_pfs_t *pmp = ip->pmp;
	hammer2_dev_t *cdev = pmp->pfs_hmps[0];	/* the snapshot's only one */
	struct hammer2_rcall *call;
	int error;

	if (ip->meta.type != HAMMER2_OBJTYPE_REGFILE ||
	    (ip->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA) ||
	    ip->meta.size + HAMMER2_PBUFSIZE > HAMMER2_AHEAD_LIMIT)
		return (NULL);
	call = hammer2_rcall_start(cdev, 6, &pmp->pfs_clid, ip->meta.inum,
	    HAMMER2_KEY_MIN, HAMMER2_KEY_MAX, HAMMER2_LOOKUP_NODIRECT,
	    HAMMER2_AHEAD_LIMIT,
	    have_tid ? (const char *)&have_tid : NULL,
	    have_tid ? sizeof(have_tid) : 0, prune_tid, &error);
	if (call) {
		call->prune_tid = prune_tid;
		call->have_tid = have_tid;
	}
	return (call);
}

void
hammer2_remote_ahead_end(struct hammer2_rcall *call)
{
	if (call)
		hammer2_rcall_end(call);
}

/*
 * hammer2_io_getblk_conn()'s fetch, with no lock held: the stash the feed
 * left, a copy of it while another proxy is to load it, or the peer's
 * chain again by the handle.  The refetch asks by
 * identity and takes the handle's own version alone: the chain passed its
 * check when it was fed and is not tested again, and another proxy tests what
 * it finds here against that version's code.  A handle whose block the peer
 * has changed or removed since reads EIO.
 * Errnos are the DIO layer's, positive.
 */
int
hammer2_remote_fetch(hammer2_dev_t *cdev, hammer2_off_t lbase, int lsize,
    char **bufp)
{
	struct hammer2_rconn *rc = cdev->rconn;
	struct hammer2_rhandle *h;
	struct hammer2_rcall *call;
	struct hammer2_rframe *f;
	unsigned long deadline, t0 = jiffies;
	char *buf, *copy = NULL;
	int error;

	*bufp = NULL;
	h = xa_load(&rc->byid, (unsigned long)((lbase &
	    ~HAMMER2_OFF_MASK_RADIX) >> HAMMER2_PBUFRADIX));
	if (h == NULL)
		return (EIO);
	spin_lock(&rc->hlock);
	while (h->stash && (h->feeds > 1 || h->kept) && copy == NULL) {
		spin_unlock(&rc->hlock);
		copy = kvmalloc(lsize, GFP_NOFS | __GFP_NOFAIL);
		spin_lock(&rc->hlock);
	}
	buf = h->stash;
	if (buf && copy && h->stash_bytes == lsize) {
		buf = memcpy(copy, buf, lsize);
		copy = NULL;
		atomic_inc(&rc->nb_copied);
	} else {
		h->stash = NULL;
	}
	spin_unlock(&rc->hlock);
	kvfree(copy);
	if (buf) {
		atomic_inc(&rc->nb_taken);
		if (h->stash_bytes != lsize) {
			atomic_inc(&rc->nb_dropped);
			kvfree(buf);
			return (EIO);
		}
		*bufp = buf;
		return (0);
	}

	/*
	 * ponytail: two threads refetching one handle send two requests and
	 * the second fill is discarded; share one in-flight request when a
	 * contended refetch is measured.
	 */
	deadline = jiffies + msecs_to_jiffies(hammer2_remote_timeout_ms);
	call = hammer2_rcall_start(cdev, h->cmd, &h->clid, h->inum, h->key, 0,
	    0, 0, NULL, 0, 0, &error);
	if (call == NULL)
		return (EIO);
	error = EIO;
	while (hammer2_rcall_next(call, deadline, &f) == 0) {
		if (buf == NULL && f->error == 0 && f->data &&
		    f->bref.type == h->type && f->bref.key == h->key &&
		    f->bytes == (uint32_t)lsize &&
		    f->bref.methods == h->methods &&
		    f->bref.data_off == h->off &&
		    hammer2_rhandle_check(&f->bref, f->data, f->bytes) ==
		    h->check &&
		    hammer2_remote_feed_ok(&f->bref, 0, f->bytes, f->data) &&
		    (h->type != HAMMER2_BREF_TYPE_INODE ||
		    ((hammer2_inode_data_t *)f->data)->meta.inum == h->inum)) {
			buf = f->data;
			f->data = NULL;
			atomic_inc(&rc->nb_taken);
			error = 0;
		}
		hammer2_rframe_free_on(rc, f);
	}
	hammer2_rcall_end(call);
	if (hammer2_debug & 0x0100)
		kprintf("H2 REFETCH handle=%u type=%d error=%d ms=%u\n",
		    h->id, h->type, error, jiffies_to_msecs(jiffies - t0));
	*bufp = buf;

	return (error);
}

/*
 * Registration and detach.  One work item per connection, never the
 * server's queue: two masters span each other at once, and a registration
 * waiting on the one thread that also serves the peer's requests would
 * wait on a peer waiting on it.
 */
#define HAMMER2_REMOTE_NCAND	4	/* spans taken per run */

struct hammer2_rcand {
	kdmsg_state_t		*state;		/* the span, by identity */
	struct uuid		peer_id;	/* its cluster id */
	struct uuid		pfs_id;
	uint8_t			pfs_type;
	hammer2_chain_t		*chain;		/* the root proxy, referenced */
	char			name[HAMMER2_INODE_MAXNAME + 1];
	hammer2_blockset_t	blockset;
	int			lease;		/* Linux: 1 taken as the lease's holder, 2 as no lower */
	hammer2_volconf_t	rec;		/* Linux: this member's record, then its */
	int			granted;	/* Linux: this member's promise is to it */
	int			promised;	/* Linux: or to another, as it is asked */
	unsigned int		grants;		/* Linux: pmp->lease_grants then */
	uint32_t		was;		/* Linux: its record's term then */
	struct file		*dup;		/* Linux: an older link of its member's, to end */
};

/*
 * The pass's source snapshot of a remote master, what hammer2_pfs_snapshot()
 * gives the local pass, for an element on a connection device
 * (hammer2_sync_snap_remote()): the master takes it on its own device
 * at SNAPSHOT, names it <label>.h2sync-peer itself whatever name the
 * request's aux carries, deletes a stale snapshot of that name first, and
 * feeds the snapshot root with the transaction id on the closing frame.
 * The root is registered here as the local one is, by hammer2_pfsalloc()
 * under hammer2_mntlk, which the caller holds: a PFS of its own by the
 * snapshot's fresh cluster id and under the name the pass asked for, its
 * one element the proxy on this device, so the pass's reads of it go over
 * the wire under that id as the element's do, and the master serves it
 * unmounted as a snapshot that link took.  The root is taken only as a
 * snapshot of the name the master gives it, since a peer could feed any
 * inode.  Errnos, as hammer2_pfs_snapshot() returns them.
 *
 * The caller's hold of hammer2_mntlk is let go for the wait and taken again
 * for the registration.  The master serves the request under its own, so of
 * two hosts that each copy a cluster of the other's, each asking under its
 * lock waited for the other's until the bound failed both passes.  Returns
 * with the lock held on 0 and without it on an errno; what the lock covers
 * may have changed in between, and is the caller's to read again.  A
 * snapshot that fails a check here is given back.  One whose lock was
 * refused is left with the master, which answers the next request with it:
 * the holder may be a delete waiting for this thread to stop, and a second
 * wait for the peer would be spent under its lock.
 *
 * The master's sync of what it holds dirty runs inside the bound.  One that
 * outlasts it fails the pass, and the next pass is answered with the snapshot
 * that sync ended in (hammer2_remote_snapshot()).
 */
int
hammer2_remote_snapshot_take(hammer2_thread_t *thr, int clindex,
    const char *name, hammer2_tid_t *tidp, hammer2_pfs_t **spmpp,
    struct hammer2_snapgen *sg)
{
	const hammer2_inode_data_t *ripdata;
	hammer2_inode_data_t *local = NULL;
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_dev_t *cdev = NULL;
	struct hammer2_rcall *call;
	struct hammer2_rframe *f;
	hammer2_chain_t *chain = NULL;
	hammer2_tid_t tid = 0, gen = 0;
	struct uuid clid;
	unsigned long deadline;
	char want[HAMMER2_INODE_MAXNAME];
	size_t len = strlen(name), wlen;
	int error, i;

	if (tidp)
		*tidp = 0;
	if (spmpp)
		*spmpp = NULL;
	if (pmp->iroot == NULL || len == 0 || len >= HAMMER2_INODE_MAXNAME) {
		hammer2_lk_unlock(&hammer2_mntlk);
		return (EINVAL);
	}
	/*
	 * The server names the snapshot from the label of its element, which
	 * is this slot's name, the master's span's peer_label (stage 5.5,
	 * rule 5); names are freed under hammer2_mntlk, which the caller
	 * holds.  A span label is terminated inside DMSG_LABEL_SIZE at
	 * receipt, so the length test cannot fire; the assert holds that, and
	 * the test refuses a name from any other source rather than cut it.
	 */
	static_assert(DMSG_LABEL_SIZE + sizeof(HAMMER2_REMOTE_PEER_SUFFIX) <=
	    HAMMER2_INODE_MAXNAME,
	    "a span's label and the peer suffix no longer fit an inode name");
	if (pmp->pfs_names[clindex] == NULL ||
	    hammer2_remote_peer_name(want, sizeof(want),
	    pmp->pfs_names[clindex], HAMMER2_MAXPEERS - 1) >= (int)sizeof(want)) {
		hammer2_lk_unlock(&hammer2_mntlk);
		return (EINVAL);
	}
	hammer2_spin_sh(&pmp->iroot->cluster_spin);
	if (hammer2_dev_is_conn(pmp->pfs_hmps[clindex])) {
		cdev = pmp->pfs_hmps[clindex];
		hammer2_remote_dev_ref(cdev);
	}
	hammer2_spin_unsh(&pmp->iroot->cluster_spin);
	hammer2_lk_unlock(&hammer2_mntlk);
	if (cdev == NULL)
		return (ENOTCONN);
	HAMMER2_DEBUG_HOLD(hammer2_snapreq_hold_ms, "snapshot request");

	deadline = jiffies + msecs_to_jiffies(hammer2_remote_timeout_ms);
	call = hammer2_rcall_start(cdev, DMSG_HM2_SNAPSHOT_IDX, &pmp->pfs_clid,
	    1, 0, 0, 0, 0, name, len, 0, &error);
	if (call == NULL) {
		hammer2_remote_dev_drop(cdev);
		return (hammer2_error_to_errno(error));
	}
	while ((error = hammer2_rcall_next(call, deadline, &f)) == 0) {
		/*
		 * The handle's cluster id is the snapshot's own, read from
		 * the fed inode, since a later load of the root fetches it
		 * again by that id.
		 */
		if (chain == NULL && f->error == 0 &&
		    f->bref.type == HAMMER2_BREF_TYPE_INODE &&
		    f->bytes >= sizeof(hammer2_inode_data_t) && f->data) {
			memcpy(&clid, &((const hammer2_inode_data_t *)f->data)->
			    meta.pfs_clid, sizeof(clid));
			chain = hammer2_remote_proxy(cdev, NULL, f, &clid, 1,
			    1, 0, 0, true);	/* a PFS root's level, hammer2_pfsalloc() */
		}
		hammer2_rframe_free_on(cdev->rconn, f);
	}
	if (error == HAMMER2_ERROR_EOF)
		error = call->error;
	tid = call->tid;
	/* Linux: lever 2, a candidate only from a clean end (item 6) */
	gen = call->error == 0 ? call->gen : 0;
	if (call->error == 0) {		/* Linux: the lease's source, or 0 */
		sg->hterm = call->hterm;
		sg->hcut = call->hcut;
		sg->btime = call->btime;
	}
	hammer2_rcall_end(call);
	if (chain == NULL) {
		hammer2_remote_dev_drop(cdev);
		kprintf("syncsnap: remote snapshot %s fed no root, error %08x\n",
		    name, error);
		return (error ? hammer2_error_to_errno(error) : ENOENT);
	}

	if (!hammer2_sync_mntlk(thr)) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		hammer2_remote_dev_drop(cdev);
		return (EAGAIN);
	}
	/* the slot's name is this device's while the slot is */
	error = pmp->pfs_hmps[clindex] == cdev ? EINVAL : ENOTCONN;
	if (error == EINVAL && chain->error == 0 && chain->data) {
		ripdata = &chain->data->ipdata;
		if (ripdata->meta.pfs_type == HAMMER2_PFSTYPE_MASTER &&
		    ripdata->meta.pfs_subtype == HAMMER2_PFSSUBTYPE_SNAPSHOT) {
			/* any connection's name, the unnumbered last for the line below */
			for (i = HAMMER2_MAXPEERS - 1; i >= 0 && error; --i) {
				wlen = hammer2_remote_peer_name(want,
				    sizeof(want), pmp->pfs_names[clindex], i);
				if (ripdata->meta.name_len == wlen &&
				    memcmp(ripdata->filename, want, wlen) == 0)
					error = 0;
			}
		}
		if (error)
			kprintf("syncsnap: remote snapshot %s fed a root that is not %s\n",
			    name, want);
	}
	if (error == 0) {
		local = kmalloc(sizeof(*local), GFP_KERNEL);
		if (local == NULL)
			error = ENOMEM;
	}
	if (error) {
		hammer2_lk_unlock(&hammer2_mntlk);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		hammer2_remote_snapshot_del(cdev, &clid, name);
		hammer2_remote_dev_drop(cdev);
		return (error);
	}
	/*
	 * Registered as hammer2_pfs_snapshot() registers the local one, the
	 * chain locked for the blockset it copies out; nothing merges with
	 * it, its cluster id being fresh, so one element and no thread.  The
	 * proxy keeps the name the pass asked for, by which the pass deletes
	 * it, on a copy of the root's data, since the chain's is the feed's.
	 */
	memcpy(local, &chain->data->ipdata, sizeof(*local));
	memset(local->filename, 0, sizeof(local->filename));
	memcpy(local->filename, name, len);
	local->meta.name_len = len;
	hammer2_pfsalloc(chain, local, NULL);
	kfree(local);
	if (spmpp)
		*spmpp = chain->pmp;
	if (tidp)
		*tidp = tid;
	sg->gen = gen;
	hammer2_chain_unlock(chain);
	hammer2_chain_drop(chain);
	hammer2_remote_dev_drop(cdev);
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: remote snapshot %s tid %016llx gen %016llx\n",
		    name, (long long)tid, (long long)gen);

	return (0);
}

/*
 * SNAPDEL over the link: the master deletes the snapshot it took for this
 * link, found by its cluster id, by the name it recorded.  Sent by hammer2_pfs_delete_byname() for a snapshot PFS on a
 * connection device after it has freed the PFS here, under no lock, by
 * the snapshot's own cluster id, which is how the master finds a PFS it
 * serves unmounted.  A link that has ended sends nothing, and the master
 * deletes what a lost link left at the link's end.  Errnos, of the sending
 * alone: the master takes a link's requests in order, and one for a snapshot
 * deletes what an earlier delete could not, so the next pass, and with it the
 * next save on the holder, does not wait for the answer.  The transaction's
 * reference outlives this one and goes at the answer or the link's end.
 */
int
hammer2_remote_snapshot_del(hammer2_dev_t *cdev, const struct uuid *clid,
    const char *name)
{
	struct hammer2_rcall *call;
	int error;

	hammer2_remote_dev_ref(cdev);
	call = hammer2_rcall_start(cdev, DMSG_HM2_SNAPDEL_IDX, clid, 1, 0, 0,
	    0, 0, name, strlen(name), 0, &error);
	if (call)
		hammer2_rcall_put(call);
	hammer2_remote_dev_drop(cdev);

	return (call ? 0 : hammer2_error_to_errno(error));
}

/*
 * The kernel's own admission, beside h2service's: a copyinfo[] row of this
 * volume, enabled, with the span's cluster id, and with remote_pfs_type
 * equal to type unless type is -1 (stage 5.5, rule 4).
 */
static int
hammer2_remote_admitted(hammer2_dev_t *hmp, const struct uuid *clid, int type)
{
	hammer2_volconf_t *v;
	int i, ok = 0;

	hammer2_voldata_lock(hmp);
	for (i = 0; i < HAMMER2_COPYID_COUNT; ++i) {
		v = &hmp->voldata.copyinfo[i];
		if (v->copyid && (v->flags & DMSG_VOLF_ENABLED) &&
		    (type < 0 || v->remote_pfs_type == type) &&
		    bcmp(&v->pfs_clid, clid, sizeof(*clid)) == 0) {
			ok = 1;
			break;
		}
	}
	hammer2_voldata_unlock(hmp);

	return (ok);
}

/*
 * Linux: the lease record of a cluster on this volume, kept in every
 * copyinfo[] row naming the cluster, section 2's (a1) of
 * doc/LEASE_PROTOCOL_DESIGN.md.  Read into rec as the highest term over
 * those rows and the highest level, (data_term, held, cut) compared in
 * that order (section 3); the rows carry the same record unless a write
 * was cut between two of them.  Returns how many rows name the cluster,
 * and leaves rec zero when none does.  The volume data lock is held.
 */
int
hammer2_lease_read_locked(hammer2_dev_t *hmp, const struct uuid *clid,
    hammer2_volconf_t *rec)
{
	hammer2_volconf_t *v;
	uint32_t held, rheld;
	int i, n = 0;

	bzero(rec, sizeof(*rec));
	for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i) {
		v = &hmp->voldata.copyinfo[i];
		if (v->copyid == 0 ||
		    bcmp(&v->pfs_clid, clid, sizeof(*clid)) != 0)
			continue;
		++n;
		if (v->lease_term > rec->lease_term)
			rec->lease_term = v->lease_term;
		held = v->lease_flags & HAMMER2_LEASEF_HELD;
		rheld = rec->lease_flags & HAMMER2_LEASEF_HELD;
		if (v->lease_data_term > rec->lease_data_term ||
		    (v->lease_data_term == rec->lease_data_term &&
		    (held > rheld || (held == rheld &&
		    v->lease_cut > rec->lease_cut)))) {
			rec->lease_data_term = v->lease_data_term;
			rec->lease_flags = v->lease_flags;
			rec->lease_cut = v->lease_cut;
		}
	}
	return (n);
}

/*
 * Linux: a replica's pass verified against the cut it took: its level is
 * now (term, not held, cut), written into every row naming the cluster
 * (section 3, the record's table, and L2).  Called after the verdict,
 * never before it, so a header carrying the cut carries a tree the pass
 * finished; the next volume header writes it, and a term change
 * announces nothing to the peer (section 2, the row on the wire), so no
 * hammer2_volconf_update() here.  ENOENT when no row names the cluster,
 * a cluster on local devices alone.  With term set, ESTALE and nothing
 * written when the rows' term is no longer *term: a pruned pass credits
 * only in the term its prune was decided in (step 7b, section 7).  ESTALE
 * as well once this member holds the term: an election that found the
 * target already deleted by this pass took the term while the pass was
 * between the delete and here, and its held record is not a replica's
 * level.  The election sets the holder before it writes the held record
 * under this lock, so a level written after that record reads the holder.
 */
int
hammer2_lease_record_level(hammer2_pfs_t *pmp, hammer2_dev_t *hmp,
    uint64_t cut, const uint32_t *term)
{
	const struct uuid *clid = &pmp->pfs_clid;
	hammer2_volconf_t rec, *v;
	int i, n;

	hammer2_voldata_lock(hmp);
	n = hammer2_lease_read_locked(hmp, clid, &rec);
	if (n && ((term != NULL && rec.lease_term != *term) ||
	    READ_ONCE(pmp->lease_holder))) {
		hammer2_voldata_unlock(hmp);
		return (ESTALE);
	}
	if (n) {
		hammer2_voldata_modify(hmp);
		for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i) {
			v = &hmp->voldata.copyinfo[i];
			if (v->copyid == 0 ||
			    bcmp(&v->pfs_clid, clid, sizeof(*clid)) != 0)
				continue;
			v->lease_data_term = rec.lease_term;
			v->lease_flags &= ~(HAMMER2_LEASEF_HELD |
			    HAMMER2_LEASEF_RELEASED);
			v->lease_cut = cut;
		}
	}
	hammer2_voldata_unlock(hmp);

	return (n ? 0 : ENOENT);
}

/*
 * Linux: term into every row of the device naming the cluster, under the
 * volume data lock, for the grant and the promise below.
 */
static void
hammer2_lease_set_term_locked(hammer2_dev_t *hmp, const struct uuid *clid,
    uint32_t term)
{
	hammer2_volconf_t *v;
	int i;

	hammer2_voldata_modify(hmp);
	for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i) {
		v = &hmp->voldata.copyinfo[i];
		if (v->copyid != 0 &&
		    bcmp(&v->pfs_clid, clid, sizeof(v->pfs_clid)) == 0)
			v->lease_term = term;
	}
}

/*
 * Linux: this member took term: (data_term term, held) into every row of
 * the device naming the cluster, under the volume data lock (section 3,
 * the record's table).  The cut is a replica's and is left as it is.
 */
static void
hammer2_lease_set_held_locked(hammer2_dev_t *hmp, const struct uuid *clid,
    uint32_t term)
{
	hammer2_volconf_t *v;
	int i;

	hammer2_voldata_modify(hmp);
	for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i) {
		v = &hmp->voldata.copyinfo[i];
		if (v->copyid != 0 &&
		    bcmp(&v->pfs_clid, clid, sizeof(v->pfs_clid)) == 0) {
			v->lease_data_term = term;
			v->lease_flags |= HAMMER2_LEASEF_HELD;
			v->lease_flags &= ~HAMMER2_LEASEF_RELEASED;
		}
	}
}

/*
 * Linux: commit what the rows now hold, on the device whose rows they
 * are (hammer2_vfs_sync_dev()).  Under hammer2_mntlk, which keeps it.
 */
static int
hammer2_lease_commit(hammer2_pfs_t *pmp)
{
	hammer2_dev_t *hmp;
	int error;

	hmp = hammer2_pfs_first_bdev(pmp);
	if (hmp == NULL)
		return (ENOENT);
	error = hammer2_vfs_sync_dev(pmp, hmp);
#if defined(HAMMER2_LOCKDEBUG)
	HAMMER2_DEBUG_HOLD(hammer2_lease_persist_hold_ms, "lease persist");
#endif
	return (error);
}

/*
 * Linux: the voter's wait W (doc/LEASE_PROTOCOL_DESIGN.md, section 8):
 * W >= L (1 + rho) / (1 - rho), rho the clock rate bound of 500 ppm, and a
 * jiffy for the truncation, so a promise outlasts any lease anchored no
 * earlier than it on a clock within rho.
 */
#define HAMMER2_LEASE_PROMISE_RENEWAL	1
#define HAMMER2_LEASE_PROMISE_GRANT	2

static unsigned long
hammer2_lease_wait(unsigned int lease_ms)
{
	return (msecs_to_jiffies(DIV_ROUND_UP_ULL((uint64_t)lease_ms * 1000500,
	    999500)) + 1);
}

/*
 * Linux: the promise of a cluster, under the lock.  With make set, an entry
 * is taken for a cluster with none: an unused one, or one whose promise
 * holds nothing any more.  NULL when every entry holds, and the caller then
 * neither renews nor grants.
 */
static struct hammer2_promise *
hammer2_lease_promise_find(struct hammer2_promises *ps,
    const struct uuid *clid, int make)
{
	struct hammer2_promise *p, *old = NULL;
	unsigned long now = hammer2_lease_now();
	int i;

	for (i = 0; i < ARRAY_SIZE(ps->p); ++i) {
		p = &ps->p[i];
		if (p->kind && !bcmp(&p->clid, clid, sizeof(p->clid)))
			return (p);
		if (p->kind == 0 || p->at == 0 ||
		    time_after_eq(now, p->at + p->w))
			old = p;
	}
	if (!make || old == NULL)
		return (NULL);
	bzero(old, sizeof(*old));
	old->clid = *clid;
	return (old);
}

/*
 * Linux: a promise anchored now to the member fsid, under the lock; the
 * newest replaces the cluster's, and an older term never does: a renewal's
 * answer read after this member granted a later term would let the promise
 * to that term's holder go (section 8).  EALREADY then, ENOSPC with no entry.
 * A grant renewed by the member it was made to stays one: a candidate's clock
 * answers renewals from its first round on, and one that asks the term again
 * after a long rollback may have been renewed by then.
 */
static int
hammer2_lease_promise_locked(struct hammer2_promises *ps,
    const struct uuid *clid, const struct uuid *fsid, uint32_t term, int kind,
    unsigned long w, unsigned long now)
{
	struct hammer2_promise *p = hammer2_lease_promise_find(ps, clid, 1);

	if (p == NULL)
		return (ENOSPC);
	if (term < p->term)
		return (EALREADY);
	p->granted = kind == HAMMER2_LEASE_PROMISE_GRANT ||
	    (p->granted && p->term == term &&
	    !bcmp(&p->fsid, fsid, sizeof(p->fsid)));
	p->fsid = *fsid;
	p->term = term;
	p->kind = kind;
	p->w = w;
	p->at = now;
	return (0);
}

/*
 * Linux: the milliseconds a promise of this member still holds against a
 * grant of term, 0 when none does, and which promise.  Every local device
 * of the PFS is read, since a renewal is anchored on the device whose link
 * carried it.  With two masters the device's setup holds only when its
 * media named a term then: every term this member renewed it granted, and
 * the grant answers only after its commit, so the media names it, and a
 * term granted after the setup is under the promises above.  Among more
 * (members) a renewal may be of a term this member only promised, which a
 * crash forgets, so the setup's promise holds whatever the media says.
 * A holder that let its term go cleanly ends the promise made to it
 * (hammer2_lease_promise_end()).  A promise to the member but, when one is
 * named, is passed over (hammer2_lease_follow()).
 */
static unsigned int
hammer2_lease_promised(hammer2_pfs_t *pmp, uint32_t term, int members,
    const struct uuid *but, const char **why)
{
	struct hammer2_promises *ps;
	struct hammer2_promise *p;
	hammer2_dev_t *hmp;
	unsigned long now = hammer2_lease_now(), end, left = 0;
	int i;

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);
		if (hmp == NULL)
			continue;
		ps = &hmp->promise;
		spin_lock(&ps->lock);
		p = hammer2_lease_promise_find(ps, &pmp->pfs_clid, 0);
		if (p && p->at && term > p->term &&
		    (but == NULL || bcmp(&p->fsid, but, sizeof(*but)))) {
			end = p->at + p->w;
			if (time_before(now, end) && end - now > left) {
				left = end - now;
				*why = p->kind ==
				    HAMMER2_LEASE_PROMISE_RENEWAL ?
				    "a renewal" : "a grant";
			}
		}
		end = ps->opened + ps->opened_w;
		if ((ps->opened_term || members > 2) &&
		    time_before(now, end) && end - now > left) {
			left = end - now;
			*why = "the device's setup";
		}
		spin_unlock(&ps->lock);
	}
	return (left ? max(jiffies_to_msecs(left), 1U) : 0);
}

/*
 * Linux: a grant this member served is its promise to that term's holder
 * (section 8, "a grant is a renewal"), on the device the test reads, for the
 * bound that candidate named.  Under hammer2_mntlk.
 */
static int
hammer2_lease_promise_granted(hammer2_pfs_t *pmp, const struct uuid *fsid,
    uint32_t term, unsigned int lease_ms)
{
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);
	int error;

	if (hmp == NULL)
		return (ENOENT);
	spin_lock(&hmp->promise.lock);
	error = hammer2_lease_promise_locked(&hmp->promise, &pmp->pfs_clid,
	    fsid, term, HAMMER2_LEASE_PROMISE_GRANT,
	    hammer2_lease_wait(lease_ms), hammer2_lease_now() | 1);
	spin_unlock(&hmp->promise.lock);
	++pmp->lease_grants;
	return (error);
}

/*
 * Linux: whether this member's promise is the asker's own for exactly this
 * term: one asked again, its first answer lost or its lease used up by a
 * rollback, is granted again, since no other member can hold a grant of the
 * term from here.  The rows must still name that term: a later one this
 * member took itself leaves no promise, and the entry of the one before
 * it would grant a term this member has gone past.  And the promise must be
 * a grant's: a candidate's clock answers renewals before it has won, and a
 * term this member raised itself to and only renewed is on no media, so a
 * crash would let it vote in that term twice.  Under hammer2_mntlk.
 */
static int
hammer2_lease_regrant(hammer2_pfs_t *pmp, const struct uuid *fsid,
    uint64_t term)
{
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);
	hammer2_volconf_t rec;
	struct hammer2_promise *p;
	int same;

	if (hmp == NULL || hmp->rdonly || hammer2_dev_in_error(hmp))
		return (0);
	hammer2_voldata_lock(hmp);
	same = hammer2_lease_read_locked(hmp, &pmp->pfs_clid, &rec) &&
	    rec.lease_term == term;
	hammer2_voldata_unlock(hmp);
	if (!same)
		return (0);
	spin_lock(&hmp->promise.lock);
	p = hammer2_lease_promise_find(&hmp->promise, &pmp->pfs_clid, 0);
	same = p && p->at && p->term == term && p->granted &&
	    !bcmp(&p->fsid, fsid, sizeof(p->fsid));
	spin_unlock(&hmp->promise.lock);
	return (same);
}

/*
 * Linux: the record of the member fsid reads released, so it holds no term
 * at or below the one it carries: it wrote the record under hammer2_mntlk as
 * it let the term go, and a later term of its own needs a majority's grants.
 * What this member promised that one protects nothing now, and its own
 * election need not wait W; a promise to another member stands, and so does
 * the setup's, which names none.  Under hammer2_mntlk.
 */
static void
hammer2_lease_promise_end(hammer2_pfs_t *pmp, const struct uuid *fsid,
    uint32_t term)
{
	struct hammer2_promise *p;
	hammer2_dev_t *hmp;
	int i;

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);
		if (hmp == NULL)
			continue;
		spin_lock(&hmp->promise.lock);
		p = hammer2_lease_promise_find(&hmp->promise, &pmp->pfs_clid,
		    0);
		if (p && p->term <= term &&
		    !bcmp(&p->fsid, fsid, sizeof(p->fsid)))
			p->at = 0;
		spin_unlock(&hmp->promise.lock);
	}
}

/*
 * Linux: grant term for pmp's cluster on this member (section 2, the
 * write order): refused unless above every term this member's rows
 * record, written into each of those rows on its own device, and
 * committed by the PFS's sync, whose second stage writes a volume header
 * and flushes the device cache after it.  The caller may answer only on
 * 0: the sync returns no error of its own, so a header write or cache
 * flush that failed is read from the device (hammer2_lease_commit()).
 * EROFS on a device opened read-only and EIO on one already in error,
 * neither of which can commit it, as REMOTE_ADD refuses both; ENOENT
 * with no row naming the cluster, EALREADY for a term not above the
 * record's, ERANGE for one more than HAMMER2_LEASE_TERM_STEP above it,
 * EAGAIN while a promise of this member holds (section 8, W), EIO when
 * the commit failed.  A failed commit leaves the term in memory, where
 * the next header that is written carries it.  A term moves down only where
 * a holder's service shows it was won by nobody (hammer2_lease_follow()).
 * Called under hammer2_mntlk.
 */
int
hammer2_lease_grant(hammer2_pfs_t *pmp, uint32_t term)
{
	hammer2_volconf_t rec;
	hammer2_dev_t *hmp;
	const char *why = NULL;
	unsigned int left;
	int n;

	hmp = hammer2_pfs_first_bdev(pmp);
	if (hmp == NULL)
		return (ENOENT);
	if (hmp->rdonly)
		return (EROFS);
	if (hammer2_dev_in_error(hmp))
		return (EIO);
	hammer2_voldata_lock(hmp);
	n = hammer2_lease_read_locked(hmp, &pmp->pfs_clid, &rec);
	if (n == 0 || term <= rec.lease_term) {
		hammer2_voldata_unlock(hmp);
		return (n ? EALREADY : ENOENT);
	}
	if ((uint64_t)term > (uint64_t)rec.lease_term + HAMMER2_LEASE_TERM_STEP) {
		hammer2_voldata_unlock(hmp);
		pr_warn("hammer2: lease term %u refused: more than %u above the record's %u\n",
		    term, HAMMER2_LEASE_TERM_STEP, rec.lease_term);
		return (ERANGE);
	}
	left = hammer2_lease_promised(pmp, term,
	    1 + hammer2_lease_members_locked(hmp, &pmp->pfs_clid), NULL, &why);
	if (left) {
		hammer2_voldata_unlock(hmp);
		pr_info("hammer2: lease term %u refused: promised by %s for %u ms more\n",
		    term, why, left);
		return (EAGAIN);
	}
	hammer2_lease_set_term_locked(hmp, &pmp->pfs_clid, term);
	hammer2_voldata_unlock(hmp);
	++pmp->lease_grants;

	return (hammer2_lease_commit(pmp));
}

/*
 * Linux: section 3's rule 3.  A record read in a lease frame whose term is
 * above this member's raises the member's term to the smaller of that term
 * and its own plus HAMMER2_LEASE_TERM_STEP, in every row naming the
 * cluster.  A promise, not a vote: nothing waits on its commit, the next
 * volume header carries it, and one lost in a crash is harmless, since it
 * only refuses lower terms.  Skipped on a device opened read-only or in
 * error, where the grant refuses every term.  Called under hammer2_mntlk.
 *
 * won is the data term beside it.  Where the two differ nobody has won the
 * term seen, and its member may be about to ask for this one's vote for it:
 * any frame it sends between its own grant and that request (its sync
 * thread asks for a source every 5 s) would raise this member to the term,
 * and the request would then read as one already granted.  So the raise
 * stops one short, which leaves a pair one apart at the most.
 */
void
hammer2_lease_promise(hammer2_pfs_t *pmp, uint32_t seen, uint32_t won)
{
	hammer2_volconf_t rec;
	hammer2_dev_t *hmp;

	if (seen != won && seen != 0)
		--seen;
	hmp = hammer2_pfs_first_bdev(pmp);
	if (hmp == NULL || hmp->rdonly || hammer2_dev_in_error(hmp))
		return;
	hammer2_voldata_lock(hmp);
	if (hammer2_lease_read_locked(hmp, &pmp->pfs_clid, &rec) &&
	    seen > rec.lease_term) {
		hammer2_lease_set_term_locked(hmp, &pmp->pfs_clid,
		    (uint32_t)min_t(uint64_t, seen,
		    (uint64_t)rec.lease_term + HAMMER2_LEASE_TERM_STEP));
	}
	hammer2_voldata_unlock(hmp);
}

/*
 * Linux: among three or more members, this one follows a member that
 * answered that it serves the term it holds.  Rows that name a later term
 * would have every pass of that term copy nothing (hammer2_sync_pass_snap()),
 * and they do after an election nobody won, on the candidate, on a member that
 * granted it and on one that only read the term in a gather.  The service
 * shows that nobody won it: a holder serves while enough members' renewals to
 * it are fresh, each promises for W that it grants no other, and a majority
 * for the later term would need one of them.  So the rows step down to the
 * holder's term, and only where this member's own promise to any other had run
 * out before it asked, since until then the vote it gave may still be counted,
 * and where it has granted nothing since (grants) and its rows still name the
 * term they named then (was): a later one it read of meanwhile may be a new
 * holder's, and the answer is older than that.  The step waits
 * for no commit: after a crash the media may name the later term again, and
 * the device's setup is a promise then.  Never below this member's data term,
 * which was won.  Returns 0 with nothing changed when it may not follow yet.
 * Under hammer2_mntlk.
 */
static int
hammer2_lease_follow(hammer2_pfs_t *pmp, uint32_t term, uint32_t was,
    unsigned int grants, int promised)
{
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp), *dev;
	struct hammer2_promise *p;
	hammer2_volconf_t rec;
	int i, member = hammer2_lease_member(pmp, NULL);

	hammer2_lease_record(pmp, &rec);
	if (rec.lease_term <= term) {
		hammer2_lease_promise(pmp, term, term);
		return (1);
	}
	if (hmp == NULL || hmp->rdonly || hammer2_dev_in_error(hmp) ||
	    pmp->lease_electing || rec.lease_data_term > term || promised ||
	    pmp->lease_grants != grants || rec.lease_term != was)
		return (0);
	for (i = 0; member && i < HAMMER2_MAXCLUSTER; ++i) {
		dev = hammer2_pfs_bdev(pmp, i);
		if (dev == NULL)
			continue;
		spin_lock(&dev->promise.lock);
		p = hammer2_lease_promise_find(&dev->promise, &pmp->pfs_clid,
		    0);
		if (p && p->term > term) {	/* or no renewal is recorded */
			p->term = term;
			p->granted = 0;
		}
		spin_unlock(&dev->promise.lock);
	}
	hammer2_voldata_lock(hmp);
	hammer2_lease_set_term_locked(hmp, &pmp->pfs_clid, term);
	hammer2_voldata_unlock(hmp);
	pr_info("hammer2: lease term %u was won by nobody: this member follows the holder of term %u\n",
	    rec.lease_term, term);
	return (1);
}

/*
 * Linux: this member's record for the PFS's cluster as a lease frame
 * carries it, the cluster id and the lease fields of a hammer2_volconf_t.
 * One that asks for a term or holds one is not released whatever its rows
 * still say: a member that granted it would end that promise by the flag.
 */
static void
hammer2_lease_record(hammer2_pfs_t *pmp, hammer2_volconf_t *rec)
{
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);

	bzero(rec, sizeof(*rec));
	if (hmp) {
		hammer2_voldata_lock(hmp);
		hammer2_lease_read_locked(hmp, &pmp->pfs_clid, rec);
		hammer2_voldata_unlock(hmp);
	}
	if (READ_ONCE(pmp->lease_holder))
		rec->lease_flags &= ~HAMMER2_LEASEF_RELEASED;
	rec->pfs_clid = pmp->pfs_clid;
}

/*
 * Linux: the record a lease command is answered and judged by.  On a debug
 * build lease_rec_lost makes it one of a member whose device was replaced
 * and holds no record, which with two masters is the one shape in which the
 * last holder does not lead (row 8's promote cell).  The term it grants is
 * judged against its real one.
 */
static void
hammer2_lease_record_served(hammer2_pfs_t *pmp, hammer2_volconf_t *rec)
{
	hammer2_lease_record(pmp, rec);
#if defined(HAMMER2_LOCKDEBUG)
	if (READ_ONCE(hammer2_lease_rec_lost)) {
		rec->lease_term = 0;
		rec->lease_data_term = 0;
		rec->lease_flags = 0;
		rec->lease_cut = 0;
	}
#endif
}

/* Linux: a link's entry for a cluster, under rm->lock or on leasework. */
static struct hammer2_remote_lease *
hammer2_remote_lease_find(struct hammer2_remote *rm, const struct uuid *clid)
{
	struct hammer2_remote_lease *rl;

	list_for_each_entry(rl, &rm->leases, entry)
		if (!bcmp(&rl->rec.pfs_clid, clid, sizeof(*clid)))
			return (rl);
	return (NULL);
}

/*
 * Linux: this member takes a term itself, so no renewal of an earlier one
 * may leave it: an answer on its way would else be brought back by a tick
 * that could not take hammer2_mntlk and so sends the record found last,
 * and the old holder would count a member that has granted past it.  The
 * tick that takes the lock next reads the rows again.  Under hammer2_mntlk,
 * before the grant.
 */
static void
hammer2_lease_renew_stop(hammer2_pfs_t *pmp)
{
	struct hammer2_remote_lease *rl;
	struct hammer2_remote *rm;
	hammer2_dev_t *hmp;
	int i, j;

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);
		for (j = 0; hmp && j < HAMMER2_MAXPEERS; ++j) {
			rm = hmp->peers[j].remote;
			if (rm == NULL)
				continue;
			spin_lock(&rm->lock);
			rl = hammer2_remote_lease_find(rm, &pmp->pfs_clid);
			if (rl)
				rl->ok = 0;
			spin_unlock(&rm->lock);
		}
	}
}

/*
 * Linux: the lease renewal (doc/LEASE_PROTOCOL_DESIGN.md, section 8).  A
 * replica sends its record on a PING transaction every L/4 from its own
 * work item; the holder answers on the reader thread, which may not take
 * hammer2_mntlk (an unmount holds it across hammer2_iocom_uninit(), which
 * waits for that thread), from a clock published outside the PFS list under
 * RCU.  The holder anchors a renewal per member, a member being the element
 * the link's MASTER span names, and the anchors give the holder's bound: the
 * anchor completing a majority counting the holder, plus L.  A ping proves
 * nothing of its own answer, which may still be on its way while the
 * replica's promise runs out, so the pong carries a token, the moment it was
 * served, and only a ping that brings it back anchors, at that moment: the
 * replica then had the pong, and its promise runs from no earlier.  The
 * reply's aux is the pong, which reaches no media: the term and state come
 * from the clock, not from the holder's record, which the election publishes
 * before its grant writes the term.
 */
#define HAMMER2_LEASE_PONG_NONE		0	/* this host holds no such term */
#define HAMMER2_LEASE_PONG_SERVING	1
#define HAMMER2_LEASE_PONG_REFUSING	2	/* it holds it and cannot persist */

struct hammer2_lease_pong {
	struct uuid		clid;		/* the cluster */
	uint32_t		term;		/* the term this host holds */
	uint32_t		state;		/* HAMMER2_LEASE_PONG_* */
	uint32_t		lease_ms;	/* the term's L */
	uint32_t		token;		/* the holder's clock, never 0 */
} __packed;

_Static_assert(sizeof(struct hammer2_lease_pong) == 32,
    "hammer2_lease_pong is a wire format");

/*
 * Linux: the token a ping brings back, in the label of the record it
 * carries, which names no volume there; 0 none.
 */
static uint32_t
hammer2_lease_echo(const hammer2_volconf_t *rec)
{
	uint32_t token;

	memcpy(&token, rec->label, sizeof(token));
	return (token);
}

struct hammer2_lease_clock {
	struct list_head	entry;		/* hammer2_lease_clocks, RCU */
	struct rcu_head		rcu;
	struct uuid		clid;
	uint32_t		term;
	unsigned long		lease;		/* L in jiffies, fixed at the term */
	spinlock_t		lock;		/* anchor[], until, lapsed, others */
	int			need;		/* other members a majority takes, never lowered */
	int			max;		/* other members the rows name, the most so far */
	int			nmembers;	/* those seen, by element, below */
	struct uuid		fsid[HAMMER2_MAXPEERS];
	int			serial[HAMMER2_MAXPEERS];	/* its link's key, 0 none */
	unsigned long		anchor[HAMMER2_MAXPEERS];	/* 0 none */
	unsigned long		until;		/* the bound, 0 before an anchor */
	int			lapsed;		/* the bound passed: never again */
	const hammer2_dev_t	*hmp;		/* the term's device, compared and never read */
	unsigned long		others;		/* renewals from no member */
	struct delayed_work	lapse;		/* announces the bound's passing */
	hammer2_pfs_t		*pmp;		/* the holder's, while published */
};

static LIST_HEAD(hammer2_lease_clocks);	/* written under hammer2_mntlk */

/*
 * Linux: the holder's bound, under c->lock.  Of n members a majority is
 * k = n / 2 + 1 with the holder, so the lease rests on the need = k - 1
 * newest anchors and h_m is the oldest of them; until stays 0 while fewer
 * than need anchors are set.  It never moves back, nor to 0: a row added in
 * the term raises need (hammer2_lease_need_raise()), and a holder then short
 * of anchors keeps the bound its old majority promised.  The work only
 * announces: every test of the lease compares its clock with until, since a
 * timer fires at or after its expiry, the unsafe side (row 8's entries will
 * test it the same way).  L is under half the jiffies range.
 */
static void
hammer2_lease_until_locked(struct hammer2_lease_clock *c)
{
	unsigned long a, hm = 0, until, now = hammer2_lease_now();
	int i, j, n;

	for (i = 0; i < c->nmembers; ++i) {
		a = c->anchor[i];
		if (a == 0)
			continue;
		for (j = n = 0; j < c->nmembers; ++j)
			if (c->anchor[j] && !time_before(c->anchor[j], a))
				++n;
		if (n >= c->need && (hm == 0 || time_after(a, hm)))
			hm = a;
	}
	until = (hm + c->lease) | 1;
	if (hm && (c->until == 0 || time_after(until, c->until)))
		c->until = until;
	if (c->until)
		mod_delayed_work(system_dfl_wq, &c->lapse,
		    time_after(c->until, now) ? c->until - now : 0);
}

/* Linux: the newest majority anchor's age at the bound, for the line */
static unsigned int
hammer2_lease_lapsed_ms(struct hammer2_lease_clock *c, unsigned long now)
{
	return (jiffies_to_msecs(now - (c->until - c->lease)));
}

/*
 * Linux: the bound's announcement.  It takes c->lock alone, prints through
 * printk and sets the PFS's shutdown state, which takes no other lock, so
 * hammer2_lease_holder_set() may wait for it holding hammer2_mntlk; that
 * wait is also what keeps c->pmp valid here.
 */
static void
hammer2_lease_lapse_work(struct work_struct *work)
{
	struct hammer2_lease_clock *c = container_of(to_delayed_work(work),
	    struct hammer2_lease_clock, lapse);
	unsigned long now = hammer2_lease_now();
	unsigned int ms;

	int first;

	spin_lock(&c->lock);
	if (c->until == 0) {
		spin_unlock(&c->lock);
		return;
	}
	if (time_before(now, c->until)) {
		mod_delayed_work(system_dfl_wq, &c->lapse, c->until - now);
		spin_unlock(&c->lock);
		return;
	}
	first = !c->lapsed;
	c->lapsed = 1;
	ms = hammer2_lease_lapsed_ms(c, now);
	spin_unlock(&c->lock);
	if (first)
		kprintf("lease: term %u lapsed, L %u ms, newest majority renewal %u ms before\n",
		    c->term, jiffies_to_msecs(c->lease), ms);
	/* a serve may have set lapsed first; the frontend is told here */
	hammer2_lease_down(c->pmp);
}

/*
 * Linux: a holder whose device is in error (doc/LEASE_PROTOCOL_DESIGN.md,
 * section 14, "local media failure") can persist neither a term nor a
 * commit, so its bound passes now: the next renewal is refused, and the
 * work sets the shutdown state.  Under c->lock; until is never after
 * the clock here, and never 0.
 */
static int
hammer2_lease_stop_locked(struct hammer2_lease_clock *c)
{
	if (c->lapsed)
		return (0);
	c->lapsed = 1;
	c->until = (hammer2_lease_now() - 1) | 1;
	mod_delayed_work(system_dfl_wq, &c->lapse, 0);
	return (1);
}

/*
 * Linux: called where a device is marked in error, by the sync that read
 * the failure.  A mark made before the term is published fails that
 * term's own commit instead (hammer2_vfs_sync_dev()).
 */
void
hammer2_lease_dev_error(const hammer2_dev_t *hmp)
{
	struct hammer2_lease_clock *c;
	int stopped;

	rcu_read_lock();
	list_for_each_entry_rcu(c, &hammer2_lease_clocks, entry) {
		if (c->hmp != hmp)
			continue;
		spin_lock(&c->lock);
		stopped = hammer2_lease_stop_locked(c);
		spin_unlock(&c->lock);
		if (stopped)
			pr_warn("hammer2: lease term %u stopped: its device is in error\n",
			    c->term);
	}
	rcu_read_unlock();
}

/*
 * Linux: the anchor slot of a member, under c->lock: taken at its first
 * grant or renewal, one per element and no more than the most the rows have
 * named in the term.  One past them takes the slot of a member silent for the
 * whole bound, which the bound rests on no longer: the rows name another in
 * its place, or it takes one again itself.  -1 with none.  A key names one
 * host, which has one member, so an element not seen before on the key of one
 * that was is that member made anew, and takes its slot at once: a link that
 * stands announces the old one until it ends, and of two members the term
 * would run out as the slot came free.
 */
static int
hammer2_lease_slot_locked(struct hammer2_lease_clock *c,
    const struct uuid *fsid, int serial)
{
	int i;

	for (i = 0; i < c->nmembers; ++i)
		if (!bcmp(&c->fsid[i], fsid, sizeof(*fsid))) {
			c->serial[i] = serial;
			return (i);
		}
	for (i = 0; i < c->nmembers; ++i)
		if (serial && c->serial[i] == serial)
			break;
	if (i == c->nmembers && c->nmembers == c->max) {
		for (i = 0; i < c->nmembers; ++i)
			if (!time_before(hammer2_lease_now(),
			    c->anchor[i] + c->lease))
				break;
		if (i == c->nmembers)
			return (-1);
	}
	if (i == c->nmembers)
		++c->nmembers;
	c->fsid[i] = *fsid;
	c->serial[i] = serial;
	c->anchor[i] = 0;
	return (i);
}

/*
 * Linux: a grant is a renewal.  Under hammer2_mntlk once the term is won,
 * the granting member's anchor is the moment the request was sent, before
 * the grant; a renewal that arrived before this ran is later and is kept.
 */
static void
hammer2_lease_granted(hammer2_pfs_t *pmp, const struct uuid *fsid, int serial,
    unsigned long asked)
{
	struct hammer2_lease_clock *c = pmp->lease_clock;
	int i;

	if (c == NULL)
		return;
	spin_lock(&c->lock);
	i = c->lapsed ? -1 : hammer2_lease_slot_locked(c, fsid, serial);
	if (i >= 0 &&
	    (c->anchor[i] == 0 || time_before(c->anchor[i], asked))) {
		c->anchor[i] = asked;
		hammer2_lease_until_locked(c);
	}
	spin_unlock(&c->lock);
}

static int
hammer2_link_serial(hammer2_peer_t *peer)
{
	int serial;

	hammer2_spin_sh(&peer->hmp->link_spin);
	serial = peer->link_rec.serial;
	hammer2_spin_unsh(&peer->hmp->link_spin);
	return (serial);
}

/*
 * Linux: pmp->lease_holder's one writer, under hammer2_mntlk.  A term
 * publishes the holder's clock, 0 unpublishes it; members is how many the
 * rows name with this one, how many others a majority takes following from
 * it, and lease the bound the voters were asked for.  The clock is published
 * before the term, so a term read with acquire has its clock
 * (hammer2_lease_down()); without memory for it no term is taken and ENOMEM
 * is returned, since a held term with no clock would never lapse.
 */
int
hammer2_lease_holder_set(hammer2_pfs_t *pmp, uint32_t term, int members,
    unsigned long lease)
{
	struct hammer2_lease_clock *c = pmp->lease_clock;

	if (c && c->term == term) {
		/* pairs with the acquire in hammer2_lease_down() */
		smp_store_release(&pmp->lease_holder, term);
		return (0);
	}
	WRITE_ONCE(pmp->lease_holder, 0);
	if (c) {
		list_del_rcu(&c->entry);
		WRITE_ONCE(pmp->lease_clock, NULL);
		/*
		 * Stops the work and refuses a late serve's queueing; RCU
		 * readers are the grace period's.
		 */
		disable_delayed_work_sync(&c->lapse);
		kfree_rcu(c, rcu);
	}
	if (term == 0)
		return (0);
	c = kzalloc_obj(*c);
	if (c == NULL) {
		hprintf("lease: term %u not taken: no memory for its renewal clock\n",
		    term);
		return (ENOMEM);
	}
	spin_lock_init(&c->lock);
	INIT_DELAYED_WORK(&c->lapse, hammer2_lease_lapse_work);
	c->clid = pmp->pfs_clid;
	c->term = term;
	c->lease = lease;
	c->need = members / 2;
	c->max = min(members - 1, HAMMER2_MAXPEERS);
	WRITE_ONCE(pmp->lease_need, c->need);
	c->pmp = pmp;
	c->hmp = hammer2_pfs_first_bdev(pmp);
	WRITE_ONCE(pmp->lease_clock, c);
	list_add_rcu(&c->entry, &hammer2_lease_clocks);
	/* the clock first: pairs with the acquire in hammer2_lease_down() */
	smp_store_release(&pmp->lease_holder, term);
	return (0);
}

/*
 * Linux: rows added in a term this member holds raise what the term rests
 * on, for its bound and its fsync alike: a majority of the members there were
 * need not meet a majority of those there are.  Rows deleted lower nothing
 * before the next term.  Under hammer2_mntlk.
 */
static void
hammer2_lease_need_raise(hammer2_pfs_t *pmp)
{
	struct hammer2_lease_clock *c = pmp->lease_clock;
	int members = hammer2_lease_nmembers(pmp, NULL);

	if (c == NULL || members - 1 <= c->max)
		return;
	spin_lock(&c->lock);
	c->max = min(members - 1, HAMMER2_MAXPEERS);
	c->need = max(c->need, members / 2);
	spin_unlock(&c->lock);
	if (c->need != pmp->lease_need)
		pr_info("hammer2: lease term %u rests on %d other members, %d members named\n",
		    c->term, c->need, members);
	WRITE_ONCE(pmp->lease_need, c->need);
}

/*
 * Linux: the holder's shutdown state (doc/LEASE_PROTOCOL_DESIGN.md, section
 * 7, and section 9's errnos).  A term whose bound has passed on this
 * member's clock is lost: the frontend's entries refuse EIO, reads among
 * them, and the PFS's error sequence records EIO once, so every descriptor's
 * next fsync reads it and none reads 0.  The bound is compared with the clock
 * here, as every test of the lease reads it, not left to the work's later
 * run, and under c->lock, so a renewal that moved it is never read half
 * done.  Once read the state stays until the unmount clears it: the
 * remount to read-only is refused (hammer2_reconfigure()), so the mount
 * leaves by the unmount alone, and the syncer's and the sync thread's own
 * writes go on, for the demotion pass to replace.  The serve refuses on
 * c->lapsed, which it sets at the first renewal past until and which no
 * anchor clears, so a refused renewal implies this reads down.  It takes
 * c->lock, so a caller holding it latches from its own read instead.
 * Nothing sooner sets it: a later term needs the grants of a majority, each
 * given once that member's promise here ran out or by this member past its
 * bound, so the renewals this term rests on have stopped before one is won.
 */
int
hammer2_lease_down(hammer2_pfs_t *pmp)
{
	struct hammer2_lease_clock *c;
	uint32_t term;
	int down = 0;

	if (READ_ONCE(pmp->lease_down))
		return (1);
	/* pairs with hammer2_lease_holder_set()'s release: its clock is set */
	term = smp_load_acquire(&pmp->lease_holder);
	if (term == 0)
		return (0);
	rcu_read_lock();
	c = READ_ONCE(pmp->lease_clock);
	if (c && c->term == term) {
		spin_lock(&c->lock);
		down = c->until && !time_before(hammer2_lease_now(), c->until);
		spin_unlock(&c->lock);
	}
	rcu_read_unlock();
	if (down && cmpxchg(&pmp->lease_down, 0, 1) == 0) {
		errseq_set(&pmp->fsync_err, -EIO);
		pr_warn("hammer2: lease term %u down: its bound passed, every read and write of the PFS refused until the unmount\n",
		    term);
		wake_up_all(&pmp->lease_ack_wq);
	}
	return (down);
}

/*
 * Linux: a renewal, on the reader thread.  The binding, the serial and the
 * element sit under sleeping locks and are read before the RCU section; the
 * line is printed from what was read under the clock's spinlock.  The anchor
 * is the moment the token names, inside the last L, and moves forward alone.
 * The reply is a success whatever the state, which rides the pong: a nonzero
 * error reads as a refusal of the transaction.
 */
int
hammer2_lease_renew_serve(hammer2_peer_t *peer, kdmsg_msg_t *msg)
{
	struct hammer2_lease_pong pong;
	struct hammer2_lease_clock *c;
	hammer2_volconf_t rec;
	struct uuid clid, fsid;
	kdmsg_msg_t *rmsg;
	unsigned long prev = 0, back, now = hammer2_lease_now() | 1;
	uint32_t cmd = DMSG_LNK_PING | DMSGF_REPLY | DMSGF_DELETE, token;
	int binds, serial, member = -1, found = 0, refused = 0, lapsed = 0;
	int renewed = 0;
	unsigned int age = 0, since = 0;

	memcpy(&rec, msg->aux_data, sizeof(rec));
	clid = rec.pfs_clid;		/* rec is packed */
	binds = hammer2_link_binds_key(peer, &clid);
#if defined(HAMMER2_LOCKDEBUG)
	binds = binds || READ_ONCE(hammer2_lease_plaintext);
#endif
	binds = binds && hammer2_remote_span_master(peer, &clid, NULL, 0,
	    &fsid);
	serial = hammer2_link_serial(peer);
	token = hammer2_lease_echo(&rec);
	/* the token is the low half of a time of this clock's life */
	back = token ? (uint32_t)((uint32_t)now - token) : ULONG_MAX;
	bzero(&pong, sizeof(pong));
	pong.clid = rec.pfs_clid;	/* a miss is counted against its cluster */
	rcu_read_lock();
	list_for_each_entry_rcu(c, &hammer2_lease_clocks, entry) {
		if (!binds || c->term != rec.lease_term ||
		    bcmp(&c->clid, &rec.pfs_clid, sizeof(c->clid)))
			continue;
		found = 1;
		spin_lock(&c->lock);
		/*
		 * The bound is tested before any anchor moves: a renewal at or
		 * past it, or after it, is no renewal (section 8's heal is
		 * "inside the bound").  Before the first anchor until is 0 and
		 * a member's renewal anchors as any other.  A device in error
		 * stopped the clock where it was marked; hpanic() marks them
		 * all, from any context, and is read here.
		 */
		if (READ_ONCE(hammer2_device_error))
			hammer2_lease_stop_locked(c);
		if (!c->lapsed && c->until && !time_before(now, c->until)) {
			c->lapsed = lapsed = 1;
			age = hammer2_lease_lapsed_ms(c, now);
		}
		refused = c->lapsed;
		if (refused)
			since = jiffies_to_msecs(now - c->until);
		if (!refused)
			member = hammer2_lease_slot_locked(c, &fsid, serial);
		if (member >= 0) {
			prev = c->anchor[member];
			if (back < c->lease &&
			    (prev == 0 || time_after(now - back, prev))) {
				c->anchor[member] = (now - back) | 1;
				renewed = 1;
				hammer2_lease_until_locked(c);
			}
		} else if (!refused) {
			++c->others;
		}
		spin_unlock(&c->lock);
		pong.term = c->term;
		pong.state = refused ? HAMMER2_LEASE_PONG_REFUSING :
		    HAMMER2_LEASE_PONG_SERVING;
		pong.lease_ms = jiffies_to_msecs(c->lease);
		pong.token = (uint32_t)now;
		break;
	}
	rcu_read_unlock();

	if (lapsed)
		kprintf("lease: term %u lapsed by serve, L %u ms, newest majority renewal %u ms before\n",
		    rec.lease_term, pong.lease_ms, age);
	if (found && (hammer2_debug & 0x0100)) {
		if (refused)
			kprintf("lease: renewal from serial %d term %u, refused, lapsed %u ms\n",
			    serial, rec.lease_term, since);
		else if (member < 0)
			kprintf("lease: renewal from serial %d term %u, not a member\n",
			    serial, rec.lease_term);
		else if (!renewed)
			kprintf("lease: renewal from serial %d term %u, no anchor: %s\n",
			    serial, rec.lease_term,
			    token ? "an old token" : "no token");
		else if (prev == 0)
			kprintf("lease: renewal from serial %d term %u, first\n",
			    serial, rec.lease_term);
		else
			kprintf("lease: renewal from serial %d term %u, age %u ms\n",
			    serial, rec.lease_term,
			    jiffies_to_msecs(now - back - prev));
	}

	if ((msg->state->txcmd & DMSGF_CREATE) == 0)
		cmd |= DMSGF_CREATE;	/* else the state reads as reused */
	rmsg = kdmsg_msg_alloc(msg->state, cmd, NULL, NULL);
	/* the writer sends and the free sizes the aligned length */
	rmsg->aux_data = hmalloc(DMSG_DOALIGN(sizeof(pong)), peer->hmp->mmsg,
	    M_WAITOK | M_ZERO);
	memcpy(rmsg->aux_data, &pong, sizeof(pong));
	rmsg->aux_size = sizeof(pong);
	rmsg->flags |= KDMSG_FLAG_AUXALLOC;
	kdmsg_msg_write(rmsg);
	return (0);
}

/*
 * Linux: a renewal's answer, on the reader thread.  Only a serving pong
 * naming the term of the record that was sent is a renewal; the promise is
 * anchored at its arrival, and its token kept for the next ping after that,
 * so the holder's anchor, the moment the token names, is never later than the
 * promise.  The first token of a term goes back at once, which anchors the
 * holder a round trip after the first ping and not a period.  One the
 * promise refuses, a later term's grant standing, is no renewal and is not
 * brought back.  Nothing here sleeps: the link's key was read by the work item.
 */
static int
hammer2_lease_renew_pong(kdmsg_state_t *state, kdmsg_msg_t *msg)
{
	struct hammer2_remote *rm = state->any.any;
	struct hammer2_remote_lease *rl;
	struct hammer2_lease_pong pong;
	struct uuid clid;
	unsigned long prev, now = hammer2_lease_now() | 1;
	int serial, granted, first, error;

	if ((msg->any.head.cmd & DMSGF_REPLY) == 0 || msg->aux_data == NULL ||
	    msg->aux_size != sizeof(pong))
		return (0);
	memcpy(&pong, msg->aux_data, sizeof(pong));
	clid = pong.clid;	/* pong is packed */
	spin_lock(&rm->lock);
	rl = hammer2_remote_lease_find(rm, &clid);
	if (rl == NULL) {	/* its PFS went as the answer came */
		spin_unlock(&rm->lock);
		return (0);
	}
	if (rl->ok && pong.state == HAMMER2_LEASE_PONG_REFUSING &&
	    pong.term == rl->rec.lease_term) {
		/* a refusal is no renewal: nothing is anchored */
		serial = rm->lease_serial;
		++rl->miss;
		spin_unlock(&rm->lock);
		if (hammer2_debug & 0x0100)
			kprintf("lease: refused by serial %d term %u\n", serial,
			    pong.term);
		return (0);
	}
	if (!rl->ok || pong.state != HAMMER2_LEASE_PONG_SERVING ||
	    pong.term != rl->rec.lease_term) {
		++rl->miss;
		spin_unlock(&rm->lock);
		return (0);
	}
	spin_lock(&rm->hmp->promise.lock);
	error = hammer2_lease_promise_locked(&rm->hmp->promise, &clid,
	    &rl->fsid, pong.term, HAMMER2_LEASE_PROMISE_RENEWAL,
	    hammer2_lease_wait(pong.lease_ms), now);
	spin_unlock(&rm->hmp->promise.lock);
	if (error) {
		++rl->miss;
		spin_unlock(&rm->lock);
		return (0);
	}
	prev = rl->r;
	rl->r = now;
	rl->period = msecs_to_jiffies(pong.lease_ms) / 4;
	/* a holder of an older version sends none, and is not asked at once */
	first = pong.token &&
	    (rl->token == 0 || rl->tokterm != pong.term);
	rl->token = pong.token;
	rl->tokterm = pong.term;
	rl->miss = 0;
	serial = rm->lease_serial;
	granted = rl->granted;
	spin_unlock(&rm->lock);
	if (first)
		mod_delayed_work(system_dfl_wq, &rm->leasework, 0);
	if (hammer2_debug & 0x0100)
		kprintf("lease: renewed by serial %d term %u state serving, L %u ms, %s %u ms, granted on serial %d\n",
		    serial, pong.term, pong.lease_ms,
		    prev ? "age" : "first", prev ? jiffies_to_msecs(now - prev) : 0,
		    granted);
	return (0);
}

/*
 * Linux: one replica found on the link by the tick, under hammer2_mntlk: its
 * entry is made or brought up to its record.  An entry left unseen is freed.
 * Among three or more members a source that served this member's term no
 * renewal twice running, past its bound or no holder of it, is let go here,
 * and every link asked for the one that does, now and at the thread's poll
 * (hammer2_lease_reregister()).
 */
static void
hammer2_lease_renew_found(struct hammer2_remote *rm, hammer2_pfs_t *pmp,
    int slot)
{
	struct hammer2_remote_lease *rl, *new = NULL;
	hammer2_volconf_t rec;
	struct uuid fsid;

	rl = hammer2_remote_lease_find(rm, &pmp->pfs_clid);
	if (rl && READ_ONCE(rl->miss) > 1 &&
	    hammer2_lease_nmembers(pmp, NULL) > 2) {
		hammer2_remote_detach(pmp, slot,
		    "it does not hold this member's term");
		hammer2_lease_reregister(pmp, 1);
		return;
	}
	if (!hammer2_remote_span_master(rm->peer, &pmp->pfs_clid, NULL, 0,
	    &fsid))
		return;			/* its span went; so will the slot */
	hammer2_lease_record(pmp, &rec);
	if (rl == NULL)
		rl = new = hmalloc(sizeof(*new), rm->hmp->mmsg,
		    M_WAITOK | M_ZERO);
	spin_lock(&rm->lock);
	rl->rec = rec;
	rl->fsid = fsid;
	rl->granted = READ_ONCE(pmp->lease_granted);
	rl->ok = 1;
	rl->seen = 1;
	if (new)
		list_add_tail(&new->entry, &rm->leases);
	spin_unlock(&rm->lock);
}

/* Linux: the entries the tick did not see, or all of them at the link's end. */
static void
hammer2_lease_renew_drop(struct hammer2_remote *rm, int all)
{
	struct hammer2_remote_lease *rl, *next;
	LIST_HEAD(gone);

	spin_lock(&rm->lock);
	list_for_each_entry_safe(rl, next, &rm->leases, entry) {
		if (all || !rl->seen)
			list_move(&rl->entry, &gone);
		rl->seen = 0;
	}
	spin_unlock(&rm->lock);
	list_for_each_entry_safe(rl, next, &gone, entry)
		hfree(rl, rm->hmp->mmsg, sizeof(*rl));
}

/*
 * Linux: the replica's renewal tick, for every cluster this device
 * replicates over the link.  The link's end disables this item holding
 * hammer2_mntlk, so the PFSs are looked for under a try of that lock, and a
 * failed try sends the records found last.
 */
static void
hammer2_lease_renew_work(struct work_struct *work)
{
	struct hammer2_remote *rm = container_of(to_delayed_work(work),
	    struct hammer2_remote, leasework);
	kdmsg_iocom_t *iocom = &rm->peer->iocom;
	struct hammer2_remote_lease *rl;
	hammer2_volconf_t rec;
	hammer2_pfs_t *pmp;
	hammer2_dev_t *cdev;
	kdmsg_msg_t *msg;
	unsigned long period = 0;
	uint32_t token;
	int j, ok, serial;

	if ((iocom->flags & KDMSG_IOCOMF_PROTO2) == 0 ||
	    (iocom->msg_ctl & KDMSG_CLUSTERCTL_KILLRX))
		return;
	serial = hammer2_link_serial(rm->peer);
	spin_lock(&rm->lock);
	rm->lease_serial = serial;
	spin_unlock(&rm->lock);
	if (hammer2_lk_tryex(&hammer2_mntlk)) {
		spin_lock(&rm->lock);
		cdev = rm->cdev;
		spin_unlock(&rm->lock);
		TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
			if (cdev == NULL || pmp->iroot == NULL ||
			    !READ_ONCE(pmp->lease_replica))
				continue;
			for (j = 0; j < HAMMER2_MAXCLUSTER; ++j)
				if (pmp->pfs_hmps[j] == cdev)
					break;
			if (j < HAMMER2_MAXCLUSTER)
				hammer2_lease_renew_found(rm, pmp, j);
		}
		hammer2_lease_renew_drop(rm, 0);
		hammer2_lk_unlock(&hammer2_mntlk);
	}
	/* this item alone changes the list, so it stands between two pings */
	list_for_each_entry(rl, &rm->leases, entry) {
		spin_lock(&rm->lock);
		ok = rl->ok;
		rec = rl->rec;
		token = rl->tokterm == rec.lease_term ? rl->token : 0;
		if (rl->period && (period == 0 || rl->period < period))
			period = rl->period;
		spin_unlock(&rm->lock);
		if (!ok)
			continue;
		memcpy(rec.label, &token, sizeof(token));
#if defined(HAMMER2_LOCKDEBUG)
		hammer2_debug_hold(xchg(&hammer2_lease_renew_hold_ms, 0),
		    "lease renew");
#endif
		msg = kdmsg_msg_alloc_open(iocom,
		    DMSG_LNK_PING | DMSGF_CREATE | DMSGF_DELETE,
		    hammer2_lease_renew_pong, rm);
		if (msg == NULL)
			return;		/* the link ended since the test */
		msg->aux_data = hmalloc(DMSG_DOALIGN(sizeof(rec)),
		    rm->hmp->mmsg, M_WAITOK | M_ZERO);
		memcpy(msg->aux_data, &rec, sizeof(rec));
		msg->aux_size = sizeof(rec);
		msg->flags |= KDMSG_FLAG_AUXALLOC;
		kdmsg_msg_write(msg);
	}
	if (period == 0)
		period = msecs_to_jiffies(hammer2_remote_timeout_ms) / 4;
	mod_delayed_work(system_dfl_wq, &rm->leasework, max(period, 1UL));
}

/*
 * Linux: whether a span on this link announces a MASTER of the cluster,
 * its label copied out for the lines that name the asker and, when fsid is
 * not NULL, the element's pfs_fsid as the span announced it.
 */
static int
hammer2_remote_span_master(hammer2_peer_t *peer, const struct uuid *clid,
    char *label, size_t len, struct uuid *fsid)
{
	return (hammer2_remote_span_typed(peer, clid, HAMMER2_PFSTYPE_MASTER,
	    label, len, fsid));
}

static int
hammer2_remote_span_typed(hammer2_peer_t *peer, const struct uuid *clid,
    uint8_t type, char *label, size_t len, struct uuid *fsid)
{
	struct hammer2_span *span;
	int found = 0;

	hammer2_spin_ex(&peer->span_spin);
	TAILQ_FOREACH(span, &peer->spanq, entry) {
		if (span->pfs_type == type &&
		    bcmp(&span->peer_id, clid, sizeof(*clid)) == 0) {
			if (label)
				strscpy(label, span->peer_label, len);
			if (fsid)
				*fsid = span->pfs_id;
			found = 1;
			break;
		}
	}
	hammer2_spin_unex(&peer->span_spin);

	return (found);
}

/*
 * Linux: the connection device of an open link, referenced, or NULL.
 */
static hammer2_dev_t *
hammer2_remote_cdev(hammer2_peer_t *peer)
{
	struct hammer2_remote *rm = peer->remote;
	hammer2_dev_t *cdev = NULL;

	if (rm == NULL)
		return (NULL);
	spin_lock(&rm->lock);
	if (rm->state == HAMMER2_REMOTE_OPEN && rm->cdev) {
		cdev = rm->cdev;
		hammer2_remote_dev_ref(cdev);
	}
	spin_unlock(&rm->lock);
	return (cdev);
}

static uint32_t
hammer2_lease_answer(int error)
{
	switch (error) {
	case 0:
		return (DMSG_HM2_LEASE_OK);
	case EALREADY:
		return (DMSG_HM2_LEASE_STALE);
	case ERANGE:
		return (DMSG_HM2_LEASE_RANGE);
	case EAGAIN:
		return (DMSG_HM2_LEASE_PROMISED);
	case ENOENT:
		return (DMSG_HM2_LEASE_NOROW);
	case EROFS:
		return (DMSG_HM2_LEASE_RDONLY);
	default:
		return (DMSG_HM2_LEASE_EIO);
	}
}

/*
 * Linux: the credit entry of a member, under hammer2_mntlk: its own, or for
 * a member with none an unused one or one of an earlier term, whose member
 * the rows may name no longer, or in a full cluster the one furthest behind,
 * which a member that is still there takes back.  A member made anew takes
 * the entry its key had (hammer2_lease_slot_locked()): with one each, one host
 * would count as two of the members a ticket needs.
 */
static struct hammer2_lease_ack *
hammer2_lease_ack_of(hammer2_pfs_t *pmp, const struct uuid *fsid, int serial)
{
	struct hammer2_lease_ack *a, *old = NULL, *low = &pmp->lease_acks[0];
	struct hammer2_lease_ack *key = NULL;
	int i;

	for (i = 0; i < HAMMER2_MAXPEERS; ++i) {
		a = &pmp->lease_acks[i];
		if (a->term && !bcmp(&a->fsid, fsid, sizeof(*fsid)))
			return (a);
		if (a->term && serial && a->serial == serial)
			key = a;
		if (a->term != pmp->lease_holder && (old == NULL ||
		    a->term < old->term))
			old = a;
		if (a->ticket < low->ticket)
			low = a;
	}
	if (key)
		return (key);
	return (old ? old : low);
}

/*
 * Linux: a replica's VERIFIED (doc/LEASE_PROTOCOL_DESIGN.md, sections 6 and
 * 12), under hammer2_mntlk.  Credited only in the term this mount holds,
 * for the snapshot this link took of the PFS at the cut the asker's record
 * carries: that member's credited tickets rise to those that snapshot's
 * sync took, and the PFS's to the ticket lease_need members reach.  A link
 * holds one snapshot per source, so the source and the cut name it.
 * EALREADY when nothing is credited.
 */
static int
hammer2_lease_credit(struct hammer2_remote *rm, hammer2_pfs_t *pmp,
    const hammer2_volconf_t *asker, const struct uuid *fsid, const char *peer,
    hammer2_off_t rfree, hammer2_off_t rreserved)
{
	struct hammer2_remote_snap *snap;
	struct hammer2_lease_ack *a, *b;
	hammer2_blockset_t bset;
	hammer2_inode_meta_t meta;	/* Linux */
	hammer2_off_t hfree = 0;
	uint64_t ticket = 0, acked;
	char name[HAMMER2_INODE_MAXNAME];
	int found = 0, cl = -1, serial = hammer2_link_serial(rm->peer), i, j, n;

	if (asker->lease_data_term != 0 &&
	    asker->lease_data_term == pmp->lease_holder) {
		spin_lock(&rm->lock);
		list_for_each_entry(snap, &rm->snaps, entry) {
			if (snap->tid == asker->lease_cut &&
			    bcmp(&snap->src_clid, &pmp->pfs_clid,
			    sizeof(snap->src_clid)) == 0) {
				ticket = snap->ticket;
				bset = snap->blockset;
				meta = snap->meta;
				cl = snap->cl;
				hfree = snap->hfree;
				strscpy(name, snap->name, sizeof(name));
				found = 1;
				break;
			}
		}
		spin_unlock(&rm->lock);
	}
	a = found ? hammer2_lease_ack_of(pmp, fsid, serial) : NULL;
	if (a == NULL) {
		pr_info_ratelimited("hammer2: lease verified from %s term %u cut %016llx not counted, holding %u\n",
		    peer, asker->lease_data_term,
		    (unsigned long long)asker->lease_cut, pmp->lease_holder);
		return (EALREADY);
	}
	/*
	 * Linux: the replica is done with the snapshot, which goes before the
	 * savers below are let go, so that the commit of their next save has
	 * the delete in it.  At the SNAPDEL, which comes after that commit, it
	 * left the device to be written once more at the next snapshot.  One
	 * that cannot go now is the SNAPDEL's.
	 */
	hammer2_pfs_delete_byname(pmp->pfs_hmps[cl], name,
	    HAMMER2_PFSDEL_LOCKED | HAMMER2_PFSDEL_SNAPONLY);
	hammer2_spin_ex(&pmp->blockset_spin);
	if (a->term == 0 || bcmp(&a->fsid, fsid, sizeof(*fsid))) {
		bzero(a, sizeof(*a));
		a->fsid = *fsid;
	}
	a->serial = serial;
	/*
	 * Linux: F1 (section 5).  The replica's room against the holder's for
	 * the same tree, the cut this credit names; a reserve of 0 is an older
	 * replica's VERIFIED, which carries no figure.
	 */
	if (rreserved != 0) {
		a->fdelta = (int64_t)(hfree - rfree);
		a->freserved = rreserved;
		a->fterm = asker->lease_data_term;
	}
	if (ticket >= a->ticket) {	/* equal: a tree no fsync asked for */
		a->blockset = bset;
		a->meta = meta;
		a->term = asker->lease_data_term;
		a->cut = asker->lease_cut;
		a->cl = cl;
		a->ticket = ticket;
	}
	acked = pmp->lease_acked;
	for (i = 0; i < HAMMER2_MAXPEERS; ++i) {
		b = &pmp->lease_acks[i];
		for (j = n = 0; j < HAMMER2_MAXPEERS; ++j)
			if (pmp->lease_acks[j].term &&
			    pmp->lease_acks[j].ticket >= b->ticket)
				++n;
		if (b->term && n >= pmp->lease_need && b->ticket > acked)
			acked = b->ticket;
	}
	WRITE_ONCE(pmp->lease_acked, acked);
	WRITE_ONCE(pmp->lease_ack_seq, pmp->lease_ack_seq + 1);
	hammer2_spin_unex(&pmp->blockset_spin);
	wake_up_all(&pmp->lease_ack_wq);
	if (hammer2_debug & 0x0100)
		kprintf("lease: verified from %s term %u cut %016llx ticket %llu acked %llu\n",
		    peer, asker->lease_data_term,
		    (unsigned long long)asker->lease_cut,
		    (unsigned long long)ticket, (unsigned long long)acked);
	return (0);
}

/*
 * Linux: a holder asked for a later term (section 8, C4): while this
 * member holds a term whose bound has not passed on its own clock, a served
 * grant above it is refused EAGAIN, since its own lease is the old one a
 * new holder must not overlap.  Before the first anchor the bound is unset
 * and the term is held.  A candidate's grant to itself does not come here.
 * The milliseconds left, 0 when the term is not held.  Under hammer2_mntlk,
 * which every writer of pmp->lease_clock holds.
 */
static unsigned int
hammer2_lease_holding(hammer2_pfs_t *pmp, uint32_t term)
{
	struct hammer2_lease_clock *c = pmp->lease_clock;
	unsigned long now = hammer2_lease_now(), left = 0;

	if (c == NULL || term <= c->term)
		return (0);
	spin_lock(&c->lock);
	if (!c->lapsed)
		left = c->until == 0 ? c->lease :
		    time_before(now, c->until) ? c->until - now : 0;
	spin_unlock(&c->lock);
	return (left ? max(jiffies_to_msecs(left), 1U) : 0);
}

/*
 * Linux: whether this member would grant any later term now, what a
 * candidate asks beside the record before it raises a term of its own
 * (section 3, the gather): one that takes a term no majority would grant
 * can neither follow the holder it was cut from nor win.  The grant judges
 * again.  Under hammer2_mntlk.
 */
static int
hammer2_lease_willing(hammer2_pfs_t *pmp, const char *peer)
{
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);
	const char *why = "a term of its own";
	unsigned int left;

	if (hmp == NULL)
		return (ENOENT);
	if (hmp->rdonly)
		return (EROFS);
	if (hammer2_dev_in_error(hmp))
		return (EIO);
	left = hammer2_lease_holding(pmp, ~0U);
	if (left == 0)
		left = hammer2_lease_promised(pmp, ~0U,
		    hammer2_lease_nmembers(pmp, NULL), NULL, &why);
	if (left == 0)
		return (0);
	pr_info("hammer2: lease gather by %s: no term granted for %u ms more, promised by %s\n",
	    peer, left, why);
	return (EAGAIN);
}

/*
 * Linux: the term this member holds, elected, committed and inside its
 * bound, or 0, and the cut it was elected at, which its rows keep while it
 * holds.  Under hammer2_mntlk.
 */
static uint32_t
hammer2_lease_serving(hammer2_pfs_t *pmp, uint64_t *cutp)
{
	const uint32_t f = HAMMER2_LEASEF_HELD | HAMMER2_LEASEF_RELEASED;
	hammer2_volconf_t rec;

	*cutp = 0;
	if (pmp->lease_holder == 0 || pmp->rdonly || hammer2_lease_down(pmp))
		return (0);
	hammer2_lease_record(pmp, &rec);
	if (rec.lease_data_term != pmp->lease_holder ||
	    (rec.lease_flags & f) != HAMMER2_LEASEF_HELD)
		return (0);
	*cutp = rec.lease_cut;
	return (rec.lease_data_term);
}

/*
 * Linux: which of two members leads by section 3's compare: data_term,
 * then held, then cut, then the lower pfs_fsid.  Positive when a leads.
 * A released record is not held.  0 at one nonzero cut, where both hold one
 * tree and whichever is asked to mount read-write may take the term.  Two
 * that each brought files of their own to a cluster with no term yet hold
 * two trees: each leads the other, and neither is elected or copied.
 */
static int
hammer2_lease_cmp(const hammer2_volconf_t *a, const struct uuid *afsid,
    const hammer2_volconf_t *b, const struct uuid *bfsid)
{
	const uint32_t f = HAMMER2_LEASEF_HELD | HAMMER2_LEASEF_RELEASED;
	int ah = (a->lease_flags & f) == HAMMER2_LEASEF_HELD;
	int bh = (b->lease_flags & f) == HAMMER2_LEASEF_HELD;

	if (a->lease_data_term != b->lease_data_term)
		return (a->lease_data_term > b->lease_data_term ? 1 : -1);
	if (ah != bh)
		return (ah > bh ? 1 : -1);
	if (a->lease_cut != b->lease_cut)
		return (a->lease_cut > b->lease_cut ? 1 : -1);
	if (a->lease_data_term == 0 && a->lease_cut == HAMMER2_LEASE_CUT_OWN)
		return (1);
	if (a->lease_cut != 0)
		return (0);
	return (-memcmp(afsid, bfsid, sizeof(*afsid)));
}

/*
 * Linux: whether this member's record leads the asker's by section 3's
 * compare, so that a term granted to it could lose what this member holds.
 * Under hammer2_mntlk.
 */
static int
hammer2_lease_leads(hammer2_pfs_t *pmp, const hammer2_volconf_t *asker,
    const struct uuid *fsid)
{
	hammer2_volconf_t rec;
	struct uuid myfsid = pmp->iroot->meta.pfs_fsid;

	hammer2_lease_record_served(pmp, &rec);
	return (hammer2_lease_cmp(&rec, &myfsid, asker, fsid) > 0);
}

/*
 * Linux: whether the asker, by the record it sent, holds the tree this member
 * released.  The release names the latest of its members' cuts, and one that
 * copied the same tree in an earlier snapshot would be refused by that number
 * alone, so of three members only the one that copied last could be handed
 * the term.  Told so, the asker takes the released cut for its own
 * (hammer2_lease_cut_level()).  Under hammer2_mntlk.
 */
static bool
hammer2_lease_asker_level(hammer2_pfs_t *pmp, const hammer2_volconf_t *rec,
    const hammer2_volconf_t *asker, const struct uuid *fsid)
{
	const struct hammer2_lease_ack *a;
	bool level = false;
	int i;

	if ((rec->lease_flags & HAMMER2_LEASEF_RELEASED) == 0 ||
	    asker->lease_data_term != rec->lease_data_term ||
	    asker->lease_cut >= rec->lease_cut)
		return (false);
	hammer2_spin_sh(&pmp->blockset_spin);
	for (i = 0; i < HAMMER2_MAXPEERS && !level; ++i) {
		a = &pmp->lease_acks[i];
		level = a->level && a->term == rec->lease_data_term &&
		    a->cut == asker->lease_cut &&
		    bcmp(&a->fsid, fsid, sizeof(*fsid)) == 0;
	}
	hammer2_spin_unsh(&pmp->blockset_spin);
	return (level);
}

/*
 * Linux: the cut of the release, when a member that let its term go says that
 * this one, whose record was sent as *mine, holds the tree it released; else
 * 0.  The election's compare then reads the two level.
 */
static uint64_t
hammer2_lease_cut_level(const hammer2_volconf_t *mine,
    const hammer2_volconf_t *rec, const char *label)
{
	if ((rec->lease_flags & HAMMER2_LEASEF_LEVEL) == 0 ||
	    rec->lease_data_term != mine->lease_data_term ||
	    rec->lease_cut <= mine->lease_cut)
		return (0);
	pr_info("hammer2: lease cut %016llx level with %016llx: %s released the tree this member holds\n",
	    (unsigned long long)mine->lease_cut,
	    (unsigned long long)rec->lease_cut, label);
	return (rec->lease_cut);
}

/*
 * Linux: this member's rows take that cut once it granted itself the term,
 * and the held record's commit carries it.  Not before: a candidate that
 * cannot take a term would be left with a record that leads members holding
 * the same tree, which nobody may be there to tell.  Under hammer2_mntlk.
 */
static void
hammer2_lease_cut_raise(hammer2_pfs_t *pmp, uint64_t data_term, uint64_t cut)
{
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);
	hammer2_volconf_t *v;
	int i;

	if (hmp == NULL)
		return;
	hammer2_voldata_lock(hmp);
	hammer2_voldata_modify(hmp);
	for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i) {
		v = &hmp->voldata.copyinfo[i];
		if (v->copyid != 0 &&
		    bcmp(&v->pfs_clid, &pmp->pfs_clid, sizeof(v->pfs_clid)) == 0 &&
		    v->lease_data_term == data_term && v->lease_cut < cut)
			v->lease_cut = cut;
	}
	hammer2_voldata_unlock(hmp);
}

/*
 * Linux: the lease commands, under hammer2_mntlk with the PFS found and
 * admitted by hammer2_remote_pfs() (doc/LEASE_PROTOCOL_DESIGN.md, sections
 * 3 and 12).  Served only on a link that bound the cluster by its key, A1
 * (a debug build's lease_plaintext admits a plaintext link), from a peer
 * this volume's rows admit as a MASTER and whose span on this link is one:
 * the row test is the cluster's and not the link's, so the span keeps out
 * a SLAVE that holds the cluster's key.  The asker's record is the aux.
 * Rule 3 raises this member's term toward it after a term request's grant
 * is decided, never before: a candidate grants itself before it asks, so
 * its record carries the term it asks for, and a raise ahead of the grant
 * would answer every election stale.  A candidate this member's own record
 * leads is refused, by the compare it made on the records it gathered, which
 * may have moved since (section 3; section 5.4.1 of the Raft paper puts the
 * test at the voter for that reason).  A term above 32 bits is out of range,
 * never truncated (rule 2).  One question is a SLAVE's too, whether this
 * member holds the lease: it follows the holder (hammer2_lease_follower())
 * and is told what the closing frame of its snapshot tells it, and its
 * record moves nothing here.  The reply is this member's record after the
 * command, fed as one frame, and the answer rides the closing frame.
 * Returns why the request is refused, or NULL when it was answered.
 */
static const char *
hammer2_remote_lease(struct hammer2_remote_req *req, hammer2_pfs_t *pmp)
{
	hammer2_peer_t *link = req->rm->peer;
	hammer2_dev_t *wg[HAMMER2_MAXCLUSTER];	/* Linux */
	hammer2_volconf_t asker, rec;
	char peer[HAMMER2_INODE_MAXNAME];
	uint64_t term = req->req.key_beg, cut;
	struct uuid fsid;
	unsigned int left;
	int members, error = 0, slave = 0;

	if (!hammer2_link_binds_key(link, &pmp->pfs_clid)
#if defined(HAMMER2_LOCKDEBUG)
	    && !READ_ONCE(hammer2_lease_plaintext)
#endif
	    )
		return ("the link did not bind that cluster by its key");
	if (!hammer2_remote_admitted(req->hmp, &pmp->pfs_clid,
	    HAMMER2_PFSTYPE_MASTER))
		return ("no enabled MASTER row for that cluster");
	if (!hammer2_remote_span_master(link, &pmp->pfs_clid, peer,
	    sizeof(peer), &fsid)) {
		slave = req->idx == DMSG_HM2_LEASEREC_IDX &&
		    term == DMSG_HM2_LEASEREC_HOLDS &&
		    hammer2_remote_span_typed(link, &pmp->pfs_clid,
		    HAMMER2_PFSTYPE_SLAVE, peer, sizeof(peer), &fsid);
		if (!slave)
			return ("no MASTER span of that cluster on the link");
	}
	if (req->aux.aux_data == NULL || req->aux.aux_size != sizeof(asker))
		return ("no record of the asker's");
	memcpy(&asker, req->aux.aux_data, sizeof(asker));
	if (bcmp(&asker.pfs_clid, &pmp->pfs_clid, sizeof(asker.pfs_clid)))
		return ("the asker's record names another cluster");
	if (slave) {
		req->lease = hammer2_lease_answer(
		    hammer2_lease_serving(pmp, &cut) ? 0 : EALREADY);
		hammer2_lease_record(pmp, &rec);
		hammer2_remote_feed_row(req, &rec);
		return (NULL);
	}

	/*
	 * Linux: the grant and the promise write the device's voldata,
	 * which a freeze of any PFS mounted on it refuses
	 * (hammer2_pfs_wbegin()); the asker reads busy beside the record.
	 */
	if (hammer2_pfs_wbegin(pmp, wg)) {
		pr_info_ratelimited("hammer2: HM2 %s from %s answered busy: a device of the PFS is frozen\n",
		    hammer2_remote_cmd_name(req->idx), peer);
		hammer2_lease_record(pmp, &rec);
		req->lease = DMSG_HM2_LEASE_BUSY;
		hammer2_remote_feed_row(req, &rec);
		return (NULL);
	}
	/*
	 * Linux: a candidate says how many members it counts, 0 from a version
	 * that knew two.  Majorities of two different counts need not meet, so
	 * one counted otherwise here is granted nothing until the rows agree.
	 */
	members = hammer2_lease_nmembers(pmp, NULL);
	if ((req->idx == DMSG_HM2_LEASETERM_IDX ||
	    (req->idx == DMSG_HM2_LEASEREC_IDX &&
	    term == DMSG_HM2_LEASEREC_GRANT)) &&
	    (req->req.key_end ? req->req.key_end : 2) != members) {
		pr_info_ratelimited("hammer2: HM2 %s from %s refused: it counts %llu members and this device's rows %d\n",
		    hammer2_remote_cmd_name(req->idx), peer,
		    (unsigned long long)req->req.key_end, members);
		error = ENOENT;
		goto answer;
	}
	/*
	 * Linux: a candidate names its bound.  This member's promise, and its
	 * wait after a restart, which knows no holder's bound, are sized by its
	 * own, so one shorter than a holder's would vote again before that
	 * holder's bound had passed.
	 */
	if ((req->idx == DMSG_HM2_LEASETERM_IDX ||
	    (req->idx == DMSG_HM2_LEASEREC_IDX &&
	    term == DMSG_HM2_LEASEREC_GRANT)) &&
	    req->req.nmax != READ_ONCE(hammer2_remote_timeout_ms)) {
		pr_info_ratelimited("hammer2: HM2 %s from %s refused: its remote_timeout_ms is %d and this member's %d\n",
		    hammer2_remote_cmd_name(req->idx), peer, req->req.nmax,
		    hammer2_remote_timeout_ms);
		error = ENOENT;
		goto answer;
	}
	if (req->idx == DMSG_HM2_LEASEREC_IDX &&
	    term == DMSG_HM2_LEASEREC_GRANT)
		error = hammer2_lease_willing(pmp, peer);
	if (req->idx == DMSG_HM2_LEASEREC_IDX &&
	    term == DMSG_HM2_LEASEREC_HOLDS)
		error = hammer2_lease_serving(pmp, &cut) ? 0 : EALREADY;
	if (req->idx == DMSG_HM2_LEASETERM_IDX) {
		if (term > 0xFFFFFFFFULL) {
			error = ERANGE;
		} else if ((left = hammer2_lease_holding(pmp,
		    (uint32_t)term)) != 0) {
			pr_info("hammer2: lease term %llu refused: this member holds term %u for %u ms more\n",
			    (unsigned long long)term, pmp->lease_holder, left);
			error = EAGAIN;
		} else if (hammer2_lease_leads(pmp, &asker, &fsid)) {
			pr_info("hammer2: lease term %llu refused: this member leads %s\n",
			    (unsigned long long)term, peer);
			error = EALREADY;
		} else if (!hammer2_lease_regrant(pmp, &fsid, term)) {
			error = hammer2_lease_grant(pmp, (uint32_t)term);
		}
		if (error == 0)
			error = hammer2_lease_promise_granted(pmp, &fsid,
			    (uint32_t)term, req->req.nmax);
	}
	if (req->idx == DMSG_HM2_LEASETERM_IDX && error == 0) {
		WRITE_ONCE(pmp->lease_granted, hammer2_link_serial(link));
		/*
		 * Linux: among three or more members this one's source holds
		 * the term no longer, its promise having run out or been
		 * released; the asker is the next, once it says it holds.
		 * The old source may be a candidate for this very term:
		 * renewed from here it would take over the promise just
		 * made, which only its being a grant would then tell apart.
		 * A member of two whose record leads the asker's has no source
		 * (hammer2_remote_lease_source()), and asks from here on until
		 * the asker holds: that one's term has no other renewal.
		 */
		if (READ_ONCE(pmp->lease_replica)) {
			if (members > 2)
				hammer2_remote_detach_why(pmp,
				    "a later term granted");
			hammer2_lease_reregister(pmp, 1);
		}
	}
	/*
	 * Linux: among three or more members a question raises nothing, nor
	 * does a request refused for a promise or for a record that leads: the
	 * term was won by nobody, and a member raised to it no longer renews.
	 * One too far above this record still raises it.
	 */
	if (members <= 2 || (req->idx != DMSG_HM2_LEASEREC_IDX &&
	    error != EAGAIN && error != EALREADY))
		hammer2_lease_promise(pmp, asker.lease_term,
		    asker.lease_data_term);
	if (req->idx == DMSG_HM2_VERIFIED_IDX)
		error = hammer2_lease_credit(req->rm, pmp, &asker, &fsid,
		    peer, req->req.key_beg, req->req.key_end);
	if (req->idx == DMSG_HM2_HINT_IDX)
		hammer2_lease_hinted(pmp, peer);
answer:
	hammer2_pfs_wend(wg);
	hammer2_lease_record_served(pmp, &rec);
	if (req->idx == DMSG_HM2_LEASEREC_IDX &&
	    hammer2_lease_asker_level(pmp, &rec, &asker, &fsid))
		rec.lease_flags |= HAMMER2_LEASEF_LEVEL;
	req->lease = hammer2_lease_answer(error);
	if (req->idx == DMSG_HM2_LEASETERM_IDX && error)
		pr_info_ratelimited("hammer2: HM2 leaseterm %llu from %s answered %u, record %u\n",
		    (unsigned long long)term, peer, req->lease, rec.lease_term);
	hammer2_remote_feed_row(req, &rec);

	return (NULL);
}

/*
 * Linux: a lease command's answer, read to the deadline and its call ended.
 */
static int
hammer2_lease_reply(hammer2_dev_t *cdev, struct hammer2_rcall *call,
    unsigned long deadline, hammer2_volconf_t *theirs, uint32_t *answer)
{
	struct hammer2_rframe *f;
	int error, nrow = 0;

	while ((error = hammer2_rcall_next(call, deadline, &f)) == 0) {
		if (nrow++ == 0)
			memcpy(theirs, &f->bref, sizeof(*theirs));
		hammer2_rframe_free_on(cdev->rconn, f);
	}
	if (error == HAMMER2_ERROR_EOF)
		error = call->error;
	if (error == 0 && nrow != 1)
		error = HAMMER2_ERROR_EIO;	/* no record, or more than one */
	if (error == 0)
		*answer = call->lease;
	hammer2_rcall_end(call);

	return (hammer2_error_to_errno(error));
}

/*
 * Linux: one lease command over the link of connection device cdev, the
 * asker's record mine as its aux and its bound beside it
 * (doc/LEASE_PROTOCOL_DESIGN.md, sections 3 and 12).  On 0, *theirs is the receiver's record as it answered and
 * *answer its DMSG_HM2_LEASE_* code.  Otherwise an errno, *answer unset, *theirs
 * unread (a first frame may fill it): refusal, link end, bound.  Rule 3
 * on the reply is the caller's, under hammer2_mntlk, which this must not
 * be called under, since the server at the far end of a link within one
 * host takes it.  The caller holds a reference on cdev.
 */
int
hammer2_lease_ask(hammer2_dev_t *cdev, int idx, const struct uuid *clid,
    uint64_t term, uint64_t key_end, const hammer2_volconf_t *mine,
    hammer2_volconf_t *theirs, uint32_t *answer)
{
	struct hammer2_rcall *call;
	unsigned long deadline;
	int error;

	deadline = jiffies + msecs_to_jiffies(hammer2_remote_timeout_ms);
	call = hammer2_rcall_start(cdev, idx, clid, 0, term, key_end, 0,
	    hammer2_remote_timeout_ms, (const char *)mine, sizeof(*mine), 0, &error);
	if (call == NULL)
		return (hammer2_error_to_errno(error));
	return (hammer2_lease_reply(cdev, call, deadline, theirs, answer));
}

/*
 * Linux: a lease replica's VERIFIED to its holder over the link of cdev, the
 * snapshot's device, once its pass verified and its commit returned 0
 * (doc/LEASE_PROTOCOL_DESIGN.md, section 6).  The record is read after the
 * level write, so its data_term and cut are those the pass verified in.
 * Its device's free and reserved bytes ride key_beg and key_end, F1: the
 * holder's reserve reads them (section 5).
 * Called under no lock, as hammer2_lease_ask() requires; takes a reference
 * of its own on cdev.  An errno, with *answer the holder's code on 0.
 */
int
hammer2_lease_verified(hammer2_pfs_t *pmp, hammer2_dev_t *cdev,
    uint32_t *answer)
{
	hammer2_volconf_t mine, theirs;
	hammer2_dev_t *hmp;
	hammer2_off_t free = 0, reserved = 0;
	int error, i;

	i = hammer2_lease_slot(pmp);
	hmp = i < 0 ? NULL : hammer2_pfs_bdev(pmp, i);
	if (hmp) {
		free = hammer2_dev_free(hmp);	/* SMP races ok */
		reserved = hmp->free_reserved;
	}
	hammer2_lease_record(pmp, &mine);
#if defined(HAMMER2_LOCKDEBUG)
	/* Linux: the control for the holder's term and cut tests */
	if (READ_ONCE(hammer2_lease_verified_skew) == 1)
		mine.lease_data_term++;
	else if (READ_ONCE(hammer2_lease_verified_skew) == 2)
		mine.lease_cut++;
	else if (READ_ONCE(hammer2_lease_verified_skew) == 3)
		reserved = 0;	/* an older replica's: no figure (F1) */
#endif
	hammer2_remote_dev_ref(cdev);
	error = hammer2_lease_ask(cdev, DMSG_HM2_VERIFIED_IDX, &pmp->pfs_clid,
	    free, reserved, &mine, &theirs, answer);
	hammer2_remote_dev_drop(cdev);

	return (error);
}

/*
 * Linux: rule 2's question (doc/LEASE_PROTOCOL_DESIGN.md, section 7; row
 * 8), the record of the member behind slot m, asked by LEASEREC in the
 * given form, 0 or DMSG_HM2_LEASEREC_HOLDS, over that slot's connection
 * device, read under the cluster spinlock and referenced.  On 0 the answer was OK, the fields are the source's record
 * and *cdevp holds the reference, which the caller drops once it has
 * compared the device with the slot under hammer2_mntlk; on an errno
 * nothing is held: ENOTCONN for a slot with no connection device, EAGAIN
 * for an answer other than OK (busy, from a frozen device, or in the HOLDS
 * form one that holds no term).  Called under
 * no lock, as hammer2_lease_ask() requires.
 */
int
hammer2_lease_source_rec(hammer2_pfs_t *pmp, int m, uint64_t form,
    hammer2_dev_t **cdevp, uint32_t *term, uint32_t *data_term, int *held,
    uint64_t *cut)
{
	hammer2_volconf_t mine, theirs;
	hammer2_dev_t *cdev = NULL;
	uint32_t answer = 0;
	int error;

	*cdevp = NULL;
	hammer2_spin_sh(&pmp->iroot->cluster_spin);
	if (hammer2_dev_is_conn(pmp->pfs_hmps[m])) {
		cdev = pmp->pfs_hmps[m];
		hammer2_remote_dev_ref(cdev);
	}
	hammer2_spin_unsh(&pmp->iroot->cluster_spin);
	if (cdev == NULL)
		return (ENOTCONN);
	hammer2_lease_record(pmp, &mine);
	bzero(&theirs, sizeof(theirs));
	error = hammer2_lease_ask(cdev, DMSG_HM2_LEASEREC_IDX, &pmp->pfs_clid,
	    form, 0, &mine, &theirs, &answer);
	if (error == 0 && answer != DMSG_HM2_LEASE_OK)
		error = EAGAIN;
	if (error) {
		hammer2_remote_dev_drop(cdev);
		return (error);
	}
	*term = theirs.lease_term;
	*data_term = theirs.lease_data_term;
	*held = !!(theirs.lease_flags & HAMMER2_LEASEF_HELD);
	*cut = theirs.lease_cut;
	*cdevp = cdev;

	return (0);
}

/*
 * Linux: the receiving end of a holder's HINT, under hammer2_mntlk with
 * the lease commands' admission passed: one more pass of this member's own
 * slot thread, which clears the bit before it starts that pass, so a hint
 * landing during a pass runs exactly one after it
 * (doc/LEASE_PROTOCOL_DESIGN.md, section 6, W1').
 */
static void
hammer2_lease_hinted(hammer2_pfs_t *pmp, const char *peer)
{
	int i = hammer2_lease_slot(pmp);

	if (i < 0 || pmp->sync_thrs[i].td == NULL)
		return;
	if (hammer2_debug & 0x0100)
		kprintf("lease: hint from %s for clindex %d\n", peer, i);
	hammer2_thr_signal(&pmp->sync_thrs[i], HAMMER2_THREAD_HINT);
}

/*
 * Linux: a lease holder's HINT over one link, from the link's own work item:
 * a member gone silent holds its ask to the bound, and the fsync that asked
 * waits for the members that answer.  A cluster's record is its last fsync's,
 * so hints asked while one is out go as one.  A hint lost costs the replica's
 * 5 s poll, and the caller's bound where the replica's idle test calls the
 * tree unchanged, since only a hinted pass answers for it.
 */
static void
hammer2_lease_hint_work(struct work_struct *work)
{
	struct hammer2_remote *rm = container_of(work, struct hammer2_remote,
	    hintwork);
	struct hammer2_remote_hint *h;
	hammer2_volconf_t theirs;
	struct uuid clid;
	hammer2_dev_t *cdev;
	uint32_t answer;
	int error;

	cdev = hammer2_remote_cdev(rm->peer);
	if (cdev == NULL)
		return;
	for (;;) {
		spin_lock(&rm->lock);
		h = list_first_entry_or_null(&rm->hints,
		    struct hammer2_remote_hint, entry);
		if (h)
			list_del(&h->entry);
		spin_unlock(&rm->lock);
		if (h == NULL)
			break;
		clid = h->rec.pfs_clid;		/* rec is packed */
		error = hammer2_lease_ask(cdev, DMSG_HM2_HINT_IDX, &clid, 0, 0,
		    &h->rec, &theirs, &answer);
		kfree(h);
		if (error)
			pr_info_ratelimited("hammer2: lease hint not sent: error %d\n",
			    error);
	}
	hammer2_remote_dev_drop(cdev);
}

/*
 * Linux: a cluster's hint queued on a link.  One not sent yet takes the
 * newer record; for want of memory the hint is lost, which the poll covers.
 */
static void
hammer2_lease_hint_queue(struct hammer2_remote *rm,
    const hammer2_volconf_t *mine)
{
	struct hammer2_remote_hint *h, *new;

	new = kmalloc_obj(*new, GFP_NOFS);
	spin_lock(&rm->lock);
	list_for_each_entry(h, &rm->hints, entry) {
		if (!bcmp(&h->rec.pfs_clid, &mine->pfs_clid,
		    sizeof(mine->pfs_clid))) {
			h->rec = *mine;
			goto queued;
		}
	}
	if (new) {
		new->rec = *mine;
		list_add_tail(&new->entry, &rm->hints);
		new = NULL;
	}
queued:
	spin_unlock(&rm->lock);
	kfree(new);
	queue_work(system_dfl_wq, &rm->hintwork);
}

/* Linux: the hints a link left unsent, with the item disabled. */
static void
hammer2_lease_hints_drop(struct hammer2_remote *rm)
{
	struct hammer2_remote_hint *h, *next;
	LIST_HEAD(gone);

	spin_lock(&rm->lock);
	list_splice_init(&rm->hints, &gone);
	spin_unlock(&rm->lock);
	list_for_each_entry_safe(h, next, &gone, entry)
		kfree(h);
}

/*
 * Linux: the hint asked of every other member on a link of this one's
 * device.  The pass it begins takes its snapshot later, so it covers every
 * fsync ticket taken by now, and none of those is hinted again.  Under no
 * lock: a mounted PFS keeps its local device, and its links' entries live
 * with that.
 */
void
hammer2_lease_hint(hammer2_pfs_t *pmp)
{
	uint64_t ticket = atomic64_read(&pmp->fsync_ticket);
	struct hammer2_remote *rm;
	hammer2_volconf_t mine;
	hammer2_dev_t *hmp;
	int i;

#if defined(HAMMER2_LOCKDEBUG)
	if (READ_ONCE(hammer2_lease_hint_off))
		return;
#endif
	i = hammer2_lease_slot(pmp);
	hmp = i < 0 ? NULL : hammer2_pfs_bdev(pmp, i);
	if (hmp == NULL)
		return;
	hammer2_lease_record(pmp, &mine);
	for (i = 0; i < HAMMER2_MAXPEERS; ++i) {
		rm = hmp->peers[i].remote;
		if (rm == NULL || !hammer2_remote_span_master(&hmp->peers[i],
		    &pmp->pfs_clid, NULL, 0, NULL))
			continue;
		hammer2_lease_hint_queue(rm, &mine);
		/* a store lost to another costs one hint more */
		WRITE_ONCE(pmp->lease_hinted, ticket);
	}
}

/*
 * Linux: F1 (doc/LEASE_PROTOCOL_DESIGN.md, section 5).  A lease holder's
 * reserve, the least free and largest reserve over its own elements as
 * hammer2_vfs_enospace() reads them, also reads its replicas' room: a
 * member's free space is the holder's less that member's shortfall against it
 * at its last credited cut, and its reserve its own.  So a write no majority
 * can store is refused here, and bytes the holder flushes after that cut are
 * charged without a new VERIFIED.  A member counts while its link could carry
 * a request (hammer2_rconn_dead(), the call's own test), which is
 * reachability, and one with no figure in this term counts as having the
 * holder's room; the figure taken is the lease_need-th roomiest of them.
 * With fewer of them, the holder's own space alone, since a silent replica
 * is not a full disk.  SMP races ok, as the caller's.
 */
void
hammer2_lease_enospace(hammer2_pfs_t *pmp, hammer2_off_t *nominal,
    hammer2_off_t *reserved)
{
	uint32_t term = READ_ONCE(pmp->lease_holder);
	struct hammer2_lease_room {
		struct uuid	fsid;
		hammer2_off_t	nominal;
		hammer2_off_t	reserved;
		int64_t		room;
	} r[HAMMER2_MAXPEERS], t;
	struct hammer2_lease_ack *a;
	struct hammer2_remote *rm;
	hammer2_dev_t *hmp;
	int i, j, live, n = 0, need = READ_ONCE(pmp->lease_need);

	if (term == 0)
		return;
	i = hammer2_lease_slot(pmp);
	hmp = i < 0 ? NULL : hammer2_pfs_bdev(pmp, i);
	if (hmp == NULL)
		return;
	for (i = 0; i < HAMMER2_MAXPEERS; ++i) {
		rm = hmp->peers[i].remote;
		if (rm == NULL)
			continue;
		/* the connection lives while rm->cdev names it, under rm->lock */
		spin_lock(&rm->lock);
		live = rm->state == HAMMER2_REMOTE_OPEN && rm->cdev &&
		    !hammer2_rconn_dead(rm->cdev->rconn);
		spin_unlock(&rm->lock);
		if (!live || !hammer2_remote_span_master(&hmp->peers[i],
		    &pmp->pfs_clid, NULL, 0, &t.fsid))
			continue;
		for (j = 0; j < n; ++j)
			if (!bcmp(&r[j].fsid, &t.fsid, sizeof(t.fsid)))
				break;
		if (j < n)
			continue;	/* the member's second link */
		t.nominal = *nominal;
		t.reserved = *reserved;
		hammer2_spin_sh(&pmp->blockset_spin);
		for (j = 0; j < HAMMER2_MAXPEERS; ++j) {
			a = &pmp->lease_acks[j];
			if (a->fterm != term || a->freserved == 0 ||
			    bcmp(&a->fsid, &t.fsid, sizeof(t.fsid)))
				continue;
			if (a->fdelta > 0)
				t.nominal = *nominal > (hammer2_off_t)a->fdelta ?
				    *nominal - a->fdelta : 0;
			t.reserved = max(*reserved, a->freserved);
		}
		hammer2_spin_unsh(&pmp->blockset_spin);
		t.room = (int64_t)(t.nominal - t.reserved);
		for (j = n++; j > 0 && r[j - 1].room < t.room; --j)
			r[j] = r[j - 1];
		r[j] = t;
	}
	if (need < 1 || n < need)
		return;
	*nominal = r[need - 1].nominal;
	*reserved = r[need - 1].reserved;
}

/* Linux: whether a credit is of the root as it is; see below for the locks. */
static bool
hammer2_lease_ack_same(hammer2_pfs_t *pmp, const struct hammer2_lease_ack *a)
{
	return (a->term != 0 &&
	    bcmp(&pmp->pfs_iroot_blocksets[a->cl], &a->blockset,
	    sizeof(a->blockset)) == 0 &&
	    !hammer2_sync_root_meta_differs(&pmp->iroot->meta, &a->meta));
}

/*
 * Linux: the credit count, stored to *seen, and whether lease_need members'
 * credits are of the holder's own root: the root each one's snapshot copied,
 * its blockset, which names every inode below it, and its own fields, which
 * nothing above it names, compared as the replica's idle test compares
 * them.  All are read under one shared hold of blockset_spin, inside which
 * hammer2_lease_credit() stores a credit, so each entry is one credit's.
 * The fields are read under the root's lock, taken first; a change to them
 * after the commit reads as a difference and waits for a round.  A term
 * other than 0 takes that term's credits alone: a replica that verified this
 * tree for an earlier term may have had its media replaced since.  *dterm
 * and *cut, where asked, are the latest level among those members, what a
 * release may claim to equal.  Each member copies a snapshot of its own, so
 * two that hold one tree hold it at two cuts.  Called with the task running and no lock
 * taken after hammer2_mntlk held, never from a wait condition: both locks
 * can sleep.
 */
static bool
hammer2_lease_acked_root(hammer2_pfs_t *pmp, uint32_t term, uint32_t *seen,
    uint32_t *dterm, uint64_t *cut)
{
	struct hammer2_lease_ack *a;
	uint32_t t = 0;
	uint64_t c = 0;
	int i, n = 0;

	hammer2_inode_lock(pmp->iroot, HAMMER2_RESOLVE_SHARED);
	hammer2_spin_sh(&pmp->blockset_spin);
	*seen = READ_ONCE(pmp->lease_ack_seq);
	for (i = 0; i < HAMMER2_MAXPEERS; ++i) {
		a = &pmp->lease_acks[i];
		if ((term && a->term != term) ||
		    !hammer2_lease_ack_same(pmp, a))
			continue;
		++n;
		if (a->term > t || (a->term == t && a->cut > c)) {
			t = a->term;
			c = a->cut;
		}
	}
	hammer2_spin_unsh(&pmp->blockset_spin);
	hammer2_inode_unlock(pmp->iroot);
	if (dterm)
		*dterm = t;
	if (cut)
		*cut = c;
	return (n > 0 && n >= READ_ONCE(pmp->lease_need));
}

/*
 * Linux: a lease holder's fsync, its own commit done with the given
 * ticket, waits until the VERIFIED of enough members to make a majority with
 * the holder covers the ticket (doc/LEASE_PROTOCOL_DESIGN.md, sections 6
 * and 9).  Not a holder, 0 at once.  A tree equal to the root of as many
 * members' last credited snapshots is held by them already, so a commit that
 * changed nothing is credited with no round; the replica's idle test sends
 * no VERIFIED.  That compare
 * is read again after every credit, not only at entry: a credit for a
 * lower ticket of the same tree satisfies it while the ticket's own number
 * still trails, and read once the wait ran to its bound and answered
 * ETIMEDOUT for a tree the replica held.  The wait sleeps on the credit
 * count moving and compares with the task running, since the compare
 * takes blockset_spin.  Called under no lock and outside the freeze's
 * count.  The term lost while waiting is -EIO, recorded in the PFS's
 * error sequence; the bound, hammer2_lease_ack_ms, is -ETIMEDOUT,
 * unrecorded, since the write is on this member's media and a later
 * VERIFIED still covers it.
 */
int
hammer2_lease_ack_wait(hammer2_pfs_t *pmp, uint64_t ticket)
{
	uint32_t term = READ_ONCE(pmp->lease_holder);
	unsigned long deadline, now;
	uint32_t seen;
	long left;
	bool idle;
	int idle_ok = 1;

	if (term == 0 || READ_ONCE(pmp->lease_acked) >= ticket ||
	    READ_ONCE(pmp->lease_need) == 0)	/* a cluster of one */
		return (0);
#if defined(HAMMER2_LOCKDEBUG)
	if (READ_ONCE(hammer2_lease_ack_off))
		return (0);
	if (READ_ONCE(hammer2_lease_ack_idle_off))
		idle_ok = 0;
#endif
	idle = hammer2_lease_acked_root(pmp, term, &seen, NULL, NULL);
	if (READ_ONCE(pmp->lease_acked) >= ticket)	/* a credit landed since */
		return (0);
	if (idle_ok && idle) {
		if (hammer2_debug & 0x0100)
			kprintf("lease: fsync ticket %llu idle\n",
			    (unsigned long long)ticket);
		return (0);
	}
	deadline = jiffies + msecs_to_jiffies(READ_ONCE(hammer2_lease_ack_ms));
	if (READ_ONCE(pmp->lease_hinted) < ticket)
		hammer2_lease_hint(pmp);
	for (;;) {
		now = jiffies;	/* read once: a second read can pass deadline */
		left = wait_event_killable_timeout(pmp->lease_ack_wq,
		    READ_ONCE(pmp->lease_acked) >= ticket ||
		    READ_ONCE(pmp->lease_ack_seq) != seen ||
		    READ_ONCE(pmp->lease_holder) != term ||
		    READ_ONCE(pmp->lease_down),
		    time_after(deadline, now) ? deadline - now : 1);
		idle = hammer2_lease_acked_root(pmp, term, &seen, NULL, NULL);
		if (READ_ONCE(pmp->lease_acked) >= ticket) {
			if (hammer2_debug & 0x0100)
				kprintf("lease: fsync ticket %llu acked\n",
				    (unsigned long long)ticket);
			return (0);
		}
		/* a replica holds no commit of it, and the term is lost */
		if (hammer2_lease_down(pmp))
			return (-EIO);
		if (READ_ONCE(pmp->lease_holder) != term) {
			errseq_set(&pmp->fsync_err, -EIO);
			pr_info_ratelimited("hammer2: lease fsync ticket %llu: term %u ended before a replica held it\n",
			    (unsigned long long)ticket, term);
			return (-EIO);
		}
		if (idle_ok && idle) {
			if (hammer2_debug & 0x0100)
				kprintf("lease: fsync ticket %llu idle\n",
				    (unsigned long long)ticket);
			return (0);
		}
		if (left < 0)
			return (-EINTR);
		/* a wake at or past the deadline ends the wait, never re-arms it */
		if (left == 0 || !time_after(deadline, jiffies))
			break;
	}
	pr_info_ratelimited("hammer2: lease fsync ticket %llu not acknowledged in %d ms, acked %llu\n",
	    (unsigned long long)ticket, READ_ONCE(hammer2_lease_ack_ms),
	    (unsigned long long)READ_ONCE(pmp->lease_acked));
	return (-ETIMEDOUT);
}

/*
 * Linux: the planned handover (doc/LEASE_PROTOCOL_DESIGN.md, section 3).  A
 * holder's remount read-only lets its term go: where its element is the tree
 * of enough members' credited VERIFIED to make a majority with it, its rows
 * say so, the latest term and cut those credits named and the released flag
 * beside held, and a replica at that cut may be elected.  Where it is not,
 * the rows stay held, since only this element has the rest.  A release that
 * does not commit is true all the same: the media then say held, which refuses
 * more.  The sync here comes before the compare, so the root compared is the
 * one the media name, and no write can follow it: the VFS admits none and
 * pmp->rdonly is set.  Under hammer2_mntlk, before the holder's quorum of one
 * is given up, which the commits need; the serve takes the same lock, so no
 * member reads the record of a term still held.
 */
void
hammer2_lease_release(hammer2_pfs_t *pmp)
{
	const struct uuid *clid = &pmp->pfs_clid;
	uint32_t term = pmp->lease_holder, dterm;
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);
	hammer2_volconf_t *v;
	uint64_t cut;
	uint32_t seen;
	int i, error;

	if (term == 0 || hmp == NULL)
		return;
	error = hammer2_lease_commit(pmp);
	if (error || hammer2_lease_down(pmp) ||
	    !hammer2_lease_acked_root(pmp, 0, &seen, &dterm, &cut)) {
		pr_info("hammer2: lease term %u ended held, error %d: this member alone may be elected next\n",
		    term, error);
		return;
	}
	hammer2_voldata_lock(hmp);
	hammer2_voldata_modify(hmp);
	for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i) {
		v = &hmp->voldata.copyinfo[i];
		if (v->copyid == 0 ||
		    bcmp(&v->pfs_clid, clid, sizeof(*clid)) != 0)
			continue;
		v->lease_data_term = dterm;
		v->lease_flags |= HAMMER2_LEASEF_HELD | HAMMER2_LEASEF_RELEASED;
		v->lease_cut = cut;
	}
	hammer2_voldata_unlock(hmp);
	/* the members that hold this tree, at whatever cut: see the gather */
	hammer2_inode_lock(pmp->iroot, HAMMER2_RESOLVE_SHARED);
	hammer2_spin_ex(&pmp->blockset_spin);
	for (i = 0; i < HAMMER2_MAXPEERS; ++i)
		pmp->lease_acks[i].level = pmp->lease_acks[i].term == dterm &&
		    hammer2_lease_ack_same(pmp, &pmp->lease_acks[i]);
	hammer2_spin_unex(&pmp->blockset_spin);
	hammer2_inode_unlock(pmp->iroot);
	error = hammer2_lease_commit(pmp);
	pr_info("hammer2: lease term %u released at data_term %u cut %016llx, error %d\n",
	    term, dterm, (unsigned long long)cut, error);
}

/*
 * Linux: the MASTER rows of the cluster on this device, the members besides
 * this one: the enabled ones, and in a cluster this member has granted a term
 * in the disabled ones too.  Disabling a row stops the service of its member
 * and takes nobody out of the majority, or a member with its one row disabled
 * would mount read-write with no term.  The volume data lock is held.
 *
 * DEFER(a member replaced while its cluster serves): the rows count members
 * and name none, so which members make the majority is the operator's order
 * of steps (doc/LEASE_PROTOCOL_DESIGN.md, "Leaving and replacing, as
 * built").  The member set carried in the term, and a change of it granted
 * by a majority of both sets, are the upgrade.
 */
int
hammer2_lease_members_locked(hammer2_dev_t *hmp, const struct uuid *clid)
{
	hammer2_volconf_t *v;
	int i, n = 0;

	for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i) {
		v = &hmp->voldata.copyinfo[i];
		if (v->copyid &&
		    ((v->flags & DMSG_VOLF_ENABLED) || v->lease_term) &&
		    v->remote_pfs_type == HAMMER2_PFSTYPE_MASTER &&
		    bcmp(&v->pfs_clid, clid, sizeof(*clid)) == 0)
			++n;
	}
	return (n);
}

/*
 * Linux: whether this member has left the cluster: its rows name the term it
 * granted and no other master.  A peer is served nothing of it from then on
 * (hammer2_remote_pfs()), its vote with the rest, and it is a cluster of one,
 * whose next read-write mount elects it alone (doc/LEASE_PROTOCOL_DESIGN.md,
 * section 17).  The volume data lock is held.
 */
int
hammer2_lease_left_locked(hammer2_dev_t *hmp, const struct uuid *clid)
{
	hammer2_volconf_t rec;

	return (hammer2_lease_members_locked(hmp, clid) == 0 &&
	    hammer2_lease_read_locked(hmp, clid, &rec) > 0 && rec.lease_term);
}

/*
 * Linux: the PFS of the cluster on this host, one at most since
 * hammer2_pfsalloc() keys the list by cluster id.  With ticket 0 only a
 * mounted one; else the one whose election holds that ticket, mounted or
 * not, since an unmounted PFS stays listed while its device is mounted
 * and keeps the flag.  A PFS allocated since has the flag clear.  Under
 * hammer2_mntlk.
 */
static hammer2_pfs_t *
hammer2_lease_elect_pfs(const struct uuid *clid, unsigned int ticket)
{
	hammer2_pfs_t *pmp;

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (bcmp(&pmp->pfs_clid, clid, sizeof(*clid)) != 0)
			continue;
		if (ticket ? pmp->lease_electing == ticket :
		    pmp->mp && pmp->iroot)
			return (pmp);
	}
	return (NULL);
}

/*
 * Linux: the election's PFS found again by its ticket after the lock is
 * retaken; one that is listed and no longer mounted has its flag cleared.
 * Returns with hammer2_mntlk held when the PFS is still mounted, else
 * released.
 */
static hammer2_pfs_t *
hammer2_lease_elect_again(const struct uuid *clid, unsigned int ticket)
{
	hammer2_pfs_t *pmp;

	hammer2_lk_ex(&hammer2_mntlk);
	pmp = hammer2_lease_elect_pfs(clid, ticket);
	if (pmp && pmp->mp && pmp->iroot)
		return (pmp);
	if (pmp) {
		pmp->lease_electing = 0;
		pmp->lease_p3 = 0;	/* or every later pass ends for it */
	}
	hammer2_lk_unlock(&hammer2_mntlk);
	return (NULL);
}

/*
 * Linux: P3's answer (hammer2_sync_pass_p3()).  The thread holds no lock an
 * unmount waits on, so it posts without hammer2_mntlk: the verdict, then
 * the ticket it answers, then the count an election waits on, whose read is
 * the acquire the election pairs with.
 */
static DECLARE_WAIT_QUEUE_HEAD(hammer2_lease_p3_wq);
static atomic_t hammer2_lease_p3_seq = ATOMIC_INIT(0);

void
hammer2_lease_p3_answer(hammer2_pfs_t *pmp, unsigned int ticket, int verdict)
{
	WRITE_ONCE(pmp->lease_p3_verdict, verdict);
	/* pairs with the election's acquire: the verdict is read after it */
	smp_store_release(&pmp->lease_p3_done, ticket);
	/* the ticket is stored before the count the election sleeps on */
	smp_mb__before_atomic();
	atomic_inc(&hammer2_lease_p3_seq);
	wake_up_all(&hammer2_lease_p3_wq);
}

/*
 * Linux: P3 and the raise before it, in a mount's election that won its
 * term (doc/LEASE_PROTOCOL_DESIGN.md, section 11; row 8), under
 * hammer2_mntlk and before the held rows.  A member with a target on its
 * element's device holds a later snapshot's chains the target lacks, or
 * may: the element's own slot thread rolls it back to the target, which is
 * the state at the recorded cut (hammer2_sync_pass_p3()).  The transaction
 * id is first raised past the element root's newest, since those chains
 * carry tids above the cut until the rollback removes them (rule 1).  The
 * election waits for the answer with the lock released, the term won,
 * lease_electing held and the mount read-only, and finds the PFS again by
 * its ticket each time it wakes; the holder it set before its gather keeps
 * every other pass off the element.  The wait is bounded by lease_p3_ms.
 * Verified, the target is deleted under the lock retaken, which waits for a
 * bulkfree scan or a mount and is not refused by them.  Returns 0, else an
 * errno with *whyp set: EBUSY for the bound, a refused, unverified or
 * targetless rollback or a stopped thread, the delete's errno, or ENOENT
 * with *pmpp NULL and the lock released when the PFS was unmounted.
 */
static int
hammer2_lease_rollback(hammer2_pfs_t **pmpp, const struct uuid *clid,
    unsigned int ticket, const char **whyp)
{
	hammer2_pfs_t *pmp = *pmpp, *tgt;
	hammer2_tid_t old, root;
	char tname[HAMMER2_INODE_MAXNAME];
	unsigned long deadline, now;
	int error, idx, n, seq;

	idx = hammer2_lease_slot(pmp);
	if (idx < 0)
		return (0);
	n = snprintf(tname, sizeof(tname), "%s.h2sync-tgt",
	    pmp->pfs_names[idx]);
	if (n <= 0 || n >= (int)sizeof(tname))
		return (0);
	tgt = hammer2_pfs_find_byname(pmp->pfs_hmps[idx], tname, NULL);
	if (tgt == NULL)
		return (0);
	if (hammer2_sync_tgt_same(pmp, idx, tgt)) {
		/* taken at the last verdict for a pass that has not begun */
		error = 0;
		goto delete;
	}
	old = hammer2_pfs_raise_tid_cut(pmp, idx, 0, &root);
	pr_info("hammer2: lease rollback clindex %d asked: transaction id %016llx to %016llx past the root's %016llx\n",
	    idx, (unsigned long long)old,
	    (unsigned long long)READ_ONCE(pmp->modify_tid),
	    (unsigned long long)root);
	if (pmp->sync_thrs[idx].td == NULL) {
		*whyp = "no thread to roll the element back";
		return (EBUSY);
	}
	pmp->lease_p3_idx = idx;
	WRITE_ONCE(pmp->lease_p3, ticket);
	hammer2_thr_signal(&pmp->sync_thrs[idx], HAMMER2_THREAD_HINT);
	deadline = jiffies +
	    msecs_to_jiffies(max(READ_ONCE(hammer2_lease_p3_ms), 1));
	for (;;) {
		/*
		 * The count is read before the ticket, so an answer posted
		 * after this test moves the count the wait below reads and
		 * is not slept through.
		 */
		seq = atomic_read_acquire(&hammer2_lease_p3_seq);
		/* pairs with the answer's release: its verdict is current */
		if (smp_load_acquire(&pmp->lease_p3_done) == ticket) {
			error = READ_ONCE(pmp->lease_p3_verdict);
			break;
		}
		now = jiffies;
		if (!time_before(now, deadline)) {
			error = ETIMEDOUT;
			break;
		}
		hammer2_lk_unlock(&hammer2_mntlk);
		wait_event_timeout(hammer2_lease_p3_wq,
		    atomic_read(&hammer2_lease_p3_seq) != seq, deadline - now);
		pmp = hammer2_lease_elect_again(clid, ticket);
		*pmpp = pmp;
		if (pmp == NULL) {
			*whyp = "the PFS went away";
			return (ENOENT);
		}
	}
	pmp->lease_p3 = 0;
delete:
	if (error == 0) {
		error = hammer2_pfs_delete_byname(pmp->pfs_hmps[idx], tname,
		    HAMMER2_PFSDEL_LOCKED);
		if (error == ENOENT)
			error = 0;
		if (error)
			*whyp = "the rolled back element's target was not deleted";
	} else {
		*whyp = error == ETIMEDOUT ?
		    "the rollback did not answer in lease_p3_ms" :
		    "the rollback did not verify";
		error = (error == EIO) ? EIO : EBUSY;
	}
	return (error);
}

/*
 * Linux: one link's part of an election: the asker's reference on its
 * connection, the element its MASTER span names, and what it last answered.
 * A member reached by two links is asked on both and counted once.
 */
struct hammer2_lease_vote {
	hammer2_dev_t		*cdev;
	struct hammer2_rcall	*call;
	struct uuid		fsid;
	int			serial;		/* the link's key */
	char			label[HAMMER2_INODE_MAXNAME];
	hammer2_volconf_t	rec;
	uint32_t		answer;
	int			got;		/* answered the last round */
};

/*
 * Linux: how many other members answered the last round, with ok set only
 * those that answered OK, each element once; and in *errorp what too few of
 * them means (section 9): EAGAIN when a promise refused, EROFS when a member
 * refused for another reason, ENOTCONN when none did, a frozen member's busy
 * being no answer.
 */
static int
hammer2_lease_count(const struct hammer2_lease_vote *v, int nv, int ok,
    int *errorp)
{
	int i, j, n = 0;

	*errorp = ENOTCONN;
	for (i = 0; i < nv; ++i) {
		if (v[i].got == 0)
			continue;
		if (v[i].answer == DMSG_HM2_LEASE_PROMISED)
			*errorp = EAGAIN;
		else if (v[i].answer != DMSG_HM2_LEASE_OK &&
		    v[i].answer != DMSG_HM2_LEASE_BUSY && *errorp != EAGAIN)
			*errorp = EROFS;
		if (ok && v[i].answer != DMSG_HM2_LEASE_OK)
			continue;
		for (j = 0; j < i; ++j)
			if (v[j].got &&
			    (!ok || v[j].answer == DMSG_HM2_LEASE_OK) &&
			    !bcmp(&v[j].fsid, &v[i].fsid, sizeof(v[i].fsid)))
				break;
		n += (j == i);
	}
	return (n);
}

/*
 * Linux: one round: the command sent on every link that answered the round
 * before, then the answers, in whatever order they come, under one deadline.
 * A member that says nothing costs the round its bound only where it is
 * needed: once a majority has answered OK the rest have as long again as that
 * took, and HAMMER2_LEASE_GRACE_MS at the least.  What is decided then is
 * what the bound's end would have left.  l_ms is the bound the candidate would
 * hold the term by.  Under no lock, as hammer2_lease_ask().
 */
#define HAMMER2_LEASE_GRACE_MS	250

static void
hammer2_lease_round(struct hammer2_lease_vote *v, int nv, int idx,
    const struct uuid *clid, uint64_t key, int members, int l_ms,
    const hammer2_volconf_t *mine, unsigned long wait)
{
	unsigned long begun = jiffies, deadline = begun + wait, grace = 0;
	int i, error, pending;

	for (i = 0; i < nv; ++i) {
		v[i].call = v[i].got == 0 ? NULL :
		    hammer2_rcall_start(v[i].cdev, idx, clid, 0, key,
		    members, 0, l_ms,
		    (const char *)mine, sizeof(*mine), 0, &error);
		v[i].got = 0;
	}
	for (;;) {
		for (i = pending = 0; i < nv; ++i) {
			if (v[i].call == NULL)
				continue;
			if (time_before(jiffies, deadline) &&
			    !READ_ONCE(v[i].call->done) &&
			    !READ_ONCE(v[i].cdev->rconn->dead)) {
				++pending;
				continue;
			}
			v[i].got = hammer2_lease_reply(v[i].cdev, v[i].call,
			    deadline, &v[i].rec, &v[i].answer) == 0;
			v[i].call = NULL;
		}
		if (pending == 0)
			break;
		if (grace == 0 &&
		    (1 + hammer2_lease_count(v, nv, 1, &error)) * 2 > members) {
			grace = max(jiffies - begun,
			    msecs_to_jiffies(HAMMER2_LEASE_GRACE_MS));
			if (time_before(jiffies + grace, deadline))
				deadline = jiffies + grace;
		}
		schedule_timeout_uninterruptible(1);
	}
}

/*
 * Linux: an election for the mounted PFS of the cluster, section 3 of
 * doc/LEASE_PROTOCOL_DESIGN.md.  The members are this one and the cluster's
 * enabled MASTER rows on its first local device; the others are reached by
 * the MASTER spans of the cluster on that device's links.  Gather every
 * record, and beside it whether its member would grant a term now
 * (LEASEREC), and raise toward each (rule 3).  With fewer than a majority's
 * records (rule 1), with one that leads by the compare, or with fewer than a
 * majority willing, ask for nothing, no term having moved.  Else take one
 * past the highest term, grant it here (rule 2 bounds it), ask the members
 * that answered (LEASETERM, rule 3 on the replies), and with a majority's
 * grants write (data_term T, held) and commit it by the grant's route.  The
 * links are asked with hammer2_mntlk released and the PFS found again by the
 * election's ticket after each round, ENOENT once it is unmounted; one
 * election per PFS at a time, EBUSY otherwise.  Returns 0 when this
 * member was elected; EROFS when another member leads or members that
 * answered refused the term; EAGAIN when a promise refused it, here or at
 * a member asked; ENOTCONN when no majority answered; else an errno
 * (doc/LEASE_PROTOCOL_DESIGN.md, section 9).
 *
 * The lease runs from the moment of asking, so the request's round is bounded
 * by L over the members asked, and one whose rollback used up half of L asks
 * the same term again, which a member that granted it grants again
 * (hammer2_lease_regrant()).
 *
 * With HAMMER2_LEASE_ELECT_MOUNT a read-write mount or remount asks
 * (section 4, M3).  Elected, the PFS becomes its holder in the same hold
 * of hammer2_mntlk as the committed grant: every remote slot detached,
 * since the holder's frontend reaches its own element alone, and
 * pmp->rdonly cleared.  pmp->lease_holder, which hammer2_cluster_check()
 * reads as a quorum of one, is set from this member's own grant on, so
 * its commits read its own device, and cleared on any refusal.  A registration takes the same
 * lock and refuses a PFS mounted read-write, so one either precedes the
 * grant and is detached by it or meets the read-write mount.
 */
static int
hammer2_lease_elect_once(const struct uuid *clid, int flags)
{
	struct hammer2_lease_vote *v;
	hammer2_volconf_t mine;
	static unsigned int hammer2_lease_tickets;
	hammer2_pfs_t *pmp;
	hammer2_dev_t *hmp;
	struct uuid myfsid;
	const char *why = "elected";
	uint32_t top;
	uint64_t want = 0, level = 0, cut, data_term;
	unsigned long asked = 0, lease;
	unsigned int ticket;
	int error, serror, members, nv = 0, nrec = 1, votes = 0;
	int i, nlocal, again = 0, l_ms;

	v = kcalloc(HAMMER2_MAXPEERS, sizeof(*v), GFP_KERNEL);
	if (v == NULL)
		return (ENOMEM);
	hammer2_lk_ex(&hammer2_mntlk);
	pmp = hammer2_lease_elect_pfs(clid, 0);
	hmp = pmp ? hammer2_pfs_first_bdev(pmp) : NULL;
	if (hmp == NULL || pmp->iroot == NULL || pmp->lease_electing) {
		error = hmp && pmp->iroot ? EBUSY : ENOENT;
		hammer2_lk_unlock(&hammer2_mntlk);
		kfree(v);
		return (error);
	}
	do {
		ticket = ++hammer2_lease_tickets;
	} while (ticket == 0);
	pmp->lease_electing = ticket;
	myfsid = pmp->iroot->meta.pfs_fsid;
	hammer2_voldata_lock(hmp);
	members = 1 + hammer2_lease_members_locked(hmp, clid);
	hammer2_voldata_unlock(hmp);
	hammer2_lease_record(pmp, &mine);
	/*
	 * A member holding two local masters, joined before the rows that
	 * made it a member, is never elected: its holder would compare its
	 * own elements, and its record is read from the first alone (section
	 * 4, route 2).  A connection slot has no block device and is not
	 * counted, so a replica's holder element never refuses its failover.
	 */
	for (i = nlocal = 0; i < pmp->iroot->cluster.nchains; ++i)
		if (hammer2_pfs_bdev(pmp, i) &&
		    pmp->pfs_types[i] == HAMMER2_PFSTYPE_MASTER)
			++nlocal;
	if (nlocal > 1) {
		error = EBUSY;
		why = "more than one local master";
		goto out;
	}
	if ((flags & HAMMER2_LEASE_ELECT_MOUNT) && members < 2 &&
	    mine.lease_term == 0) {
		/* the last row went after the mount found one: retry it */
		error = EROFS;
		why = "no other member";
		goto out;
	}
	for (i = 0; members > 1 && i < HAMMER2_MAXPEERS; ++i) {
		if (!hammer2_remote_span_master(&hmp->peers[i], clid,
		    v[nv].label, sizeof(v[nv].label), &v[nv].fsid) ||
		    !bcmp(&v[nv].fsid, &myfsid, sizeof(myfsid)))
			continue;
		v[nv].cdev = hammer2_remote_cdev(&hmp->peers[i]);
		v[nv].got = 1;		/* asked in the first round */
		v[nv].serial = hammer2_link_serial(&hmp->peers[i]);
		nv += (v[nv].cdev != NULL);
	}
	hammer2_lk_unlock(&hammer2_mntlk);

	/* the gather, without the lock */
	l_ms = READ_ONCE(hammer2_remote_timeout_ms);
	lease = msecs_to_jiffies(l_ms);
	hammer2_lease_round(v, nv, DMSG_HM2_LEASEREC_IDX, clid,
	    DMSG_HM2_LEASEREC_GRANT, members, l_ms, &mine, lease);
#if defined(HAMMER2_LOCKDEBUG)
	HAMMER2_DEBUG_HOLD(hammer2_lease_elect_hold_ms, "lease elect");
#endif
	top = mine.lease_term;
	for (i = 0; i < nv; ++i)
		if (v[i].got)
			top = max(top, v[i].rec.lease_term);
	HAMMER2_LEASE_FAIL_AT("prepare", top + 1);

	pmp = hammer2_lease_elect_again(clid, ticket);
	if (pmp == NULL) {
		error = ENOENT;
		why = "the PFS went away";
		goto unlocked;
	}
	nrec = 1 + hammer2_lease_count(v, nv, 0, &serror);
	for (i = 0; i < nv; ++i) {
		if (v[i].got == 0)
			continue;
		hammer2_lease_promise(pmp, v[i].rec.lease_term,
		    v[i].rec.lease_data_term);
		if (v[i].rec.lease_flags & HAMMER2_LEASEF_RELEASED)
			hammer2_lease_promise_end(pmp, &v[i].fsid,
			    v[i].rec.lease_term);
		level = max(level, hammer2_lease_cut_level(&mine, &v[i].rec,
		    v[i].label));
	}
	cut = mine.lease_cut;
	data_term = mine.lease_data_term;
	hammer2_lease_record(pmp, &mine);
	if (mine.lease_cut != cut || mine.lease_data_term != data_term)
		level = 0;	/* a pass recorded a level since the question */
	if (level)
		mine.lease_cut = level;
	if (nrec * 2 <= members) {
		error = ENOTCONN;
		why = "fewer than a majority's records";
		goto out;
	}
	for (i = 0; i < nv; ++i) {
		if (v[i].got && hammer2_lease_cmp(&v[i].rec, &v[i].fsid,
		    &mine, &myfsid) > 0) {
			error = EROFS;
			why = "another member leads";
			goto out;
		}
	}
	if ((1 + hammer2_lease_count(v, nv, 1, &serror)) * 2 <= members) {
		error = serror;
		why = error == EAGAIN ? "a member's promise holds" :
		    "no majority would grant a term";
		goto out;
	}
	want = (uint64_t)max(mine.lease_term, top) + 1;
	error = want > 0xFFFFFFFFULL ? ERANGE : 0;
	if (error == 0 && (flags & HAMMER2_LEASE_ELECT_MOUNT)) {
		/*
		 * A mount's commits count this member's masters as one from
		 * its own grant on: the PFS sync each runs is a collect, and a
		 * master counted and absent (a slot detached at an earlier
		 * unmount, pfs_nmasters kept) would turn its own device's
		 * commit into ENOTCONN.  The PFS is read-only throughout, and
		 * out undoes it on any refusal.
		 */
		error = hammer2_lease_holder_set(pmp, (uint32_t)want, members,
		    lease);
	}
	if (error == 0) {
		hammer2_lease_renew_stop(pmp);
		error = hammer2_lease_grant(pmp, (uint32_t)want);
	}
	if (error) {
		why = "this member's own grant was refused";
		goto out;
	}
	votes = 1;
	if (level)
		hammer2_lease_cut_raise(pmp, data_term, level);
	hammer2_lease_record(pmp, &mine);
	hammer2_lk_unlock(&hammer2_mntlk);
	HAMMER2_LEASE_FAIL_AT("persist", want);

ask:
	/* the request, without the lock; a grant is a renewal from here */
	asked = hammer2_lease_now() | 1;
	hammer2_lease_round(v, nv, DMSG_HM2_LEASETERM_IDX, clid, want, members,
	    l_ms, &mine, lease / max(nrec - 1, 1));
	votes = 1 + hammer2_lease_count(v, nv, 1, &serror);
	if (votes * 2 > members)	/* a majority at the term, nothing held */
		HAMMER2_LEASE_FAIL_AT("grant", want);

	pmp = hammer2_lease_elect_again(clid, ticket);
	if (pmp == NULL) {
		error = ENOENT;
		why = "the PFS went away";
		goto unlocked;
	}
	for (i = 0; i < nv; ++i)
		if (v[i].got)
			hammer2_lease_promise(pmp, v[i].rec.lease_term,
			    v[i].rec.lease_data_term);
	hmp = hammer2_pfs_first_bdev(pmp);
	if (hmp == NULL) {
		error = ENOENT;
		why = "the PFS has no local device";
	} else if (votes * 2 <= members) {
		error = serror;
		why = error == EAGAIN ? "a member's promise holds" :
		    "no majority granted the term";
	} else if ((flags & HAMMER2_LEASE_ELECT_MOUNT) && !again) {
		/* a refusal gives the term back as a failed commit's does */
		error = hammer2_lease_rollback(&pmp, clid, ticket, &why);
		if (pmp == NULL)
			goto unlocked;
		hmp = hammer2_pfs_first_bdev(pmp);	/* the lock was let go */
		if (error == 0 && hmp == NULL) {
			error = ENOENT;
			why = "the PFS has no local device";
		}
		if (error == 0 &&
		    time_after(hammer2_lease_now(), asked + lease / 2)) {
			again = 1;
			hammer2_lease_record(pmp, &mine);
			hammer2_lk_unlock(&hammer2_mntlk);
			pr_info("hammer2: lease term %u asked again: its rollback took %u ms\n",
			    (uint32_t)want,
			    jiffies_to_msecs(hammer2_lease_now() - asked));
			goto ask;
		}
	}
	if (error == 0 && max(hammer2_lease_nmembers(pmp, NULL), 1) != members) {
		/* a row came or went while the lock was let go */
		error = EROFS;
		why = "the rows changed during the election";
	}
	if (error == 0) {
		hammer2_voldata_lock(hmp);
		hammer2_lease_set_held_locked(hmp, clid, (uint32_t)want);
		hammer2_voldata_unlock(hmp);
		error = hammer2_lease_commit(pmp);
		if (error)
			why = "the held record was not committed";
		else if (flags & HAMMER2_LEASE_ELECT_MOUNT) {
			hammer2_tid_t old, root;

			/*
			 * Linux: rule 1 (section 7), before the first write in
			 * the term: past the recorded cut and the element
			 * root's newest, as the rollback left it.
			 */
			hammer2_lease_record(pmp, &mine);	/* a pass's level since */
			i = hammer2_lease_slot(pmp);
			if (i >= 0) {
				old = hammer2_pfs_raise_tid_cut(pmp, i,
				    mine.lease_cut, &root);
				pr_info("hammer2: lease term %u raise: transaction id %016llx to %016llx, cut %016llx, root %016llx\n",
				    (uint32_t)want, (unsigned long long)old,
				    (unsigned long long)READ_ONCE(pmp->modify_tid),
				    (unsigned long long)mine.lease_cut,
				    (unsigned long long)root);
			}
			for (i = 0; i < nv; ++i)
				if (v[i].got &&
				    v[i].answer == DMSG_HM2_LEASE_OK)
					hammer2_lease_granted(pmp, &v[i].fsid,
					    v[i].serial, asked);
			/*
			 * Linux: a holder reads its own element (R1 ends), and
			 * a mount's slots leave once it does and not before
			 * the commit, during which a read would have found no
			 * element to answer it; a refused remount keeps its
			 * link to the holder.
			 */
			WRITE_ONCE(pmp->lease_replica, 0);
			WRITE_ONCE(pmp->own_ok, 0);
			hammer2_remote_detach_why(pmp, "lease holder");
			pmp->rdonly = 0;
		}
	}
out:
	if (error && (flags & HAMMER2_LEASE_ELECT_MOUNT))
		hammer2_lease_holder_set(pmp, 0, 0, 0);
	hammer2_lease_record(pmp, &mine);
	pmp->lease_electing = 0;
	hammer2_lk_unlock(&hammer2_mntlk);
unlocked:
	pr_info("hammer2: lease elect %pUl: %s, error %d, term %llu, members %d, records %d, votes %d, peer %s, record term %u data_term %u held %u\n",
	    clid, why, error, (unsigned long long)want, members, nrec, votes,
	    nv && v[0].label[0] ? v[0].label : "none", mine.lease_term,
	    mine.lease_data_term, mine.lease_flags & HAMMER2_LEASEF_HELD);
	for (i = 0; i < nv; ++i)
		hammer2_remote_dev_drop(v[i].cdev);
	kfree(v);

	return (error);
}

/*
 * Linux: an election a promise refused (section 8, W) waits, with no lock
 * held, for W scaled once more by the rate bound, since the promise was
 * anchored on another clock no later than the refusal, and asks once more;
 * a second refusal is the caller's.  It asks meanwhile as well, since most of
 * a promise may be over by the time a writer's loss is seen, and a question
 * moves no term (hammer2_lease_willing()).  W is this member's from its own L,
 * the voter's being the same until the parameter differs between members
 * (section 8's open item).  A signal ends the wait with EINTR.
 */
#define HAMMER2_LEASE_ASK_MS	500U

int
hammer2_lease_elect(const struct uuid *clid, int flags)
{
	unsigned long end;
	unsigned int ms;
	int error;

	error = hammer2_lease_elect_once(clid, flags);
	if (error != EAGAIN)
		return (error);
	ms = jiffies_to_msecs(hammer2_lease_wait(jiffies_to_msecs(
	    hammer2_lease_wait(READ_ONCE(hammer2_remote_timeout_ms)))));
	pr_info("hammer2: lease elect %pUl: a promise holds, waiting %u ms\n",
	    clid, ms);
	end = jiffies + msecs_to_jiffies(ms);
	do {
		if (msleep_interruptible(min(ms, HAMMER2_LEASE_ASK_MS)))
			return (EINTR);
		error = hammer2_lease_elect_once(clid, flags);
	} while (error == EAGAIN && time_before(jiffies, end));

	return (error);
}

#if defined(HAMMER2_LOCKDEBUG)
/*
 * Linux: the lease_ask parameter's body, the trigger until the election
 * exists: one command for the mounted PFS of that label over the link of
 * its first local device, sent with hammer2_mntlk released, and the reply
 * printed.  Rule 3 on the reply is the election's, increment 3 of
 * 3.2.4, and is not applied here.  Debug build only.
 */
int
hammer2_lease_ask_label(const char *label, int term_cmd, uint64_t term)
{
	hammer2_volconf_t mine, theirs;
	hammer2_pfs_t *pmp;
	hammer2_dev_t *hmp, *cdev = NULL;
	struct uuid clid;
	uint32_t answer = 0;
	int i, error = ENOENT;

	bzero(&theirs, sizeof(theirs));
	hammer2_lk_ex(&hammer2_mntlk);
	pmp = hammer2_pfs_bylabel(label);
	hmp = pmp ? hammer2_pfs_first_bdev(pmp) : NULL;
	if (hmp) {
		clid = pmp->pfs_clid;
		hammer2_lease_record(pmp, &mine);
		for (i = HAMMER2_MAXPEERS; cdev == NULL && i > 0; --i)
			cdev = hammer2_remote_cdev(&hmp->peers[i - 1]);
		error = cdev ? 0 : ENOTCONN;
	}
	hammer2_lk_unlock(&hammer2_mntlk);
	if (cdev) {
		error = hammer2_lease_ask(cdev, term_cmd ? DMSG_HM2_LEASETERM_IDX :
		    DMSG_HM2_LEASEREC_IDX, &clid, term, 0, &mine, &theirs, &answer);
		hammer2_remote_dev_drop(cdev);
	}
	pr_info("hammer2: lease ask %s %s %llu error %d answer %u term %u data_term %u held %u cut %016llx\n",
	    label, term_cmd ? "term" : "rec", (unsigned long long)term, error,
	    answer, theirs.lease_term, theirs.lease_data_term,
	    theirs.lease_flags & HAMMER2_LEASEF_HELD,
	    (unsigned long long)theirs.lease_cut);

	return (error);
}
#endif

/*
 * The peer PFS's root, by one ipcluster request for inode 1, checked
 * against the span that named it.  Holds only the connection; the proxy is
 * left referenced and unlocked in c->chain, with what the registration
 * reads from its data copied out, since locking it again would refetch.
 */
static int
hammer2_remote_root(hammer2_dev_t *cdev, struct hammer2_rcand *c)
{
	const hammer2_inode_data_t *ripdata;
	struct hammer2_rcall *call;
	struct hammer2_rframe *f;
	hammer2_chain_t *chain = NULL;
	unsigned long deadline;
	size_t len;
	int error;

	deadline = jiffies + msecs_to_jiffies(hammer2_remote_timeout_ms);
	call = hammer2_rcall_start(cdev, 0, &c->peer_id, 1, 0, 0, 0, 0, NULL,
	    0, 0, &error);
	if (call == NULL)
		return (error);
	while ((error = hammer2_rcall_next(call, deadline, &f)) == 0) {
		if (chain == NULL && f->bref.type == HAMMER2_BREF_TYPE_INODE)
			chain = hammer2_remote_proxy(cdev, NULL, f, &c->peer_id,
			    1, 1, 0, 0, false);	/* a PFS root's level, hammer2_pfsalloc() */
		hammer2_rframe_free_on(cdev->rconn, f);
	}
	if (error == HAMMER2_ERROR_EOF)
		error = call->error;
	hammer2_rcall_end(call);
	if (chain == NULL)
		return (error ? error : HAMMER2_ERROR_ENOENT);

	error = HAMMER2_ERROR_EINVAL;
	if (chain->error == 0 && chain->data) {
		ripdata = &chain->data->ipdata;
		if (ripdata->meta.pfs_type == c->pfs_type &&
		    bcmp(&ripdata->meta.pfs_fsid, &c->pfs_id,
		    sizeof(c->pfs_id)) == 0 &&
		    bcmp(&ripdata->meta.pfs_clid, &c->peer_id,
		    sizeof(c->peer_id)) == 0) {
			len = min_t(size_t, ripdata->meta.name_len,
			    HAMMER2_INODE_MAXNAME);
			memcpy(c->name, ripdata->filename, len);
			c->name[len] = 0;
			c->blockset = ripdata->u.blockset;
			error = 0;
		}
	} else if (chain->error) {
		error = chain->error;
	}
	hammer2_chain_unlock(chain);
	if (error) {
		hammer2_chain_drop(chain);
		return (error);
	}
	c->chain = chain;

	return (0);
}

static void
hammer2_remote_span_mark(hammer2_peer_t *peer, struct hammer2_rcand *c,
    int slotted)
{
	struct hammer2_span *span;

	hammer2_spin_ex(&peer->span_spin);
	TAILQ_FOREACH(span, &peer->spanq, entry) {
		if (span->state == c->state &&
		    bcmp(&span->peer_id, &c->peer_id, sizeof(c->peer_id)) == 0) {
			span->tried = 1;
			span->slotted = slotted;
			break;
		}
	}
	hammer2_spin_unex(&peer->span_spin);
}

/*
 * Whether a span of this link is registered for the cluster id.
 */
static int
hammer2_remote_slotted(hammer2_peer_t *peer, const struct uuid *clid)
{
	struct hammer2_span *span;
	int found = 0;

	hammer2_spin_ex(&peer->span_spin);
	TAILQ_FOREACH(span, &peer->spanq, entry) {
		if (span->slotted &&
		    bcmp(&span->peer_id, clid, sizeof(*clid)) == 0) {
			found = 1;
			break;
		}
	}
	hammer2_spin_unex(&peer->span_spin);

	return (found);
}

/*
 * Whether the PFS has an element on a block device of this host.
 */
static int
hammer2_remote_local_elm(hammer2_pfs_t *pmp)
{
	int j;

	for (j = 0; j < HAMMER2_MAXCLUSTER; ++j)
		if (pmp->pfs_hmps[j] && !hammer2_dev_is_conn(pmp->pfs_hmps[j]))
			return (1);
	return (0);
}

/*
 * The slot, by the steps hammer2_pfsalloc() takes for a later local mount
 * (chain->pmp, the reference, array[j], pfs_types[j], pfs_names[j],
 * pfs_hmps[j], pfs_iroot_blocksets[j], pfs_nmasters), less two: the
 * device has no mount to count, and no sync thread is created, which
 * would walk the peer's real media offsets through the connection device.
 * The PFS need not be mounted: a SLAVE alone has no quorum to mount by, so
 * its mount follows the element, as DragonFly's mount loop waits for a
 * master to appear.  A PFS mounted read-write is not registered, and a
 * read-write mount or remount is refused while a slot exists, all three
 * under hammer2_mntlk, which the caller holds.  The span is the one
 * queued, still unregistered.
 */
static int
hammer2_remote_register(hammer2_peer_t *peer, hammer2_dev_t *cdev,
    struct hammer2_rcand *c)
{
	hammer2_peer_t *lpeer;
	hammer2_pfs_t *pmp;
	hammer2_inode_t *iroot;
	struct hammer2_span *span;
	char *name;
	int found = 0, dead, count, i, j;

	hammer2_spin_ex(&peer->span_spin);
	TAILQ_FOREACH(span, &peer->spanq, entry) {
		if (span->state == c->state && !span->tried &&
		    bcmp(&span->peer_id, &c->peer_id, sizeof(c->peer_id)) == 0) {
			span->tried = 1;
			found = 1;
			break;
		}
	}
	hammer2_spin_unex(&peer->span_spin);
	if (!found)
		return (ENOENT);

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (pmp->iroot && hammer2_remote_local_elm(pmp) &&
		    bcmp(&pmp->pfs_clid, &c->peer_id, sizeof(c->peer_id)) == 0)
			break;
	}
	if (pmp == NULL) {
		kprintf("HAMMER2: remote %s monitored: no local element of its cluster\n",
		    c->name);
		return (ENOENT);
	}
	if (pmp->mp && !pmp->rdonly) {
		kprintf("HAMMER2: remote %s monitored: its PFS is mounted read-write\n",
		    c->name);
		return (EROFS);
	}
	if (hammer2_vol_opts(hammer2_pfs_first_bdev(pmp)) &
	    HAMMER2_VOL_OPT_SMALLBLOCKS) {
		kprintf("HAMMER2: remote %s monitored: the local volume has small blocks\n",
		    c->name);
		return (EOPNOTSUPP);
	}
	/*
	 * Linux: the source of a replica among three or more members is the
	 * one holder, by its own answer (hammer2_remote_lease_source()), and
	 * a second element would be read as another master of its quorum.
	 */
	if (c->lease) {
		if (hammer2_remote_has_slot(pmp))
			return (EEXIST);
		if (c->lease == 2)
			hammer2_lease_promise(pmp, c->rec.lease_term,
			    c->rec.lease_data_term);
		else if (!hammer2_lease_follow(pmp, c->rec.lease_data_term,
		    c->was, c->grants, c->promised))
			return (EAGAIN);	/* asked again at the poll */
	}
	mutex_lock(&cdev->rconn->mtx);
	dead = cdev->rconn->dead;
	mutex_unlock(&cdev->rconn->mtx);
	if (dead)
		return (ENOTCONN);
	for (j = 0; j < HAMMER2_MAXCLUSTER; ++j)
		if (pmp->pfs_hmps[j] == cdev)
			return (EEXIST);
	/*
	 * Linux: a slot of another link whose span has gone waits for that
	 * link's work item, which a busy hammer2_mntlk puts off.  The member it
	 * stood for may be this one, over a newer link, and the two counted
	 * together would leave pfs_nmasters one high, which only leaving the
	 * cluster lowers (hammer2_lease_replica_rows()).
	 */
	for (j = 0; j < HAMMER2_MAXCLUSTER; ++j) {
		if (pmp->pfs_hmps[j] == NULL ||
		    !hammer2_dev_is_conn(pmp->pfs_hmps[j]))
			continue;
		lpeer = READ_ONCE(pmp->pfs_hmps[j]->rconn->lpeer);
		if (lpeer == NULL ||
		    !hammer2_remote_slotted(lpeer, &pmp->pfs_clid))
			hammer2_remote_detach(pmp, j, "span deleted");
	}

	iroot = pmp->iroot;
	name = hstrdup(c->name);
	hammer2_mtx_ex(&iroot->lock);
	j = iroot->cluster.nchains;
	if (j == HAMMER2_MAXCLUSTER) {
		hammer2_mtx_unlock(&iroot->lock);
		hstrfree(name);
		kprintf("HAMMER2: remote %s monitored: cluster full\n", c->name);
		return (ENOSPC);
	}
	c->chain->pmp = pmp;
	hammer2_spin_ex(&iroot->cluster_spin);
	iroot->cluster.array[j].chain = c->chain;	/* the candidate's reference */
	iroot->cluster.array[j].flags = 0;
	iroot->cluster.array[j].error = 0;
	pmp->pfs_types[j] = c->pfs_type;
	pmp->pfs_names[j] = name;
	WRITE_ONCE(pmp->remote_ever, true);
	pmp->pfs_hmps[j] = cdev;
	pmp->pfs_attach[j] = atomic_fetchadd_64(&hammer2_attach_seq, 1) + 1;
	iroot->cluster.nchains = j + 1;
	hammer2_spin_unex(&iroot->cluster_spin);
	hammer2_inum_unclear(pmp);	/* its numbers are not from here */
	c->chain = NULL;
	hammer2_spin_ex(&pmp->blockset_spin);
	pmp->pfs_iroot_blocksets[j] = c->blockset;
	hammer2_spin_unex(&pmp->blockset_spin);
	for (count = 0, i = 0; i < iroot->cluster.nchains; ++i)
		if (pmp->pfs_types[i] == HAMMER2_PFSTYPE_MASTER)
			++count;
	if (pmp->pfs_nmasters < count)
		pmp->pfs_nmasters = count;
	hammer2_mtx_unlock(&iroot->lock);

	hammer2_remote_span_mark(peer, c, 1);
	kprintf("HAMMER2: remote element %s registered at clindex %d, pfs_nmasters %d\n",
	    c->name, j, pmp->pfs_nmasters);

	/*
	 * Linux: a holder's hint that came ahead of its slot was spent on a
	 * pass with no source, and is asked for again rather than left to the
	 * thread's poll.
	 */
	i = hammer2_lease_slot(pmp);
	if (i >= 0 && pmp->sync_thrs[i].td != NULL &&
	    READ_ONCE(pmp->sync_thrs[i].hinted))
		hammer2_thr_signal(&pmp->sync_thrs[i], HAMMER2_THREAD_HINT);

	return (0);
}

/*
 * Under hammer2_mntlk: the steps hammer2_pfsfree_scan() takes for one slot
 * of a departing device, and nothing else of it.  It never frees the PFS:
 * a slot registers only on a PFS with a local element, and the departure
 * of the last one's device, or its delete, detaches every remote slot
 * (hammer2_pfsfree_scan(), hammer2_pfs_delete_byname()).  pfs_nmasters is kept, so a detached master is counted
 * absent and a read under the lost quorum says so.
 */
static void
hammer2_remote_detach(hammer2_pfs_t *pmp, int j, const char *why)
{
	hammer2_inode_t *iroot = pmp->iroot;
	hammer2_chain_t *rchain;
	char *name;
	int i;

	hammer2_mtx_ex(&iroot->lock);
	hammer2_spin_ex(&iroot->cluster_spin);
	rchain = iroot->cluster.array[j].chain;
	iroot->cluster.array[j].chain = NULL;
	if (rchain && iroot->cluster.focus == rchain)
		iroot->cluster.focus = NULL;
	pmp->pfs_types[j] = HAMMER2_PFSTYPE_NONE;
	++pmp->remote_detaches;		/* see hammer2_sync_narrow_cn() */
	WRITE_ONCE(pmp->own_ok, 0);	/* the next source may have less */
	name = pmp->pfs_names[j];
	pmp->pfs_names[j] = NULL;
	pmp->pfs_hmps[j] = NULL;
	for (i = iroot->cluster.nchains; i > 0 && pmp->pfs_hmps[i - 1] == NULL;
	    --i)
		;
	iroot->cluster.nchains = i;
	hammer2_spin_unex(&iroot->cluster_spin);
	hammer2_inum_unclear(pmp);	/* what it brought stays */
	hammer2_inode_uncache(iroot);
	hammer2_mtx_unlock(&iroot->lock);
	WARN_ONCE(i == 0 && pmp->mp, "hammer2: a detach emptied a mounted cluster\n");

	kprintf("HAMMER2: remote element %s at clindex %d detached: %s\n",
	    name ? name : "?", j, why);
	if (name)
		hstrfree(name);
	if (rchain)
		hammer2_chain_drop(rchain);
}

/* Under hammer2_mntlk: every remote slot of the PFS, for that reason. */
void
hammer2_remote_detach_why(hammer2_pfs_t *pmp, const char *why)
{
	int j;

	if (pmp->iroot == NULL)
		return;
	for (j = 0; j < HAMMER2_MAXCLUSTER; ++j)
		if (hammer2_dev_is_conn(pmp->pfs_hmps[j]))
			hammer2_remote_detach(pmp, j, why);
}

void
hammer2_remote_detach_pmp(hammer2_pfs_t *pmp)
{
	hammer2_remote_detach_why(pmp, "unmount");
}

/*
 * Linux: under hammer2_mntlk, whether a PFS is a lease member: its element
 * on its first local device is a MASTER, and its cluster has an enabled
 * MASTER row there, the election's own count of the other members
 * (section 4, M3).  A SLAVE beside a remote master is stage 2's shape,
 * which the lease leaves as it is: its read-write mount is refused.
 * A member's device is returned in *hmpp when hmpp is not NULL.
 */
int
hammer2_lease_slot(hammer2_pfs_t *pmp)
{
	return (hammer2_lease_local(pmp, HAMMER2_PFSTYPE_MASTER));
}

/* Linux: the slot of the PFS's first local element, if it has that type. */
static int
hammer2_lease_local(hammer2_pfs_t *pmp, uint8_t type)
{
	hammer2_dev_t *hmp;
	int i;

	if (pmp->iroot == NULL)
		return (-1);
	for (i = 0; i < pmp->iroot->cluster.nchains; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);
		if (hmp && hmp->bdev_file)
			break;
	}
	if (i == pmp->iroot->cluster.nchains ||
	    pmp->pfs_types[i] != type)
		return (-1);
	return (i);
}

/*
 * Linux: whether the PFS is a SLAVE beside a lease cluster: its element
 * here is a SLAVE and its device's rows name two or more masters, which are
 * members of one lease by their own rows.  It is no member.  Its one source
 * is the term's holder by the same rule as a replica's among three or more
 * members (section 5): of its masters only the one that says it holds the
 * term is registered, and a pass copies only from a snapshot taken by the
 * holder of a term no older than its rows'.  It records its level, and
 * votes, renews and acknowledges nothing.  Beside one master it is stage 2's
 * shape, and nothing here reaches it.
 */
int
hammer2_lease_follower(hammer2_pfs_t *pmp)
{
	hammer2_dev_t *hmp;
	int i, n;

	i = hammer2_lease_local(pmp, HAMMER2_PFSTYPE_SLAVE);
	if (i < 0)
		return (0);
	hmp = pmp->pfs_hmps[i];
	hammer2_voldata_lock(hmp);
	n = hammer2_lease_members_locked(hmp, &pmp->pfs_clid);
	hammer2_voldata_unlock(hmp);
	return (n > 1);
}

int
hammer2_lease_member(hammer2_pfs_t *pmp, hammer2_dev_t **hmpp)
{
	return (hammer2_lease_nmembers(pmp, hmpp) > 0);
}

/*
 * Linux: how many members the cluster has, this one and those its device's
 * rows name (hammer2_lease_members_locked()), 1 when it has left the others
 * (hammer2_lease_left_locked()) and 0 when this one is no member; as above.
 */
int
hammer2_lease_nmembers(hammer2_pfs_t *pmp, hammer2_dev_t **hmpp)
{
	hammer2_dev_t *hmp;
	int i, n;

	i = hammer2_lease_slot(pmp);
	if (i < 0)
		return (0);
	hmp = pmp->pfs_hmps[i];
	hammer2_voldata_lock(hmp);
	n = hammer2_lease_members_locked(hmp, &pmp->pfs_clid);
	if (n || hammer2_lease_left_locked(hmp, &pmp->pfs_clid))
		++n;
	hammer2_voldata_unlock(hmp);
	if (n && hmpp)
		*hmpp = hmp;
	return (n);
}

/*
 * Linux: under hammer2_mntlk, whether the rows make a PFS mounted read-only
 * a replica, which reads the holder's element.  A member that has left reads
 * its own: no source stays registered, none can again, its masters count as
 * one, and what it read from the holder is read again.
 */
int
hammer2_lease_replica_rows(hammer2_pfs_t *pmp)
{
	int n = hammer2_lease_nmembers(pmp, NULL);

	if (n == 1) {
		hammer2_remote_detach_why(pmp, "its rows name no other master");
		pmp->pfs_nmasters = 1;
		if (READ_ONCE(pmp->lease_replica))
			atomic_inc_return_release(&pmp->cache_gen);
	}
	return (n > 1);
}

/* Linux: a name takes the flags its superblock has by now. */
void
hammer2_dentry_peer(struct dentry *dentry)
{
	unsigned int flags = READ_ONCE(dentry->d_sb->s_d_flags) &
	    (DCACHE_OP_REVALIDATE | DCACHE_OP_WEAK_REVALIDATE);

	if ((READ_ONCE(dentry->d_flags) & flags) == flags)
		return;
	spin_lock(&dentry->d_lock);
	dentry->d_flags |= flags;
	spin_unlock(&dentry->d_lock);
}

/*
 * Linux: under hammer2_mntlk, a PFS whose device has a row for its cluster,
 * another host then being able to change the tree, has its cached names read
 * again (hammer2_d_revalidate()).  Every dentry has the operations from the
 * mount and only their flags are turned on here, the superblock's for those to
 * come: a pointer set on a mounted superblock can reach a dentry after its
 * flags have.  Of the ones a row added to a mounted PFS finds, those nothing
 * uses go, a name known missing among them, and each in use is flagged.  A
 * lookup under way flags its own when it ends.  A name being created then, or
 * one found missing and not yet let go, stays unflagged until its dentry goes:
 * a cluster's rows are added before its mounts.  Any other PFS is left with
 * the flags off, since overlayfs takes a filesystem that has them for a remote
 * one and gives up features on it; once on they stay to the unmount.
 */
void
hammer2_pfs_peer_dentries(hammer2_pfs_t *pmp, struct super_block *sb)
{
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);
	hammer2_volconf_t *v;
	struct inode *inode, *old = NULL;
	struct dentry *dentry;
	int i, found = 0;

	if (hmp == NULL || (sb->s_d_flags & DCACHE_OP_REVALIDATE))
		return;
	hammer2_voldata_lock(hmp);
	for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i) {
		v = &hmp->voldata.copyinfo[i];
		if (v->copyid && bcmp(&v->pfs_clid, &pmp->pfs_clid,
		    sizeof(v->pfs_clid)) == 0)
			found = 1;
	}
	hammer2_voldata_unlock(hmp);
	if (!found)
		return;
	WRITE_ONCE(sb->s_d_flags, sb->s_d_flags | DCACHE_OP_REVALIDATE |
	    DCACHE_OP_WEAK_REVALIDATE);
	if (sb->s_root == NULL)
		return;
	shrink_dcache_sb(sb);

	spin_lock(&sb->s_inode_list_lock);
	list_for_each_entry(inode, &sb->s_inodes, i_sb_list) {
		if ((inode_state_read_once(inode) & I_NEW) || !igrab(inode))
			continue;
		spin_unlock(&sb->s_inode_list_lock);
		iput(old);	/* the reference that kept our place */
		old = inode;
		spin_lock(&inode->i_lock);
		for_each_alias(dentry, inode) {
			hammer2_dentry_peer(dentry);
		}
		spin_unlock(&inode->i_lock);
		cond_resched();
		spin_lock(&sb->s_inode_list_lock);
	}
	spin_unlock(&sb->s_inode_list_lock);
	iput(old);
}

/*
 * Linux: under hammer2_mntlk, after a row is added or deleted, each PFS
 * mounted read-only is a replica again by its rows: a mount may come before
 * the row that makes it a member, and a row may leave it a member no
 * longer (section 4, R1).  The row's ioctl refused a read-only device, and
 * an open device does not return to read-only, so the device of a member
 * found here is already read-write, and each mounted member's own slot
 * gets its thread.
 */
void
hammer2_lease_replica_update(void)
{
	hammer2_pfs_t *pmp;

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (pmp->mp == NULL) {
			/* one that has left mounts by its own element alone */
			hammer2_lease_replica_rows(pmp);
			continue;
		}
		hammer2_pfs_peer_dentries(pmp, pmp->mp);
		if (pmp->rdonly)
			WRITE_ONCE(pmp->lease_replica,
			    hammer2_lease_replica_rows(pmp));
		hammer2_lease_need_raise(pmp);
		hammer2_lease_thr_start(pmp);
	}
}

/*
 * Linux: a replica reads its own element while that is what its source had.
 * The verdict of a pass that the two are equal sets own_ok, just before what is
 * in memory from earlier is read again (cache_gen), so a block read from this
 * host's disk is no older than one in its page cache.  The next pass clears it
 * before it changes anything and waits for the reads under way, which look at
 * blocks and names with no lock: none may stay in one for as long as a program
 * likes, so a listing that copies to a program as it reads goes to the source.
 * With the source gone or silent every read fails as it did (section 9 of
 * doc/LEASE_PROTOCOL_DESIGN.md) and is not answered from here for ever.
 */
bool
hammer2_own_enter(hammer2_pfs_t *pmp)
{
	hammer2_dev_t *hmp;
	bool live = false;
	int i;

	if (READ_ONCE(pmp->own_ok) == 0)
		return (false);
	atomic_inc(&pmp->own_users);
	smp_mb__after_atomic();		/* with hammer2_own_end()'s */
	hammer2_spin_sh(&pmp->iroot->cluster_spin);	/* keeps the slots */
	for (i = 0; i < pmp->iroot->cluster.nchains; ++i) {
		hmp = pmp->pfs_hmps[i];
		if (hmp && hammer2_dev_is_conn(hmp))
			live = !hammer2_rconn_dead(hmp->rconn);
	}
	hammer2_spin_unsh(&pmp->iroot->cluster_spin);
	if (live && READ_ONCE(pmp->own_ok)) {
		__atomic_fetch_add(&hammer2_own_reads, 1, __ATOMIC_RELAXED);
		HAMMER2_DEBUG_HOLD(hammer2_own_hold_ms, "own read");
		return (true);
	}
	hammer2_own_exit(pmp);
	return (false);
}

void
hammer2_own_exit(hammer2_pfs_t *pmp)
{
	if (atomic_dec_and_test(&pmp->own_users) && !READ_ONCE(pmp->own_ok))
		wake_up_var(&pmp->own_users);
}

void
hammer2_own_end(hammer2_pfs_t *pmp)
{
	WRITE_ONCE(pmp->own_ok, 0);
	smp_mb();			/* with hammer2_own_enter()'s */
	wait_var_event(&pmp->own_users, atomic_read(&pmp->own_users) == 0);
}

/*
 * Linux: under hammer2_mntlk, whether an enabled MASTER row to be added on
 * hmp would make a member of a PFS mounted there read-write with no term,
 * which would go on writing beside the holder the others elect.  On a holder
 * it is one row more.
 */
int
hammer2_lease_joins_writer(hammer2_dev_t *hmp, const hammer2_volconf_t *copy)
{
	const struct uuid clid = copy->pfs_clid;	/* copy is packed */
	hammer2_pfs_t *pmp;
	int i;

	if (copy->remote_pfs_type != HAMMER2_PFSTYPE_MASTER ||
	    (copy->flags & DMSG_VOLF_ENABLED) == 0)
		return (0);
	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (pmp->mp == NULL || pmp->rdonly || pmp->lease_holder ||
		    bcmp(&pmp->pfs_clid, &clid, sizeof(clid)) != 0)
			continue;
		i = hammer2_lease_slot(pmp);
		if (i >= 0 && pmp->pfs_hmps[i] == hmp) {
			hprintf("a MASTER row for a cluster written here with no lease refused: remount it read-only first\n");
			return (1);
		}
	}
	return (0);
}

/*
 * Linux: under hammer2_mntlk, a mounted lease member's own slot, the one
 * the member test reads, gets its synchronization thread once its device
 * is read-write (section 5, T2).  hammer2_pfsalloc()'s loop skips a MASTER
 * while pfs_nmasters is one, which a member's root and its one local
 * MASTER say, and registration, which raises the count, runs on a
 * connection's work item and starts nothing.  The mount calls this after
 * its upgrade of the device and a row's add or delete after its
 * recompute, so a member made by a mount after its rows or by a row after
 * its mount has the thread either way.  The unmount's freeze and the
 * device's teardown stop it as any other (hammer2_pfsfree_scan()).
 */
void
hammer2_lease_thr_start(hammer2_pfs_t *pmp)
{
	int i;

	i = hammer2_lease_slot(pmp);
	if (i < 0 || pmp->sync_thrs[i].td || pmp->pfs_hmps[i]->rdonly ||
	    !hammer2_lease_member(pmp, NULL))
		return;
	hammer2_thr_create(&pmp->sync_thrs[i], pmp, NULL, "h2nod", i, -1,
			   hammer2_primary_sync_thread);
}

/*
 * Linux: under hammer2_mntlk, a lease member made a replica by a mount or
 * a remount to read-only asks its links for its cluster's spans again.
 * Registration runs when a span arrives or a link comes up
 * (hammer2_remote_span(), hammer2_remote_connected()) and takes only a
 * span not yet tried, and a span tried while this PFS was the holder, or
 * registered and then detached when it took a term, is never tried again;
 * so the lease note's route for a demoted holder, unmount and mount again
 * read-only (doc/LEASE_PROTOCOL_DESIGN.md, section 7), left it with no
 * source while ROOT's link stayed up.  Every span of the PFS's cluster on
 * a link of one of its devices that holds no slot of it is marked
 * untried and unregistered, and that link's work item queued.  A span
 * refused again is marked tried again, so each costs one more attempt.
 * A member may be refused (hammer2_remote_lease_source()), so a replica
 * with no source asks again at each poll of its thread, quietly.
 */
void
hammer2_lease_reregister(hammer2_pfs_t *pmp, int quiet)
{
	struct hammer2_remote *rm;
	struct hammer2_span *span;
	hammer2_peer_t *peer;
	hammer2_dev_t *hmp, *cdev;
	int i, j, k, n, open;

	for (k = 0; k < HAMMER2_MAXCLUSTER * HAMMER2_MAXPEERS; ++k) {
		i = k / HAMMER2_MAXPEERS;
		hmp = pmp->pfs_hmps[i];
		if (hmp == NULL || hammer2_dev_is_conn(hmp))
			continue;
		peer = &hmp->peers[k % HAMMER2_MAXPEERS];
		rm = peer->remote;
		if (rm == NULL)
			continue;
		spin_lock(&rm->lock);
		open = rm->state == HAMMER2_REMOTE_OPEN;
		cdev = rm->cdev;
		spin_unlock(&rm->lock);
		if (!open)
			continue;	/* the link's connect queues the work */
		for (j = 0; cdev && j < HAMMER2_MAXCLUSTER; ++j)
			if (pmp->pfs_hmps[j] == cdev)
				break;
		if (cdev && j < HAMMER2_MAXCLUSTER)
			continue;	/* registered on this link */
		n = 0;
		hammer2_spin_ex(&peer->span_spin);
		TAILQ_FOREACH(span, &peer->spanq, entry) {
			if (span->tried && bcmp(&span->peer_id, &pmp->pfs_clid,
			    sizeof(pmp->pfs_clid)) == 0) {
				span->tried = 0;
				span->slotted = 0;
				++n;
			}
		}
		hammer2_spin_unex(&peer->span_spin);
		if (n == 0)
			continue;
		if (!quiet || (hammer2_debug & 0x0100))
			kprintf("HAMMER2: lease replica asks %d span(s) of its cluster again\n",
			    n);
		mod_delayed_work(system_dfl_wq, &rm->regwork, 0);
	}
}

int
hammer2_remote_has_slot(hammer2_pfs_t *pmp)
{
	int j;

	for (j = 0; j < HAMMER2_MAXCLUSTER; ++j)
		if (hammer2_pfs_slot_is_conn(pmp, j))
			return (1);
	return (0);
}

/*
 * Whether a PFS is a synchronization pass's source snapshot, by its name:
 * the local pass's own or the client's proxy (.h2sync-src), one this
 * server holds for a peer's pass (.h2sync-peer), or one a crash left,
 * which the next stale delete of that name takes.  A pass reads its
 * source as immutable, so the mount gate refuses it any mount; the caller
 * holds hammer2_mntlk, under which a PFS's names are freed.
 */
int
hammer2_remote_is_source(hammer2_pfs_t *pmp)
{
	int j;

	for (j = 0; j < HAMMER2_MAXCLUSTER; ++j)
		if (hammer2_remote_reserved_name(pmp->pfs_names[j]))
			return (1);
	return (0);
}

/*
 * Linux: whether another connection of this device has the candidate's
 * element registered: one member reached by two links with two keys, which
 * counted twice would make a master too many (doc/LEASE_PROTOCOL_DESIGN.md,
 * section 12).  The newer link is the one its member dialed with the key it
 * has now, after a reboot or a change of key, and nothing else ends the old
 * one, so its file is handed back to be hung up once hammer2_mntlk, which the
 * caller holds, is let go, and the candidate waits for its spans to go.  One
 * link a call; the candidate comes back for another.  A link that proved no
 * key for the cluster ends none that did: -1.
 */
static int
hammer2_remote_twice(hammer2_peer_t *self, struct hammer2_rcand *c)
{
	struct hammer2_span *span;
	hammer2_peer_t *peer;
	int i, found;

	for (i = 0; i < HAMMER2_MAXPEERS; ++i) {
		peer = &self->hmp->peers[i];
		if (peer == self)
			continue;
		found = 0;
		hammer2_spin_ex(&peer->span_spin);
		TAILQ_FOREACH(span, &peer->spanq, entry) {
			if (span->slotted &&
			    !bcmp(&span->peer_id, &c->peer_id,
			    sizeof(c->peer_id)) &&
			    !bcmp(&span->pfs_id, &c->pfs_id,
			    sizeof(c->pfs_id)))
				found = 1;
		}
		hammer2_spin_unex(&peer->span_spin);
		if (found == 0)
			continue;
		if (hammer2_link_binds_key(peer, &c->peer_id) &&
		    !hammer2_link_binds_key(self, &c->peer_id)) {
			kprintf("HAMMER2: remote %s monitored: a keyed link has it registered\n",
			    c->name);
			return (-1);
		}
		pr_info("hammer2: remote %s came on a newer link, ending the one it is registered on\n",
		    c->name);
		c->dup = hammer2_remote_hangup_file(&peer->iocom);
		return (1);
	}
	return (0);
}

/*
 * Linux: under hammer2_mntlk, whether a candidate is another element of a
 * lease, with this element's record and whether its promise is to that
 * element.  Of three or more members, or as a SLAVE, only the holder's is
 * registered; of two, one that this element's record does not lead.
 */
static void
hammer2_remote_lease_cand(struct hammer2_rcand *c)
{
	struct hammer2_promise *p;
	hammer2_pfs_t *pmp;
	hammer2_dev_t *hmp;
	const char *why;
	int n;

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (pmp->iroot == NULL || !hammer2_remote_local_elm(pmp) ||
		    bcmp(&pmp->pfs_clid, &c->peer_id, sizeof(c->peer_id)))
			continue;
		hmp = NULL;
		n = hammer2_lease_nmembers(pmp, &hmp);
		if (hammer2_lease_follower(pmp) || n > 2)
			c->lease = 1;
		else if (n)
			c->lease = 2;
		else
			return;
		hammer2_lease_record(pmp, &c->rec);
		c->was = c->rec.lease_term;
		c->grants = pmp->lease_grants;
		if (hmp == NULL)	/* a SLAVE promises nothing */
			return;
		c->promised = hammer2_lease_promised(pmp, ~0U, n, &c->pfs_id,
		    &why) != 0;
		spin_lock(&hmp->promise.lock);
		p = hammer2_lease_promise_find(&hmp->promise, &pmp->pfs_clid,
		    0);
		c->granted = p && p->at &&
		    time_before(hammer2_lease_now(), p->at + p->w) && p->granted &&
		    !bcmp(&p->fsid, &c->pfs_id, sizeof(p->fsid));
		spin_unlock(&hmp->promise.lock);
		return;
	}
}

/*
 * Linux: whether a candidate's element holds the lease now, by its own
 * answer, in no earlier term than the one this member's tree is of.  Rows
 * that name a later term than the holder's name one nobody won, and step down
 * to it at the registration (hammer2_lease_follow()).  Its record replaces
 * this member's.  EAGAIN for one that does not hold a term and that this
 * member granted one to: it may be on its way there.
 * Of two members the other need hold none, but one whose record this
 * member's leads lacks what this one has, and would answer its reads with
 * an older tree, or a blank one's.  Under no lock, as hammer2_lease_ask().
 */
static int
hammer2_remote_lease_source(hammer2_dev_t *cdev, struct hammer2_rcand *c)
{
	hammer2_volconf_t theirs;
	uint32_t answer = 0;
	int error;

	error = hammer2_lease_ask(cdev, DMSG_HM2_LEASEREC_IDX, &c->peer_id,
	    c->lease == 2 ? 0 : DMSG_HM2_LEASEREC_HOLDS, 0, &c->rec, &theirs,
	    &answer);
	if (c->lease == 2) {	/* one id twice: no tie goes by it */
		if (error == 0 && answer == DMSG_HM2_LEASE_OK &&
		    hammer2_lease_cmp(&c->rec, &c->pfs_id, &theirs,
		    &c->pfs_id) <= 0) {
			c->rec = theirs;
			return (0);
		}
	} else if (error == 0 && answer == DMSG_HM2_LEASE_OK &&
	    theirs.lease_data_term >= c->rec.lease_data_term) {
		c->rec = theirs;
		return (0);
	}
	if (hammer2_debug & 0x0100)
		kprintf("lease: %s is no source: error %d answer %u term %u data_term %u\n",
		    c->name, error, answer, error ? 0 : theirs.lease_term,
		    error ? 0 : theirs.lease_data_term);
	return (c->granted ? EAGAIN : ENOENT);
}

/*
 * The work item.  Candidates are the masters' spans not yet tried; each
 * root is fetched holding only the connection, then hammer2_mntlk is tried
 * and, when refused, the item requeues after a delay rather than wait,
 * since every caller of the unmount helper holds that lock while it tears
 * this connection down.  Under the lock: registration, then the detach of
 * every slot on this connection whose span has gone.
 */
static void
hammer2_remote_reconcile(struct work_struct *work)
{
	struct hammer2_remote *rm = container_of(to_delayed_work(work),
	    struct hammer2_remote, regwork);
	hammer2_dev_t *hmp = rm->hmp, *cdev, *ncdev = NULL;
	hammer2_peer_t *peer = rm->peer;
	struct hammer2_rcand *cand;
	struct hammer2_span *span;
	hammer2_pfs_t *pmp;
	unsigned long delay = 0;
	int n = 0, i, j, requeue = 0, kick = 0, error;

	if ((peer->iocom.flags & KDMSG_IOCOMF_PROTO2) == 0)
		return;
	cand = kcalloc(HAMMER2_REMOTE_NCAND, sizeof(*cand), GFP_KERNEL);
	if (cand == NULL) {	/* tried again, no span may come to ask */
		mod_delayed_work(system_dfl_wq, &rm->regwork, HZ);
		return;
	}

	/* The connection device, made at the link's first registration. */
	spin_lock(&rm->lock);
	cdev = (rm->state == HAMMER2_REMOTE_OPEN) ? rm->cdev : NULL;
	if (cdev)
		hammer2_remote_dev_ref(cdev);
	spin_unlock(&rm->lock);
	if (cdev == NULL) {
		ncdev = hammer2_remote_dev_alloc(peer);
		if (ncdev == NULL) {
			requeue = 1;
			delay = HZ;
		}
		spin_lock(&rm->lock);
		if (ncdev && rm->state == HAMMER2_REMOTE_OPEN &&
		    rm->cdev == NULL) {
			rm->cdev = ncdev;	/* the link's reference */
			ncdev = NULL;
		}
		cdev = (rm->state == HAMMER2_REMOTE_OPEN) ? rm->cdev : NULL;
		if (cdev)
			hammer2_remote_dev_ref(cdev);
		spin_unlock(&rm->lock);
		if (ncdev)
			hammer2_remote_dev_drop(ncdev);
	}
	if (cdev == NULL)
		goto out;

	hammer2_spin_ex(&peer->span_spin);
	TAILQ_FOREACH(span, &peer->spanq, entry) {
		if (span->tried || span->pfs_type != HAMMER2_PFSTYPE_MASTER)
			continue;
		if (n == HAMMER2_REMOTE_NCAND) {
			requeue = 1;
			break;
		}
		cand[n].state = span->state;
		cand[n].peer_id = span->peer_id;
		cand[n].pfs_id = span->pfs_id;
		cand[n].pfs_type = span->pfs_type;
		strscpy(cand[n].name, span->peer_label, sizeof(cand[n].name));
		++n;
	}
	hammer2_spin_unex(&peer->span_spin);

	if (n) {	/* Linux: which of them are asked whether they hold */
		if (!hammer2_lk_tryex(&hammer2_mntlk)) {
			requeue = 1;
			delay = msecs_to_jiffies(100);
			goto drop;
		}
		for (i = 0; i < n; ++i)
			hammer2_remote_lease_cand(&cand[i]);
		hammer2_lk_unlock(&hammer2_mntlk);
	}
	for (i = 0; i < n; ++i) {
		if (!hammer2_remote_admitted(hmp, &cand[i].peer_id, HAMMER2_PFSTYPE_MASTER)) {
			kprintf("HAMMER2: remote %s monitored: no enabled MASTER copyinfo row for its cluster\n",
			    cand[i].name);
			hammer2_remote_span_mark(peer, &cand[i], 0);
			continue;
		}
		if (!hammer2_link_binds(peer, &cand[i].peer_id)) {
			kprintf("HAMMER2: remote %s monitored: the link did not prove its cluster\n",
			    cand[i].name);
			hammer2_remote_span_mark(peer, &cand[i], 0);
			continue;
		}
		error = cand[i].lease ?
		    hammer2_remote_lease_source(cdev, &cand[i]) : 0;
		if (error == EAGAIN) {
			requeue = 1;
			delay = msecs_to_jiffies(hammer2_remote_timeout_ms / 10);
			continue;	/* the span stays untried */
		}
		if (error) {
			hammer2_remote_span_mark(peer, &cand[i], 0);
			continue;
		}
		error = hammer2_remote_root(cdev, &cand[i]);
		if (error) {
			kprintf("HAMMER2: remote %s monitored: its root reads %08x\n",
			    cand[i].name, error);
			hammer2_remote_span_mark(peer, &cand[i], 0);
		}
	}

	if (!hammer2_lk_tryex(&hammer2_mntlk)) {
		requeue = 1;
		delay = msecs_to_jiffies(100);
		goto drop;
	}
	for (i = 0; i < n; ++i) {
		if (cand[i].chain == NULL)
			continue;
		error = hammer2_remote_twice(peer, &cand[i]);
		if (error > 0) {
			requeue = 1;
			delay = HZ / 2;
		} else if (error < 0)
			hammer2_remote_span_mark(peer, &cand[i], 0);
		else if (hammer2_remote_register(peer, cdev, &cand[i]) == 0)
			kick = 1;
	}
	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (pmp->iroot == NULL)
			continue;
		/* a pass's snapshot of a remote source has no span and no local element */
		if (!hammer2_remote_local_elm(pmp))
			continue;
		for (j = 0; j < HAMMER2_MAXCLUSTER; ++j)
			if (pmp->pfs_hmps[j] == cdev &&
			    !hammer2_remote_slotted(peer, &pmp->pfs_clid)) {
#if defined(HAMMER2_LOCKDEBUG)
				if (READ_ONCE(hammer2_detach_late)) {
					requeue = 1;
					delay = HZ / 10;
					continue;
				}
#endif
				hammer2_remote_detach(pmp, j, "span deleted");
			}
	}
	hammer2_lk_unlock(&hammer2_mntlk);
	for (i = 0; i < n; ++i)
		hammer2_remote_hangup_end(cand[i].dup);
	if (kick)	/* Linux: a replica's first renewal, which tries the lock */
		mod_delayed_work(system_dfl_wq, &rm->leasework, 0);
drop:
	for (i = 0; i < n; ++i)
		if (cand[i].chain)
			hammer2_chain_drop(cand[i].chain);
	hammer2_remote_dev_drop(cdev);
out:
	kfree(cand);
	if (requeue)
		mod_delayed_work(system_dfl_wq, &rm->regwork, delay);
}

/*
 * A span arrived or a registered one left: run the work item.  On the
 * reader thread, and on the writer thread for the DELETEs a link's end
 * simulates, when the item is disabled and this queues nothing.
 */
void
hammer2_remote_span(hammer2_peer_t *peer)
{
	struct hammer2_remote *rm = peer->remote;

	if (rm)
		mod_delayed_work(system_dfl_wq, &rm->regwork, 0);
}

/*
 * The link this connection device stands for has ended, by a reconnect or
 * the device's teardown: its requests fail now, both work items are stopped
 * (disable_delayed_work_sync(), since a cancel would let one requeue), and
 * every slot on it is detached under hammer2_mntlk, which every caller
 * holds: hammer2_iocom_uninit(), and the reconnect's work item, which
 * takes it by try-lock since a mount's cluster_fd= intake holds it
 * already (hammer2_iocom.c, hammer2_link_work()).  A reconnect re-enables the items
 * for the next link once its LNK_CONN is queued, hammer2_remote_connected().
 * The device itself lives until its last proxy.
 */
static void
hammer2_remote_conn_end(struct hammer2_remote *rm)
{
	hammer2_dev_t *cdev;
	hammer2_pfs_t *pmp;
	struct hammer2_span *span;
	int j;

	spin_lock(&rm->lock);
	cdev = rm->cdev;
	rm->cdev = NULL;
	spin_unlock(&rm->lock);
	if (cdev)
		hammer2_remote_dev_kill(cdev);
	if (!rm->parked) {	/* a disable is counted: one per enable */
		disable_delayed_work_sync(&rm->regwork);
		disable_delayed_work_sync(&rm->pingwork);
		disable_delayed_work_sync(&rm->leasework);
		disable_work_sync(&rm->hintwork);	/* Linux: its ask has failed */
		rm->parked = 1;
	}
	hammer2_lease_renew_drop(rm, 1);	/* Linux: the next link renews from its own tick */
	if (cdev) {
		TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
			/*
			 * A pass's snapshot of a remote source has no local
			 * element; its one slot is this device's and is the
			 * thread's to free, with the device dead under it.
			 */
			if (pmp->iroot == NULL || !hammer2_remote_local_elm(pmp))
				continue;
			for (j = 0; j < HAMMER2_MAXCLUSTER; ++j)
				if (pmp->pfs_hmps[j] == cdev)
					hammer2_remote_detach(pmp, j,
					    "connection ended");
		}
	}
	hammer2_remote_snaps_drop(rm);
	if (cdev)
		hammer2_remote_dev_drop(cdev);	/* the link's reference */
	hammer2_spin_ex(&rm->peer->span_spin);
	TAILQ_FOREACH(span, &rm->peer->spanq, entry) {
		span->tried = 1;	/* the old link's, whose DELETEs follow */
		span->slotted = 0;
	}
	hammer2_spin_unex(&rm->peer->span_spin);
}

/*
 * The next link's LNK_CONN is queued: the two items run again.  Not before,
 * since the reader starts first and may read the peer's announcement and
 * spans already in the socket, and an item run then would put an HM2 frame
 * or a ping on the wire ahead of the LNK_CONN that announces PROTO_2, which
 * the peer reads as a PROTO_1 connection and ends.  A span or an
 * announcement read while the items were disabled queued nothing, so they
 * are queued here; the reader sets the flag before its own queue attempt,
 * and that attempt and the enable take the same lock, so the flag read
 * after the enable sees it.
 */
void
hammer2_remote_connected(hammer2_peer_t *peer)
{
	struct hammer2_remote *rm = peer->remote;

	if (rm == NULL)
		return;
	rm->parked = 0;
	hammer2_lease_hints_drop(rm);	/* Linux: the last link's, and any since */
	enable_delayed_work(&rm->regwork);
	enable_delayed_work(&rm->pingwork);
	enable_delayed_work(&rm->leasework);
	enable_work(&rm->hintwork);		/* Linux */
	if (peer->iocom.flags & KDMSG_IOCOMF_PROTO2) {
		mod_delayed_work(system_dfl_wq, &rm->regwork, 0);
#ifndef HAMMER2_NOKEEPALIVE
		mod_delayed_work(system_dfl_wq, &rm->pingwork,
		    msecs_to_jiffies(hammer2_remote_timeout_ms / 2));
#endif
		mod_delayed_work(system_dfl_wq, &rm->leasework,
		    msecs_to_jiffies(hammer2_remote_timeout_ms / 4));
	}
}
