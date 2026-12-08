// Checks that fork()'s copy-on-write behaves exactly like copying,
// leaks nothing and fails cleanly when memory runs out.

#include "kernel/types.h"
#include "kernel/riscv.h"
#include "user/user.h"

#define PAGES 64

static void
check(int ok, char *what)
{
  if (!ok) {
    printf("cowcheck: FAILED: %s\n", what);
    exit(1);
  }
}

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
fill(char *mem, int pages, int tag)
{
  for (int i = 0; i < pages; i++)
    *(int *)(mem + i * PGSIZE) = tag + i;
}

static int
holds(char *mem, int pages, int tag)
{
  for (int i = 0; i < pages; i++)
    if (*(int *)(mem + i * PGSIZE) != tag + i)
      return 0;
  return 1;
}

static int
forked(void)
{
  int pid = fork();
  check(pid >= 0, "fork");
  return pid;
}

static void
join(char *what)
{
  int status = -1;
  check(wait(&status) >= 0 && status == 0, what);
}

// Both sides see their own writes and nobody else's.
static void
isolation(void)
{
  char *mem = sbrk(PAGES * PGSIZE);
  int ready[2], go[2];
  char byte = 0;

  fill(mem, PAGES, 100);
  check(pipe(ready) == 0 && pipe(go) == 0, "pipe");
  if (forked() == 0) {
    check(holds(mem, PAGES, 100), "child sees the parent's data");
    write(ready[1], &byte, 1);
    read(go[0], &byte, 1); // the parent writes meanwhile
    check(holds(mem, PAGES, 100), "parent's write leaked into the child");
    fill(mem, PAGES, 200);
    check(holds(mem, PAGES, 200), "child's own write");
    exit(0);
  }
  read(ready[0], &byte, 1);
  fill(mem, PAGES, 300);
  write(go[1], &byte, 1);
  join("child");
  check(holds(mem, PAGES, 300), "child's write leaked into the parent");

  close(ready[0]);
  close(ready[1]);
  close(go[0]);
  close(go[1]);
  sbrk(-PAGES * PGSIZE);
}

// A process using most of memory can still fork.
static void
large(void)
{
  int pages = freepages() / 4 * 3;
  char *mem = sbrk(pages * PGSIZE);

  check(mem != SBRK_ERROR, "sbrk");
  fill(mem, pages, 1);
  if (forked() == 0) {
    check(holds(mem, pages, 1), "child's view of a large heap");
    exit(0);
  }
  join("child of a large process");
  sbrk(-pages * PGSIZE);
}

// Writing without enough memory for the copy kills the writer only.
static void
exhaustion(void)
{
  int pages = freepages() / 4 * 3;
  char *mem = sbrk(pages * PGSIZE);

  check(mem != SBRK_ERROR, "sbrk");
  fill(mem, pages, 7);
  if (forked() == 0) {
    fill(mem, pages, 8);
    exit(0); // not reached: there is not enough memory for the copies
  }
  int status = 0;
  check(wait(&status) >= 0 && status == -1, "writer should have been killed");
  check(holds(mem, pages, 7), "parent damaged by a failed copy");
  sbrk(-pages * PGSIZE);
}

// The kernel writing into shared memory must copy it too.
static void
system_calls(void)
{
  // One page holds a buffer and an exit status, both written by the
  // kernel; the third check crosses into the next page.
  char *mem = sbrk(2 * PGSIZE);
  int *status = (int *)mem;
  char *buffer = mem + 8;
  char *straddle = mem + PGSIZE - 3;
  int data[2];

  *status = 1234;
  strcpy(buffer, "parent");
  strcpy(straddle, "parent");
  check(pipe(data) == 0, "pipe");

  if (forked() == 0) {
    write(data[1], "child!", 7);
    check(read(data[0], buffer, 7) == 7, "read into shared memory");
    write(data[1], "child!", 7);
    check(read(data[0], straddle, 7) == 7, "read across two shared pages");
    if (forked() == 0)
      exit(5);
    check(wait(status) >= 0 && *status == 5, "wait into shared memory");
    check(strcmp(buffer, "child!") == 0 && strcmp(straddle, "child!") == 0,
          "child's copy");
    exit(0);
  }
  join("system calls in the child");
  check(*status == 1234, "wait() wrote through to the parent");
  check(strcmp(buffer, "parent") == 0, "read() wrote through to the parent");
  check(strcmp(straddle, "parent") == 0, "page-crossing read() wrote through");

  close(data[0]);
  close(data[1]);
  sbrk(-2 * PGSIZE);
}

// Sharing must not make read-only memory writable.
static void
text_stays_read_only(void)
{
  volatile char *code = (volatile char *)text_stays_read_only;
  int data[2];

  check(pipe(data) == 0, "pipe");
  if (forked() == 0) {
    write(data[1], "x", 1);
    check(read(data[0], (char *)code, 1) < 0, "read() into program text");
    exit(0);
  }
  join("copyout to text");
  if (forked() == 0) {
    *code = 0;
    exit(0);
  }
  int status = 0;
  check(wait(&status) >= 0 && status == -1, "write to text should fault");
  close(data[0]);
  close(data[1]);
}

// Many processes writing the same shared pages at once.
static void
contention(void)
{
  char *mem = sbrk(PAGES * PGSIZE);

  fill(mem, PAGES, 1);
  for (int round = 0; round < 10; round++) {
    for (int child = 0; child < 8; child++) {
      if (forked() == 0) {
        fill(mem, PAGES, 1000 * (child + 1));
        pause(1);
        check(holds(mem, PAGES, 1000 * (child + 1)), "sibling's write");
        if (forked() == 0) {
          check(holds(mem, PAGES, 1000 * (child + 1)), "grandchild's view");
          fill(mem, PAGES, 5);
          exit(0);
        }
        join("grandchild");
        check(holds(mem, PAGES, 1000 * (child + 1)), "grandchild's write");
        exit(0);
      }
    }
    for (int child = 0; child < 8; child++)
      join("concurrent writer");
    check(holds(mem, PAGES, 1), "parent after concurrent writers");
  }
  sbrk(-PAGES * PGSIZE);
}

// Shrinking drops only this process's claim on a shared page.
static void
shrink(void)
{
  char *mem = sbrk(PAGES * PGSIZE);

  fill(mem, PAGES, 40);
  if (forked() == 0) {
    sbrk(-PAGES * PGSIZE);
    exit(0);
  }
  join("child shrinking");
  check(holds(mem, PAGES, 40), "child's sbrk() freed the parent's page");
  sbrk(-PAGES * PGSIZE);
}

int
main(void)
{
  struct {
    void (*run)(void);
    char *name;
  } tests[] = {
    {isolation, "isolation"},
    {large, "large"},
    {exhaustion, "exhaustion"},
    {system_calls, "system_calls"},
    {text_stays_read_only, "text_stays_read_only"},
    {contention, "contention"},
    {shrink, "shrink"},
  };

  freepages(); // allocate the page-table pages it needs before counting
  int before = freepages();
  for (int i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
    tests[i].run();
    check(freepages() == before, "pages leaked");
    printf("ok %s\n", tests[i].name);
  }
  printf("cowcheck: all passed\n");
  exit(0);
}
