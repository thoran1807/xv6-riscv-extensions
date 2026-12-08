// Runs a fixed mix of processes and reports what the scheduler did
// with each one. "schedbench trace" also prints every run interval,
// if the kernel was built with SCHEDTRACE=1.

#include "kernel/types.h"
#include "kernel/pstat.h"
#include "user/user.h"

struct job {
  char *name;
  int bursts;
  int burst; // CPU time per burst, in tenths of a tick
  int sleep; // ticks asleep after each burst
};

static struct job jobs[] = {
  {"cpu", 1, 400, 0},
  {"cpu", 1, 400, 0},
  {"mixed", 8, 30, 2},
  {"interactive", 30, 1, 1},
  {"interactive", 30, 1, 1},
  {"interactive", 30, 1, 1},
};

#define NJOBS (sizeof(jobs) / sizeof(jobs[0]))

static void
spin(uint64 loops)
{
  for (volatile uint64 i = 0; i < loops; i++)
    ;
}

// How many loop iterations take a tick of CPU time on this machine?
// Times a child with waitstat(), doubling its work until it runs long
// enough to measure accurately.
static uint64
calibrate(void)
{
  for (uint64 loops = 1000000;; loops *= 2) {
    int pid = fork();
    if (pid < 0) {
      printf("schedbench: fork failed\n");
      exit(1);
    }
    if (pid == 0) {
      spin(loops);
      exit(0);
    }
    struct pstat st;
    waitstat(0, &st);
    if (st.running >= 5 * TICK_UNITS)
      return loops * TICK_UNITS / st.running;
  }
}

int
main(int argc, char *argv[])
{
  int trace = argc > 1 && strcmp(argv[1], "trace") == 0;
  uint64 per_tick = calibrate();
  int pids[NJOBS];
  struct pstat stats[NJOBS];

  if (trace && schedtrace(0) < 0) {
    printf("schedbench: kernel built without SCHEDTRACE\n");
    trace = 0;
  }

  for (int i = 0; i < NJOBS; i++) {
    pids[i] = fork();
    if (pids[i] < 0) {
      printf("schedbench: fork failed\n");
      exit(1);
    }
    if (pids[i] == 0) {
      for (int b = 0; b < jobs[i].bursts; b++) {
        spin(per_tick * jobs[i].burst / 10);
        if (jobs[i].sleep)
          pause(jobs[i].sleep);
      }
      exit(0);
    }
  }

  for (int n = 0; n < NJOBS; n++) {
    struct pstat st;
    int pid = waitstat(0, &st);
    for (int i = 0; i < NJOBS; i++)
      if (pids[i] == pid)
        stats[i] = st;
  }

  if (trace)
    schedtrace(1);

  // Milliseconds. Printed at the end so that output costs nothing
  // while the jobs run.
  printf("job name pid turnaround running waiting response\n");
  for (int i = 0; i < NJOBS; i++)
    printf("job %s %d %d %d %d %d\n", jobs[i].name, pids[i],
           (int)(stats[i].turnaround / UNITS_PER_MS),
           (int)(stats[i].running / UNITS_PER_MS),
           (int)(stats[i].waiting / UNITS_PER_MS),
           (int)(stats[i].response / UNITS_PER_MS));
  printf("schedbench done\n");
  exit(0);
}
