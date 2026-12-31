#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Store files again by another compression method, their bytes and times unchanged.

usage: hammer2-recompress.py zlib[:level]|lz4 FILE...

For files that are read rarely and changed never: zlib takes about a third less
room than LZ4 and about ten times the processor work on a cold read.  Each
file is written over itself under a write lease, so a file anybody has open is
passed over, and somebody who opens it meanwhile waits only for the block at
hand; the rest of the file then stays as it was.  A block a snapshot holds is
stored twice until the snapshot goes, and the old blocks' space comes back at
the next bulkfree.  A file already set to the method is passed over.
"""
import fcntl, os, signal, stat, subprocess, sys

STEP = 1 << 20
broken = False


def on_break(*_):
    global broken
    broken = True


def tool(*args):
    return subprocess.run(['hammer2', *args], check=True, capture_output=True, text=True).stdout


def setting(path):
    """the file's compression setting as its number, which setcomp takes too"""
    return tool('printinode', path).split('comp_algo = ')[1].split()[0]


def ranges(fd, size):
    """the file's data, holes left out"""
    at = 0
    while at < size:
        try:
            at = os.lseek(fd, at, os.SEEK_DATA)
        except OSError:         # ENXIO: a hole to the end
            return
        end = os.lseek(fd, at, os.SEEK_HOLE)
        while at < end:
            n = min(STEP, end - at)
            yield at, n
            at += n


def store_again(path, method):
    global broken
    broken, done = False, False
    if not stat.S_ISREG(os.lstat(path).st_mode):
        return 'no plain file'
    old = setting(path)
    # ahead of the lease: the tool opens the file, and that would end it
    tool('setcomp', method, path)
    if setting(path) == old:
        return 'already ' + method
    fd = -1
    try:
        fd = os.open(path, os.O_RDWR | os.O_NOFOLLOW | os.O_NOATIME)
        try:
            fcntl.fcntl(fd, fcntl.F_SETLEASE, fcntl.F_WRLCK)
        except BlockingIOError:
            return 'in use'
        st = os.fstat(fd)
        try:
            for at, n in ranges(fd, st.st_size):
                data = os.pread(fd, n, at)
                # after the read: whoever waited too long for the lease may have written since
                if broken:
                    return 'given up, somebody opened it'
                if os.pwrite(fd, data, at) != n:
                    raise OSError(f'short write at {at}')
            done = True
        finally:
            os.utime(fd, ns=(st.st_atime_ns, st.st_mtime_ns))
        return 'stored again'
    finally:
        if fd >= 0:
            os.close(fd)        # ends the lease
        if not done:
            tool('setcomp', old, path)


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    signal.signal(signal.SIGIO, on_break)
    bad = 0
    for path in sys.argv[2:]:
        try:
            print(f'{path}: {store_again(path, sys.argv[1])}')
        except (OSError, subprocess.CalledProcessError) as e:
            bad = 1
            print(f'{path}: {getattr(e, "stderr", None) or e}', file=sys.stderr)
    sys.exit(bad)


if __name__ == '__main__':
    main()
