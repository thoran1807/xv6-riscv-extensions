// Scheduling policies and per-process accounting.
//
// The policy is chosen at build time with SCHEDULER=RR, FCFS or MLFQ.
// RR is the round-robin loop that xv6 ships with.
//
// MLFQ rules:
//   - four queues; level 0 runs first, round-robin within a level
//   - a new process starts at level 0
//   - a process that has used its level's allotment of CPU time moves
//     down one level. Time accumulates across sleeps, so giving up the
//     CPU just before the timer fires does not keep a process on top
//   - every MLFQ_BOOST_TICKS ticks every process returns to level 0
//
// Time is read from the timer at each context switch rather than
// sampled at ticks, so bursts shorter than a tick are charged too.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "pstat.h"
#include "defs.h"

#define MLFQ_LEVELS      4
#define MLFQ_BOOST_TICKS 48

extern struct proc proc[NPROC];

#ifdef SCHED_MLFQ
static const int slice_ticks[MLFQ_LEVELS] = {1, 4, 8, 16};

static uint64
allotment(int level)
{
  return (uint64)slice_ticks[level] * TICK_UNITS;
}
#endif

#ifdef SCHEDTRACE
// Run intervals are kept in memory and printed afterwards, because
// printing from the scheduler would disturb what is being measured.
#define NTRACE 4096

static struct spinlock trace_lock;
static struct {
  int pid; // 0 marks a priority boost
  int level;
  uint64 start;
  uint64 end;
} trace[NTRACE];
static int ntrace;
static int tracing;

static void
record(int pid, int level, uint64 start, uint64 end)
{
  acquire(&trace_lock);
  if (tracing && ntrace < NTRACE) {
    trace[ntrace].pid = pid;
    trace[ntrace].level = level;
    trace[ntrace].start = start;
    trace[ntrace].end = end;
    ntrace++;
  }
  release(&trace_lock);
}
#else
static void
record(int pid, int level, uint64 start, uint64 end)
{
}
#endif

void
schedinit(void)
{
#ifdef SCHEDTRACE
  initlock(&trace_lock, "schedtrace");
#endif
}

// schedtrace() system call: 0 starts a new recording, 1 stops it and
// prints it. Returns -1 if the kernel was built without SCHEDTRACE.
int
sched_trace(int dump)
{
#ifdef SCHEDTRACE
  acquire(&trace_lock);
  tracing = !dump;
  if (!dump)
    ntrace = 0;
  release(&trace_lock);

  if (dump) {
    for (int i = 0; i < ntrace; i++) {
      if (trace[i].pid == 0)
        printk("boost %lu\n", trace[i].start / 10);
      else // microseconds
        printk("run %d %d %lu %lu\n", trace[i].pid, trace[i].level,
               trace[i].start / 10, trace[i].end / 10);
    }
  }
  return 0;
#else
  return -1;
#endif
}

// The following require p->lock to be held.

void
sched_new(struct proc *p)
{
  memset(&p->sched, 0, sizeof(p->sched));
  p->sched.created = r_time();
}

void
sched_ready(struct proc *p)
{
  p->state = RUNNABLE;
  p->sched.ready_since = r_time();
}

void
sched_switch_in(struct proc *p)
{
  uint64 now = r_time();

  p->state = RUNNING;
  p->sched.waiting += now - p->sched.ready_since;
  if (p->sched.first_run == 0)
    p->sched.first_run = now;
  p->sched.run_since = now;
  p->sched.charge_since = now;
  p->sched.run_level = p->sched.level;
}

void
sched_switch_out(struct proc *p)
{
  uint64 now = r_time();

  p->sched.running += now - p->sched.run_since;
  record(p->pid, p->sched.run_level, p->sched.charge_since, now);

#ifdef SCHED_MLFQ
  p->sched.used += now - p->sched.charge_since;
  if (p->sched.expired || p->sched.used >= allotment(p->sched.level)) {
    if (p->sched.level < MLFQ_LEVELS - 1)
      p->sched.level++;
    p->sched.used = 0;
    p->sched.expired = 0;
  }
#endif

  // yield() marks a process ready while it is still on the CPU. Start its
  // waiting clock here so that time is not counted as both.
  if (p->state == RUNNABLE)
    p->sched.ready_since = now;
  if (p->state == ZOMBIE)
    p->sched.ended = now;
}

void
sched_stat(struct proc *p, struct pstat *st)
{
  st->turnaround = p->sched.ended - p->sched.created;
  st->running = p->sched.running;
  st->waiting = p->sched.waiting;
  st->response = p->sched.first_run - p->sched.created;
}

// Extra columns for procdump(), which reads without locks.
void
sched_dump(struct proc *p)
{
  uint64 running = p->sched.running;

  if (p->state == RUNNING)
    running += r_time() - p->sched.run_since;
  printk(" run=%lums wait=%lums", running / UNITS_PER_MS,
         p->sched.waiting / UNITS_PER_MS);
#ifdef SCHED_MLFQ
  printk(" level=%d", p->sched.level);
#endif
}

#ifndef SCHED_RR
// Should a run before b?
static int
before(struct proc *a, struct proc *b)
{
#ifdef SCHED_FCFS
  return a->sched.created < b->sched.created;
#else
  if (a->sched.level != b->sched.level)
    return a->sched.level < b->sched.level;
  return a->sched.ready_since < b->sched.ready_since;
#endif
}

// Return the process to run next with its lock held, or 0.
// Locks are only ever taken in table order, so CPUs scanning at the
// same time cannot deadlock.
struct proc *
sched_pick(void)
{
  struct proc *p, *best = 0;

  for (p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->state == RUNNABLE && (best == 0 || before(p, best))) {
      if (best)
        release(&best->lock);
      best = p;
    } else {
      release(&p->lock);
    }
  }
  return best;
}
#endif

// Called on a timer interrupt: should the current process yield?
int
sched_should_yield(void)
{
#if defined(SCHED_FCFS)
  return 0;
#elif defined(SCHED_MLFQ)
  struct proc *p = myproc();

  acquire(&p->lock);
  uint64 used = p->sched.used + (r_time() - p->sched.charge_since);
  // Interrupts come every tick, so round to the nearest one.
  if (used + TICK_UNITS / 2 >= allotment(p->sched.level))
    p->sched.expired = 1;
  int expired = p->sched.expired;
  int level = p->sched.level;
  release(&p->lock);

  if (expired)
    return 1;

  for (struct proc *q = proc; q < &proc[NPROC]; q++) {
    if (q == p)
      continue;
    acquire(&q->lock);
    int higher = q->state == RUNNABLE && q->sched.level < level;
    release(&q->lock);
    if (higher)
      return 1;
  }
  return 0;
#else
  return 1;
#endif
}

// Called once per tick by CPU 0.
void
sched_tick(uint tick)
{
#ifdef SCHED_MLFQ
  if (tick % MLFQ_BOOST_TICKS != 0)
    return;

  uint64 now = r_time();
  record(0, 0, now, now);
  for (struct proc *p = proc; p < &proc[NPROC]; p++) {
    acquire(&p->lock);
    if (p->state != UNUSED) {
      if (p->state == RUNNING) {
        // End the traced interval here; the rest runs at level 0.
        record(p->pid, p->sched.run_level, p->sched.charge_since, now);
        p->sched.run_level = 0;
      }
      p->sched.level = 0;
      p->sched.used = 0;
      p->sched.expired = 0;
      p->sched.charge_since = now;
    }
    release(&p->lock);
  }
#endif
}
