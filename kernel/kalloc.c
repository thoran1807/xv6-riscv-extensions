// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

#define PAGEINDEX(pa) (((uint64)(pa) - KERNBASE) / PGSIZE)

struct {
  struct spinlock lock;
  struct run *freelist;
  // How many users each page has; fork() shares pages instead of
  // copying them. 0 means free.
  int refs[(PHYSTOP - KERNBASE) / PGSIZE];
} kmem;

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  freerange(end, (void *)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char *)PGROUNDUP((uint64)pa_start);
  for (; p + PGSIZE <= (char *)pa_end; p += PGSIZE) {
    kmem.refs[PAGEINDEX(p)] = 1;
    kfree(p);
  }
}

// Drop one reference to the page of physical memory pointed at by pa,
// and free it if that was the last one. The page normally should have
// been returned by a call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if (((uint64)pa % PGSIZE) != 0 || (char *)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  acquire(&kmem.lock);
  if (kmem.refs[PAGEINDEX(pa)] < 1)
    panic("kfree: page is already free");
  int left = --kmem.refs[PAGEINDEX(pa)];
  release(&kmem.lock);
  if (left > 0)
    return;

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run *)pa;

  acquire(&kmem.lock);
  r->next = kmem.freelist;
  kmem.freelist = r;
  release(&kmem.lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r;

  acquire(&kmem.lock);
  r = kmem.freelist;
  if (r) {
    kmem.freelist = r->next;
    kmem.refs[PAGEINDEX(r)] = 1;
  }
  release(&kmem.lock);

  if (r)
    memset((char *)r, 5, PGSIZE); // fill with junk
  return (void *)r;
}

// Add a user to an allocated page.
void
krefdup(void *pa)
{
  acquire(&kmem.lock);
  if (kmem.refs[PAGEINDEX(pa)] < 1)
    panic("krefdup: page is free");
  kmem.refs[PAGEINDEX(pa)]++;
  release(&kmem.lock);
}

int
krefcount(void *pa)
{
  acquire(&kmem.lock);
  int refs = kmem.refs[PAGEINDEX(pa)];
  release(&kmem.lock);
  return refs;
}
