#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""commit-replay.py <base image> <log> [kept stem]: the volume as it stood after each volume header, read by fsck_hammer2.

The log is dm-log-writes' own.  It takes a plain write in only when a later
flush has completed, so each state is that of a disk that lost its whole cache
just after the header, which goes out FUA.  A commit may send a header as its
two 4 KiB ends; between them one place holds half of a header, which a mount
passes over, so that state is counted and not read.  <base image> is changed.
Exit 1 a state was not sound (the first three are kept as <kept stem>.badN),
2 nothing could be said, 0 every state was sound.
"""
import collections
import os
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

FLUSH, FUA, DISCARD, MARK = 1, 2, 4, 8
FSCK = os.environ.get("H2_FSCK") or os.path.expanduser(
    "~/Projects/reference/hammer2-utils-upstream/target/release/fsck_hammer2")


def cnr(why):
    print("commit-replay: COULD-NOT-RUN:", why)
    sys.exit(2)


def copy(src, dst):
    subprocess.run(["cp", "--reflink=auto", src, dst], check=True)


def fsck(entry, path):
    r = subprocess.run([FSCK, "-b", path], capture_output=True, text=True)
    text = (r.stdout + r.stderr).strip().splitlines()
    bad = [" ".join(line.split()) for line in text if "Bad" in line]
    if r.returncode or bad:
        return entry, path, r.returncode, bad or text[-1:]
    os.unlink(path)
    return None


def main():
    if len(sys.argv) not in (3, 4):
        cnr("usage: commit-replay.py <base image> <log> [kept stem]")
    base, log = sys.argv[1], open(sys.argv[2], "rb")
    stem = sys.argv[3] if len(sys.argv) == 4 else base
    head = log.read(28)
    magic, version, total, sect = struct.unpack("<QQQI", head) if len(head) == 28 else (0,) * 4
    if magic != 0x6a736677736872 or version != 1 or not total:
        cnr("no log of dm-log-writes")
    image, off, half, jobs, kept = os.open(base, os.O_RDWR), sect, None, collections.deque(), 0
    count = collections.Counter()

    def reap(keep):
        nonlocal kept
        while len(jobs) > keep:
            r = jobs.popleft().result()
            if not r:
                continue
            count["bad"] += 1
            print(f"  bad state at entry {r[0]}, exit {r[2]}:", " | ".join(r[3][:3]), flush=True)
            if kept < 3:
                os.rename(r[1], f"{stem}.bad{r[0]}")
                kept += 1
            else:
                os.unlink(r[1])

    with ThreadPoolExecutor(4) as pool:
        for n in range(total):
            log.seek(off)
            sector, nr, flags, _ = struct.unpack("<QQQQ", log.read(32))
            off += sect
            if flags & (DISCARD | MARK) or not nr:	# what a discard leaves may be the old bytes
                continue
            log.seek(off)
            data = log.read(nr * sect)
            off += nr * sect
            if len(data) != nr * sect:
                cnr("the log ends early")
            os.pwrite(image, data, sector * sect)
            count["writes"] += 1
            if not flags & FUA:
                continue
            place, end = divmod(sector * sect, 1 << 31)
            if end not in (0, 61440):
                cnr(f"a FUA write at {sector * sect} is no volume header")
            if len(data) != 65536:
                if half is None:
                    half = (place, end)
                    count["half"] += 1
                    continue
                if half != (place, 61440 - end):
                    cnr(f"header ends {half} and {(place, end)} do not meet")
            half = None
            count["headers"] += 1
            os.fsync(image)
            copy(base, f"{stem}.s{n}")
            jobs.append(pool.submit(fsck, n, f"{stem}.s{n}"))
            reap(7)
        reap(0)
    print(f"commit-replay: {count['headers']} state(s) read of {count['writes']} writes, "
          f"{count['half']} half header(s) passed over, {count['bad']} not sound")
    if not count["headers"]:
        cnr("no header in the log")
    sys.exit(1 if count["bad"] else 0)


if __name__ == "__main__":
    main()
