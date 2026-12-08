// Checks sigalarm() and sigreturn().

#include "kernel/types.h"
#include "kernel/syscall.h"
#include "user/user.h"

static volatile int calls;
static volatile int depth, deepest;

static void
check(int ok, char *what)
{
  if (!ok) {
    printf("alarmcheck: FAILED: %s\n", what);
    exit(1);
  }
}

// Spin until the handler has run `want` times, giving up after a while.
static int
spin_for(int want)
{
  int start = uptime();
  while (calls < want && uptime() - start < 100)
    ;
  return calls >= want;
}

static void
spin_ticks(int ticks)
{
  int start = uptime();
  while (uptime() - start < ticks)
    ;
}

static void
count(void)
{
  calls++;
  sigreturn();
}

static void
slow(void)
{
  if (++depth > deepest)
    deepest = depth;
  spin_ticks(4); // several alarms fall due while this runs
  calls++;
  depth--;
  sigreturn();
}

// regcheck(&calls) loads a distinct value into every register the
// compiler uses, waits for *flag, and returns how many of them did not
// survive the interruption.
int regcheck(volatile int *flag);

#define EACH(op)                                                       \
  op(ra, 1) op(s0, 2) op(s1, 3) op(a1, 4) op(a2, 5) op(a3, 6)          \
  op(a4, 7) op(a5, 8) op(a6, 9) op(a7, 10) op(s2, 11) op(s3, 12)       \
  op(s4, 13) op(s5, 14) op(s6, 15) op(s7, 16) op(s8, 17) op(s9, 18)    \
  op(s10, 19) op(s11, 20) op(t0, 21) op(t1, 22) op(t2, 23) op(t3, 24)  \
  op(t4, 25) op(t5, 26)
#define LOAD(reg, n)    "li " #reg ", 0x5a00 + " #n "\n"
#define COMPARE(reg, n) "li t6, 0x5a00 + " #n "\n"                     \
                        "beq " #reg ", t6, 1f\n"                       \
                        "addi a0, a0, 1\n"                             \
                        "1:\n"
#define TRASH(reg, n)   "li " #reg ", -1\n"

asm(".text\n"
    ".globl regcheck\n"
    "regcheck:\n"
    "addi sp, sp, -128\n"
    "sd ra, 0(sp)\n"
    "sd s0, 8(sp)\n"
    "sd s1, 16(sp)\n"
    "sd s2, 24(sp)\n"
    "sd s3, 32(sp)\n"
    "sd s4, 40(sp)\n"
    "sd s5, 48(sp)\n"
    "sd s6, 56(sp)\n"
    "sd s7, 64(sp)\n"
    "sd s8, 72(sp)\n"
    "sd s9, 80(sp)\n"
    "sd s10, 88(sp)\n"
    "sd s11, 96(sp)\n"
    "sd a0, 104(sp)\n"
    EACH(LOAD)
    "2:\n"
    "lw t6, 0(a0)\n"
    "beqz t6, 2b\n"
    // The count of damaged registers starts with a0, the flag's address.
    "ld t6, 104(sp)\n"
    "sub t6, a0, t6\n"
    "snez a0, t6\n"
    EACH(COMPARE)
    "ld ra, 0(sp)\n"
    "ld s0, 8(sp)\n"
    "ld s1, 16(sp)\n"
    "ld s2, 24(sp)\n"
    "ld s3, 32(sp)\n"
    "ld s4, 40(sp)\n"
    "ld s5, 48(sp)\n"
    "ld s6, 56(sp)\n"
    "ld s7, 64(sp)\n"
    "ld s8, 72(sp)\n"
    "ld s9, 80(sp)\n"
    "ld s10, 88(sp)\n"
    "ld s11, 96(sp)\n"
    "addi sp, sp, 128\n"
    "ret\n");

// Overwrites every register and leaves without touching the stack again.
static void
trash(void)
{
  calls++;
  asm volatile(EACH(TRASH)
               "li t6, -1\n"
               "li a0, -1\n"
               "li a7, %0\n"
               "ecall\n"
               : : "i"(SYS_sigreturn));
}

static void
periodic(void)
{
  calls = 0;
  check(sigalarm(1, count) == 0, "sigalarm");
  check(spin_for(5), "handler did not keep firing");
}

static void
disable(void)
{
  calls = 0;
  sigalarm(1, count);
  check(spin_for(1), "no call");
  check(sigalarm(0, 0) == 0, "switching off");
  int seen = calls;
  spin_ticks(5);
  check(calls == seen, "called after being switched off");
}

static void
registers(void)
{
  for (int i = 0; i < 5; i++) {
    calls = 0;
    sigalarm(2, trash);
    check(regcheck(&calls) == 0, "registers not restored");
    sigalarm(0, 0);
  }
}

static void
no_reentry(void)
{
  calls = depth = deepest = 0;
  sigalarm(1, slow);
  check(spin_for(3), "no calls");
  sigalarm(0, 0);
  check(deepest == 1, "handler interrupted itself");
}

static void
cpu_time_only(void)
{
  calls = 0;
  sigalarm(3, count);
  pause(20); // asleep: no CPU time passes
  sigalarm(0, 0);
  check(calls == 0, "time spent asleep was counted");
}

static void
bad_arguments(void)
{
  check(sigreturn() == -1, "sigreturn() with no alarm");
  check(sigalarm(-1, count) == -1, "negative interval");
  check(sigalarm(1, (void (*)(void))0x7fffffff) == -1, "handler out of range");
  check(sigalarm(1000000, 0) == 0, "address 0 is a valid handler");
  sigalarm(0, 0);
}

static void
across_fork(void)
{
  calls = 0;
  sigalarm(1, count);
  int pid = fork();
  check(pid >= 0, "fork");
  if (pid == 0) {
    calls = 0;
    exit(spin_for(2) ? 0 : 1);
  }
  int status;
  wait(&status);
  sigalarm(0, 0);
  check(status == 0, "child did not inherit the alarm");
}

static volatile int forked_pid;

static void
fork_in_handler(void)
{
  sigalarm(0, 0);
  forked_pid = fork();
  calls++;
  sigreturn(); // both parent and child must resume the interrupted loop
}

static void
fork_inside_handler(void)
{
  calls = 0;
  sigalarm(1, fork_in_handler);
  check(spin_for(1), "no call");
  check(forked_pid >= 0, "fork");
  if (forked_pid == 0)
    exit(0);
  int status;
  check(wait(&status) == forked_pid && status == 0, "child of the handler");
}

static void
across_exec(void)
{
  int pid = fork();
  check(pid >= 0, "fork");
  if (pid == 0) {
    char *argv[] = {"alarmcheck", "after-exec", 0};
    sigalarm(3, count);
    exec("alarmcheck", argv);
    exit(1);
  }
  int status;
  wait(&status);
  check(status == 0, "alarm survived exec()");
}

int
main(int argc, char **argv)
{
  struct {
    void (*run)(void);
    char *name;
  } tests[] = {
    {periodic, "periodic"},
    {disable, "disable"},
    {registers, "registers"},
    {no_reentry, "no_reentry"},
    {cpu_time_only, "cpu_time_only"},
    {bad_arguments, "bad_arguments"},
    {across_fork, "across_fork"},
    {fork_inside_handler, "fork_inside_handler"},
    {across_exec, "across_exec"},
  };

  // Run by across_exec: a handler inherited from before exec() would
  // sit at the same address here and be counted.
  if (argc > 1) {
    spin_ticks(10);
    exit(calls == 0 ? 0 : 1);
  }

  for (int i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
    tests[i].run();
    printf("ok %s\n", tests[i].name);
  }
  printf("alarmcheck: all passed\n");
  exit(0);
}
