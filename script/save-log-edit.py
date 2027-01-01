#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Save logs nobody wrote: save-log-edit.py <image> <out dir> <random ones>

Takes the first buffer of an image's save log and writes it out changed, each
time in one field, with its check code made good, as <n>-<name>-<what a mount
has to do>.  The names of what it has to do: "new", the saves are put back;
"old", the buffer is none of this volume's and is left alone; "ro", the mount is
read-only at the last commit; "any", no more than that the kernel lives.
save-log.sh writes each over the log and mounts the volume.
"""
import pathlib
import random
import struct
import sys

AT, SIZE, M = 41 * 65536, 65536, (1 << 64) - 1
P1, P2, P3, P4, P5 = (0x9E3779B185EBCA87, 0xC2B2AE3D27D4EB4F, 0x165667B19E3779F9,
                      0x85EBCA77C2B2AE63, 0x27D4EB2F165667C5)
SEED = 0x4d617474446c6c6e


def rot(x, r):
    return ((x << r) | (x >> (64 - r))) & M


def xxh64(b):
    """of 32 bytes or more, a multiple of 8"""
    v = [(SEED + P1 + P2) & M, (SEED + P2) & M, SEED, (SEED - P1) & M]
    w = struct.unpack(f"<{len(b) // 8}Q", b)
    n = len(w) // 4 * 4
    for i in range(0, n, 4):
        for k in range(4):
            v[k] = rot((v[k] + w[i + k] * P2) & M, 31) * P1 & M
    h = (rot(v[0], 1) + rot(v[1], 7) + rot(v[2], 12) + rot(v[3], 18)) & M
    for x in v:
        h = ((h ^ (rot(x * P2 & M, 31) * P1 & M)) * P1 + P4) & M
    h = (h + len(b)) & M
    for x in w[n:]:
        h = (rot(h ^ (rot(x * P2 & M, 31) * P1 & M), 27) * P1 + P4) & M
    h = (h ^ (h >> 33)) * P2 & M
    h = (h ^ (h >> 29)) * P3 & M
    return h ^ (h >> 32)


def main():
    image, out, count = sys.argv[1], pathlib.Path(sys.argv[2]), int(sys.argv[3])
    with open(image, "rb") as f:
        f.seek(AT)
        raw = f.read(SIZE)
    length, nrec = struct.unpack_from("<II", raw, 16)
    if raw[8:16] != b"2SAVLOG1" or xxh64(raw[8:length]) != struct.unpack_from("<Q", raw)[0]:
        sys.exit("the image has no save log where one is looked for")
    # the head has 64 bytes, a record 40, a piece 16
    rec, piece = 64, 104
    inum, size, _, npiece = struct.unpack_from("<QQQI", raw, rec)
    print(f"first record: inode {inum}, size {size}, {npiece} piece(s), {nrec} record(s)")
    todo = [("as-it-was", "new", ())]
    for name, want, *e in (
            ("length-0", "old", 16, "<I", 0), ("length-odd", "old", 16, "<I", length - 8),
            ("length-long", "old", 16, "<I", SIZE + 4096), ("magic", "old", 8, "<Q", 7),
            ("volume", "old", 24, "<Q", 1), ("base", "old", 40, "<Q", 1),
            ("one-more-record", "ro", 20, "<I", nrec + 1), ("records-many", "ro", 20, "<I", M >> 33),
            ("no-pieces", "ro", rec + 24, "<I", 0), ("nine-pieces", "ro", rec + 24, "<I", 9),
            ("pieces-many", "ro", rec + 24, "<I", M >> 32), ("inode-0", "ro", rec, "<Q", 0),
            ("inode-of-the-root", "ro", rec, "<Q", 1), ("inode-of-nobody", "ro", rec, "<Q", inum + 99999),
            ("size-0", "ro", rec + 8, "<Q", 0), ("size-more", "ro", rec + 8, "<Q", size + 1),
            ("size-negative", "ro", rec + 8, "<Q", M), ("size-past-all", "ro", rec + 8, "<Q", 1 << 62),
            ("place-past-the-end", "ro", piece, "<Q", size + 1), ("place-negative", "ro", piece, "<Q", M),
            ("piece-of-nothing", "ro", piece + 8, "<Q", 0), ("piece-long", "ro", piece + 8, "<Q", SIZE),
            ("piece-negative", "ro", piece + 8, "<Q", M)):
        todo.append((name, want, e))
    rnd = random.Random(1)
    for i in range(count):
        todo.append((f"random-{i}", "any", None))
    for n, (name, want, e) in enumerate(todo):
        b = bytearray(raw)
        if e is None:
            for _ in range(rnd.randint(1, 3)):
                b[rnd.choice((rnd.randrange(16, 64), rnd.randrange(64, 160)))] = rnd.randrange(256)
        elif e:
            struct.pack_into(e[1], b, e[0], e[2])
        end = struct.unpack_from("<I", b, 16)[0]
        end = end if 64 <= end <= SIZE and end % 8 == 0 else length
        struct.pack_into("<Q", b, 0, xxh64(bytes(b[8:end])))
        (out / f"{n:03d}-{name}-{want}").write_bytes(b)
    print(f"{len(todo)} buffers")


if __name__ == "__main__":
    main()
