# Rewritten history

The commits of this repository were rewritten four times in 2026, so a commit
hash you noted before 2026-12-26 may not resolve. The files at the newest
commit stayed the same each time, apart from what the table names.

| date | what changed |
|---|---|
| 2026-08-25 | the name of another project was taken out of the text |
| 2026-08-26 | a private instructions file and a search index were taken out |
| 2026-10-16 | 89 commit messages were shortened or reworded |
| 2026-12-26 | 13 documents by other authors were taken out, because their terms do not allow us to pass them on; [CCMS_REFERENCE.md](../CCMS_REFERENCE.md) gives the web address of each |

Authors and dates of the commits were kept. The tags `v1.0.0` and `v1.0.4` did
not move in the last rewrite.

## Find the new hash

Maps exist for the first and the third rewrite. Each line has the old hash and
then the new one:

    grep -h '^<old hash>' doc/history/*-rewrite-commit-map.txt

There is no map for the last one. If your clone is older than 2026-12-26, make
a new clone.

A hash in one of today's documents resolves: `script/test-history.sh` checks
each one. Two kinds were left as they were: a hash that is part of the name of
a kept file, and the hashes inside the captured logs in this folder.
