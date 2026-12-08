# Design

## Where the code is

Policy and accounting live in `kernel/sched.c`. The rest of xv6 only calls into it:

| Hook | Called from | Does |
|---|---|---|
| `sched_new` | `allocproc` | reset the process's accounting |
| `sched_ready` | fork, `yield`, `wakeup`, `kill` | mark `RUNNABLE`, start the waiting clock |
| `sched_switch_in` / `_out` | `scheduler` | charge waiting and running time, demote |
| `sched_pick` | `scheduler` | choose the next process (FCFS, MLFQ) |
| `sched_should_yield` | timer interrupt | preempt or not |
| `sched_tick` | timer interrupt on CPU 0 | priority boost |

## Accounting

Time is read from the `time` register (10 MHz on QEMU) at every transition, not
counted by sampling at timer ticks. A tick is 100 ms: with sampling, a process that
runs for 10 ms and sleeps is almost never "caught" running, is charged nothing and is
never demoted.

## MLFQ

**Allotment, not time slice.** CPU time used at a level adds up across sleeps. If
sleeping reset the count, a process could stay at the top forever by sleeping just
before its slice ran out.

**Rounding.** The timer fires once per tick, so a process is preempted at the
interrupt nearest to the end of its allotment: a 1 tick allotment lasts between half
a tick and one and a half.

**No queue data structures.** `sched_pick` scans the 64-entry process table for the
lowest level and, within it, the process that has been ready longest. That gives
round-robin within a level with no lists to keep consistent. The cost is O(NPROC) per
decision, which is fine for xv6 and would not be for a real kernel.

**Preemption latency.** A process that wakes up at a higher level than the running
one waits for the next tick, up to 100 ms. This is the main source of the interactive
jobs' remaining waiting time. An immediate reschedule would need an inter-processor
interrupt from `wakeup`.

**Boost.** Every 48 ticks all processes return to level 0 with a fresh allotment, so
long-running work cannot starve, and a process that turns interactive recovers.

## Locking

Each process's scheduling fields are protected by its existing `p->lock`.
`sched_pick` holds the best candidate's lock while looking at later entries. Locks are
only taken in table order, so two CPUs scanning at once cannot deadlock. The boost
takes `p->lock` while holding `tickslock`, the same order `wakeup(&ticks)` already
uses.

## Tracing

Printing from the scheduler would change the timings being measured, and would mix
with program output. With `SCHEDTRACE=1`, intervals go into a fixed buffer of 4096
entries and are printed only when `schedtrace(1)` asks. Once full, later intervals
are not recorded.

## Reading the results

The numbers come from QEMU, where the timer follows the host clock, so expect a few
percent of variation between runs. The comparison depends on the workload and on the
order the jobs are created: FCFS in particular looks very different if the short jobs
arrive first. CPU time per job is listed in [results.md](results.md) as a check that
all policies did the same work.
