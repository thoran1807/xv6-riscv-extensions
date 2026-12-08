# xv6-riscv extensions

[![CI](https://github.com/thoran1807/xv6-riscv-extensions/actions/workflows/ci.yml/badge.svg)](https://github.com/thoran1807/xv6-riscv-extensions/actions/workflows/ci.yml)

Kernel work on top of [xv6-riscv](https://github.com/mit-pdos/xv6-riscv), MIT's
teaching operating system. The first commit is the xv6 source this started from and
every commit after it is mine, so `git diff <first commit>` shows exactly what I wrote.

| Added | In one line |
|---|---|
| [Copy-on-write `fork()`](#copy-on-write-fork) | Forking a 16 MB process takes 15 pages instead of 4,114 and runs 19 times faster |
| [CPU schedulers](#pluggable-cpu-scheduler) | FCFS and a multi-level feedback queue beside round-robin, with per-process timing |
| [User-level alarms](#user-level-alarms) | `sigalarm()` runs a handler periodically; `sigreturn()` resumes where it was |
| [Symbolic links](#symbolic-links) | `symlink()`, `ln -s` and `readlink`, resolved by path lookup so they work everywhere a path does |
| [Fair filesystem log](docs/DESIGN.md#filesystem-log-admission) | Fixed writer starvation in xv6's log: the worst wait to start a write fell from 2.7 s to 0.14 s |

## Copy-on-write fork

xv6 copies every page of the parent when it forks, even though the child usually calls
`exec()` and throws the copy away. Now parent and child share the same physical pages,
marked read-only, and a page is copied only when one of them first writes to it.

`forkbench` on a process with a 16 MB heap, one CPU, mean of three runs:

| | Before | After |
|---|---:|---:|
| Memory taken by one `fork()` | 4,114 pages | 15 pages |
| 200 fork, exit and wait cycles | 24.6 s | 1.3 s |

Both write paths are covered: page faults from user code, and the kernel writing into
user memory in `copyout()`, which bypasses the page table and so never faults.

## User-level alarms

```c
sigalarm(5, handler);   // call handler() after every 5 ticks of CPU time
sigalarm(0, 0);         // stop
```

The handler ends with `sigreturn()`, and the interrupted code continues with every
register unchanged. The saved registers stay in the kernel, a handler is never
interrupted by its own alarm, time spent asleep does not count, and `exec()` cancels
the alarm.

## Symbolic links

```
$ mkdir d
$ echo hello > d/file
$ ln -s file d/link
$ cat d/link
hello
$ readlink d/link
file
```

Links are resolved inside path lookup rather than in `open()` alone, so they can point
to files or directories and work in `exec()`, `chdir()` and in the middle of a path. A
relative target is found from the directory that holds the link, as on Unix. At most 10
links are followed, so loops end in an error. `unlink()` and `link()` act on the link
itself, `O_NOFOLLOW` opens it for reading only, and `ls` shows where it points.

## Pluggable CPU scheduler

xv6 ships with round-robin only. This adds two more policies, selected at build time,
and the accounting needed to compare them.

| Policy | Behaviour |
|---|---|
| `RR` (default) | xv6's own round-robin, one tick per turn |
| `FCFS` | First come, first served; never preempts |
| `MLFQ` | Four queues with 1, 4, 8 and 16 tick allotments, demotion on use, boost every 48 ticks |

![Queue in which each process ran under MLFQ](docs/mlfq-timeline.svg)

Interactive jobs stay in the upper queues while CPU-bound ones sink, and every boost
sends all of them back to the top.

### Results

One CPU, mean of three runs, in milliseconds ([full tables](docs/results.md)):

| | RR | FCFS | MLFQ |
|---|---:|---:|---:|
| Interactive jobs: turnaround | 8,869 | 13,532 | **4,141** |
| Interactive jobs: waiting | 6,261 | 11,035 | **1,410** |
| CPU-bound jobs: turnaround | 10,722 | **6,040** | 10,922 |
| All jobs: response | **167** | 6,204 | 228 |

MLFQ more than halves interactive turnaround compared with round-robin, at almost no
cost to the CPU-bound jobs. FCFS finishes CPU-bound jobs first because they were
created first, and everything behind them waits.

### Also added with it

- `waitstat()`: like `wait()`, and returns the child's turnaround, running, waiting
  and response times, measured with the hardware timer.
- Ctrl-P now shows each process's CPU time, waiting time and queue level.
- `schedbench`: a workload that calibrates itself to the machine.
- `SCHEDTRACE=1`: records every run interval in the kernel, for the graph above.

Design and trade-offs: [docs/DESIGN.md](docs/DESIGN.md).

## Build and run

Needs a RISC-V GCC toolchain and QEMU. On Ubuntu:

```sh
sudo apt-get install gcc-riscv64-linux-gnu qemu-system-misc
```

```sh
make qemu                              # round-robin
make qemu SCHEDULER=MLFQ CPUS=1        # then run: schedbench
```

Quit QEMU with `Ctrl-a x`.

## Test

```sh
make test                              # all of the above, in QEMU
make bench                             # regenerate docs/results.md and the graph
SCHEDULER=MLFQ ./test-xv6.py usertests # xv6's own test suite
```

`cowcheck`, `alarmcheck`, `symlinkcheck` and `forkbench` can also be run by hand from
the xv6 shell.

xv6's test suite is run under `RR` and `MLFQ`. It cannot run under `FCFS`, because
some of its tests expect a spinning process to be preempted.

## License

xv6 is copyright its authors and MIT licensed; see [LICENSE](LICENSE). My changes are
under the same license. The original xv6 notes are in [README](README).
