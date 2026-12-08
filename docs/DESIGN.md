# Design

[Scheduler](#scheduler) · [Copy-on-write fork](#copy-on-write-fork) · [Alarms](#alarms) · [Symbolic links](#symbolic-links) · [Filesystem log admission](#filesystem-log-admission)

## Scheduler

### Where the code is

Policy and accounting live in `kernel/sched.c`. The rest of xv6 only calls into it:

| Hook | Called from | Does |
|---|---|---|
| `sched_new` | `allocproc` | reset the process's accounting |
| `sched_ready` | fork, `yield`, `wakeup`, `kill` | mark `RUNNABLE`, start the waiting clock |
| `sched_switch_in` / `_out` | `scheduler` | charge waiting and running time, demote |
| `sched_pick` | `scheduler` | choose the next process (FCFS, MLFQ) |
| `sched_should_yield` | timer interrupt | preempt or not |
| `sched_tick` | timer interrupt on CPU 0 | priority boost |

### Accounting

Time is read from the `time` register (10 MHz on QEMU) at every transition, not
counted by sampling at timer ticks. A tick is 100 ms: with sampling, a process that
runs for 10 ms and sleeps is almost never "caught" running, is charged nothing and is
never demoted.

### MLFQ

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

### Locking

Each process's scheduling fields are protected by its existing `p->lock`.
`sched_pick` holds the best candidate's lock while looking at later entries. Locks are
only taken in table order, so two CPUs scanning at once cannot deadlock. The boost
takes `p->lock` while holding `tickslock`, the same order `wakeup(&ticks)` already
uses.

### Tracing

Printing from the scheduler would change the timings being measured, and would mix
with program output. With `SCHEDTRACE=1`, intervals go into a fixed buffer of 4096
entries and are printed only when `schedtrace(1)` asks. Once full, later intervals
are not recorded.

### Reading the results

The numbers come from QEMU, where the timer follows the host clock, so expect a few
percent of variation between runs. The comparison depends on the workload and on the
order the jobs are created: FCFS in particular looks very different if the short jobs
arrive first. CPU time per job is listed in [results.md](results.md) as a check that
all policies did the same work.

## Copy-on-write fork

### Sharing

`uvmcopy` no longer allocates. For each mapped page it clears `PTE_W` and sets
`PTE_COW` (bit 8, which RISC-V leaves to software) in the parent, maps the same
physical page in the child and adds a reference. Pages that were already read-only,
such as program text, are shared without the flag, so a write to them still kills the
process.

The parent's page table changes under it. Its stale TLB entries are flushed by the
`sfence.vma` that xv6 already executes on every return to user space, and a process
runs on one CPU at a time, so no other CPU can hold them.

### Reference counts

`kalloc.c` keeps one count per physical page under the existing `kmem.lock`.
`kfree` now means "drop a reference" and only the last one returns the page to the
free list, so none of its callers had to change. A free of an already free page
panics.

### Writing

A write fault on a copy-on-write page ends in `cowbreak`:

- **Still shared:** allocate, copy, remap writable, drop the old reference.
- **Last owner:** make it writable again, with no copy.

The second case needs no lock around the check: if a page has one reference, only its
owner could add another, and the owner is busy handling the fault.

`copyout` calls `cowbreak` too. The kernel writes to user memory through physical
addresses, which does not fault, so without this a `read()` in a child would silently
change the parent.

### Running out of memory

Sharing means `fork()` can succeed when there is not enough memory for the copies it
might later need. If a copy fails, the writing process is killed (or the system call
returns -1) and everything else is unaffected. Linux makes the same trade and calls it
overcommit.

### Measuring it

`uptime()` turned out to be useless here. `fork` copies memory while holding a
spinlock, so interrupts are off and timer ticks are lost: 200 slow forks "took" exactly
200 ticks. `forkbench` times a worker process with `waitstat()`, which reads the
hardware timer.

## Alarms

All of it is in `kernel/alarm.c`; `trap.c` calls it twice.

- **Counting.** Every timer interrupt that lands on the process counts, in user or
  kernel mode, except while the handler is running. This is sampling: a process that always sleeps just before the tick is
  not charged.
- **Delivery** happens only on the way back to user space, by saving the whole
  trapframe and setting the saved program counter to the handler.
- **Return.** `sigreturn()` copies the trapframe back. It has to return the saved `a0`,
  because the system call path overwrites `a0` with the return value.
- **Saved state is in the kernel**, not on the user stack, so a handler cannot corrupt
  it. The cost is that alarms cannot nest, which is also why a handler is not
  interrupted again until it calls `sigreturn()`.
- **fork()** gives the child the alarm and any handler in progress, so both can call
  `sigreturn()`. **exec()** clears it, since the handler address means nothing in the
  new program.
- `sigalarm()` rejects a negative interval and a handler outside the process.
  `sigreturn()` outside a handler returns -1.

## Symbolic links

A symbolic link is an inode of a new type, `T_SYMLINK`, whose data is the target path.
Nothing checks the target when the link is made, so dangling links are normal.

### Where links are followed

All of it happens in `namex()`, the function every path-taking system call goes through.
When a component turns out to be a link, the target followed by whatever was left of the
path becomes the new path, and the walk continues: from the root if the target is
absolute, otherwise from the directory that was being searched. Following links only in
`open()` would have been shorter, but relative targets would then be resolved from the
caller's working directory and silently open the wrong file.

Whether a link in the **final** position is followed depends on the caller:

| Call | Final link |
|---|---|
| `open`, `exec`, `chdir` | followed |
| `open` with `O_NOFOLLOW` | opened itself, read-only |
| `unlink`, `link` (old path) | the link itself |
| `symlink`, `mkdir`, `mknod` | the name is taken, so they fail |

`open` with `O_CREATE` on a dangling link creates the file the link points to. This is
`namex()` in "parent" mode with following on: it stops with the parent directory and
name of the final target, whether or not that name exists.

### Locking

The walk never holds two inode locks at once, which is what keeps `..` from deadlocking
against a walk going the other way. It does keep a reference, without the lock, on the
directory containing a link while reading the link, because a relative target starts
there.

Following is iterative, in one fixed buffer. The rest of the path may already live in
that buffer from an earlier link, so it is moved with `memmove` before the target is
read in front of it. A counter limits one lookup to 10 links, which also ends loops.

### Creating a link without half-made states

`create()` writes the target into the new inode **before** adding the directory entry.
No other process can ever see a link without its target, and if the disk is full the
inode is discarded and no name is left behind.

### Limits

Targets are shorter than `MAXPATH` (128), and so is the path produced by expanding one.
A final link given with a trailing slash is treated like one without.

## Filesystem log admission

### The symptom

xv6's crash recovery test starts six processes that write continuously, kills the
machine after two seconds and expects all six files to be on disk. Under MLFQ the last
file was often missing: 13 failures in 30 runs.

### The cause

The log has room for a limited number of concurrent operations, and the rest sleep in
`begin_op()`. When space frees up, `wakeup()` wakes all of them and whoever runs first
takes it. A writer that kept being scheduled after the others lost every time. Timing
how long each of the six waited to create its file, over eight boots with 3 CPUs:

| Wait of the sixth writer | median | worst |
|---|---:|---:|
| Round-robin | 412 ms | 1,471 ms |
| MLFQ | 2,231 ms | 2,695 ms |
| Round-robin, arrival-order admission | 103 ms | 133 ms |
| MLFQ, arrival-order admission | 124 ms | 141 ms |

My first fix changed how MLFQ breaks ties within a level. It passed twelve runs in a
row and then failed four of the next sixteen, so I reverted it and measured the wait
directly. The queue for the log was the problem, not the scheduler's choice.

### The fix

`begin_op()` hands out tickets and admits callers in that order. Every operation
reserves the same number of blocks, so a caller behind the head of the line could not
have fitted when the head did not. The cost: after space frees up, nobody else starts
until the head has been scheduled. With the change, 40 crash test runs under MLFQ had no
failures.

