// Times are in units of the RISC-V timer (the time CSR), which runs
// at 10 MHz on QEMU's virt machine.
#define TICK_UNITS   1000000 // timer interrupt interval: one tick, 100 ms
#define UNITS_PER_MS 10000

// Filled in by waitstat() about a child that has exited.
struct pstat {
  uint64 turnaround; // creation to exit
  uint64 running;    // on a CPU
  uint64 waiting;    // ready to run, but not running
  uint64 response;   // creation to first time on a CPU
};
