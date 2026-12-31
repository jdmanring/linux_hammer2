# Reading test, 2026-12-31

Can somebody who has never seen this project work from its pages alone? Small AI
models were given a copy of the pages and nothing else of the project, and
asked questions whose answers were known. Each answer had to name its page and line.
A wrong answer counts against the page and not against the reader.

## The studio's two tests

One reader, on the pages before the last changes of the day.

| test | score |
|---|---|
| 1, the front page alone: what it is, who it is for, what works, what it needs, the first command, where to look when it fails, how to report, whether it may be sold | 8 of 8 |
| 2, a working reader: change a behavior, run the tests, explain a setting, recover from a failure | 3 of 4 |

The miss in test 2: asked for the file that holds a behavior, the reader named the page
that describes the setting and not the source file. [PARAMETERS.md](../PARAMETERS.md#read-and-change-one)
now says how to find the code behind a setting, and the [index](../README.md) has a row
for the question. Another reader, on the pages of the same morning, had 4 of 4.

The reader named three places on the front page as hardest: what a version number
counts, the `@LABEL` in a mount, and a table of errors with sixteen rows. The sentence on
versions was rewritten. The other two stay: the label is explained where the volume is
made, and the table is searched and not read.

## Questions of a user and a programmer

| round | readers | right | what was wrong, and what changed |
|---|---|---|---|
| 1 | a user, a programmer | 16 of 18 | open faults: the page listed only repaired ones, and has a list of open ones now. Speed: a count of instructions was read as a time, and the table says now that it is none |
| 2 | two users | 12 of 16 | the stronger one had 8 of 8, the weaker one 4. It gave the longest save for the time of a `sync`, put a relay on every host, did not find how to keep a setting after a restart, and took a setting of the test build for one of the normal build. The times of a `sync` have a heading of their own now, relays are in a table, and the settings of the test build have a page of their own |
| 3 | one user | 5 of 6 | replacing a lost writer, which the page described as "the same with the names changed over". The steps are now written for the host that stays and the new one |

## Commands run as printed

A reading shows whether a page can be understood, not whether it is true. So the
commands were run on virtual machines, copied from the page by a program:

- the line for `/etc/fstab`, on Debian 13 with systemd 257, with the disk there and
  missing. The line published before did not mount the volume there, and was replaced;
- the same line with `mount -a` on a system without systemd;
- setting up two hosts, adding a third, switching the writer off with three,
  replacing the replica and the writer of two, and a call that came too late.

A review of the new sections against the source and these runs had seven findings. Five
were applied; two were refuted by the runs.

## What this does not show

- The last changes to the steps for a lost host were run, but not read by a new reader.
- The rules for removing a member are covered by the four cells `member`, `leave`,
  `replace` and `form` of `script/cluster-three.sh`, which passed, and not by commands
  on the page.
- Every machine was virtual, and one maintainer chose the questions.
