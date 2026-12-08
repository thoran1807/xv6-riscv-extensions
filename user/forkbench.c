// Measures what fork() costs a process with a large heap: the memory it
// takes while parent and child are both alive, and the time for many forks.

#include "kernel/types.h"
#include "kernel/riscv.h"
#include "kernel/pstat.h"
#include "user/user.h"

#define HEAP  (16 * 1024 * 1024)
#define FORKS 200

static int
freepages(void)
{
  int n = 0;
  while (sbrk(PGSIZE) != SBRK_ERROR)
    n++;
  sbrk(-n * PGSIZE);
  return n;
}

static void
fail(char *what)
{
  printf("forkbench: %s failed\n", what);
  exit(1);
}

int
main(void)
{
  char *heap = sbrk(HEAP);
  if (heap == SBRK_ERROR)
    fail("sbrk");
  for (int i = 0; i < HEAP; i += PGSIZE)
    heap[i] = 1;

  int hold[2];
  if (pipe(hold) < 0)
    fail("pipe");
  freepages(); // allocate the page-table pages it needs before counting
  int before = freepages();
  int pid = fork();
  if (pid < 0)
    fail("fork");
  if (pid == 0) {
    char byte;
    close(hold[1]);
    read(hold[0], &byte, 1); // stay alive until the parent has measured
    exit(0);
  }
  int after = freepages();
  close(hold[0]);
  close(hold[1]);
  wait(0);

  // A worker does the forking, so that waitstat() can time it with the
  // hardware clock. uptime() cannot: ticks are lost while the kernel
  // copies memory with interrupts off.
  int worker = fork();
  if (worker < 0)
    fail("fork");
  if (worker == 0) {
    for (int i = 0; i < FORKS; i++) {
      pid = fork();
      if (pid < 0)
        fail("fork");
      if (pid == 0)
        exit(0);
      wait(0);
    }
    exit(0);
  }
  int status;
  struct pstat st;
  if (waitstat(&status, &st) != worker || status != 0)
    fail("worker");

  printf("heap %d pages\n", HEAP / PGSIZE);
  printf("fork used %d pages\n", before - after);
  printf("%d forks took %d ms\n", FORKS, (int)(st.turnaround / UNITS_PER_MS));
  printf("forkbench done\n");
  exit(0);
}
