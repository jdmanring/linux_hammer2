# Research from before the port

These documents were written before and while the port began, in August 2026.
They show what was known then and why the first decisions were made. They are
kept as they were written and **do not describe the driver of today**. For that
read [README.status.md](../README.status.md).

| Question | Document |
|---|---|
| Which kernel functions does the core need, and what replaces them on Linux? | [API map](HAMMER2_LINUX_API_MAP.md) |
| What was the plan, and how large was the work thought to be? | [port plan](HAMMER2_LINUX_PORT_PLAN.md), [estimate](H1_ESTIMATE.md) |
| How do the three BSD ports differ? | [portability audit](HAMMER2_PORTABILITY_AUDIT.md), [comparison](H1_KUSUMI_PORT_COMPARISON.md), [core diff](H1_READING_3_CORE_DIFF.md) |
| Where may the core sleep, and how is disk access built? | [spin lock audit](H1_READING_1_SPIN_AUDIT.md), [disk access](H1_READING_2_DIO_DESIGN.md) |
| Which licenses apply? | [license audit](HAMMER2_LICENSE_AUDIT.md), [vendored libraries](H0_VENDORED_LIBRARIES.md) |
| How were the first tests planned? | [test fixtures](HAMMER2_TEST_FIXTURE_PLAN.md) |
| How was work to reach the other trees? | [upstream strategy](HAMMER2_UPSTREAM_STRATEGY.md) |

`hammer2-provenance.csv` lists where each upstream file came from.
`script/hammer2-provenance.py` makes it.

`primary/` holds three source files of DragonFly BSD's cache coherency layer
(CCMS), from before DragonFly deleted them. [CCMS_DESIGN.md](../CCMS_DESIGN.md)
builds on them.

Some of these documents name a path under `proposals/`, or "the specification".
Both belong to another project and are not in this repository.
