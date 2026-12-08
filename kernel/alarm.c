// User-level alarms: sigalarm(ticks, handler) makes the kernel call
// handler() after every `ticks` timer ticks of CPU time the process
// uses. The handler ends with sigreturn(), which resumes the
// interrupted code with every register as it was.
//
// The interrupted registers are saved here in the kernel, not on the
// user stack, so a handler cannot corrupt them. A process is never
// interrupted again while its handler is still running.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"

// A timer interrupt arrived while p was on this CPU. Nothing is counted
// while the handler runs, so it is never re-entered, and a slow handler
// cannot starve the code it interrupted.
void
alarm_tick(struct proc *p)
{
  if (p->alarm.interval > 0 && !p->alarm.active)
    p->alarm.elapsed++;
}

// About to return to user space: if the alarm is due, return into the
// handler instead of the interrupted instruction.
void
alarm_deliver(struct proc *p)
{
  struct alarm *a = &p->alarm;

  if (a->interval == 0 || a->elapsed < a->interval)
    return;
  a->saved = *p->trapframe;
  a->active = 1;
  a->elapsed = 0;
  p->trapframe->epc = a->handler;
}

uint64
sys_sigalarm(void)
{
  int interval;
  uint64 handler;
  struct proc *p = myproc();

  argint(0, &interval);
  argaddr(1, &handler);

  // An interval of 0 switches the alarm off. Address 0 is a valid
  // handler: it is where a program's text begins.
  if (interval < 0 || (interval > 0 && handler >= p->sz))
    return -1;

  p->alarm.interval = interval;
  p->alarm.handler = handler;
  p->alarm.elapsed = 0;
  return 0;
}

uint64
sys_sigreturn(void)
{
  struct proc *p = myproc();

  if (!p->alarm.active)
    return -1;
  *p->trapframe = p->alarm.saved;
  p->alarm.active = 0;
  // syscall() stores our result in a0, so return the saved a0.
  return p->trapframe->a0;
}
